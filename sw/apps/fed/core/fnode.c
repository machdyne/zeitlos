/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A zfed node, portable. docs/fed.md; the interface in fnode.h.
 *
 * Who is who: a node is its id, and a network's list binds each id to
 * the pin of its keys (its bundle). A bundle is a state object the node
 * publishes itself, on fed/node/<short id>; it is taken only when its
 * hash is the pin a list gives. A list is taken only when signed by the
 * publisher key this node's fed.cfg trusts for that network.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "fnode.h"
#include "fstore.h"
#include "fobj.h"
#include "fsig.h"
#include "fkeys.h"
#include "fnet.h"
#include "fmail.h"
#include "fradio.h"
#include "fadmin.h"
#include "../../../common/zsha256.h"
#include "../../../common/zjson.h"
#include "../../../common/zplat.h"
#include "../../../ext/monocypher/monocypher.h"

static fcfg_t g_cfg;
static char g_dir[160];
static unsigned g_flags;
// Shared, since no two of their users run at once: a stored record read
// back (a list, a cancel's target, an object to sign again), a bundle,
// and a letter sealed or opened.
static uint8_t g_rec[FSTORE_REC_MAX];
static uint8_t g_bun[FKEYS_BUNDLE_MAX + FOBJ_HEADER_MAX];
static uint8_t g_mletter[FOBJ_PAYLOAD_MAX];
static uint32_t g_now_ms;
static uint32_t g_expire_ms;
static uint64_t g_radio_src;			// fradio_source(): what came over the air

const fcfg_t *fnode_cfg(void) { return &g_cfg; }
const uint8_t *fnode_id(void) { return fkeys_id(); }

// -- configuration --

static bool unhex(const char *s, uint8_t *out, uint32_t n) {
	for (uint32_t i = 0; i < 2 * n; i++) {
		char c = s[i];
		int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (d < 0) return false;
		if (i & 1) out[i / 2] |= (uint8_t)d; else out[i / 2] = (uint8_t)(d << 4);
	}
	return true;
}

// 64 lowercase hex digits, then the end or a space.
static bool hexid(const char *s, uint8_t out[32]) {
	return strlen(s) >= 64 && unhex(s, out, 32) && (s[64] == 0 || s[64] == ' ' || s[64] == '\t');
}

static bool hex32(const char *s, uint8_t out[32]) { return strlen(s) == 64 && unhex(s, out, 32); }

// "90d", "12h", "30m", "45s" (a bare number is days)
static bool duration(const char *s, uint32_t *secs) {
	char *e;
	unsigned long v = strtoul(s, &e, 10);
	if (e == s) return false;
	unsigned long mul = 86400;
	if (*e == 'h') mul = 3600; else if (*e == 'm') mul = 60; else if (*e == 's') mul = 1;
	else if (*e && *e != 'd') return false;
	*secs = (uint32_t)(v * mul);
	return true;
}

static char *trim(char *s) {
	while (*s == ' ' || *s == '\t') s++;
	size_t n = strlen(s);
	while (n && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r')) s[--n] = 0;
	return s;
}


bool fnode_config(const char *text, fcfg_t *c, char *err, int errlen) {
	static char buf[8192];
	int lineno = 0;
	memset(c, 0, sizeof(*c));
	c->poll_s = 15 * 60;
	c->retain_default = 90 * 86400;
	snprintf(buf, sizeof(buf), "%s", text);
	for (char *line = buf, *next; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next) *next++ = 0;
		lineno++;
		char *h = strchr(line, '#');
		if (h) *h = 0;
		char *s = trim(line);
		if (!*s) continue;
		char *colon = strchr(s, ':');
		if (!colon) { snprintf(err, (size_t)errlen, "line %d: no ':'", lineno); return false; }
		*colon = 0;
		char *k = trim(s), *v = trim(colon + 1);
		if (!strcmp(k, "name")) snprintf(c->name, sizeof(c->name), "%s", v);
		else if (!strcmp(k, "listen")) c->listen = (uint16_t)atoi(v);
		else if (!strcmp(k, "poll_minutes")) c->poll_s = (uint32_t)atoi(v) * 60;
		else if (!strcmp(k, "poll_seconds")) c->poll_s = (uint32_t)atoi(v);			// for tests
		else if (!strcmp(k, "network")) {
			// network: <name> <algorithm>:<publisher key, hex>
			char *sp = strchr(v, ' '), *kc;
			const falg_t *a;
			if (c->nnetworks >= FNODE_NETWORKS) { snprintf(err, (size_t)errlen, "line %d: too many networks", lineno); return false; }
			if (!sp) { snprintf(err, (size_t)errlen, "line %d: network: <name> <algorithm>:<publisher key>", lineno); return false; }
			*sp = 0;
			char *pk = trim(sp + 1);
			if (!fnet_name_ok(v)) { snprintf(err, (size_t)errlen, "line %d: a network name is 1-32 bytes of a-z 0-9 -", lineno); return false; }
			if (!(kc = strchr(pk, ':'))) { snprintf(err, (size_t)errlen, "line %d: network: <name> <algorithm>:<publisher key>", lineno); return false; }
			*kc = 0;
			// lists are signed with SLH-DSA alone: hash-based, the most conservative there is
			if (!(a = falg_find(pk)) || strcmp(pk, "slh-dsa-sha2-128s")) {
				snprintf(err, (size_t)errlen, "line %d: '%s': not a publisher key algorithm this fed knows (slh-dsa-sha2-128s)", lineno, pk);
				return false;
			}
			if (!hex32(kc + 1, c->networks[c->nnetworks].publisher)) { snprintf(err, (size_t)errlen, "line %d: the key is 64 hex digits", lineno); return false; }
			// one network, one name: topics are named by it
			for (int j = 0; j < c->nnetworks; j++)
				if (!strcmp(c->networks[j].name, v)) { snprintf(err, (size_t)errlen, "line %d: network %s is here already", lineno, v); return false; }
			snprintf(c->networks[c->nnetworks].name, sizeof(c->networks[0].name), "%s", v);
			snprintf(c->networks[c->nnetworks].alg, sizeof(c->networks[0].alg), "%s", pk);
			c->nnetworks++;
		}
		else if (!strcmp(k, "radio")) {
			// radio: port=300 channel=1 max=2048 pace=2000
			c->radio = true;
			c->radio_port = 300; c->radio_channel = 0; c->radio_max = 2048; c->radio_pace_ms = 2000;
			for (char *w = strtok(v, " \t"); w; w = strtok(NULL, " \t")) {
				char *eq = strchr(w, '=');
				long n = eq ? atol(eq + 1) : -1;
				if (!eq) { snprintf(err, (size_t)errlen, "line %d: radio: key=value words", lineno); return false; }
				*eq = 0;
				if (!strcmp(w, "port") && n >= 256 && n <= 65535) c->radio_port = (uint32_t)n;
				else if (!strcmp(w, "channel") && n >= 0 && n <= 7) c->radio_channel = (uint8_t)n;
				else if (!strcmp(w, "max") && n >= 512 && n <= FRADIO_MAX) c->radio_max = (uint32_t)n;
				else if (!strcmp(w, "pace") && n >= 1 && n <= 600000) c->radio_pace_ms = (uint32_t)n;
				else { snprintf(err, (size_t)errlen, "line %d: radio: port=256-65535 channel=0-7 max=512-%d pace=ms", lineno, FRADIO_MAX); return false; }
			}
		}
		else if (!strcmp(k, "member") || !strcmp(k, "block")) {
			uint8_t id[32];
			if (!hexid(v, id)) { snprintf(err, (size_t)errlen, "line %d: not a node id (64 hex digits)", lineno); return false; }
			if (!strcmp(k, "member")) {
				if (c->nmembers >= FNODE_MEMBERS) { snprintf(err, (size_t)errlen, "line %d: too many members", lineno); return false; }
				memcpy(c->members[c->nmembers++], id, 32);
			} else {
				if (c->nblocked >= FNODE_BLOCKED) { snprintf(err, (size_t)errlen, "line %d: too many blocks", lineno); return false; }
				memcpy(c->blocked[c->nblocked++], id, 32);
			}
		}
		else if (!strcmp(k, "peer")) {
			// peer: zfed2:<id>:<pin> [host:port] [max=N]
			if (c->npeers >= FNODE_PEERS) { snprintf(err, (size_t)errlen, "line %d: too many peers", lineno); return false; }
			fpeer_t *p = &c->peers[c->npeers];
			memset(p, 0, sizeof(*p));
			if (!fkeys_line_parse(v, p->id, p->pin)) { snprintf(err, (size_t)errlen, "line %d: not a key line (zfed2:<id>:<pin>, from `fed key`)", lineno); return false; }
			c->npeers++;
			for (char *w = strtok(v + FKEYS_LINE, " \t"); w; w = strtok(NULL, " \t")) {
				if (!strncmp(w, "max=", 4)) {
					// this link's limit: objects larger are not sent over it
					long m = atol(w + 4);
					if (m < 512 || m > FSTORE_REC_MAX) { snprintf(err, (size_t)errlen, "line %d: max= is 512-%d bytes", lineno, FSTORE_REC_MAX); return false; }
					p->max_object = (uint32_t)m;
				} else {
					char *pc = strrchr(w, ':');
					if (!pc || pc == w) { snprintf(err, (size_t)errlen, "line %d: '%s': not host:port or max=N", lineno, w); return false; }
					*pc = 0;
					snprintf(p->host, sizeof(p->host), "%s", w);
					p->port = (uint16_t)atoi(pc + 1);
					if (!p->port) { snprintf(err, (size_t)errlen, "line %d: no port", lineno); return false; }
				}
			}
		} else if (!strcmp(k, "subscribe")) {
			size_t o = strlen(c->wants);
			for (char *w = strtok(v, ";"); w; w = strtok(NULL, ";")) {
				char *t = trim(w);
				if (!*t) continue;
				if (o + strlen(t) + 2 >= sizeof(c->wants)) { snprintf(err, (size_t)errlen, "line %d: too many patterns", lineno); return false; }
				o += (size_t)snprintf(c->wants + o, sizeof(c->wants) - o, "%s%s", o ? "\n" : "", t);
			}
		} else if (!strcmp(k, "retain")) {
			for (char *w = strtok(v, ";"); w; w = strtok(NULL, ";")) {
				char *t = trim(w), *eq = strchr(t, '=');
				uint32_t secs;
				if (!eq) {
					if (!duration(t, &secs)) { snprintf(err, (size_t)errlen, "line %d: not a duration", lineno); return false; }
					c->retain_default = secs;
				} else {
					*eq = 0;
					if (c->nretain >= FNODE_RETAIN || !duration(eq + 1, &secs)) { snprintf(err, (size_t)errlen, "line %d: bad retain", lineno); return false; }
					snprintf(c->retain[c->nretain].pat, sizeof(c->retain[0].pat), "%s", trim(t));
					c->retain[c->nretain++].secs = secs;
				}
			}
		} else { snprintf(err, (size_t)errlen, "line %d: unknown key '%s'", lineno, k); return false; }
	}
	return true;
}

