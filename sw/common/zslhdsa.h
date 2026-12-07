/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * SLH-DSA-SHA2-128s (FIPS 205): the hash-based signature, over the
 * vendored slhdsa-c in sw/ext/slhdsa. docs/slhdsa.md.
 *
 * Everything in it is SHA-256. On a board with the SHA-256 block
 * (rtl/sha256.v) every compression goes through the block, claimed
 * once for the whole operation; without it, or when another process
 * holds it, the same code runs in software.
 *
 * Signing is slow and verifying is cheap: a signature is ~2.2 million
 * compressions, a check ~2,200. Use it where something is signed
 * rarely and checked often -- releases, node lists -- or where the
 * signer chose to pay for it.
 */
#ifndef ZSLHDSA_H
#define ZSLHDSA_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define ZSLHDSA_PK_BYTES   32			// PK.seed | PK.root
#define ZSLHDSA_SK_BYTES   64			// SK.seed | SK.prf | PK.seed | PK.root
#define ZSLHDSA_SIG_BYTES  7856
#define ZSLHDSA_SEED_BYTES 48			// SK.seed | SK.prf | PK.seed, 16 each

// The key pair from 48 random bytes (FIPS 205 Algorithm 18, with the
// caller's randomness).
void zslhdsa_keypair(uint8_t pk[ZSLHDSA_PK_BYTES], uint8_t sk[ZSLHDSA_SK_BYTES],
	const uint8_t seed[ZSLHDSA_SEED_BYTES]);

// Signs m (pure SLH-DSA, Algorithm 22) with the context string ctx (at
// most 255 bytes; NULL/0 for none). addrnd: 16 fresh random bytes for
// the hedged variant FIPS 205 recommends, or NULL for the deterministic
// one. False only if ctx is too long.
bool zslhdsa_sign(uint8_t sig[ZSLHDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t sk[ZSLHDSA_SK_BYTES],
	const uint8_t addrnd[16]);

// True if sig is a valid signature of m and ctx under pk.
bool zslhdsa_verify(const uint8_t sig[ZSLHDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t pk[ZSLHDSA_PK_BYTES]);

// SHA-256 compressions since start: cryptobench counts them, to tell
// the hash's cost from the rest.
extern uint32_t zslhdsa_compressions;

// 1 if the last operation used the SHA-256 block for its compressions,
// 0 if it ran in software.
extern int zslhdsa_used_hw;

// For cryptobench: nonzero keeps the next operations in software even
// where the block is free; and n compressions through exactly the path
// an operation takes (the block claimed once, if hw and it is free).
// Returns 1 if they went through the block.
extern int zslhdsa_no_hw;
int zslhdsa_compress_n(uint32_t n, int hw);

#endif
