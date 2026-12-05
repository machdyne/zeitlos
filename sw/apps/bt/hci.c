/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * The HCI layer of `bt`. See hci.h and docs/bluetooth.md.
 *
 * Written from the Bluetooth Core Specification, Vol 4 Part E. No other
 * host's code was read.
 *
 * -- One command at a time --
 *
 * A controller says how many commands it will take with each Command
 * Complete and Command Status event (Num_HCI_Command_Packets). This
 * layer never has more than one outstanding anyway: everything it does
 * is a sequence, each step depending on the answer to the last. So
 * there is one command waiting to go (out[]) and one awaiting its
 * answer (wait_op), and a command whose answer has not come in
 * HCI_CMD_TIMEOUT_MS is given up on as if it had failed.
 *
 * -- Commands nothing here sends --
 *
 * Some cheap dongles that call themselves CSR8510s are other chips,
 * and lock up or misbehave on a few commands their genuine namesake
 * takes: setting an event filter, the stored link key commands,
 * erroneous data reporting. None of those is needed here, so none is
 * ever sent, and there is nothing to detect. Link keys are kept by bt,
 * in flash (Phase 2), never in the controller.
 */

#include <string.h>
#include "hci.h"
#include "../../common/zusbbt.h"

#define LE16(p)     ((uint16_t)((p)[0] | ((p)[1] << 8)))

// -- sending --

// Commands: the queue's head goes when the controller has a credit and
// nothing is awaiting its answer.
static void pump(hci_t *h)
{
    uint8_t *c;
    uint16_t op;
    while (h->cq_n && !h->wait_op && h->credits) {
        c = h->cq[h->cq_head];
        op = LE16(c);
        if (h->send(h->ctx, Z_USBBT_CMD, c, h->cq_len[h->cq_head]) != 0) break;
        h->wait_op = op;
        h->wait_since = h->now;
        h->credits--;
        h->cq_head = (uint8_t)((h->cq_head + 1) % HCI_CMDQ);
        h->cq_n--;
    }
    // ACL: as many as the controller has buffers for, from the pool
    // of the head's link (BR/EDR or LE), in order.
    while (h->aq_n) {
        const uint8_t *a = h->aq[h->aq_head];
        uint16_t hd = (uint16_t)(LE16(a) & 0x0fff);
        uint16_t *pool;
        int k, slot = -1;
        for (k = 0; k < HCI_MAX_HANDLES; k++)
            if (h->acl_handle[k] == hd) { slot = k; break; }
        pool = slot >= 0 && h->acl_le[slot] && h->info.le_acl_num ? &h->le_free : &h->acl_free;
        if (!*pool) break;
        if (h->send(h->ctx, Z_USBBT_ACL, a, h->aq_len[h->aq_head]) != 0) break;
        (*pool)--;
        if (slot >= 0) h->acl_out[slot]++;
        h->aq_head = (uint8_t)((h->aq_head + 1) % HCI_ACLQ);
        h->aq_n--;
    }
}

static int issue(hci_t *h, uint16_t op, const uint8_t *params, int n)
{
    uint8_t *c;
    if (h->cq_n >= HCI_CMDQ || n > 255) { h->cq_lost++; return -1; }
    c = h->cq[(h->cq_head + h->cq_n) % HCI_CMDQ];
    c[0] = (uint8_t)op;
    c[1] = (uint8_t)(op >> 8);
    c[2] = (uint8_t)n;
    if (n) memcpy(c + 3, params, (size_t)n);
    h->cq_len[(h->cq_head + h->cq_n) % HCI_CMDQ] = (uint16_t)(3 + n);
    h->cq_n++;
    pump(h);
    return 0;
}

static void issue0(hci_t *h, uint16_t op)
{
    issue(h, op, NULL, 0);
}

int hci_cmd(hci_t *h, uint16_t op, const uint8_t *params, int n)
{
    if (h->state == HCI_DOWN || h->state == HCI_FAILED) return -1;
    return issue(h, op, params, n);
}

// -- ACL --

static int handle_slot(hci_t *h, uint16_t hd)
{
    int k, fr = -1;
    for (k = 0; k < HCI_MAX_HANDLES; k++) {
        if (h->acl_handle[k] == hd) return k;
        if (h->acl_handle[k] == 0xffff && fr < 0) fr = k;
    }
    if (fr >= 0) { h->acl_handle[fr] = hd; h->acl_out[fr] = 0; h->acl_le[fr] = 0; }
    return fr;
}

void hci_acl_link(hci_t *h, uint16_t handle, int le)
{
    int k = handle_slot(h, handle);
    if (k >= 0) { h->acl_out[k] = 0; h->acl_le[k] = (uint8_t)(le ? 1 : 0); }
}

