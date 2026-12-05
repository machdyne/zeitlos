/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bt's LE host (docs/bluetooth.md, "Phase 3"): connecting to LE
 * keyboards and mice, pairing with them (the Security Manager), and the
 * HID over GATT profile -- finding the HID service, reading its report
 * map, turning its reports' notifications on, and handing each report
 * to the HID host in host.c, as a Classic device's.
 *
 * Written from the Bluetooth Core Specification (Vol 3 Part H, the
 * Security Manager; Part F, ATT; Part G, GATT; Vol 3 Part A 4.20, the
 * LE signalling channel; Vol 4 Part E, the LE commands and events) and
 * the HID over GATT Profile 1.0. No other host's code was read.
 *
 * -- Pairing (host_pair_le) --
 *
 *   LE Create Connection            once the background scan is off
 *   Pairing Request                 display only; bonding, MITM, and
 *                                   Secure Connections if the controller
 *                                   has the P-256 commands; its identity
 *                                   and (legacy) its LTK, please
 *   Pairing Response                Passkey Entry for a keyboard (we
 *                                   show, it types), Just Works else
 *     legacy:  Confirm, Random both ways; STK = s1(); encrypt with it
 *     SC:      public keys; DHKey from the controller; Confirm, Random
 *              (twenty rounds of them with a passkey); DHKey Checks;
 *              LTK = f5(); encrypt with it
 *   its keys                        LTK, EDIV, Rand (legacy); IRK and
 *                                   identity address
 *   GATT                            MTU; its name; the HID service, its
 *                                   characteristics and their
 *                                   descriptors, each report's reference,
 *                                   the report map; notifications on
 *   the bond saved
 *
 * -- Coming back --
 *
 * An LE keyboard does not connect: it advertises, and waits to be
 * connected. So while a paired LE device is not connected, bt scans
 * passively in the background (hci_bg_scan), and when one of them
 * advertises -- by its address, or by a private address its IRK
 * resolves -- connects, encrypts with the kept key, and turns its
 * notifications on again. Nothing needs reading: the bond has the
 * report map and the handles.
 */

#include <stdio.h>
#include <string.h>
#include "hostpriv.h"
#include "smpcrypto.h"

#define LE16(p)     ((uint16_t)((p)[0] | ((p)[1] << 8)))

#define CID_ATT     0x0004
#define CID_LESIG   0x0005
#define CID_SMP     0x0006

#define OUR_MTU     185
#define SMP_TIMEOUT_MS  30000
#define ATT_TIMEOUT_MS  30000

// SMP opcodes (Vol 3 Part H, 3.3)
enum {
    SMP_PAIR_REQ = 0x01, SMP_PAIR_RSP, SMP_CONFIRM, SMP_RANDOM, SMP_FAILED,
    SMP_ENC_INFO, SMP_CENTRAL_ID, SMP_ID_INFO, SMP_ID_ADDR, SMP_SIGN_INFO,
    SMP_SEC_REQ, SMP_PUBKEY, SMP_DHKEY_CHECK, SMP_KEYPRESS
};
// failure reasons
#define SMP_E_PASSKEY       0x01
#define SMP_E_AUTH_REQ      0x03
#define SMP_E_CONFIRM       0x04
#define SMP_E_NOT_SUPP      0x05
#define SMP_E_KEY_SIZE      0x06
#define SMP_E_UNSPEC        0x08
#define SMP_E_DHKEY         0x0b

// where SMP is
enum {
    S_IDLE, S_WAIT_PK, S_REQ, S_PUBKEY, S_CONFIRM, S_RANDOM, S_WAIT_DH,
    S_CHECK, S_ENC, S_KEYS, S_DONE, S_ENC_BOND
};
// keys still to come
#define K_ENC       0x01
#define K_CENTRAL   0x02
#define K_IDINFO    0x04
#define K_IDADDR    0x08

// ATT opcodes (Vol 3 Part F, 3.4.8)
#define ATT_ERROR           0x01
#define ATT_MTU_REQ         0x02
#define ATT_MTU_RSP         0x03
#define ATT_FIND_INFO_REQ   0x04
#define ATT_FIND_INFO_RSP   0x05
#define ATT_FIND_TV_REQ     0x06
#define ATT_FIND_TV_RSP     0x07
#define ATT_READ_TYPE_REQ   0x08
#define ATT_READ_TYPE_RSP   0x09
#define ATT_READ_REQ        0x0a
#define ATT_READ_RSP        0x0b
#define ATT_BLOB_REQ        0x0c
#define ATT_BLOB_RSP        0x0d
#define ATT_WRITE_REQ       0x12
#define ATT_WRITE_RSP       0x13
#define ATT_NOTIFY          0x1b
#define ATT_INDICATE        0x1d
#define ATT_CONFIRM         0x1e
#define ATT_WRITE_CMD       0x52
#define ATT_E_NOT_FOUND     0x0a
#define ATT_E_NOT_SUPP      0x06

// GATT steps
enum { G_NONE, G_MTU, G_NAME, G_SVC, G_CHARS, G_DESCS, G_REFS, G_MAP, G_CCC, G_UP };

// UUIDs (Assigned Numbers)
#define UUID_PRIMARY        0x2800
#define UUID_CHAR           0x2803
#define UUID_CCC            0x2902
#define UUID_REPORT_REF     0x2908
#define UUID_DEVICE_NAME    0x2a00
#define UUID_HID            0x1812
#define UUID_REPORT_MAP     0x2a4b
#define UUID_REPORT         0x2a4d

// A paired device that no longer has our key is not connected to again
// and again as it advertises: a minute's rest, or until paired anew.
static uint8_t skip_addr[6];
static uint32_t skip_until;

// -- sending --

static int send_cid(host_t *b, host_conn_t *c, uint16_t cid, const uint8_t *p, int n)
{
    uint8_t pdu[4 + OUR_MTU + 8];
    if (n > (int)sizeof pdu - 4) return -1;
    pdu[0] = (uint8_t)n;
    pdu[1] = (uint8_t)(n >> 8);
    pdu[2] = (uint8_t)cid;
    pdu[3] = (uint8_t)(cid >> 8);
    memcpy(pdu + 4, p, (size_t)n);
    return hci_acl_send(b->hci, c->handle, pdu, n + 4);
}

static void smp_send(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    c->lc.until = b->hci->now + SMP_TIMEOUT_MS;
    send_cid(b, c, CID_SMP, p, n);
}

