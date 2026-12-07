/*
 * Host test for sw/apps/fed/core/fnet.c: node lists. docs/fed.md,
 * "Networks". Every kind of wrong list is refused WHOLE; the right ones
 * give the right members.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/fnet.h"

static int checks, fails;
#define CK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define KA "1111111111111111111111111111111111111111111111111111111111111111"
#define KB "2222222222222222222222222222222222222222222222222222222222222222"
#define PA "aaaa111111111111111111111111111111111111111111111111111111111111"
#define PB "bbbb222222222222222222222222222222222222222222222222222222222222"

static fnet_list_t L;
static char err[160];

static int parse(const char *net, const char *js) {
	return fnet_parse(net, (const uint8_t *)js, (uint32_t)strlen(js), &L, err, sizeof(err));
}

int main(void) {
	uint8_t ka[32], kb[32], kc[32];
	const char *addr;
	memset(ka, 0x11, 32); memset(kb, 0x22, 32); memset(kc, 0x33, 32);

	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"name\":\"machdyne\",\"sysop\":\"phil\","
		"\"addr\":\"bbs.machdyne.com:9070\"},{\"id\":\"" KB "\",\"keys\":\"" PB "\"}]}") == 0, "a list: %s", err);
	const uint8_t *pin;
	CK(L.n == 2 && fnet_has(&L, ka, &addr, &pin) && !strcmp(addr, "bbs.machdyne.com:9070") && pin[0] == 0xaa &&
		fnet_has(&L, kb, &addr, &pin) && !addr[0] && pin[0] == 0xbb && !fnet_has(&L, kc, NULL, NULL),
		"its members: their addresses, and the pins of their keys");
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[]}") == 0 && L.n == 0, "an empty list is a list");
	CK(parse("timeless", "{\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"colour\":\"blue\"}],\"network\":\"timeless\",\"motd\":\"hi\"}") == 0 &&
		L.n == 1, "unknown fields ignored, in any order: %s", err);
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"10.0.0.5:9070\"}]}") == 0, "an IPv4 address");

	// moderators: who may cancel others' objects, and where
	{
		CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\"}],\"moderators\":["
			"{\"id\":\"" KB "\",\"topics\":[\"timeless/forum/*\",\"timeless/news\"]}]}") == 0 && L.nmods == 1,
			"a list with a moderator");
		CK(fnet_moderates(&L, kb, "timeless/forum/general") && fnet_moderates(&L, kb, "timeless/news") &&
			!fnet_moderates(&L, kb, "timeless/news/x") && !fnet_moderates(&L, kb, "timeless/forum") &&
			!fnet_moderates(&L, kb, "timeless/mail/1234") && !fnet_moderates(&L, ka, "timeless/forum/general"),
			"moderating: below a /* pattern, a literal exactly -- nothing else, and nobody else");
	}
	// a profile: the network's limit, the signatures it requires, its KEMs, radio
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"max_object\":1024,"
		"\"require_sig\":[\"ml-dsa-65\",\"slh-dsa-sha2-128s\"],\"kem\":[\"ml-kem-1024\"],\"radio\":\"ed25519\"}}") == 0 &&
		L.max_object == 1024 && L.nreq == 2 && fnet_sig_ok(&L, "ml-dsa-65") && fnet_sig_ok(&L, "slh-dsa-sha2-128s") &&
		!fnet_sig_ok(&L, "ed25519") && L.nkem == 1 && L.radio == FNET_RADIO_ED25519, "a profile: %s", err);
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"require_sig\":[\"future-sig-9\"]}}") == 0 &&
		fnet_sig_ok(&L, "future-sig-9"), "an algorithm this build does not know, by name: taken (a later build may)");
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"suite\":\"classical\"}}") == 0,
		"a profile field this version does not know (zfed 1's suite): ignored, as other unknown fields are");
	CK(parse("timeless", "{\"network\":\"timeless\",\"nodes\":[]}") == 0 && L.max_object == 0 && !L.nreq &&
		L.nkem == 1 && !strcmp(L.kem[0], "ml-kem-1024") && L.radio == FNET_RADIO_OFF,
		"no profile: no limit but the protocol's, nothing required, ML-KEM-1024, no radio");
	struct { const char *js, *why; } bad[] = {
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":[]}", "a profile not an object" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"max_object\":511}}", "a limit below 512" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"max_object\":99999}}", "a limit above the largest object" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"max_object\":\"1024\"}}", "a limit that is not a number" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"require_sig\":\"ml-dsa-65\"}}", "require_sig not a list" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"require_sig\":[\"ML-DSA\"]}}", "an algorithm name with capitals" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"require_sig\":[\"a\",\"b\",\"c\",\"d\",\"e\"]}}", "five names" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"kem\":[]}}", "no KEM at all" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"profile\":{\"radio\":\"yes\"}}", "radio neither off, ed25519 nor any" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"name\":\"alpha\"},{\"id\":\"" KB "\",\"keys\":\"" PB "\",\"name\":\"alpha\"}]}",
			"two nodes with one name (phil@alpha would be either)" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":{}}", "moderators not an array" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[1]}", "a moderator not an object" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"topics\":[\"timeless/x\"]}]}", "a moderator without an id" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\"}]}", "a moderator without topics" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\",\"topics\":[]}]}", "no topics" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\",\"topics\":[\"other/forum/*\"]}]}",
			"a moderator of another network's topics" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\",\"topics\":[\"timeless/*/x\"]}]}",
			"a * not at the end" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\",\"topics\":[\"timeless/\"]}]}",
			"a pattern ending in /" },
		{ "{\"network\":\"timeless\",\"nodes\":[],\"moderators\":[{\"id\":\"" KA "\",\"topics\":[\"timeless/a\",\"timeless/b\","
			"\"timeless/c\",\"timeless/d\",\"timeless/e\",\"timeless/f\",\"timeless/g\",\"timeless/h\",\"timeless/i\"]}]}", "nine patterns" },
		{ "{\"network\":\"other\",\"nodes\":[]}", "another network's list" },
		{ "{\"nodes\":[]}", "no network" },
		{ "{\"network\":\"timeless\"}", "no nodes" },
		{ "{\"network\":\"timeless\",\"nodes\":{}}", "nodes not an array" },
		{ "[1,2]", "not an object" },
		{ "{\"network\":\"timeless\",\"nodes\":[1]}", "a node not an object" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"name\":\"x\"}]}", "a node without an id" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\"},{\"id\":\"" KA "\",\"keys\":\"" PB "\"}]}", "the same id twice" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\"},{\"id\":\"" KB "\",\"keys\":\"" PA "\"}]}", "the same keys twice" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\"}]}", "a node without its keys' pin" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"ABCD111111111111111111111111111111111111111111111111111111111111\",\"keys\":\"" PA "\"}]}", "an uppercase id" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"1111\",\"keys\":\"" PA "\"}]}", "a short id" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":5,\"keys\":\"" PA "\"}]}", "an id that is not a string" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"name\":\"Machdyne\"}]}", "a name with a capital" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"name\":\"\"}]}", "an empty name" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"name\":\"abcdefghijklmnopqrstuvwxyz0123456\"}]}", "a 33-byte name" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"sysop\":\"a\\nb\"}]}", "a newline in a sysop" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"sysop\":\"x\\u0007\"}]}", "a bell in a sysop" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"sysop\":\"\"}]}", "an empty sysop" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"bbs.machdyne.com\"}]}", "an address without a port" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"host:0\"}]}", "port 0" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"host:70000\"}]}", "port 70000" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"host:090\"}]}", "a port with a leading zero" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\"ho st:90\"}]}", "a space in a host" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\",\"addr\":\":90\"}]}", "no host" },
		{ "{\"network\":\"timeless\",\"nodes\":[{\"id\":\"" KA "\",\"keys\":\"" PA "\"},]}", "not strict JSON" },
		{ "{\"network\":\"timeless\",\"network\":\"timeless\",\"nodes\":[]}", "a duplicate field" },
	};
	int right = 0, n = (int)(sizeof(bad) / sizeof(bad[0]));
	for (int i = 0; i < n; i++) {
		if (parse("timeless", bad[i].js) == -1) right++;
		else printf("  accepted: %s\n", bad[i].why);
	}
	CK(right == n, "%d wrong lists, %d refused", n, right);

	// the limit: 200 nodes a list, not 201
	{
		static char js[60000];
		for (int count = 200; count <= 201; count++) {
			int o = sprintf(js, "{\"network\":\"t\",\"nodes\":[");
			for (int i = 0; i < count; i++)
				o += sprintf(js + o, "%s{\"id\":\"%064x\",\"keys\":\"%064x\"}", i ? "," : "", i + 1, i + 1000);
			sprintf(js + o, "]}");
			int r = parse("t", js);
			CK(count == 200 ? (r == 0 && L.n == 200) : r == -1, "%d nodes: %s", count, count == 200 ? "taken" : "refused");
		}
	}
	CK(fnet_name_ok("timeless") && fnet_name_ok("a-1") && !fnet_name_ok("") && !fnet_name_ok("a/b") && !fnet_name_ok("A"), "network names");

	printf("fnet: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
