/*
 * Tests for sealed letters (core/fmail.c): known answers from an
 * independent Python implementation (tests/gen_mail_kat.py), every byte
 * tampered with, another node's keys, what must be refused, and random
 * round trips.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/fmail.h"
#include "../../../common/zsha256.h"
#include "mail_kat.h"

extern int plat_fake_random;
extern uint32_t plat_fake_random_at;
static int checks, fails;
#define CK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// This node's bundle, parsed (fkeys has the keys from the seed).
static void me(fbundle_t *b) {
	uint32_t bl;
	const uint8_t *bb = fkeys_bundle(&bl);
	fbundle_parse(bb, bl, b);
}

int main(void) {
	static uint8_t sealed[20000], opened[20000];
	fbundle_t to;
	// -- 1. known answers --
	fkeys_init(kat_seed, false, NULL);
	me(&to);
	plat_fake_random = 1;
	plat_fake_random_at = 0;
	int n = fmail_seal(sealed, sizeof(sealed), kat_letter, sizeof(kat_letter), &to);
	plat_fake_random = 0;
	CK(n == (int)sizeof(kat_sealed) && !memcmp(sealed, kat_sealed, sizeof(kat_sealed)),
		"a sealed letter: byte for byte what Python makes (%d bytes, %d on top)", n, n - (int)sizeof(kat_letter));
	CK(n - (int)sizeof(kat_letter) == FMAIL_OVERHEAD, "the overhead: %d", FMAIL_OVERHEAD);
	int m = fmail_open(opened, sizeof(opened), kat_sealed, sizeof(kat_sealed));
	CK(m == (int)sizeof(kat_letter) && !memcmp(opened, kat_letter, sizeof(kat_letter)), "Python's sealed letter opens");
	// -- 2. every byte tampered with --
	{
		int opened_bad = 0;
		static uint8_t t[sizeof(kat_sealed)];
		for (uint32_t i = 0; i < sizeof(kat_sealed); i++) {
			memcpy(t, kat_sealed, sizeof(t));
			t[i] ^= 0x01;
			if (fmail_open(opened, sizeof(opened), t, sizeof(t)) >= 0) opened_bad++;
		}
		CK(opened_bad == 0, "any one byte changed -- magic, count, name, ciphertext, nonce, body, tag: never opens (%d did)", opened_bad);
	}
	// -- 3. another node --
	{
		uint8_t s2[32];
		memset(s2, 0x55, 32);
		fkeys_init(s2, false, NULL);
		CK(fmail_open(opened, sizeof(opened), kat_sealed, sizeof(kat_sealed)) < 0, "another node's keys: it does not open");
		fkeys_init(kat_seed, false, NULL);
	}
	// -- 4. what is refused --
	{
		static uint8_t badb[FKEYS_BUNDLE_MAX];
		uint32_t bl;
		fbundle_t bad;
		const uint8_t *bb = fkeys_bundle(&bl);
		memcpy(badb, bb, bl);
		fbundle_parse(badb, bl, &bad);
		uint16_t kl;
		uint8_t *ek = (uint8_t *)fbundle_key(&bad, "ml-kem-1024", &kl);
		ek[0] = 0xff; ek[1] = 0xff;						// a coefficient >= q
		CK(fmail_seal(sealed, sizeof(sealed), kat_letter, sizeof(kat_letter), &bad) < 0,
			"an ML-KEM key failing FIPS 203's modulus check: refused");
		bad.n = 1;										// ed25519 alone: no KEM
		CK(fmail_seal(sealed, sizeof(sealed), kat_letter, sizeof(kat_letter), &bad) < 0, "a bundle with no KEM: refused");
		CK(fmail_open(opened, sizeof(opened), kat_sealed, FMAIL_OVERHEAD - 1) < 0, "shorter than the overhead: refused");
		CK(fmail_open(opened, sizeof(opened), kat_sealed, sizeof(kat_sealed) - 1) < 0, "one byte short: refused");
		CK(fmail_seal(sealed, FMAIL_OVERHEAD + 3, kat_letter, sizeof(kat_letter), &to) < 0,
			"no room to seal into: refused");
		CK(fmail_open(opened, 10, kat_sealed, sizeof(kat_sealed)) < 0, "no room to open into: refused");
	}
	// -- 5. random round trips --
	{
		srand(7);
		int bad = 0;
		static uint8_t letter[3000];
		for (int t = 0; t < 40; t++) {
			uint8_t seed[32];
			fbundle_t b;
			for (int i = 0; i < 32; i++) seed[i] = (uint8_t)rand();
			uint32_t len = (uint32_t)(rand() % 3000);
			for (uint32_t i = 0; i < len; i++) letter[i] = (uint8_t)rand();
			fkeys_init(seed, false, NULL);
			me(&b);
			int s = fmail_seal(sealed, sizeof(sealed), letter, len, &b);
			int o = s < 0 ? -1 : fmail_open(opened, sizeof(opened), sealed, (uint32_t)s);
			if (s != (int)(len + FMAIL_OVERHEAD) || o != (int)len || memcmp(opened, letter, len)) bad++;
		}
		CK(bad == 0, "40 letters of 0-3000 bytes to random nodes: each opens to itself (%d did not)", bad);
	}
	printf("fmail: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