int hci_acl_send(hci_t *h, uint16_t handle, const uint8_t *pdu, int len)
{
    int slot = handle_slot(h, handle);
    int lim = slot >= 0 && h->acl_le[slot] && h->info.le_acl_len ? h->info.le_acl_len
                                                                    : h->info.acl_len;
    int piece = lim && lim < HCI_ACL_OUT_MAX ? lim : HCI_ACL_OUT_MAX;
    int pieces = (len + piece - 1) / piece, done = 0, k;
    // The first piece's boundary flag. On an LE link only 00 (not
    // automatically flushable) is allowed from the host: a controller
    // may count a 10 as sent and drop it, as the CSR8510 clone does --
    // the K06's Pairing Request never got there (2026-12-05).
    uint16_t start = slot >= 0 && h->acl_le[slot] ? HCI_PB_START_LE : HCI_PB_START;
    if (h->state != HCI_READY || len <= 0) return -1;
    if (pieces > HCI_ACLQ - h->aq_n) { h->aq_lost++; return -1; }
    for (k = 0; k < pieces; k++) {
        int i = (h->aq_head + h->aq_n) % HCI_ACLQ, n = len - done;
        uint8_t *a = h->aq[i];
        uint16_t w = (uint16_t)((handle & 0x0fff) |
                                ((k ? HCI_PB_CONT : start) << 12));
        if (n > piece) n = piece;
        a[0] = (uint8_t)w;
        a[1] = (uint8_t)(w >> 8);
        a[2] = (uint8_t)n;
        a[3] = (uint8_t)(n >> 8);
        memcpy(a + 4, pdu + done, (size_t)n);
        h->aq_len[i] = (uint16_t)(4 + n);
        h->aq_n++;
        done += n;
    }
    pump(h);
    return 0;
}

void hci_acl_in(hci_t *h, const uint8_t *p, int len)
{
    uint16_t w, n;
    if (len < 4 || !h->on_acl) return;
    w = LE16(p);
    n = LE16(p + 2);
    if (n > len - 4) return;
    h->on_acl(h->up, (uint16_t)(w & 0x0fff), (uint8_t)((w >> 12) & 3), p + 4, n);
}

void hci_acl_forget(hci_t *h, uint16_t handle)
{
    int k, i, n;
    for (k = 0; k < HCI_MAX_HANDLES; k++) {
        if (h->acl_handle[k] != handle) continue;
        // The controller frees a connection's buffers when it goes.
        if (h->acl_le[k] && h->info.le_acl_num) h->le_free = (uint16_t)(h->le_free + h->acl_out[k]);
        else h->acl_free = (uint16_t)(h->acl_free + h->acl_out[k]);
        h->acl_handle[k] = 0xffff;
        h->acl_out[k] = 0;
    }
    // What still waits for it here is dropped (kept in order otherwise).
    n = h->aq_n;
    for (i = 0; i < n; i++) {
        int at = h->aq_head;
        uint8_t keep[4 + HCI_ACL_OUT_MAX];
        uint16_t kl = h->aq_len[at];
        int mine = (LE16(h->aq[at]) & 0x0fff) == handle;
        memcpy(keep, h->aq[at], kl);
        h->aq_head = (uint8_t)((h->aq_head + 1) % HCI_ACLQ);
        h->aq_n--;
        if (!mine) {
            int j = (h->aq_head + h->aq_n) % HCI_ACLQ;
            memcpy(h->aq[j], keep, kl);
            h->aq_len[j] = kl;
            h->aq_n++;
        }
    }
}

static void completed(hci_t *h, const uint8_t *p, int n)
{
    int num, k, j;
    if (n < 1) return;
    num = p[0];
    for (k = 0; k < num && 1 + 4 * k + 4 <= n; k++) {
        uint16_t hd = (uint16_t)(LE16(p + 1 + 4 * k) & 0x0fff);
        uint16_t c = LE16(p + 3 + 4 * k);
        for (j = 0; j < HCI_MAX_HANDLES; j++) {
            if (h->acl_handle[j] != hd) continue;
            if (c > h->acl_out[j]) c = h->acl_out[j];
            h->acl_out[j] = (uint16_t)(h->acl_out[j] - c);
            if (h->acl_le[j] && h->info.le_acl_num) h->le_free = (uint16_t)(h->le_free + c);
            else h->acl_free = (uint16_t)(h->acl_free + c);
        }
    }
}

// -- bringing a controller up --

// The steps, in order. Each is sent when the one before has been
// answered, whatever the answer: a controller that refuses to tell its
// name is still usable. Only Reset must succeed.
enum {
    I_RESET, I_VERSION, I_BDADDR, I_BUFSIZE, I_FEATURES, I_COMMANDS,
    I_NAME, I_EVMASK, I_EVMASK_LESS, I_LE_BUFSIZE, I_LE_EVMASK, I_LE_EVMASK_LESS,
    // being a host others connect to (Phase 2)
    I_SSP, I_COD, I_SETNAME, I_PAGE_TO, I_POLICY, I_SCAN_EN, I_DONE,
    // vendor firmware, after I_VERSION when wanted
    I_FW_ROM, I_FW_DL
};

