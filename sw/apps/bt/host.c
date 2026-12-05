/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bt's host layer: connections, pairing, bonds, the HID host. See
 * host.h and docs/bluetooth.md.
 *
 * Written from the Bluetooth Core Specification (Vol 2 Part F and Vol 4
 * Part E for pairing; Vol 3 Part A, L2CAP) and the HID Profile 1.1. No
 * other host's code was read.
 *
 * -- Pairing a keyboard or a mouse (host_pair) --
 *
 *   Create Connection          paging the device, which is in pairing mode
 *   Authentication Requested   the controller asks us for a link key: none
 *                              (we pair afresh); then, with Secure Simple
 *                              Pairing, for our IO capability:
 *                              "display only". A keyboard says "keyboard
 *                              only", which makes it Passkey Entry: the
 *                              controller gives a six-digit passkey to
 *                              show, and the person types it on the
 *                              keyboard. A mouse has no input or output:
 *                              Just Works, nothing to show. A device
 *                              from before Secure Simple Pairing asks for
 *                              a PIN instead: for a keyboard a random
 *                              one, shown, to be typed; for anything else
 *                              "0000".
 *   Link Key Notification      the key, kept
 *   Set Connection Encryption
 *   SDP                        the HID record: the report descriptor
 *   L2CAP 0x11, then 0x13      HID control, HID interrupt
 *   the bond saved             key, class, name, descriptor
 *
 * -- A paired device coming back --
 *
 * A paired keyboard pages us when a key is pressed (we are
 * connectable: page scan). Its connection is accepted because a bond
 * says so, the link key comes from the bond, and it opens the two HID
 * channels itself. One that does not (no HIDReconnectInitiate) is
 * connected by us: at start, once (host_reconnect_all), or with
 * `bt connect`.
 *
 * -- Keys --
 *
 * Reports are read with the descriptor (rdesc.c), and each change made
 * into the events the kernel makes for a USB keyboard (sw/os/hid.c):
 * modifier edges, then releases, then presses, the lock state after the
 * event. They go in through hid_inject(), so the system marks them
 * injected. Caps, Num and Scroll Lock are kept here, for Bluetooth
 * keyboards together, and shown on their LEDs.
 */

#include <stdio.h>
#include <string.h>
#include "hostpriv.h"
#include "../../common/zkbd.h"

#define LE16(p)     ((uint16_t)((p)[0] | ((p)[1] << 8)))

#define PAIR_TIMEOUT_MS     60000   // a person typing a passkey
#define CONNECT_TIMEOUT_MS  15000

// HID Profile: transaction headers (the high nibble) on the channels.
#define HIDP_HANDSHAKE      0x00
#define HIDP_CONTROL        0x10
#define HIDP_SET_PROTOCOL   0x70
#define HIDP_DATA_IN        0xa1
#define HIDP_DATA_OUT       0xa2
#define HIDP_UNPLUG         0x05    // HID_CONTROL: virtual cable unplug

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void say(host_t *b, int kind, const char *s)
{
    if (b->ops.say) b->ops.say(b->ops.up, kind, s);
}

static void sayf_addr(host_t *b, int kind, const char *pre, const uint8_t *a,
                      const char *post)
{
    char t[96];
    snprintf(t, sizeof t, "%s%02x:%02x:%02x:%02x:%02x:%02x%s", pre,
             a[5], a[4], a[3], a[2], a[1], a[0], post);
    say(b, kind, t);
}

int host_parse_addr(const char *s, uint8_t a[6])
{
    int k, v, d;
    for (k = 5; k >= 0; k--) {
        v = 0;
        for (d = 0; d < 2; d++, s++) {
            char c = *s;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return -1;
        }
        a[k] = (uint8_t)v;
        if (k && *s++ != ':') return -1;
    }
    return *s ? -1 : 0;
}

// -- connections --

static host_conn_t *by_handle(host_t *b, uint16_t hd)
{
    int k;
    for (k = 0; k < HOST_MAX_CONN; k++)
        if (b->conn[k].state == C_UP && b->conn[k].handle == hd) return &b->conn[k];
    return NULL;
}

// By the address it connected with, or (LE) its bond's identity address.
static host_conn_t *by_addr(host_t *b, const uint8_t *a)
{
    int k;
    for (k = 0; k < HOST_MAX_CONN; k++)
        if (b->conn[k].state != C_FREE &&
            (!memcmp(b->conn[k].addr, a, 6) || !memcmp(b->conn[k].ident, a, 6)))
            return &b->conn[k];
    return NULL;
}

const host_conn_t *host_conn_of(const host_t *b, const uint8_t addr[6])
{
    return by_addr((host_t *)b, addr);
}

static host_conn_t *conn_new(host_t *b, const uint8_t *a)
{
    int k;
    host_conn_t *c = by_addr(b, a);
    if (c) return c;
    for (k = 0; k < HOST_MAX_CONN; k++)
        if (b->conn[k].state == C_FREE) {
            c = &b->conn[k];
            memset(c, 0, sizeof *c);
            memcpy(c->addr, a, 6);
            memcpy(c->ident, a, 6);
            c->ctrl = c->intr = -1;
            return c;
        }
    return NULL;
}

static int conn_index(host_t *b, const host_conn_t *c)
{
    return (int)(c - b->conn);
}

