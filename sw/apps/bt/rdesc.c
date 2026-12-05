/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * HID report descriptors and reports, for bt. See rdesc.h.
 *
 * Written from the Device Class Definition for HID 1.11 and the HID
 * Usage Tables. No other parser's code was read.
 *
 * -- How a descriptor is read --
 *
 * Items are a prefix byte (size in bits 1:0 -- 0, 1, 2 or 4 bytes --
 * type in 3:2, tag in 7:4) and their data. Global items (usage page,
 * logical minimum, report size, count, ID) hold until changed; local
 * items (usages, usage minimum and maximum) only until the next main
 * item. Each Input or Output main item lays out `count` fields of
 * `size` bits, one after the other, from where the last one of the
 * same report ended; each report ID has its own running offset. A
 * constant item is padding. A variable item is one usage per field; an
 * array item is `count` slots each holding a usage (the usage minimum
 * plus its value).
 */

#include <string.h>
#include "rdesc.h"

#define PAGE_DESKTOP    0x01
#define PAGE_KEYBOARD   0x07
#define PAGE_LED        0x08
#define PAGE_BUTTON     0x09
#define PAGE_CONSUMER   0x0c

#define MAX_IDS         8
#define MAX_USAGES      16

typedef struct {
    uint8_t id;
    uint16_t in_bits, out_bits;
} rd_off_t;

static uint32_t item_u(const uint8_t *p, int sz)
{
    uint32_t v = 0;
    int k;
    for (k = 0; k < sz; k++) v |= (uint32_t)p[k] << (8 * k);
    return v;
}

static int32_t item_s(const uint8_t *p, int sz)
{
    uint32_t v = item_u(p, sz);
    if (sz == 1) return (int8_t)v;
    if (sz == 2) return (int16_t)v;
    return (int32_t)v;
}

static void set(rd_field_t *f, uint8_t id, uint16_t bit, uint8_t size,
                uint8_t count, uint8_t sign, uint16_t umin)
{
    if (f->size) return;            // the first one found is kept
    f->id = id;
    f->bit = bit;
    f->size = size;
    f->count = count;
    f->sign = sign;
    f->usage_min = umin;
}

