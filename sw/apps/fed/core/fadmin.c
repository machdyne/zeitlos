/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * fed's commands: fadmin.h; docs/fed.md, "Commands".
 *
 * A list is read from the running fed (LIST) and EDITED AS TEXT: an
 * entry added before the end of "nodes", one cut out, one field's value
 * replaced. Everything else -- the profile, the moderators, fields a
 * later version adds -- stays exactly as it was. Then it is checked as
 * members will check it (fnet_parse) and published through fed (PUB),
 * which signs it with the publisher key, if it holds it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "fadmin.h"
#include "fnode.h"
#include "fnet.h"
#include "fobj.h"
#include "fkeys.h"
#include "fstore.h"
#include "../../../common/zjson.h"
#include "../../../common/zplat.h"
#include "../../../ext/monocypher/monocypher.h"

static const fadmin_io_t *io;
static char g_js[FSTORE_REC_MAX + 1];			// the list's text, or fed.cfg's, or a record
static int g_len;
static zjson_tok_t *g_tok;
static int g_tokcap, g_nt;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
	char line[400];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	io->out(line, io->ctx);
}

static int request(const char *req, const uint8_t *payload, int plen, char *line, int lcap, uint8_t *data, int dcap) {
	int n = io->request(req, payload, plen, line, lcap, data, dcap, io->ctx);
	if (n < 0) say("fed: fed is not running -- start it first (%s)", io->how_to_start);
	return n;
}

// -- this node --

typedef struct { char id[65], sid[17], line[FKEYS_LINE + 1], algs[160]; } me_t;

// This node's id and key line: from the running fed, or made from the seed.
static bool whoami(me_t *m, bool need_fed) {
	char line[500];
	int n = io->request("KEY\n", NULL, 0, line, sizeof(line), NULL, 0, io->ctx);
	if (n >= 0 && !strncmp(line, "OK ", 3)) {
		char name[64];
		if (sscanf(line + 3, "%64s %16s %63s %135s %159s", m->id, m->sid, name, m->line, m->algs) == 5) return true;
		say("fed: the running fed is older than this command -- restart it (%s)", io->how_to_restart);
		return false;
	}
	if (need_fed) { say("fed: fed is not running -- start it first (%s)", io->how_to_start); return false; }
	uint8_t seed[32];
	if (!io->seed(seed, io->ctx)) { say("fed: no node key, and none could be made here"); return false; }
	fkeys_init(seed, io->slh, NULL);
	crypto_wipe(seed, sizeof(seed));
	fobj_hex(fkeys_id(), 32, m->id);
	fobj_short_id(fkeys_id(), m->sid);
	fkeys_line(m->line);
	{
		fbundle_t b;
		uint32_t bl;
		const uint8_t *bb = fkeys_bundle(&bl);
		int k = 0;
		m->algs[0] = 0;
		if (!fbundle_parse(bb, bl, &b))
			for (int i = 0; i < b.n; i++) k += snprintf(m->algs + k, sizeof(m->algs) - (size_t)k, "%s%s", k ? "," : "", b.k[i].name);
	}
	return true;
}

static bool read_cfg(fcfg_t *cfg) {
	char err[160];
	if (!io->read_cfg(g_js, sizeof(g_js), io->ctx)) { say("fed: cannot read fed.cfg"); return false; }
	if (!fnode_config(g_js, cfg, err, sizeof(err))) { say("fed: fed.cfg: %s", err); return false; }
	return true;
}

// -- the list's text --

static bool parse(void) {
	g_tok = fnet_tokens(&g_tokcap);
	g_nt = zjson_parse(g_js, (uint32_t)g_len, g_tok, (uint32_t)g_tokcap, NULL);
	return g_nt >= 1 && g_tok[0].type == ZJ_OBJECT;
}

// A field of an object, copied; "" if absent.
static void field(int obj, const char *k, char *out, int cap) {
	int f = zjson_get(g_js, g_tok, obj, k);
	out[0] = 0;
	if (f >= 0) zjson_str(g_js, &g_tok[f], out, (uint32_t)cap);
}

static int load_list(const char *net) {
	char req[80], line[200];
	snprintf(req, sizeof(req), "LIST %s\n", net);
	int n = request(req, NULL, 0, line, sizeof(line), (uint8_t *)g_js, FOBJ_PAYLOAD_MAX);
	if (n < 0) return -1;
	if (strncmp(line, "OK", 2)) { say("fed: %s", line); return -1; }
	g_len = n;
	g_js[n] = 0;
	if (n && !parse()) { say("fed: the current list does not parse"); return -1; }
	return n;
}