static void smp_send16(host_t *b, host_conn_t *c, uint8_t code, const uint8_t v[16])
{
    uint8_t p[17];
    p[0] = code;
    memcpy(p + 1, v, 16);
    smp_send(b, c, p, 17);
}

static void att_req(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    c->lc.att_wait = p[0];
    c->lc.att_since = b->hci->now;
    send_cid(b, c, CID_ATT, p, n);
}

static int is_job_conn(host_t *b, host_conn_t *c)
{
    return b->job.kind && b->job.conn >= 0 && &b->conn[b->job.conn] == c;
}

// -- failing --

static const char *smp_reason(uint8_t r)
{
    switch (r) {
    case SMP_E_PASSKEY:   return "the passkey was not entered";
    case SMP_E_AUTH_REQ:  return "it wants more security than we offered";
    case SMP_E_CONFIRM:   return "wrong passkey?";
    case SMP_E_NOT_SUPP:  return "it does not pair";
    case SMP_E_KEY_SIZE:  return "key too short";
    case SMP_E_DHKEY:     return "the key check failed";
    default:              return "refused";
    }
}

static void disconnect(host_t *b, host_conn_t *c, uint8_t reason)
{
    uint8_t d[3];
    hp_put16(d, c->handle);
    d[2] = reason;
    hci_cmd(b->hci, HCI_DISCONNECT, d, 3);
}

// A job fails and its link goes -- once: job_fail() takes down the link
// of a pairing itself.
static void fail_drop(host_t *b, host_conn_t *c, const char *why, uint8_t reason)
{
    int pairing = is_job_conn(b, c) && b->job.kind == 1;
    if (is_job_conn(b, c)) hp_job_fail(b, why);
    if (!pairing) disconnect(b, c, reason);
}

// Pairing fails: the device told why (we tell it ours when it was us),
// the job ends, the link goes.
static void smp_fail(host_t *b, host_conn_t *c, uint8_t ours, const char *why)
{
    char t[96];
    if (ours) {
        uint8_t f[2] = { SMP_FAILED, ours };
        send_cid(b, c, CID_SMP, f, 2);
    }
    c->lc.smp = S_IDLE;
    c->lc.until = 0;
    snprintf(t, sizeof t, "%s", why);
    fail_drop(b, c, t, 0x05);       // authentication failure
}

// -- SMP: starting --

static void smp_request(host_t *b, host_conn_t *c)
{
    le_conn_t *l = &c->lc;
    uint8_t *q = l->preq;
    q[0] = SMP_PAIR_REQ;
    q[1] = 0x00;                    // display only
    q[2] = 0x00;                    // no OOB data
    // Bonding, MITM -- whatever pairs without a passkey still does --
    // and Secure Connections where the controller can do its sums.
    q[3] = (uint8_t)(0x01 | 0x04 | (b->le_pk_state == 2 || b->le_pk_state == 1 ? 0x08 : 0));
    q[4] = 16;                      // the largest key
    q[5] = 0x00;                    // we distribute nothing
    q[6] = 0x03;                    // it: its LTK (legacy) and its identity
    l->smp = S_REQ;
    smp_send(b, c, q, 7);
}

static void say_passkey(host_t *b, uint32_t pk)
{
    char t[64];
    snprintf(t, sizeof t, "type %06lu on the keyboard, then Enter", (unsigned long)pk);
    hp_say(b, HOST_SAY_PASSKEY, t);
}

static void our_addr(host_t *b, uint8_t a[7])
{
    memcpy(a, b->hci->info.bdaddr, 6);
    a[6] = 0;                       // public
}

static void their_addr(host_conn_t *c, uint8_t a[7])
{
    memcpy(a, c->addr, 6);
    a[6] = c->addr_type;
}

// -- SMP: Secure Connections --

static uint8_t pk_bit(host_conn_t *c)
{
    return (uint8_t)(0x80 | ((c->lc.passkey >> c->lc.round) & 1));
}

// A confirm of ours: Just Works waits for theirs; Passkey Entry's
// round starts with ours.
static void sc_round(host_t *b, host_conn_t *c)
{
    le_conn_t *l = &c->lc;
    uint8_t cf[16];
    hp_random(b, l->na, 16);
    if (l->passkey_entry) {
        smp_f4(b->le_pk, l->pk, l->na, pk_bit(c), cf);
        smp_send16(b, c, SMP_CONFIRM, cf);
    }
    l->smp = S_CONFIRM;
}

// Na and Nb known, the DHKey too: MacKey, LTK, and our DHKey Check.
static void sc_check(host_t *b, host_conn_t *c)
{
    le_conn_t *l = &c->lc;
    uint8_t a[7], bb[7], io[3], ea[16], ltk[16];
    our_addr(b, a);
    their_addr(c, bb);
    smp_f5(l->dhkey, l->na, l->nb, a, bb, l->mackey, ltk);
    memcpy(b->job.bond.key, ltk, 16);
    io[0] = l->preq[1]; io[1] = l->preq[2]; io[2] = l->preq[3];
    smp_f6(l->mackey, l->na, l->nb, l->tk, io, a, bb, ea);
    smp_send16(b, c, SMP_DHKEY_CHECK, ea);
    l->smp = S_CHECK;
}

static void start_encryption(host_t *b, host_conn_t *c, const uint8_t ltk[16],
                             uint16_t ediv, const uint8_t rand[8])
{
    uint8_t d[28];
    hp_put16(d, c->handle);
    if (rand) memcpy(d + 2, rand, 8); else memset(d + 2, 0, 8);
    hp_put16(d + 10, ediv);
    memcpy(d + 12, ltk, 16);
    hci_cmd(b->hci, HCI_LE_START_ENCRYPTION, d, 28);
}

// -- SMP: the PDUs --

