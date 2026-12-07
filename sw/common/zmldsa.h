#ifndef ZMLDSA_H
#define ZMLDSA_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * ML-DSA-65 (FIPS 204), the lattice signature, over the pq-crystals
 * Dilithium reference in sw/ext/mldsa (built with DILITHIUM_MODE=3).
 * docs/mldsa.md. SHAKE goes through zfips202.c, so through the Keccak
 * block on a board that has one.
 *
 * Randomness is the CALLER's, as in zmlkem.h: the key pair comes from a
 * 32-byte seed, a signature from 32 fresh bytes (the "hedged" signing
 * FIPS 204 recommends) or NULL for the deterministic variant.
 *
 * Memory: the reference keeps the 6x5 matrix and its vectors on the
 * stack -- signing ~80 KB deep (78 KB in one frame), key generation and
 * verification ~60 KB, by -fstack-usage on rv32. There is no stack
 * guard: a program that uses this needs APP_STACK of 128K or more.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define ZMLDSA_PK_BYTES   1952
#define ZMLDSA_SK_BYTES   4032
#define ZMLDSA_SIG_BYTES  3309
#define ZMLDSA_SEED_BYTES 32

void zmldsa_keypair(uint8_t pk[ZMLDSA_PK_BYTES], uint8_t sk[ZMLDSA_SK_BYTES],
	const uint8_t seed[ZMLDSA_SEED_BYTES]);

// Pure ML-DSA (FIPS 204 Algorithm 2) over m, with the context string
// ctx (at most 255 bytes; NULL/0 for none). False only if ctx is too
// long.
bool zmldsa_sign(uint8_t sig[ZMLDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t sk[ZMLDSA_SK_BYTES],
	const uint8_t rnd[32]);

bool zmldsa_verify(const uint8_t sig[ZMLDSA_SIG_BYTES], const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t pk[ZMLDSA_PK_BYTES]);

#endif
