/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * SLH-DSA-SHA2-128s over sw/ext/slhdsa (slhdsa-c, unmodified).
 * zslhdsa.h; docs/slhdsa.md.
 *
 * slhdsa-c does all its hashing through six SHA-256 functions
 * (sha2_api.h): init, copy, update, final_pad, final_len -- and
 * compress, which the hottest loop (WOTS+ chains) also calls directly.
 * They are defined here rather than linked from the vendored
 * sha2_256.c, so that EVERY compression comes through one function
 * that can send it to the SHA-256 block. The five around compress
 * follow the vendored code exactly (the ACVP vectors in
 * sw/common/tests/Makefile.zslhdsa hold them to it); the software
 * compression itself is the vendored one, compiled by
 * zslhdsa_sw256.c under another name.
 *
 * The library keeps the eight state words in memory as the hash's
 * BYTES (big-endian), so that a truncated digest is a memcpy; the
 * block holds them as numbers. Hence the byte swaps around it.
 */
#include <string.h>
#include "zslhdsa.h"
#include "../ext/slhdsa/sha2_api.h"
#include "../ext/slhdsa/slh_dsa.h"

uint32_t zslhdsa_compressions;
int zslhdsa_used_hw;
int zslhdsa_no_hw;

void zslh_sw_compress(void *v);			// zslhdsa_sw256.c: the vendored one

// -- the SHA-256 block, claimed for one whole operation --
//
// One claim per keypair, sign or verify, not per compression: a
// signature is ~2.2 million of them, and a claim is two register
// accesses. While a signature is being made, other programs' SHA-256
// runs in software (zsha256.c falls back by itself when the block is
// taken). At the end the block's state is cleared -- in signing it is
// derived from the secret seed -- and released.
#if defined(Z_SHA256_HW_TEST)
// The real rtl/sha256.v behind these, under Verilator
// (tests/test_zslhdsa_hw.cpp), as zsha256.c's test does.
#define ZSLH_HW 1
uint32_t zsha_hw_rd(uint32_t word);
void zsha_hw_wr(uint32_t word, uint32_t v);
uint32_t zsha_hw_owner_id(void);
static inline uint32_t rd(uint32_t w) { return zsha_hw_rd(w); }
static inline void wr(uint32_t w, uint32_t v) { zsha_hw_wr(w, v); }
static int present(void) { return 1; }
static uint32_t owner_id(void) { return zsha_hw_owner_id(); }
#elif defined(__riscv) && !defined(Z_SHA256_NO_HW)
#include "zsoc.h"
#include "zeitlos.h"
#define ZSLH_HW 1
static inline uint32_t rd(uint32_t w) { return *(volatile uint32_t *)(uintptr_t)(Z_SHA256_BASE + 4u * w); }
static inline void wr(uint32_t w, uint32_t v) { *(volatile uint32_t *)(uintptr_t)(Z_SHA256_BASE + 4u * w) = v; }
static int present(void) {
	return z_soc_has_feature2(Z_FEATURE2_SHA256) && rd(0) == Z_SHA256_MAGIC;
}
static uint32_t owner_id(void) {
	uint32_t pid = z_getpid() & 0x7FFFFFFFu;
	return pid ? pid : 0x7FFFFFFEu;
}
#endif

#ifdef ZSLH_HW
static uint32_t bswap32(uint32_t x) {
	return (x >> 24) | ((x >> 8) & 0xFF00u) | ((x << 8) & 0xFF0000u) | (x << 24);
}
#define W_CTRL  1u
#define W_OWNER 3u
#define W_PUSH  4u
#define W_H     8u
static int g_hw;						// claimed for the operation in progress

static void hw_claim(void) {
	g_hw = 0;
	if (zslhdsa_no_hw || !present()) return;
	uint32_t me = owner_id();
	wr(W_OWNER, me);
	g_hw = rd(W_OWNER) == me;
}

static void hw_release(void) {
	if (!g_hw) return;
	for (uint32_t i = 0; i < 8; i++) wr(W_H + i, 0);
	wr(W_OWNER, owner_id() | 0x80000000u);
	g_hw = 0;
}
#else
static void hw_claim(void) { }
static void hw_release(void) { }
#endif

void sha2_256_compress(void *v) {
	zslhdsa_compressions++;
#ifdef ZSLH_HW
	if (g_hw) {
		uint32_t *sp = (uint32_t *)v;
		for (uint32_t i = 0; i < 8; i++) wr(W_H + i, bswap32(sp[i]));
		// The block swaps each pushed word itself: a word goes in as
		// this little-endian CPU loads it from memory.
		for (int i = 0; i < 16; i++) wr(W_PUSH, sp[8 + i]);
		wr(W_CTRL, 1);
		while (rd(W_CTRL) & 1u) { }
		for (uint32_t i = 0; i < 8; i++) sp[i] = bswap32(rd(W_H + i));
		return;
	}
#endif
	zslh_sw_compress(v);
}