static void put64(uint8_t *b, uint32_t lo, uint32_t hi)
{
    int k;
    for (k = 0; k < 4; k++) {
        b[k] = (uint8_t)(lo >> (8 * k));
        b[4 + k] = (uint8_t)(hi >> (8 * k));
    }
}

static void init_send(hci_t *h)
{
    uint8_t b[8];
    switch (h->init_step) {
    case I_RESET:     issue0(h, HCI_RESET); break;
    case I_VERSION:   issue0(h, HCI_READ_LOCAL_VERSION); break;
    case I_BDADDR:    issue0(h, HCI_READ_BD_ADDR); break;
    case I_BUFSIZE:   issue0(h, HCI_READ_BUFFER_SIZE); break;
    case I_FEATURES:  issue0(h, HCI_READ_LOCAL_FEATURES); break;
    case I_COMMANDS:  issue0(h, HCI_READ_LOCAL_COMMANDS); break;
    case I_NAME:      issue0(h, HCI_READ_LOCAL_NAME); break;
    case I_EVMASK:
        // Every event up to LE Meta (0x3e): bit n-1 is event n. The
        // default mask leaves out what a scan and pairing need --
        // Extended Inquiry Result (0x2f), the Secure Simple Pairing
        // events (0x31-0x3d), LE Meta (0x3e).
        put64(b, 0xffffffffu, 0x3fffffffu);
        issue(h, HCI_SET_EVENT_MASK, b, 8);
        break;
    case I_EVMASK_LESS:
        // Refused (a controller older than LE): every event to 0x3d.
        put64(b, 0xffffffffu, 0x1fffffffu);
        issue(h, HCI_SET_EVENT_MASK, b, 8);
        break;
    case I_LE_BUFSIZE: issue0(h, HCI_LE_READ_BUFFER_SIZE); break;
    case I_LE_EVMASK:
        // Connection Complete, Advertising Report, Connection Update
        // Complete, Remote Features, LTK Request; and if the controller
        // has them, the Remote Connection Parameter Request (4.1) and
        // the two P-256 events (4.2).
        put64(b, 0x0000003fu | (h->info.le_p256 ? 0x180u : 0), 0);
        issue(h, HCI_LE_SET_EVENT_MASK, b, 8);
        break;
    case I_LE_EVMASK_LESS:              // refused: the 4.0 default
        put64(b, 0x0000001fu, 0);
        issue(h, HCI_LE_SET_EVENT_MASK, b, 8);
        break;
    case I_SSP:                         // Secure Simple Pairing on
        b[0] = 1;
        issue(h, HCI_WRITE_SSP_MODE, b, 1);
        break;
    case I_COD:
        b[0] = (uint8_t)HCI_OUR_COD;
        b[1] = (uint8_t)(HCI_OUR_COD >> 8);
        b[2] = (uint8_t)(HCI_OUR_COD >> 16);
        issue(h, HCI_WRITE_CLASS_OF_DEVICE, b, 3);
        break;
    case I_SETNAME: {
        uint8_t nm[248];
        memset(nm, 0, sizeof nm);
        memcpy(nm, HCI_OUR_NAME, sizeof HCI_OUR_NAME - 1);
        issue(h, HCI_WRITE_LOCAL_NAME, nm, 248);
        break;
    }
    case I_PAGE_TO:                     // 5.12 s to reach a device
        b[0] = 0x00; b[1] = 0x20;
        issue(h, HCI_WRITE_PAGE_TIMEOUT, b, 2);
        break;
    case I_POLICY:                      // role switch and sniff allowed
        b[0] = 0x05; b[1] = 0x00;
        issue(h, HCI_WRITE_LINK_POLICY_DEF, b, 2);
        break;
    case I_SCAN_EN:
        // Page scan: a paired keyboard can connect to us when a key is
        // pressed. Not inquiry scan -- nothing needs to find this host.
        b[0] = 0x02;
        issue(h, HCI_WRITE_SCAN_ENABLE, b, 1);
        break;
    case I_FW_ROM:
        issue0(h, h->fw->rom_op);
        break;
    case I_FW_DL: {
        uint8_t f[256];
        int n = h->fw->frag(h->fw_up, h->fw_k, f);
        if (n < 0 || n > 255) {             // the file went away under us
            h->info.fw = HCI_FW_FAILED;
            if (h->fw->done) h->fw->done(h->fw_up, 0);
            h->init_step = I_RESET;
            issue0(h, HCI_RESET);
            break;
        }
        issue(h, h->fw->dl_op, f, n);
        break;
    }
    default:
        h->state = HCI_READY;
        break;
    }
}