int rd_parse(rd_t *d, const uint8_t *p, int n)
{
    rd_off_t off[MAX_IDS];
    int noff = 0, cur = -1, i = 0, k;
    // globals
    uint16_t page = 0;
    int32_t lmin = 0;
    uint8_t rsize = 0, rcount = 0, rid = 0;
    // locals
    uint32_t usages[MAX_USAGES];
    int nusages = 0;
    uint32_t umin = 0, umax = 0;
    int have_range = 0;

    memset(d, 0, sizeof *d);
    memset(off, 0, sizeof off);
    off[0].id = 0;
    noff = 1;
    cur = 0;

    while (i < n) {
        uint8_t b = p[i];
        int sz = b & 3, type = (b >> 2) & 3, tag = b >> 4;
        const uint8_t *v;
        if (sz == 3) sz = 4;
        if (b == 0xfe) {                    // a long item: skipped
            if (i + 2 >= n) break;
            i += 3 + p[i + 1];
            continue;
        }
        if (i + 1 + sz > n) { d->errors++; break; }
        v = p + i + 1;
        i += 1 + sz;

        if (type == 1) {                    // global
            switch (tag) {
            case 0x0: page = (uint16_t)item_u(v, sz); break;
            case 0x1: lmin = item_s(v, sz); break;
            case 0x7: rsize = (uint8_t)item_u(v, sz); break;
            case 0x8:                       // report ID
                rid = (uint8_t)item_u(v, sz);
                d->ids = 1;
                for (k = 0; k < noff; k++) if (off[k].id == rid) break;
                if (k == noff) {
                    if (noff >= MAX_IDS) { d->errors++; k = 0; }
                    else { off[noff].id = rid; off[noff].in_bits = off[noff].out_bits = 0; noff++; }
                }
                cur = k;
                break;
            case 0x9: rcount = (uint8_t)item_u(v, sz); break;
            default: break;                 // max, units, push/pop: not needed
            }
            continue;
        }
        if (type == 2) {                    // local
            uint32_t u = item_u(v, sz);
            // A 4-byte usage carries its own page in the high half.
            if (sz < 4) u |= (uint32_t)page << 16;
            switch (tag) {
            case 0x0: if (nusages < MAX_USAGES) usages[nusages++] = u; break;
            case 0x1: umin = u; have_range |= 1; break;
            case 0x2: umax = u; have_range |= 2; break;
            default: break;
            }
            continue;
        }
        if (type != 0) continue;            // reserved

        // main
        if (tag == 0x8 || tag == 0x9) {     // Input, Output
            uint32_t flags = item_u(v, sz);
            int out = tag == 0x9;
            uint16_t *pos = out ? &off[cur].out_bits : &off[cur].in_bits;
            uint16_t base = *pos;
            uint8_t sign = lmin < 0;
            uint16_t upage = (uint16_t)((nusages ? usages[0] : umin) >> 16);
            if (!upage) upage = page;

            if (flags & 1) {
                // constant: padding
            } else if (flags & 2) {
                // variable: one usage a field
                for (k = 0; k < rcount; k++) {
                    uint32_t u;
                    uint16_t up, us;
                    uint16_t bit = (uint16_t)(base + k * rsize);
                    if (k < nusages) u = usages[k];
                    else if (have_range == 3 && umin + (uint32_t)(k - nusages) <= umax)
                        u = umin + (uint32_t)(k - nusages);
                    else if (nusages) u = usages[nusages - 1];
                    else u = 0;
                    up = (uint16_t)(u >> 16);
                    us = (uint16_t)u;
                    if (!up) up = page;
                    if (!out && up == PAGE_KEYBOARD && us >= 0xe0 && us <= 0xe7 && rsize == 1)
                        set(&d->mod[us - 0xe0], rid, bit, 1, 1, 0, 0);
                    else if (!out && up == PAGE_KEYBOARD && rsize == 1 && !d->keymap.size) {
                        // a key bitmap: from here, as far as the range goes
                        uint16_t first = us;
                        int len = rcount - k;
                        set(&d->keymap, rid, bit, 1, (uint8_t)len, 0, first);
                        break;
                    } else if (!out && up == PAGE_BUTTON && us >= 1 && us <= 3)
                        set(&d->btn[us - 1], rid, bit, rsize, 1, 0, 0);
                    else if (!out && up == PAGE_DESKTOP && us == 0x30)
                        set(&d->x, rid, bit, rsize, 1, sign, 0);
                    else if (!out && up == PAGE_DESKTOP && us == 0x31)
                        set(&d->y, rid, bit, rsize, 1, sign, 0);
                    else if (!out && up == PAGE_DESKTOP && us == 0x38)
                        set(&d->wheel, rid, bit, rsize, 1, sign, 0);
                    else if (!out && up == PAGE_CONSUMER && rsize == 1 &&
                             (us == 0xe9 || us == 0xea || us == 0xe2)) {
                        int c;
                        for (c = 0; c < 6 && d->cons_bit[c].size; c++) { }
                        if (c < 6) {
                            set(&d->cons_bit[c], rid, bit, 1, 1, 0, 0);
                            d->cons_usage[c] = us;
                        }
                    } else if (out && up == PAGE_LED && us >= 1 && us <= 3 && rsize == 1)
                        set(&d->led[us - 1], rid, bit, 1, 1, 0, 0);
                }
            } else {
                // array: count slots of rsize bits, each a usage
                uint16_t first = (uint16_t)(have_range & 1 ? umin : (nusages ? usages[0] : 0));
                if (!out && upage == PAGE_KEYBOARD)
                    set(&d->keys, rid, base, rsize, rcount, 0, first);
                else if (!out && upage == PAGE_CONSUMER)
                    set(&d->cons_arr, rid, base, rsize, rcount, 0, first);
            }
            *pos = (uint16_t)(base + rsize * rcount);
        }
        // Input, Output, Feature, Collection, End Collection: locals end
        nusages = 0;
        have_range = 0;
        umin = umax = 0;
    }

    // The output report holding the LEDs, and how long it is.
    for (k = 0; k < 3; k++) if (d->led[k].size) break;
    if (k < 3) {
        int j;
        for (j = 0; j < noff; j++)
            if (off[j].id == d->led[k].id)
                d->led_bytes = (uint8_t)((off[j].out_bits + 7) / 8);
    }
    return rd_has_keyboard(d) || rd_has_pointer(d) ? 0 : -1;
}

void rd_boot(rd_t *d)
{
    int k;
    memset(d, 0, sizeof *d);
    d->ids = 1;
    for (k = 0; k < 8; k++) set(&d->mod[k], 1, (uint16_t)k, 1, 1, 0, 0);
    set(&d->keys, 1, 16, 8, 6, 0, 0);
    for (k = 0; k < 3; k++) set(&d->btn[k], 2, (uint16_t)k, 1, 1, 0, 0);
    set(&d->x, 2, 8, 8, 1, 1, 0);
    set(&d->y, 2, 16, 8, 1, 1, 0);
    for (k = 0; k < 3; k++) set(&d->led[k], 1, (uint16_t)k, 1, 1, 0, 0);
    d->led_bytes = 1;
}

int rd_has_keyboard(const rd_t *d)
{
    return d->keys.size || d->keymap.size;
}

int rd_has_pointer(const rd_t *d)
{
    return d->x.size && d->y.size;
}

// `size` bits from `bit` on, little-endian, as the report holds them.
static uint32_t bits(const uint8_t *p, int n, uint16_t bit, uint8_t size)
{
    uint32_t v = 0;
    int k;
    for (k = 0; k < size; k++) {
        int b = bit + k;
        if (b / 8 >= n) break;
        if (p[b / 8] & (1u << (b % 8))) v |= 1u << k;
    }
    return v;
}