static void got_response(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    uint8_t mitm, their_io;
    if (n < 7 || l->smp != S_REQ) return;
    memcpy(l->pres, p, 7);
    their_io = p[1];
    l->keysize = p[4] < 16 ? p[4] : 16;
    if (l->keysize < 7) { smp_fail(b, c, SMP_E_KEY_SIZE, "pairing failed: key too short"); return; }
    if (p[5] & ~l->preq[5] & 0x0f) { smp_fail(b, c, SMP_E_UNSPEC, "pairing failed: odd keys"); return; }
    l->sc = (l->preq[3] & 0x08) && (p[3] & 0x08);
    mitm = (l->preq[3] & 0x04) || (p[3] & 0x04);
    // We display only: Passkey Entry with a keyboard (2) or a keyboard
    // with a display (4), we showing, it typing; otherwise Just Works.
    l->passkey_entry = mitm && (their_io == 0x02 || their_io == 0x04);
    l->expect = (uint8_t)(((p[6] & 1) && !l->sc ? K_ENC | K_CENTRAL : 0) |
                          ((p[6] & 2) ? K_IDINFO | K_IDADDR : 0));
    memset(l->tk, 0, 16);
    if (l->passkey_entry) {
        uint32_t r;
        hp_random(b, (uint8_t *)&r, 4);
        l->passkey = r % 1000000u;
        l->tk[0] = (uint8_t)l->passkey;
        l->tk[1] = (uint8_t)(l->passkey >> 8);
        l->tk[2] = (uint8_t)(l->passkey >> 16);
        say_passkey(b, l->passkey);
    }
    if (l->sc) {
        if (b->le_pk_state == 3) { smp_fail(b, c, SMP_E_UNSPEC, "pairing failed: no key from the controller"); return; }
        if (b->le_pk_state != 2) { l->smp = S_WAIT_PK; return; }    // le_event() goes on
        {
            uint8_t k[65];
            k[0] = SMP_PUBKEY;
            memcpy(k + 1, b->le_pk, 64);
            smp_send(b, c, k, 65);
        }
        l->smp = S_PUBKEY;
        return;
    }
    // Legacy: our confirm at once.
    {
        uint8_t cf[16];
        hp_random(b, l->na, 16);
        smp_c1(l->tk, l->na, l->preq, l->pres, 0, b->hci->info.bdaddr, c->addr_type,
               c->addr, cf);
        smp_send16(b, c, SMP_CONFIRM, cf);
        l->smp = S_CONFIRM;
    }
}

static void got_pubkey(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    if (n < 64 || l->smp != S_PUBKEY) return;
    // Our own key sent back is an attack, not a peer.
    if (!memcmp(p, b->le_pk, 64)) { smp_fail(b, c, SMP_E_UNSPEC, "pairing failed: bad key"); return; }
    memcpy(l->pk, p, 64);
    memset(l->dhkey, 0, 32);
    l->ltk_pending = 0;
    hci_cmd(b->hci, HCI_LE_GENERATE_DHKEY, p, 64);
    l->round = 0;
    sc_round(b, c);
}

static void got_confirm(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    if (n < 16 || l->smp != S_CONFIRM) return;
    memcpy(l->cb, p, 16);
    smp_send16(b, c, SMP_RANDOM, l->na);
    l->smp = S_RANDOM;
}

static int dhkey_ready(const le_conn_t *l)
{
    int k;
    for (k = 0; k < 32; k++) if (l->dhkey[k]) return 1;
    return 0;
}

static void got_random(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    uint8_t cf[16];
    if (n < 16 || l->smp != S_RANDOM) return;
    memcpy(l->nb, p, 16);
    if (!l->sc) {
        uint8_t stk[16];
        smp_c1(l->tk, l->nb, l->preq, l->pres, 0, b->hci->info.bdaddr, c->addr_type,
               c->addr, cf);
        if (memcmp(cf, l->cb, 16)) {
            smp_fail(b, c, SMP_E_CONFIRM, l->passkey_entry ? "pairing failed: wrong passkey?"
                                                          : "pairing failed: confirm mismatch");
            return;
        }
        smp_s1(l->tk, l->nb, l->na, stk);
        memset(stk + l->keysize, 0, (size_t)(16 - l->keysize));
        l->smp = S_ENC;
        start_encryption(b, c, stk, 0, NULL);
        return;
    }
    smp_f4(l->pk, b->le_pk, l->nb, l->passkey_entry ? pk_bit(c) : 0, cf);
    if (memcmp(cf, l->cb, 16)) {
        smp_fail(b, c, SMP_E_CONFIRM, l->passkey_entry ? "pairing failed: wrong passkey?"
                                                      : "pairing failed: confirm mismatch");
        return;
    }
    if (l->passkey_entry && ++l->round < 20) { sc_round(b, c); return; }
    if (!dhkey_ready(l)) { l->smp = S_WAIT_DH; return; }
    sc_check(b, c);
}

static void got_dhkey_check(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    uint8_t a[7], bb[7], io[3], eb[16];
    if (n < 16 || l->smp != S_CHECK) return;
    our_addr(b, a);
    their_addr(c, bb);
    io[0] = l->pres[1]; io[1] = l->pres[2]; io[2] = l->pres[3];
    smp_f6(l->mackey, l->nb, l->na, l->tk, io, bb, a, eb);
    if (memcmp(eb, p, 16)) { smp_fail(b, c, SMP_E_DHKEY, "pairing failed: the key check failed"); return; }
    l->smp = S_ENC;
    memset(b->job.bond.key + l->keysize, 0, (size_t)(16 - l->keysize));
    start_encryption(b, c, b->job.bond.key, 0, NULL);
}

static void gatt_start(host_t *b, host_conn_t *c);

// Every key it was to send has come: paired.
static void keys_done(host_t *b, host_conn_t *c)
{
    le_conn_t *l = &c->lc;
    bt_bond_t *bd = &b->job.bond;
    l->smp = S_DONE;
    l->until = 0;
    bd->le = 1;
    bd->key_type = l->keysize;
    bd->flags = (uint8_t)(bd->flags | (l->sc ? BT_BOND_SC : 0) |
                          (l->passkey_entry ? BT_BOND_MITM : 0));
    b->job.have_key = 1;
    b->job.step = J_GATT;
    gatt_start(b, c);
}