static uint32_t retain_for(const char *topic) {
	for (int i = 0; i < g_cfg.nretain; i++)
		if (fsess_wanted(g_cfg.retain[i].pat, topic)) return g_cfg.retain[i].secs;
	return g_cfg.retain_default;
}

// -- who --

static bool in_list(const void *l, int n, const uint8_t k[32]) {
	for (int i = 0; i < n; i++) if (!memcmp((const uint8_t *)l + 32 * i, k, 32)) return true;
	return false;
}

static int peer_of(const uint8_t id[32]) {
	for (int i = 0; i < g_cfg.npeers; i++) if (!memcmp(g_cfg.peers[i].id, id, 32)) return i;
	return -1;
}

static bool is_me(const uint8_t id[32]) { return !memcmp(id, fkeys_id(), 32); }

// -- networks: each one's current list --

static fnet_list_t g_list[FNODE_NETWORKS];
static bool g_haslist[FNODE_NETWORKS];
static char g_ip[FNODE_NETWORKS][FNET_MAX_NODES][48];	// resolved addresses; "" if none
static bool (*g_resolve)(const char *host, char *ip, int cap);

void fnode_set_resolver(bool (*resolve)(const char *host, char *ip, int cap)) { g_resolve = resolve; }

static bool member_of(int n, const uint8_t id[32]) {
	return g_haslist[n] && fnet_has(&g_list[n], id, NULL, NULL);
}

static bool in_a_network(const uint8_t id[32]) {
	for (int n = 0; n < g_cfg.nnetworks; n++) if (member_of(n, id)) return true;
	return false;
}

// Configured by the sysop, or on a current list -- and not blocked.
static bool known(const uint8_t id[32]) {
	if (in_list(g_cfg.blocked, g_cfg.nblocked, id)) return false;
	return peer_of(id) >= 0 || in_list(g_cfg.members, g_cfg.nmembers, id) || in_a_network(id);
}

static void list_topic(int n, char *out, int cap) { snprintf(out, (size_t)cap, "%.32s/nodes", g_cfg.networks[n].name); }

// Network n's list from the store -- its slot is the trusted key's --
// refused whole if anything in it is wrong, the previous one kept.
static int load_list(int n) {
	char topic[FOBJ_TOPIC_MAX + 1], err[120], line[240];
	fnet_list_t *fresh_p = fnet_scratch();		// shared: fnet.h
#define fresh (*fresh_p)
	fobj_t o;
	fsigs_t sg;
	list_topic(n, topic, sizeof(topic));
	int r = fstore_state_get(topic, g_cfg.networks[n].publisher, "list", g_rec, sizeof(g_rec));
	if (r <= 0) return 0;
	if (fstore_rec_parse(g_rec, (uint32_t)r, 0, &o, &sg) || strcmp(o.type, "fed.nodes") || o.format != FOBJ_JSON) {
		snprintf(line, sizeof(line), "fed: %s: the current list is not a fed.nodes JSON object -- ignored", g_cfg.networks[n].name);
		plat_log(line);
		return 0;
	}
	if (fnet_parse(g_cfg.networks[n].name, o.payload, o.len, &fresh, err, sizeof(err))) {
		snprintf(line, sizeof(line), "fed: %s: a list refused (%s); the previous one stands", g_cfg.networks[n].name, err);
		plat_log(line);
		return 0;
	}
	g_list[n] = fresh;
	g_haslist[n] = true;
	for (int i = 0; i < g_list[n].n; i++) {
		g_ip[n][i][0] = 0;
		if (!g_list[n].addr[i][0] || !g_resolve) continue;
		char host[FNET_ADDR_MAX + 1];
		snprintf(host, sizeof(host), "%s", g_list[n].addr[i]);
		*strrchr(host, ':') = 0;
		if (!g_resolve(host, g_ip[n][i], sizeof(g_ip[n][i]))) {
			g_ip[n][i][0] = 0;
			// said only where it matters: the address is checked on
			// connections this node TAKES
			if (g_cfg.listen && !is_me(g_list[n].id[i])) {
				snprintf(line, sizeof(line), "fed: %s: cannot resolve %s -- that node's address is not checked",
					g_cfg.networks[n].name, host);
				plat_log(line);
			}
		}
	}
	snprintf(line, sizeof(line), "fed: %s: a list of %d nodes", g_cfg.networks[n].name, g_list[n].n);
	plat_log(line);
	return 1;
}
#undef fresh

int fnode_reload_lists(void) {
	int k = 0;
	for (int n = 0; n < g_cfg.nnetworks; n++) k += load_list(n);
	return k;
}

// Which configured network a topic belongs to (its first segment), or -1.
static int network_of(const char *topic) {
	for (int n = 0; n < g_cfg.nnetworks; n++) {
		size_t l = strlen(g_cfg.networks[n].name);
		if (!strncmp(topic, g_cfg.networks[n].name, l) && (topic[l] == '/' || !topic[l])) return n;
	}
	return -1;
}

// Is this a network's list topic? Its network, or -1.
static int list_net(const char *topic) {
	int n = network_of(topic);
	char t[FOBJ_TOPIC_MAX + 1];
	if (n < 0) return -1;
	list_topic(n, t, sizeof(t));
	return strcmp(topic, t) ? -1 : n;
}

static bool is_bundle_obj(const fobj_t *o) {
	return !strncmp(o->topic, "fed/node/", 9) && o->kind == FOBJ_STATE && !strcmp(o->key, "keys");
}

// The pin of a node's keys: what the lists give it -- or, for a node no
// list names, its peer: line. False if none, or if two lists disagree.
static bool pin_of(const uint8_t id[32], uint8_t pin[32]) {
	bool have = false;
	if (is_me(id)) { memcpy(pin, fkeys_pin(), 32); return true; }
	for (int n = 0; n < g_cfg.nnetworks; n++) {
		const uint8_t *p;
		if (!g_haslist[n] || !fnet_has(&g_list[n], id, NULL, &p)) continue;
		if (have && memcmp(pin, p, 32)) {
			char sid[17], line[160];
			fobj_short_id(id, sid);
			snprintf(line, sizeof(line), "fed: two lists pin different keys for %s -- refused until they agree", sid);
			plat_log(line);
			return false;
		}
		memcpy(pin, p, 32);
		have = true;
	}
	if (!have) {
		int i = peer_of(id);
		if (i >= 0) { memcpy(pin, g_cfg.peers[i].pin, 32); have = true; }
	}
	return have;
}

// A node's bundle, from the store, if it has the pin it should.
static bool bundle_of(const uint8_t id[32], fbundle_t *b) {
	uint8_t pin[32];
	fobj_t o;
	fsigs_t sg;
	int n;
	if (!pin_of(id, pin) || (n = fsess_bundle_get(id, pin, g_bun, sizeof(g_bun))) <= 0) return false;
	return !fstore_rec_parse(g_bun, (uint32_t)n, 0, &o, &sg) && !fbundle_parse(o.payload, o.len, b);
}

bool fnode_origin_ok(const uint8_t origin[32], const char *topic) {
	if (in_list(g_cfg.blocked, g_cfg.nblocked, origin)) return false;
	// a node's bundle -- its keys -- from that node and no other (and its
	// pin decides, in accept())
	if (!strncmp(topic, "fed/node/", 9)) {
		char sid[17];
		fobj_short_id(origin, sid);
		if (strcmp(topic + 9, sid)) return false;
	}
	int n = network_of(topic);
	if (n >= 0) {
		if (list_net(topic) == n) return !memcmp(origin, g_cfg.networks[n].publisher, 32);	// its list: under the trusted key
		// its other topics: its members (and whom the sysop configured)
		return is_me(origin) || member_of(n, origin) || peer_of(origin) >= 0 ||
			in_list(g_cfg.members, g_cfg.nmembers, origin);
	}
	return is_me(origin) || known(origin);
}

// The address check: where a list gives a member an address it
// resolved, the connection must come from it.
bool fnode_connect_ok(const uint8_t id[32], const char *addr) {
	if (!known(id)) return false;
	bool listed = false, match = false;
	for (int n = 0; n < g_cfg.nnetworks; n++) {
		if (!g_haslist[n]) continue;
		for (int i = 0; i < g_list[n].n; i++) {
			if (memcmp(g_list[n].id[i], id, 32) || !g_ip[n][i][0]) continue;
			listed = true;
			if (addr && !strcmp(g_ip[n][i], addr)) match = true;
		}
	}
	return !listed || match;
}

// -- rate limits: per address and per key, doubling on each failure --

typedef struct { uint32_t id; uint8_t fails; uint32_t until_ms; } limit_t;
static limit_t g_lim[FNODE_LIMITS];

static uint32_t hash(const void *d, uint32_t n) {
	uint32_t h = 2166136261u;
	for (uint32_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)d)[i]) * 16777619u;
	return h ? h : 1;
}

static limit_t *lim_find(uint32_t id, bool make) {
	limit_t *oldest = &g_lim[0];
	for (int i = 0; i < FNODE_LIMITS; i++) {
		if (g_lim[i].id == id) return &g_lim[i];
		if ((int32_t)(g_lim[i].until_ms - oldest->until_ms) < 0) oldest = &g_lim[i];
	}
	if (!make) return NULL;
	memset(oldest, 0, sizeof(*oldest));
	oldest->id = id;
	return oldest;
}

static bool lim_ok(uint32_t id) {
	limit_t *l = lim_find(id, false);
	return !l || (int32_t)(g_now_ms - l->until_ms) >= 0;
}

static void lim_fail(uint32_t id) {
	limit_t *l = lim_find(id, true);
	if (l->fails < 10) l->fails++;
	uint32_t s = 1u << l->fails;
	if (s > 600) s = 600;
	l->until_ms = g_now_ms + s * 1000;
}

static void lim_clear(uint32_t id) {
	limit_t *l = lim_find(id, false);
	if (l) memset(l, 0, sizeof(*l));
}

