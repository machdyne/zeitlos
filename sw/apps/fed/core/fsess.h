#ifndef FSESS_H
#define FSESS_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A zfed session: the handshake, encrypted frames, and both sides
 * pulling from each other over one connection. docs/fed.md, "Sessions".
 * Portable C99, no malloc: the caller owns an fsess_t (~80 KB) and moves
 * bytes --
 *
 *   fsess_input()     bytes that arrived
 *   fsess_output()    bytes to send (then fsess_consumed())
 *   fsess_poll()      the time: handshake and idle limits
 *
 * It works on the store (fstore.h) the process has open, and this
 * node's keys (fkeys.h).
 */
#include <stdint.h>
#include <stdbool.h>
#include "fobj.h"
#include "fsig.h"
#include "fstore.h"
#include "fkeys.h"
#include "../../../common/zmlkem1024.h"
#include "../../../common/zsha256.h"

#define FSESS_HI          (5 + 32 + 32)			// 69
#define FSESS_KEMS        2						// KEMs combined in one session, at most
#define FSESS_FRAME_MAX   32768					// a frame's plaintext, at most
#define FSESS_WIRE_MAX    (2 + FSESS_FRAME_MAX + 16)
#define FSESS_WANTS_MAX   1024
#define FSESS_SHAKE_MS    30000					// to finish the handshake
#define FSESS_IDLE_MS     60000					// nothing arriving, after it

typedef struct {
	// Initiator: the peer's id and the pin of the keys to expect.
	// Responder: NULL -- `allowed` and `pin_of` decide.
	const uint8_t *peer;
	const uint8_t *peer_pin;
	// Responder: may this id connect? Asked from the first 69 bytes,
	// before any cryptography.
	bool (*allowed)(const uint8_t id[32], void *ctx);
	// Responder: the pin a list (or a peer: line) gives this id. False:
	// none -- no session.
	bool (*pin_of)(const uint8_t id[32], uint8_t pin[32], void *ctx);
	// May an object from this origin, on this topic, be stored?
	bool (*origin_ok)(const uint8_t origin[32], const char *topic, void *ctx);
	// Asked of each object that passed every check above, with the
	// signatures that came with it and are new here: drop those that do
	// not check (fsig.h); false refuses the object (policy, a cancel).
	// NULL: every object taken, its signatures unchecked.
	bool (*accept)(const fobj_t *o, fsigs_t *sigs, void *ctx);
	// Told of each object this session stored, new or with more
	// signatures (a node list arriving changes who is a member). May be NULL.
	void (*stored)(const fobj_t *o, void *ctx);
	const char *wants;					// the patterns we want, '\n'-separated: "net/*\nfed/*"
	uint32_t now;						// Unix time, for objects' time check; 0 if unknown
	void *ctx;
	// This link's limit: objects larger are not sent over it, and refused
	// from it -- node lists and bundles excepted, which members need
	// whatever their size. 0: none.
	uint32_t max_object;
} fsess_cfg_t;

enum { FS_RUNNING = 0, FS_DONE, FS_FAILED };

typedef struct {
	uint32_t got_new, got_more, got_have, got_rejected, sent;
	uint32_t withheld;					// not sent: larger than this link takes
	uint32_t got_expired;				// already past retention on arrival: not stored
} fsess_stats_t;

typedef struct {
	fsess_cfg_t cfg;
	bool initiator;
	int state;							// FS_*
	int phase;							// inside the handshake / the exchange
	char error[80];

	uint8_t peer_key[32];				// the peer's node id, once known
	uint8_t peer_pin[32];				// the pin its keys must have
	uint8_t th[32];
	z_sha256_ctx thc;					// the transcript, as it goes
	uint8_t key_out[32], key_in[32];
	uint64_t n_out, n_in;

	// the handshake's KEMs: names, the peer's static keys, ours ephemeral
	int nkem;
	char kem[FSESS_KEMS][FSIG_NAME_MAX + 1];
	uint8_t peer_ek[FSESS_KEMS][ZMLKEM1024_EK_BYTES];
	uint8_t eph_dk[FSESS_KEMS][ZMLKEM1024_DK_BYTES];
	uint8_t eph_ek[FSESS_KEMS][ZMLKEM1024_EK_BYTES];
	uint8_t ss[3 * FSESS_KEMS][32];		// ssR..., ssE..., ssI...
	uint32_t want;						// bytes of the clear message still to come

	// the exchange
	uint64_t peer_epoch;
	uint64_t peer_src;					// what the peer delivers is marked with it (fstore_source())
	char peer_wants[FSESS_WANTS_MAX];
	uint32_t pull_from;
	bool hello_sent, get_sent, got_end, bye_sent, got_bye;
	bool serving;
	uint32_t serve_pos, serve_end;
	bool end_sent;

	uint32_t last_in_ms, start_ms;
	bool timed;

	fsess_stats_t stats;

	uint8_t in[FSESS_WIRE_MAX];
	uint32_t in_len;
	uint8_t out[FSESS_WIRE_MAX + 512];
	uint32_t out_head, out_len;
} fsess_t;

// Starts a session. Initiator: cfg->peer and cfg->peer_pin say whom.
void fsess_init(fsess_t *s, const fsess_cfg_t *cfg, bool initiator);

void fsess_input(fsess_t *s, const uint8_t *d, uint32_t n);
uint32_t fsess_output(fsess_t *s, const uint8_t **p);
void fsess_consumed(fsess_t *s, uint32_t n);
void fsess_poll(fsess_t *s, uint32_t now_ms);

// The connection closed (by the peer, or broke). A session not yet
// finished has failed.
void fsess_closed(fsess_t *s);
// It never got going: the connection could not be made. Why, in words.
void fsess_abort(fsess_t *s, const char *why);

// Does `topic` match one of the '\n'-separated patterns? A pattern is a
// topic, or a path ending "/*" for everything below it.
bool fsess_wanted(const char *patterns, const char *topic);

// -- bundles: shared with the node --

// The topic a node's bundle object is on: "fed/node/<short id>".
void fsess_bundle_topic(const uint8_t id[32], char out[26]);

// The bundle object this store holds for id, if its keys have `pin`:
// the record's length into buf[cap], else 0.
int fsess_bundle_get(const uint8_t id[32], const uint8_t pin[32], uint8_t *buf, uint32_t cap);

// Is this record id's bundle object, with keys that have `pin`? Fills b
// (pointing into rec) when it is.
bool fsess_bundle_ok(const uint8_t *rec, uint32_t n, const uint8_t id[32], const uint8_t pin[32], fbundle_t *b);

#endif
