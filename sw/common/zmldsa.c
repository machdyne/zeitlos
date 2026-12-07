/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * ML-DSA-65 over sw/ext/mldsa (pq-crystals Dilithium, unmodified).
 * zmldsa.h; docs/mldsa.md. Build this file and the vendored ones with
 * -DDILITHIUM_MODE=3 -Drandombytes=zmldsa_randombytes.
 */
#include <string.h>
#include "zmldsa.h"
#include "../ext/mldsa/params.h"
#include "../ext/mldsa/sign.h"

#if CRYPTO_PUBLICKEYBYTES != ZMLDSA_PK_BYTES || CRYPTO_SECRETKEYBYTES != ZMLDSA_SK_BYTES || CRYPTO_BYTES != ZMLDSA_SIG_BYTES
#error "zmldsa.h's sizes do not match the library's: build with -DDILITHIUM_MODE=3"
#endif

// The library asks randombytes() for one thing only, the key pair's
// 32-byte seed (signing is called below with its randomness given).
// It gets the caller's seed, once; any other request is a bug that
// could make a key from nothing, so it stops.
static const uint8_t *g_seed;

void zmldsa_randombytes(uint8_t *out, size_t outlen) {
	if (!g_seed || outlen != SEEDBYTES) for (;;) { }
	memcpy(out, g_seed, SEEDBYTES);
	g_seed = NULL;
}

void zmldsa_keypair(uint8_t pk[ZMLDSA_PK_BYTES], uint8_t sk[ZMLDSA_SK_BYTES],
	const uint8_t seed[ZMLDSA_SEED_BYTES]) {
	g_seed = seed;
	crypto_sign_keypair(pk, sk);
}

// FIPS 204's M' prefix for pure signing: 0, the context's length, the
// context.
static size_t pre_of(uint8_t pre[257], const uint8_t *ctx, size_t ctxlen) {
	pre[0] = 0;
	pre[1] = (uint8_t)ctxlen;
	if (ctxlen) memcpy(pre + 2, ctx, ctxlen);
	return 2 + ctxlen;
}

bool zmldsa_sign(uint8_t sig[ZMLDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t sk[ZMLDSA_SK_BYTES],
	const uint8_t rnd[32]) {
	static const uint8_t zero[RNDBYTES];
	uint8_t pre[257];
	size_t siglen;
	if (ctxlen > 255) return false;
	crypto_sign_signature_internal(sig, &siglen, m, mlen, pre, pre_of(pre, ctx, ctxlen),
		rnd ? rnd : zero, sk);
	return siglen == ZMLDSA_SIG_BYTES;
}

bool zmldsa_verify(const uint8_t sig[ZMLDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t pk[ZMLDSA_PK_BYTES]) {
	uint8_t pre[257];
	if (ctxlen > 255) return false;
	return crypto_sign_verify_internal(sig, ZMLDSA_SIG_BYTES, m, mlen, pre,
		pre_of(pre, ctx, ctxlen), pk) == 0;
}