bool fnode_admit(const char *addr, uint32_t now_ms) {
	g_now_ms = now_ms;
	return lim_ok(hash(addr, (uint32_t)strlen(addr)));
}


// -- cancels (docs/fed.md, "Moderation") --
//
// A cancel -- fed.cancel on <network>/cancel: {"id": ..., "topic": ...} --
// always signed, is honoured when it comes from its target's origin, or
// from a moderator the network's list names for the target's topic --
// judged by the TARGET's own topic, never by what the cancel says. The
// cancel's topic must still agree, or it is ignored. A target held
// already is marked cancelled; one that has not arrived is refused when
// it does: the cancel is remembered, a ring of FNODE_CANCELS.

#define FNODE_CANCELS 256
static struct { bool used; uint8_t id[32], by[32], th[8]; } g_cx[FNODE_CANCELS];
static int g_cx_next;

// The largest object a network takes on this topic; 0: no limit but the
// protocol's. Lists and bundles are exempt.
static uint32_t net_max(const fobj_t *o) {
	int n = network_of(o->topic);
	if (n < 0 || !g_haslist[n] || !g_list[n].max_object || list_net(o->topic) >= 0) return 0;
	return g_list[n].max_object;
}

static bool may_cancel(const uint8_t by[32], const uint8_t origin[32], const char *topic) {
	if (!memcmp(by, origin, 32)) return true;
	int n = network_of(topic);
	return n >= 0 && g_haslist[n] && fnet_moderates(&g_list[n], by, topic);
}

static void topic_hash(const char *t, uint8_t h[8]) {
	uint8_t d[32];
	z_sha256(d, (const uint8_t *)t, (uint32_t)strlen(t));
	memcpy(h, d, 8);
}

static void cancel_arrived(const fobj_t *o) {
	static zjson_tok_t t[16];
	char ct[FOBJ_TOPIC_MAX + 1], idh[70], topic[FOBJ_TOPIC_MAX + 2], line[200];
	uint8_t id[32];
	if (strcmp(o->type, "fed.cancel") || o->format != FOBJ_JSON) return;
	int n = network_of(o->topic);
	if (n < 0) return;
	snprintf(ct, sizeof(ct), "%.32s/cancel", g_cfg.networks[n].name);
	if (strcmp(o->topic, ct)) return;
	const char *js = (const char *)o->payload;
	int k, tp;
	if (zjson_parse(js, o->len, t, 16, NULL) < 1 || t[0].type != ZJ_OBJECT ||
			(k = zjson_get(js, t, 0, "id")) < 0 || !zjson_str(js, &t[k], idh, sizeof(idh)) || !hex32(idh, id) ||
			(tp = zjson_get(js, t, 0, "topic")) < 0 || !zjson_str(js, &t[tp], topic, sizeof(topic)) || strlen(topic) > FOBJ_TOPIC_MAX)
		return;
	// held: cancelled now, if it may be
	int r = fstore_get_id(id, g_rec, sizeof(g_rec));
	fobj_t tg;
	if (r > 0 && !fobj_parse(g_rec, (uint32_t)r, 0, &tg, NULL)) {
		if (!strcmp(tg.topic, topic) && may_cancel(o->origin, tg.origin, tg.topic) && fstore_cancel(id) == 1) {
			char by[17];
			fobj_short_id(o->origin, by);
			snprintf(line, sizeof(line), "fed: %.16s on %s cancelled by %s", idh, tg.topic, by);
			plat_log(line);
			fstore_sync();
		}
		return;
	}
	// not here yet: remembered, to be refused when it comes
	g_cx[g_cx_next].used = true;
	memcpy(g_cx[g_cx_next].id, id, 32);
	memcpy(g_cx[g_cx_next].by, o->origin, 32);
	topic_hash(topic, g_cx[g_cx_next].th);
	g_cx_next = (g_cx_next + 1) % FNODE_CANCELS;
}

static bool cancelled_before(const fobj_t *o) {
	for (int i = 0; i < FNODE_CANCELS; i++) {
		if (!g_cx[i].used || memcmp(g_cx[i].id, o->id, 32)) continue;
		uint8_t th[8];
		topic_hash(o->topic, th);
		if (!memcmp(th, g_cx[i].th, 8) && may_cancel(g_cx[i].by, o->origin, o->topic)) {
			char line[160], idh[65];
			fobj_hex(o->id, 32, idh);
			snprintf(line, sizeof(line), "fed: %.16s on %s refused: cancelled before it came", idh, o->topic);
			plat_log(line);
			return true;
		}
	}
	return false;
}

// -- accepting an object: its signatures checked, the policies applied --

enum { VIA_SESSION = 0, VIA_RADIO, VIA_LOCAL };

static char g_why[160];				// why accept() refused, for PUB's ERR
#define REFUSE(...) do { snprintf(g_why, sizeof(g_why), __VA_ARGS__); return false; } while (0)

static bool has_sig(const fsigs_t *sg, const char *name) {
	for (int i = 0; i < sg->n; i++) if (!strcmp(sg->s[i].name, name)) return true;
	return false;
}

// Signatures this build can check, and did: at least one?
static bool any_checked(const fsigs_t *sg) {
	for (int i = 0; i < sg->n; i++) if (falg_find(sg->s[i].name)) return true;
	return false;
}

static bool accept(const fobj_t *o, fsigs_t *sg, int via) {
	int n = network_of(o->topic), ln = list_net(o->topic);
	uint32_t mx = net_max(o);
	g_why[0] = 0;
	if (mx && o->size > mx) REFUSE("%u bytes: larger than this network takes (%u)", (unsigned)o->size, (unsigned)mx);
	// a list: signed by the publisher key this node trusts, or nothing
	if (ln >= 0) {
		fsigs_t keep;
		memset(&keep, 0, sizeof(keep));
		if (strcmp(o->type, "fed.nodes") || strcmp(o->key, "list") || o->format != FOBJ_JSON) REFUSE("not a node list");
		for (int i = 0; i < sg->n; i++)
			if (!strcmp(sg->s[i].name, g_cfg.networks[ln].alg) &&
					fsig_check(sg->s[i].name, g_cfg.networks[ln].publisher, 32, o->origin, o->id, sg->s[i].sig, sg->s[i].len))
				fsig_add(&keep, sg->s[i].name, sg->s[i].sig, sg->s[i].len);
		*sg = keep;
		if (!keep.n) REFUSE("a list not signed by %s's publisher key", g_cfg.networks[ln].name);
		return true;
	}
	// a bundle: its pin is its authentication
	if (is_bundle_obj(o)) {
		fbundle_t b;
		uint8_t pin[32];
		sg->n = 0;
		if (o->format != FOBJ_BYTES || fbundle_parse(o->payload, o->len, &b) || memcmp(b.id, o->origin, 32)) REFUSE("not a bundle");
		if (!pin_of(o->origin, pin) || memcmp(pin, b.pin, 32)) REFUSE("keys no list pins");
		return true;
	}
	// anything else: each signature checked against the origin's keys
	{
		fsigs_t keep;
		fbundle_t b;
		bool have_b = false, tried = false;
		memset(&keep, 0, sizeof(keep));
		for (int i = 0; i < sg->n; i++) {
			const falg_t *a = falg_find(sg->s[i].name);
			uint16_t pkl;
			const uint8_t *pk;
			if (!a) { fsig_add(&keep, sg->s[i].name, sg->s[i].sig, sg->s[i].len); continue; }	// unknown here: passed on
			if (a->kind != FALG_SIG) continue;
			if (!tried) { have_b = bundle_of(o->origin, &b); tried = true; }
			// its keys not here yet: refused for now -- taken again once
			// they come (a bundle arriving clears the cursors)
			if (!have_b) REFUSE("its origin's keys have not arrived");
			if ((pk = fbundle_key(&b, sg->s[i].name, &pkl)) &&
					fsig_check(sg->s[i].name, pk, pkl, o->origin, o->id, sg->s[i].sig, sg->s[i].len)) {
				fsig_add(&keep, sg->s[i].name, sg->s[i].sig, sg->s[i].len);
				continue;
			}
			char sid[17], line[200];
			fobj_short_id(o->origin, sid);
			snprintf(line, sizeof(line), "fed: a %s signature on %s's object that does not check -- dropped", sg->s[i].name, sid);
			plat_log(line);
		}
		*sg = keep;
	}
	// already here: only its signatures were new, and they are checked
	if (fstore_have(o->id)) return true;
	if (!strcmp(o->type, "fed.cancel") && !any_checked(sg)) REFUSE("a cancel must be signed");
	if (cancelled_before(o)) REFUSE("cancelled");
	if (n >= 0 && g_haslist[n]) {
		const fnet_list_t *l = &g_list[n];
		if (l->nreq) {
			bool ok = false;
			for (int i = 0; i < sg->n && !ok; i++) ok = fnet_sig_ok(l, sg->s[i].name) && falg_find(sg->s[i].name);
			if (!ok) REFUSE("%s requires a signature (%s%s%s)", l->network, l->require_sig[0], l->nreq > 1 ? ", " : "",
				l->nreq > 1 ? l->require_sig[1] : "");
		}
		if (o->radio || via == VIA_RADIO) {
			if (l->radio == FNET_RADIO_OFF) REFUSE("%s takes no radio posts", l->network);
			if (l->radio == FNET_RADIO_ED25519 && !has_sig(sg, "ed25519")) REFUSE("%s takes radio posts signed with Ed25519 only", l->network);
		}
	} else if (via == VIA_RADIO) REFUSE("radio posts only for a network with a list");
	if (via == VIA_RADIO && !o->radio) REFUSE("not a radio post");
	return true;
}

// -- membership and keys changing --
//
// What was refused while membership or keys were otherwise -- objects
// whose origin was not yet a member, or whose keys had not arrived --
// would be lost for good: the cursor moved past them. So a new list, or
// a new bundle, clears every cursor, and the next sessions ask from the
// start; what is already here costs an id lookup. A session it arrived
// in records its cursor at its END, after that: so its peer's is
// cleared again when it ends (g_member_gen).
static uint32_t g_member_gen;

static void changed(const char *what) {
	char line[160];
	g_member_gen++;
	fstore_clear_cursors();
	snprintf(line, sizeof(line), "fed: %s -- every peer asked again from the start, for what was refused before it", what);
	plat_log(line);
}