static void copy_name(char *dst, int cap, const uint8_t *src, int n)
{
    int k;
    for (k = 0; k < n && k < cap - 1 && src[k]; k++)
        dst[k] = (src[k] >= 0x20 && src[k] < 0x7f) || src[k] >= 0x80 ? (char)src[k] : '?';
    dst[k] = 0;
}

static void init_done(hci_t *h, uint8_t st, const uint8_t *r, int n)
{
    hci_info_t *in = &h->info;
    uint8_t step = h->init_step;

    switch (step) {
    case I_RESET:
        if (st) { h->state = HCI_FAILED; return; }
        break;
    case I_VERSION:
        if (!st && n >= 8) {
            in->hci_ver = r[0];
            in->hci_rev = LE16(r + 1);
            in->lmp_ver = r[3];
            in->manuf = LE16(r + 4);
            in->lmp_sub = LE16(r + 6);
            in->got |= HCI_GOT_VERSION;
            // Firmware wanted first?
            if (h->fw && !h->fw_tried && h->fw->check(h->fw_up, in)) {
                h->fw_tried = 1;
                h->init_step = I_FW_ROM;
                init_send(h);
                return;
            }
        }
        break;
    case I_FW_ROM: {
        int frags = st || n < 1 ? -100 : h->fw->begin(h->fw_up, r[0]);
        if (!st && n >= 1) in->fw_rom = r[0];
        if (frags <= 0) {
            // Not loaded: on with the ROM as it is.
            in->fw = (int8_t)(frags < 0 && frags > -100 ? frags : HCI_FW_FAILED);
            h->init_step = I_BDADDR;
            init_send(h);
            return;
        }
        h->fw_n = (uint16_t)frags;
        h->fw_k = 0;
        h->init_step = I_FW_DL;
        init_send(h);
        return;
    }
    case I_FW_DL:
        if (st) {
            in->fw = HCI_FW_FAILED;
            if (h->fw->done) h->fw->done(h->fw_up, 0);
            h->init_step = I_RESET;         // start again, as the ROM
            init_send(h);
            return;
        }
        if (++h->fw_k < h->fw_n) { init_send(h); return; }
        // All of it: brought up again, now with the patch.
        in->fw = HCI_FW_LOADED;
        if (h->fw->done) h->fw->done(h->fw_up, 1);
        h->init_step = I_RESET;
        init_send(h);
        return;
    case I_BDADDR:
        if (!st && n >= 6) { memcpy(in->bdaddr, r, 6); in->got |= HCI_GOT_BDADDR; }
        break;
    case I_BUFSIZE:
        if (!st && n >= 7) {
            in->acl_len = LE16(r);
            in->sco_len = r[2];
            in->acl_num = LE16(r + 3);
            in->sco_num = LE16(r + 5);
            in->got |= HCI_GOT_BUFSIZE;
        }
        // Not answered: one buffer of the smallest size any controller
        // has (27 bytes), so ACL still goes, slowly.
        if (!in->acl_len) in->acl_len = 27;
        if (!in->acl_num) in->acl_num = 1;
        h->acl_free = in->acl_num;
        break;
    case I_FEATURES:
        if (!st && n >= 8) { memcpy(in->features, r, 8); in->got |= HCI_GOT_FEATURES; }
        break;
    case I_COMMANDS:
        if (!st && n >= 64) { memcpy(in->commands, r, 64); in->got |= HCI_GOT_COMMANDS; }
        // Supported Commands octet 34, bits 1 and 2 (Vol 4 Part E, 6.27).
        in->le_p256 = (in->commands[34] & 0x06) == 0x06;
        break;
    case I_NAME:
        if (!st && n >= 1) { copy_name(in->name, sizeof in->name, r, n); in->got |= HCI_GOT_NAME; }
        break;
    case I_EVMASK:
        in->event_mask_full = !st;
        h->init_step = (uint8_t)(st ? I_EVMASK_LESS : I_LE_BUFSIZE);
        init_send(h);
        return;
    case I_LE_BUFSIZE:
        // Answered: an LE controller. Unknown Command (0x01): not one.
        in->le = !st;
        if (!st && n >= 3) { in->le_acl_len = LE16(r); in->le_acl_num = r[2]; }
        h->le_free = in->le_acl_num;
        if (!in->le) { h->init_step = I_SSP; init_send(h); return; }
        break;
    case I_LE_EVMASK:
        in->le_evmask_full = !st;
        h->init_step = (uint8_t)(st ? I_LE_EVMASK_LESS : I_SSP);
        init_send(h);
        return;
    case I_SSP:
        in->ssp = !st;
        break;
    case I_SCAN_EN:
        in->page_scan = !st;
        break;
    }
    h->init_step++;
    init_send(h);
}