static void got_key(host_t *b, host_conn_t *c, uint8_t code, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    bt_bond_t *bd = &b->job.bond;
    // Its keys come encrypted, so after the Encryption Change -- but
    // the event and the data reach bt by different USB endpoints and
    // rings, and may come the other way round: taken in S_ENC too.
    if (l->smp != S_KEYS && l->smp != S_ENC) return;
    switch (code) {
    case SMP_ENC_INFO:
        if (n < 16) return;
        memcpy(bd->key, p, 16);
        l->expect &= (uint8_t)~K_ENC;
        break;
    case SMP_CENTRAL_ID:
        if (n < 10) return;
        bd->ediv = LE16(p);
        memcpy(bd->rand, p + 2, 8);
        l->expect &= (uint8_t)~K_CENTRAL;
        break;
    case SMP_ID_INFO:
        if (n < 16) return;
        memcpy(bd->irk, p, 16);
        bd->flags |= BT_BOND_IRK;
        l->expect &= (uint8_t)~K_IDINFO;
        break;
    case SMP_ID_ADDR:
        if (n < 7) return;
        bd->addr_type = p[0];
        memcpy(bd->addr, p + 1, 6);
        memcpy(c->ident, p + 1, 6);
        l->expect &= (uint8_t)~K_IDADDR;
        break;
    default:
        return;
    }
    if (!l->expect && l->smp == S_KEYS) keys_done(b, c);
}

static void smp_pdu(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    if (n < 1) return;
    switch (p[0]) {
    case SMP_PAIR_RSP:     got_response(b, c, p, n); break;
    case SMP_PUBKEY:       got_pubkey(b, c, p + 1, n - 1); break;
    case SMP_CONFIRM:      got_confirm(b, c, p + 1, n - 1); break;
    case SMP_RANDOM:       got_random(b, c, p + 1, n - 1); break;
    case SMP_DHKEY_CHECK:  got_dhkey_check(b, c, p + 1, n - 1); break;
    case SMP_ENC_INFO: case SMP_CENTRAL_ID: case SMP_ID_INFO: case SMP_ID_ADDR:
        got_key(b, c, p[0], p + 1, n - 1);
        break;
    case SMP_SIGN_INFO:
    case SMP_KEYPRESS:
        break;
    case SMP_FAILED:
        if (l->smp != S_IDLE && l->smp != S_DONE) {
            char t[80];
            snprintf(t, sizeof t, "pairing failed: %s (0x%02x)", smp_reason(n > 1 ? p[1] : 0),
                     n > 1 ? p[1] : 0);
            smp_fail(b, c, 0, t);
        }
        break;
    case SMP_SEC_REQ:
        // It asks for security: we are already pairing, or encrypting
        // with its bond, or it is a device we do not pair with now.
        break;
    case SMP_PAIR_REQ: {
        // We are the central; a peripheral does not ask this.
        uint8_t f[2] = { SMP_FAILED, 0x07 };
        send_cid(b, c, CID_SMP, f, 2);
        break;
    }
    }
}

// -- GATT --

static void gatt_next(host_t *b, host_conn_t *c);

static void gatt_start(host_t *b, host_conn_t *c)
{
    uint8_t p[3] = { ATT_MTU_REQ, (uint8_t)OUR_MTU, 0 };
    c->lc.g = G_MTU;
    att_req(b, c, p, 3);
}

static int is_report(host_conn_t *c, int k)
{
    return c->lc.ch[k].uuid == UUID_REPORT;
}

// The handles after characteristic k up to the next one, or its
// service's end: where its descriptors are.
static uint16_t char_end(host_conn_t *c, int k)
{
    le_conn_t *l = &c->lc;
    int s;
    if (k + 1 < l->nch && l->ch[k + 1].decl > l->ch[k].val) return (uint16_t)(l->ch[k + 1].decl - 1);
    for (s = 0; s < l->nsvc; s++)
        if (l->ch[k].val >= l->svc[s][0] && l->ch[k].val <= l->svc[s][1]) return l->svc[s][1];
    return l->ch[k].val;
}

static void req_range(host_t *b, host_conn_t *c, uint8_t op, uint16_t s, uint16_t e, uint16_t uuid)
{
    uint8_t p[7];
    p[0] = op;
    hp_put16(p + 1, s);
    hp_put16(p + 3, e);
    hp_put16(p + 5, uuid);
    att_req(b, c, p, 7);
}

static void read_handle(host_t *b, host_conn_t *c, uint16_t h)
{
    uint8_t p[3];
    p[0] = ATT_READ_REQ;
    hp_put16(p + 1, h);
    att_req(b, c, p, 3);
}

