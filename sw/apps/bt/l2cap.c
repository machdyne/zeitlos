/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * L2CAP for bt. See l2cap.h.
 *
 * Written from the Bluetooth Core Specification, Vol 3 Part A. No other
 * host's code was read.
 *
 * A PDU is a length (2), a channel ID (2) and the payload. Channel 1
 * carries signalling commands: a code, an identifier that pairs a
 * response with its request, a length, the data -- several to a PDU.
 * A channel is open when both sides' Configuration Requests have been
 * accepted: ours says the largest SDU we take (L2_MTU); theirs is
 * accepted as it comes, all its options (basic mode is all a HID device
 * or an SDP server asks for).
 */

#include <string.h>
#include "l2cap.h"

#define LE16(p)     ((uint16_t)((p)[0] | ((p)[1] << 8)))

#define SIG_REJECT      0x01
#define SIG_CONN_REQ    0x02
#define SIG_CONN_RSP    0x03
#define SIG_CONF_REQ    0x04
#define SIG_CONF_RSP    0x05
#define SIG_DISC_REQ    0x06
#define SIG_DISC_RSP    0x07
#define SIG_ECHO_REQ    0x08
#define SIG_ECHO_RSP    0x09
#define SIG_INFO_REQ    0x0a
#define SIG_INFO_RSP    0x0b

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void l2_init(l2_t *l)
{
    memset(l->ch, 0, sizeof l->ch);
    l->next_id = 1;
    l->next_cid = 0x0040;
}

static uint8_t new_id(l2_t *l)
{
    uint8_t id = l->next_id++;
    if (!l->next_id) l->next_id = 1;
    return id;
}

static uint16_t new_cid(l2_t *l)
{
    int k;
    for (;;) {
        uint16_t c = l->next_cid++;
        if (l->next_cid < 0x0040) l->next_cid = 0x0040;
        for (k = 0; k < L2_MAX_CH; k++)
            if (l->ch[k].state != L2_FREE && l->ch[k].lcid == c) break;
        if (k == L2_MAX_CH) return c;
    }
}

static int alloc(l2_t *l)
{
    int k;
    for (k = 0; k < L2_MAX_CH; k++)
        if (l->ch[k].state == L2_FREE) {
            memset(&l->ch[k], 0, sizeof l->ch[k]);
            l->ch[k].lcid = new_cid(l);
            l->ch[k].rmtu = L2_MTU;
            l->ch[k].since = l->now;
            return k;
        }
    return -1;
}

static int by_lcid(l2_t *l, uint16_t handle, uint16_t cid)
{
    int k;
    for (k = 0; k < L2_MAX_CH; k++)
        if (l->ch[k].state != L2_FREE && l->ch[k].handle == handle && l->ch[k].lcid == cid)
            return k;
    return -1;
}

// One signalling command in a PDU of its own.
static int sig(l2_t *l, uint16_t handle, uint8_t code, uint8_t id,
               const uint8_t *data, int n)
{
    uint8_t b[4 + 4 + 64];
    if (n > 64) return -1;
    put16(b, (uint16_t)(4 + n));
    put16(b + 2, L2_CID_SIG);
    b[4] = code;
    b[5] = id;
    put16(b + 6, (uint16_t)n);
    if (n) memcpy(b + 8, data, (size_t)n);
    return l->send(l->up, handle, b, 8 + n);
}

static void conf_req(l2_t *l, int k)
{
    l2_ch_t *c = &l->ch[k];
    uint8_t d[8];
    put16(d, c->rcid);
    put16(d + 2, 0);                // flags: no continuation
    d[4] = 0x01;                    // MTU
    d[5] = 2;
    put16(d + 6, L2_MTU);
    c->pend_id = new_id(l);
    c->conf_sent = 1;
    c->since = l->now;
    sig(l, c->handle, SIG_CONF_REQ, c->pend_id, d, 8);
}

static void free_ch(l2_t *l, int k, int why)
{
    int was = l->ch[k].state;
    l->ch[k].state = L2_FREE;
    if (was != L2_FREE && l->closed) l->closed(l->up, k, why);
}

static void maybe_open(l2_t *l, int k)
{
    l2_ch_t *c = &l->ch[k];
    if (c->state == L2_CONFIG && c->our_conf_ok && c->their_conf_ok) {
        c->state = L2_OPEN;
        if (l->opened) l->opened(l->up, k);
    }
}

int l2_connect(l2_t *l, uint16_t handle, uint16_t psm)
{
    int k = alloc(l);
    uint8_t d[4];
    if (k < 0) return -1;
    l->ch[k].state = L2_WAIT_CONN;
    l->ch[k].handle = handle;
    l->ch[k].psm = psm;
    l->ch[k].pend_id = new_id(l);
    put16(d, psm);
    put16(d + 2, l->ch[k].lcid);
    if (sig(l, handle, SIG_CONN_REQ, l->ch[k].pend_id, d, 4) != 0) {
        l->ch[k].state = L2_FREE;
        return -1;
    }
    return k;
}

