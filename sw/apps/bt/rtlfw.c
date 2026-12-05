/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A Realtek controller's firmware patch: which chip, which file, which
 * patch in it, and the pieces to send. See rtlfw.h -- not clean-room;
 * FreeBSD's rtlbtfw (BSD-2-Clause) was the reference.
 *
 * -- The firmware file (the "Realtech" format) --
 *
 *   0   "Realtech"                       8 bytes
 *   8   firmware version                 4
 *   12  number of patches, n             2, little-endian
 *   14  chip IDs                         n x 2
 *       patch lengths                    n x 2
 *       patch offsets                    n x 4, from the start of the file
 *   ...
 *   the end: the project ID among instructions read backwards -- each
 *       its data, then a length byte, then an opcode byte, the last
 *       before the end; 0x00 is the project ID (one byte), 0xff stops --
 *       and last of all 51 04 fd 77.
 *
 * The patch for a controller is the one whose chip ID is its ROM version
 * plus one. It is sent with its last four bytes replaced by the file's
 * firmware version, and the config file (if there is one) after it, in
 * pieces of 252 bytes: each piece led by an index counting from 0, which
 * after 0x7f goes on from 1, and the last piece's index with 0x80 set.
 */

#include <string.h>
#include "rtlfw.h"

#define LE16(p)  ((uint16_t)((p)[0] | ((p)[1] << 8)))
#define LE32(p)  ((uint32_t)(p)[0] | ((uint32_t)(p)[1] << 8) | ((uint32_t)(p)[2] << 16) | \
                  ((uint32_t)(p)[3] << 24))

// ROM-mode LMP subversions
#define LMP_8723A   0x1200
#define LMP_8723B   0x8723
#define LMP_8821A   0x8821
#define LMP_8761A   0x8761
#define LMP_8822B   0x8822
#define LMP_8703B   0x8703

// The chips whose files are in the "Realtech" format.
static const rtlfw_ic_t ics[] = {
    { LMP_8723B, 0xb, 0x6, 0,               "rtl8723b" },
    { LMP_8723B, 0xd, 0x8, RTLFW_IC_CONFIG, "rtl8723d" },
    { LMP_8821A, 0xa, 0x6, 0,               "rtl8821a" },
    { LMP_8821A, 0xc, 0x8, 0,               "rtl8821c" },
    { LMP_8761A, 0xa, 0x6, 0,               "rtl8761a" },
    { LMP_8761A, 0xb, 0xa, 0,               "rtl8761bu" },   // TP-Link UB500
    { LMP_8822B, 0xc, 0xa, 0,               "rtl8822cu" },
    { LMP_8822B, 0xb, 0x7, RTLFW_IC_CONFIG, "rtl8822b" },
};

// What a project ID in the file says the file is for.
static uint16_t project_lmp(uint8_t id)
{
    switch (id) {
    case 0:  return LMP_8723A;
    case 1:  return LMP_8723B;
    case 2:  return LMP_8821A;
    case 3:  return LMP_8761A;
    case 7:  return LMP_8703B;
    case 8:  return LMP_8822B;
    case 9:  return LMP_8723B;      // 8723DU
    case 10: return LMP_8821A;      // 8821CU
    case 13: return LMP_8822B;      // 8822CU
    case 14: return LMP_8761A;      // 8761BU
    case 19: return LMP_8723B;      // 8723FU
    case 33: return LMP_8822B;      // 8822EU
    default: return 0;
    }
}

const rtlfw_ic_t *rtlfw_ic(uint16_t manuf, uint16_t lmp_sub, uint16_t hci_rev, uint8_t hci_ver)
{
    unsigned k;
    if (manuf != 0x005d) return 0;
    for (k = 0; k < sizeof ics / sizeof ics[0]; k++)
        if (ics[k].lmp_sub == lmp_sub && ics[k].hci_rev == hci_rev && ics[k].hci_ver == hci_ver)
            return &ics[k];
    return 0;
}

static int rd(const rtlfw_t *f, int file, uint32_t off, uint8_t *buf, int n)
{
    return f->io.read(f->io.up, file, off, buf, n) == n ? 0 : -1;
}