// Each step's next request, or the step after.
static void gatt_next(host_t *b, host_conn_t *c)
{
    le_conn_t *l = &c->lc;
    bt_bond_t *bd = &b->job.bond;
    int pairing = is_job_conn(b, c) && b->job.kind == 1;

    for (;;) {
        switch (l->g) {
        case G_MTU:
            l->g = pairing ? G_NAME : G_CCC;
            l->rep_at = 0;
            if (pairing) {
                req_range(b, c, ATT_READ_TYPE_REQ, 0x0001, 0xffff, UUID_DEVICE_NAME);
                return;
            }
            continue;
        case G_NAME:
            l->g = G_SVC;
            l->nsvc = 0;
            l->at = 0x0001;
            /* fall through */
        case G_SVC:
            if (l->at == 0 || l->nsvc >= 2) {      // wrapped past 0xffff, or enough
                if (!l->nsvc) { fail_drop(b, c, "not a keyboard or mouse: no HID service", 0x13); return; }
                l->g = G_CHARS;
                l->svc_at = 0;
                l->nch = 0;
                l->at = l->svc[0][0];
                continue;
            }
            {
                uint8_t p[9];
                p[0] = ATT_FIND_TV_REQ;
                hp_put16(p + 1, l->at);
                hp_put16(p + 3, 0xffff);
                hp_put16(p + 5, UUID_PRIMARY);
                hp_put16(p + 7, UUID_HID);
                att_req(b, c, p, 9);
            }
            return;
        case G_CHARS:
            if (l->svc_at >= l->nsvc) {
                l->g = G_DESCS;
                l->ch_at = 0;
                c->nrep = 0;
                l->at = 0;
                continue;
            }
            if (l->at == 0 || l->at > l->svc[l->svc_at][1]) {
                l->svc_at++;
                if (l->svc_at < l->nsvc) l->at = l->svc[l->svc_at][0];
                continue;
            }
            req_range(b, c, ATT_READ_TYPE_REQ, l->at, l->svc[l->svc_at][1], UUID_CHAR);
            return;
        case G_DESCS:
            // Each report's descriptors: its CCCD and Report Reference.
            if (l->at == 0) {
                while (l->ch_at < l->nch && !is_report(c, l->ch_at)) l->ch_at++;
                if (l->ch_at >= l->nch || c->nrep >= BT_BOND_REPS) {
                    l->g = G_REFS;
                    l->rep_at = 0;
                    continue;
                }
                memset(&c->rep[c->nrep], 0, sizeof c->rep[0]);
                c->rep[c->nrep].val = l->ch[l->ch_at].val;
                c->rep[c->nrep].type = 1;           // input, until its reference says
                l->refh[c->nrep] = 0;
                c->nrep++;
                l->at = (uint16_t)(l->ch[l->ch_at].val + 1);
            }
            if (l->at == 0 || l->at > char_end(c, l->ch_at)) { l->ch_at++; l->at = 0; continue; }
            req_range(b, c, ATT_FIND_INFO_REQ, l->at, char_end(c, l->ch_at), 0);
            return;
        case G_REFS:
            while (l->rep_at < c->nrep && !l->refh[l->rep_at]) l->rep_at++;
            if (l->rep_at >= c->nrep) {
                int k;
                l->g = G_MAP;
                l->map_val = 0;
                for (k = 0; k < l->nch; k++) if (l->ch[k].uuid == UUID_REPORT_MAP) l->map_val = l->ch[k].val;
                if (!l->map_val) { fail_drop(b, c, "it has no report map", 0x13); return; }
                bd->desc_len = 0;
                read_handle(b, c, l->map_val);
                return;
            }
            read_handle(b, c, l->refh[l->rep_at]);
            return;
        case G_MAP:
            l->g = G_CCC;
            l->rep_at = 0;
            continue;
        case G_CCC:
            while (l->rep_at < c->nrep && (c->rep[l->rep_at].type != 1 || !c->rep[l->rep_at].ccc))
                l->rep_at++;
            if (l->rep_at >= c->nrep) { l->g = G_UP; continue; }
            {
                uint8_t p[5];
                p[0] = ATT_WRITE_REQ;
                hp_put16(p + 1, c->rep[l->rep_at].ccc);
                p[3] = 0x01;                        // notifications
                p[4] = 0x00;
                att_req(b, c, p, 5);
            }
            return;
        case G_UP: {
            l->g = G_NONE;
            if (pairing) {
                bd->nrep = c->nrep;
                memcpy(bd->rep, c->rep, sizeof bd->rep);
                b->job.step = J_DONE;
                // host.c saves the bond and starts HID (job_next's end)
                if (b->ops.bond_save && b->ops.bond_save(b->ops.up, bd) != 0)
                    hp_say(b, HOST_SAY_INFO, "could not save the pairing on the card");
                c->bonded = 1;
                hp_hid_start(b, c, bd);
                hp_job_end(b, 1, NULL);
            } else {
                bt_bond_t bb;
                if (b->ops.bond_load && b->ops.bond_load(b->ops.up, c->ident, &bb) == 0) {
                    hp_hid_start(b, c, &bb);
                    hp_say_addr(b, HOST_SAY_INFO, "bt: ", c->ident, " connected");
                }
                if (is_job_conn(b, c)) hp_job_end(b, 1, NULL);
            }
            hp_retry_more(b);
            return;
        }
        default:
            return;
        }
    }
}

// The answer to our request (or its error), by the step it is for.
static void att_answer(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    bt_bond_t *bd = &b->job.bond;
    uint8_t err = 0;
    int k;
    if (p[0] == ATT_ERROR) err = n >= 5 ? p[4] : 0xff;

    switch (l->g) {
    case G_MTU:
        if (!err && n >= 3) {
            uint16_t m = LE16(p + 1);
            l->mtu = m < OUR_MTU ? (m < 23 ? 23 : m) : OUR_MTU;
        }
        break;
    case G_NAME:
        // [len][handle, value]: the first
        if (!err && n >= 4 && p[1] >= 3) {
            int vl = p[1] - 2, m = vl < (int)sizeof bd->name - 1 ? vl : (int)sizeof bd->name - 1;
            if (2 + 2 + m <= n) {
                memset(bd->name, 0, sizeof bd->name);
                memcpy(bd->name, p + 4, (size_t)m);
                memcpy(c->name, bd->name, sizeof c->name);
            }
        }
        break;
    case G_SVC:
        if (err) { l->at = 0; break; }
        for (k = 1; k + 4 <= n; k += 4) {
            uint16_t s = LE16(p + k), e = LE16(p + k + 2);
            if (l->nsvc < 2) { l->svc[l->nsvc][0] = s; l->svc[l->nsvc][1] = e; l->nsvc++; }
            l->at = (uint16_t)(e + 1);          // 0 past 0xffff
            if (e < s) { l->at = 0; break; }
        }
        if (n < 5) l->at = 0;
        break;
    case G_CHARS:
        if (err || n < 2 || p[1] < 7) { l->at = 0; break; }
        for (k = 2; k + p[1] <= n; k += p[1]) {
            uint16_t decl = LE16(p + k);
            if (l->nch < LE_MAX_CHARS) {
                l->ch[l->nch].decl = decl;
                l->ch[l->nch].props = p[k + 2];
                l->ch[l->nch].val = LE16(p + k + 3);
                l->ch[l->nch].uuid = p[1] == 7 ? LE16(p + k + 5) : 0;
                l->nch++;
            }
            l->at = (uint16_t)(decl + 1);
            if (decl == 0xffff) l->at = 0;
        }
        break;
    case G_DESCS: {
        bt_rep_t *r = &c->rep[c->nrep - 1];
        if (err || n < 2 || p[1] != 1) { l->ch_at++; l->at = 0; break; }
        for (k = 2; k + 4 <= n; k += 4) {
            uint16_t h = LE16(p + k), u = LE16(p + k + 2);
            if (u == UUID_CCC) r->ccc = h;
            if (u == UUID_REPORT_REF) l->refh[c->nrep - 1] = h;
            l->at = (uint16_t)(h + 1);      // 0 past 0xffff: the next report
        }
        break;
    }
    case G_REFS:
        if (!err && n >= 3) {
            c->rep[l->rep_at].id = p[1];
            c->rep[l->rep_at].type = p[2];
        }
        l->rep_at++;
        break;
    case G_MAP: {
        int m = n - 1;
        if (err) {
            // A Read Blob refused (not long): what we have is all of it.
            if (bd->desc_len) break;
            fail_drop(b, c, "its report map could not be read", 0x13);
            return;
        }
        if (bd->desc_len + m > SDP_DESC_MAX) m = SDP_DESC_MAX - bd->desc_len;
        memcpy(bd->desc + bd->desc_len, p + 1, (size_t)m);
        bd->desc_len = (uint16_t)(bd->desc_len + m);
        if (n - 1 == l->mtu - 1 && bd->desc_len < SDP_DESC_MAX) {
            uint8_t q[5];
            q[0] = ATT_BLOB_REQ;
            hp_put16(q + 1, l->map_val);
            hp_put16(q + 3, bd->desc_len);
            att_req(b, c, q, 5);
            return;
        }
        break;
    }
    case G_CCC:
        l->rep_at++;
        break;
    default:
        return;
    }
    gatt_next(b, c);
}