static void arrived(const fobj_t *o) {
	int n = list_net(o->topic);
	if (n >= 0) { load_list(n); if (g_haslist[n]) changed("a new node list"); }
	else if (is_bundle_obj(o) && !is_me(o->origin)) changed("a node's keys");
	cancel_arrived(o);
}

static bool cb_origin(const uint8_t origin[32], const char *topic, void *ctx) { (void)ctx; return fnode_origin_ok(origin, topic); }
static bool cb_accept(const fobj_t *o, fsigs_t *sg, void *ctx) { (void)ctx; return accept(o, sg, VIA_SESSION); }
static bool cb_accept_radio(const fobj_t *o, fsigs_t *sg, void *ctx) { (void)ctx; return accept(o, sg, VIA_RADIO); }
static void cb_stored(const fobj_t *o, void *ctx) { (void)ctx; arrived(o); }

// -- sessions --

typedef struct {
	fsess_t s;
	bool used, initiator;
	int peer;
	char addr[64];
	uint8_t pin[32];
	uint32_t gen;					// g_member_gen when it began
} slot_t;
static slot_t g_slot[FNODE_SESSIONS];

static bool cb_allowed(const uint8_t id[32], void *ctx) {
	slot_t *sl = ctx;
	if (!fnode_connect_ok(id, sl->addr) || !lim_ok(hash(id, 32))) return false;
	int p = peer_of(id);
	if (p >= 0) sl->s.cfg.max_object = g_cfg.peers[p].max_object;	// its link's limit, when it dials us too
	return true;
}

static bool cb_pin(const uint8_t id[32], uint8_t pin[32], void *ctx) { (void)ctx; return pin_of(id, pin); }

fsess_t *fnode_session(bool initiator, int peer, const char *addr, uint32_t now_ms) {
	g_now_ms = now_ms;
	for (int i = 0; i < FNODE_SESSIONS; i++) {
		slot_t *sl = &g_slot[i];
		if (sl->used) continue;
		// one outbound at a time (two client sockets in the whole system)
		if (initiator) for (int j = 0; j < FNODE_SESSIONS; j++) if (g_slot[j].used && g_slot[j].initiator) return NULL;
		if (initiator && !pin_of(g_cfg.peers[peer].id, sl->pin)) return NULL;
		sl->used = true;
		sl->initiator = initiator;
		sl->peer = peer;
		sl->gen = g_member_gen;
		snprintf(sl->addr, sizeof(sl->addr), "%s", addr ? addr : "");
		fsess_cfg_t c;
		memset(&c, 0, sizeof(c));
		c.peer = initiator ? g_cfg.peers[peer].id : NULL;
		c.peer_pin = initiator ? sl->pin : NULL;
		c.allowed = cb_allowed;
		c.pin_of = cb_pin;
		c.origin_ok = cb_origin;
		c.accept = cb_accept;
		c.stored = cb_stored;
		c.wants = g_cfg.wants;
		c.now = plat_now();
		c.ctx = sl;
		c.max_object = initiator ? g_cfg.peers[peer].max_object : 0;		// a responder learns it in cb_allowed
		fsess_init(&sl->s, &c, initiator);
		fsess_poll(&sl->s, now_ms);
		return &sl->s;
	}
	return NULL;
}

void fnode_session_end(fsess_t *s, uint32_t now_ms) {
	slot_t *sl = (slot_t *)s;			// s is a slot's first member
	char line[320], sid[17] = "-";
	g_now_ms = now_ms;
	if (!sl->used) return;
	fsess_closed(s);
	static const uint8_t none[32];
	bool known_peer = memcmp(s->peer_key, none, 32) != 0;
	if (known_peer) fobj_short_id(s->peer_key, sid);
	// the membership changed while it ran: its END recorded a cursor past
	// what it refused before -- cleared again, so the next session asks anew
	if (sl->gen != g_member_gen && s->state == FS_DONE) fstore_set_cursor(s->peer_key, 0, 0);
	bool ok = s->state == FS_DONE;
	if (sl->initiator) {
		fpeer_t *p = &g_cfg.peers[sl->peer];
		if (ok) { p->backoff_s = 0; p->due_ms = now_ms + g_cfg.poll_s * 1000; }
		else {
			p->backoff_s = p->backoff_s ? p->backoff_s * 2 : 30;
			// at most ten minutes, as the other side's limit
			if (p->backoff_s > 600) p->backoff_s = 600;
			p->due_ms = now_ms + p->backoff_s * 1000;
		}
		if (!p->due_ms) p->due_ms = 1;
	} else {
		uint32_t a = hash(sl->addr, (uint32_t)strlen(sl->addr)), k = hash(s->peer_key, 32);
		if (ok) { lim_clear(a); lim_clear(k); }
		else { lim_fail(a); if (s->phase >= 1) lim_fail(k); }
	}
	snprintf(line, sizeof(line), "fed: session %s %s: %s -- %u new, %u more signed, %u had, %u refused, %u sent%s%s",
		sl->initiator ? "to" : "from", sid, ok ? "done" : s->error,
		(unsigned)s->stats.got_new, (unsigned)s->stats.got_more, (unsigned)s->stats.got_have,
		(unsigned)s->stats.got_rejected, (unsigned)s->stats.sent,
		s->stats.withheld ? ", some withheld: larger than this link takes" : "",
		s->stats.got_expired ? "; some arrived already expired -- is the sending node's clock right?" : "");
	plat_log(line);
	sl->used = false;
}

int fnode_due(uint32_t now_ms) {
	g_now_ms = now_ms;
	for (int j = 0; j < FNODE_SESSIONS; j++) if (g_slot[j].used && g_slot[j].initiator) return -1;
	for (int i = 0; i < g_cfg.npeers; i++) {
		fpeer_t *p = &g_cfg.peers[i];
		if (!p->host[0]) continue;
		if (!p->due_ms || (int32_t)(now_ms - p->due_ms) >= 0) return i;
	}
	return -1;
}

// -- publishing --

static uint64_t next_seq(void) {
	char p[200], b[32];
	uint64_t v = 0;
	snprintf(p, sizeof(p), "%s/seq.txt", g_dir);
	int h = plat_open(p, PLAT_READ);
	// by hand, never 64 bits through printf or scanf (fobj.h)
	if (h >= 0) { int n = plat_read(h, b, sizeof(b) - 1); plat_close(h); if (n > 0) { b[n] = 0; if (!fobj_dec_u64(b, &v)) v = 0; } }
	v++;
	h = plat_open(p, PLAT_CREATE);
	if (h >= 0) { int n = fobj_u64_dec(b, v); b[n++] = '\n'; plat_write(h, b, n); plat_sync(h); plat_close(h); }
	return v;
}


// The publisher key, from <dir>/publisher.key (its 48-byte seed, in hex):
// for network n's list, if this node holds it.
static bool publisher_key(int n, uint8_t sk[64]) {
	char p[200], hx[100];
	uint8_t seed[48], pk[32];
	snprintf(p, sizeof(p), "%s/publisher.key", g_dir);
	int h = plat_open(p, PLAT_READ);
	if (h < 0) return false;
	int r = plat_read(h, hx, sizeof(hx) - 1);
	plat_close(h);
	if (r < 96 || !unhex(hx, seed, 48)) return false;
	crypto_wipe(hx, sizeof(hx));
	fkeys_publisher(seed, pk, sk);
	crypto_wipe(seed, sizeof(seed));
	if (!strcmp(g_cfg.networks[n].alg, "slh-dsa-sha2-128s") && !memcmp(pk, g_cfg.networks[n].publisher, 32)) return true;
	crypto_wipe(sk, 64);
	return false;
}

// Makes an object of this node's (or, for a network's list, its
// publisher key's), signs it as asked, checks it as members will, stores it.
static int publish(const char *topic, const char *type, const char *format, const char *kind, const char *key,
	const uint8_t *payload, uint32_t len, const char *sig, bool radio, char *reply, int cap) {
	static uint8_t sigbuf[FSIG_BLOCK_MAX];
	fobj_t o;
	fsigs_t sg;
	uint32_t pos;
	int ln = list_net(topic);
	memset(&o, 0, sizeof(o));
	memset(&sg, 0, sizeof(sg));
	// refused, never cut short: a truncated topic is a DIFFERENT topic
	if (strlen(topic) > FOBJ_TOPIC_MAX || strlen(type) > FOBJ_TYPE_MAX || strlen(key) > FOBJ_KEY_MAX)
		return snprintf(reply, (size_t)cap, "ERR a field is too long\n");
	memcpy(o.origin, ln >= 0 ? g_cfg.networks[ln].publisher : fkeys_id(), 32);
	if (ln < 0 && !fnode_origin_ok(o.origin, topic))
		return snprintf(reply, (size_t)cap, "ERR this node may not publish on %s\n", topic);
	if (sig && !strcmp(sig, "none")) sig = NULL;
	if (radio && sig && strcmp(sig, "ed25519"))
		return snprintf(reply, (size_t)cap, "ERR a radio post is unsigned, or signed with ed25519\n");
	if (sig && ln < 0 && !fkeys_has(sig))
		return snprintf(reply, (size_t)cap, "ERR this node cannot sign with %s\n", sig);
	if (!sig && ln < 0 && !strcmp(type, "fed.cancel")) sig = "ml-dsa-65";	// a cancel is always signed
	snprintf(o.topic, sizeof(o.topic), "%s", topic);
	snprintf(o.type, sizeof(o.type), "%s", type);
	o.format = !strcmp(format, "json") ? FOBJ_JSON : !strcmp(format, "text") ? FOBJ_TEXT : !strcmp(format, "bytes") ? FOBJ_BYTES : 0;
	o.kind = !strcmp(kind, "log") ? FOBJ_LOG : !strcmp(kind, "state") ? FOBJ_STATE : 0;
	o.radio = radio;
	if (strcmp(key, "-")) snprintf(o.key, sizeof(o.key), "%s", key);
	o.time = plat_now();
	// A state object must be NEWER than the current one for the same
	// topic, origin and key -- or it is refused as older. Two changes in
	// one second would tie: so the current one's time plus one, when the
	// clock has not moved past it.
	if (o.kind == FOBJ_STATE) {
		fobj_t cur;
		int r = fstore_state_get(o.topic, o.origin, o.key, g_rec, sizeof(g_rec));
		if (r > 0 && !fobj_parse(g_rec, (uint32_t)r, 0, &cur, NULL) && cur.time >= o.time) o.time = cur.time + 1;
	}
	o.seq = next_seq();
	o.len = len;
	int n = fobj_make(&o, payload, g_rec, sizeof(g_rec));
	if (n < 0) return snprintf(reply, (size_t)cap, "ERR %s\n", fobj_strerror(n));
	// the signature
	if (ln >= 0) {
		uint8_t sk[64];
		if (!publisher_key(ln, sk))
			return snprintf(reply, (size_t)cap, "ERR this node does not hold %s's publisher key (publisher.key)\n", g_cfg.networks[ln].name);
		bool ok = fkeys_publisher_sign(sk, o.origin, o.id, sigbuf);
		crypto_wipe(sk, sizeof(sk));
		if (!ok) return snprintf(reply, (size_t)cap, "ERR the list could not be signed\n");
		fsig_add(&sg, g_cfg.networks[ln].alg, sigbuf, 7856);
	} else if (sig) {
		uint32_t sl = fkeys_sign(sig, o.id, sigbuf, sizeof(sigbuf));
		if (!sl) return snprintf(reply, (size_t)cap, "ERR could not sign with %s\n", sig);
		fsig_add(&sg, sig, sigbuf, (uint16_t)sl);
	}
	// checked as members will check it
	{
		fobj_t po;
		if (fobj_parse(g_rec, (uint32_t)n, 0, &po, NULL) || !accept(&po, &sg, VIA_LOCAL))
			return snprintf(reply, (size_t)cap, "ERR %s\n", g_why[0] ? g_why : "refused");
		int bl = fsig_write(&sg, g_rec + n, sizeof(g_rec) - (uint32_t)n);
		if (bl < 0) return snprintf(reply, (size_t)cap, "ERR no room for its signatures\n");
		int r = fstore_put(g_rec, (uint32_t)(n + bl), plat_now(), &pos);
		if (r < 0) return snprintf(reply, (size_t)cap, "ERR the store refused it\n");
		if (r != FSTORE_NEW) return snprintf(reply, (size_t)cap, "ERR %s\n", r == FSTORE_STALE ? "older than the current state" :
			r == FSTORE_EXPIRED ? "already past retention" : "already stored");
		fstore_sync();
		fobj_parse(g_rec, (uint32_t)n, 0, &po, NULL);
		if (ln >= 0) { load_list(ln); if (g_haslist[ln]) changed("a new node list, published here"); }
		cancel_arrived(&po);
	}
	char id[65];
	fobj_hex(o.id, 32, id);
	return snprintf(reply, (size_t)cap, "OK %s %u\n", id, (unsigned)pos);
}

