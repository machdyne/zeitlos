/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * zfed objects. docs/fed.md, "Objects"; the layout in fobj.h.
 *
 * An object is checked as the bytes it is, never re-encoded: a node
 * stores and forwards exactly what it received. So the parser is strict
 * about every byte -- each header line is the one field allowed at that
 * point, in the one form allowed -- because anything it tolerated, some
 * other implementation would read differently, and a signature over
 * bytes two parsers disagree on is how forgeries get in.
 */
#include <stdio.h>
#include <string.h>
#include "fobj.h"
#include "../../../common/zsha256.h"
#include "../../../common/zjson.h"

// -- field rules, shared by parse and make --

static bool name_char(uint8_t c, bool slash) {
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || (slash && c == '/');
}

// 1..max bytes of a-z 0-9 . _ - (and / with `slash`); with `slash`, no
// empty segment: not first, not last, never two in a row.
static bool name_ok(const uint8_t *s, uint32_t n, uint32_t max, bool slash) {
	if (n < 1 || n > max) return false;
	for (uint32_t i = 0; i < n; i++) {
		if (!name_char(s[i], slash)) return false;
		if (s[i] == '/' && (i == 0 || i == n - 1 || s[i - 1] == '/')) return false;
	}
	return true;
}

// Decimal, no sign, no leading zero, at most 2^53.
static bool dec_ok(const uint8_t *s, uint32_t n, uint64_t *v) {
	*v = 0;
	if (n < 1 || n > 16 || (n > 1 && s[0] == '0')) return false;
	for (uint32_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9') return false;
		*v = *v * 10 + (uint64_t)(s[i] - '0');
	}
	return *v <= FOBJ_INT_MAX;
}

// Exactly 2n lowercase hex digits.
static bool hex_ok(const uint8_t *s, uint32_t len, uint8_t *out, uint32_t n) {
	if (len != 2 * n) return false;
	for (uint32_t i = 0; i < 2 * n; i++) {
		uint8_t c = s[i], d;
		if (c >= '0' && c <= '9') d = (uint8_t)(c - '0');
		else if (c >= 'a' && c <= 'f') d = (uint8_t)(c - 'a' + 10);
		else return false;
		if (i & 1) out[i / 2] |= d; else out[i / 2] = (uint8_t)(d << 4);
	}
	return true;
}

// -- parse --

typedef struct { const uint8_t *b; uint32_t n, pos, where; } cur_t;

// The next header line must be "name: value", the value 1+ bytes of
// printable ASCII with no spaces. -error if not.
static int field(cur_t *c, const char *name, const uint8_t **val, uint32_t *vlen) {
	uint32_t nl = c->pos, nlen = (uint32_t)strlen(name);
	c->where = c->pos;
	while (nl < c->n && c->b[nl] != '\n') {
		if (nl >= FOBJ_HEADER_MAX) return -FOBJ_E_HEADER;
		nl++;
	}
	if (nl >= c->n) return c->n >= FOBJ_HEADER_MAX ? -FOBJ_E_HEADER : -FOBJ_E_SHORT;
	if (nl - c->pos < nlen + 2 || memcmp(c->b + c->pos, name, nlen) || c->b[c->pos + nlen] != ':')
		return -FOBJ_E_FIELD;
	if (c->b[c->pos + nlen + 1] != ' ') return -FOBJ_E_SPACE;
	*val = c->b + c->pos + nlen + 2;
	*vlen = nl - (c->pos + nlen + 2);
	if (*vlen == 0) return -FOBJ_E_LINE;
	for (uint32_t i = 0; i < *vlen; i++)
		if ((*val)[i] < 0x21 || (*val)[i] > 0x7e) { c->where = (uint32_t)(*val - c->b) + i; return (*val)[i] == ' ' ? -FOBJ_E_SPACE : -FOBJ_E_LINE; }
	c->pos = nl + 1;
	return 0;
}

static bool is(const uint8_t *v, uint32_t n, const char *s) {
	return n == strlen(s) && !memcmp(v, s, n);
}

