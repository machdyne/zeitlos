/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * `bt trace` in the btsnoop format. See bttrace.h.
 *
 *   header   "btsnoop\0", version 1, datalink 1002 (H4)   16 bytes
 *   record   original length, included length, flags,
 *            cumulative drops (each 32 bits), timestamp (64 bits),
 *            all big-endian; then the packet, its H4 type byte first
 *   flags    bit 0: 1 from the controller; bit 1: 1 a command or event
 *   time     microseconds since "0 AD" as btsnoop readers count it:
 *            1970 is 0x00dcddb30f2f8000 (Wireshark and the format's
 *            other readers decode with this constant, a few days off a
 *            proleptic Gregorian count, so it is used as it is)
 */

#include <string.h>
#include "bttrace.h"

#define EPOCH_1970  0x00dcddb30f2f8000ull

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

int bttrace_flush(bttrace_t *t)
{
    if (!t->n) return 0;
    if (t->write(t->up, t->buf, t->n) != t->n) {
        t->on = 0;
        t->n = 0;
        return -1;
    }
    t->n = 0;
    return 0;
}

static void put(bttrace_t *t, const uint8_t *p, int n)
{
    while (n > 0 && t->on) {
        int m = BTTRACE_BUF - t->n;
        if (m > n) m = n;
        memcpy(t->buf + t->n, p, (size_t)m);
        t->n += m;
        p += m;
        n -= m;
        if (t->n == BTTRACE_BUF) bttrace_flush(t);
    }
}

int bttrace_start(bttrace_t *t)
{
    uint8_t h[16];
    memcpy(h, "btsnoop", 8);            // with its NUL
    be32(h + 8, 1);
    be32(h + 12, 1002);
    t->on = 1;
    t->full = 0;
    t->n = 0;
    t->bytes = 16;
    t->packets = t->dropped = 0;
    put(t, h, 16);
    return bttrace_flush(t);
}

void bttrace_packet(bttrace_t *t, int in, uint8_t type, const uint8_t *p, int n,
                    uint64_t usec)
{
    uint8_t r[25];
    uint64_t ts = usec + EPOCH_1970;
    if (!t->on || n < 0) return;
    if (t->bytes + 24 + 1 + (uint32_t)n > t->max) {
        t->full = 1;
        t->dropped++;
        return;
    }
    be32(r, (uint32_t)n + 1);
    be32(r + 4, (uint32_t)n + 1);
    be32(r + 8, (uint32_t)((in ? 1 : 0) | (type == 1 || type == 4 ? 2 : 0)));
    be32(r + 12, t->dropped);
    be32(r + 16, (uint32_t)(ts >> 32));
    be32(r + 20, (uint32_t)ts);
    r[24] = type;
    put(t, r, 25);
    put(t, p, n);
    t->bytes += 25 + (uint32_t)n;
    t->packets++;
}