// SIGN: one more signature on one of this node's objects.
static int sign_again(const char *idh, const char *name, char *reply, int cap) {
	static uint8_t sigbuf[FSIG_BLOCK_MAX];
	uint8_t id[32];
	fobj_t o;
	fsigs_t sg;
	uint32_t pos;
	if (!hex32(idh, id)) return snprintf(reply, (size_t)cap, "ERR not an object id\n");
	if (!fkeys_has(name)) return snprintf(reply, (size_t)cap, "ERR this node cannot sign with %s\n", name);
	int n = fstore_get_id(id, g_rec, sizeof(g_rec));
	if (n <= 0 || fstore_rec_parse(g_rec, (uint32_t)n, 0, &o, &sg)) return snprintf(reply, (size_t)cap, "ERR no such object here\n");
	if (!is_me(o.origin)) return snprintf(reply, (size_t)cap, "ERR not this node's object\n");
	if (has_sig(&sg, name)) return snprintf(reply, (size_t)cap, "OK\n");
	uint32_t sl = fkeys_sign(name, o.id, sigbuf, sizeof(sigbuf));
	if (!sl) return snprintf(reply, (size_t)cap, "ERR could not sign with %s\n", name);
	// the record again, with the new signature only: the store merges
	memset(&sg, 0, sizeof(sg));
	fsig_add(&sg, name, sigbuf, (uint16_t)sl);
	int bl = fsig_write(&sg, g_rec + o.size, sizeof(g_rec) - o.size);
	if (bl < 0 || fstore_put(g_rec, o.size + (uint32_t)bl, plat_now(), &pos) != FSTORE_MORE)
		return snprintf(reply, (size_t)cap, "ERR could not store it\n");
	fstore_sync();
	return snprintf(reply, (size_t)cap, "OK\n");
}

// This node's bundle, published when it differs from what is stored.
static void publish_bundle(void) {
	char topic[26], reply[200];
	uint32_t bl;
	const uint8_t *b = fkeys_bundle(&bl);
	fobj_t o;
	fsigs_t sg;
	fsess_bundle_topic(fkeys_id(), topic);
	int r = fstore_state_get(topic, fkeys_id(), "keys", g_rec, sizeof(g_rec));
	if (r > 0 && !fstore_rec_parse(g_rec, (uint32_t)r, 0, &o, &sg) && o.len == bl && !memcmp(o.payload, b, bl)) return;
	publish(topic, "fed.keys", "bytes", "state", "keys", b, bl, NULL, false, reply, sizeof(reply));
	if (!strncmp(reply, "OK", 2)) plat_log("fed: this node's keys published");
	else { reply[strcspn(reply, "\n")] = 0; char line[240]; snprintf(line, sizeof(line), "fed: this node's keys: %s", reply); plat_log(line); }
}

// What signing costs here, roughly, in seconds -- for the BBS to show
// (docs/fed.md, "Algorithms"). -1: this node cannot.
static int cost(const char *name) {
	bool fast = g_flags & FNODE_FAST;
	if (!strcmp(name, "none")) return 0;
	if (!fkeys_has(name)) return -1;
	if (!strcmp(name, "ed25519")) return fast ? 0 : 1;
	if (!strcmp(name, "ml-dsa-65")) return fast ? 0 : 5;
	if (!strcmp(name, "slh-dsa-sha2-128s")) return fast ? 1 : 60;
	return -1;
}

// -- fed's commands, run here: ADMIN (a BBS's sysop screens) --
//
// fadmin.c is what `fed add` runs; it asks the running fed for KEY, LIST
// and PUB. Here those are answered in-process, so the BBS and the command
// line edit a list the same way, checked the same way.

static char g_admin_out[4096];
static int g_admin_len;

static void admin_out(const char *line, void *ctx) {
	(void)ctx;
	int l = (int)strlen(line);
	if (g_admin_len + l + 2 > (int)sizeof(g_admin_out)) return;
	memcpy(g_admin_out + g_admin_len, line, (size_t)l);
	g_admin_len += l;
	g_admin_out[g_admin_len++] = '\n';
}

static int key_reply(char *reply, int cap) {
	char h[65], sid[17], ln[FKEYS_LINE + 1], algs[160];
	fbundle_t b;
	uint32_t bl;
	const uint8_t *bb = fkeys_bundle(&bl);
	int m = 0;
	algs[0] = 0;
	if (!fbundle_parse(bb, bl, &b))
		for (int i = 0; i < b.n; i++) m += snprintf(algs + m, sizeof(algs) - (size_t)m, "%s%s", m ? "," : "", b.k[i].name);
	fobj_hex(fkeys_id(), 32, h);
	fobj_short_id(fkeys_id(), sid);
	fkeys_line(ln);
	return snprintf(reply, (size_t)cap, "OK %s %s %s %s %s\n", h, sid, g_cfg.name[0] ? g_cfg.name : "-", ln, algs);
}

static int admin_request(const char *req, const uint8_t *payload, int plen, char *line, int lcap,
		uint8_t *data, int dcap, void *ctx) {
	(void)ctx;
	char w[8][FOBJ_TOPIC_MAX + 1];
	int k = 0;
	for (const char *s = req; *s && *s != '\n' && k < 8; ) {
		while (*s == ' ') s++;
		size_t l = strcspn(s, " \n");
		if (!l) break;
		snprintf(w[k++], sizeof(w[0]), "%.*s", (int)l, s);
		s += l;
	}
	line[0] = 0;
	if (k == 1 && !strcmp(w[0], "KEY")) key_reply(line, lcap);
	else if (k == 2 && !strcmp(w[0], "LIST")) {
		int nn = -1, n = 0;
		for (int i = 0; i < g_cfg.nnetworks; i++) if (!strcmp(g_cfg.networks[i].name, w[1])) nn = i;
		if (nn < 0) { snprintf(line, (size_t)lcap, "ERR this node does not follow a network called %s", w[1]); return 0; }
		char topic[FOBJ_TOPIC_MAX + 1];
		fobj_t o;
		fsigs_t sg;
		list_topic(nn, topic, sizeof(topic));
		int got = fstore_state_get(topic, g_cfg.networks[nn].publisher, "list", g_rec, sizeof(g_rec));
		if (got > 0 && !fstore_rec_parse(g_rec, (uint32_t)got, 0, &o, &sg) && (int)o.len <= dcap) {
			memcpy(data, o.payload, o.len);
			n = (int)o.len;
		}
		snprintf(line, (size_t)lcap, "OK %d", n);
		return n;
	} else if (k == 7 && !strcmp(w[0], "PUB")) {
		publish(w[1], w[2], w[3], w[4], w[5], payload, (uint32_t)plen, NULL, false, line, lcap);
	} else snprintf(line, (size_t)lcap, "ERR not here");
	line[strcspn(line, "\n")] = 0;
	return 0;
}

static bool admin_cfg(char *text, int cap, void *ctx) {
	(void)ctx;
	char p[200];
	snprintf(p, sizeof(p), "%s/fed.cfg", g_dir);
	int h = plat_open(p, PLAT_READ);
	if (h < 0) return false;
	int n = plat_read(h, text, cap - 1);
	plat_close(h);
	if (n < 0) return false;
	text[n] = 0;
	return true;
}
static bool admin_no_seed(uint8_t seed[32], void *ctx) { (void)seed; (void)ctx; return false; }
static bool admin_no_cfg(const char *text, void *ctx) { (void)text; (void)ctx; return false; }
static bool admin_no_secret(const char *name, const char *text, void *ctx) { (void)name; (void)text; (void)ctx; return false; }
static int admin_no_read(const char *path, uint8_t *buf, int cap, void *ctx) { (void)path; (void)buf; (void)cap; (void)ctx; return -1; }
static bool admin_no_write(const char *path, const uint8_t *buf, int n, void *ctx) { (void)path; (void)buf; (void)n; (void)ctx; return false; }

