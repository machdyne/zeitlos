/*
 * Host test for sw/apps/fed/core/fnode.c: the configuration and the
 * rate limits. (Sessions and the local interface: test_fsess.c and
 * live_fed.py.)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../core/fnode.h"
#include "../core/fstore.h"
#include "../core/fobj.h"
#include "../core/fkeys.h"

// A node list on `topic`, its payload `js`, under publisher key pk (its
// origin) and signed with sk, into the store.
static void put_list_on(const char *topic, const uint8_t pk[32], const uint8_t sk[64], const char *js, uint64_t t) {
	static uint8_t buf[FSTORE_REC_MAX], sig[7856];
	fobj_t o;
	fsigs_t sg;
	uint32_t pos;
	memset(&o, 0, sizeof(o));
	memset(&sg, 0, sizeof(sg));
	snprintf(o.topic, sizeof(o.topic), "%s", topic);
	snprintf(o.type, sizeof(o.type), "fed.nodes");
	snprintf(o.key, sizeof(o.key), "list");
	o.format = FOBJ_JSON; o.kind = FOBJ_STATE; o.time = t; o.seq = t; o.len = (uint32_t)strlen(js);
	memcpy(o.origin, pk, 32);
	int n = fobj_make(&o, (const uint8_t *)js, buf, sizeof(buf));
	fkeys_publisher_sign(sk, pk, o.id, sig);
	fsig_add(&sg, "slh-dsa-sha2-128s", sig, 7856);
	n += fsig_write(&sg, buf + n, sizeof(buf) - (uint32_t)n);
	fstore_put(buf, (uint32_t)n, 0, &pos);
}
static uint8_t g_ppk[32], g_psk[64];
static void put_list(const char *js, uint64_t t) { put_list_on("t/nodes", g_ppk, g_psk, js, t); }

// A node, from a seed: its id, and the pin of its keys.
typedef struct { uint8_t id[32], pin[32]; char hid[65], hpin[65], line[136]; } who_t;
static void who(who_t *w, uint8_t fill) {
	uint8_t seed[32];
	memset(seed, fill, 32);
	fkeys_init(seed, false, NULL);
	memcpy(w->id, fkeys_id(), 32);
	memcpy(w->pin, fkeys_pin(), 32);
	fobj_hex(w->id, 32, w->hid);
	fobj_hex(w->pin, 32, w->hpin);
	fkeys_line(w->line);
}

static bool fake_resolve(const char *host, char *ip, int cap) {
	if (!strcmp(host, "localhost")) { snprintf(ip, (size_t)cap, "127.0.0.2"); return true; }
	if (!strcmp(host, "127.0.0.1")) { snprintf(ip, (size_t)cap, "127.0.0.1"); return true; }
	return false;
}


extern int plat_quiet;
static int checks, fails;
#define CK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define K1 "6a1f000000000000000000000000000000000000000000000000000000000001"
#define K2 "91d2000000000000000000000000000000000000000000000000000000000002"
#define L1 "zfed2:" K1 ":" K2
#define L2 "zfed2:" K2 ":" K1
#define PUBK "slh-dsa-sha2-128s:" K1

int main(void) {
	fcfg_t c;
	char err[120];
	plat_quiet = 1;

	// -- the configuration --
	CK(fnode_config("name: machdyne   # a comment\nlisten: 9070\npoll_minutes: 15\n"
		"peer: " L1 " bbs.machdyne.com:9070\npeer: " L2 " max=700\n"
		"subscribe: timeless/forum/*; timeless/nodes\nretain: 90d; timeless/door/*=30d\n"
		"network: timeless " PUBK "\nblock: " K2 "\n", &c, err, sizeof(err)), "the example from docs/fed.md: %s", err);
	CK(!strcmp(c.name, "machdyne") && c.listen == 9070 && c.poll_s == 900, "name, listen, poll");
	CK(c.npeers == 2 && !strcmp(c.peers[0].host, "bbs.machdyne.com") && c.peers[0].port == 9070 &&
		c.peers[0].id[0] == 0x6a && c.peers[0].pin[0] == 0x91, "an outbound peer, by its key line");
	CK(!c.peers[1].host[0] && c.peers[1].max_object == 700, "an inbound peer, behind a small link");
	CK(!strcmp(c.wants, "timeless/forum/*\ntimeless/nodes"), "subscribe: the patterns");
	CK(c.retain_default == 90 * 86400 && c.nretain == 1 && c.retain[0].secs == 30 * 86400 &&
		!strcmp(c.retain[0].pat, "timeless/door/*"), "retain: the default and a pattern");
	CK(c.nblocked == 1, "block");
	CK(c.nnetworks == 1 && !strcmp(c.networks[0].name, "timeless") && c.networks[0].publisher[0] == 0x6a &&
		!strcmp(c.networks[0].alg, "slh-dsa-sha2-128s"), "network: its name and its publisher key");
	CK(!fnode_config("network: Time " PUBK "\n", &c, err, sizeof(err)), "a network name with capitals: refused");
	CK(!fnode_config("network: timeless\n", &c, err, sizeof(err)), "a network without its publisher key: refused");
	CK(!fnode_config("network: timeless " K1 "\n", &c, err, sizeof(err)), "a publisher key without its algorithm: refused");
	CK(!fnode_config("network: timeless ed25519:" K1 "\n", &c, err, sizeof(err)) && strstr(err, "publisher key algorithm"),
		"a publisher key of an algorithm not for lists: refused (%s)", err);
	CK(!fnode_config("network: timeless " PUBK "\nnetwork: timeless " PUBK "\n", &c, err, sizeof(err)) && strstr(err, "line 2") &&
		strstr(err, "here already"), "two networks with one name: refused -- they would share topics (%s)", err);
	CK(!fnode_config("peer: " L1 " trusted-relay\n", &c, err, sizeof(err)), "trusted-relay: gone -- refused");
	CK(!fnode_config("peer: 12345\n", &c, err, sizeof(err)) && strstr(err, "line 1"), "not a key line: refused, with the line (%s)", err);
	CK(!fnode_config("peer: " K1 "\n", &c, err, sizeof(err)), "a bare id, not a key line: refused");
	CK(!fnode_config("name: x\npeer: " L1 " host\n", &c, err, sizeof(err)) && strstr(err, "line 2"), "host without a port (%s)", err);
	CK(!fnode_config("colour: blue\n", &c, err, sizeof(err)) && strstr(err, "unknown"), "an unknown key (%s)", err);
	CK(!fnode_config("retain: forever\n", &c, err, sizeof(err)), "a duration that is not one");
	CK(fnode_config("radio: port=301 channel=2 max=1500 pace=3000\n", &c, err, sizeof(err)) && c.radio &&
		c.radio_port == 301 && c.radio_channel == 2 && c.radio_max == 1500 && c.radio_pace_ms == 3000, "a radio link (%s)", err);
	CK(!fnode_config("radio: port=255\n", &c, err, sizeof(err)) && !fnode_config("radio: max=9000\n", &c, err, sizeof(err)) &&
		!fnode_config("radio: fast\n", &c, err, sizeof(err)), "a radio: a Meshtastic port, over 4 KB, not key=value -- refused");

	// -- rate limits: each failure from an address doubles its wait --
	{
		char dir[64], cmd[300];
		snprintf(dir, sizeof(dir), "/tmp/fnode-test-%d", (int)getpid());
		snprintf(cmd, sizeof(cmd), "mkdir -p %s && printf 'name: t\\nlisten: 1\\n' > %s/fed.cfg", dir, dir);
		if (system(cmd)) return 1;
		uint8_t seed[32] = { 1 };
		CK(fnode_start(dir, seed, 0, err, sizeof(err)) == 0, "a node starts: %s", err);
		uint32_t t = 1000000;
		CK(fnode_admit("10.0.0.9", t), "a new address is admitted");
		for (int i = 1; i <= 3; i++) {
			fsess_t *s = fnode_session(false, -1, "10.0.0.9", t);
			fnode_session_end(s, t);			// ends before a handshake: a failure
		}
		// three failures: the next is 2^3 = 8 s away
		CK(!fnode_admit("10.0.0.9", t + 7000), "after three failures: refused 7 s later");
		CK(fnode_admit("10.0.0.9", t + 8000), "and admitted after 8 s");
		CK(fnode_admit("10.0.0.10", t + 1), "another address is not affected");
		fsess_t *a = fnode_session(false, -1, "x", t), *b = fnode_session(false, -1, "y", t), *d = fnode_session(false, -1, "z", t);
		CK(a && b && d && !fnode_session(false, -1, "w", t), "three sessions at most, then none");
		fnode_session_end(a, t); fnode_session_end(b, t); fnode_session_end(d, t);
		fnode_stop();
		snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
		if (system(cmd)) return 1;
	}
	// -- networks: membership from lists signed by the publisher key --
	{
		char dir[64], cmd[600], js[2400];
		static who_t me_, m, q, z, w, v, y, x;
		uint8_t pseed[48];
		memset(pseed, 0x50, 48); fkeys_publisher(pseed, g_ppk, g_psk);		// the publisher key
		who(&m, 0x51);			// a member, with an IP address
		who(&q, 0x52);			// a member by the sysop's config
		who(&z, 0x53);			// listed, but blocked here
		who(&w, 0x54);			// listed with a host name
		who(&v, 0x55);			// listed with a name that does not resolve
		who(&y, 0x56);			// a member of network u only
		who(&x, 0x77);			// nobody
		who(&me_, 9);			// this node
		char hp[65];
		fobj_hex(g_ppk, 32, hp);
		snprintf(dir, sizeof(dir), "/tmp/fnode-net-%d", (int)getpid());
		snprintf(cmd, sizeof(cmd), "mkdir -p %s && printf 'name: n\\nnetwork: t slh-dsa-sha2-128s:%s\\nnetwork: u slh-dsa-sha2-128s:%s\\n"
			"member: %s\\nblock: %s\\n' > %s/fed.cfg", dir, hp, hp, q.hid, z.hid, dir);
		if (system(cmd)) return 1;
		uint8_t s[32];
		memset(s, 9, 32);
		fnode_set_resolver(fake_resolve);
		CK(fnode_start(dir, s, 0, err, sizeof(err)) == 0, "a node in network t: %s", err);
		CK(!memcmp(fnode_id(), me_.id, 32), "its id, from its seed");
		CK(!fnode_origin_ok(m.id, "t/forum"), "before any list: a stranger to t");
		snprintf(js, sizeof(js), "{\"network\":\"t\",\"nodes\":[{\"id\":\"%s\",\"keys\":\"%s\",\"addr\":\"127.0.0.1:1\"},"
			"{\"id\":\"%s\",\"keys\":\"%s\"},{\"id\":\"%s\",\"keys\":\"%s\",\"addr\":\"localhost:2\"},"
			"{\"id\":\"%s\",\"keys\":\"%s\",\"addr\":\"nowhere:3\"}]}", m.hid, m.hpin, z.hid, z.hpin, w.hid, w.hpin, v.hid, v.hpin);
		put_list(js, 100);
		char ju[300];
		snprintf(ju, sizeof(ju), "{\"network\":\"u\",\"nodes\":[{\"id\":\"%s\",\"keys\":\"%s\"}]}", y.hid, y.hpin);
		put_list_on("u/nodes", g_ppk, g_psk, ju, 100);
		CK(fnode_reload_lists() == 2, "both lists load");
		CK(fnode_origin_ok(y.id, "u/forum") && !fnode_origin_ok(y.id, "t/forum"),
			"a member of u only: on u's topics, not on t's");
		CK(fnode_origin_ok(y.id, "fed/other/9"), "and on fed/ topics, as a member of a network");
		CK(fnode_origin_ok(m.id, "t/forum") && fnode_origin_ok(m.id, "t/forum/sub"), "a member, on its network's topics");
		CK(!fnode_origin_ok(x.id, "t/forum"), "a stranger, not");
		CK(fnode_origin_ok(q.id, "t/forum"), "a member by the sysop's config, too");
		CK(fnode_origin_ok(m.id, "fed/other/1") && !fnode_origin_ok(x.id, "fed/other/1"), "fed/ topics: members of a network, only");
		{
			// a node's keys: from that node, no other
			char msid[17], ysid[17], t1[40], t2[40];
			fobj_short_id(m.id, msid);
			fobj_short_id(y.id, ysid);
			snprintf(t1, sizeof(t1), "fed/node/%s", msid);
			snprintf(t2, sizeof(t2), "fed/node/%s", ysid);
			CK(fnode_origin_ok(m.id, t1) && !fnode_origin_ok(y.id, t1) && !fnode_origin_ok(m.id, t2) &&
				!fnode_origin_ok(m.id, "fed/node/1"), "fed/node/<short id>: its own node only -- not another member, not a made-up id");
		}
		CK(fnode_origin_ok(g_ppk, "t/nodes") && !fnode_origin_ok(m.id, "t/nodes"), "the list's topic: under the publisher key only");
		CK(!fnode_origin_ok(g_ppk, "t/forum"), "the publisher key elsewhere: not a node, so nothing");
		CK(!fnode_origin_ok(z.id, "t/forum"), "listed, but blocked here: out");
		CK(fnode_connect_ok(m.id, "127.0.0.1") && !fnode_connect_ok(m.id, "10.0.0.9"), "the address check: from its listed address only");
		CK(fnode_connect_ok(w.id, "127.0.0.2") && !fnode_connect_ok(w.id, "127.0.0.1"), "a listed host name, resolved");
		CK(fnode_connect_ok(v.id, "1.2.3.4"), "a name that does not resolve: the address not checked, the id still is");
		CK(!fnode_connect_ok(x.id, "127.0.0.1") && fnode_connect_ok(q.id, "9.9.9.9"), "a stranger: no; a configured member: no address to check");
		// a broken newer list: refused whole, the previous stands
		snprintf(js, sizeof(js), "{\"network\":\"t\",\"nodes\":[{\"id\":\"%s\",\"keys\":\"%s\"},{\"id\":\"%s\",\"keys\":\"%s\"}]}",
			w.hid, w.hpin, w.hid, v.hpin);
		put_list(js, 200);
		fnode_reload_lists();
		CK(fnode_origin_ok(m.id, "t/forum"), "a list with a duplicate id: refused, the previous one stands");
		// a list under another key changes nothing
		{
			uint8_t os[48], opk[32], osk[64];
			memset(os, 0x66, 48); fkeys_publisher(os, opk, osk);
			snprintf(js, sizeof(js), "{\"network\":\"t\",\"nodes\":[]}");
			put_list_on("t/nodes", opk, osk, js, 300);
			fnode_reload_lists();
			CK(fnode_origin_ok(m.id, "t/forum"), "a newer list under a key this node does not trust: ignored");
		}
		// the next good list, without the member
		snprintf(js, sizeof(js), "{\"network\":\"t\",\"nodes\":[{\"id\":\"%s\",\"keys\":\"%s\"}]}", w.hid, w.hpin);
		put_list(js, 400);
		fnode_reload_lists();
		CK(!fnode_origin_ok(m.id, "t/forum") && fnode_origin_ok(w.id, "t/forum"), "taken off the list: out");
		// this node may not publish what no node would take from it
		{
			int id = fnode_client_open();
			const uint8_t *p;
			const char *r1 = "PUB t/nodes fed.nodes json state list 2\n{}";
			fnode_client_input(id, (const uint8_t *)r1, (uint32_t)strlen(r1));
			uint32_t n = fnode_client_output(id, &p);
			CK(n > 3 && !memcmp(p, "ERR", 3) && memmem(p, n, "publisher key", 13), "PUB of a list, without the publisher key: ERR");
			fnode_client_consumed(id, n);
			const char *rk = "KEY\n";
			fnode_client_input(id, (const uint8_t *)rk, (uint32_t)strlen(rk));
			n = fnode_client_output(id, &p);
			char want[300];
			snprintf(want, sizeof(want), "OK %s %.16s n %s ed25519,ml-dsa-65,ml-kem-1024\n", me_.hid, me_.hid, me_.line);
			CK(n == strlen(want) && !memcmp(p, want, n), "KEY: this node's id, short id, name, key line and algorithms");
			fnode_client_consumed(id, n);
			const char *r3 = "COST ml-dsa-65\nCOST slh-dsa-sha2-128s\n";
			fnode_client_input(id, (const uint8_t *)r3, (uint32_t)strlen(r3));
			n = fnode_client_output(id, &p);
			CK(n == 22 && !memcmp(p, "OK 5 sign\nOK 0 nosign\n", 22), "COST: ML-DSA a few seconds on a board; SLH-DSA not offered here");
			fnode_client_consumed(id, n);
			fnode_client_close(id);
		}
		// a person at a terminal (`port fed0` in term: Enter is \r)
		{
			static char got[4096];
			uint32_t gl = 0, n;
			const uint8_t *p;
			int id = fnode_client_open();
			#define TYPE(s) do { fnode_client_input(id, (const uint8_t *)(s), (uint32_t)strlen(s)); \
				while ((n = fnode_client_output(id, &p)) > 0 && gl + n < sizeof(got)) { memcpy(got + gl, p, n); gl += n; fnode_client_consumed(id, n); } \
				got[gl] = 0; } while (0)
			TYPE("K"); TYPE("E"); TYPE("Y"); TYPE("\r");
			CK(strstr(got, "KEY\r\n") && strstr(got, "OK ") && strstr(got, "ml-kem-1024\r\n"),
				"a terminal: typing echoed, Enter a line end, the answer in \\r\\n lines");
			gl = 0;
			TYPE("KEYZ\x7f\r");
			CK(strstr(got, "KEYZ\b \b\r\n") && strstr(got, "OK "), "Backspace takes a typo back, and the command works");
			gl = 0;
			TYPE("KEY\r\n");
			CK(strstr(got, "KEY\r\nOK ") && !strstr(got, "ERR"), "a whole line pasted at once: echoed; \\r\\n one line end");
			fnode_client_close(id);
			// a program stays a program, even with a \r in a payload later
			id = fnode_client_open();
			gl = 0;
			TYPE("KEY\n");
			TYPE("PUB t/x t text log - 3\na\rb");
			CK(!strstr(got, "KEY\r\n") && strstr(got, "ml-kem-1024\n") && !strstr(got, "\r\n"),
				"a program: no echo, \\n line ends -- a \\r in its payload changes nothing");
			fnode_client_close(id);
			#undef TYPE
		}
		// SUB with a topic's history (a forum newly carried): the older
		// objects on it first, then HIST END, then the stream as ever
		{
			char seq[400];
			uint32_t last = 0;
			int id = fnode_client_open();
			const uint8_t *p;
			uint32_t n;
			// feed a request; read what comes, acking each object; the
			// topics of the objects in order, and HIST END, into seq
			#define RUN(req) do { if ((req)[0]) fnode_client_input(id, (const uint8_t *)(req), (uint32_t)strlen(req)); \
				seq[0] = 0; \
				for (int guard = 0; guard < 400; guard++) { \
					fnode_tick(0); \
					if ((n = fnode_client_output(id, &p)) == 0) break; \
					static char buf[20000]; memcpy(buf, p, n); buf[n] = 0; fnode_client_consumed(id, n); \
					char *q = buf; \
					while (*q) { \
						if (!strncmp(q, "HIST END\n", 9)) { strcat(seq, "END "); q += 9; continue; } \
						if (!strncmp(q, "OBJ ", 4)) { \
							unsigned pos, len; sscanf(q + 4, "%u %u", &pos, &len); \
							char *nl = strchr(q, '\n'); char *t = strstr(nl, "topic: t/forum/"); \
							if (t && t < nl + 1 + len) { char w[4] = { t[15], ' ', 0, 0 }; strcat(seq, w); } \
							char ack[32]; snprintf(ack, sizeof(ack), "ACK %u\n", pos); last = pos; \
							fnode_client_input(id, (const uint8_t *)ack, (uint32_t)strlen(ack)); \
							q = nl + 1 + len; continue; } \
						char *nl = strchr(q, '\n'); if (!nl) break; q = nl + 1; \
					} } } while (0)
			const char *pa = "PUB t/forum/a t text log - 2\nA1", *pb = "PUB t/forum/b t text log - 2\nB1",
				*pa2 = "PUB t/forum/a t text log - 2\nA2";
			fnode_client_input(id, (const uint8_t *)pa, (uint32_t)strlen(pa));
			fnode_client_input(id, (const uint8_t *)pb, (uint32_t)strlen(pb));
			fnode_client_input(id, (const uint8_t *)pa2, (uint32_t)strlen(pa2));
			while ((n = fnode_client_output(id, &p)) > 0) fnode_client_consumed(id, n);
			RUN("SUB h1 t/*\n");
			CK(!strcmp(seq, "a b a "), "a subscriber reads a, b, a -- and acks them (%s)", seq);
			uint32_t place = last;
			RUN("SUB h1 t/* t/forum/a\n");
			CK(!strcmp(seq, "a a END "), "again, with t/forum/a's history: its two older objects, then HIST END -- not b (%s)", seq);
			const char *pb2 = "PUB t/forum/b t text log - 2\nB2";
			fnode_client_input(id, (const uint8_t *)pb2, (uint32_t)strlen(pb2));
			while ((n = fnode_client_output(id, &p)) > 0 && memcmp(p, "OK", 2) == 0) fnode_client_consumed(id, n);
			RUN("");
			CK(!strcmp(seq, "b "), "then the stream as ever: only what is new (%s)", seq);
			fnode_client_close(id);
			id = fnode_client_open();
			RUN("SUB h1 t/*\n");
			CK(!strcmp(seq, "") && last > place, "its place: after the new one -- the history's acks never moved it back (%s)", seq);
			RUN("SUB h1 t/* t/forum/c\n");
			CK(!strcmp(seq, "END "), "a topic with no history: HIST END at once (%s)", seq);
			fnode_client_close(id);
			#undef RUN
		}
		fnode_stop();
		snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
		if (system(cmd)) return 1;
	}

	printf("fnode: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
