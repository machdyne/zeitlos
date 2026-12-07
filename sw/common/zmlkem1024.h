#ifndef ZMLKEM1024_H
#define ZMLKEM1024_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * ML-KEM-1024 (FIPS 203), the highest parameter set: zfed's key
 * exchange (docs/mlkem.md). The same interface as zmlkem.h, which
 * stays ML-KEM-768 for SSH and TLS, where the standards name 768.
 * Randomness is the caller's, as there.
 */
#include <stdint.h>
#include <stdbool.h>

#define ZMLKEM1024_EK_BYTES 1568		// the encapsulation key: public
#define ZMLKEM1024_DK_BYTES 3168		// the decapsulation key: secret
#define ZMLKEM1024_CT_BYTES 1568
#define ZMLKEM1024_SS_BYTES 32

void zmlkem1024_keypair(uint8_t ek[ZMLKEM1024_EK_BYTES], uint8_t dk[ZMLKEM1024_DK_BYTES], const uint8_t coins[64]);
bool zmlkem1024_encaps(uint8_t ct[ZMLKEM1024_CT_BYTES], uint8_t ss[ZMLKEM1024_SS_BYTES],
	const uint8_t ek[ZMLKEM1024_EK_BYTES], const uint8_t m[32]);
bool zmlkem1024_decaps(uint8_t ss[ZMLKEM1024_SS_BYTES], const uint8_t ct[ZMLKEM1024_CT_BYTES],
	const uint8_t dk[ZMLKEM1024_DK_BYTES]);
bool zmlkem1024_ek_ok(const uint8_t ek[ZMLKEM1024_EK_BYTES]);
bool zmlkem1024_dk_ok(const uint8_t dk[ZMLKEM1024_DK_BYTES]);

#endif