// Only what a sysop screen needs: the list read, and changed.
static int admin(const char *network, int argc, char **argv) {
	static const fadmin_io_t io = {
		admin_request, admin_no_seed, false, admin_cfg, admin_no_cfg, admin_no_secret,
		admin_no_read, admin_no_write, admin_out, "", "", "", NULL };
	g_admin_len = 0;
	const char *cmd = argv[0];
	if (strcmp(cmd, "add") && strcmp(cmd, "check-add") && strcmp(cmd, "remove") && strcmp(cmd, "set") && strcmp(cmd, "nodes")) {
		admin_out("fed: ADMIN takes add, check-add, set, remove, nodes", NULL);
		return 2;
	}
	int r = fadmin(&io, network, argc, argv);
	if (strcmp(cmd, "nodes")) {
		char l[160];
		snprintf(l, sizeof(l), "fed: %s %s through the local interface%s", cmd, argc > 1 ? argv[1] : "",
			r ? ": refused" : !strcmp(cmd, "check-add") ? ": it could be added" : "");
		plat_log(l);
	}
	return r;
}

// -- mail between nodes (docs/fed.md, "Mail") --

// A node by its id (64 hex), short id (16 hex), or name in a network's
// list -- "name@network" to say which. 1: found, its id and network;
// 0: not in any list here; -1: a bare name two networks' lists give to
// different nodes. Never a guess: a letter sealed to the wrong node.
static int find_node(const char *who_in, uint8_t id[32], int *net) {
	uint8_t k[32], got[32];
	char who[80];
	const char *only = NULL;
	int found = 0;
	snprintf(who, sizeof(who), "%s", who_in);
	char *at = strchr(who, '@');
	if (at) { *at = 0; only = at + 1; }
	bool byid = hex32(who, k);
	for (int n = 0; n < g_cfg.nnetworks; n++) {
		if (!g_haslist[n] || (only && strcmp(g_cfg.networks[n].name, only))) continue;
		bool here = false;
		for (int i = 0; i < g_list[n].n && !here; i++) {
			char sid[17];
			fobj_short_id(g_list[n].id[i], sid);
			if ((byid && !memcmp(g_list[n].id[i], k, 32)) || (!byid && !strcmp(sid, who))) {
				memcpy(got, g_list[n].id[i], 32);
				here = true;
			}
		}
		if (!here && !byid && fnet_name_ok(who)) {
			char topic[FOBJ_TOPIC_MAX + 1];
			fobj_t o;
			fsigs_t sg;
			list_topic(n, topic, sizeof(topic));
			int r = fstore_state_get(topic, g_cfg.networks[n].publisher, "list", g_rec, sizeof(g_rec));
			here = r > 0 && !fstore_rec_parse(g_rec, (uint32_t)r, 0, &o, &sg) && fnet_find_name(o.payload, o.len, who, got);
		}
		if (!here) continue;
		if (found && memcmp(got, id, 32)) return -1;		// the same name, another node
		if (!found) { memcpy(id, got, 32); *net = n; found = 1; }
	}
	return found;
}

// MAIL: a letter sealed to a node, published on <network>/mail/<its short id>.
static int send_mail(const char *who, const char *type, const uint8_t *letter, uint32_t len, const char *sig, char *reply, int cap) {
	uint8_t *sealed = g_mletter;
	uint8_t id[32];
	fbundle_t b;
	int net;
	if (len > FOBJ_PAYLOAD_MAX - FMAIL_OVERHEAD) return snprintf(reply, (size_t)cap, "ERR a letter is at most %d bytes\n", FOBJ_PAYLOAD_MAX - FMAIL_OVERHEAD);
	int f = find_node(who, id, &net);
	if (f < 0) return snprintf(reply, (size_t)cap, "ERR %s is a name in more than one network's list: say which (name@network)\n", who);
	if (!f) return snprintf(reply, (size_t)cap, "ERR no node %s in any network's list\n", who);
	if (!bundle_of(id, &b)) return snprintf(reply, (size_t)cap, "ERR %s's keys have not arrived yet\n", who);
	int n = fmail_seal(sealed, FOBJ_PAYLOAD_MAX, letter, len, &b);
	if (n < 0) return snprintf(reply, (size_t)cap, "ERR %s's keys are not usable for mail\n", who);
	char sid[17], topic[FOBJ_TOPIC_MAX + 1];
	fobj_short_id(id, sid);
	snprintf(topic, sizeof(topic), "%.32s/mail/%s", g_cfg.networks[net].name, sid);
	return publish(topic, type, "bytes", "log", "-", sealed, (uint32_t)n, sig, false, reply, cap);
}

// LOAD: a list taken by hand -- checked exactly as one from a peer.
static int load_record(const uint8_t *rec, uint32_t len, char *reply, int cap) {
	static uint8_t r2[FSTORE_REC_MAX];
	fobj_t o;
	fsigs_t sg;
	uint32_t pos;
	if (fstore_rec_parse(rec, len, plat_now(), &o, &sg)) return snprintf(reply, (size_t)cap, "ERR not a record\n");
	if (list_net(o.topic) < 0) return snprintf(reply, (size_t)cap, "ERR not a list of a network this node follows\n");
	if (!fnode_origin_ok(o.origin, o.topic)) return snprintf(reply, (size_t)cap, "ERR not under the publisher key this node trusts\n");
	if (!accept(&o, &sg, VIA_LOCAL)) return snprintf(reply, (size_t)cap, "ERR %s\n", g_why);
	memcpy(r2, rec, o.size);
	int bl = fsig_write(&sg, r2 + o.size, sizeof(r2) - o.size);
	int r = bl < 0 ? -1 : fstore_put(r2, o.size + (uint32_t)bl, plat_now(), &pos);
	if (r < 0) return snprintf(reply, (size_t)cap, "ERR the store refused it\n");
	if (r == FSTORE_STALE || r == FSTORE_HAVE) return snprintf(reply, (size_t)cap, "OK not newer than the one here\n");
	fstore_sync();
	arrived(&o);
	return snprintf(reply, (size_t)cap, "OK\n");
}

// TRUST: a network's publisher key changed (`fed trust`): lists under
// any other key no longer count, whatever their time; the newest under
// this one is taken -- from the store if it is here, else from peers,
// asked again from the start.
static int trust(const char *net, const char *key, char *reply, int cap) {
	char line[300], kb[120];
	snprintf(line, sizeof(line), "network: %s %s\n", net, key);
	static fcfg_t c;
	if (!fnode_config(line, &c, kb, sizeof(kb))) return snprintf(reply, (size_t)cap, "ERR %s\n", kb);
	for (int n = 0; n < g_cfg.nnetworks; n++) {
		if (strcmp(g_cfg.networks[n].name, net)) continue;
		memcpy(g_cfg.networks[n].publisher, c.networks[0].publisher, 32);
		snprintf(g_cfg.networks[n].alg, sizeof(g_cfg.networks[n].alg), "%s", c.networks[0].alg);
		g_haslist[n] = false;
		load_list(n);
		changed("a new publisher key");
		return snprintf(reply, (size_t)cap, "OK\n");
	}
	if (g_cfg.nnetworks == FNODE_NETWORKS) return snprintf(reply, (size_t)cap, "ERR too many networks\n");
	g_cfg.networks[g_cfg.nnetworks++] = c.networks[0];
	changed("a new network");
	return snprintf(reply, (size_t)cap, "OK\n");
}

// -- clients: the local interface --

// A client is a program (its lines end in \n: bbs, nc) or a person at a
// terminal (`port fed0` in term: Enter sends \r) -- decided by how its
// FIRST line ends, once: a program's payload may hold a \r later, and
// must never flip it. A terminal gets its typing echoed, Backspace, and
// \r\n line ends; a program gets the bytes, exactly.
enum { CM_UNKNOWN = 0, CM_PROGRAM, CM_TERMINAL };

typedef struct {
	bool used, sub, inflight;
	uint8_t mode;
	bool last_cr;
	char name[32], pattern[100];
	uint32_t acked, scan, inflight_pos;
	// SUB's history (a forum newly carried): older objects on these topics,
	// up to where the subscription had got, sent first -- then HIST END
	char hist[100];
	uint32_t hist_scan, hist_until;
	bool hist_on;
	uint8_t in[FSTORE_REC_MAX + 512];
	uint32_t in_len;
	uint8_t out[FSTORE_REC_MAX + 512];
	uint32_t out_head, out_len;
} client_t;
static client_t g_cl[FNODE_CLIENTS];

int fnode_client_open(void) {
	for (int i = 0; i < FNODE_CLIENTS; i++)
		if (!g_cl[i].used) { memset(&g_cl[i], 0, sizeof(g_cl[i])); g_cl[i].used = true; return i; }
	return -1;
}

void fnode_client_close(int id) {
	if (id >= 0 && id < FNODE_CLIENTS) g_cl[id].used = false;
}

static void say_raw(client_t *c, const char *s, int n) {
	if (c->out_head + c->out_len + (uint32_t)n > sizeof(c->out)) {
		memmove(c->out, c->out + c->out_head, c->out_len);
		c->out_head = 0;
	}
	if (c->out_len + (uint32_t)n > sizeof(c->out)) return;
	memcpy(c->out + c->out_head + c->out_len, s, (size_t)n);
	c->out_len += (uint32_t)n;
}

// Replies: to a terminal, each \n as \r\n.
static void say(client_t *c, const char *s, int n) {
	if (c->mode != CM_TERMINAL) { say_raw(c, s, n); return; }
	for (int i = 0; i < n; i++) {
		if (s[i] == '\n') say_raw(c, "\r\n", 2);
		else say_raw(c, s + i, 1);
	}
}

// A delivered object's bytes, for a terminal: \n as \r\n in place, as
// far as the buffer has room (past that, the rest shows as it is).
static void term_lines(client_t *c) {
	uint8_t *b = c->out + c->out_head;
	uint32_t n = c->out_len, room = (uint32_t)sizeof(c->out) - c->out_head - c->out_len;
	for (uint32_t i = 0; i < n && room; i++) {
		if (b[i] != '\n') continue;
		memmove(b + i + 1, b + i, n - i);
		b[i] = '\r';
		n++; i++; room--;
	}
	c->out_len = n;
}


// A delivered object's labels: its signatures' names, strongest first --
// an algorithm this build does not know as "name?" -- or "unsigned";
// then "radio" if its poster asked for radio, "air" if it came by it.
static int labels(const fsigs_t *sg, const fobj_t *o, uint64_t src, char *out, int cap) {
	int n = 0;
	out[0] = 0;
	for (int rank = 1; rank <= 4; rank++)
		for (int i = 0; i < sg->n; i++) {
			const falg_t *a = falg_find(sg->s[i].name);
			if ((a ? a->rank : 4) != rank) continue;
			n += snprintf(out + n, (size_t)(cap - n), "%s%s%s", n ? "," : "", sg->s[i].name, a ? "" : "?");
		}
	if (!n) n = snprintf(out, (size_t)cap, "unsigned");
	if (o->radio) n += snprintf(out + n, (size_t)(cap - n), " radio");
	if (g_radio_src && src == g_radio_src) n += snprintf(out + n, (size_t)(cap - n), " air");
	return n;
}