static int nodes_arr(void) { return g_len ? zjson_get(g_js, g_tok, 0, "nodes") : -1; }

// An entry by name, id or short id: its object's token, or -1.
static int find(const char *who) {
	int arr = nodes_arr(), t;
	if (arr < 0) return -1;
	t = arr + 1;
	for (uint32_t i = 0; i < g_tok[arr].size; i++, t = zjson_next(g_tok, t)) {
		char name[FNET_NAME_MAX + 2], id[70];
		field(t, "name", name, sizeof(name));
		field(t, "id", id, sizeof(id));
		if (!strcmp(name, who) || !strcmp(id, who) || (strlen(who) == 16 && !strncmp(id, who, 16))) return t;
	}
	return -1;
}

// Replace [a, b) with s: the text shifts in place.
static bool splice(uint32_t a, uint32_t b, const char *s) {
	int sl = (int)strlen(s), grow = sl - (int)(b - a);
	if (g_len + grow > FOBJ_PAYLOAD_MAX) { say("fed: the list would be over 16 KB"); return false; }
	memmove(g_js + b + grow, g_js + b, (size_t)(g_len - (int)b));
	memcpy(g_js + a, s, (size_t)sl);
	g_len += grow;
	g_js[g_len] = 0;
	return parse();
}

// A JSON string: what a name, sysop or address may hold needs only the
// quote and the backslash escaped (fnet refuses control characters).
static void jstr(char *o, int cap, const char *s) {
	int n = 0;
	o[n++] = '"';
	for (; *s && n < cap - 3; s++) {
		if (*s == '"' || *s == '\\') o[n++] = '\\';
		o[n++] = *s;
	}
	o[n++] = '"';
	o[n] = 0;
}

// One field of one entry set: its value replaced, or the field added.
static bool set_field(const char *who, const char *k, const char *v) {
	char q[160];
	int t = find(who), f;
	if (t < 0) return false;
	jstr(q, sizeof(q), v);
	if ((f = zjson_get(g_js, g_tok, t, k)) >= 0)
		return splice(g_tok[f].start - 1, g_tok[f].end + 1, q);		// the quotes too
	char add[200];
	snprintf(add, sizeof(add), ", \"%s\": %s", k, q);
	return splice(g_tok[t].end - 1, g_tok[t].end - 1, add);			// before its '}'
}

static bool add_entry(const char *idh, const char *pinh, const char *name) {
	char e[300];
	int arr = nodes_arr();
	if (arr < 0) return false;
	snprintf(e, sizeof(e), "%s{\"id\": \"%s\", \"keys\": \"%s\", \"name\": \"%s\"}", g_tok[arr].size ? ",\n  " : "\n  ", idh, pinh, name);
	return splice(g_tok[arr].end - 1, g_tok[arr].end - 1, e);			// before its ']'
}

static bool remove_entry(int t) {
	int arr = nodes_arr(), prev = -1, next = -1, u = arr + 1;
	for (uint32_t i = 0; i < g_tok[arr].size; i++, u = zjson_next(g_tok, u)) {
		if (u == t) { if (i + 1 < g_tok[arr].size) next = zjson_next(g_tok, u); break; }
		prev = u;
	}
	if (prev >= 0) return splice(g_tok[prev].end, g_tok[t].end, "");
	if (next >= 0) return splice(g_tok[t].start, g_tok[next].start, "");
	return splice(g_tok[t].start, g_tok[t].end, "");
}

// Checked as members will check it, then published through fed.
static int publish(const char *net) {
	char err[160], req[160], line[300];
	fnet_list_t *check = fnet_scratch();
	if (fnet_parse(net, (const uint8_t *)g_js, (uint32_t)g_len, check, err, sizeof(err))) {
		say("fed: the list would be refused: %s -- nothing published", err);
		return 1;
	}
	int n = check->n;
	snprintf(req, sizeof(req), "PUB %s/nodes fed.nodes json state list %d\n", net, g_len);
	if (request(req, (const uint8_t *)g_js, g_len, line, sizeof(line), NULL, 0) < 0) return 1;
	if (strncmp(line, "OK", 2)) { say("fed: fed refused it: %s", line); return 1; }
	say("published: %s now has %d node%s", net, n, n == 1 ? "" : "s");
	return 0;
}