void hci_start(hci_t *h)
{
    h->state = HCI_INIT;
    h->credits = 1;             // a controller takes one command after power-up
    h->wait_op = 0;
    h->init_step = I_RESET;
    h->hw_error = 0;
    h->cq_n = h->aq_n = 0;
    h->acl_free = 0;
    h->le_free = 0;
    h->bg_on = h->bg_busy = 0;
    h->fw_tried = 0;
    for (int k = 0; k < HCI_MAX_HANDLES; k++) { h->acl_handle[k] = 0xffff; h->acl_out[k] = 0; }
    memset(&h->info, 0, sizeof h->info);
    memset(&h->scan, 0, sizeof h->scan);
    init_send(h);
}

void hci_down(hci_t *h)
{
    h->state = HCI_DOWN;
    h->wait_op = 0;
    h->cq_n = h->aq_n = 0;
    if (h->scan.state != SCAN_IDLE) h->scan.state = SCAN_DONE;
}

// -- scanning --

static hci_dev_t *dev_find(hci_t *h, const uint8_t *addr, uint8_t le)
{
    hci_scan_t *s = &h->scan;
    int k;
    for (k = 0; k < s->n; k++)
        if (s->dev[k].le == le && !memcmp(s->dev[k].addr, addr, 6)) return &s->dev[k];
    if (s->n >= HCI_SCAN_MAX) { s->lost++; return NULL; }
    memset(&s->dev[s->n], 0, sizeof s->dev[0]);
    memcpy(s->dev[s->n].addr, addr, 6);
    s->dev[s->n].le = le;
    s->dev[s->n].rssi = 127;
    return &s->dev[s->n++];
}

// Extended inquiry response and advertising data have one format: a
// length (of what follows), a type, the data (Core Vol 3 Part C, 8 and
// 11). What a scan shows: names, the LE flags, the appearance.
static void ad_parse(hci_dev_t *d, const uint8_t *p, int n)
{
    int i = 0;
    while (i < n) {
        int len = p[i], t;
        if (len == 0 || i + 1 + len > n) break;
        t = p[i + 1];
        if ((t == 0x09 || (t == 0x08 && d->name_src < 2)) && d->name_src < 3) {
            copy_name(d->name, HCI_NAME_MAX, p + i + 2, len - 1);
            d->name_src = t == 0x09 ? 2 : 1;
        } else if (t == 0x01 && len >= 2) {
            d->flags = p[i + 2];
        } else if (t == 0x19 && len >= 3) {
            d->appearance = LE16(p + i + 2);
        }
        i += 1 + len;
    }
}

static void inquiry_result(hci_t *h, uint8_t code, const uint8_t *p, int n)
{
    int num, k, sz;
    if (n < 1) return;
    num = p[0];
    p++; n--;
    // One response per event in practice; more are taken as consecutive
    // records. Inquiry Result: address, page scan repetition mode, two
    // reserved, class, clock offset. With RSSI: one reserved, and RSSI
    // after the clock offset. Extended: as with RSSI, then 240 bytes of
    // extended inquiry response, and always one.
    sz = 14;
    for (k = 0; k < num && n >= sz; k++, p += sz, n -= sz) {
        hci_dev_t *d = dev_find(h, p, 0);
        h->scan.inq_results++;
        if (!d) continue;
        d->psrm = p[6];
        if (code == HCI_EV_INQUIRY_RESULT) {
            d->cod = (uint32_t)p[9] | ((uint32_t)p[10] << 8) | ((uint32_t)p[11] << 16);
            d->clkoff = (uint16_t)(LE16(p + 12) | 0x8000);
        } else {
            d->cod = (uint32_t)p[8] | ((uint32_t)p[9] << 8) | ((uint32_t)p[10] << 16);
            d->clkoff = (uint16_t)(LE16(p + 11) | 0x8000);
            d->rssi = (int8_t)p[13];
            if (code == HCI_EV_EXT_INQUIRY_RESULT) {
                ad_parse(d, p + 14, n - 14);
                return;
            }
        }
    }
}

static void adv_report(hci_t *h, const uint8_t *p, int n)
{
    int num, k;
    if (n < 1) return;
    num = p[0];
    p++; n--;
    for (k = 0; k < num && n >= 10; k++) {
        int dl = p[8];
        hci_dev_t *d;
        if (n < 10 + dl) break;
        h->scan.adv_reports++;
        d = dev_find(h, p + 2, 1);
        if (d) {
            d->addr_type = p[1];
            ad_parse(d, p + 9, dl);
            d->rssi = (int8_t)p[9 + dl];
        }
        p += 10 + dl;
        n -= 10 + dl;
    }
}

// The next device to ask its name, from name_at on: BR/EDR, found by
// the inquiry without one. At most six are asked; each can take the
// controller's page timeout (about 5 s) if the device has gone.
static int next_name(hci_t *h)
{
    hci_scan_t *s = &h->scan;
    int asked = 0, k;
    for (k = 0; k < s->name_at && k < s->n; k++)
        if (!s->dev[k].le && s->dev[k].name_src == 3) asked++;
    for (k = s->name_at; k < s->n && asked < 6; k++)
        if (!s->dev[k].le && !s->dev[k].name_src) return k;
    return -1;
}