int l2_send(l2_t *l, int k, const uint8_t *p, int n)
{
    uint8_t b[4 + 256];
    l2_ch_t *c;
    if (k < 0 || k >= L2_MAX_CH) return -1;
    c = &l->ch[k];
    if (c->state != L2_OPEN || n > c->rmtu || n > 256) return -1;
    put16(b, (uint16_t)n);
    put16(b + 2, c->rcid);
    memcpy(b + 4, p, (size_t)n);
    return l->send(l->up, c->handle, b, 4 + n);
}

void l2_close(l2_t *l, int k)
{
    l2_ch_t *c;
    uint8_t d[4];
    if (k < 0 || k >= L2_MAX_CH) return;
    c = &l->ch[k];
    if (c->state == L2_FREE || c->state == L2_WAIT_DISC) return;
    if (c->state == L2_WAIT_CONN) { free_ch(l, k, L2_OK); return; }
    put16(d, c->rcid);
    put16(d + 2, c->lcid);
    c->pend_id = new_id(l);
    c->state = L2_WAIT_DISC;
    c->since = l->now;
    sig(l, c->handle, SIG_DISC_REQ, c->pend_id, d, 4);
}

void l2_link_gone(l2_t *l, uint16_t handle)
{
    int k;
    for (k = 0; k < L2_MAX_CH; k++)
        if (l->ch[k].state != L2_FREE && l->ch[k].handle == handle)
            free_ch(l, k, L2_LINK_GONE);
}

void l2_step(l2_t *l)
{
    int k;
    for (k = 0; k < L2_MAX_CH; k++) {
        l2_ch_t *c = &l->ch[k];
        if (c->state == L2_FREE || c->state == L2_OPEN) continue;
        if (l->now - c->since >= L2_TIMEOUT_MS) free_ch(l, k, L2_TIMEOUT);
    }
}

// -- what the other side sends --

static void on_conn_req(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint8_t r[8];
    uint16_t psm, scid;
    int k, res;
    if (n < 4) return;
    psm = LE16(d);
    scid = LE16(d + 2);
    res = l->accept ? l->accept(l->up, handle, psm) : L2_NO_PSM;
    k = res == L2_OK ? alloc(l) : -1;
    if (res == L2_OK && k < 0) res = L2_NO_RESOURCES;
    put16(r, k >= 0 ? l->ch[k].lcid : 0);
    put16(r + 2, scid);
    put16(r + 4, (uint16_t)res);
    put16(r + 6, 0);
    sig(l, handle, SIG_CONN_RSP, id, r, 8);
    if (k < 0) return;
    l->ch[k].state = L2_CONFIG;
    l->ch[k].incoming = 1;
    l->ch[k].handle = handle;
    l->ch[k].psm = psm;
    l->ch[k].rcid = scid;
    conf_req(l, k);
}

static void on_conn_rsp(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint16_t dcid, scid, res;
    int k;
    if (n < 8) return;
    dcid = LE16(d);
    scid = LE16(d + 2);
    res = LE16(d + 4);
    k = by_lcid(l, handle, scid);
    if (k < 0 || l->ch[k].state != L2_WAIT_CONN || l->ch[k].pend_id != id) return;
    if (res == 1) { l->ch[k].since = l->now; return; }     // pending
    if (res != 0) { free_ch(l, k, res); return; }
    l->ch[k].rcid = dcid;
    l->ch[k].state = L2_CONFIG;
    conf_req(l, k);
}

static void on_conf_req(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint8_t r[6];
    uint16_t dcid, flags;
    int k, i;
    if (n < 4) return;
    dcid = LE16(d);
    flags = LE16(d + 2);
    k = by_lcid(l, handle, dcid);
    if (k < 0) {
        uint8_t rj[6];
        put16(rj, 0x0002);              // invalid CID
        put16(rj + 2, dcid);
        put16(rj + 4, 0);
        sig(l, handle, SIG_REJECT, id, rj, 6);
        return;
    }
    // Options: the MTU is kept; the rest (flush timeout, QoS, basic
    // mode) accepted as they are.
    for (i = 4; i + 2 <= n; ) {
        uint8_t t = d[i] & 0x7f, len = d[i + 1];
        if (i + 2 + len > n) break;
        if (t == 0x01 && len >= 2) l->ch[k].rmtu = LE16(d + i + 2);
        i += 2 + len;
    }
    put16(r, l->ch[k].rcid);
    put16(r + 2, flags & 1);            // continuation as asked
    put16(r + 4, 0);                    // success
    sig(l, handle, SIG_CONF_RSP, id, r, 6);
    if (!(flags & 1)) {
        l->ch[k].their_conf_ok = 1;
        if (!l->ch[k].conf_sent && l->ch[k].state == L2_CONFIG) conf_req(l, k);
        maybe_open(l, k);
    }
}

