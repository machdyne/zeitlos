/*
 * A known-answer test of the whole zfed 2 handshake. docs/fed.md,
 * "Sessions".
 *
 * Two sessions run the handshake in one process with fixed randomness
 * (plat_fake_random), each with its own node's keys in turn (fkeys is
 * one per process); gen_handshake_kat.py recomputed what must come of it
 * with independent implementations -- kyber-py's ML-KEM-1024, hashlib.
 * The messages and the transcript hash must match byte for byte, and so
 * must the session keys: the only check that notices a handshake leaving
 * out one of its three secrets, which would otherwise work perfectly.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../core/fsess.h"
#include "../core/fstore.h"
#include "../core/fkeys.h"
#include "../../../common/zsha256.h"
#include "handshake_kat.h"

extern int plat_quiet, plat_fake_random;
extern uint32_t plat_fake_random_at;
static int checks, fails;
#define CK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define NOW 1790505386u
static uint8_t seed_i[32], seed_r[32], id_i[32], id_r[32], pin_i[32], pin_r[32];
static fsess_t I, R, R2;

static bool yes(const uint8_t k[32], void *c) { (void)k; (void)c; return true; }
static bool no(const uint8_t k[32], void *c) { (void)k; (void)c; return false; }
static bool yes_o(const uint8_t k[32], const char *t, void *c) { (void)k; (void)t; (void)c; return true; }
static bool pin(const uint8_t k[32], uint8_t p[32], void *c) {
	(void)c;
	if (!memcmp(k, id_i, 32)) { memcpy(p, pin_i, 32); return true; }
	if (!memcmp(k, id_r, 32)) { memcpy(p, pin_r, 32); return true; }
	return false;
}
static void as(fsess_t *s) { fkeys_init(s == &I ? seed_i : seed_r, false, NULL); }

// Moves what one side has to send to the other, each with its own keys.
static uint32_t pass(fsess_t *from, fsess_t *to, uint8_t *copy) {
	const uint8_t *p;
	as(from);
	uint32_t n = fsess_output(from, &p);
	if (copy) memcpy(copy, p, n);
	as(to);
	if (n) fsess_input(to, p, n);
	as(from);
	fsess_consumed(from, n);
	return n;
}

// A node's bundle object, into the store -- as fed does at start.
static void bundle(const uint8_t seed[32]) {
	static uint8_t buf[FSTORE_REC_MAX];
	fobj_t o;
	uint32_t pos, bl;
	fkeys_init(seed, false, NULL);
	const uint8_t *b = fkeys_bundle(&bl);
	memset(&o, 0, sizeof(o));
	fsess_bundle_topic(fkeys_id(), o.topic);
	snprintf(o.type, sizeof(o.type), "fed.keys");
	snprintf(o.key, sizeof(o.key), "keys");
	o.format = FOBJ_BYTES; o.kind = FOBJ_STATE; o.time = NOW - 1000; o.seq = 1; o.len = bl;
	memcpy(o.origin, fkeys_id(), 32);
	int n = fobj_make(&o, b, buf, sizeof(buf));
	fstore_put(buf, (uint32_t)n, NOW, &pos);
}

int main(void) {
	static uint8_t m[16384];
	char dir[64], cmd[128];
	uint8_t h[32];
	plat_quiet = 1;
	snprintf(dir, sizeof(dir), "/tmp/fhs-test-%d", (int)getpid());
	fstore_open(dir, NOW, NULL, 0);			// one store for both: each holds the other's keys
	memset(seed_i, 0x11, 32); fkeys_init(seed_i, false, NULL); memcpy(id_i, fkeys_id(), 32); memcpy(pin_i, fkeys_pin(), 32);
	memset(seed_r, 0x22, 32); fkeys_init(seed_r, false, NULL); memcpy(id_r, fkeys_id(), 32); memcpy(pin_r, fkeys_pin(), 32);
	bundle(seed_i);
	bundle(seed_r);

	plat_fake_random = 1;
	plat_fake_random_at = 0;
	fsess_cfg_t ci, cr;
	memset(&ci, 0, sizeof(ci)); memset(&cr, 0, sizeof(cr));
	ci.peer = id_r; ci.peer_pin = pin_r; ci.origin_ok = yes_o; ci.wants = "t/*"; ci.now = NOW;
	cr.allowed = yes; cr.pin_of = pin; cr.origin_ok = yes_o; cr.wants = "t/*"; cr.now = NOW;
	as(&I); fsess_init(&I, &ci, true);
	as(&R); fsess_init(&R, &cr, false);
	uint32_t n = pass(&I, &R, m);				// HI
	CK(n == sizeof(kat_hi) && !memcmp(m, kat_hi, n), "HI, byte for byte");
	n = pass(&R, &I, m);						// KEYS; I answers with its KEX
	CK(n == sizeof(kat_keys) && !memcmp(m, kat_keys, n), "KEYS, byte for byte: R holds I's keys, and sends none of its own");
	n = pass(&I, &R, m);						// KEX(I); R answers with its KEX and HELLO
	z_sha256(h, m, n);
	CK(n == 2 + 2 * 1568 && !memcmp(h, kat_kex_i_sha256, 32), "I's KEX, byte for byte (%u bytes)", (unsigned)n);
	CK(!memcmp(R.th, kat_th, 32), "the transcript hash");
	CK(!memcmp(R.key_in, kat_i2r, 32) && !memcmp(R.key_out, kat_r2i, 32),
		"the session keys: all three secrets in them, as recomputed independently");
	n = pass(&R, &I, m);						// KEX(R) and R's HELLO
	z_sha256(h, m, 2 * 1568);
	CK(!memcmp(h, kat_kex_r_sha256, 32), "R's KEX, byte for byte");
	CK(!memcmp(I.th, kat_th, 32) && !memcmp(I.key_out, kat_i2r, 32) && !memcmp(I.key_in, kat_r2i, 32),
		"the same transcript and keys on I's side");
	plat_fake_random = 0;
	for (int i = 0; i < 20 && (I.state == FS_RUNNING || R.state == FS_RUNNING); i++) { pass(&I, &R, NULL); pass(&R, &I, NULL); }
	CK(I.state == FS_DONE && R.state == FS_DONE, "and the session finishes (%s / %s)", I.error, R.error);

	// a time a moment BEFORE the session began is no time at all
	{
		as(&R);
		fsess_init(&R2, &cr, false);
		fsess_poll(&R2, 100000);
		fsess_poll(&R2, 99999);
		CK(R2.state == FS_RUNNING, "polled with a time just before its start: still running (%s)", R2.error);
		fsess_poll(&R2, 100000 + FSESS_SHAKE_MS + 1);
		CK(R2.state == FS_FAILED && strstr(R2.error, "handshake"), "and the handshake limit still works (%s)", R2.error);
	}
	// a stranger is refused on its first message, before any cryptography
	{
		fsess_cfg_t c = cr;
		c.allowed = no;
		as(&R);
		fsess_init(&R2, &c, false);
		fsess_input(&R2, kat_hi, sizeof(kat_hi));
		CK(R2.state == FS_FAILED && strstr(R2.error, "not a node"), "a stranger: refused on its first 69 bytes (%s)", R2.error);
		const uint8_t *p;
		CK(fsess_output(&R2, &p) == 0, "and told nothing");
	}
	// an ephemeral ML-KEM key that fails FIPS 203's check is refused
	{
		static uint8_t kex[2 + 2 * 1568];
		as(&R);
		fsess_init(&R2, &cr, false);
		fsess_input(&R2, kat_hi, sizeof(kat_hi));
		memset(kex, 0, sizeof(kex));
		kex[2 + 1568] = 0xFF; kex[2 + 1568 + 1] |= 0x0F;		// the first coefficient: 4095, not below q
		fsess_input(&R2, kex, sizeof(kex));
		CK(R2.state == FS_FAILED && strstr(R2.error, "ephemeral"), "an ephemeral key with a coefficient >= q: refused (%s)", R2.error);
	}
	fstore_close();
	snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
	if (system(cmd)) return 1;
	printf("handshake: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