int rtlfw_prepare(rtlfw_t *f, const rtlfw_ic_t *ic, uint8_t rom, const rtlfw_io_t *io)
{
    static const uint8_t sig[8] = { 'R', 'e', 'a', 'l', 't', 'e', 'c', 'h' };
    static const uint8_t ext[4] = { 0x51, 0x04, 0xfd, 0x77 };
    uint8_t h[14], tail[512], e[8];
    int len, tl, at, k, n;
    memset(f, 0, sizeof *f);
    f->io = *io;
    len = io->size(io->up, 0);
    if (len < 0) return RTLFW_E_NOFILE;
    if (len < 14 + 4) return RTLFW_E_FORMAT;
    if (rd(f, 0, 0, h, 14)) return RTLFW_E_READ;
    if (memcmp(h, sig, 8)) return RTLFW_E_FORMAT;
    if (rd(f, 0, (uint32_t)len - 4, e, 4)) return RTLFW_E_READ;
    if (memcmp(e, ext, 4)) return RTLFW_E_FORMAT;
    n = LE16(h + 12);
    if (!n || 14 + 8 * n > len - 4) return RTLFW_E_FORMAT;

    // The project ID, from the end backwards.
    tl = len - 4 - (14 + 8 * n);
    if (tl > (int)sizeof tail) tl = sizeof tail;
    if (rd(f, 0, (uint32_t)(len - 4 - tl), tail, tl)) return RTLFW_E_READ;
    at = tl;
    f->project = 0xff;
    while (at >= 2) {
        uint8_t op = tail[at - 1], ol = tail[at - 2];
        at -= 2;
        if (op == 0xff) break;
        if (ol > at) break;
        at -= ol;
        if (op == 0x00 && ol == 1) { f->project = tail[at]; break; }
    }
    if (f->project == 0xff || project_lmp(f->project) != ic->lmp_sub) return RTLFW_E_PROJECT;

    // The patch for this ROM.
    for (k = 0; k < n; k++) {
        uint8_t id[2], pl[2], po[4];
        if (rd(f, 0, 14 + 2u * k, id, 2)) return RTLFW_E_READ;
        if (LE16(id) != (uint16_t)(rom + 1)) continue;
        if (rd(f, 0, 14 + 2u * n + 2u * k, pl, 2) || rd(f, 0, 14 + 4u * n + 4u * k, po, 4))
            return RTLFW_E_READ;
        f->patch_len = LE16(pl);
        f->patch_off = LE32(po);
        break;
    }
    if (k == n || f->patch_len < 4 || f->patch_off + f->patch_len > (uint32_t)len)
        return RTLFW_E_NOPATCH;
    memcpy(f->version, h + 8, 4);

    f->config_len = io->size(io->up, 1);
    if (f->config_len < 0) {
        if (ic->flags & RTLFW_IC_CONFIG) return RTLFW_E_NOCONFIG;
        f->config_len = 0;
    }
    f->total = f->patch_len + (uint32_t)f->config_len;
    f->frags = (uint16_t)(f->total / RTLFW_FRAG + 1);
    return RTLFW_OK;
}

// Bytes of what is sent, from `off`: the patch (its last four the
// version), then the config.
static int stream(const rtlfw_t *f, uint32_t off, uint8_t *out, int n)
{
    int done = 0;
    while (done < n) {
        uint32_t at = off + (uint32_t)done;
        int m = n - done;
        if (at < (uint32_t)f->patch_len - 4) {
            if (m > (int)(f->patch_len - 4 - at)) m = (int)(f->patch_len - 4 - at);
            if (rd(f, 0, f->patch_off + at, out + done, m)) return -1;
        } else if (at < f->patch_len) {
            if (m > (int)(f->patch_len - at)) m = (int)(f->patch_len - at);
            memcpy(out + done, f->version + (at - (f->patch_len - 4u)), (size_t)m);
        } else {
            if (rd(f, 1, at - f->patch_len, out + done, m)) return -1;
        }
        done += m;
    }
    return 0;
}

int rtlfw_fragment(const rtlfw_t *f, int k, uint8_t *out)
{
    uint32_t off = (uint32_t)k * RTLFW_FRAG;
    int n;
    if (k < 0 || k >= f->frags) return -1;
    n = k == f->frags - 1 ? (int)(f->total - off) : RTLFW_FRAG;
    out[0] = (uint8_t)(k <= 0x7f ? k : ((k & 0x7f) + 1));
    if (k == f->frags - 1) out[0] |= 0x80;
    if (n && stream(f, off, out + 1, n)) return -1;
    return n + 1;
}

const char *rtlfw_error(int e)
{
    switch (e) {
    case RTLFW_E_NOFILE:   return "the firmware file is not on the card";
    case RTLFW_E_NOCONFIG: return "its config file is not on the card";
    case RTLFW_E_FORMAT:   return "not a Realtek firmware file this can read";
    case RTLFW_E_PROJECT:  return "the firmware file is for another chip";
    case RTLFW_E_NOPATCH:  return "the firmware file has nothing for this ROM version";
    case RTLFW_E_READ:     return "the firmware file could not be read";
    default:               return "?";
    }
}
