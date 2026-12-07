/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for sw/common/zmldsa.c. docs/mldsa.md, "Testing".
 *
 *   make -C sw/common/tests -f Makefile.zmldsa
 *
 * mldsa_vectors.txt (gen_pq_vectors.py): NIST's ACVP vectors for
 * ML-DSA-65 (key generation; deterministic and hedged signing;
 * verification, invalid signatures among them), and cases from
 * dilithium-py, an independent implementation -- tampered signatures
 * included.
 */
#include "test_pqsig.h"
#include "../zmldsa.h"

int main(void) {
	static char line[1 << 20];
	static uint8_t a[16384], b[16384], ctx[256], msg[1 << 19], rnd[64];
	static uint8_t pk[ZMLDSA_PK_BYTES], sk[ZMLDSA_SK_BYTES], sig[ZMLDSA_SIG_BYTES];
	int n = 0, bad = 0, kg = 0, sg = 0, vf = 0;
	FILE *f = fopen("mldsa_vectors.txt", "r");
	if (!f) { printf("no mldsa_vectors.txt\n"); return 1; }
	while (fgets(line, sizeof line, f)) {
		char *x[8];
		int nf = fields(line, x), ok = 0;
		if (nf < 2) continue;
		n++;
		if (!strcmp(x[1], "kg")) {
			kg++;
			unhex(x[2], rnd, sizeof rnd);
			zmldsa_keypair(pk, sk, rnd);
			unhex(x[3], a, sizeof a); unhex(x[4], b, sizeof b);
			ok = !memcmp(pk, a, ZMLDSA_PK_BYTES) && !memcmp(sk, b, ZMLDSA_SK_BYTES);
		} else if (!strcmp(x[1], "sig")) {
			sg++;
			unhex(x[2], sk, sizeof sk);
			size_t cl = unhex(x[3], ctx, sizeof ctx), ml = unhex(x[4], msg, sizeof msg);
			size_t rl = unhex(x[5], rnd, sizeof rnd);
			unhex(x[6], a, sizeof a);
			ok = zmldsa_sign(sig, msg, ml, ctx, cl, sk, rl ? rnd : NULL) && !memcmp(sig, a, ZMLDSA_SIG_BYTES);
		} else if (!strcmp(x[1], "ver")) {
			vf++;
			unhex(x[2], pk, sizeof pk);
			size_t cl = unhex(x[3], ctx, sizeof ctx), ml = unhex(x[4], msg, sizeof msg);
			size_t sl = unhex(x[5], a, sizeof a);
			int want = atoi(x[6]);
			int got = sl == ZMLDSA_SIG_BYTES && zmldsa_verify(a, msg, ml, ctx, cl, pk);
			ok = got == want;
		}
		if (!ok) { bad++; printf("FAIL line %d: %s %s\n", n, x[0], x[1]); }
	}
	fclose(f);
	printf("zmldsa: %d cases (%d key pairs, %d signatures, %d checks), %d failed\n", n, kg, sg, vf, bad);
	return bad != 0;
}
