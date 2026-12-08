/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A zfed session. docs/fed.md, "Sessions"; the interface in fsess.h.
 *
 *   I -> R  HI    "ZFED2" | I's id | the pin of R's keys I holds (zeros: none)     69 bytes
 *   R -> I  KEYS  "ZFED2" | the pin of I's keys R holds (zeros: none)
 *                 | length (2, BE) | R's bundle object, if I's pin was not R's current
 *   I -> R  KEX   length (2, BE) | I's bundle object, if R asked
 *                 | for each KEM k both bundles have: Encaps(R's key k) | a fresh key ekE_k
 *   R -> I  KEX   for each k: Encaps(ekE_k) | Encaps(I's key k)
 *
 *   th  = SHA-256("zfed handshake 2" | the four messages)
 *   prk = HMAC-SHA256(th, ssR... | ssE... | ssI...)
 *   i2r = HMAC(prk, "zfed i2r" | 1), r2i = HMAC(prk, "zfed r2i" | 1)
 *
 * No signatures: each side is authenticated by opening what was sealed
 * to its key. R's first frame (HELLO) decrypts only for an I that talks
 * to the real R; I answers only then, and its HELLO decrypts only for
 * the real I. ekE gives forward secrecy: a seed stolen later opens no
 * recorded session.
 *
 * Then, both ways: HELLO (epoch, wants), GET (after N) -> OBJ ... END,
 * BYE. Frames: a 2-byte big-endian length L, then L bytes: ciphertext
 * and a 16-byte tag. XChaCha20-Poly1305, the key for that direction, a
 * 64-bit counter as the nonce (little-endian, then zeros), the length
 * bytes as associated data. The first plaintext byte is the type.
 *
 * R decides on I from HI, before any cryptography: a stranger costs it
 * a 69-byte read.
 */
#include <string.h>
#include <stdio.h>
#include "fsess.h"
#include "../../../common/zplat.h"
#include "../../../common/zsha256.h"
#include "../../../ext/monocypher/monocypher.h"

enum { P_HI = 0, P_KEYS, P_KEXI, P_KEXR, P_CONFIRM, P_RUN };	// phases
enum { T_HELLO = 2, T_GET, T_OBJ, T_END, T_BYE };				// frame types

static const char magic[5] = { 'Z', 'F', 'E', 'D', '2' };
static const uint8_t zero32[32];

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static void wipe_secrets(fsess_t *s) {
	crypto_wipe(s->eph_dk, sizeof(s->eph_dk));
	crypto_wipe(s->ss, sizeof(s->ss));
}

static void fail(fsess_t *s, const char *why) {
	if (s->state != FS_RUNNING) return;
	s->state = FS_FAILED;
	snprintf(s->error, sizeof(s->error), "%s", why);
	wipe_secrets(s);
	crypto_wipe(s->key_in, sizeof(s->key_in));
	crypto_wipe(s->key_out, sizeof(s->key_out));
}

// -- bundles --

void fsess_bundle_topic(const uint8_t id[32], char out[26]) {
	char sid[17];
	fobj_short_id(id, sid);
	snprintf(out, 26, "fed/node/%s", sid);
}

bool fsess_bundle_ok(const uint8_t *rec, uint32_t n, const uint8_t id[32], const uint8_t pin[32], fbundle_t *b) {
	fobj_t o;
	fsigs_t sg;
	char t[26];
	if (fstore_rec_parse(rec, n, 0, &o, &sg)) return false;
	fsess_bundle_topic(id, t);
	if (strcmp(o.topic, t) || strcmp(o.key, "keys") || o.kind != FOBJ_STATE || o.format != FOBJ_BYTES ||
			memcmp(o.origin, id, 32)) return false;
	if (fbundle_parse(o.payload, o.len, b) || memcmp(b->id, id, 32)) return false;
	return !memcmp(b->pin, pin, 32);
}

int fsess_bundle_get(const uint8_t id[32], const uint8_t pin[32], uint8_t *buf, uint32_t cap) {
	char t[26];
	fbundle_t b;
	fsess_bundle_topic(id, t);
	int n = fstore_state_get(t, id, "keys", buf, cap);
	return n > 0 && fsess_bundle_ok(buf, (uint32_t)n, id, pin, &b) ? n : 0;
}

// -- the KEMs: the ones both bundles have, in name order --

static bool kems_from(fsess_t *s, const fbundle_t *peer) {
	fbundle_t mine;
	uint32_t ml;
	const uint8_t *mb = fkeys_bundle(&ml);
	s->nkem = 0;
	if (fbundle_parse(mb, ml, &mine)) return false;
	for (int i = 0; i < mine.n; i++) {
		const falg_t *a = falg_find(mine.k[i].name);
		uint16_t len;
		const uint8_t *k;
		if (!a || a->kind != FALG_KEM || !(k = fbundle_key(peer, mine.k[i].name, &len))) continue;
		if (s->nkem == FSESS_KEMS || len != ZMLKEM1024_EK_BYTES || !zmlkem1024_ek_ok(k)) return false;
		strcpy(s->kem[s->nkem], mine.k[i].name);
		memcpy(s->peer_ek[s->nkem], k, len);
		s->nkem++;
	}
	return s->nkem > 0;
}

// Encapsulates to ek: the ciphertext into ct, the secret into ss.
static bool encaps(const uint8_t *ek, uint8_t *ct, uint8_t ss[32]) {
	uint8_t m[32];
	plat_random(m, sizeof(m));
	bool ok = zmlkem1024_encaps(ct, ss, ek, m);
	crypto_wipe(m, sizeof(m));
	return ok;
}

// -- the keys --

static void keys(fsess_t *s) {
	uint8_t prk[32], i2r[32], r2i[32];
	z_sha256_final(&s->thc, s->th);
	fkeys_hmac(prk, s->th, 32, s->ss[0], (uint32_t)(32 * 3 * s->nkem), NULL, 0);	// ssR | ssE | ssI
	crypto_wipe(s->ss, sizeof(s->ss));
	fkeys_hmac(i2r, prk, 32, (const uint8_t *)"zfed i2r\x01", 9, NULL, 0);
	fkeys_hmac(r2i, prk, 32, (const uint8_t *)"zfed r2i\x01", 9, NULL, 0);
	memcpy(s->key_out, s->initiator ? i2r : r2i, 32);
	memcpy(s->key_in, s->initiator ? r2i : i2r, 32);
	crypto_wipe(i2r, 32); crypto_wipe(r2i, 32); crypto_wipe(prk, 32);
}

// -- out: raw bytes and frames --

static uint8_t *out_room(fsess_t *s, uint32_t n) {
	if (s->out_head && s->out_head + s->out_len + n > sizeof(s->out)) {
		memmove(s->out, s->out + s->out_head, s->out_len);
		s->out_head = 0;
	}
	if (s->out_head + s->out_len + n > sizeof(s->out)) return NULL;
	return s->out + s->out_head + s->out_len;
}

// Clear handshake bytes: sent, and into the transcript.
static void out_clear(fsess_t *s, const void *d, uint32_t n) {
	uint8_t *p = out_room(s, n);
	if (!p) { fail(s, "output full"); return; }
	memcpy(p, d, n);
	s->out_len += n;
	z_sha256_update(&s->thc, d, n);
}

static uint8_t *frame_begin(fsess_t *s, uint32_t cap) {
	uint8_t *p = out_room(s, 2 + cap + 16);
	return p ? p + 2 : NULL;
}

static void nonce(uint64_t n, uint8_t out[24]) {
	memset(out, 0, 24);
	for (int i = 0; i < 8; i++) out[i] = (uint8_t)(n >> (8 * i));
}

static void frame_end(fsess_t *s, uint32_t len) {
	uint8_t *p = s->out + s->out_head + s->out_len, nc[24];
	uint32_t l = len + 16;
	p[0] = (uint8_t)(l >> 8); p[1] = (uint8_t)l;
	nonce(s->n_out++, nc);
	crypto_aead_lock(p + 2, p + 2 + len, s->key_out, nc, p, 2, p + 2, len);	// in place
	s->out_len += 2 + l;
}

static void send_small(fsess_t *s, uint8_t type, const uint8_t *body, uint32_t n) {
	uint8_t *f = frame_begin(s, 1 + n);
	if (!f) { fail(s, "output full"); return; }
	f[0] = type;
	if (n) memcpy(f + 1, body, n);
	frame_end(s, 1 + n);
}

static void send_hello(fsess_t *s) {
	uint32_t wl = (uint32_t)strlen(s->cfg.wants);
	uint8_t *f = frame_begin(s, 1 + 8 + wl);
	uint64_t e = fstore_epoch();
	if (!f) { fail(s, "output full"); return; }
	f[0] = T_HELLO;
	for (int i = 0; i < 8; i++) f[1 + i] = (uint8_t)(e >> (8 * i));
	memcpy(f + 9, s->cfg.wants, wl);
	frame_end(s, 9 + wl);
	s->hello_sent = true;
}

// -- the patterns --

bool fsess_wanted(const char *patterns, const char *topic) {
	size_t tl = strlen(topic);
	for (const char *p = patterns; *p; ) {
		const char *e = strchr(p, '\n');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l >= 2 && p[l - 1] == '*' && p[l - 2] == '/') {
			if (tl > l - 1 && !memcmp(topic, p, l - 1)) return true;		// "a/b/*": below a/b
		} else if (l == tl && !memcmp(topic, p, l)) return true;
		p += l + (e ? 1 : 0);
	}
	return false;
}

// -- serving the peer's GET: an OBJ at a time, while there is room --

// Node lists and bundles: exempt from a link's limit -- membership and
// keys rest on them.
static bool exempt(const fobj_t *o) {
	size_t n = strlen(o->topic);
	if (!strcmp(o->type, "fed.nodes") && n > 6 && !strcmp(o->topic + n - 6, "/nodes")) return true;
	return !strncmp(o->topic, "fed/node/", 9) && !strcmp(o->key, "keys");
}

static void serve(fsess_t *s) {
	for (int budget = 64; s->serving && budget > 0 && s->state == FS_RUNNING; budget--) {
		if (s->out_len > 1024) return;					// let it drain first
		uint32_t next = fstore_next_for(s->serve_pos, s->peer_src);	// not what it sent us
		if (!next || next > s->serve_end) {
			uint8_t m[4];
			put32(m, s->serve_end);
			send_small(s, T_END, m, 4);
			s->serving = false;
			s->end_sent = true;
			return;
		}
		s->serve_pos = next;
		uint8_t *f = frame_begin(s, 5 + FSTORE_REC_MAX);
		if (!f) { fail(s, "output full"); return; }
		int n = fstore_get(next, f + 5, FSTORE_REC_MAX);
		if (n <= 0) continue;
		fobj_t o;
		if (fobj_parse(f + 5, (uint32_t)n, 0, &o, NULL) || !fsess_wanted(s->peer_wants, o.topic)) continue;
		if (s->cfg.max_object && (uint32_t)n > s->cfg.max_object && !exempt(&o)) { s->stats.withheld++; continue; }
		f[0] = T_OBJ;
		put32(f + 1, next);
		frame_end(s, 5 + (uint32_t)n);
		s->stats.sent++;
	}
}

// -- what arrives --

static void got_obj(fsess_t *s, const uint8_t *b, uint32_t n) {
	static uint8_t have[FSTORE_REC_MAX], rec[FSTORE_REC_MAX];
	fobj_t o, ho;
	fsigs_t sg, hs, add;
	uint32_t pos;
	int hn;
	if (fstore_rec_parse(b, n, s->cfg.now, &o, &sg)) { s->stats.got_rejected++; return; }
	if (!fsess_wanted(s->cfg.wants, o.topic)) { s->stats.got_rejected++; return; }
	if (s->cfg.max_object && n > s->cfg.max_object && !exempt(&o)) { s->stats.got_rejected++; return; }
	if (s->cfg.origin_ok && !s->cfg.origin_ok(o.origin, o.topic, s->cfg.ctx)) { s->stats.got_rejected++; return; }
	// only the signatures that are new here are checked: an object we have,
	// with the signatures we have, costs a lookup
	memset(&add, 0, sizeof(add));
	hn = fstore_get_id(o.id, have, sizeof(have));
	if (hn > 0 && fstore_rec_parse(have, (uint32_t)hn, 0, &ho, &hs) == 0) {
		for (int i = 0; i < sg.n; i++) {
			bool known = false;
			for (int j = 0; j < hs.n && !known; j++)
				known = !strcmp(sg.s[i].name, hs.s[j].name) && sg.s[i].len == hs.s[j].len && !memcmp(sg.s[i].sig, hs.s[j].sig, sg.s[i].len);
			if (!known) fsig_add(&add, sg.s[i].name, sg.s[i].sig, sg.s[i].len);
		}
		if (!add.n) { s->stats.got_have++; return; }
	} else if (hn == 0 && fstore_cancelled(o.id)) { s->stats.got_have++; return; }
	else add = sg;
	if (s->cfg.accept && !s->cfg.accept(&o, &add, s->cfg.ctx)) { s->stats.got_rejected++; return; }
	if (hn > 0 && !add.n) { s->stats.got_have++; return; }
	memcpy(rec, b, o.size);
	int bl = fsig_write(&add, rec + o.size, sizeof(rec) - o.size);
	if (bl < 0) { s->stats.got_rejected++; return; }
	int r = fstore_put_from(rec, o.size + (uint32_t)bl, s->cfg.now, s->peer_src, &pos);
	if (r == FSTORE_NEW || r == FSTORE_MORE) {
		if (r == FSTORE_NEW) s->stats.got_new++; else s->stats.got_more++;
		if (s->cfg.stored) s->cfg.stored(&o, s->cfg.ctx);
	}
	else if (r == FSTORE_EXPIRED) s->stats.got_expired++;		// said in the session's log line: a clock, usually
	else if (r > 0) s->stats.got_have++;
	else fail(s, "the store refused a write");
}

static void frame(fsess_t *s, uint8_t *p, uint32_t n) {
	if (n < 1) { fail(s, "an empty frame"); return; }
	uint8_t type = p[0];
	p++; n--;
	if (s->phase == P_CONFIRM) {
		// the peer's first frame, which only the real peer could have sealed
		if (type != T_HELLO) { fail(s, "expected HELLO"); return; }
		s->phase = P_RUN;
		if (s->initiator) send_hello(s);					// R is who it should be: now we speak
	}
	switch (type) {
	case T_HELLO: {
		if (n < 8 || n - 8 >= FSESS_WANTS_MAX || s->get_sent) { fail(s, "a bad HELLO"); return; }
		uint64_t e = 0, ce; uint32_t cp;
		for (int i = 0; i < 8; i++) e |= (uint64_t)p[i] << (8 * i);
		s->peer_epoch = e;
		s->peer_src = fstore_source(s->peer_key, e);
		memcpy(s->peer_wants, p + 8, n - 8);
		s->peer_wants[n - 8] = 0;
		// a cursor into a store that started again means nothing
		s->pull_from = (fstore_cursor(s->peer_key, &ce, &cp) && ce == e) ? cp : 0;
		uint8_t g[4];
		put32(g, s->pull_from);
		send_small(s, T_GET, g, 4);
		s->get_sent = true;
		return;
	}
	case T_GET:
		if (n != 4 || s->serving || s->end_sent) { fail(s, "a bad GET"); return; }
		s->serve_pos = get32(p);
		s->serve_end = fstore_last();
		s->serving = true;
		return;
	case T_OBJ:
		if (n < 4 || !s->get_sent || s->got_end) { fail(s, "a bad OBJ"); return; }
		got_obj(s, p + 4, n - 4);
		return;
	case T_END:
		if (n != 4 || !s->get_sent || s->got_end) { fail(s, "a bad END"); return; }
		s->got_end = true;
		// the cursor moves only once what we stored is safely written
		if (fstore_sync() < 0) { fail(s, "the store could not sync"); return; }
		if (fstore_set_cursor(s->peer_key, s->peer_epoch, get32(p)) < 0) { fail(s, "could not keep the cursor"); return; }
		send_small(s, T_BYE, NULL, 0);
		s->bye_sent = true;
		return;
	case T_BYE:
		if (n != 0 || !s->end_sent) { fail(s, "a bad BYE"); return; }
		s->got_bye = true;
		return;
	default:
		fail(s, "an unknown frame");
	}
}

static void check_done(fsess_t *s) {
	if (s->state == FS_RUNNING && s->bye_sent && s->got_bye && !s->serving && !s->out_len) {
		s->state = FS_DONE;
		crypto_wipe(s->key_in, sizeof(s->key_in));
		crypto_wipe(s->key_out, sizeof(s->key_out));
	}
}

// -- the handshake, message by message --

// A bundle object that came in the handshake: checked against the pin,
// stored, and its KEMs taken.
static bool take_bundle(fsess_t *s, const uint8_t *rec, uint32_t n) {
	fbundle_t b;
	uint32_t pos;
	if (!fsess_bundle_ok(rec, n, s->peer_key, s->peer_pin, &b)) return false;
	if (fstore_put(rec, n, s->cfg.now, &pos) < 0) return false;
	return kems_from(s, &b);
}

// The bundle we hold for the peer, if it has the expected pin: its KEMs.
static bool held_bundle(fsess_t *s) {
	static uint8_t rec[FSTORE_REC_MAX];
	fbundle_t b;
	int n = fsess_bundle_get(s->peer_key, s->peer_pin, rec, sizeof(rec));
	return n > 0 && fsess_bundle_ok(rec, (uint32_t)n, s->peer_key, s->peer_pin, &b) && kems_from(s, &b);
}

// Our own bundle object, as stored by the node.
static int own_bundle(uint8_t *buf, uint32_t cap) {
	return fsess_bundle_get(fkeys_id(), fkeys_pin(), buf, cap);
}

static uint32_t kex_i_len(const fsess_t *s) { return (uint32_t)s->nkem * (ZMLKEM1024_CT_BYTES + ZMLKEM1024_EK_BYTES); }
static uint32_t kex_r_len(const fsess_t *s) { return (uint32_t)s->nkem * 2 * ZMLKEM1024_CT_BYTES; }

// I: KEYS has come. Our KEX: our bundle if asked, then for each KEM a
// ciphertext to R's key and a fresh key of our own.
static void initiator_kex(fsess_t *s, const uint8_t *keys_msg, uint32_t n) {
	static uint8_t buf[2 + FSTORE_REC_MAX];
	uint32_t bl = ((uint32_t)keys_msg[37] << 8) | keys_msg[38];
	if (bl) {
		if (!take_bundle(s, keys_msg + 39, bl)) { fail(s, "the peer's keys are not the ones its entry pins"); return; }
	} else if (!held_bundle(s)) { fail(s, "the peer sent no keys, and we hold none for it"); return; }
	(void)n;
	uint32_t p = 2, ol = 0;
	if (memcmp(keys_msg + 5, fkeys_pin(), 32)) {			// R lacks our keys
		int r = own_bundle(buf + 2, FSTORE_REC_MAX);
		if (r <= 0) { fail(s, "our own keys are not in the store"); return; }
		ol = (uint32_t)r;
	}
	buf[0] = (uint8_t)(ol >> 8); buf[1] = (uint8_t)ol;
	p += ol;
	for (int k = 0; k < s->nkem; k++) {
		uint8_t coins[64];
		if (!encaps(s->peer_ek[k], buf + p, s->ss[k])) { fail(s, "the peer's key is not a valid ML-KEM key"); return; }
		p += ZMLKEM1024_CT_BYTES;
		plat_random(coins, sizeof(coins));
		zmlkem1024_keypair(s->eph_ek[k], s->eph_dk[k], coins);
		crypto_wipe(coins, sizeof(coins));
		memcpy(buf + p, s->eph_ek[k], ZMLKEM1024_EK_BYTES);
		p += ZMLKEM1024_EK_BYTES;
	}
	out_clear(s, buf, p);
	s->phase = P_KEXR;
	s->want = kex_r_len(s);
}

// I: R's KEX. Open both ciphertexts; the keys; wait for R's HELLO.
static void initiator_keys(fsess_t *s, const uint8_t *m) {
	static uint8_t dk[ZMLKEM1024_DK_BYTES];
	fkeys_kem_dk(dk);
	for (int k = 0; k < s->nkem; k++) {
		const uint8_t *ctE = m + (uint32_t)k * 2 * ZMLKEM1024_CT_BYTES, *ctI = ctE + ZMLKEM1024_CT_BYTES;
		// a tampered ciphertext does not fail here: it gives another secret
		// (implicit rejection), and the peer's HELLO will not decrypt
		zmlkem1024_decaps(s->ss[s->nkem + k], ctE, s->eph_dk[k]);
		zmlkem1024_decaps(s->ss[2 * s->nkem + k], ctI, dk);
	}
	crypto_wipe(dk, sizeof(dk));
	crypto_wipe(s->eph_dk, sizeof(s->eph_dk));
	keys(s);
	s->phase = P_CONFIRM;
}

// R: HI has come; the id is allowed. KEYS: whether we hold I's keys, and
// ours if I does not hold them.
static void responder_keys(fsess_t *s) {
	static uint8_t buf[39 + FSTORE_REC_MAX];
	uint32_t ol = 0;
	memcpy(buf, magic, 5);
	if (held_bundle(s)) memcpy(buf + 5, s->peer_pin, 32);
	else memset(buf + 5, 0, 32);
	if (memcmp(s->in + 37, fkeys_pin(), 32)) {			// I lacks our keys
		int r = own_bundle(buf + 39, FSTORE_REC_MAX);
		if (r <= 0) { fail(s, "our own keys are not in the store"); return; }
		ol = (uint32_t)r;
	}
	buf[37] = (uint8_t)(ol >> 8); buf[38] = (uint8_t)ol;
	out_clear(s, buf, 39 + ol);
	s->phase = P_KEXI;
	s->want = 2;
}

// R: I's KEX, whole. Open ssR; seal ssE and ssI; the keys; HELLO.
static void responder_kex(fsess_t *s, const uint8_t *m, uint32_t bl) {
	static uint8_t out[2 * FSESS_KEMS * ZMLKEM1024_CT_BYTES], dk[ZMLKEM1024_DK_BYTES];
	const uint8_t *q = m + 2 + bl;
	uint32_t p = 0;
	fkeys_kem_dk(dk);
	for (int k = 0; k < s->nkem; k++) {
		const uint8_t *ctR = q + (uint32_t)k * (ZMLKEM1024_CT_BYTES + ZMLKEM1024_EK_BYTES), *ekE = ctR + ZMLKEM1024_CT_BYTES;
		zmlkem1024_decaps(s->ss[k], ctR, dk);
		if (!zmlkem1024_ek_ok(ekE) || !encaps(ekE, out + p, s->ss[s->nkem + k])) { fail(s, "a bad ephemeral key"); break; }
		p += ZMLKEM1024_CT_BYTES;
		if (!encaps(s->peer_ek[k], out + p, s->ss[2 * s->nkem + k])) { fail(s, "the peer's key is not a valid ML-KEM key"); break; }
		p += ZMLKEM1024_CT_BYTES;
	}
	crypto_wipe(dk, sizeof(dk));
	if (s->state != FS_RUNNING) return;
	out_clear(s, out, p);
	keys(s);
	s->phase = P_CONFIRM;
	send_hello(s);				// sealed to keys only the real I can have
}

// The clear messages: gather `want` bytes in s->in, then act.
static void clear_input(fsess_t *s) {
	switch (s->phase) {
	case P_HI:
		if (memcmp(s->in, magic, 5)) { fail(s, "not zfed 2"); return; }
		memcpy(s->peer_key, s->in + 5, 32);
		if (!s->cfg.allowed || !s->cfg.allowed(s->peer_key, s->cfg.ctx)) { fail(s, "not a node we talk to"); return; }
		if (!s->cfg.pin_of || !s->cfg.pin_of(s->peer_key, s->peer_pin, s->cfg.ctx)) { fail(s, "no keys pinned for that node"); return; }
		z_sha256_update(&s->thc, s->in, FSESS_HI);
		responder_keys(s);
		s->in_len = 0;
		return;
	case P_KEYS:
		if (s->in_len == 39) {
			if (memcmp(s->in, magic, 5)) { fail(s, "not zfed 2"); return; }
			uint32_t bl = ((uint32_t)s->in[37] << 8) | s->in[38];
			if (bl > FSTORE_REC_MAX) { fail(s, "a bad KEYS"); return; }
			if (bl) { s->want = 39 + bl; return; }
		}
		z_sha256_update(&s->thc, s->in, s->in_len);
		initiator_kex(s, s->in, s->in_len);
		s->in_len = 0;
		return;
	case P_KEXI:
		if (s->in_len == 2) {
			uint32_t bl = ((uint32_t)s->in[0] << 8) | s->in[1];
			if (bl > FSTORE_REC_MAX) { fail(s, "a bad KEX"); return; }
			if (bl) { s->want = 2 + bl; return; }
			if (!held_bundle(s)) { fail(s, "the peer sent no keys, and we hold none for it"); return; }
			s->want = 2 + kex_i_len(s);
			return;
		}
		{
			uint32_t bl = ((uint32_t)s->in[0] << 8) | s->in[1];
			if (s->in_len == 2 + bl && bl) {
				if (!take_bundle(s, s->in + 2, bl)) { fail(s, "the peer's keys are not the ones its entry pins"); return; }
				s->want = 2 + bl + kex_i_len(s);
				return;
			}
			z_sha256_update(&s->thc, s->in, s->in_len);
			responder_kex(s, s->in, bl);
			s->in_len = 0;
		}
		return;
	case P_KEXR:
		z_sha256_update(&s->thc, s->in, s->in_len);
		initiator_keys(s, s->in);
		s->in_len = 0;
		return;
	}
}

// -- the interface --

void fsess_init(fsess_t *s, const fsess_cfg_t *cfg, bool initiator) {
	memset(s, 0, sizeof(*s));
	s->cfg = *cfg;
	if (!s->cfg.wants) s->cfg.wants = "";
	s->initiator = initiator;
	z_sha256_init(&s->thc);
	z_sha256_update(&s->thc, "zfed handshake 2", 16);
	if (initiator) {
		uint8_t hi[FSESS_HI];
		if (!cfg->peer || !cfg->peer_pin) { fail(s, "no peer"); return; }
		memcpy(s->peer_key, cfg->peer, 32);
		memcpy(s->peer_pin, cfg->peer_pin, 32);
		memcpy(hi, magic, 5);
		memcpy(hi + 5, fkeys_id(), 32);
		if (held_bundle(s)) memcpy(hi + 37, s->peer_pin, 32);
		else memset(hi + 37, 0, 32);
		out_clear(s, hi, sizeof(hi));
		s->phase = P_KEYS;
		s->want = 39;
	} else {
		s->phase = P_HI;
		s->want = FSESS_HI;
	}
	(void)zero32;
}

void fsess_input(fsess_t *s, const uint8_t *d, uint32_t n) {
	s->timed = false;
	while (n > 0 && s->state == FS_RUNNING) {
		if (s->phase < P_CONFIRM) {
			uint32_t k = s->want - s->in_len < n ? s->want - s->in_len : n;
			if (s->want > sizeof(s->in)) { fail(s, "a handshake message too long"); return; }
			memcpy(s->in + s->in_len, d, k);
			s->in_len += k; d += k; n -= k;
			if (s->in_len == s->want) clear_input(s);
			continue;
		}
		// frames
		uint32_t k = sizeof(s->in) - s->in_len < n ? (uint32_t)sizeof(s->in) - s->in_len : n;
		memcpy(s->in + s->in_len, d, k);
		s->in_len += k; d += k; n -= k;
		while (s->in_len >= 2 && s->state == FS_RUNNING) {
			uint32_t l = ((uint32_t)s->in[0] << 8) | s->in[1];
			if (l < 16 || l > FSESS_FRAME_MAX + 16) { fail(s, "a bad frame length"); return; }
			if (s->in_len < 2 + l) break;
			uint8_t nc[24];
			nonce(s->n_in++, nc);
			if (crypto_aead_unlock(s->in + 2, s->in + 2 + l - 16, s->key_in, nc, s->in, 2, s->in + 2, l - 16)) {
				fail(s, s->phase == P_CONFIRM ? "the peer is not who its keys say" : "a frame that does not decrypt");
				return;
			}
			frame(s, s->in + 2, l - 16);
			memmove(s->in, s->in + 2 + l, s->in_len - 2 - l);
			s->in_len -= 2 + l;
			serve(s);
		}
	}
	serve(s);
	check_done(s);
}

uint32_t fsess_output(fsess_t *s, const uint8_t **p) {
	if (s->state == FS_RUNNING) serve(s);
	*p = s->out + s->out_head;
	return s->out_len;
}

void fsess_consumed(fsess_t *s, uint32_t n) {
	if (n > s->out_len) n = s->out_len;
	s->out_head += n;
	s->out_len -= n;
	if (!s->out_len) s->out_head = 0;
	if (s->state == FS_RUNNING) serve(s);
	check_done(s);
}

void fsess_poll(fsess_t *s, uint32_t now_ms) {
	if (s->state != FS_RUNNING) return;
	if (!s->start_ms) { s->start_ms = now_ms ? now_ms : 1; s->last_in_ms = s->start_ms; }
	if (!s->timed) { s->last_in_ms = now_ms; s->timed = true; }
	// SIGNED differences: a platform may pass a time read a moment BEFORE
	// the session began (fed on Zeitlos reads its clock at the top of a
	// loop pass, then may make an inbound session while handling a message).
	if (s->phase != P_RUN && (int32_t)(now_ms - s->start_ms) > FSESS_SHAKE_MS) fail(s, "the handshake took too long");
	else if ((int32_t)(now_ms - s->last_in_ms) > FSESS_IDLE_MS) fail(s, "nothing from the peer for too long");
}

void fsess_closed(fsess_t *s) {
	if (s->state == FS_RUNNING) fail(s, "the connection closed");
}

void fsess_abort(fsess_t *s, const char *why) { fail(s, why); }