// Checked as members will check it, and nothing more.
static int check_only(const char *net) {
	char err[160];
	fnet_list_t *check = fnet_scratch();
	if (fnet_parse(net, (const uint8_t *)g_js, (uint32_t)g_len, check, err, sizeof(err))) {
		say("fed: the list would be refused: %s", err);
		return 1;
	}
	say("ok: %s can be added", net);
	return 0;
}

// A key line given as words: one, or (a wrapped copy pasted on a command
// line) several, joined until a whole line is read. The index after it,
// or -1.
static int key_words(const char *first, int argc, char **argv, int next, uint8_t id[32], uint8_t pin[32]) {
	char b[FKEYS_LINE + 80];
	snprintf(b, sizeof(b), "%s", first);
	while (!fkeys_line_parse(b, id, pin)) {
		if (next >= argc || strchr(argv[next], '=') || strlen(b) + strlen(argv[next]) + 1 >= sizeof(b)) return -1;
		strcat(b, argv[next++]);
	}
	return next;
}

// key=, sysop=, addr=, name= words: each set on the entry `who`.
static bool fields(const char *who, int argc, char **argv, int from) {
	char name[FNET_NAME_MAX + 2];
	snprintf(name, sizeof(name), "%s", who);
	for (int i = from; i < argc; i++) {
		const char *eq = strchr(argv[i], '=');
		char k[8];
		if (!eq || eq - argv[i] > 6) { say("fed: '%s' -- sysop=NAME, addr=HOST:PORT, name=NAME, key=KEY-LINE", argv[i]); return false; }
		snprintf(k, sizeof(k), "%.*s", (int)(eq - argv[i]), argv[i]);
		if (!strcmp(k, "key")) {
			uint8_t id[32], pin[32];
			char idh[65], pinh[65], cur[70];
			int nx = key_words(eq + 1, argc, argv, i + 1, id, pin);
			if (nx < 0) { say("fed: '%s' is not a key line (zfed2:...)", eq + 1); return false; }
			i = nx - 1;
			fobj_hex(id, 32, idh);
			fobj_hex(pin, 32, pinh);
			field(find(name), "id", cur, sizeof(cur));
			if (strcmp(cur, idh)) { say("fed: that key line is another node's (its id differs)"); return false; }
			if (!set_field(name, "keys", pinh)) return false;
			continue;
		}
		if (strcmp(k, "sysop") && strcmp(k, "addr") && strcmp(k, "name")) { say("fed: '%s' -- sysop=NAME, addr=HOST:PORT, name=NAME, key=KEY-LINE", argv[i]); return false; }
		if (!strcmp(k, "name") && !fnet_name_ok(eq + 1)) { say("fed: '%s': a name is 1-32 of a-z 0-9 -", eq + 1); return false; }
		if (!strcmp(k, "name") && find(eq + 1) >= 0) { say("fed: %s is on the list already", eq + 1); return false; }
		if (!set_field(name, k, eq + 1)) return false;
		if (!strcmp(k, "name")) snprintf(name, sizeof(name), "%s", eq + 1);	// found by its new name next
	}
	return true;
}

// The network to work on: named, or the only one.
static int pick(const fcfg_t *cfg, const char *want) {
	if (want) {
		for (int i = 0; i < cfg->nnetworks; i++) if (!strcmp(cfg->networks[i].name, want)) return i;
		say("fed: fed.cfg has no network called %s", want);
		return -1;
	}
	if (cfg->nnetworks == 1) return 0;
	say("fed: fed.cfg names %d networks -- say which: --network NAME", cfg->nnetworks);
	return -1;
}

// -- fed.cfg: the network: line replaced, or added --

