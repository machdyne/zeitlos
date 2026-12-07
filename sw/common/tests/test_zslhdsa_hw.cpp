/*
 * sw/common/zslhdsa.c's SHA-256 block path, run against the REAL
 * rtl/sha256.v under Verilator. docs/slhdsa.md, "Testing".
 *
 *   make -C sw/common/tests -f Makefile.zslhdsahw      (needs verilator)
 *
 * zslhdsa.c is built with Z_SHA256_HW_TEST, its register accesses
 * coming here, a bus cycle at a time. Every compression of an SLH-DSA
 * operation then goes through the RTL: NIST's key generation, every
 * signature check in slhdsa_vectors.txt (valid and invalid), and one of
 * NIST's deterministic signatures -- 2.2 million compressions -- must
 * come out exactly as the vectors say. After each operation the block
 * must be released and its state cleared.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include "Vsha256.h"
#include "verilated.h"

extern "C" {
#include "../zslhdsa.h"
uint32_t zsha_hw_rd(uint32_t word);
void zsha_hw_wr(uint32_t word, uint32_t v);
uint32_t zsha_hw_owner_id(void);
}

static Vsha256 *top;
static uint64_t cycles, starts;

static void tick() {
	top->clk = 0; top->eval();
	top->clk = 1; top->eval();
	cycles++;
}

static uint32_t bus(uint32_t word, int we, uint32_t v) {
	top->wb_adr_i = word; top->wb_dat_i = v; top->wb_we_i = we;
	top->wb_stb_i = 1; top->wb_cyc_i = 1; top->wb_sel_i = 0xF;
	int guard = 0;
	do { tick(); } while (!top->wb_ack_o && ++guard < 50);
	if (guard >= 50) { printf("FAIL: bus access to %u never acked\n", word); exit(1); }
	uint32_t r = top->wb_dat_o;
	top->wb_stb_i = 0; top->wb_cyc_i = 0; top->wb_we_i = 0;
	tick();
	return r;
}

extern "C" uint32_t zsha_hw_rd(uint32_t w) { return bus(w, 0, 0); }
extern "C" void zsha_hw_wr(uint32_t w, uint32_t v) { if (w == 1 && (v & 1)) starts++; bus(w, 1, v); }
extern "C" uint32_t zsha_hw_owner_id(void) { return 42; }

static bool block_clean() {
	if (zsha_hw_rd(3) != 0) return false;
	for (int i = 0; i < 8; i++) if (zsha_hw_rd(8 + i) != 0) return false;
	return true;
}

static size_t unhex(const char *s, uint8_t *out, size_t cap) {
	if (!strcmp(s, "-")) return 0;
	size_t n = strlen(s) / 2;
	if (n > cap) { printf("field too long\n"); exit(1); }
	for (size_t i = 0; i < n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; }
	return n;
}

int main(int argc, char **argv) {
	Verilated::commandArgs(argc, argv);
	top = new Vsha256;
	top->resetn = 0; tick(); tick(); top->resetn = 1; tick();
	static char line[1 << 20];
	static uint8_t a[16384], b[16384], ctx[256], msg[1 << 19], rnd[64];
	static uint8_t pk[ZSLHDSA_PK_BYTES], sk[ZSLHDSA_SK_BYTES], sig[ZSLHDSA_SIG_BYTES];
	int kg = 0, sg = 0, vf = 0, bad = 0;
	FILE *f = fopen("slhdsa_vectors.txt", "r");
	if (!f) { printf("no slhdsa_vectors.txt\n"); return 1; }
	while (fgets(line, sizeof line, f)) {
		char *x[8]; int nf = 0;
		for (char *t = strtok(line, " \r\n"); t && nf < 8; t = strtok(NULL, " \r\n")) x[nf++] = t;
		if (nf < 2 || strcmp(x[0], "nist")) continue;
		bool ok = true, ran = false;
		if (!strcmp(x[1], "kg") && kg < 1) {
			kg++; ran = true;
			unhex(x[2], rnd, sizeof rnd);
			zslhdsa_keypair(pk, sk, rnd);
			unhex(x[3], a, sizeof a); unhex(x[4], b, sizeof b);
			ok = zslhdsa_used_hw && !memcmp(pk, a, ZSLHDSA_PK_BYTES) && !memcmp(sk, b, ZSLHDSA_SK_BYTES);
		} else if (!strcmp(x[1], "sig") && sg < 1 && !strcmp(x[5], "-")) {
			sg++; ran = true;
			unhex(x[2], sk, sizeof sk);
			size_t cl = unhex(x[3], ctx, sizeof ctx), ml = unhex(x[4], msg, sizeof msg);
			unhex(x[6], a, sizeof a);
			ok = zslhdsa_sign(sig, msg, ml, ctx, cl, sk, NULL) && zslhdsa_used_hw && !memcmp(sig, a, ZSLHDSA_SIG_BYTES);
		} else if (!strcmp(x[1], "ver")) {
			vf++; ran = true;
			unhex(x[2], pk, sizeof pk);
			size_t cl = unhex(x[3], ctx, sizeof ctx), ml = unhex(x[4], msg, sizeof msg);
			size_t sl = unhex(x[5], a, sizeof a);
			int got = sl == ZSLHDSA_SIG_BYTES && zslhdsa_verify(a, msg, ml, ctx, cl, pk);
			ok = got == atoi(x[6]) && (sl != ZSLHDSA_SIG_BYTES || zslhdsa_used_hw);
		}
		if (ran && !block_clean()) { ok = false; printf("  the block was left claimed or holding state\n"); }
		if (ran && !ok) { bad++; printf("FAIL: %s %s\n", x[0], x[1]); }
	}
	fclose(f);
	printf("zslhdsa through rtl/sha256.v: %d key pair, %d signature, %d checks; %d failed; "
		"%llu compressions, %llu clocks (%llu a compression, bus included)\n",
		kg, sg, vf, bad, (unsigned long long)starts, (unsigned long long)cycles,
		(unsigned long long)(starts ? cycles / starts : 0));
	delete top;
	return bad != 0 || kg != 1 || sg != 1;
}
