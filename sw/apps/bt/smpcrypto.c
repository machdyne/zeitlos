/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * LE pairing's cryptography. See smpcrypto.h.
 */

#include <string.h>
#include "smpcrypto.h"

// -- AES-128 (FIPS-197) --

static uint8_t sbox[256];
static int sbox_ready;

// The S-box, computed as FIPS-197 5.1.1 defines it: the multiplicative
// inverse in GF(2^8), then the affine transformation.
static uint8_t gmul(uint8_t a, uint8_t b)
{
    uint8_t p = 0;
    while (b) {
        if (b & 1) p ^= a;
        a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1b : 0));
        b >>= 1;
    }
    return p;
}

static void sbox_init(void)
{
    int x;
    for (x = 0; x < 256; x++) {
        uint8_t inv = 0, s;
        int y;
        if (x) for (y = 1; y < 256; y++) if (gmul((uint8_t)x, (uint8_t)y) == 1) { inv = (uint8_t)y; break; }
        s = inv;
        s = (uint8_t)(s ^ ((inv << 1) | (inv >> 7)) ^ ((inv << 2) | (inv >> 6)) ^
                      ((inv << 3) | (inv >> 5)) ^ ((inv << 4) | (inv >> 4)) ^ 0x63);
        sbox[x] = s;
    }
    sbox_ready = 1;
}

static uint8_t xt(uint8_t a)
{
    return (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1b : 0));
}

void aes128(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    uint8_t w[176], s[16], t[16], rc = 1;
    int i, r, c;
    if (!sbox_ready) sbox_init();
    // Key expansion (5.2).
    memcpy(w, key, 16);
    for (i = 16; i < 176; i += 4) {
        uint8_t k0 = w[i - 4], k1 = w[i - 3], k2 = w[i - 2], k3 = w[i - 1];
        if (i % 16 == 0) {
            uint8_t tmp = k0;
            k0 = (uint8_t)(sbox[k1] ^ rc);
            k1 = sbox[k2];
            k2 = sbox[k3];
            k3 = sbox[tmp];
            rc = xt(rc);
        }
        w[i] = (uint8_t)(w[i - 16] ^ k0);
        w[i + 1] = (uint8_t)(w[i - 15] ^ k1);
        w[i + 2] = (uint8_t)(w[i - 14] ^ k2);
        w[i + 3] = (uint8_t)(w[i - 13] ^ k3);
    }
    for (i = 0; i < 16; i++) s[i] = (uint8_t)(in[i] ^ w[i]);
    for (r = 1; r <= 10; r++) {
        // SubBytes and ShiftRows: the state is column-major, s[4c+row].
        for (c = 0; c < 4; c++)
            for (i = 0; i < 4; i++) t[4 * c + i] = sbox[s[4 * ((c + i) & 3) + i]];
        if (r < 10) {
            for (c = 0; c < 4; c++) {           // MixColumns
                uint8_t *q = t + 4 * c, a0 = q[0], a1 = q[1], a2 = q[2], a3 = q[3];
                uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                q[0] = (uint8_t)(a0 ^ all ^ xt((uint8_t)(a0 ^ a1)));
                q[1] = (uint8_t)(a1 ^ all ^ xt((uint8_t)(a1 ^ a2)));
                q[2] = (uint8_t)(a2 ^ all ^ xt((uint8_t)(a2 ^ a3)));
                q[3] = (uint8_t)(a3 ^ all ^ xt((uint8_t)(a3 ^ a0)));
            }
        }
        for (i = 0; i < 16; i++) s[i] = (uint8_t)(t[i] ^ w[16 * r + i]);
    }
    memcpy(out, s, 16);
}

// -- AES-CMAC (RFC 4493) --

static void dbl(uint8_t b[16])
{
    int i, carry = b[0] & 0x80;
    for (i = 0; i < 15; i++) b[i] = (uint8_t)((b[i] << 1) | (b[i + 1] >> 7));
    b[15] = (uint8_t)(b[15] << 1);
    if (carry) b[15] ^= 0x87;
}

void aes_cmac(const uint8_t key[16], const uint8_t *m, int len, uint8_t out[16])
{
    uint8_t l[16], x[16], last[16], zero[16];
    int n = (len + 15) / 16, i, k, whole;
    memset(zero, 0, 16);
    aes128(key, zero, l);
    dbl(l);                             // K1
    if (n == 0) n = 1;
    whole = len > 0 && len % 16 == 0;
    if (!whole) dbl(l);                 // K2
    for (i = 0; i < 16; i++) {
        int at = (n - 1) * 16 + i;
        if (at < len) last[i] = m[at];
        else last[i] = at == len ? 0x80 : 0;
        last[i] ^= l[i];
    }
    memset(x, 0, 16);
    for (k = 0; k < n - 1; k++) {
        for (i = 0; i < 16; i++) x[i] ^= m[16 * k + i];
        aes128(key, x, x);
    }
    for (i = 0; i < 16; i++) x[i] ^= last[i];
    aes128(key, x, out);
}

// -- the Security Manager's functions --

