#ifndef BT_SMPCRYPTO_H
#define BT_SMPCRYPTO_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * The cryptographic functions of LE pairing (Core Vol 3 Part H, 2.2):
 * AES-128 (FIPS-197), AES-CMAC (NIST SP 800-38B, RFC 4493), and the
 * Security Manager's functions built on them.
 *
 * Byte order. The specification writes its values most significant
 * octet first, and SMP sends them least significant first. Every value
 * here is an array in the order SMP sends it (least significant octet
 * at [0]) -- keys, random numbers, confirm values, public keys,
 * addresses -- so a PDU's bytes go in and out unchanged; the functions
 * turn them round where AES wants them the other way.
 *
 * Written from FIPS-197, RFC 4493 and the Core Specification. No other
 * implementation was read. Table-driven AES: its timing depends on the
 * key, which matters little for keys used once, at pairing, on a
 * machine nobody else runs code on.
 */

#include <stdint.h>

// AES-128, FIPS byte order (key[0], in[0] the first octets).
void aes128(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

// AES-CMAC, FIPS byte order, any length.
void aes_cmac(const uint8_t key[16], const uint8_t *m, int len, uint8_t out[16]);

// -- LE legacy pairing --

// e(): AES-128 on SMP-order values (Vol 3 Part H, 2.2.1).
void smp_e(const uint8_t k[16], const uint8_t p[16], uint8_t out[16]);

// c1: the confirm value (2.2.3). preq, pres: the Pairing Request and
// Response PDUs as sent (7 bytes, code first); iat, rat: the address
// types (0 public, 1 random); ia, ra: the addresses.
void smp_c1(const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7],
            const uint8_t pres[7], uint8_t iat, const uint8_t ia[6],
            uint8_t rat, const uint8_t ra[6], uint8_t out[16]);

// s1: the short-term key (2.2.4), from the two random values.
void smp_s1(const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16]);

// ah: the hash of a resolvable private address (2.2.2): r is its upper
// three octets (prand), the result is to equal its lower three.
void smp_ah(const uint8_t irk[16], const uint8_t r[3], uint8_t out[3]);

// A resolvable private address (its two top bits 01) made from `irk`?
int smp_rpa_match(const uint8_t irk[16], const uint8_t addr[6]);

// -- LE Secure Connections --

// f4: confirm values (2.2.6). u, v: P-256 X coordinates (32 bytes).
void smp_f4(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16],
            uint8_t z, uint8_t out[16]);

// f5: MacKey and LTK from the DHKey (2.2.7). a1, a2: 7 bytes, the
// address (6) then its type (SMP order: least significant first).
void smp_f5(const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t a1[7], const uint8_t a2[7], uint8_t mackey[16], uint8_t ltk[16]);

// f6: DHKey checks (2.2.8). iocap: 3 bytes, SMP order (IO capability,
// OOB flag, AuthReq).
void smp_f6(const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t r[16], const uint8_t iocap[3], const uint8_t a1[7],
            const uint8_t a2[7], uint8_t out[16]);

// g2: the six-digit number of numeric comparison (2.2.9), mod 10^6
// left to the caller.
uint32_t smp_g2(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16],
                const uint8_t y[16]);

#endif
