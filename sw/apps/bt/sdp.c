/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * SDP for bt. See sdp.h.
 *
 * Written from the Bluetooth Core Specification, Vol 3 Part B, and the
 * HID Profile's service record attributes. No other host's code was
 * read.
 *
 * SDP is big-endian. A PDU is an ID (1), a transaction ID (2), a
 * parameter length (2), the parameters. Values are data elements: a
 * header byte (type in 7:3, size index in 2:0), then, for the variable
 * sizes, a length of 1, 2 or 4 bytes, then the data. A record is a
 * sequence of (attribute ID, value) pairs; a ServiceSearchAttribute
 * response holds a sequence of records, possibly in several pieces
 * tied by a continuation state.
 */

#include <string.h>
#include "sdp.h"

#define BE16(p)     ((uint16_t)(((p)[0] << 8) | (p)[1]))
#define BE32(p)     (((uint32_t)(p)[0] << 24) | ((uint32_t)(p)[1] << 16) | \
                     ((uint32_t)(p)[2] << 8) | (p)[3])

#define PDU_ERROR   0x01
#define PDU_SSA_REQ 0x06
#define PDU_SSA_RSP 0x07

int sdp_request(sdp_q_t *q, uint8_t *o, int cap)
{
    static const uint8_t params[] = {
        0x35, 0x03, 0x19, 0x11, 0x24,       // search: DES { UUID16 HID }
        0x01, 0x80,                         // at most 384 bytes a response
        0x35, 0x05, 0x0a, 0x02, 0x00, 0x02, 0x0e,  // DES { 0x0200-0x020E }
    };
    int n = (int)sizeof params, c = 1 + q->cont[0];
    if (5 + n + c > cap) return -1;
    o[0] = PDU_SSA_REQ;
    o[1] = (uint8_t)(q->tid >> 8);
    o[2] = (uint8_t)q->tid;
    o[3] = (uint8_t)((n + c) >> 8);
    o[4] = (uint8_t)(n + c);
    memcpy(o + 5, params, (size_t)n);
    memcpy(o + 5 + n, q->cont, (size_t)c);
    return 5 + n + c;
}

int sdp_response(sdp_q_t *q, const uint8_t *p, int n)
{
    int plen, cnt, cl;
    if (n < 5 || BE16(p + 1) != q->tid) return 0;      // not the answer
    plen = BE16(p + 3);
    if (5 + plen > n) { q->failed = 1; return -1; }
    if (p[0] != PDU_SSA_RSP || plen < 3) { q->failed = 1; return -1; }
    cnt = BE16(p + 5);
    if (2 + cnt + 1 > plen) { q->failed = 1; return -1; }
    cl = p[7 + cnt];
    if (cl > 16 || 2 + cnt + 1 + cl > plen) { q->failed = 1; return -1; }
    if (q->have + cnt > SDP_BUF) { q->failed = 1; return -1; }
    memcpy(q->buf + q->have, p + 7, (size_t)cnt);
    q->have = (uint16_t)(q->have + cnt);
    q->cont[0] = (uint8_t)cl;
    memcpy(q->cont + 1, p + 8 + cnt, (size_t)cl);
    q->tid++;
    if (cl) return 0;
    q->done = 1;
    return 1;
}

// A data element at p: its type, where its data starts and how long it
// is. 0, or -1 if it runs past the end.
static int elem(const uint8_t *p, int n, uint8_t *type, int *at, int *len)
{
    int si;
    static const int fixed[5] = { 1, 2, 4, 8, 16 };
    if (n < 1) return -1;
    *type = p[0] >> 3;
    si = p[0] & 7;
    if (*type == 0) { *at = 1; *len = 0; return 0; }   // nil
    if (si < 5) { *at = 1; *len = fixed[si]; }
    else if (si == 5) { if (n < 2) return -1; *at = 2; *len = p[1]; }
    else if (si == 6) { if (n < 3) return -1; *at = 3; *len = BE16(p + 1); }
    else { if (n < 5) return -1; *at = 5; *len = (int)BE32(p + 1); }
    if (*len < 0 || *at + *len > n) return -1;
    return 0;
}

static uint32_t uint_of(const uint8_t *p, int len)
{
    uint32_t v = 0;
    int k;
    for (k = 0; k < len && k < 4; k++) v = (v << 8) | p[len > 4 ? len - 4 + k : k];
    return v;
}

// HIDDescriptorList: DES { DES { uint8 type, string descriptor } ... }.
// The first of type 0x22 (a report descriptor) is kept.
static void desc_list(const uint8_t *p, int n, sdp_hid_t *o)
{
    uint8_t t;
    int at, len, i = 0;
    while (i < n) {
        const uint8_t *e = p + i;
        if (elem(e, n - i, &t, &at, &len) != 0) return;
        if (t == 6) {
            const uint8_t *q = e + at;
            int qn = len, a2, l2, a3, l3;
            uint8_t t2, t3;
            if (elem(q, qn, &t2, &a2, &l2) == 0 && t2 == 1 &&
                elem(q + a2 + l2, qn - a2 - l2, &t3, &a3, &l3) == 0 && t3 == 4 &&
                uint_of(q + a2, l2) == 0x22 && !o->desc_len) {
                int keep = l3 > SDP_DESC_MAX ? SDP_DESC_MAX : l3;
                memcpy(o->desc, q + a2 + l2 + a3, (size_t)keep);
                o->desc_len = (uint16_t)keep;
            }
        }
        i += at + len;
    }
}

int sdp_parse_hid(const uint8_t *p, int n, sdp_hid_t *o)
{
    uint8_t t;
    int at, len, ra, rl, i;
    memset(o, 0, sizeof *o);
    // The list of records; the first is the one.
    if (elem(p, n, &t, &at, &len) != 0 || t != 6) return -1;
    p += at;
    n = len;
    if (elem(p, n, &t, &ra, &rl) != 0 || t != 6) return -1;
    p += ra;
    n = rl;
    for (i = 0; i < n; ) {
        int ia, il, va, vl;
        uint8_t it, vt;
        uint16_t id;
        if (elem(p + i, n - i, &it, &ia, &il) != 0 || it != 1) return -1;
        id = (uint16_t)uint_of(p + i + ia, il);
        i += ia + il;
        if (elem(p + i, n - i, &vt, &va, &vl) != 0) return -1;
        switch (id) {
        case 0x0204: if (vt == 5) o->virtual_cable = p[i + va] != 0; break;
        case 0x0205: if (vt == 5) o->reconnect_initiate = p[i + va] != 0; break;
        case 0x0206: if (vt == 6) desc_list(p + i + va, vl, o); break;
        case 0x020d: if (vt == 5) o->normally_connectable = p[i + va] != 0; break;
        case 0x020e: if (vt == 5) o->boot_device = p[i + va] != 0; break;
        default: break;
        }
        i += va + vl;
    }
    o->found = o->desc_len > 0;
    return o->found ? 0 : -1;
}