static int job_is(const host_t *b, const uint8_t *a)
{
    return b->job.kind && !memcmp(b->job.addr, a, 6);
}

static void cmd_addr(host_t *b, uint16_t op, const uint8_t *a)
{
    hci_cmd(b->hci, op, a, 6);
}

// -- the HID host --

static void key_ev(host_t *b, uint8_t usage, uint8_t mods, int pressed)
{
    uint32_t ev = ((uint32_t)(b->locks & 7) << 17) | ((uint32_t)mods << 9) |
                  ((uint32_t)usage << 1) | (pressed ? 1u : 0u);
    b->keys_sent++;
    if (b->ops.key) b->ops.key(b->ops.up, ev);
}

static void leds_send(host_t *b)
{
    int k;
    for (k = 0; k < HOST_MAX_CONN; k++) {
        host_conn_t *c = &b->conn[k];
        uint8_t r[1 + 16];
        int n;
        if (!c->hid_up || (!c->le && c->intr < 0) || !rd_has_keyboard(&c->rd)) continue;
        n = rd_leds(&c->rd, b->locks, r + 1, (int)sizeof r - 1);
        if (!n) continue;
        if (c->le) { le_leds(b, c, r + 1, n); continue; }
        r[0] = HIDP_DATA_OUT;
        l2_send(&b->l2, c->intr, r, n + 1);
    }
}

static int has(const uint8_t *set, int n, uint8_t u)
{
    int k;
    for (k = 0; k < n; k++) if (set[k] == u) return 1;
    return 0;
}

static void keyboard(host_t *b, host_conn_t *c, const rd_report_t *r)
{
    int k, lock_changed = 0;
    if (r->rollover) return;            // too many keys: keep what we had
    if (r->mods != c->mods) {
        uint8_t ch = (uint8_t)(r->mods ^ c->mods);
        for (k = 0; k < 8; k++)
            if (ch & (1u << k))
                key_ev(b, (uint8_t)(Z_HID_USAGE_LCTRL + k), r->mods, (r->mods >> k) & 1);
    }
    for (k = 0; k < c->nkeys; k++)
        if (!has(r->keys, r->nkeys, c->keys[k])) key_ev(b, c->keys[k], r->mods, 0);
    for (k = 0; k < r->nkeys; k++)
        if (!has(c->keys, c->nkeys, r->keys[k])) {
            uint8_t u = r->keys[k];
            uint8_t bit = u == Z_HID_USAGE_NUMLOCK ? Z_KBD_LOCK_NUM :
                          u == Z_HID_USAGE_CAPSLOCK ? Z_KBD_LOCK_CAPS :
                          u == Z_HID_USAGE_SCROLLLOCK ? Z_KBD_LOCK_SCROLL : 0;
            if (bit) { b->locks ^= bit; lock_changed = 1; }
            key_ev(b, u, r->mods, 1);
        }
    c->mods = r->mods;
    c->nkeys = r->nkeys;
    memcpy(c->keys, r->keys, r->nkeys);
    if (lock_changed) leds_send(b);
}

// Volume keys, as the Keyboard page's own usages for them.
static void consumer(host_t *b, host_conn_t *c, uint8_t now)
{
    static const uint8_t usage[3] = { 0x80, 0x81, 0x7f };   // up, down, mute
    int k;
    for (k = 0; k < 3; k++)
        if (((now ^ c->cons) >> k) & 1) key_ev(b, usage[k], c->mods, (now >> k) & 1);
    c->cons = now;
}

static void report(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    rd_report_t r;
    if (rd_input(&c->rd, p, n, &r) != 0) return;
    c->reports++;
    if (r.has_keys) keyboard(b, c, &r);
    if (r.has_cons) consumer(b, c, r.cons);
    if (r.has_ptr) {
        b->ptr_sent++;
        if (b->ops.pointer) b->ops.pointer(b->ops.up, r.dx, r.dy, r.buttons, r.wheel);
        c->buttons = r.buttons;
    }
}

// Everything held is let go: a device that goes mid-keypress must not
// leave a key down.
static void release_all(host_t *b, host_conn_t *c)
{
    rd_report_t none;
    memset(&none, 0, sizeof none);
    if (c->nkeys || c->mods) keyboard(b, c, &none);
    if (c->cons) consumer(b, c, 0);
    if (c->buttons && b->ops.pointer) b->ops.pointer(b->ops.up, 0, 0, 0, 0);
    c->buttons = 0;
}

static void hid_start(host_t *b, host_conn_t *c, const bt_bond_t *bd)
{
    uint8_t m;
    if (bd && bd->desc_len && rd_parse(&c->rd, bd->desc, bd->desc_len) == 0) {
        c->boot = 0;
    } else {
        rd_boot(&c->rd);
        c->boot = 1;
    }
    if (bd) memcpy(c->name, bd->name, sizeof c->name);
    if (bd && c->le) {
        c->nrep = bd->nrep;
        memcpy(c->rep, bd->rep, sizeof c->rep);
    }
    // Report protocol is the default after a connection; boot only
    // where the descriptor could not be read. (LE: report mode always.)
    if (!c->le) {
        m = (uint8_t)(HIDP_SET_PROTOCOL | (c->boot ? 0 : 1));
        l2_send(&b->l2, c->ctrl, &m, 1);
    }
    c->hid_up = 1;
    c->mods = c->nkeys = c->buttons = c->cons = 0;
    leds_send(b);
}