static void names_next(hci_t *h)
{
    hci_scan_t *s = &h->scan;
    int k = s->stopping ? -1 : next_name(h);
    uint8_t b[10];
    if (k < 0) { s->state = SCAN_DONE; return; }
    s->name_at = (uint8_t)k;
    memcpy(b, s->dev[k].addr, 6);
    b[6] = s->dev[k].psrm;
    b[7] = 0;
    b[8] = (uint8_t)s->dev[k].clkoff;
    b[9] = (uint8_t)(s->dev[k].clkoff >> 8);
    s->dev[k].name_src = 3;             // asked, whatever the answer
    s->until = h->now + 7000;
    s->state = SCAN_NAMES;
    issue(h, HCI_REMOTE_NAME_REQ, b, 10);
}

static void le_begin(hci_t *h)
{
    if (h->scan.stopping) { h->scan.name_at = 0; names_next(h); return; }
    // Active (scan requests, so the reply's name comes too), every
    // 60 ms for 30 ms, from the controller's public address, all.
    static const uint8_t prm[7] = { 0x01, 0x60, 0x00, 0x30, 0x00, 0x00, 0x00 };
    if (!h->info.le) { h->scan.name_at = 0; names_next(h); return; }
    h->scan.state = SCAN_LE_PARAMS;
    issue(h, HCI_LE_SET_SCAN_PARAMS, prm, 7);
}

static void scan_done(hci_t *h, uint16_t op, uint8_t st)
{
    hci_scan_t *s = &h->scan;
    uint8_t b[5];

    switch (s->state) {
    case SCAN_INQ_MODE:
        if (op != HCI_WRITE_INQUIRY_MODE) return;
        if (st && s->try_mode > 0) {
            s->try_mode--;
            b[0] = s->try_mode;
            issue(h, HCI_WRITE_INQUIRY_MODE, b, 1);
            return;
        }
        h->info.inq_mode = st ? 0 : s->try_mode;
        // GIAC (0x9e8b33), the inquiry length in units of 1.28 s, as
        // many responses as come.
        b[0] = 0x33; b[1] = 0x8b; b[2] = 0x9e;
        b[3] = (uint8_t)((s->secs * 100 + 127) / 128);
        if (b[3] < 1) b[3] = 1;
        if (b[3] > 0x30) b[3] = 0x30;
        b[4] = 0;
        s->state = SCAN_INQ;
        s->until = s->stopping ? h->now : h->now + (uint32_t)b[3] * 1280u + 3000u;
        issue(h, HCI_INQUIRY, b, 5);
        break;
    case SCAN_INQ:
        if (op == HCI_INQUIRY) {
            s->inq_status = st;
            if (st) le_begin(h);    // refused: on to LE
        } else if (op == HCI_INQUIRY_CANCEL) {
            le_begin(h);
        }
        break;
    case SCAN_LE_PARAMS:
        if (op != HCI_LE_SET_SCAN_PARAMS) return;
        if (st) { s->name_at = 0; names_next(h); return; }
        b[0] = 1; b[1] = 1;             // on, duplicates filtered
        s->state = SCAN_LE_ON;
        issue(h, HCI_LE_SET_SCAN_ENABLE, b, 2);
        break;
    case SCAN_LE_ON:
        if (op != HCI_LE_SET_SCAN_ENABLE) return;
        if (st) { s->name_at = 0; names_next(h); return; }
        s->le_ok = 1;
        s->state = SCAN_LE_RUN;
        s->until = s->stopping ? h->now : h->now + (uint32_t)s->secs * 1000u;
        break;
    case SCAN_LE_OFF:
        if (op != HCI_LE_SET_SCAN_ENABLE) return;
        s->name_at = 0;
        names_next(h);
        break;
    case SCAN_NAMES:
        // Remote_Name_Request answers with a Command Status; the name
        // comes in its own event. Refused: on to the next.
        if (op == HCI_REMOTE_NAME_REQ && st) { s->name_at++; names_next(h); }
        else if (op == HCI_REMOTE_NAME_CANCEL) { s->name_at++; names_next(h); }
        break;
    }
}

int hci_scan_start(hci_t *h, int secs)
{
    hci_scan_t *s = &h->scan;
    uint8_t b[1];
    if (h->state != HCI_READY) return -1;
    if (s->state != SCAN_IDLE && s->state != SCAN_DONE) return -1;
    if (secs < 1) secs = 1;
    if (secs > 30) secs = 30;
    // The background scan stops first: one LE scan at a time.
    if (h->bg_on || h->bg_busy) {
        static const uint8_t off[2] = { 0, 0 };
        // A background command still out is answered first, and taken
        // as this one's (bg_done, state 3): the scan ends off either way.
        issue(h, HCI_LE_SET_SCAN_ENABLE, off, 2);
        h->bg_busy = 3;
    }
    memset(s, 0, sizeof *s);
    s->secs = (uint8_t)secs;
    s->started = h->now;
    s->try_mode = 2;                // extended inquiry response, with RSSI
    s->state = SCAN_INQ_MODE;
    b[0] = 2;
    issue(h, HCI_WRITE_INQUIRY_MODE, b, 1);
    return 0;
}