static bool set_network_line(const char *net, const char *key) {
	static char out[sizeof(g_js) + 200];
	int o = 0;
	bool done = false;
	if (!io->read_cfg(g_js, sizeof(g_js), io->ctx)) { say("fed: cannot read fed.cfg"); return false; }
	for (char *l = g_js, *next; l && *l; l = next) {
		next = strchr(l, '\n');
		if (next) *next++ = 0;
		char *s = l, name[40];
		while (*s == ' ' || *s == '\t') s++;
		if (!strncmp(s, "network:", 8) && sscanf(s + 8, "%39s", name) == 1 && !strcmp(name, net)) {
			o += snprintf(out + o, sizeof(out) - (size_t)o, "network: %s %s\n", net, key);
			done = true;
		} else o += snprintf(out + o, sizeof(out) - (size_t)o, "%s\n", l);
	}
	if (!done) o += snprintf(out + o, sizeof(out) - (size_t)o, "network: %s %s\n", net, key);
	{
		static fcfg_t c2;
		char err[160];
		if (!fnode_config(out, &c2, err, sizeof(err))) { say("fed: fed.cfg would be wrong: %s -- not changed", err); return false; }
	}
	if (!io->write_cfg(out, io->ctx)) { say("fed: cannot write fed.cfg"); return false; }
	return true;
}

// -- the commands --

bool fadmin_is_command(const char *word) {
	static const char *const cmds[] = { "key", "nodes", "add", "set", "remove", "publisher", "trust", "list" };
	for (unsigned i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) if (!strcmp(word, cmds[i])) return true;
	return false;
}

static void fingerprint(const char *sid, char out[24]) {
	snprintf(out, 24, "%.4s %.4s %.4s %.4s", sid, sid + 4, sid + 8, sid + 12);
}