static void hid_check(host_t *b, host_conn_t *c)
{
    bt_bond_t bd;
    if (c->hid_up || c->ctrl < 0 || c->intr < 0 || !c->encrypted) return;
    if (b->l2.ch[c->ctrl].state != L2_OPEN || b->l2.ch[c->intr].state != L2_OPEN) return;
    if (job_is(b, c->addr) && b->job.kind == 1) return;    // pairing: the job finishes it
    if (b->ops.bond_load && b->ops.bond_load(b->ops.up, c->addr, &bd) == 0) {
        hid_start(b, c, &bd);
        sayf_addr(b, HOST_SAY_INFO, "bt: ", c->addr, " connected");
    }
}

// -- jobs --

static void job_end(host_t *b, int ok, const char *why)
{
    host_job_t *j = &b->job;
    char t[96];
    if (!j->kind) return;
    if (j->kind == 1) {
        if (ok) {
            snprintf(t, sizeof t, "paired with %s", j->bond.name[0] ? j->bond.name : "the device");
            say(b, HOST_SAY_DONE, t);
        } else {
            snprintf(t, sizeof t, "pairing failed: %s", why);
            say(b, HOST_SAY_FAILED, t);
        }
    } else if (!ok) {
        snprintf(t, sizeof t, "connecting failed: %s", why);
        say(b, HOST_SAY_FAILED, t);
    } else {
        say(b, HOST_SAY_DONE, "connected");
    }
    j->kind = 0;
    j->step = J_NONE;
}

static void job_fail(host_t *b, const char *why)
{
    host_job_t *j = &b->job;
    host_conn_t *c = j->conn >= 0 ? &b->conn[j->conn] : NULL;
    int pairing = j->kind == 1;
    job_end(b, 0, why);
    // A link we made for a pairing that failed is taken down.
    if (pairing && c && c->state == C_UP) {
        uint8_t d[3];
        put16(d, c->handle);
        d[2] = 0x13;
        hci_cmd(b->hci, HCI_DISCONNECT, d, 3);
    }
}

static void job_next(host_t *b);
static void retry_more(host_t *b);

static void job_go(host_t *b, int kind, const uint8_t *a, uint8_t psrm,
                   uint16_t clkoff, uint32_t cod)
{
    host_job_t *j = &b->job;
    host_conn_t *c;
    uint8_t d[13];
    memset(j, 0, sizeof *j);
    j->kind = (uint8_t)kind;
    memcpy(j->addr, a, 6);
    j->psrm = psrm;
    j->clkoff = clkoff;
    j->cod = cod;
    j->conn = -1;
    j->sdp = -1;
    j->until = b->hci->now + (kind == 1 ? PAIR_TIMEOUT_MS : CONNECT_TIMEOUT_MS);
    c = by_addr(b, a);
    if (c && c->state == C_UP) {        // already connected: go on from there
        j->conn = (int8_t)conn_index(b, c);
        job_next(b);
        return;
    }
    c = conn_new(b, a);
    if (!c) { job_fail(b, "no free connection"); return; }
    c->state = C_PAGING;
    c->cod = cod;
    j->step = J_CONNECT;
    memcpy(d, a, 6);
    put16(d + 6, 0xcc18);               // DM1 DH1 DM3 DH3 DM5 DH5
    d[8] = psrm;
    d[9] = 0;
    put16(d + 10, clkoff);
    d[12] = 1;                          // role switch allowed
    hci_cmd(b->hci, HCI_CREATE_CONN, d, 13);
}

// The next step of the job on its (now up) connection.
static void job_next(host_t *b)
{
    host_job_t *j = &b->job;
    host_conn_t *c = &b->conn[j->conn];
    uint8_t d[3];

    if (!c->authed) {
        j->step = J_AUTH;
        put16(d, c->handle);
        c->auth_asked = 1;
        hci_cmd(b->hci, HCI_AUTH_REQUESTED, d, 2);
        return;
    }
    if (!c->encrypted) {
        j->step = J_ENCRYPT;
        put16(d, c->handle);
        d[2] = 1;
        hci_cmd(b->hci, HCI_SET_CONN_ENCRYPTION, d, 3);
        return;
    }
    if (j->kind == 1 && j->step < J_SDP) {
        j->step = J_SDP;
        say(b, HOST_SAY_INFO, "reading its HID record");
        j->sdp = (int8_t)l2_connect(&b->l2, c->handle, L2_PSM_SDP);
        if (j->sdp < 0) { job_fail(b, "no L2CAP channel"); return; }
        return;                         // the request goes when the channel opens
    }
    // SDP still running (a device that opens its HID channels by
    // itself meanwhile is let be): its close moves the job on.
    if (j->step == J_SDP && j->sdp >= 0) return;
    if (c->ctrl < 0) {
        j->step = J_CTRL;
        c->ctrl = (int8_t)l2_connect(&b->l2, c->handle, L2_PSM_HID_CTRL);
        if (c->ctrl < 0) job_fail(b, "no L2CAP channel");
        return;
    }
    if (c->intr < 0) {
        j->step = J_INTR;
        c->intr = (int8_t)l2_connect(&b->l2, c->handle, L2_PSM_HID_INTR);
        if (c->intr < 0) job_fail(b, "no L2CAP channel");
        return;
    }
    if (b->l2.ch[c->ctrl].state != L2_OPEN || b->l2.ch[c->intr].state != L2_OPEN)
        return;                         // waiting for them
    // Both HID channels open.
    if (j->kind == 1) {
        memcpy(j->bond.addr, j->addr, 6);
        j->bond.magic = BT_BOND_MAGIC;
        j->bond.cod = c->cod ? c->cod : j->cod;
        if (!j->bond.name[0] && c->name[0]) memcpy(j->bond.name, c->name, sizeof c->name);
        if (!j->have_key) { job_fail(b, "no link key"); return; }
        if (b->ops.bond_save && b->ops.bond_save(b->ops.up, &j->bond) != 0)
            say(b, HOST_SAY_INFO, "could not save the pairing on the card");
        c->bonded = 1;
        hid_start(b, c, &j->bond);
        job_end(b, 1, NULL);
    } else {
        bt_bond_t bd;
        int got = b->ops.bond_load && b->ops.bond_load(b->ops.up, c->addr, &bd) == 0;
        hid_start(b, c, got ? &bd : NULL);
        job_end(b, 1, NULL);
    }
    retry_more(b);
}