static void on_conf_rsp(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint16_t scid, res;
    int k;
    if (n < 6) return;
    scid = LE16(d);
    res = LE16(d + 4);
    k = by_lcid(l, handle, scid);
    if (k < 0 || l->ch[k].pend_id != id) return;
    if (res == 4) { l->ch[k].since = l->now; return; }      // pending
    if (res != 0) {
        // Our MTU is the default and the only option: nothing to give.
        l2_close(l, k);
        return;
    }
    l->ch[k].our_conf_ok = 1;
    maybe_open(l, k);
}

static void on_disc_req(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint8_t r[4];
    int k;
    if (n < 4) return;
    k = by_lcid(l, handle, LE16(d));
    put16(r, LE16(d));
    put16(r + 2, LE16(d + 2));
    sig(l, handle, SIG_DISC_RSP, id, r, 4);
    if (k >= 0) free_ch(l, k, L2_OK);
}

static void on_disc_rsp(l2_t *l, uint16_t handle, const uint8_t *d, int n)
{
    int k;
    if (n < 4) return;
    k = by_lcid(l, handle, LE16(d + 2));
    if (k >= 0 && l->ch[k].state == L2_WAIT_DISC) free_ch(l, k, L2_OK);
}

static void on_info_req(l2_t *l, uint16_t handle, uint8_t id, const uint8_t *d, int n)
{
    uint8_t r[12];
    uint16_t type;
    if (n < 2) return;
    type = LE16(d);
    put16(r, type);
    if (type == 0x0002) {               // extended features: none
        put16(r + 2, 0);
        memset(r + 4, 0, 4);
        sig(l, handle, SIG_INFO_RSP, id, r, 8);
    } else if (type == 0x0003) {        // fixed channels: signalling
        put16(r + 2, 0);
        memset(r + 4, 0, 8);
        r[4] = 0x02;
        sig(l, handle, SIG_INFO_RSP, id, r, 12);
    } else {
        put16(r + 2, 1);                // not supported
        sig(l, handle, SIG_INFO_RSP, id, r, 4);
    }
}

static void signalling(l2_t *l, uint16_t handle, const uint8_t *p, int n)
{
    while (n >= 4) {
        uint8_t code = p[0], id = p[1];
        int len = LE16(p + 2);
        const uint8_t *d = p + 4;
        if (4 + len > n) { l->bad++; return; }
        switch (code) {
        case SIG_CONN_REQ: on_conn_req(l, handle, id, d, len); break;
        case SIG_CONN_RSP: on_conn_rsp(l, handle, id, d, len); break;
        case SIG_CONF_REQ: on_conf_req(l, handle, id, d, len); break;
        case SIG_CONF_RSP: on_conf_rsp(l, handle, id, d, len); break;
        case SIG_DISC_REQ: on_disc_req(l, handle, id, d, len); break;
        case SIG_DISC_RSP: on_disc_rsp(l, handle, d, len); break;
        case SIG_ECHO_REQ: sig(l, handle, SIG_ECHO_RSP, id, NULL, 0); break;
        case SIG_INFO_REQ: on_info_req(l, handle, id, d, len); break;
        case SIG_REJECT: {
            // A request of ours refused outright: the channel fails.
            int k;
            l->rejects++;
            for (k = 0; k < L2_MAX_CH; k++)
                if (l->ch[k].state != L2_FREE && l->ch[k].handle == handle &&
                    l->ch[k].pend_id == id && l->ch[k].state != L2_OPEN)
                    free_ch(l, k, L2_REFUSED_CONF);
            break;
        }
        case SIG_ECHO_RSP:
        case SIG_INFO_RSP:
            break;
        default: {
            uint8_t rj[2] = { 0, 0 };   // command not understood
            sig(l, handle, SIG_REJECT, id, rj, 2);
            break;
        }
        }
        p += 4 + len;
        n -= 4 + len;
    }
}

void l2_rx(l2_t *l, uint16_t handle, const uint8_t *pdu, int n)
{
    uint16_t len, cid;
    int k;
    if (n < 4) { l->bad++; return; }
    len = LE16(pdu);
    cid = LE16(pdu + 2);
    if (len != n - 4) { l->bad++; return; }
    if (cid == L2_CID_SIG) { signalling(l, handle, pdu + 4, len); return; }
    k = by_lcid(l, handle, cid);
    if (k < 0 || l->ch[k].state != L2_OPEN) return;
    if (l->data) l->data(l->up, k, pdu + 4, len);
}
