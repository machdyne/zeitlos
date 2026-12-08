#ifndef FKEYS_H
#define FKEYS_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A node's keys, all made from its 32-byte seed; its bundle, pin and key
 * line; other nodes' bundles. docs/fed.md, "Node keys". Portable C99; no
 * malloc; one node per process.
 *
 *   prk = HMAC-SHA256("zfed keys 2", seed)
 *   id  = HMAC(prk, "node id" | 1)
 *   ML-KEM-1024 d, z = HMAC(prk, "ml-kem-1024 d" | 1), HMAC(prk, "ml-kem-1024 z" | 1)
 *   ML-DSA-65 seed   = HMAC(prk, "ml-dsa-65" | 1)
 *   Ed25519 seed     = HMAC(prk, "ed25519" | 1)
 *   SLH-DSA SK.seed | SK.prf = HMAC(prk, "slh-dsa-sha2-128s sk" | 1),
 *           PK.seed = HMAC(prk, "slh-dsa-sha2-128s pk" | 1), first 16 bytes
 *
 * The bundle, binary so that it fits through the radio:
 *
 *   "ZFK2" | id (32) | n (1) | n x ( name length (1) | name | key length (2, BE) | key )
 *
 * keys sorted by name, each name once, a KEM among them. The pin is
 * SHA-256(bundle); the key line, "zfed2:<id hex>:<pin hex>".
 */
#include <stdint.h>
#include <stdbool.h>
#include "fsig.h"
#include "../../../common/zmlkem1024.h"

#define FKEYS_BUNDLE_MAX  4096
#define FKEYS_LINE        135			// "zfed2:" 64 ":" 64
#define FKEYS_MAX         8				// keys in a bundle

// HMAC-SHA256 of key over m1 | m2 (either may be empty).
void fkeys_hmac(uint8_t out[32], const uint8_t *key, uint32_t klen,
	const uint8_t *m1, uint32_t l1, const uint8_t *m2, uint32_t l2);

// -- this node --

// Makes everything from the seed. With `slh`, the bundle has an
// SLH-DSA key: only where signing with it is fast (the SHA-256 block,
// or Linux). `slh_pk`: its public key if the caller has it from before
// (key generation is ~290,000 compressions), else NULL.
void fkeys_init(const uint8_t seed[32], bool slh, const uint8_t *slh_pk);
const uint8_t *fkeys_id(void);
const uint8_t *fkeys_bundle(uint32_t *len);
const uint8_t *fkeys_pin(void);
void fkeys_line(char out[FKEYS_LINE + 1]);
bool fkeys_has(const char *name);					// is `name` in this node's bundle?

// Signs object `id` (whose origin is this node) with `name`, into
// sig[cap]: its length, or 0 if this node has no such key.
uint32_t fkeys_sign(const char *name, const uint8_t id[32], uint8_t *sig, uint32_t cap);

// This node's ML-KEM-1024 decapsulation key, made again from the seed.
void fkeys_kem_dk(uint8_t dk[ZMLKEM1024_DK_BYTES]);

// -- other nodes --

typedef struct {
	uint8_t id[32];
	uint8_t pin[32];
	int n;
	struct { char name[FSIG_NAME_MAX + 1]; const uint8_t *key; uint16_t len; } k[FKEYS_MAX];
} fbundle_t;

// Parses a bundle (exactly n bytes), into the caller's buffer. 0, or -1.
// Keys of known algorithms must have their size; a KEM must be there.
int fbundle_parse(const uint8_t *b, uint32_t n, fbundle_t *out);
const uint8_t *fbundle_key(const fbundle_t *b, const char *name, uint16_t *len);

// "zfed2:<id>:<pin>" -> id, pin. False if malformed. Whitespace anywhere
// inside it is ignored (a wrapped copy); after it, the end or whitespace.
bool fkeys_line_parse(const char *s, uint8_t id[32], uint8_t pin[32]);
// The same, and how many bytes of s it took (-1: not a key line).
int fkeys_line_scan(const char *s, uint8_t id[32], uint8_t pin[32]);

// -- a publisher key: SLH-DSA, from a 48-byte seed of its own --

void fkeys_publisher(const uint8_t seed[48], uint8_t pk[32], uint8_t sk[64]);
// Signs a list's id with a publisher key: the signature by
// "slh-dsa-sha2-128s" over the list's origin and id.
bool fkeys_publisher_sign(const uint8_t sk[64], const uint8_t origin[32], const uint8_t id[32],
	uint8_t sig[7856]);

#endif