// The next object on the client's pattern, if none is in flight.
static void deliver(client_t *c) {
	if (!c->sub || c->inflight || c->out_len) return;
	for (int budget = 64; budget > 0; budget--) {
		uint32_t p;
		bool history = c->hist_on;
		if (history) {
			p = fstore_next(c->hist_scan);
			if (!p || p > c->hist_until) {			// the history sent: said, and the stream goes on
				c->hist_on = false;
				say(c, "HIST END\n", 9);
				return;
			}
			c->hist_scan = p;
		} else {
			p = fstore_next(c->scan);
			if (!p) return;
			c->scan = p;
		}
		uint8_t *b = c->out + 400;
		int n = fstore_get(p, b, FSTORE_REC_MAX);
		fobj_t o;
		fsigs_t sg;
		if (n <= 0 || fstore_rec_parse(b, (uint32_t)n, 0, &o, &sg) || !fsess_wanted(history ? c->hist : c->pattern, o.topic)) continue;
		char h[400], lab[300];
		labels(&sg, &o, fstore_source_of(p), lab, sizeof(lab));
		int hl = snprintf(h, sizeof(h), "OBJ %u %u %s\n", (unsigned)p, (unsigned)o.size, lab);
		memcpy(c->out + 400 - hl, h, (size_t)hl);
		c->out_head = 400 - (uint32_t)hl;
		c->out_len = (uint32_t)hl + o.size;			// the object: its signatures are in the line
		if (c->mode == CM_TERMINAL) {
			memmove(c->out, c->out + c->out_head, c->out_len);		// room to grow at the end
			c->out_head = 0;
			term_lines(c);
		}
		c->inflight = true;
		c->inflight_pos = p;
		return;
	}
}

// A terminal's bytes, as they come: echoed, Enter a line end, Backspace
// taking the last byte of the line back.
static void term_input(client_t *c, const uint8_t *d, uint32_t n) {
	for (uint32_t i = 0; i < n; i++) {
		uint8_t b = d[i];
		if (b == '\n' && c->last_cr) { c->last_cr = false; continue; }		// \r\n: one line end
		c->last_cr = b == '\r';
		if (b == '\r') b = '\n';
		if (b == 8 || b == 127) {
			if (c->in_len && c->in[c->in_len - 1] != '\n') { c->in_len--; say_raw(c, "\b \b", 3); }
			continue;
		}
		if (c->in_len >= sizeof(c->in)) continue;
		c->in[c->in_len++] = b;
		if (b == '\n') say_raw(c, "\r\n", 2);
		else say_raw(c, (const char *)&b, 1);
	}
}


// The number after a command, and the optional words after it.
static bool opt_words(char **a, int k, int from, const char **sig, bool *radio) {
	*sig = NULL;
	if (radio) *radio = false;
	for (int i = from; i < k; i++) {
		if (!strncmp(a[i], "sig=", 4) && a[i][4]) *sig = a[i] + 4;
		else if (radio && !strcmp(a[i], "radio")) *radio = true;
		else return false;
	}
	return true;
}

void fnode_client_input(int id, const uint8_t *d, uint32_t n) {
	client_t *c = &g_cl[id];
	char reply[400];
	// who is it: decided, once, by how the first line ends
	if (c->mode == CM_UNKNOWN) {
		for (uint32_t i = 0; i < n; i++) {
			if (d[i] == '\n') { c->mode = CM_PROGRAM; break; }
			if (d[i] == '\r') {
				// A terminal. What was typed before we knew was not echoed:
				// shown now, kept as it is, and the rest handled as typing.
				c->mode = CM_TERMINAL;
				say_raw(c, (const char *)c->in, (int)c->in_len);
				say_raw(c, (const char *)d, (int)i);
				if (c->in_len + i > sizeof(c->in)) i = (uint32_t)sizeof(c->in) - c->in_len;
				memcpy(c->in + c->in_len, d, i);
				c->in_len += i;
				d += i;
				n -= i;
				break;
			}
		}
	}
	if (c->mode == CM_TERMINAL) {
		term_input(c, d, n);
	} else {
		if (c->in_len + n > sizeof(c->in)) { say(c, "ERR too long\n", 13); c->in_len = 0; return; }
		memcpy(c->in + c->in_len, d, n);
		c->in_len += n;
	}
	while (c->in_len) {
		uint8_t *nl = memchr(c->in, '\n', c->in_len);
		if (!nl) return;
		uint32_t ll = (uint32_t)(nl - c->in);
		char line[512];						// ADMIN carries a key line: ~300
		if (ll >= sizeof(line)) { say(c, "ERR line too long\n", 18); c->in_len = 0; return; }
		memcpy(line, c->in, ll);
		line[ll] = 0;
		uint32_t used = ll + 1;
		// Split on spaces with no length cap: a field too long for its use
		// is refused by that use, AFTER its payload has been consumed.
		char *a[10];
		int k = 0;
		for (char *t = strtok(line, " "); t && k < 10; t = strtok(NULL, " ")) a[k++] = t;
		int r;
		const char *sig;
		bool radio;
		if (k >= 7 && !strcmp(a[0], "PUB")) {
			char *end;
			unsigned long len = strtoul(a[6], &end, 10);
			if (*end || len > FOBJ_PAYLOAD_MAX) { say(c, "ERR bad payload length\n", 23); c->in_len = 0; return; }
			if (c->in_len < used + len) return;			// the rest of the payload is still coming
			if (!opt_words(a, k, 7, &sig, &radio)) r = snprintf(reply, sizeof(reply), "ERR after the length: sig=NAME, radio\n");
			else r = publish(a[1], a[2], a[3], a[4], a[5], c->in + used, (uint32_t)len, sig, radio, reply, sizeof(reply));
			used += (uint32_t)len;
			say(c, reply, r);
		} else if ((k == 3 || k == 4) && !strcmp(a[0], "SUB") && (strlen(a[1]) >= sizeof(c->name) || strlen(a[2]) >= sizeof(c->pattern))) {
			say(c, "ERR name or pattern too long\n", 29);
		} else if ((k == 3 || k == 4) && !strcmp(a[0], "SUB") && k == 4 && strlen(a[3]) >= sizeof(c->hist)) {
			say(c, "ERR history topics too long\n", 28);
		} else if ((k == 3 || k == 4) && !strcmp(a[0], "SUB")) {
			snprintf(c->name, sizeof(c->name), "%s", a[1]);
			snprintf(c->pattern, sizeof(c->pattern), "%s", a[2]);
			c->acked = c->scan = fstore_consumer(c->name);
			c->sub = true;
			c->hist_on = false;
			if (k == 4) {
				// SUB NAME PATTERN T1,T2: the history of those topics first
				snprintf(c->hist, sizeof(c->hist), "%s", a[3]);
				for (char *q = c->hist; *q; q++) if (*q == ',') *q = '\n';
				c->hist_scan = 0;
				c->hist_until = c->acked;
				c->hist_on = true;
			}
			r = snprintf(reply, sizeof(reply), "OK subscribed after %u\n", (unsigned)c->acked);
			say(c, reply, r);
		} else if (k >= 4 && !strcmp(a[0], "MAIL")) {
			char *end;
			unsigned long len = strtoul(a[3], &end, 10);
			if (*end || len > FOBJ_PAYLOAD_MAX) { say(c, "ERR bad payload length\n", 23); c->in_len = 0; return; }
			if (c->in_len < used + len) return;
			if (!opt_words(a, k, 4, &sig, NULL)) r = snprintf(reply, sizeof(reply), "ERR after the length: sig=NAME\n");
			else r = send_mail(a[1], a[2], c->in + used, (uint32_t)len, sig, reply, sizeof(reply));
			used += (uint32_t)len;
			say(c, reply, r);
		} else if (k == 2 && (!strcmp(a[0], "OPEN") || !strcmp(a[0], "LOAD"))) {
			char *end;
			unsigned long len = strtoul(a[1], &end, 10);
			if (*end || len > FSTORE_REC_MAX) { say(c, "ERR bad payload length\n", 23); c->in_len = 0; return; }
			if (c->in_len < used + len) return;
			if (!strcmp(a[0], "LOAD")) {
				r = load_record(c->in + used, (uint32_t)len, reply, sizeof(reply));
				say(c, reply, r);
			} else {
				uint8_t *letter = g_mletter;
				int m = len > FOBJ_PAYLOAD_MAX ? -1 : fmail_open(letter, FOBJ_PAYLOAD_MAX, c->in + used, (uint32_t)len);
				if (m < 0) say(c, "ERR not a letter to this node, or tampered with\n", 48);
				else {
					r = snprintf(reply, sizeof(reply), "OK %d\n", m);
					say(c, reply, r);
					say_raw(c, (const char *)letter, m);
					crypto_wipe(letter, (size_t)m);
				}
			}
			used += (uint32_t)len;
		} else if (k == 2 && (!strcmp(a[0], "LIST") || !strcmp(a[0], "RECORD"))) {
			// a network's current list: as published (LIST), or its whole
			// record, signed (RECORD: `fed list save`, for a radio-only node)
			int nn = -1;
			for (int i = 0; i < g_cfg.nnetworks; i++) if (!strcmp(g_cfg.networks[i].name, a[1])) nn = i;
			if (nn < 0) { r = snprintf(reply, sizeof(reply), "ERR this node does not follow a network called %s\n", a[1]); say(c, reply, r); }
			else {
				char topic[FOBJ_TOPIC_MAX + 1];
				fobj_t o;
				fsigs_t sg;
				list_topic(nn, topic, sizeof(topic));
				int got = fstore_state_get(topic, g_cfg.networks[nn].publisher, "list", g_rec, sizeof(g_rec));
				if (got <= 0 || fstore_rec_parse(g_rec, (uint32_t)got, 0, &o, &sg)) say(c, "OK 0\n", 5);	// none yet
				else if (!strcmp(a[0], "RECORD")) {
					r = snprintf(reply, sizeof(reply), "OK %d\n", got);
					say(c, reply, r);
					say_raw(c, (const char *)g_rec, got);
				} else {
					r = snprintf(reply, sizeof(reply), "OK %u\n", (unsigned)o.len);
					say(c, reply, r);
					say_raw(c, (const char *)o.payload, (int)o.len);
				}
			}
		} else if (k == 2 && !strcmp(a[0], "CANCELLED")) {
			uint8_t oid[32];
			if (!hex32(a[1], oid)) say(c, "ERR not an object id\n", 21);
			else { r = snprintf(reply, sizeof(reply), "OK %s\n", fstore_cancelled(oid) ? "yes" : "no"); say(c, reply, r); }
		} else if (k == 3 && !strcmp(a[0], "TRUST")) {
			// TRUST <network> <alg>:<key>: the publisher key fed.cfg now
			// names (`fed trust` wrote it there), taken at once
			r = trust(a[1], a[2], reply, sizeof(reply));
			say(c, reply, r);
		} else if (k == 3 && !strcmp(a[0], "SIGN")) {
			r = sign_again(a[1], a[2], reply, sizeof(reply));
			say(c, reply, r);
		} else if (k >= 3 && !strcmp(a[0], "ADMIN")) {
			// ADMIN <network> <command> <words>: one of fed's commands, run
			// here (`fed add`, `remove`, `nodes`, and check-add) -- for a
			// BBS's sysop screens. OK <code> <len>, then what it said.
			r = admin(a[1], k - 2, a + 2);
			char head[40];
			int hl = snprintf(head, sizeof(head), "OK %d %d\n", r, g_admin_len);
			say(c, head, hl);
			say_raw(c, g_admin_out, g_admin_len);
		} else if (k == 2 && !strcmp(a[0], "PUBLISHER")) {
			// does this node hold the network's publisher key?
			int nn = -1;
			for (int i = 0; i < g_cfg.nnetworks; i++) if (!strcmp(g_cfg.networks[i].name, a[1])) nn = i;
			// -- and with it, the key members trust: what a joining node's
			// fed.cfg needs, for the BBS's letter
			uint8_t sk[64];
			bool yes = nn >= 0 && publisher_key(nn, sk);
			crypto_wipe(sk, sizeof(sk));
			if (yes) {
				char pkh[65];
				fobj_hex(g_cfg.networks[nn].publisher, 32, pkh);
				r = snprintf(reply, sizeof(reply), "OK yes %s:%s\n", g_cfg.networks[nn].alg, pkh);
				say(c, reply, r);
			} else say(c, "OK no\n", 6);
		} else if (k == 2 && !strcmp(a[0], "COST")) {
			int s = cost(a[1]);
			r = s < 0 ? snprintf(reply, sizeof(reply), "OK 0 nosign\n") : snprintf(reply, sizeof(reply), "OK %d sign\n", s);
			say(c, reply, r);
		} else if (k == 1 && !strcmp(a[0], "KEY")) {
			// this node's id, short id, name, key line and algorithms
			r = key_reply(reply, sizeof(reply));
			say(c, reply, r);
		} else if (k == 2 && !strcmp(a[0], "ACK")) {
			uint32_t p = (uint32_t)strtoul(a[1], NULL, 10);
			if (c->inflight && p == c->inflight_pos) {
				c->inflight = false;
				// a history object is behind where the subscription is: its
				// ack does not move it back
				if (p > c->acked) { c->acked = p; fstore_set_consumer(c->name, p); }
			}
		} else {
			say(c, "ERR ?\n", 6);
		}
		memmove(c->in, c->in + used, c->in_len - used);
		c->in_len -= used;
	}
	deliver(c);
}

