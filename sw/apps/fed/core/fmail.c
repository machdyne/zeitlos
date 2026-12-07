/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Letters between nodes, sealed. fmail.h; docs/fed.md, "Mail". The
 * known-answer test is tests/gen_mail_kat.py, which does all of it again
 * in Python (kyber-py).
 */
#include <string.h>
#include "fmail.h"
#include "../../../common/zsha256.h"
#include "../../../common/zplat.h"
#include "../../../ext/monocypher/monocypher.h"

static void mail_key(uint8_t key[32], const uint8_t *ss, uint32_t sslen, const uint8_t id[32],
		const uint8_t *head, uint32_t hlen) {
	static const uint8_t salt[] = "zfed mail 2";
	static const uint8_t label[] = "zfed mail key";
	uint8_t prk[32], tail[65];
	fkeys_hmac(prk, salt, sizeof(salt) - 1, ss, sslen, NULL, 0);
	memcpy(tail, id, 32);
	z_sha256(tail + 32, head, hlen);
	tail[64] = 1;
	fkeys_hmac(key, prk, 32, label, sizeof(label) - 1, tail, 65);
	crypto_wipe(prk, sizeof(prk));
}

int fmail_seal(uint8_t *out, uint32_t cap, const uint8_t *letter, uint32_t len, const fbundle_t *to) {
	uint8_t ss[FMAIL_KEMS][32], key[32], m[32];
	uint32_t p = 5;
	int n = 0;
	memcpy(out, FMAIL_MAGIC, 4);
	for (int i = 0; i < to->n; i++) {
		const falg_t *a = falg_find(to->k[i].name);
		if (!a || a->kind != FALG_KEM) continue;
		uint32_t nl = (uint32_t)strlen(to->k[i].name);
		if (n == FMAIL_KEMS || p + 1 + nl + a->sig + 40 > cap || !zmlkem1024_ek_ok(to->k[i].key)) goto bad;
		out[p++] = (uint8_t)nl;
		memcpy(out + p, to->k[i].name, nl);
		p += nl;
		plat_random(m, sizeof(m));
		if (!zmlkem1024_encaps(out + p, ss[n], to->k[i].key, m)) goto bad;
		p += a->sig;
		n++;
	}
	if (!n || (uint64_t)p + 40 + len > cap) goto bad;
	out[4] = (uint8_t)n;
	mail_key(key, ss[0], 32u * (uint32_t)n, to->id, out, p);
	plat_random(out + p, 24);
	crypto_aead_lock(out + p + 24, out + p + 24 + len, key, out + p, out, p, letter, len);
	crypto_wipe(key, sizeof(key)); crypto_wipe(ss, sizeof(ss)); crypto_wipe(m, sizeof(m));
	return (int)(p + 40 + len);
bad:
	crypto_wipe(ss, sizeof(ss)); crypto_wipe(m, sizeof(m));
	return -1;
}

int fmail_open(uint8_t *out, uint32_t cap, const uint8_t *sealed, uint32_t len) {
	static uint8_t dk[ZMLKEM1024_DK_BYTES];
	uint8_t ss[FMAIL_KEMS][32], key[32];
	uint32_t p = 5;
	int n;
	if (len < 5 + 40 || memcmp(sealed, FMAIL_MAGIC, 4) || (n = sealed[4]) < 1 || n > FMAIL_KEMS) return -1;
	fkeys_kem_dk(dk);
	for (int i = 0; i < n; i++) {
		uint32_t nl = p < len ? sealed[p] : 0;
		const falg_t *a;
		if (p + 1 + nl > len || !(a = falg_findn(sealed + p + 1, nl)) || a->kind != FALG_KEM || p + 1 + nl + a->sig > len) goto bad;
		{
			char name[FSIG_NAME_MAX + 1];
			memcpy(name, sealed + p + 1, nl);
			name[nl] = 0;
			if (!fkeys_has(name)) goto bad;			// not sealed to a key of ours
		}
		p += 1 + nl;
		zmlkem1024_decaps(ss[i], sealed + p, dk);	// a wrong ciphertext: another secret, and the tag fails
		p += a->sig;
	}
	if ((uint64_t)p + 40 > len || len - p - 40 > cap) goto bad;
	uint32_t body = len - p - 40;
	mail_key(key, ss[0], 32u * (uint32_t)n, fkeys_id(), sealed, p);
	int r = crypto_aead_unlock(out, sealed + p + 24 + body, key, sealed + p, sealed, p, sealed + p + 24, body);
	crypto_wipe(key, sizeof(key)); crypto_wipe(ss, sizeof(ss)); crypto_wipe(dk, sizeof(dk));
	if (r) { crypto_wipe(out, body); return -1; }
	return (int)body;
bad:
	crypto_wipe(ss, sizeof(ss)); crypto_wipe(dk, sizeof(dk));
	return -1;
}
