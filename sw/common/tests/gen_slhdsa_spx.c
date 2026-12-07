/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A driver for the SPHINCS+ team's own FIPS 205 code (github.com/
 * sphincs/sphincsplus, branch bas/fips205, ref/), so gen_pq_vectors.py
 * can hold sw/ext/slhdsa to an implementation it does not share code
 * with. Built by the generator against a checkout; not part of the tree's
 * builds.
 *
 * stdin, one request per line (hex):
 *   kg   <seed 48>                    -> <pk> <sk>
 *   sign <sk> <ctx|-> <msg|-> <addrnd|->  -> <sig>
 * An empty field is "-". addrnd "-" is the deterministic variant.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "api.h"
#include "params.h"

int crypto_sign_seed_keypair(unsigned char *pk, unsigned char *sk, const unsigned char *seed);
int crypto_sign_signature_derand(uint8_t *sig, size_t *siglen, const uint8_t *m, size_t mlen,
	const uint8_t *ctx, size_t ctxlen, const uint8_t *sk, const uint8_t *addrnd);

static size_t unhex(const char *s, uint8_t *out) {
	if (!strcmp(s, "-")) return 0;
	size_t n = strlen(s) / 2;
	for (size_t i = 0; i < n; i++) sscanf(s + 2 * i, "%2hhx", &out[i]);
	return n;
}
static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }

void randombytes(unsigned char *x, unsigned long long n) { (void)x; (void)n; abort(); }

int main(void) {
	static char line[1 << 16], a[1 << 15], b[600], c[1 << 15], d[100], op[8];
	static uint8_t sk[CRYPTO_SECRETKEYBYTES], pk[CRYPTO_PUBLICKEYBYTES], seed[CRYPTO_SEEDBYTES];
	static uint8_t ctx[256], msg[1 << 14], rnd[SPX_N], sig[CRYPTO_BYTES];
	while (fgets(line, sizeof line, stdin)) {
		if (sscanf(line, "%7s", op) != 1) continue;
		if (!strcmp(op, "kg")) {
			sscanf(line, "%*s %s", a); unhex(a, seed);
			crypto_sign_seed_keypair(pk, sk, seed);
			hex(pk, sizeof pk); printf(" "); hex(sk, sizeof sk); printf("\n");
		} else {
			sscanf(line, "%*s %s %s %s %s", a, b, c, d);
			unhex(a, sk);
			size_t cl = unhex(b, ctx), ml = unhex(c, msg), rl = unhex(d, rnd);
			size_t sl;
			crypto_sign_signature_derand(sig, &sl, msg, ml, ctx, cl, sk, rl ? rnd : NULL);
			hex(sig, sl); printf("\n");
		}
		fflush(stdout);
	}
	return 0;
}
