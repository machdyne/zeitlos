/*
 * Host test for sw/apps/fed/core/fkeys.c and fsig.c. docs/fed.md,
 * "Node keys" and "Signatures".
 *
 *   make -C sw/apps/fed test
 *
 * fkeys_vectors.txt comes from an INDEPENDENT implementation
 * (fed_ref.py: `cryptography`, dilithium-py, kyber-py and the release
 * tooling's SLH-DSA). Every signature is deterministic, so the C must
 * make the same bytes -- not merely ones that check.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/fkeys.h"
#include "../core/fobj.h"

static int checks, fails;
#define CK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int unhex(const char *h, uint8_t *b) {
	int n = 0;
	if (!strcmp(h, "-")) return 0;
	for (; h[0] && h[1]; h += 2) { unsigned v; sscanf(h, "%2x", &v); b[n++] = (uint8_t)v; }
	return n;
}

static char line[64 * 1024];
static uint8_t bun[2][FKEYS_BUNDLE_MAX];
static uint32_t bun_len[2];
static uint8_t seed[2][32];
static int slh[2];

int main(void) {
	FILE *f = fopen("fkeys_vectors.txt", "r");
	if (!f) { printf("no fkeys_vectors.txt\n"); return 1; }
	static char w[8][32 * 1024];
	static uint8_t a[16384], b[16384], c[16384];
	int sigs = 0, sig_same = 0, sig_check = 0, bads = 0, bad_refused = 0, blocks = 0, block_ok = 0;
	int bbad = 0, bbad_ok = 0;

	while (fgets(line, sizeof(line), f)) {
		int k = sscanf(line, "%s %s %s %s %s %s", w[0], w[1], w[2], w[3], w[4], w[5]);
		if (k < 1) continue;
		if (!strcmp(w[0], "node")) {
			static int i;
			unhex(w[1], seed[i]);
			slh[i] = atoi(w[2]);
			fkeys_init(seed[i], slh[i], NULL);
			uint32_t bl;
			const uint8_t *bb = fkeys_bundle(&bl);
			unhex(w[3], a);
			CK(!memcmp(fkeys_id(), a, 32), "node %d: the id from the seed", i);
			unhex(w[4], a);
			CK(!memcmp(fkeys_pin(), a, 32), "node %d: the pin", i);
			bun_len[i] = (uint32_t)unhex(w[5], bun[i]);
			CK(bl == bun_len[i] && !memcmp(bb, bun[i], bl), "node %d (%s SLH-DSA): the bundle, byte for byte (%u bytes)",
				i, slh[i] ? "with" : "without", (unsigned)bl);
			fbundle_t pb;
			uint16_t len;
			CK(fbundle_parse(bun[i], bun_len[i], &pb) == 0 && !memcmp(pb.id, fkeys_id(), 32) &&
				!memcmp(pb.pin, fkeys_pin(), 32) && fbundle_key(&pb, "ml-kem-1024", &len) && len == 1568 &&
				(fbundle_key(&pb, "slh-dsa-sha2-128s", &len) != 0) == (slh[i] != 0),
				"node %d: its bundle parses, with its id, pin and keys", i);
			CK(fkeys_has("ml-dsa-65") && fkeys_has("ed25519") && fkeys_has("slh-dsa-sha2-128s") == (slh[i] != 0) &&
				!fkeys_has("rsa"), "node %d: which keys it has", i);
			i++;
		} else if (!strcmp(w[0], "line")) {
			int i = atoi(w[1]);
			char out[FKEYS_LINE + 1];
			uint8_t id[32], pin[32];
			fkeys_init(seed[i], slh[i], NULL);
			fkeys_line(out);
			CK(!strcmp(out, w[2]), "node %d: the key line", i);
			CK(fkeys_line_parse(w[2], id, pin) && !memcmp(id, fkeys_id(), 32) && !memcmp(pin, fkeys_pin(), 32),
				"node %d: the key line read back", i);
		} else if (!strcmp(w[0], "sig") || !strcmp(w[0], "bad")) {
			int i = atoi(w[1]), sl;
			fbundle_t pb;
			uint16_t pkl;
			const uint8_t *pk;
			unhex(w[3], a);
			sl = unhex(w[4], b);
			fbundle_parse(bun[i], bun_len[i], &pb);
			pk = fbundle_key(&pb, w[2], &pkl);
			bool ok = pk && fsig_check(w[2], pk, pkl, pb.id, a, b, (uint32_t)sl);
			if (!strcmp(w[0], "sig")) {
				sigs++;
				sig_check += ok;
				fkeys_init(seed[i], slh[i], NULL);
				uint32_t n = fkeys_sign(w[2], a, c, sizeof(c));
				if (n == (uint32_t)sl && !memcmp(c, b, n)) sig_same++;
				else printf("  %s by node %d: %u bytes, differ\n", w[2], i, (unsigned)n);
			} else {
				bads++;
				bad_refused += !ok;
			}
		} else if (!strcmp(w[0], "block")) {
			int want = atoi(w[1]), count = atoi(w[2]), n = unhex(w[3], a);
			fsigs_t s;
			blocks++;
			int r = fsig_parse(a, (uint32_t)n, &s);
			if ((r == 0) == (want == 1) && (r || s.n == count)) {
				block_ok++;
				if (!r) {
					int m = fsig_write(&s, c, sizeof(c));
					CK(m == n && !memcmp(a, c, (size_t)n), "a block written back is the same bytes");
				}
			} else printf("  block %d: verdict %d, reference %d\n", blocks, r, want);
		} else if (!strcmp(w[0], "pub")) {
			uint8_t ps[48], pk[32], sk[64], org[32], id[32];
			static uint8_t sig[7856];
			unhex(w[1], ps);
			unhex(w[3], org);
			unhex(w[4], id);
			int sl = unhex(w[5], b);
			fkeys_publisher(ps, pk, sk);
			unhex(w[2], a);
			CK(!memcmp(pk, a, 32), "a publisher key from its seed");
			CK(fkeys_publisher_sign(sk, org, id, sig) && sl == 7856 && !memcmp(sig, b, 7856),
				"a list signed with a publisher key: the reference's bytes");
			CK(fsig_check("slh-dsa-sha2-128s", pk, 32, org, id, sig, 7856), "and it checks");
		} else if (!strcmp(w[0], "badbundle")) {
			fbundle_t pb;
			int n = unhex(w[1], a);
			bbad++;
			bbad_ok += fbundle_parse(a, (uint32_t)n, &pb) != 0;
		} else if (!strcmp(w[0], "goodbundle")) {
			fbundle_t pb;
			uint16_t len;
			int n = unhex(w[1], a);
			CK(fbundle_parse(a, (uint32_t)n, &pb) == 0 && fbundle_key(&pb, "zz-future", &len) && len == 40,
				"a bundle with an algorithm this build does not know: kept, by name");
		}
	}
	CK(sigs >= 5 && sig_same == sigs, "%d signatures made here: %d the reference's exact bytes", sigs, sig_same);
	CK(sig_check == sigs, "%d of the reference's signatures check here", sig_check);
	CK(bads >= 10 && bad_refused == bads, "%d bad signatures (altered, another object, another node): %d refused", bads, bad_refused);
	CK(blocks >= 10 && block_ok == blocks, "%d signature blocks: %d verdicts agree", blocks, block_ok);
	CK(bbad >= 5 && bbad_ok == bbad, "%d malformed bundles: %d refused", bbad, bbad_ok);

	// the key line's edges
	{
		uint8_t id[32], pin[32];
		char ln[FKEYS_LINE + 32];
		fkeys_init(seed[1], 0, NULL);
		fkeys_line(ln);
		CK(fkeys_line_parse(ln, id, pin), "a line");
		strcat(ln, " bbs.example:9070");
		CK(fkeys_line_parse(ln, id, pin), "a line, then more on the same line");
		ln[FKEYS_LINE] = 'x';
		CK(!fkeys_line_parse(ln, id, pin), "a line run on: refused");
		fkeys_line(ln);
		ln[10] = 'G';
		CK(!fkeys_line_parse(ln, id, pin), "not hex: refused");
		CK(!fkeys_line_parse("zfed1:00", id, pin) && !fkeys_line_parse("", id, pin), "not a key line: refused");
		// a copy a terminal or a mail client wrapped: whitespace anywhere inside
		{
			char w[FKEYS_LINE + 64], one[FKEYS_LINE + 1];
			uint8_t id2[32], pin2[32];
			fkeys_line(one);
			fkeys_line_parse(one, id, pin);
			int o = 0;
			for (int i = 0; i < FKEYS_LINE; i++) {
				if (i && i % 34 == 0) { w[o++] = '\r'; w[o++] = '\n'; }
				if (i == 70) w[o++] = ' ';
				w[o++] = one[i];
			}
			w[o] = 0;
			CK(fkeys_line_parse(w, id2, pin2) && !memcmp(id, id2, 32) && !memcmp(pin, pin2, 32), "wrapped, with spaces: the same key");
			strcat(w, " host:1");
			CK(fkeys_line_scan(w, id2, pin2) == o, "fkeys_line_scan: how much it took, the rest left");
			w[o - 3] = '\n';
			w[o - 2] = 0;
			CK(!fkeys_line_parse(w, id2, pin2), "a digit short: refused");
			for (int i = 0; one[i]; i++) if (one[i] >= 'a' && one[i] <= 'f') one[i] = (char)(one[i] - 32);
			memcpy(one, "zfed2", 5);
			CK(fkeys_line_parse(one, id2, pin2) && !memcmp(id, id2, 32), "upper-case hex: the same key");
		}
	}
	// SLH-DSA only where the node offers it
	{
		fkeys_init(seed[1], 0, NULL);
		CK(fkeys_sign("slh-dsa-sha2-128s", seed[0], c, sizeof(c)) == 0 && fkeys_sign("rsa", seed[0], c, sizeof(c)) == 0 &&
			fkeys_sign("ml-dsa-65", seed[0], c, 100) == 0, "no signature without the key, or the room");
	}
	// the block helpers
	{
		fsigs_t s;
		memset(&s, 0, sizeof(s));
		CK(fsig_add(&s, "ed25519", a, 64) == 1 && fsig_add(&s, "ed25519", a, 64) == 0 && fsig_add(&s, "ed25519", b, 64) == 1 && s.n == 2,
			"fsig_add: the same bytes once; another signature by the same name kept (a list signed by two keys)");
		for (int i = 0; i < 6; i++) fsig_add(&s, "x", a + i, 8);
		CK(fsig_add(&s, "y", a, 8) == -1 && s.n == FSIG_MAX, "a block holds at most %d", FSIG_MAX);
		CK(falg_find("ml-kem-1024")->kind == FALG_KEM && falg_find("ed25519")->sig == 64 && !falg_find("ed2551"),
			"the algorithms by name");
	}
	printf("fkeys: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
