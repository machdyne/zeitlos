#ifndef FSIG_H
#define FSIG_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * zfed's algorithms, by name, and signature blocks. docs/fed.md,
 * "Algorithms" and "Signatures". Portable C99; no malloc.
 *
 * A signature block travels beside an object:
 *
 *   count (1) | count x ( name length (1) | name | sig length (2, BE) | sig )
 *
 * A signature by `name` is over
 *
 *   "zfed sig 2\0" | name | 0x00 | origin id (32) | object id (32)
 *
 * with the context "zfed" for ML-DSA and SLH-DSA, both deterministic.
 */
#include <stdint.h>
#include <stdbool.h>

#define FSIG_NAME_MAX   31
#define FSIG_MAX        8			// signatures in a block
#define FSIG_BLOCK_MAX  12288		// a block's bytes, at most

enum { FALG_SIG = 1, FALG_KEM };

typedef struct {
	const char *name;
	uint8_t kind;					// FALG_SIG, FALG_KEM
	uint16_t pk;					// public key bytes
	uint16_t sig;					// signature (FALG_SIG) or ciphertext (FALG_KEM) bytes
	uint8_t rank;					// labels: lower is listed first
} falg_t;

// An algorithm this build knows, by name; NULL if not.
const falg_t *falg_find(const char *name);
const falg_t *falg_findn(const uint8_t *name, uint32_t len);

typedef struct {
	char name[FSIG_NAME_MAX + 1];
	const uint8_t *sig;				// into the caller's buffer
	uint16_t len;
} fsig_t;

typedef struct {
	int n;
	fsig_t s[FSIG_MAX];
} fsigs_t;

// Parses a block that is exactly n bytes (n == 0: no block, no
// signatures). 0, or -1 if it is malformed.
int fsig_parse(const uint8_t *b, uint32_t n, fsigs_t *s);

// Writes a block: its length, or -1 if it does not fit in cap or in
// FSIG_BLOCK_MAX.
int fsig_write(const fsigs_t *s, uint8_t *out, uint32_t cap);

// Adds a signature unless the block already has these exact bytes under
// this name. 1 added, 0 already there, -1 full.
int fsig_add(fsigs_t *s, const char *name, const uint8_t *sig, uint16_t len);

// Checks one signature with the origin's public key for that algorithm.
// False for an algorithm this build does not know.
bool fsig_check(const char *name, const uint8_t *pk, uint32_t pklen,
	const uint8_t origin[32], const uint8_t id[32], const uint8_t *sig, uint32_t siglen);

// What is signed, into m (at most 11 + FSIG_NAME_MAX + 1 + 64 bytes): its length.
uint32_t fsig_message(uint8_t *m, const char *name, const uint8_t origin[32], const uint8_t id[32]);

#endif