static int32_t sbits(const uint8_t *p, int n, const rd_field_t *f)
{
    uint32_t v = bits(p, n, f->bit, f->size);
    if (f->sign && f->size < 32 && (v & (1u << (f->size - 1))))
        v |= ~0u << f->size;
    return (int32_t)v;
}

static int mine(const rd_field_t *f, uint8_t id)
{
    return f->size && f->id == id;
}

static int16_t clamp16(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

int rd_input(const rd_t *d, const uint8_t *p, int n, rd_report_t *o)
{
    uint8_t id = 0;
    int k, any = 0;

    memset(o, 0, sizeof *o);
    if (d->ids) {
        if (n < 1) return -1;
        id = p[0];
        p++;
        n--;
    }

    // keyboard
    for (k = 0; k < 8; k++)
        if (mine(&d->mod[k], id)) {
            o->has_keys = 1;
            if (bits(p, n, d->mod[k].bit, 1)) o->mods |= (uint8_t)(1u << k);
        }
    if (mine(&d->keys, id)) {
        o->has_keys = 1;
        for (k = 0; k < d->keys.count; k++) {
            uint32_t u = bits(p, n, (uint16_t)(d->keys.bit + k * d->keys.size), d->keys.size);
            u += d->keys.usage_min;
            if (u == 0) continue;
            if (u >= 1 && u <= 3) { o->rollover = 1; continue; }  // ErrorRollOver etc.
            if (u > 0xff || o->nkeys >= RD_MAX_KEYS) continue;
            o->keys[o->nkeys++] = (uint8_t)u;
        }
    }
    if (mine(&d->keymap, id)) {
        o->has_keys = 1;
        for (k = 0; k < d->keymap.count; k++) {
            uint32_t u = (uint32_t)d->keymap.usage_min + (uint32_t)k;
            if (u >= 0xe0 || u < 4) continue;
            if (!bits(p, n, (uint16_t)(d->keymap.bit + k), 1)) continue;
            if (o->nkeys < RD_MAX_KEYS) o->keys[o->nkeys++] = (uint8_t)u;
        }
    }

    // pointer
    for (k = 0; k < 3; k++)
        if (mine(&d->btn[k], id)) {
            o->has_ptr = 1;
            if (bits(p, n, d->btn[k].bit, d->btn[k].size)) o->buttons |= (uint8_t)(1u << k);
        }
    if (mine(&d->x, id)) { o->has_ptr = 1; o->dx = clamp16(sbits(p, n, &d->x)); }
    if (mine(&d->y, id)) { o->has_ptr = 1; o->dy = clamp16(sbits(p, n, &d->y)); }
    if (mine(&d->wheel, id)) { o->has_ptr = 1; o->wheel = clamp16(sbits(p, n, &d->wheel)); }

    // consumer
    for (k = 0; k < 6; k++)
        if (mine(&d->cons_bit[k], id)) {
            o->has_cons = 1;
            if (bits(p, n, d->cons_bit[k].bit, 1)) {
                uint16_t u = d->cons_usage[k];
                o->cons |= u == 0xe9 ? RD_CONS_VOLUP : u == 0xea ? RD_CONS_VOLDOWN : RD_CONS_MUTE;
            }
        }
    if (mine(&d->cons_arr, id)) {
        o->has_cons = 1;
        for (k = 0; k < d->cons_arr.count; k++) {
            uint32_t u = bits(p, n, (uint16_t)(d->cons_arr.bit + k * d->cons_arr.size),
                              d->cons_arr.size) + d->cons_arr.usage_min;
            if (u == 0xe9) o->cons |= RD_CONS_VOLUP;
            else if (u == 0xea) o->cons |= RD_CONS_VOLDOWN;
            else if (u == 0xe2) o->cons |= RD_CONS_MUTE;
        }
    }

    any = o->has_keys || o->has_ptr || o->has_cons;
    return any ? 0 : -1;
}

int rd_leds(const rd_t *d, uint8_t locks, uint8_t *out, int cap)
{
    int k, at = 0, len;
    uint8_t id = 0;
    for (k = 0; k < 3; k++) if (d->led[k].size) { id = d->led[k].id; break; }
    if (k == 3 || !d->led_bytes) return 0;
    len = d->led_bytes + (d->ids ? 1 : 0);
    if (len > cap) return 0;
    memset(out, 0, (size_t)len);
    if (d->ids) out[at++] = id;
    for (k = 0; k < 3; k++) {
        const rd_field_t *f = &d->led[k];
        if (!f->size || f->id != id || !(locks & (1u << k))) continue;
        out[at + f->bit / 8] |= (uint8_t)(1u << (f->bit % 8));
    }
    return len;
}