int fobj_parse(const uint8_t *b, uint32_t n, uint64_t now, fobj_t *o, uint32_t *where) {
	cur_t c = { b, n, 0, 0 };
	const uint8_t *v;
	uint32_t vl;
	uint64_t x;
	int r;
	memset(o, 0, sizeof(*o));
#define FAIL(e) do { if (where) *where = c.where; return -(e); } while (0)
#define FIELD(name) do { if ((r = field(&c, (name), &v, &vl)) < 0) { if (where) *where = c.where; return r; } } while (0)

	if (n < 6 || memcmp(b, FOBJ_MAGIC "\n", 6)) FAIL(FOBJ_E_MAGIC);
	c.pos = 6;

	FIELD("topic");
	if (!name_ok(v, vl, FOBJ_TOPIC_MAX, true)) FAIL(FOBJ_E_TOPIC);
	memcpy(o->topic, v, vl);
	FIELD("type");
	if (!name_ok(v, vl, FOBJ_TYPE_MAX, false)) FAIL(FOBJ_E_TYPE);
	memcpy(o->type, v, vl);
	FIELD("format");
	if (is(v, vl, "json")) o->format = FOBJ_JSON;
	else if (is(v, vl, "text")) o->format = FOBJ_TEXT;
	else if (is(v, vl, "bytes")) o->format = FOBJ_BYTES;
	else FAIL(FOBJ_E_FORMAT);
	FIELD("kind");
	if (is(v, vl, "log")) o->kind = FOBJ_LOG;
	else if (is(v, vl, "state")) o->kind = FOBJ_STATE;
	else FAIL(FOBJ_E_KIND);
	FIELD("origin");
	if (!hex_ok(v, vl, o->origin, 32)) FAIL(FOBJ_E_ORIGIN);
	FIELD("time");
	if (!dec_ok(v, vl, &o->time)) FAIL(FOBJ_E_NUMBER);
	if (now && o->time > now + FOBJ_FUTURE) FAIL(FOBJ_E_FUTURE);
	FIELD("seq");
	if (!dec_ok(v, vl, &o->seq)) FAIL(FOBJ_E_NUMBER);
	if (o->seq == 0) FAIL(FOBJ_E_SEQ);
	if (c.pos + 6 <= n && !memcmp(b + c.pos, "radio:", 6)) {
		FIELD("radio");
		if (!is(v, vl, "yes")) FAIL(FOBJ_E_RADIO);
		o->radio = true;
	}
	if (o->kind == FOBJ_STATE) {
		FIELD("key");
		if (!name_ok(v, vl, FOBJ_KEY_MAX, true)) FAIL(FOBJ_E_KEY);
		memcpy(o->key, v, vl);
	}
	FIELD("len");
	if (!dec_ok(v, vl, &x)) FAIL(FOBJ_E_NUMBER);
	if (x > FOBJ_PAYLOAD_MAX) FAIL(FOBJ_E_LEN);
	o->len = (uint32_t)x;

	// the blank line
	c.where = c.pos;
	if (c.pos >= n) FAIL(FOBJ_E_SHORT);
	if (b[c.pos] != '\n') FAIL(FOBJ_E_FIELD);			// a field after len: unknown, or out of order
	c.pos++;
	if (c.pos > FOBJ_HEADER_MAX) FAIL(FOBJ_E_HEADER);

	// the payload: the object's last bytes
	uint32_t hdr = c.pos;
	if ((uint64_t)hdr + o->len > n) { c.where = n; FAIL(FOBJ_E_SHORT); }
	o->payload = b + hdr;
	o->size = hdr + o->len;

	if ((o->format == FOBJ_JSON || o->format == FOBJ_TEXT) && !zjson_utf8((const char *)o->payload, o->len)) {
		c.where = hdr;
		FAIL(FOBJ_E_PAYLOAD);
	}

	z_sha256(o->id, b, hdr + o->len);
	if (where) *where = 0;
	return 0;
#undef FAIL
#undef FIELD
}

// -- make --

