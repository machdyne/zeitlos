/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * LE pairing's cryptography (../smpcrypto.c) against published sample
 * data: FIPS-197 Appendix C.1 (AES-128), RFC 4493 section 4 (AES-CMAC),
 * and the Core Specification's sample data for c1, s1, ah (Vol 3 Part
 * H, 2.2) and f4, f5, f6, g2 (Appendix D). Values are written as the
 * documents write them, most significant octet first, and turned round
 * here into the order SMP sends them.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../smpcrypto.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// Hex, spaces ignored, into bytes; `le`: least significant first.
static int hex(const char *s, uint8_t *out, int le)
{
	uint8_t b[64];
	int n = 0, k;
	while (*s) {
		int v;
		if (*s == ' ') { s++; continue; }
		sscanf(s, "%2x", &v);
		b[n++] = (uint8_t)v;
		s += 2;
	}
	for (k = 0; k < n; k++) out[k] = le ? b[n - 1 - k] : b[k];
	return n;
}

static int same(const uint8_t *a, const char *h, int le)
{
	uint8_t b[64];
	int n = hex(h, b, le);
	if (memcmp(a, b, (size_t)n)) {
		int k;
		printf("  got  ");
		for (k = 0; k < n; k++) printf("%02x", le ? a[n - 1 - k] : a[k]);
		printf("\n  want %s\n", h);
		return 0;
	}
	return 1;
}

int main(void)
{
	uint8_t k[16], p[64], o[16], r[16], r2[16], u[32], v[32], x[16], y[16];
	uint8_t a1[7], a2[7], mk[16], ltk[16], io[3], w[32];

	// AES-128, FIPS-197 C.1
	hex("000102030405060708090a0b0c0d0e0f", k, 0);
	hex("00112233445566778899aabbccddeeff", p, 0);
	aes128(k, p, o);
	CHECK(same(o, "69c4e0d86a7b0430d8cdb78070b4c55a", 0));

	// AES-CMAC, RFC 4493: lengths 0, 16, 40, 64
	hex("2b7e151628aed2a6abf7158809cf4f3c", k, 0);
	hex("6bc1bee22e409f96e93d7e117393172a ae2d8a571e03ac9c9eb76fac45af8e51"
	    "30c81c46a35ce411e5fbc1191a0a52ef f69f2445df4f9b17ad2b417be66c3710", p, 0);
	aes_cmac(k, p, 0, o);
	CHECK(same(o, "bb1d6929e95937287fa37d129b756746", 0));
	aes_cmac(k, p, 16, o);
	CHECK(same(o, "070a16b46b4d4144f79bdd9dd04a287c", 0));
	aes_cmac(k, p, 40, o);
	CHECK(same(o, "dfa66747de9ae63030ca32611497c827", 0));
	aes_cmac(k, p, 64, o);
	CHECK(same(o, "51f0bebf7e3b9d92fc49741779363cfe", 0));

	// c1 (Vol 3 Part H, 2.2.3)
	{
		uint8_t preq[7], pres[7], ia[6], ra[6];
		memset(k, 0, 16);
		hex("5783D52156AD6F0E6388274EC6702EE0", r, 1);
		hex("07071000000101", preq, 1);
		hex("05000800000302", pres, 1);
		hex("A1A2A3A4A5A6", ia, 1);
		hex("B1B2B3B4B5B6", ra, 1);
		smp_c1(k, r, preq, pres, 1, ia, 0, ra, o);
		CHECK(same(o, "1e1e3fef878988ead2a74dc5bef13b86", 1));
	}

	// s1 (2.2.4)
	memset(k, 0, 16);
	hex("000F0E0D0C0B0A091122334455667788", r, 1);
	hex("010203040506070899AABBCCDDEEFF00", r2, 1);
	smp_s1(k, r, r2, o);
	CHECK(same(o, "9a1fe1f0e8b0f49b5b4216ae796da062", 1));

	// ah (2.2.2), and an address it resolves
	{
		uint8_t pr[3], h[3], addr[6];
		hex("ec0234a357c8ad05341010a60a397d9b", k, 1);
		hex("708194", pr, 1);
		smp_ah(k, pr, h);
		CHECK(same(h, "0dfbaa", 1));
		memcpy(addr, h, 3);
		memcpy(addr + 3, pr, 3);
		CHECK(smp_rpa_match(k, addr));
		addr[0] ^= 1;
		CHECK(!smp_rpa_match(k, addr));
	}

	// f4, f5, f6, g2 (Appendix D)
	hex("20b003d2 f297be2c 5e2c83a7 e9f9a5b9 eff49111 acf4fddb cc030148 0e359de6", u, 1);
	hex("55188b3d 32f6bb9a 900afcfb eed4e72a 59cb9ac2 f19d7cfb 6b4fdd49 f47fc5fd", v, 1);
	hex("d5cb8454 d177733e ffffb2ec 712baeab", x, 1);
	smp_f4(u, v, x, 0, o);
	CHECK(same(o, "f2c916f1 07a9bd1c f1eda1be a974872d", 1));

	hex("ec0234a3 57c8ad05 341010a6 0a397d9b 99796b13 b4f866f1 868d34f3 73bfa698", w, 1);
	hex("a6e8e7cc 25a75f6e 216583f7 ff3dc4cf", y, 1);
	hex("00561237 37bfce", a1, 1);
	hex("00a71370 2dcfc1", a2, 1);
	smp_f5(w, x, y, a1, a2, mk, ltk);
	CHECK(same(mk, "2965f176 a1084a02 fd3f6a20 ce636e20", 1));
	CHECK(same(ltk, "69867911 69d7cd23 980522b5 94750a38", 1));

	hex("12a3343b b453bb54 08da42d2 0c2d0fc8", r, 1);
	hex("010102", io, 1);
	smp_f6(mk, x, y, r, io, a1, a2, o);
	CHECK(same(o, "e3c47398 9cd0e8c5 d26c0b09 da958f61", 1));

	CHECK(smp_g2(u, v, x, y) == 0x2f9ed5ba);

	printf("test_smpcrypto: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