int hci_scan_done(const hci_t *h)
{
    return h->scan.state == SCAN_DONE;
}

void hci_scan_stop(hci_t *h)
{
    hci_scan_t *s = &h->scan;
    if (s->state == SCAN_IDLE || s->state == SCAN_DONE) return;
    s->stopping = 1;
    if (s->until) s->until = h->now;
}

void hci_bg_scan(hci_t *h, int on)
{
    h->bg_want = (uint8_t)(on ? 1 : 0);
}

static int scanning(const hci_t *h)
{
    return h->scan.state != SCAN_IDLE && h->scan.state != SCAN_DONE;
}

// The background scan, made to match what is wanted, a command at a
// time: parameters then enable, or disable.
static void bg_step(hci_t *h)
{
    // Passive, every 160 ms for 30 ms: a paired keyboard advertising
    // to be reconnected is seen within a second or two.
    static const uint8_t prm[7] = { 0x00, 0x00, 0x01, 0x30, 0x00, 0x00, 0x00 };
    uint8_t b[2];
    if (h->state != HCI_READY || h->bg_busy || !h->info.le || scanning(h)) return;
    if (h->bg_want && !h->bg_on) {
        h->bg_busy = 1;
        issue(h, HCI_LE_SET_SCAN_PARAMS, prm, 7);
    } else if (!h->bg_want && h->bg_on) {
        h->bg_busy = 3;
        b[0] = 0; b[1] = 0;
        issue(h, HCI_LE_SET_SCAN_ENABLE, b, 2);
    }
}

static void bg_done(hci_t *h, uint16_t op, uint8_t st)
{
    uint8_t b[2];
    if (h->bg_busy == 1 && op == HCI_LE_SET_SCAN_PARAMS) {
        if (st || !h->bg_want || scanning(h)) { h->bg_busy = 0; return; }
        h->bg_busy = 2;
        b[0] = 1; b[1] = 1;
        issue(h, HCI_LE_SET_SCAN_ENABLE, b, 2);
    } else if (h->bg_busy == 2 && op == HCI_LE_SET_SCAN_ENABLE) {
        h->bg_busy = 0;
        h->bg_on = !st;
    } else if (h->bg_busy == 3 && op == HCI_LE_SET_SCAN_ENABLE) {
        h->bg_busy = 0;
        h->bg_on = 0;
    }
}

// -- events --

static int scan_op(uint16_t op)
{
    return op == HCI_WRITE_INQUIRY_MODE || op == HCI_INQUIRY ||
           op == HCI_INQUIRY_CANCEL || op == HCI_LE_SET_SCAN_PARAMS ||
           op == HCI_LE_SET_SCAN_ENABLE || op == HCI_REMOTE_NAME_REQ ||
           op == HCI_REMOTE_NAME_CANCEL;
}

static void cmd_answered(hci_t *h, uint16_t op, uint8_t st, const uint8_t *r, int n)
{
    if (!op || op != h->wait_op) return;    // not ours: a NOP, a stale answer
    h->wait_op = 0;
    if (h->state == HCI_READY && h->bg_busy &&
        (op == HCI_LE_SET_SCAN_PARAMS || op == HCI_LE_SET_SCAN_ENABLE)) {
        bg_done(h, op, st);
        return;
    }
    if (h->state == HCI_INIT) init_done(h, st, r, n);
    else if (h->state == HCI_READY && h->scan.state != SCAN_IDLE &&
             h->scan.state != SCAN_DONE && scan_op(op)) scan_done(h, op, st);
    else if (h->state == HCI_READY && h->on_done) h->on_done(h->up, op, st, r, n);
}