// -- the five around it, as sw/ext/slhdsa/sha2_256.c has them --

void sha2_256_init(sha2_256_t *sha) {
	static const uint8_t h0[32] = {
		0x6A, 0x09, 0xE6, 0x67, 0xBB, 0x67, 0xAE, 0x85, 0x3C, 0x6E, 0xF3,
		0x72, 0xA5, 0x4F, 0xF5, 0x3A, 0x51, 0x0E, 0x52, 0x7F, 0x9B, 0x05,
		0x68, 0x8C, 0x1F, 0x83, 0xD9, 0xAB, 0x5B, 0xE0, 0xCD, 0x19};
	memcpy(sha->s, h0, 32);
	sha->i = 0;
	sha->len = 0;
}

void sha2_256_copy(sha2_256_t *dst, const sha2_256_t *src) {
	dst->i = src->i;
	dst->len = src->len;
	memcpy(dst->s, src->s, 32 + src->i);
}

void sha2_256_update(sha2_256_t *sha, const uint8_t *m, size_t m_sz) {
	uint8_t *mp = (uint8_t *)&sha->s[8];
	size_t l;
	if (m_sz == 0) return;				// m may be NULL
	sha->len += m_sz;
	l = 64 - sha->i;
	if (m_sz < l) {
		memcpy(mp + sha->i, m, m_sz);
		sha->i += m_sz;
		return;
	}
	if (sha->i > 0) {
		memcpy(mp + sha->i, m, l);
		sha2_256_compress(sha->s);
		m_sz -= l;
		m += l;
		sha->i = 0;
	}
	while (m_sz >= 64) {
		memcpy(mp, m, 64);
		sha2_256_compress(sha->s);
		m_sz -= 64;
		m += 64;
	}
	memcpy(mp, m, m_sz);
	sha->i = m_sz;
}

void sha2_256_final_pad(sha2_256_t *sha) {
	uint8_t *mp = (uint8_t *)&sha->s[8];
	uint64_t x;
	size_t i = sha->i;
	mp[i++] = 0x80;
	if (i > 56) {
		memset(mp + i, 0, 64 - i);
		sha2_256_compress(sha->s);
		i = 0;
	}
	memset(mp + i, 0, 64 - i);
	x = ((uint64_t)sha->len) << 3;
	i = 64;
	while (x > 0) {
		mp[--i] = (uint8_t)(x & 0xFF);
		x >>= 8;
	}
}

void sha2_256_final_len(sha2_256_t *sha, uint8_t *h, size_t h_sz) {
	sha2_256_final_pad(sha);
	sha2_256_compress(sha->s);
	memcpy(h, sha->s, h_sz);
	memset(sha, 0, sizeof(*sha));
}

// -- the API --

int zslhdsa_compress_n(uint32_t n, int hw) {
	uint32_t v[8 + 24];
	int used = 0;
	for (int i = 0; i < 32; i++) v[i] = (uint32_t)i * 0x9E3779B9u;
	if (hw) hw_claim();
#ifdef ZSLH_HW
	used = g_hw;
#endif
	while (n--) sha2_256_compress(v);
	hw_release();
	return used;
}

#define PRM (&slh_dsa_sha2_128s)

void zslhdsa_keypair(uint8_t pk[ZSLHDSA_PK_BYTES], uint8_t sk[ZSLHDSA_SK_BYTES],
	const uint8_t seed[ZSLHDSA_SEED_BYTES]) {
	hw_claim();
#ifdef ZSLH_HW
	zslhdsa_used_hw = g_hw;
#else
	zslhdsa_used_hw = 0;
#endif
	slh_keygen_internal(sk, pk, seed, seed + 16, seed + 32, PRM);
	hw_release();
}

bool zslhdsa_sign(uint8_t sig[ZSLHDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t sk[ZSLHDSA_SK_BYTES],
	const uint8_t addrnd[16]) {
	if (ctxlen > 255) return false;
	hw_claim();
#ifdef ZSLH_HW
	zslhdsa_used_hw = g_hw;
#else
	zslhdsa_used_hw = 0;
#endif
	size_t n = slh_sign(sig, m, mlen, ctx, ctxlen, sk, addrnd, PRM);
	hw_release();
	return n == ZSLHDSA_SIG_BYTES;
}

bool zslhdsa_verify(const uint8_t sig[ZSLHDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t pk[ZSLHDSA_PK_BYTES]) {
	if (ctxlen > 255) return false;
	hw_claim();
#ifdef ZSLH_HW
	zslhdsa_used_hw = g_hw;
#else
	zslhdsa_used_hw = 0;
#endif
	int ok = slh_verify(m, mlen, sig, ZSLHDSA_SIG_BYTES, ctx, ctxlen, pk, PRM);
	hw_release();
	return ok == 1;
}
