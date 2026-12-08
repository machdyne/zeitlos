/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A node's keys: fkeys.h. The secret keys are made again from the seed
 * each time they are used, and wiped; only the seed, the derivation key
 * and the public parts stay in memory.
 */
#include <string.h>
#include "fkeys.h"
#include "fobj.h"
#include "../../../common/zsha256.h"
#include "../../../common/zmldsa.h"
#include "../../../common/zslhdsa.h"
#include "../../../ext/monocypher/monocypher.h"
#include "../../../ext/monocypher/monocypher-ed25519.h"

static const uint8_t ctx[4] = { 'z', 'f', 'e', 'd' };

static uint8_t g_prk[32], g_id[32], g_pin[32];
static uint8_t g_bundle[FKEYS_BUNDLE_MAX];
static uint32_t g_bundle_len;
static bool g_slh;

void fkeys_hmac(uint8_t out[32], const uint8_t *key, uint32_t klen,
	const uint8_t *m1, uint32_t l1, const uint8_t *m2, uint32_t l2) {
	uint8_t k[64], pad[64], inner[32];
	z_sha256_ctx c;
	memset(k, 0, sizeof(k));
	if (klen > 64) z_sha256(k, key, klen); else memcpy(k, key, klen);
	for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
	z_sha256_init(&c); z_sha256_update(&c, pad, 64);
	if (l1) z_sha256_update(&c, m1, l1);
	if (l2) z_sha256_update(&c, m2, l2);
	z_sha256_final(&c, inner);
	for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
	z_sha256_init(&c); z_sha256_update(&c, pad, 64); z_sha256_update(&c, inner, 32); z_sha256_final(&c, out);
	crypto_wipe(k, sizeof(k));
	crypto_wipe(pad, sizeof(pad));
	crypto_wipe(inner, sizeof(inner));
}

// HMAC(prk, label | 0x01)
static void derive(uint8_t out[32], const char *label) {
	static const uint8_t one = 1;
	fkeys_hmac(out, g_prk, 32, (const uint8_t *)label, (uint32_t)strlen(label), &one, 1);
}

static void kem_keys(uint8_t ek[ZMLKEM1024_EK_BYTES], uint8_t dk[ZMLKEM1024_DK_BYTES]) {
	uint8_t coins[64];
	derive(coins, "ml-kem-1024 d");
	derive(coins + 32, "ml-kem-1024 z");
	zmlkem1024_keypair(ek, dk, coins);
	crypto_wipe(coins, sizeof(coins));
}

static void mldsa_keys(uint8_t pk[ZMLDSA_PK_BYTES], uint8_t sk[ZMLDSA_SK_BYTES]) {
	uint8_t s[32];
	derive(s, "ml-dsa-65");
	zmldsa_keypair(pk, sk, s);
	crypto_wipe(s, sizeof(s));
}

static void ed_keys(uint8_t pk[32], uint8_t sk[64]) {
	uint8_t s[32];
	derive(s, "ed25519");
	crypto_ed25519_key_pair(sk, pk, s);		// wipes s
}

static void slh_seed(uint8_t s[48]) {
	uint8_t t[32];
	derive(s, "slh-dsa-sha2-128s sk");			// SK.seed | SK.prf
	derive(t, "slh-dsa-sha2-128s pk");
	memcpy(s + 32, t, 16);						// PK.seed
	crypto_wipe(t, sizeof(t));
}

// -- the bundle --

static uint32_t put_key(uint8_t *b, uint32_t p, const char *name, const uint8_t *key, uint16_t len) {
	uint32_t nl = (uint32_t)strlen(name);
	b[p++] = (uint8_t)nl;
	memcpy(b + p, name, nl);
	p += nl;
	b[p++] = (uint8_t)(len >> 8);
	b[p++] = (uint8_t)len;
	memcpy(b + p, key, len);
	return p + len;
}