static void retry_more(host_t *b)
{
    while (b->nretry && !b->job.kind) {
        uint8_t a[6];
        memcpy(a, b->retry[--b->nretry], 6);
        if (!by_addr(b, a)) host_connect(b, a);
    }
}

// -- L2CAP's callbacks --

static int l2_send_cb(void *up, uint16_t handle, const uint8_t *pdu, int n)
{
    host_t *b = up;
    return hci_acl_send(b->hci, handle, pdu, n);
}

static int l2_accept_cb(void *up, uint16_t handle, uint16_t psm)
{
    host_t *b = up;
    host_conn_t *c = by_handle(b, handle);
    if (!c) return L2_NO_RESOURCES;
    if (psm != L2_PSM_HID_CTRL && psm != L2_PSM_HID_INTR) return L2_NO_PSM;
    // Only a device that is paired, or being paired now.
    if (!c->bonded && !job_is(b, c->addr)) return L2_SECURITY;
    return L2_OK;
}

static host_conn_t *conn_of_ch(host_t *b, int ch)
{
    return by_handle(b, b->l2.ch[ch].handle);
}

static void l2_opened_cb(void *up, int ch)
{
    host_t *b = up;
    host_conn_t *c = conn_of_ch(b, ch);
    host_job_t *j = &b->job;
    if (!c) return;
    if (b->l2.ch[ch].incoming) {
        if (b->l2.ch[ch].psm == L2_PSM_HID_CTRL) c->ctrl = (int8_t)ch;
        if (b->l2.ch[ch].psm == L2_PSM_HID_INTR) c->intr = (int8_t)ch;
    }
    if (j->kind && j->conn >= 0 && &b->conn[j->conn] == c) {
        if (ch == j->sdp) {
            uint8_t req[48];
            int n;
            memset(&j->q, 0, sizeof j->q);
            j->q.tid = 1;
            n = sdp_request(&j->q, req, sizeof req);
            l2_send(&b->l2, ch, req, n);
            return;
        }
        job_next(b);
        return;
    }
    hid_check(b, c);
}

static void l2_closed_cb(void *up, int ch, int why)
{
    host_t *b = up;
    host_job_t *j = &b->job;
    int k;
    if (j->kind && ch == j->sdp) {
        j->sdp = -1;
        if (j->step == J_SDP) {
            // Closed before the record was read: on without it (boot).
            if (!j->q.done) say(b, HOST_SAY_INFO, "no HID record; using the boot protocol");
            j->step = J_CTRL;
            job_next(b);
        }
        return;
    }
    for (k = 0; k < HOST_MAX_CONN; k++) {
        host_conn_t *c = &b->conn[k];
        if (c->state == C_FREE) continue;
        if (c->ctrl == ch || c->intr == ch) {
            if (c->hid_up) release_all(b, c);
            if (c->ctrl == ch) c->ctrl = -1;
            if (c->intr == ch) c->intr = -1;
            c->hid_up = 0;
            if (j->kind && j->conn == k && (j->step == J_CTRL || j->step == J_INTR))
                job_fail(b, why == L2_SECURITY ? "the device refused (security)" :
                            why == L2_TIMEOUT ? "the device did not answer" :
                            "the device refused the HID channel");
        }
    }
}

static void l2_data_cb(void *up, int ch, const uint8_t *p, int n)
{
    host_t *b = up;
    host_job_t *j = &b->job;
    host_conn_t *c;
    int r;
    if (j->kind && ch == j->sdp) {
        r = sdp_response(&j->q, p, n);
        if (r == 0) {
            uint8_t req[48];
            int m = sdp_request(&j->q, req, sizeof req);
            l2_send(&b->l2, ch, req, m);
        } else {
            static sdp_hid_t res;
            if (r == 1 && sdp_parse_hid(j->q.buf, j->q.have, &res) == 0) {
                memcpy(j->bond.desc, res.desc, res.desc_len);
                j->bond.desc_len = res.desc_len;
                j->bond.flags = (uint8_t)((res.reconnect_initiate ? BT_BOND_RECONNECTS : 0) |
                                          (res.boot_device ? BT_BOND_BOOT : 0));
            } else {
                say(b, HOST_SAY_INFO, "its HID record could not be read; using the boot protocol");
            }
            l2_close(&b->l2, ch);       // closed() moves the job on
        }
        return;
    }
    c = conn_of_ch(b, ch);
    if (!c || !c->hid_up) return;
    if (ch == c->intr && n >= 1 && p[0] == HIDP_DATA_IN) report(b, c, p + 1, n - 1);
    // On the control channel: handshakes, and a virtual cable unplug
    // from the device -- it forgets us; we forget it.
    if (ch == c->ctrl && n >= 1 && p[0] == (HIDP_CONTROL | HIDP_UNPLUG)) {
        if (b->ops.bond_forget) b->ops.bond_forget(b->ops.up, c->addr);
        c->bonded = 0;
    }
}