static void att_pdu(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    le_conn_t *l = &c->lc;
    uint8_t op;
    if (n < 1) return;
    op = p[0];
    switch (op) {
    case ATT_NOTIFY:
    case ATT_INDICATE: {
        uint16_t h;
        int k;
        if (op == ATT_INDICATE) { uint8_t cf = ATT_CONFIRM; send_cid(b, c, CID_ATT, &cf, 1); }
        if (n < 3 || !c->hid_up) return;
        h = LE16(p + 1);
        for (k = 0; k < c->nrep; k++)
            if (c->rep[k].val == h && c->rep[k].type == 1) {
                uint8_t r[1 + OUR_MTU];
                int m = n - 3, at = 0;
                if (m > OUR_MTU) m = OUR_MTU;
                // The report ID is the characteristic's, not in the
                // value: put back in front where the map uses IDs.
                if (c->rd.ids) r[at++] = c->rep[k].id;
                memcpy(r + at, p + 3, (size_t)m);
                hp_report(b, c, r, at + m);
                return;
            }
        return;
    }
    case ATT_MTU_REQ: {
        // It asks us: our MTU, and the smaller is used.
        uint8_t r[3] = { ATT_MTU_RSP, (uint8_t)OUR_MTU, 0 };
        if (n >= 3) {
            uint16_t m = LE16(p + 1);
            if (!l->mtu || (m >= 23 && m < l->mtu)) l->mtu = m < OUR_MTU ? m : OUR_MTU;
        }
        send_cid(b, c, CID_ATT, r, 3);
        return;
    }
    case ATT_ERROR:
    case ATT_MTU_RSP: case ATT_FIND_INFO_RSP: case ATT_FIND_TV_RSP: case ATT_READ_TYPE_RSP:
    case ATT_READ_RSP: case ATT_BLOB_RSP: case ATT_WRITE_RSP:
        if (!l->att_wait) return;
        if (op != ATT_ERROR && op != l->att_wait + 1) return;
        l->att_wait = 0;
        att_answer(b, c, p, n);
        return;
    default:
        // A request to us, the GATT server we are not: no attributes.
        if (!(op & 0x40) && !(op & 1) && op != ATT_CONFIRM) {
            uint8_t e[5] = { ATT_ERROR, op, 0, 0, ATT_E_NOT_SUPP };
            if (op == ATT_FIND_INFO_REQ || op == ATT_FIND_TV_REQ || op == ATT_READ_TYPE_REQ ||
                op == 0x10) {
                e[2] = n >= 3 ? p[1] : 0;
                e[3] = n >= 3 ? p[2] : 0;
                e[4] = ATT_E_NOT_FOUND;
            }
            send_cid(b, c, CID_ATT, e, 5);
        }
        return;
    }
}

// -- the LE signalling channel: connection parameters --

static void lesig_pdu(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    uint8_t r[8];
    if (n < 4) return;
    if (p[0] == 0x12 && n >= 12) {          // Connection Parameter Update Request
        uint8_t d[14];
        r[0] = 0x13; r[1] = p[1]; r[2] = 2; r[3] = 0; r[4] = 0; r[5] = 0;
        send_cid(b, c, CID_LESIG, r, 6);
        hp_put16(d, c->handle);
        memcpy(d + 2, p + 4, 8);            // interval min, max, latency, timeout
        memset(d + 10, 0, 4);
        hci_cmd(b->hci, HCI_LE_CONN_UPDATE, d, 14);
        return;
    }
    if (!(p[0] & 1) || p[0] == 0x01) {      // a request we do not take
        if (p[0] == 0x01) return;
        r[0] = 0x01; r[1] = p[1]; r[2] = 2; r[3] = 0; r[4] = 0; r[5] = 0;
        send_cid(b, c, CID_LESIG, r, 6);
    }
}

void le_pdu(host_t *b, host_conn_t *c, const uint8_t *p, int n)
{
    uint16_t cid;
    if (n < 4) return;
    cid = LE16(p + 2);
    p += 4;
    n -= 4;
    if (cid == CID_ATT) att_pdu(b, c, p, n);
    else if (cid == CID_SMP) smp_pdu(b, c, p, n);
    else if (cid == CID_LESIG) lesig_pdu(b, c, p, n);
}

// -- connections --

// The job's connection: the background scan off first.
// A paired device's connection: encrypted with the bond's key.
static void encrypt_with_bond(host_t *b, host_conn_t *c)
{
    bt_bond_t bd;
    if (!b->ops.bond_load || b->ops.bond_load(b->ops.up, c->ident, &bd) != 0) {
        fail_drop(b, c, "not paired", 0x13);
        return;
    }
    c->bonded = 1;
    memcpy(c->name, bd.name, sizeof c->name);
    c->nrep = bd.nrep;
    memcpy(c->rep, bd.rep, sizeof c->rep);
    if (c->encrypted) {
        c->lc.smp = S_DONE;
        if (is_job_conn(b, c)) b->job.step = J_GATT;
        gatt_start(b, c);
        return;
    }
    c->lc.smp = S_ENC_BOND;
    c->lc.until = b->hci->now + SMP_TIMEOUT_MS;
    start_encryption(b, c, bd.key, bd.ediv, bd.rand);
}

void le_job_go(host_t *b)
{
    host_job_t *j = &b->job;
    host_conn_t *c = hp_by_addr(b, j->addr);
    if (c && c->state == C_UP) {            // connected already
        j->conn = (int8_t)(c - b->conn);
        j->step = J_SMP;
        if (j->kind == 1) smp_request(b, c);
        else encrypt_with_bond(b, c);
        return;
    }
    c = hp_conn_new(b, j->addr);
    if (!c) { hp_job_fail(b, "no free connection"); return; }
    c->state = C_PAGING;
    c->le = 1;
    c->addr_type = j->addr_type;
    c->cod = j->cod;
    j->step = J_LE_WAIT;
    hci_bg_scan(b->hci, 0);
    // SC needs our public key: asked for now, while connecting.
    if (j->kind == 1 && b->hci->info.le_p256 && b->le_pk_state == 0) {
        b->le_pk_state = 1;
        hci_cmd(b->hci, HCI_LE_READ_P256_KEY, NULL, 0);
    }
}