void fkeys_init(const uint8_t seed[32], bool slh, const uint8_t *slh_pk) {
	static uint8_t ek[ZMLKEM1024_EK_BYTES], dk[ZMLKEM1024_DK_BYTES];
	static uint8_t dpk[ZMLDSA_PK_BYTES], dsk[ZMLDSA_SK_BYTES];
	uint8_t epk[32], esk[64], spk[32];
	uint32_t p = 0;

	fkeys_hmac(g_prk, (const uint8_t *)"zfed keys 2", 11, seed, 32, NULL, 0);
	derive(g_id, "node id");
	g_slh = slh;

	kem_keys(ek, dk);
	crypto_wipe(dk, sizeof(dk));
	mldsa_keys(dpk, dsk);
	crypto_wipe(dsk, sizeof(dsk));
	ed_keys(epk, esk);
	crypto_wipe(esk, sizeof(esk));
	if (slh) {
		if (slh_pk) memcpy(spk, slh_pk, 32);
		else {
			uint8_t s[48], sk[64];
			slh_seed(s);
			zslhdsa_keypair(spk, sk, s);
			crypto_wipe(s, sizeof(s));
			crypto_wipe(sk, sizeof(sk));
		}
	}

	// sorted by name: ed25519, ml-dsa-65, ml-kem-1024, slh-dsa-sha2-128s
	memcpy(g_bundle, "ZFK2", 4);
	memcpy(g_bundle + 4, g_id, 32);
	g_bundle[36] = slh ? 4 : 3;
	p = 37;
	p = put_key(g_bundle, p, "ed25519", epk, 32);
	p = put_key(g_bundle, p, "ml-dsa-65", dpk, ZMLDSA_PK_BYTES);
	p = put_key(g_bundle, p, "ml-kem-1024", ek, ZMLKEM1024_EK_BYTES);
	if (slh) p = put_key(g_bundle, p, "slh-dsa-sha2-128s", spk, 32);
	g_bundle_len = p;
	z_sha256(g_pin, g_bundle, g_bundle_len);
}

const uint8_t *fkeys_id(void) { return g_id; }
const uint8_t *fkeys_bundle(uint32_t *len) { *len = g_bundle_len; return g_bundle; }
const uint8_t *fkeys_pin(void) { return g_pin; }

void fkeys_line(char out[FKEYS_LINE + 1]) {
	memcpy(out, "zfed2:", 6);
	fobj_hex(g_id, 32, out + 6);
	out[70] = ':';
	fobj_hex(g_pin, 32, out + 71);
}

bool fkeys_has(const char *name) {
	fbundle_t b;
	uint16_t len;
	return fbundle_parse(g_bundle, g_bundle_len, &b) == 0 && fbundle_key(&b, name, &len);
}

uint32_t fkeys_sign(const char *name, const uint8_t id[32], uint8_t *sig, uint32_t cap) {
	uint8_t m[11 + FSIG_NAME_MAX + 1 + 64];
	uint32_t ml = fsig_message(m, name, g_id, id), n = 0;
	if (!strcmp(name, "ed25519") && cap >= 64) {
		uint8_t pk[32], sk[64];
		ed_keys(pk, sk);
		crypto_ed25519_sign(sig, sk, m, ml);
		crypto_wipe(sk, sizeof(sk));
		n = 64;
	} else if (!strcmp(name, "ml-dsa-65") && cap >= ZMLDSA_SIG_BYTES) {
		static uint8_t pk[ZMLDSA_PK_BYTES], sk[ZMLDSA_SK_BYTES];
		mldsa_keys(pk, sk);
		if (zmldsa_sign(sig, m, ml, ctx, sizeof(ctx), sk, NULL)) n = ZMLDSA_SIG_BYTES;	// deterministic
		crypto_wipe(sk, sizeof(sk));
	} else if (!strcmp(name, "slh-dsa-sha2-128s") && g_slh && cap >= ZSLHDSA_SIG_BYTES) {
		fbundle_t b;
		uint16_t len;
		const uint8_t *pk;
		uint8_t s[48], sk[64];
		if (fbundle_parse(g_bundle, g_bundle_len, &b) || !(pk = fbundle_key(&b, name, &len))) return 0;
		slh_seed(s);
		memcpy(sk, s, 48);						// SK.seed | SK.prf | PK.seed
		memcpy(sk + 48, pk + 16, 16);			// | PK.root
		if (zslhdsa_sign(sig, m, ml, ctx, sizeof(ctx), sk, NULL)) n = ZSLHDSA_SIG_BYTES;	// deterministic
		crypto_wipe(s, sizeof(s));
		crypto_wipe(sk, sizeof(sk));
	}
	return n;
}