// -- HCI's callbacks --

static void acl_cb(void *up, uint16_t handle, uint8_t pb, const uint8_t *p, int n)
{
    host_t *b = up;
    host_conn_t *c = by_handle(b, handle);
    if (!c) return;
    if (pb == 0x2 || pb == 0x0) {           // a first piece
        c->rx_have = 0;
        c->rx_need = 0;
        if (n >= 2) c->rx_need = (uint16_t)(4 + LE16(p));
    } else if (!c->rx_need) {
        return;                             // a continuation of nothing
    }
    if (c->rx_have + n > HOST_RX_MAX || (c->rx_need && c->rx_have + n > c->rx_need)) {
        c->rx_have = c->rx_need = 0;        // too long: dropped
        return;
    }
    memcpy(c->rx + c->rx_have, p, (size_t)n);
    c->rx_have = (uint16_t)(c->rx_have + n);
    if (c->rx_need && c->rx_have == c->rx_need) {
        uint16_t got = c->rx_have;
        c->rx_have = c->rx_need = 0;
        b->l2.now = b->hci->now;
        if (c->le) le_pdu(b, c, c->rx, got);
        else l2_rx(&b->l2, handle, c->rx, got);
    }
}

static void conn_down(host_t *b, host_conn_t *c, const char *why)
{
    int idx = conn_index(b, c);
    if (c->hid_up) release_all(b, c);
    if (c->state == C_UP) l2_link_gone(&b->l2, c->handle);
    if (b->job.kind && (b->job.conn == idx || !memcmp(b->job.addr, c->addr, 6)))
        job_fail(b, why);
    if (c->hid_up || c->bonded) sayf_addr(b, HOST_SAY_INFO, "bt: ", c->ident, " disconnected");
    if (c->le) le_conn_gone(b, c);
    c->hid_up = 0;
    c->state = C_FREE;
}

