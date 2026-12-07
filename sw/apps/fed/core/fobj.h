#ifndef FOBJ_H
#define FOBJ_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * zfed objects: make, parse, name. docs/fed.md, "Objects". Portable C99;
 * no malloc.
 *
 *   ZFED2\n
 *   topic: <topic>\n
 *   type: <type>\n
 *   format: json | text | bytes\n
 *   kind: log | state\n
 *   origin: <64 lowercase hex: the origin's node id>\n
 *   time: <decimal>\n
 *   seq: <decimal>\n
 *   radio: yes\n                    (optional: the poster asked for radio)
 *   key: <key>\n                    (state objects only)
 *   len: <decimal>\n
 *   \n
 *   <len bytes of payload>
 *
 * The object ends with its payload, and its id is SHA-256 of all of it.
 * Signatures travel beside it, in a signature block (fsig.h).
 */
#include <stdint.h>
#include <stdbool.h>

#define FOBJ_MAGIC        "ZFED2"
#define FOBJ_HEADER_MAX   1024			// the magic through the blank line
#define FOBJ_PAYLOAD_MAX  16384
#define FOBJ_MAX          (FOBJ_HEADER_MAX + FOBJ_PAYLOAD_MAX)
#define FOBJ_TOPIC_MAX    96
#define FOBJ_TYPE_MAX     64
#define FOBJ_KEY_MAX      64
#define FOBJ_INT_MAX      9007199254740992ULL		// 2^53
#define FOBJ_FUTURE       86400			// seconds ahead of our clock allowed

enum { FOBJ_JSON = 1, FOBJ_TEXT, FOBJ_BYTES };
enum { FOBJ_LOG = 1, FOBJ_STATE };

typedef struct {
	char topic[FOBJ_TOPIC_MAX + 1];
	char type[FOBJ_TYPE_MAX + 1];
	char key[FOBJ_KEY_MAX + 1];		// state objects; "" for log
	uint8_t format, kind;			// FOBJ_JSON .., FOBJ_LOG ..
	bool radio;						// "radio: yes"
	uint8_t origin[32];				// the origin's node id
	uint64_t time, seq;
	uint32_t len;
	const uint8_t *payload;			// parse: into the caller's buffer
	uint8_t id[32];
	uint32_t size;					// the whole object
} fobj_t;

enum {
	FOBJ_OK = 0,
	FOBJ_E_MAGIC, FOBJ_E_LINE, FOBJ_E_FIELD, FOBJ_E_TOPIC, FOBJ_E_TYPE, FOBJ_E_FORMAT,
	FOBJ_E_KIND, FOBJ_E_ORIGIN, FOBJ_E_NUMBER, FOBJ_E_FUTURE, FOBJ_E_SEQ, FOBJ_E_KEY,
	FOBJ_E_LEN, FOBJ_E_HEADER, FOBJ_E_SHORT, FOBJ_E_PAYLOAD, FOBJ_E_SPACE, FOBJ_E_RADIO,
};

// Parses and checks every rule. `now`: this node's clock, 0 if it has
// none. On success o->size is the object's length: the buffer may hold
// more after it (a signature block).
int fobj_parse(const uint8_t *buf, uint32_t n, uint64_t now, fobj_t *o, uint32_t *where);

// Makes an object from o's fields (o->origin included) and `payload`
// (o->len bytes) into out[cap]. Fills o->id and o->size. Returns the
// size, or -(error) if a field breaks a rule or it does not fit.
int fobj_make(fobj_t *o, const uint8_t *payload, uint8_t *out, uint32_t cap);

const char *fobj_strerror(int err);
void fobj_hex(const uint8_t *b, uint32_t n, char *out);			// lowercase, NUL-terminated
void fobj_short_id(const uint8_t id[32], char out[17]);		// a node's short id: its id's first 16 hex digits

// 64-bit numbers as text, by hand. printf and scanf are never asked to
// do it: not every C library a Zeitlos program may be built with passes
// 64-bit arguments the same way, and a board built with such a one
// wrote garbled cursors (docs/fed.md, "Building it").
int fobj_u64_dec(char out[21], uint64_t v);			// digits, NUL; its length
void fobj_u64_hex(char out[17], uint64_t v);		// exactly 16 lowercase hex, NUL
bool fobj_hex_u64(const char *s, uint64_t *v);		// exactly 16 hex digits
bool fobj_dec_u64(const char *s, uint64_t *v);		// 1-20 digits, then anything not a digit

#endif
