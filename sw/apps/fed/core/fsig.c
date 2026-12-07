/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * zfed's algorithms and signature blocks: fsig.h.
 */
#include <string.h>
#include "fsig.h"
#include "../../../common/zmldsa.h"
#include "../../../common/zslhdsa.h"
#include "../../../common/zmlkem1024.h"
#include "../../../common/z25519.h"

static const falg_t algs[] = {
	{ "slh-dsa-sha2-128s", FALG_SIG, ZSLHDSA_PK_BYTES, ZSLHDSA_SIG_BYTES, 1 },
	{ "ml-dsa-65",         FALG_SIG, ZMLDSA_PK_BYTES,  ZMLDSA_SIG_BYTES,  2 },
	{ "ed25519",           FALG_SIG, 32,               64,                3 },
	{ "ml-kem-1024",       FALG_KEM, ZMLKEM1024_EK_BYTES, ZMLKEM1024_CT_BYTES, 0 },
};

static const uint8_t ctx[4] = { 'z', 'f', 'e', 'd' };

const falg_t *falg_findn(const uint8_t *name, uint32_t len) {
	for (unsigned i = 0; i < sizeof(algs) / sizeof(algs[0]); i++)
		if (strlen(algs[i].name) == len && !memcmp(algs[i].name, name, len)) return &algs[i];
	return 0;
}

const falg_t *falg_find(const char *name) {
	return falg_findn((const uint8_t *)name, (uint32_t)strlen(name));
}

// A name: 1..FSIG_NAME_MAX of a-z 0-9 -
static bool name_ok(const uint8_t *s, uint32_t n) {
	if (n < 1 || n > FSIG_NAME_MAX) return false;
	for (uint32_t i = 0; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return false;
	return true;
}

int fsig_parse(const uint8_t *b, uint32_t n, fsigs_t *s) {
	uint32_t p = 1;
	memset(s, 0, sizeof(*s));
	if (n == 0) return 0;
	if (n > FSIG_BLOCK_MAX || b[0] > FSIG_MAX) return -1;
	for (int i = 0; i < b[0]; i++) {
		if (p + 1 > n) return -1;
		uint32_t nl = b[p++];
		if (p + nl + 2 > n || !name_ok(b + p, nl)) return -1;
		memcpy(s->s[i].name, b + p, nl);
		s->s[i].name[nl] = 0;
		p += nl;
		uint32_t sl = ((uint32_t)b[p] << 8) | b[p + 1];
		p += 2;
		if (sl == 0 || p + sl > n) return -1;
		// a known algorithm's signature has its one size
		const falg_t *a = falg_find(s->s[i].name);
		if (a && (a->kind != FALG_SIG || a->sig != sl)) return -1;
		s->s[i].sig = b + p;
		s->s[i].len = (uint16_t)sl;
		p += sl;
		s->n = i + 1;
	}
	return p == n ? 0 : -1;
}

int fsig_write(const fsigs_t *s, uint8_t *out, uint32_t cap) {
	uint32_t p = 1;
	if (s->n == 0) return 0;
	if (cap < 1 || s->n > FSIG_MAX) return -1;
	out[0] = (uint8_t)s->n;
	for (int i = 0; i < s->n; i++) {
		uint32_t nl = (uint32_t)strlen(s->s[i].name);
		if (p + 1 + nl + 2 + s->s[i].len > cap || p + 1 + nl + 2 + s->s[i].len > FSIG_BLOCK_MAX) return -1;
		out[p++] = (uint8_t)nl;
		memcpy(out + p, s->s[i].name, nl);
		p += nl;
		out[p++] = (uint8_t)(s->s[i].len >> 8);
		out[p++] = (uint8_t)s->s[i].len;
		memmove(out + p, s->s[i].sig, s->s[i].len);
		p += s->s[i].len;
	}
	return (int)p;
}

int fsig_add(fsigs_t *s, const char *name, const uint8_t *sig, uint16_t len) {
	for (int i = 0; i < s->n; i++)
		if (!strcmp(s->s[i].name, name) && s->s[i].len == len && !memcmp(s->s[i].sig, sig, len)) return 0;
	if (s->n == FSIG_MAX || strlen(name) > FSIG_NAME_MAX) return -1;
	strcpy(s->s[s->n].name, name);
	s->s[s->n].sig = sig;
	s->s[s->n].len = len;
	s->n++;
	return 1;
}

uint32_t fsig_message(uint8_t *m, const char *name, const uint8_t origin[32], const uint8_t id[32]) {
	uint32_t nl = (uint32_t)strlen(name), p = 0;
	memcpy(m, "zfed sig 2", 11);		// with its NUL
	p = 11;
	memcpy(m + p, name, nl);
	p += nl;
	m[p++] = 0;
	memcpy(m + p, origin, 32);
	memcpy(m + p + 32, id, 32);
	return p + 64;
}

bool fsig_check(const char *name, const uint8_t *pk, uint32_t pklen,
	const uint8_t origin[32], const uint8_t id[32], const uint8_t *sig, uint32_t siglen) {
	const falg_t *a = falg_find(name);
	uint8_t m[11 + FSIG_NAME_MAX + 1 + 64];
	uint32_t ml;
	if (!a || a->kind != FALG_SIG || pklen != a->pk || siglen != a->sig) return false;
	ml = fsig_message(m, name, origin, id);
	if (!strcmp(name, "ed25519")) return z_ed25519_check(sig, pk, m, ml) == 0;
	if (!strcmp(name, "ml-dsa-65")) return zmldsa_verify(sig, m, ml, ctx, sizeof(ctx), pk);
	if (!strcmp(name, "slh-dsa-sha2-128s")) return zslhdsa_verify(sig, m, ml, ctx, sizeof(ctx), pk);
	return false;
}