static void event_cb(void *up, uint8_t code, const uint8_t *p, int n)
{
    host_t *b = up;
    host_job_t *j = &b->job;
    host_conn_t *c;
    uint8_t d[26];
    bt_bond_t bd;
    char t[96];

    switch (code) {
    case HCI_EV_LE_META:
        le_event(b, p, n);
        return;

    case HCI_EV_CONN_REQUEST:           // addr, class, link type
        if (n < 10) return;
        memcpy(d, p, 6);
        if (p[9] == 0x01 &&
            (job_is(b, p) || (b->ops.bond_load && b->ops.bond_load(b->ops.up, p, &bd) == 0))) {
            c = conn_new(b, p);
            if (c) {
                c->state = C_PAGING;
                c->incoming = 1;
                c->cod = (uint32_t)p[6] | ((uint32_t)p[7] << 8) | ((uint32_t)p[8] << 16);
                d[6] = 0x01;            // stay as we are: the device leads
                hci_cmd(b->hci, HCI_ACCEPT_CONN, d, 7);
                return;
            }
        }
        d[6] = 0x0f;                    // unacceptable address
        hci_cmd(b->hci, HCI_REJECT_CONN, d, 7);
        return;

    case HCI_EV_CONN_COMPLETE:          // status, handle, addr, link, enc
        if (n < 11) return;
        c = by_addr(b, p + 3);
        if (!c) return;
        if (p[0]) {
            c->state = C_FREE;
            if (job_is(b, p + 3)) {
                snprintf(t, sizeof t, "no connection (error 0x%02x%s)", p[0],
                         p[0] == 0x04 ? ": out of reach, or not in pairing mode" : "");
                job_fail(b, t);
            }
            retry_more(b);
            return;
        }
        c->state = C_UP;
        c->handle = (uint16_t)(LE16(p + 1) & 0x0fff);
        c->encrypted = p[10];
        c->bonded = b->ops.bond_load && b->ops.bond_load(b->ops.up, c->addr, &bd) == 0;
        if (c->bonded) memcpy(c->name, bd.name, sizeof c->name);
        if (job_is(b, c->addr)) {
            j->conn = (int8_t)conn_index(b, c);
            job_next(b);
        } else if (c->bonded && !c->auth_asked) {
            // A paired device reconnecting: make sure of it before its
            // keys are believed.
            put16(d, c->handle);
            c->auth_asked = 1;
            hci_cmd(b->hci, HCI_AUTH_REQUESTED, d, 2);
        }
        return;

    case HCI_EV_DISCONN_COMPLETE:       // status, handle, reason
        if (n < 4 || p[0]) return;
        c = by_handle(b, (uint16_t)(LE16(p + 1) & 0x0fff));
        if (c) conn_down(b, c, "the device disconnected");
        retry_more(b);
        return;

    case HCI_EV_LINK_KEY_REQUEST:       // addr
        if (n < 6) return;
        memcpy(d, p, 6);
        // Pairing anew: no key, whatever was kept. Otherwise the bond's.
        if (!(job_is(b, p) && j->kind == 1) && b->ops.bond_load &&
            b->ops.bond_load(b->ops.up, p, &bd) == 0) {
            memcpy(d + 6, bd.key, 16);
            hci_cmd(b->hci, HCI_LINK_KEY_REPLY, d, 22);
        } else {
            hci_cmd(b->hci, HCI_LINK_KEY_NEG_REPLY, d, 6);
        }
        return;

    case HCI_EV_IO_CAP_REQUEST:         // addr
        if (n < 6) return;
        memcpy(d, p, 6);
        if (job_is(b, p) && j->kind == 1) {
            uint32_t cod = j->cod;
            c = by_addr(b, p);
            if (c && c->cod) cod = c->cod;
            d[6] = 0x00;                // display only
            d[7] = 0x00;                // no out-of-band data
            // A keyboard can be asked for a passkey, so protection
            // against a man in the middle is required of it; of a
            // mouse it cannot be, so not.
            d[8] = ((cod >> 8) & 0x1f) == 5 && (cod & 0x40) ? 0x05 : 0x04;
            hci_cmd(b->hci, HCI_IO_CAP_REPLY, d, 9);
        } else {
            d[6] = 0x18;                // pairing not allowed
            hci_cmd(b->hci, HCI_IO_CAP_NEG_REPLY, d, 7);
        }
        return;

    case HCI_EV_USER_CONFIRM_REQUEST:   // addr, value: Just Works here
        if (n < 6) return;
        memcpy(d, p, 6);
        hci_cmd(b->hci, job_is(b, p) && j->kind == 1 ? HCI_USER_CONFIRM_REPLY
                                                      : HCI_USER_CONFIRM_NEG_REPLY, d, 6);
        return;

    case HCI_EV_USER_PASSKEY_REQUEST:   // we display, never type
        if (n < 6) return;
        cmd_addr(b, HCI_USER_PASSKEY_NEG_REPLY, p);
        return;

    case HCI_EV_USER_PASSKEY_NOTIFY:    // addr, passkey
        if (n < 10) return;
        snprintf(t, sizeof t, "type %06lu on the keyboard, then Enter",
                 (unsigned long)((uint32_t)p[6] | ((uint32_t)p[7] << 8) |
                                 ((uint32_t)p[8] << 16) | ((uint32_t)p[9] << 24)));
        say(b, HOST_SAY_PASSKEY, t);
        return;

    case HCI_EV_PIN_CODE_REQUEST:       // addr: a device from before SSP
        if (n < 6) return;
        memcpy(d, p, 6);
        if (job_is(b, p) && j->kind == 1) {
            uint32_t cod = j->cod;
            int k;
            memset(d + 7, 0, 16);
            if (((cod >> 8) & 0x1f) == 5 && (cod & 0x40)) {
                uint32_t r = b->ops.random ? b->ops.random(b->ops.up) : 123456u;
                snprintf((char *)j->pin, sizeof j->pin, "%06lu", (unsigned long)(r % 1000000u));
                j->pin_len = 6;
                snprintf(t, sizeof t, "type %s on the keyboard, then Enter", (char *)j->pin);
                say(b, HOST_SAY_PASSKEY, t);
            } else {
                memcpy(j->pin, "0000", 4);
                j->pin_len = 4;
            }
            d[6] = j->pin_len;
            for (k = 0; k < j->pin_len; k++) d[7 + k] = j->pin[k];
            hci_cmd(b->hci, HCI_PIN_CODE_REPLY, d, 23);
        } else {
            hci_cmd(b->hci, HCI_PIN_CODE_NEG_REPLY, d, 6);
        }
        return;

    case HCI_EV_LINK_KEY_NOTIFY:        // addr, key, type
        if (n < 23) return;
        if (job_is(b, p) && j->kind == 1) {
            memcpy(j->bond.key, p + 6, 16);
            j->bond.key_type = p[22];
            j->have_key = 1;
        } else if (b->ops.bond_load && b->ops.bond_load(b->ops.up, p, &bd) == 0) {
            // A paired device's key changed (a key refresh): kept.
            memcpy(bd.key, p + 6, 16);
            bd.key_type = p[22];
            if (b->ops.bond_save) b->ops.bond_save(b->ops.up, &bd);
        }
        return;

    case HCI_EV_SSP_COMPLETE:           // status, addr
        if (n >= 7 && p[0] && job_is(b, p + 1)) {
            snprintf(t, sizeof t, "pairing refused (error 0x%02x)", p[0]);
            job_fail(b, t);
        }
        return;

    case HCI_EV_AUTH_COMPLETE:          // status, handle
        if (n < 3) return;
        c = by_handle(b, (uint16_t)(LE16(p + 1) & 0x0fff));
        if (!c) return;
        if (p[0]) {
            if (job_is(b, c->addr)) {
                snprintf(t, sizeof t, "authentication failed (error 0x%02x%s)", p[0],
                         p[0] == 0x05 ? ": wrong passkey?" : "");
                job_fail(b, t);
            } else if (c->bonded && (p[0] == 0x05 || p[0] == 0x06)) {
                sayf_addr(b, HOST_SAY_FAILED, "bt: ", c->addr,
                          " no longer knows this pairing: pair it again");
            }
            return;
        }
        c->authed = 1;
        if (job_is(b, c->addr) && j->conn == conn_index(b, c)) job_next(b);
        else if (!c->encrypted) {
            put16(d, c->handle);
            d[2] = 1;
            hci_cmd(b->hci, HCI_SET_CONN_ENCRYPTION, d, 3);
        }
        return;

    case HCI_EV_ENCRYPT_CHANGE:         // status, handle, on
        if (n < 4) return;
        c = by_handle(b, (uint16_t)(LE16(p + 1) & 0x0fff));
        if (!c) return;
        if (c->le) { le_encrypted(b, c, p[0], p[3]); return; }
        if (p[0] || !p[3]) {
            if (job_is(b, c->addr)) job_fail(b, "encryption refused");
            return;
        }
        c->encrypted = 1;
        if (job_is(b, c->addr) && j->conn == conn_index(b, c)) job_next(b);
        else hid_check(b, c);
        return;

    default:
        return;
    }
}