void fkeys_kem_dk(uint8_t dk[ZMLKEM1024_DK_BYTES]) {
	static uint8_t ek[ZMLKEM1024_EK_BYTES];
	kem_keys(ek, dk);
}

// -- other nodes' bundles --

int fbundle_parse(const uint8_t *b, uint32_t n, fbundle_t *out) {
	uint32_t p = 37;
	bool kem = false;
	memset(out, 0, sizeof(*out));
	if (n < 37 || n > FKEYS_BUNDLE_MAX || memcmp(b, "ZFK2", 4) || b[36] < 1 || b[36] > FKEYS_MAX) return -1;
	memcpy(out->id, b + 4, 32);
	for (int i = 0; i < b[36]; i++) {
		if (p + 1 > n) return -1;
		uint32_t nl = b[p++];
		if (nl < 1 || nl > FSIG_NAME_MAX || p + nl + 2 > n) return -1;
		for (uint32_t j = 0; j < nl; j++) {
			uint8_t c = b[p + j];
			if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return -1;
		}
		memcpy(out->k[i].name, b + p, nl);
		out->k[i].name[nl] = 0;
		p += nl;
		if (i && strcmp(out->k[i - 1].name, out->k[i].name) >= 0) return -1;	// sorted, each once
		uint32_t kl = ((uint32_t)b[p] << 8) | b[p + 1];
		p += 2;
		if (kl == 0 || p + kl > n) return -1;
		const falg_t *a = falg_find(out->k[i].name);
		if (a && a->pk != kl) return -1;
		if (a && a->kind == FALG_KEM) kem = true;
		out->k[i].key = b + p;
		out->k[i].len = (uint16_t)kl;
		p += kl;
		out->n = i + 1;
	}
	if (p != n || !kem) return -1;
	z_sha256(out->pin, b, n);
	return 0;
}

const uint8_t *fbundle_key(const fbundle_t *b, const char *name, uint16_t *len) {
	for (int i = 0; i < b->n; i++)
		if (!strcmp(b->k[i].name, name)) { *len = b->k[i].len; return b->k[i].key; }
	return 0;
}

static bool unhex(const char *s, uint8_t *out, uint32_t n) {
	for (uint32_t i = 0; i < 2 * n; i++) {
		char c = s[i];
		int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (d < 0) return false;
		if (i & 1) out[i / 2] |= (uint8_t)d; else out[i / 2] = (uint8_t)(d << 4);
	}
	return true;
}

// Whitespace anywhere inside is skipped: a copy a terminal or a mail
// client wrapped still reads. Exactly 6 + 64 + 1 + 64 characters that are
// not whitespace, then the end or whitespace. How many bytes it took, or -1.
int fkeys_line_scan(const char *s, uint8_t id[32], uint8_t pin[32]) {
	char t[FKEYS_LINE + 1];
	int n = 0, i = 0;
	while (n < FKEYS_LINE && s[i]) {
		char c = s[i++];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
		t[n++] = c >= 'A' && c <= 'F' ? (char)(c - 'A' + 'a') : c;
	}
	t[n] = 0;
	if (n < FKEYS_LINE || strncmp(t, "zfed2:", 6) || t[70] != ':') return -1;
	if (s[i] && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') return -1;
	return unhex(t + 6, id, 32) && unhex(t + 71, pin, 32) ? i : -1;
}

bool fkeys_line_parse(const char *s, uint8_t id[32], uint8_t pin[32]) {
	return fkeys_line_scan(s, id, pin) >= 0;
}

// -- publisher keys --

void fkeys_publisher(const uint8_t seed[48], uint8_t pk[32], uint8_t sk[64]) {
	zslhdsa_keypair(pk, sk, seed);
}

bool fkeys_publisher_sign(const uint8_t sk[64], const uint8_t origin[32], const uint8_t id[32],
	uint8_t sig[7856]) {
	uint8_t m[11 + FSIG_NAME_MAX + 1 + 64];
	uint32_t ml = fsig_message(m, "slh-dsa-sha2-128s", origin, id);
	return zslhdsa_sign(sig, m, ml, ctx, sizeof(ctx), sk, NULL);
}