int fobj_make(fobj_t *o, const uint8_t *payload, uint8_t *out, uint32_t cap) {
	static const char *fmts[] = { "", "json", "text", "bytes" };
	static const char *kinds[] = { "", "log", "state" };
	char origin[65];
	int h;

	if (!name_ok((const uint8_t *)o->topic, (uint32_t)strlen(o->topic), FOBJ_TOPIC_MAX, true)) return -FOBJ_E_TOPIC;
	if (!name_ok((const uint8_t *)o->type, (uint32_t)strlen(o->type), FOBJ_TYPE_MAX, false)) return -FOBJ_E_TYPE;
	if (o->format < FOBJ_JSON || o->format > FOBJ_BYTES) return -FOBJ_E_FORMAT;
	if (o->kind != FOBJ_LOG && o->kind != FOBJ_STATE) return -FOBJ_E_KIND;
	if (o->time > FOBJ_INT_MAX || o->seq > FOBJ_INT_MAX) return -FOBJ_E_NUMBER;
	if (o->seq == 0) return -FOBJ_E_SEQ;
	if (o->kind == FOBJ_STATE && !name_ok((const uint8_t *)o->key, (uint32_t)strlen(o->key), FOBJ_KEY_MAX, true)) return -FOBJ_E_KEY;
	if (o->kind == FOBJ_LOG && o->key[0]) return -FOBJ_E_KEY;
	if (o->len > FOBJ_PAYLOAD_MAX) return -FOBJ_E_LEN;
	if ((o->format == FOBJ_JSON || o->format == FOBJ_TEXT) && !zjson_utf8((const char *)payload, o->len)) return -FOBJ_E_PAYLOAD;

	char tm[21], sq[21];
	fobj_hex(o->origin, 32, origin);
	fobj_u64_dec(tm, o->time);			// by hand: never 64 bits through printf (fobj.h)
	fobj_u64_dec(sq, o->seq);
	h = snprintf((char *)out, cap, FOBJ_MAGIC "\ntopic: %s\ntype: %s\nformat: %s\nkind: %s\norigin: %s\n"
		"time: %s\nseq: %s\n%s%s%s%slen: %u\n\n", o->topic, o->type, fmts[o->format], kinds[o->kind],
		origin, tm, sq, o->radio ? "radio: yes\n" : "",
		o->kind == FOBJ_STATE ? "key: " : "", o->kind == FOBJ_STATE ? o->key : "",
		o->kind == FOBJ_STATE ? "\n" : "", (unsigned)o->len);
	if (h < 0 || h > FOBJ_HEADER_MAX) return -FOBJ_E_HEADER;
	if ((uint64_t)h + o->len > cap) return -FOBJ_E_SHORT;
	memcpy(out + h, payload, o->len);
	z_sha256(o->id, out, (uint32_t)h + o->len);
	o->payload = out + h;
	o->size = (uint32_t)h + o->len;
	return (int)o->size;
}

// -- names --

void fobj_hex(const uint8_t *b, uint32_t n, char *out) {
	static const char d[] = "0123456789abcdef";
	for (uint32_t i = 0; i < n; i++) { out[2*i] = d[b[i] >> 4]; out[2*i+1] = d[b[i] & 15]; }
	out[2 * n] = 0;
}

void fobj_short_id(const uint8_t id[32], char out[17]) {
	fobj_hex(id, 8, out);
}

const char *fobj_strerror(int err) {
	static const char *names[] = { "ok", "not a zfed object (magic)", "bad header line", "missing, unknown or misordered field",
		"bad topic", "bad type", "bad format", "bad kind", "bad origin", "bad number", "time too far ahead",
		"seq is 0", "bad key", "payload too long", "header too long", "truncated",
		"payload is not UTF-8", "stray space", "bad radio field" };
	if (err < 0) err = -err;
	return err < (int)(sizeof(names) / sizeof(names[0])) ? names[err] : "?";
}

// -- 64-bit numbers as text (fobj.h) --

int fobj_u64_dec(char out[21], uint64_t v) {
	char t[21];
	int n = 0, k = 0;
	do { t[n++] = (char)('0' + (int)(v % 10u)); v /= 10u; } while (v);
	while (n) out[k++] = t[--n];
	out[k] = 0;
	return k;
}

void fobj_u64_hex(char out[17], uint64_t v) {
	static const char hx[] = "0123456789abcdef";
	for (int i = 15; i >= 0; i--) { out[i] = hx[v & 15u]; v >>= 4; }
	out[16] = 0;
}

bool fobj_hex_u64(const char *s, uint64_t *v) {
	uint64_t r = 0;
	for (int i = 0; i < 16; i++) {
		char c = s[i];
		int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (d < 0) return false;
		r = (r << 4) | (uint64_t)d;
	}
	*v = r;
	return true;
}

bool fobj_dec_u64(const char *s, uint64_t *v) {
	uint64_t r = 0;
	int n = 0;
	for (; s[n] >= '0' && s[n] <= '9'; n++) {
		if (n == 20 || r > (UINT64_MAX - (uint64_t)(s[n] - '0')) / 10u) return false;
		r = r * 10u + (uint64_t)(s[n] - '0');
	}
	if (!n) return false;
	*v = r;
	return true;
}
