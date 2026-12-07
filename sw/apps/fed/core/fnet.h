#ifndef FNET_H
#define FNET_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * zfed node lists: a network's whitelist. docs/fed.md, "Networks".
 *
 * A node list is a state object on <network>/nodes, type fed.nodes, key
 * "list", its origin the network's publisher key, signed by it; its
 * payload strict JSON (sw/common/zjson.h):
 *
 *   {"network": "timeless",
 *    "nodes": [{"id": "<64 hex>", "keys": "<64 hex: the pin of its keys>",
 *               "name": "machdyne", "sysop": "phil", "addr": "bbs.machdyne.com:9070"}, ...],
 *    "moderators": [{"id": "<64 hex>", "topics": ["timeless/forum/general"]}],
 *    "profile": {"max_object": 16384, "require_sig": ["ml-dsa-65"], "kem": ["ml-kem-1024"],
 *                "radio": "off"}}
 *
 * "id" and "keys" are required; "name", "sysop" and "addr" are optional;
 * other fields are ignored (a later version may add some -- none can
 * change who is a member). Anything wrong -- a duplicate id or pin, a
 * bad name or address, more than FNET_MAX_NODES, the wrong network --
 * and the WHOLE list is refused: guessing what a broken list meant would
 * let nodes disagree about who is in.
 */
#include <stdint.h>
#include <stdbool.h>

#define FNET_MAX_NODES 200
#define FNET_NAME_MAX  32
#define FNET_SYSOP_MAX 64
#define FNET_ADDR_MAX  100
#define FNET_MODS      16
#define FNET_MOD_PATS  200			// a moderator's patterns, joined
#define FNET_ALGS      4			// names in require_sig, and in kem

enum { FNET_RADIO_OFF = 0, FNET_RADIO_ED25519, FNET_RADIO_ANY };

// What membership needs, kept in memory: ids, pins, and the addresses
// to check inbound connections against. Names and sysops stay in the store.
typedef struct {
	char network[FNET_NAME_MAX + 1];
	int n;
	uint8_t id[FNET_MAX_NODES][32];
	uint8_t pin[FNET_MAX_NODES][32];
	char addr[FNET_MAX_NODES][FNET_ADDR_MAX + 1];	// "" if none
	// the profile (docs/fed.md, "Profiles"): the largest object on its
	// topics (0: no limit but the protocol's); the signatures it requires
	// (any one of these names; none: nothing required); the KEMs every
	// node must have; whether radio posts are taken
	uint32_t max_object;
	int nreq, nkem;
	char require_sig[FNET_ALGS][32];
	char kem[FNET_ALGS][32];
	uint8_t radio;									// FNET_RADIO_*
	// moderators (docs/fed.md, "Moderation"): who may cancel others'
	// objects, on which topics -- patterns '\n'-separated, as sessions have them
	int nmods;
	uint8_t mod_id[FNET_MODS][32];
	char mod_pats[FNET_MODS][FNET_MOD_PATS];
} fnet_list_t;

// A network name: 1-32 bytes of a-z 0-9 -, a topic's first segment.
bool fnet_name_ok(const char *name);

// Parses a list's payload for `network`. 0, or -1 with a message.
int fnet_parse(const char *network, const uint8_t *json, uint32_t len, fnet_list_t *out, char *err, int errlen);

// Is id on the list? Its address and pin, if asked.
bool fnet_has(const fnet_list_t *l, const uint8_t id[32], const char **addr, const uint8_t **pin);
// The id a list's JSON gives the node called `name`. (Lists keep ids,
// not names; this reads the stored list again -- for a letter addressed
// by name, which is rare.)
bool fnet_find_name(const uint8_t *json, uint32_t len, const char *name, uint8_t id[32]);
// Does the profile require a signature, and is `name` one it takes?
bool fnet_sig_ok(const fnet_list_t *l, const char *name);
// Is `key` a moderator of `topic` in this list?
// Shared working space, for callers that never parse at the same moment
// (fnode loading a list; fadmin checking one): the parser's tokens, and a
// list to parse into. Each is large; one of each in the image, not three.
void *fnet_tokens(int *cap);
fnet_list_t *fnet_scratch(void);

bool fnet_moderates(const fnet_list_t *l, const uint8_t id[32], const char *topic);

// "host:port": the host 1+ bytes of A-Z a-z 0-9 . -, the port 1-65535.
bool fnet_addr_ok(const char *addr);

#endif