static void done_cb(void *up, uint16_t op, uint8_t st, const uint8_t *r, int n)
{
    host_t *b = up;
    host_job_t *j = &b->job;
    char t[64];
    (void)r; (void)n;
    if (!st) return;
    le_refused(b, op, st);
    // A command of a job refused outright.
    if (!j->kind || j->le) return;
    if (op == HCI_CREATE_CONN || op == HCI_AUTH_REQUESTED || op == HCI_SET_CONN_ENCRYPTION) {
        host_conn_t *c = by_addr(b, j->addr);
        if (op == HCI_CREATE_CONN && c && c->state == C_PAGING) c->state = C_FREE;
        snprintf(t, sizeof t, "the controller refused (0x%04x: 0x%02x)", op, st);
        job_fail(b, t);
        retry_more(b);
    }
}

// -- the API --

void host_init(host_t *b, hci_t *h, const host_ops_t *ops)
{
    int k;
    memset(b, 0, sizeof *b);
    b->hci = h;
    b->ops = *ops;
    for (k = 0; k < HOST_MAX_CONN; k++) { b->conn[k].ctrl = b->conn[k].intr = -1; }
    l2_init(&b->l2);
    b->l2.send = l2_send_cb;
    b->l2.accept = l2_accept_cb;
    b->l2.opened = l2_opened_cb;
    b->l2.closed = l2_closed_cb;
    b->l2.data = l2_data_cb;
    b->l2.up = b;
    h->up = b;
    h->on_event = event_cb;
    h->on_done = done_cb;
    h->on_acl = acl_cb;
    le_init(b);
}

void host_down(host_t *b)
{
    int k;
    for (k = 0; k < HOST_MAX_CONN; k++) {
        host_conn_t *c = &b->conn[k];
        if (c->state == C_FREE) continue;
        if (c->hid_up) release_all(b, c);
        c->state = C_FREE;
        c->ctrl = c->intr = -1;
        c->hid_up = 0;
    }
    l2_init(&b->l2);
    if (b->job.kind) job_end(b, 0, "the dongle went away");
    b->nretry = 0;
    le_down(b);
}

// BR/EDR bonds only: LE devices are connected when they advertise.
void host_reconnect_all(host_t *b)
{
    uint8_t list[BT_BONDS_MAX][6];
    bt_bond_t bd;
    int n = 0, k;
    if (b->ops.bond_list) n = b->ops.bond_list(b->ops.up, list, BT_BONDS_MAX);
    b->nretry = 0;
    for (k = 0; k < n; k++)
        if (b->ops.bond_load(b->ops.up, list[k], &bd) == 0 && !bd.le)
            memcpy(b->retry[b->nretry++], list[k], 6);
    retry_more(b);
}

int host_busy(const host_t *b)
{
    return b->job.kind != 0;
}

int host_pair(host_t *b, const uint8_t addr[6], uint8_t psrm, uint16_t clkoff, uint32_t cod)
{
    if (b->job.kind || b->hci->state != HCI_READY) return -1;
    sayf_addr(b, HOST_SAY_INFO, "pairing with ", addr, "");
    job_go(b, 1, addr, psrm, clkoff, cod);
    return 0;
}

int host_connect(host_t *b, const uint8_t addr[6])
{
    bt_bond_t bd;
    if (b->job.kind || b->hci->state != HCI_READY) return -1;
    if (!b->ops.bond_load || b->ops.bond_load(b->ops.up, addr, &bd) != 0) return -1;
    {
        host_conn_t *c = by_addr(b, addr);
        if (c && c->hid_up) return -1;
    }
    if (bd.le) {
        host_job_t *j = &b->job;
        memset(j, 0, sizeof *j);
        j->kind = 2;
        j->le = 1;
        j->addr_type = bd.addr_type;
        memcpy(j->addr, bd.addr, 6);
        j->cod = bd.cod;
        j->conn = -1;
        j->sdp = -1;
        j->until = b->hci->now + CONNECT_TIMEOUT_MS;
        le_job_go(b);
        return 0;
    }
    job_go(b, 2, addr, 1, 0, bd.cod);
    return 0;
}