int fadmin(const fadmin_io_t *the_io, const char *network, int argc, char **argv) {
	static fcfg_t cfg;
	static me_t m;
	const char *cmd = argv[0];
	char fp[24];
	io = the_io;

	if (!strcmp(cmd, "key")) {
		if (!whoami(&m, false)) return 1;
		fingerprint(m.sid, fp);
		say("This node's key line -- public: give it to a network's publisher:");
		say("%s", m.line);
		say("Fingerprint: %s", fp);
		say("Algorithms:  %s", m.algs);
		say("(Its private key -- the seed all its keys are made from -- is %s: never share it; back it up.)", io->private_key_where);
		return 0;
	}

	if (!strcmp(cmd, "publisher")) {
		uint8_t seed[48], pk[32], sk[64];
		char hx[97], pkh[65];
		if (argc != 2 || strcmp(argv[1], "keygen")) { say("usage: fed publisher keygen"); return 2; }
		plat_random(seed, sizeof(seed));
		fobj_hex(seed, 48, hx);
		say("making a publisher key (SLH-DSA-SHA2-128s) -- on a board without the SHA-256 block, minutes");
		fkeys_publisher(seed, pk, sk);
		crypto_wipe(seed, sizeof(seed));
		crypto_wipe(sk, sizeof(sk));
		if (!io->write_secret("publisher.key", hx, io->ctx)) {
			crypto_wipe(hx, sizeof(hx));
			say("fed: publisher.key is there already, or could not be written -- nothing changed");
			return 1;
		}
		crypto_wipe(hx, sizeof(hx));
		fobj_hex(pk, 32, pkh);
		say("publisher.key made. Its public key -- every member's fed.cfg trusts it:");
		say("slh-dsa-sha2-128s:%s", pkh);
		say("On this node: fed trust NETWORK slh-dsa-sha2-128s:%s", pkh);
		say("Back publisher.key up offline. If it is ever lost or stolen, make a new one, publish its key");
		say("on a channel members trust (a website, the repository), and each sysop runs `fed trust`.");
		return 0;
	}

	if (!strcmp(cmd, "trust")) {
		const char *net = argc == 3 ? argv[1] : NULL, *key = argc == 3 ? argv[2] : NULL;
		char req[300], line[300];
		int had;
		if (!net || !fnet_name_ok(net) || !strchr(key, ':')) { say("usage: fed trust NETWORK slh-dsa-sha2-128s:<publisher key>"); return 2; }
		// the current list, under the key trusted until now: carried over,
		// if this node holds the new key (it publishes the network)
		snprintf(req, sizeof(req), "LIST %s\n", net);
		had = io->request(req, NULL, 0, line, sizeof(line), (uint8_t *)g_js, FOBJ_PAYLOAD_MAX, io->ctx);
		if (had < 0 || strncmp(line, "OK", 2)) had = 0;
		static char carried[FOBJ_PAYLOAD_MAX + 1];
		memcpy(carried, g_js, (size_t)had);
		if (!set_network_line(net, key)) return 1;
		say("fed.cfg: %s's lists now count only when signed by %s", net, key);
		snprintf(req, sizeof(req), "TRUST %s %s\n", net, key);
		if (io->request(req, NULL, 0, line, sizeof(line), NULL, 0, io->ctx) < 0) {
			say("fed is not running: it takes the key when it starts (%s)", io->how_to_start);
			return 0;
		}
		if (strncmp(line, "OK", 2)) { say("fed: %s -- restart it (%s)", line, io->how_to_restart); return 1; }
		say("fed takes it now: lists under any other key no longer count; its peers are asked for everything again");
		if (had > 0) {
			memcpy(g_js, carried, (size_t)had);
			g_len = had;
			g_js[had] = 0;
			if (parse()) {
				snprintf(req, sizeof(req), "PUB %s/nodes fed.nodes json state list %d\n", net, g_len);
				if (io->request(req, (const uint8_t *)g_js, g_len, line, sizeof(line), NULL, 0, io->ctx) >= 0 && !strncmp(line, "OK", 2))
					say("this node holds the new key: %s's list published again under it, unchanged", net);
			}
		}
		return 0;
	}

	if (!read_cfg(&cfg)) return 1;
	if (!cfg.nnetworks) { say("fed: fed.cfg follows no network (a line: network: NAME slh-dsa-sha2-128s:PUBLISHER-KEY)"); return 1; }

	if (!strcmp(cmd, "list")) {
		char req[80], line[200];
		if (argc == 3 && !strcmp(argv[1], "load")) {
			int n = io->read_file(argv[2], (uint8_t *)g_js, sizeof(g_js), io->ctx);
			if (n <= 0) { say("fed: cannot read %s", argv[2]); return 1; }
			snprintf(req, sizeof(req), "LOAD %d\n", n);
			if (request(req, (const uint8_t *)g_js, n, line, sizeof(line), NULL, 0) < 0) return 1;
			say("%s", !strncmp(line, "OK", 2) ? "the list is taken" : line);
			return strncmp(line, "OK", 2) ? 1 : 0;
		}
		if (argc == 4 && !strcmp(argv[1], "publish")) {
			// a list written by hand -- its profile, its moderators: checked
			// as members will check it, then signed and published
			int pi = pick(&cfg, argv[2]);
			if (pi < 0) return 1;
			g_len = io->read_file(argv[3], (uint8_t *)g_js, FOBJ_PAYLOAD_MAX + 1, io->ctx);
			if (g_len <= 0 || g_len > FOBJ_PAYLOAD_MAX) { say("fed: cannot read %s, or over 16 KB", argv[3]); return 1; }
			g_js[g_len] = 0;
			return publish(cfg.networks[pi].name);
		}
		int ni = argc == 4 && !strcmp(argv[1], "save") ? pick(&cfg, argv[2]) : -2;
		if (ni == -2) { say("usage: fed list save NETWORK FILE | fed list load FILE | fed list publish NETWORK FILE"); return 2; }
		if (ni < 0) return 1;
		snprintf(req, sizeof(req), "RECORD %s\n", cfg.networks[ni].name);
		int n = request(req, NULL, 0, line, sizeof(line), (uint8_t *)g_js, sizeof(g_js));
		if (n < 0) return 1;
		if (strncmp(line, "OK", 2) || !n) { say("fed: %s", n ? line : "no list yet"); return 1; }
		if (!io->write_file(argv[3], (const uint8_t *)g_js, n, io->ctx)) { say("fed: cannot write %s", argv[3]); return 1; }
		say("%s's list, signed, in %s (%d bytes): `fed list load` it on a node the radio alone reaches", cfg.networks[ni].name, argv[3], n);
		return 0;
	}

	if (!strcmp(cmd, "nodes")) {
		if (!whoami(&m, true)) return 1;
		for (int i = 0; i < cfg.nnetworks; i++) {
			const char *net = cfg.networks[i].name;
			char pkh[65];
			if (network && strcmp(network, net)) continue;
			if (load_list(net) < 0) return 1;
			int arr = nodes_arr(), n = arr >= 0 ? (int)g_tok[arr].size : 0;
			fobj_hex(cfg.networks[i].publisher, 32, pkh);
			say("%s -- %d node%s; its lists are signed by %s:%.16s...", net, n, n == 1 ? "" : "s", cfg.networks[i].alg, pkh);
			if (!n) { say("  (no list yet: `fed add NAME KEY-LINE`, where publisher.key is)"); continue; }
			say("  %-20s %-17s %-16s %s", "name", "short id", "sysop", "address");
			int t = arr + 1;
			for (int k = 0; k < n; k++, t = zjson_next(g_tok, t)) {
				char name[FNET_NAME_MAX + 2], sysop[FNET_SYSOP_MAX + 2], addr[FNET_ADDR_MAX + 2], id[70];
				field(t, "name", name, sizeof(name));
				field(t, "sysop", sysop, sizeof(sysop));
				field(t, "addr", addr, sizeof(addr));
				field(t, "id", id, sizeof(id));
				say("  %-20s %-17.16s %-16s %s%s", name[0] ? name : "-", id, sysop[0] ? sysop : "-", addr[0] ? addr : "-",
					!strcmp(id, m.id) ? "   (this node)" : "");
			}
		}
		return 0;
	}

	int ni = pick(&cfg, network);
	if (ni < 0) return 1;
	const char *net = cfg.networks[ni].name;
	if (load_list(net) < 0) return 1;

	if (!strcmp(cmd, "add") || !strcmp(cmd, "check-add")) {
		// check-add: everything add checks, and the list it would make
		// checked as members will -- and nothing published (a BBS's join
		// form: a request reaches the sysop only if adding it would work)
		bool dry = !strcmp(cmd, "check-add");
		uint8_t id[32], pin[32];
		char idh[65], pinh[65];
		if (argc < 3) { say("usage: fed add NAME KEY-LINE [sysop=NAME] [addr=HOST:PORT]"); return 2; }
		const char *name = argv[1];
		if (!fnet_name_ok(name)) { say("fed: '%s': a name is 1-32 of a-z 0-9 -", name); return 1; }
		int after = key_words(argv[2], argc, argv, 3, id, pin);
		if (after < 0) { say("fed: '%s' is not a key line: zfed2:<id>:<pin>, from `fed key` on that node", argv[2]); return 1; }
		fobj_hex(id, 32, idh);
		fobj_hex(pin, 32, pinh);
		if (find(name) >= 0) { say("fed: %s is on the list already -- `fed set %s ...` to change it", name, name); return 1; }
		int dup = find(idh);
		if (dup >= 0) { char other[FNET_NAME_MAX + 2]; field(dup, "name", other, sizeof(other)); say("fed: that node is on the list already, as %s", other[0] ? other : "a node with no name"); return 1; }
		// a network's first list: this node on it, first
		if (!g_len) {
			char mypin[65];
			if (!whoami(&m, true)) return 1;
			const char *self = cfg.name[0] && fnet_name_ok(cfg.name) ? cfg.name : m.sid;
			memcpy(mypin, m.line + 71, 64);
			mypin[64] = 0;
			g_len = snprintf(g_js, sizeof(g_js), "{\"network\": \"%s\",\n \"nodes\": [\n  {\"id\": \"%s\", \"keys\": \"%s\", \"name\": \"%s\"}]}\n",
				net, m.id, mypin, self);
			if (!parse()) return 1;
			if (!dry) say("%s's first list: this node on it too, as %s", net, self);
			if (!strcmp(idh, m.id)) return fields(self, argc, argv, after) ? (dry ? check_only(net) : publish(net)) : 2;
		}
		if (!add_entry(idh, pinh, name) || !fields(name, argc, argv, after)) return 2;
		return dry ? check_only(net) : publish(net);
	}
	if (!strcmp(cmd, "set")) {
		if (argc < 3) { say("usage: fed set NAME [sysop=NAME] [addr=HOST:PORT] [name=NEW] [key=KEY-LINE]"); return 2; }
		if (find(argv[1]) < 0) { say("fed: no node %s on %s's list", argv[1], net); return 1; }
		if (!fields(argv[1], argc, argv, 2)) return 2;
		return publish(net);
	}
	if (!strcmp(cmd, "remove")) {
		if (argc < 2) { say("usage: fed remove NAME"); return 2; }
		int t = find(argv[1]);
		char id[70], name[FNET_NAME_MAX + 2];
		if (t < 0) { say("fed: no node %s on %s's list", argv[1], net); return 1; }
		field(t, "id", id, sizeof(id));
		field(t, "name", name, sizeof(name));
		say("removing %s from %s", name[0] ? name : id, net);
		if (!remove_entry(t)) return 1;
		return publish(net);
	}
	say("fed: '%s'? -- key, nodes, add, set, remove, publisher keygen, trust, list save|load|publish", cmd);
	return 2;
}