uint32_t fnode_client_output(int id, const uint8_t **p) {
	client_t *c = &g_cl[id];
	deliver(c);
	*p = c->out + c->out_head;
	return c->out_len;
}

void fnode_client_consumed(int id, uint32_t n) {
	client_t *c = &g_cl[id];
	if (n > c->out_len) n = c->out_len;
	c->out_head += n;
	c->out_len -= n;
	if (!c->out_len) c->out_head = 0;
}


// -- the radio link (fradio.c) --

static bool (*g_radio_send)(const uint8_t *p, uint32_t n, void *ctx);
static void *g_radio_ctx;
static bool g_radio_on;

void fnode_radio_attach(bool (*send)(const uint8_t *p, uint32_t n, void *ctx), void *ctx) {
	g_radio_send = send;
	g_radio_ctx = ctx;
}

static bool radio_send(const uint8_t *p, uint32_t n, void *ctx) {
	(void)ctx;
	return g_radio_send && g_radio_send(p, n, g_radio_ctx);
}
static uint32_t radio_clock(void *ctx) { (void)ctx; return plat_now(); }

static void radio_start(void) {
	g_radio_on = false;
	if (!g_cfg.radio) return;
	if (!g_radio_send) { plat_log("fed: radio: in fed.cfg, but this platform has none (LoRa is Zeitlos only, through mesh0)"); return; }
	fradio_cfg_t c;
	memset(&c, 0, sizeof(c));
	c.max_object = g_cfg.radio_max;
	c.pace_ms = g_cfg.radio_pace_ms;
	c.send = radio_send;
	c.clock = radio_clock;
	c.wants = g_cfg.wants;
	c.origin_ok = cb_origin;
	c.accept = cb_accept_radio;
	c.stored = cb_stored;
	fradio_init(&c, g_now_ms);
	g_radio_src = fradio_source();
	g_radio_on = true;
}

void fnode_radio_up(bool up) {
	if (!g_radio_on || up == fradio_is_up()) return;
	fradio_up(up);
	plat_log(up ? "fed: radio: the link is up" : "fed: radio: the link is down");
}

void fnode_radio_packet(const uint8_t *p, uint32_t n, uint32_t now_ms) {
	if (g_radio_on) fradio_packet(p, n, now_ms);
}

// -- start, stop, tick --

int fnode_start(const char *dir, const uint8_t seed[32], unsigned flags, char *err, int errlen) {
	char p[200], text[8192];
	snprintf(g_dir, sizeof(g_dir), "%s", dir);
	g_flags = flags;
	snprintf(p, sizeof(p), "%s/fed.cfg", dir);
	int h = plat_open(p, PLAT_READ);
	if (h < 0) { snprintf(err, (size_t)errlen, "no %s", p); return -1; }
	int n = plat_read(h, text, sizeof(text) - 1);
	plat_close(h);
	text[n > 0 ? n : 0] = 0;
	if (!fnode_config(text, &g_cfg, err, errlen)) return -1;
	// the keys: the id first (no SLH-DSA yet -- its key takes long to
	// make), then the store, then the whole bundle with the SLH-DSA key
	// the store holds from before, if it does
	fkeys_init(seed, false, NULL);
	snprintf(p, sizeof(p), "%s/store", dir);
	int so = fstore_open(p, plat_now(), retain_for, 0);
	if (so == -FSTORE_E_FORMAT) {
		snprintf(err, (size_t)errlen, "the store in %s is from an older fed -- remove that directory and start fed again "
			"(this node's key is kept; its peers send everything again)", p);
		return -1;
	}
	if (so < 0) { snprintf(err, (size_t)errlen, "the store in %s would not open", p); return -1; }
	{
		uint8_t slh[32];
		bool have = false;
		char topic[26];
		fobj_t o;
		fsigs_t sg;
		fbundle_t b;
		uint16_t kl;
		const uint8_t *k;
		fsess_bundle_topic(fkeys_id(), topic);
		int r = fstore_state_get(topic, fkeys_id(), "keys", g_rec, sizeof(g_rec));
		if (r > 0 && !fstore_rec_parse(g_rec, (uint32_t)r, 0, &o, &sg) && !fbundle_parse(o.payload, o.len, &b) &&
				(k = fbundle_key(&b, "slh-dsa-sha2-128s", &kl)) && kl == 32) { memcpy(slh, k, 32); have = true; }
		if (flags & FNODE_SLH) {
			if (!have) plat_log("fed: making this node's SLH-DSA key -- once, and it takes a while on a board");
			fkeys_init(seed, true, have ? slh : NULL);
		}
	}
	// Wanted whatever subscribe: says, since nothing works without them:
	// every node's keys, and in each network this node follows, its list
	// (membership) and this node's own mail.
	{
		char sid[17], need[FNODE_NETWORKS * 2 + 1][FOBJ_TOPIC_MAX + 2];
		int nn = 0;
		fobj_short_id(fkeys_id(), sid);
		if (g_cfg.nnetworks) snprintf(need[nn++], sizeof(need[0]), "fed/node/*");
		for (int i = 0; i < g_cfg.nnetworks; i++) {
			list_topic(i, need[nn++], sizeof(need[0]));
			snprintf(need[nn++], sizeof(need[0]), "%.32s/mail/%s", g_cfg.networks[i].name, sid);
		}
		for (int i = 0; i < nn; i++) {
			char probe[sizeof(need[0])];
			memcpy(probe, need[i], sizeof(probe));
			size_t pl = strlen(probe);
			if (pl && probe[pl - 1] == '*') snprintf(probe + pl - 1, sizeof(probe) - pl + 1, "0000000000000000");
			if (fsess_wanted(g_cfg.wants, probe)) continue;
			size_t o = strlen(g_cfg.wants);
			if (o + strlen(need[i]) + 2 < sizeof(g_cfg.wants))
				snprintf(g_cfg.wants + o, sizeof(g_cfg.wants) - o, "%s%s", o ? "\n" : "", need[i]);
		}
	}
	memset(g_slot, 0, sizeof(g_slot));
	memset(g_cl, 0, sizeof(g_cl));
	memset(g_lim, 0, sizeof(g_lim));
	memset(g_haslist, 0, sizeof(g_haslist));
	// a network with no list under the key fed.cfg trusts -- new, or a key
	// just changed with `fed trust` -- asks every peer from the start
	if (fnode_reload_lists() < g_cfg.nnetworks) fstore_clear_cursors();
	publish_bundle();
	radio_start();
	return 0;
}

void fnode_stop(void) {
	fstore_close();
}

void fnode_tick(uint32_t now_ms) {
	g_now_ms = now_ms;
	if (g_radio_on) fradio_poll(now_ms);
	for (int i = 0; i < FNODE_CLIENTS; i++) if (g_cl[i].used) deliver(&g_cl[i]);
	if (!g_expire_ms || (int32_t)(now_ms - g_expire_ms) >= 0) {
		g_expire_ms = now_ms + 3600 * 1000;
		if (plat_now()) fstore_expire(plat_now());
	}
}
