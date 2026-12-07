#ifndef FMAIL_H
#define FMAIL_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Letters between nodes, sealed to the recipient's KEM keys -- every one
 * in its bundle this build knows, so that breaking all of them is what
 * reading one takes. docs/fed.md, "Mail".
 *
 *   "ZML2" | n (1) | n x ( name length (1) | name | ciphertext )
 *          | nonce (24) | XChaCha20-Poly1305(the letter) | tag (16)
 *
 *   prk = HMAC-SHA256("zfed mail 2", ss_1 | ... | ss_n)
 *   key = HMAC-SHA256(prk, "zfed mail key" | recipient id | SHA-256(header) | 0x01)
 *
 * The header -- the magic through the last ciphertext -- is the
 * associated data. With ML-KEM-1024 alone: 1,625 bytes on top.
 */
#include <stdint.h>
#include <stdbool.h>
#include "fkeys.h"

#define FMAIL_MAGIC      "ZML2"
#define FMAIL_KEMS       2
#define FMAIL_OVERHEAD   (5 + 1 + 11 + ZMLKEM1024_CT_BYTES + 24 + 16)	// one ML-KEM-1024: 1,625

// A letter sealed to `to`'s KEM keys (its bundle) into out[cap]: its
// length, or -1 (no room; no KEM this build knows; a key that fails
// FIPS 203's check).
int fmail_seal(uint8_t *out, uint32_t cap, const uint8_t *letter, uint32_t len, const fbundle_t *to);

// A sealed letter opened with this node's keys (fkeys.h) into out: its
// length, or -1: not ours, or tampered with, or not a sealed letter.
int fmail_open(uint8_t *out, uint32_t cap, const uint8_t *sealed, uint32_t len);

#endif