int host_pair_le(host_t *b, const uint8_t addr[6], uint8_t addr_type, uint16_t appearance)
{
    host_job_t *j = &b->job;
    if (j->kind || b->hci->state != HCI_READY || !b->hci->info.le) return -1;
    sayf_addr(b, HOST_SAY_INFO, "pairing with ", addr, " (LE)");
    memset(j, 0, sizeof *j);
    j->kind = 1;
    j->le = 1;
    j->addr_type = addr_type;
    memcpy(j->addr, addr, 6);
    j->cod = appearance;
    j->conn = -1;
    j->sdp = -1;
    j->until = b->hci->now + PAIR_TIMEOUT_MS;
    j->bond.magic = BT_BOND_MAGIC;
    memcpy(j->bond.addr, addr, 6);
    j->bond.addr_type = addr_type;
    j->bond.le = 1;
    j->bond.cod = appearance;
    le_job_go(b);
    return 0;
}

int host_cancel(host_t *b)
{
    host_job_t *j = &b->job;
    if (!j->kind) return -1;
    if (j->le) le_cancel(b);
    else if (j->step == J_CONNECT) hci_cmd(b->hci, HCI_CREATE_CONN_CANCEL, j->addr, 6);
    {
        host_conn_t *c = by_addr(b, j->addr);
        if (c && c->state == C_PAGING && !j->le) c->state = C_FREE;
    }
    job_fail(b, "cancelled");
    return 0;
}

int host_disconnect(host_t *b, const uint8_t addr[6])
{
    host_conn_t *c = by_addr(b, addr);
    uint8_t d[3];
    if (!c || c->state != C_UP) return -1;
    put16(d, c->handle);
    d[2] = 0x13;                        // remote user terminated
    return hci_cmd(b->hci, HCI_DISCONNECT, d, 3);
}

int host_forget(host_t *b, const uint8_t addr[6])
{
    host_conn_t *c = by_addr(b, addr);
    bt_bond_t bd;
    int had = b->ops.bond_load && b->ops.bond_load(b->ops.up, addr, &bd) == 0;
    if (c && c->state == C_UP) {
        if (c->ctrl >= 0 && b->l2.ch[c->ctrl].state == L2_OPEN) {
            uint8_t m = HIDP_CONTROL | HIDP_UNPLUG;
            l2_send(&b->l2, c->ctrl, &m, 1);
        }
        c->bonded = 0;
        host_disconnect(b, addr);
    }
    if (had && b->ops.bond_forget) b->ops.bond_forget(b->ops.up, addr);
    return had ? 0 : -1;
}

void host_step(host_t *b)
{
    host_job_t *j = &b->job;
    b->l2.now = b->hci->now;
    l2_step(&b->l2);
    le_step(b);
    if (j->kind && (int32_t)(b->hci->now - j->until) >= 0) {
        host_conn_t *c = by_addr(b, j->addr);
        if (j->le) {
            // A connection still being made ends with its LE Connection
            // Complete (status 0x02) after the cancel; one waiting for
            // the scan to stop is simply dropped.
            le_cancel(b);
            if (c && c->state == C_PAGING && j->step == J_LE_WAIT) c->state = C_FREE;
        } else if (j->step == J_CONNECT) {
            hci_cmd(b->hci, HCI_CREATE_CONN_CANCEL, j->addr, 6);
            if (c && c->state == C_PAGING) c->state = C_FREE;
        }
        job_fail(b, j->kind == 1 ? "it took too long (was the passkey typed?)"
                                 : "it took too long");
        retry_more(b);
    }
}

// -- for le.c (hostpriv.h) --

void hp_say(host_t *b, int kind, const char *s) { say(b, kind, s); }
void hp_say_addr(host_t *b, int kind, const char *pre, const uint8_t *a, const char *post)
{
    sayf_addr(b, kind, pre, a, post);
}
host_conn_t *hp_by_handle(host_t *b, uint16_t hd) { return by_handle(b, hd); }
host_conn_t *hp_by_addr(host_t *b, const uint8_t *a) { return by_addr(b, a); }
host_conn_t *hp_conn_new(host_t *b, const uint8_t *a) { return conn_new(b, a); }
int  hp_job_is(const host_t *b, const uint8_t *a) { return job_is(b, a); }
void hp_job_end(host_t *b, int ok, const char *why) { job_end(b, ok, why); }
void hp_job_fail(host_t *b, const char *why) { job_fail(b, why); }
void hp_retry_more(host_t *b) { retry_more(b); }
void hp_hid_start(host_t *b, host_conn_t *c, const bt_bond_t *bd) { hid_start(b, c, bd); }
void hp_report(host_t *b, host_conn_t *c, const uint8_t *p, int n) { report(b, c, p, n); }
void hp_put16(uint8_t *p, uint16_t v) { put16(p, v); }

void hp_random(host_t *b, uint8_t *out, int n)
{
    int k;
    for (k = 0; k < n; k += 4) {
        uint32_t r = b->ops.random ? b->ops.random(b->ops.up) : 0x9e3779b9u * (uint32_t)(k + 1);
        int m = n - k < 4 ? n - k : 4, i;
        for (i = 0; i < m; i++) out[k + i] = (uint8_t)(r >> (8 * i));
    }
}