static void rev(uint8_t *dst, const uint8_t *src, int n)
{
    int i;
    for (i = 0; i < n; i++) dst[i] = src[n - 1 - i];
}

void smp_e(const uint8_t k[16], const uint8_t p[16], uint8_t out[16])
{
    uint8_t kk[16], pp[16], o[16];
    rev(kk, k, 16);
    rev(pp, p, 16);
    aes128(kk, pp, o);
    rev(out, o, 16);
}

void smp_c1(const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7],
            const uint8_t pres[7], uint8_t iat, const uint8_t ia[6],
            uint8_t rat, const uint8_t ra[6], uint8_t out[16])
{
    // p1 = pres || preq || rat' || iat', p2 = padding || ia || ra, most
    // significant first; least significant first that is iat' at [0].
    uint8_t p1[16], p2[16], t[16];
    int i;
    p1[0] = iat;
    p1[1] = rat;
    memcpy(p1 + 2, preq, 7);
    memcpy(p1 + 9, pres, 7);
    memcpy(p2, ra, 6);
    memcpy(p2 + 6, ia, 6);
    memset(p2 + 12, 0, 4);
    for (i = 0; i < 16; i++) t[i] = (uint8_t)(r[i] ^ p1[i]);
    smp_e(k, t, t);
    for (i = 0; i < 16; i++) t[i] ^= p2[i];
    smp_e(k, t, out);
}

void smp_s1(const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16])
{
    // r' = r1' || r2': the low halves, r1's the more significant.
    uint8_t r[16];
    memcpy(r, r2, 8);
    memcpy(r + 8, r1, 8);
    smp_e(k, r, out);
}

void smp_ah(const uint8_t irk[16], const uint8_t r[3], uint8_t out[3])
{
    uint8_t p[16], o[16];
    memset(p, 0, 16);
    memcpy(p, r, 3);
    smp_e(irk, p, o);
    memcpy(out, o, 3);
}

int smp_rpa_match(const uint8_t irk[16], const uint8_t addr[6])
{
    uint8_t h[3];
    if ((addr[5] & 0xc0) != 0x40) return 0;
    smp_ah(irk, addr + 3, h);
    return !memcmp(h, addr, 3);
}

// AES-CMAC with the key and the message as SMP-order pieces, turned
// round and put one after another most significant first.
typedef struct { const uint8_t *p; int n; } piece_t;

static void cmac_pieces(const uint8_t *key_le, const piece_t *pc, int npc, uint8_t out_le[16])
{
    uint8_t m[80], k[16], o[16];
    int len = 0, i;
    for (i = 0; i < npc; i++) {
        rev(m + len, pc[i].p, pc[i].n);
        len += pc[i].n;
    }
    rev(k, key_le, 16);
    aes_cmac(k, m, len, o);
    rev(out_le, o, 16);
}

void smp_f4(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16],
            uint8_t z, uint8_t out[16])
{
    piece_t pc[3] = { { u, 32 }, { v, 32 }, { &z, 1 } };
    cmac_pieces(x, pc, 3, out);
}

void smp_f5(const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t a1[7], const uint8_t a2[7], uint8_t mackey[16], uint8_t ltk[16])
{
    // SALT = 0x6C888391 AAF5A538 60370BDB 5A6083BE, keyID "btle",
    // Length 256; least significant octet first here.
    static const uint8_t salt[16] = { 0xbe, 0x83, 0x60, 0x5a, 0xdb, 0x0b, 0x37, 0x60,
                                      0x38, 0xa5, 0xf5, 0xaa, 0x91, 0x83, 0x88, 0x6c };
    static const uint8_t keyid[4] = { 0x65, 0x6c, 0x74, 0x62 };
    static const uint8_t length[2] = { 0x00, 0x01 };
    uint8_t t[16], ctr = 0;
    piece_t wpc[1] = { { w, 32 } };
    piece_t pc[7] = { { &ctr, 1 }, { keyid, 4 }, { n1, 16 }, { n2, 16 },
                      { a1, 7 }, { a2, 7 }, { length, 2 } };
    cmac_pieces(salt, wpc, 1, t);
    cmac_pieces(t, pc, 7, mackey);
    ctr = 1;
    cmac_pieces(t, pc, 7, ltk);
}

void smp_f6(const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t r[16], const uint8_t iocap[3], const uint8_t a1[7],
            const uint8_t a2[7], uint8_t out[16])
{
    piece_t pc[6] = { { n1, 16 }, { n2, 16 }, { r, 16 }, { iocap, 3 }, { a1, 7 }, { a2, 7 } };
    cmac_pieces(w, pc, 6, out);
}

uint32_t smp_g2(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16],
                const uint8_t y[16])
{
    uint8_t o[16];
    piece_t pc[3] = { { u, 32 }, { v, 32 }, { y, 16 } };
    cmac_pieces(x, pc, 3, o);
    return (uint32_t)o[0] | ((uint32_t)o[1] << 8) | ((uint32_t)o[2] << 16) |
           ((uint32_t)o[3] << 24);
}