static void create_conn(host_t *b)
{
    host_job_t *j = &b->job;
    uint8_t d[25];
    hp_put16(d, 0x0060);                    // scan interval 60 ms
    hp_put16(d + 2, 0x0030);                // window 30 ms
    d[4] = 0;                               // this address, not the accept list
    d[5] = j->addr_type;
    memcpy(d + 6, j->addr, 6);
    d[12] = 0;                              // from our public address
    hp_put16(d + 13, 0x0006);               // interval 7.5 ms ...
    hp_put16(d + 15, 0x000c);               // ... to 15 ms
    hp_put16(d + 17, 0);                    // no latency (it may ask)
    hp_put16(d + 19, 0x01f4);               // 5 s supervision timeout
    hp_put16(d + 21, 0);
    hp_put16(d + 23, 0);
    j->step = J_CONNECT;
    hci_cmd(b->hci, HCI_LE_CREATE_CONN, d, 25);
}

void le_cancel(host_t *b)
{
    if (b->job.le && b->job.step == J_CONNECT) hci_cmd(b->hci, HCI_LE_CREATE_CONN_CANCEL, NULL, 0);
}

static void conn_complete(host_t *b, const uint8_t *p, int n)
{
    host_job_t *j = &b->job;
    host_conn_t *c;
    // status, handle, role, peer type, peer address, ...
    if (n < 18) return;
    c = hp_by_addr(b, p + 5);
    if (!c || !c->le) {
        // Not ours to have asked for: taken down (we only connect out).
        if (!p[0]) {
            uint8_t d[3];
            hp_put16(d, (uint16_t)(LE16(p + 1) & 0x0fff));
            d[2] = 0x13;
            hci_cmd(b->hci, HCI_DISCONNECT, d, 3);
        }
        return;
    }
    if (p[0]) {
        c->state = C_FREE;
        if (hp_job_is(b, p + 5)) {
            char t[64];
            snprintf(t, sizeof t, p[0] == 0x02 ? "it did not answer" : "no connection (error 0x%02x)", p[0]);
            hp_job_fail(b, t);
        }
        hp_retry_more(b);
        return;
    }
    c->state = C_UP;
    c->handle = (uint16_t)(LE16(p + 1) & 0x0fff);
    c->addr_type = p[4];
    hci_acl_link(b->hci, c->handle, 1);
    memset(&c->lc, 0, sizeof c->lc);
    c->lc.mtu = 23;
    if (!hp_job_is(b, c->addr)) return;
    j->conn = (int8_t)(c - b->conn);
    j->step = J_SMP;
    if (j->kind == 1) smp_request(b, c);
    else encrypt_with_bond(b, c);
}

void le_encrypted(host_t *b, host_conn_t *c, uint8_t st, uint8_t on)
{
    le_conn_t *l = &c->lc;
    if (st || !on) {
        if (l->smp == S_ENC_BOND) {
            memcpy(skip_addr, c->ident, 6);
            skip_until = b->hci->now + 60000u;
            hp_say_addr(b, HOST_SAY_FAILED, "bt: ", c->ident,
                        " no longer knows this pairing: pair it again");
            fail_drop(b, c, "it no longer knows this pairing", 0x05);
        } else if (l->smp == S_ENC) {
            smp_fail(b, c, 0, "pairing failed: encryption refused");
        }
        return;
    }
    c->encrypted = 1;
    c->authed = 1;
    if (l->smp == S_ENC) {
        if (!l->expect) { keys_done(b, c); return; }
        l->smp = S_KEYS;
        l->until = b->hci->now + SMP_TIMEOUT_MS;
        if (l->sc) {
            // SC: the LTK is ours already (f5), not sent.
            l->expect &= (uint8_t)~(K_ENC | K_CENTRAL);
            if (!l->expect) keys_done(b, c);
        }
        return;
    }
    if (l->smp == S_ENC_BOND) {
        l->smp = S_DONE;
        l->until = 0;
        if (is_job_conn(b, c)) b->job.step = J_GATT;
        gatt_start(b, c);
    }
}

void le_conn_gone(host_t *b, host_conn_t *c)
{
    (void)b;
    memset(&c->lc, 0, sizeof c->lc);
}

// -- events --

static int le_bond_of(host_t *b, const uint8_t *addr, uint8_t type, bt_bond_t *out)
{
    uint8_t list[BT_BONDS_MAX][6];
    int n, k;
    if (!b->ops.bond_list || !b->ops.bond_load) return -1;
    n = b->ops.bond_list(b->ops.up, list, BT_BONDS_MAX);
    for (k = 0; k < n; k++) {
        if (b->ops.bond_load(b->ops.up, list[k], out) != 0 || !out->le) continue;
        if (!memcmp(out->addr, addr, 6) && out->addr_type == type) return 0;
        if ((out->flags & BT_BOND_IRK) && type == 1 && smp_rpa_match(out->irk, addr)) return 0;
    }
    return -1;
}

static int skipped(host_t *b, const uint8_t *a)
{
    return skip_until && (int32_t)(b->hci->now - skip_until) < 0 && !memcmp(skip_addr, a, 6);
}

// A paired LE device advertising, seen by the background scan: connect.
static void adv_seen(host_t *b, const uint8_t *p, int n)
{
    int num, k;
    bt_bond_t bd;
    if (n < 1 || !b->hci->bg_on || b->job.kind) return;
    num = p[0];
    p++; n--;
    for (k = 0; k < num && n >= 10; k++) {
        int dl = p[8];
        uint8_t ev = p[0], type = p[1];
        const uint8_t *a = p + 2;
        if (n < 10 + dl) return;
        if ((ev == 0x00 || ev == 0x01) && le_bond_of(b, a, type, &bd) == 0 &&
            !hp_by_addr(b, bd.addr) && !skipped(b, bd.addr)) {
            host_conn_t *c;
            host_job_t *j = &b->job;
            memset(j, 0, sizeof *j);
            j->kind = 2;
            j->le = 1;
            j->addr_type = type;
            memcpy(j->addr, a, 6);
            j->cod = bd.cod;
            j->conn = -1;
            j->sdp = -1;
            j->until = b->hci->now + 15000;
            le_job_go(b);
            c = hp_by_addr(b, a);
            if (c) memcpy(c->ident, bd.addr, 6);
            return;
        }
        p += 10 + dl;
        n -= 10 + dl;
    }
}