void hci_event(hci_t *h, const uint8_t *p, int len)
{
    uint8_t code;
    int n;
    if (len < 2) return;
    code = p[0];
    n = p[1];
    if (n > len - 2) n = len - 2;
    p += 2;
    h->events++;

    switch (code) {
    case HCI_EV_CMD_COMPLETE:
        if (n < 3) break;
        h->credits = p[0];
        // Return parameters start with the status, for every command
        // this sends.
        cmd_answered(h, LE16(p + 1), n >= 4 ? p[3] : 0, p + 4, n - 4);
        break;
    case HCI_EV_CMD_STATUS:
        if (n < 4) break;
        h->credits = p[1];
        cmd_answered(h, LE16(p + 2), p[0], NULL, 0);
        break;
    case HCI_EV_HW_ERROR:
        if (n >= 1) h->hw_error = p[0];
        break;
    case HCI_EV_INQUIRY_RESULT:
    case HCI_EV_INQUIRY_RESULT_RSSI:
    case HCI_EV_EXT_INQUIRY_RESULT:
        inquiry_result(h, code, p, n);
        break;
    case HCI_EV_INQUIRY_COMPLETE:
        if (h->scan.state == SCAN_INQ) le_begin(h);
        break;
    case HCI_EV_REMOTE_NAME:
        if (n >= 7 && h->scan.state == SCAN_NAMES) {
            hci_dev_t *d = &h->scan.dev[h->scan.name_at];
            if (!memcmp(d->addr, p + 1, 6)) {
                if (!p[0]) copy_name(d->name, HCI_NAME_MAX, p + 7, n - 7);
                h->scan.name_at++;
                names_next(h);
            }
        }
        break;
    case HCI_EV_NUM_COMPLETED:
        completed(h, p, n);
        break;
    case HCI_EV_LE_META:
        // Advertising reports are the scan's while one runs; every LE
        // event goes to the host layer too (connections, pairing, and
        // the background scan's reports).
        if (n >= 1 && p[0] == HCI_LE_ADV_REPORT && h->scan.state == SCAN_LE_RUN)
            adv_report(h, p + 1, n - 1);
        if (h->on_event && h->state == HCI_READY) h->on_event(h->up, code, p, n);
        break;
    default:
        // Connections and pairing: the host layer's. A Disconnection
        // Complete frees the connection's buffers here first.
        if (code == HCI_EV_DISCONN_COMPLETE && n >= 3 && !p[0])
            hci_acl_forget(h, (uint16_t)(LE16(p + 1) & 0x0fff));
        if (h->on_event && h->state == HCI_READY) h->on_event(h->up, code, p, n);
        else h->unknown++;
        break;
    }
    pump(h);
}

// -- time --

uint32_t hci_step(hci_t *h)
{
    hci_scan_t *s = &h->scan;
    uint32_t want = 0, left;
    uint8_t b[6];

    // A command unanswered too long: as if it had failed. During
    // bring-up a dead Reset is a dead controller.
    if (h->wait_op && h->now - h->wait_since >= HCI_CMD_TIMEOUT_MS) {
        uint16_t op = h->wait_op;
        h->timeouts++;
        h->credits = 1;
        if (h->state == HCI_INIT && h->init_step == I_RESET) {
            h->wait_op = 0;
            h->state = HCI_FAILED;
        } else {
            cmd_answered(h, op, 0xff, NULL, 0);
        }
    }
    pump(h);
    bg_step(h);

    if (h->state == HCI_READY && !h->wait_op && s->until &&
        (int32_t)(h->now - s->until) >= 0) {
        if (s->state == SCAN_INQ) {
            s->until = 0;
            issue0(h, HCI_INQUIRY_CANCEL);
        } else if (s->state == SCAN_LE_RUN) {
            s->until = 0;
            b[0] = 0; b[1] = 0;
            s->state = SCAN_LE_OFF;
            issue(h, HCI_LE_SET_SCAN_ENABLE, b, 2);
        } else if (s->state == SCAN_NAMES) {
            s->until = 0;
            memcpy(b, s->dev[s->name_at].addr, 6);
            issue(h, HCI_REMOTE_NAME_CANCEL, b, 6);
        }
    }

    if (h->wait_op) {
        left = HCI_CMD_TIMEOUT_MS - (h->now - h->wait_since);
        want = left ? left : 1;
    }
    if (s->until && (s->state == SCAN_INQ || s->state == SCAN_LE_RUN ||
                     s->state == SCAN_NAMES)) {
        left = (int32_t)(s->until - h->now) > 0 ? s->until - h->now : 1;
        if (!want || left < want) want = left;
    }
    if ((h->cq_n || (h->aq_n && h->acl_free)) && (!want || want > 10))
        want = 10;                      // the ring was full
    return want;
}

// -- names for numbers --

const char *hci_manufacturer(uint16_t id)
{
    // Bluetooth SIG company identifiers (Assigned Numbers), the ones
    // found in dongles and boards Zeitlos might meet.
    switch (id) {
    case 0x0002: return "Intel";
    case 0x000a: return "Qualcomm (CSR)";
    case 0x000f: return "Broadcom";
    case 0x001d: return "Qualcomm";
    case 0x0046: return "MediaTek";
    case 0x0059: return "Nordic Semiconductor";
    case 0x005d: return "Realtek";
    case 0x02e5: return "Espressif";
    default:     return NULL;
    }
}

const char *hci_version_name(uint8_t v)
{
    static const char *const names[] = {
        "1.0b", "1.1", "1.2", "2.0", "2.1", "3.0", "4.0", "4.1", "4.2",
        "5.0", "5.1", "5.2", "5.3", "5.4", "6.0"
    };
    return v < sizeof names / sizeof names[0] ? names[v] : "?";
}