void le_event(host_t *b, const uint8_t *p, int n)
{
    host_conn_t *c;
    int k;
    if (n < 1) return;
    switch (p[0]) {
    case HCI_LE_ADV_REPORT:
        adv_seen(b, p + 1, n - 1);
        return;
    case HCI_LE_CONN_COMPLETE:
        conn_complete(b, p + 1, n - 1);
        return;
    case HCI_LE_CONN_PARAM_REQUEST: {
        uint8_t d[14];
        if (n < 11) return;
        memcpy(d, p + 1, 10);               // handle, min, max, latency, timeout
        memset(d + 10, 0, 4);
        hci_cmd(b->hci, HCI_LE_CONN_PARAM_REPLY, d, 14);
        return;
    }
    case HCI_LE_P256_KEY_COMPLETE:
        if (n < 66 || p[1]) { b->le_pk_state = 3; }
        else { memcpy(b->le_pk, p + 2, 64); b->le_pk_state = 2; }
        // A pairing waiting for it goes on (or, refused, fails).
        for (k = 0; k < HOST_MAX_CONN; k++) {
            c = &b->conn[k];
            if (c->state != C_UP || !c->le || c->lc.smp != S_WAIT_PK) continue;
            if (b->le_pk_state != 2) { smp_fail(b, c, SMP_E_UNSPEC, "pairing failed: no key from the controller"); continue; }
            {
                uint8_t kk[65];
                kk[0] = SMP_PUBKEY;
                memcpy(kk + 1, b->le_pk, 64);
                smp_send(b, c, kk, 65);
                c->lc.smp = S_PUBKEY;
            }
        }
        return;
    case HCI_LE_DHKEY_COMPLETE:
        for (k = 0; k < HOST_MAX_CONN; k++) {
            c = &b->conn[k];
            if (c->state != C_UP || !c->le || !c->lc.sc || c->lc.smp < S_PUBKEY ||
                c->lc.smp > S_WAIT_DH || dhkey_ready(&c->lc)) continue;
            if (n < 34 || p[1]) { smp_fail(b, c, SMP_E_DHKEY, "pairing failed: its key is not valid"); return; }
            memcpy(c->lc.dhkey, p + 2, 32);
            if (c->lc.smp == S_WAIT_DH) sc_check(b, c);
            return;
        }
        return;
    default:
        return;
    }
}

void le_refused(host_t *b, uint16_t op, uint8_t st)
{
    host_job_t *j = &b->job;
    char t[64];
    if (op == HCI_LE_READ_P256_KEY) { b->le_pk_state = 3; return; }
    if (!j->kind || !j->le) return;
    if (op == HCI_LE_CREATE_CONN || op == HCI_LE_START_ENCRYPTION || op == HCI_LE_GENERATE_DHKEY) {
        host_conn_t *c = hp_by_addr(b, j->addr);
        if (op == HCI_LE_CREATE_CONN && c && c->state == C_PAGING) c->state = C_FREE;
        snprintf(t, sizeof t, "the controller refused (0x%04x: 0x%02x)", op, st);
        if (c && c->state == C_UP) fail_drop(b, c, t, 0x13);
        else hp_job_fail(b, t);
        hp_retry_more(b);
    }
}

// -- LEDs --

int le_leds(host_t *b, host_conn_t *c, const uint8_t *r, int n)
{
    uint8_t id = 0, p[3 + 16];
    int k, at = 0;
    if (c->rd.ids && n > 0) { id = r[0]; at = 1; }
    if (n - at > 16) return -1;
    for (k = 0; k < c->nrep; k++)
        if (c->rep[k].type == 2 && (!c->rd.ids || c->rep[k].id == id)) {
            p[0] = ATT_WRITE_CMD;
            hp_put16(p + 1, c->rep[k].val);
            memcpy(p + 3, r + at, (size_t)(n - at));
            return send_cid(b, c, CID_ATT, p, 3 + n - at);
        }
    return -1;
}

// -- time --

void le_step(host_t *b)
{
    host_job_t *j = &b->job;
    int k;
    uint32_t now = b->hci->now;

    // The job's connection, once nothing else scans.
    if (j->kind && j->le && j->step == J_LE_WAIT && !b->hci->bg_on && !b->hci->bg_busy &&
        (b->hci->scan.state == SCAN_IDLE || b->hci->scan.state == SCAN_DONE))
        create_conn(b);

    for (k = 0; k < HOST_MAX_CONN; k++) {
        host_conn_t *c = &b->conn[k];
        le_conn_t *l = &c->lc;
        if (c->state != C_UP || !c->le) continue;
        if (l->until && (int32_t)(now - l->until) >= 0) {
            l->until = 0;
            smp_fail(b, c, SMP_E_UNSPEC, l->smp == S_ENC_BOND ? "encryption did not start"
                                                             : "pairing took too long");
        }
        if (l->att_wait && now - l->att_since >= ATT_TIMEOUT_MS) {
            l->att_wait = 0;
            fail_drop(b, c, "it stopped answering", 0x13);
        }
    }

    // Paired LE devices not connected: watch for them advertising.
    if (now - b->le_look >= 2000 || !b->le_look) {
        uint8_t list[BT_BONDS_MAX][6];
        bt_bond_t bd;
        int n = b->ops.bond_list ? b->ops.bond_list(b->ops.up, list, BT_BONDS_MAX) : 0, m = 0;
        b->le_look = now ? now : 1;
        for (k = 0; k < n; k++)
            if (b->ops.bond_load(b->ops.up, list[k], &bd) == 0 && bd.le && !hp_by_addr(b, bd.addr)) m++;
        b->le_bonds = (uint8_t)m;
    }
    hci_bg_scan(b->hci, b->le_bonds && !j->kind && b->hci->info.le);
}

void le_init(host_t *b)
{
    skip_until = 0;
    b->le_pk_state = 0;
    b->le_bonds = 0;
    b->le_look = 0;
}

void le_down(host_t *b)
{
    le_init(b);
}
