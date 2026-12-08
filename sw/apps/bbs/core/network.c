/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- joining the network from the BBS, and the sysop's network
 * screens. docs/bbs.md, "The network".
 *
 * Every BBS with a fed (Sysop, N): this node's status (fed's STATUS) --
 * its key line, its networks, its peers and how its last sessions went --
 * and J join a network with the code from the publisher's letter, S start
 * one, L leave one (fed's JOIN, NETWORK NEW, LEAVE: fed changes fed.cfg).
 *
 * Only where this BBS's fed holds the network's publisher key (PUBLISHER):
 *
 *   J (main menu, any user, by SSH)  a form: a node's key line, its name,
 *                                    address and sysop -- checked by fed
 *                                    (ADMIN check-add) before the sysop
 *                                    ever sees it
 *   Sysop, N, N                      the node list; disable, enable,
 *                                    remove; R the join and leave
 *                                    requests: yes, no, or later
 *
 * fed owns the list: every change is fed's own command run through its
 * local interface (ADMIN add / remove), checked as members check it. The
 * BBS owns the requests -- they are from its users -- and remembers the
 * nodes it disabled, to put them back with one key:
 *
 *   <datadir>/join-requests   time, user id, handle, node, key line, sysop, address
 *   <datadir>/leave-requests  time, node id (a fed.leave, signed by that node)
 *   <datadir>/nodes-disabled  time, node, key line, sysop, address
 *
 * fed answers later (fed_ask): a screen waits in a *_WAIT state, and the
 * answer is taken only if the node is still waiting on that question.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bbs_int.h"

#define JOINS_KEEP    50
#define LEAVES_KEEP   50
#define DISABLED_KEEP 200

static void home_show(node_t *n);
static void review_show(node_t *n);
static void leave_ask(node_t *n, const char *net);
static void names_list(char *out, size_t cap, char list[][33], int k);

// The network the screen at hand is about: the caller's n->net_pub (a
// sysop's node list, a user's join request). Its queue and its disabled
// nodes are files of their own: join-requests-<network> and so on.
static char g_net[33];
static void use_net(node_t *n) { snprintf(g_net, sizeof(g_net), "%s", n->net_pub); }

static const char *rel(const char *base) {
	static char b[4][80];
	static int k;
	k = (k + 1) % 4;
	snprintf(b[k], sizeof(b[k]), "%s-%s", base, g_net);
	return b[k];
}

// The files of a BBS that published one network, before there were
// several: that network's, the first time it is known to be published.
void network_files_for(const char *net) {
	static const char *const base[] = { "join-requests", "leave-requests", "nodes-disabled" };
	char a[BBS_PATH_MAX], b[BBS_PATH_MAX], r[80];
	for (int i = 0; i < 3; i++) {
		snprintf(r, sizeof(r), "%s-%s", base[i], net);
		if (bbs_path(a, base[i]) && bbs_path(b, r) && plat_size(a) >= 0 && plat_size(b) < 0) {
			plat_rename(a, b);
			bbs_logf("%s is %s's now: %s", base[i], net, r);
		}
	}
}

static bool is_sysop(node_t *n) { return (n->user.flags & USER_F_SYSOP) != 0; }
static int nidx(node_t *n) { return node_index(n); }

// One word for fed's command line: what a caller typed, its spaces made -
// (fed splits ADMIN on spaces); nothing that is not printable ASCII.
static void word(char *out, size_t cap, const char *s) {
	size_t o = 0;
	for (; *s && o + 1 < cap; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == ' ') out[o++] = '-';
		else if (c > ' ' && c < 0x7F) out[o++] = (char)c;
	}
	out[o] = 0;
}

// The first line of what fed said, for the caller.
static void first_line(char *out, size_t cap, const char *s, uint32_t len) {
	size_t l = 0;
	while (l < len && s[l] && s[l] != '\n' && l + 1 < cap) l++;
	memcpy(out, s, l);
	out[l] = 0;
	if (!strncmp(out, "fed: ", 5)) memmove(out, out + 5, strlen(out + 5) + 1);
}

// A key line's fingerprint: its id's first 16 hex digits, in fours.
static void fingerprint(const char *line, char out[24]) {
	const char *id = !strncmp(line, "zfed2:", 6) ? line + 6 : line;
	snprintf(out, 24, "%.4s %.4s %.4s %.4s", id, id + 4, id + 8, id + 12);
}

static void letter(uint32_t uid, const char *handle, const char *subject, const char *body) {
	msg_t m;
	memset(&m, 0, sizeof(m));
	snprintf(m.from, sizeof(m.from), "postmaster");
	utf8_copy(m.to, sizeof(m.to), handle);
	m.to_id = uid;
	utf8_copy(m.subject, sizeof(m.subject), subject);
	msg_post(0, &m, body, (uint32_t)strlen(body));
}

// -- join requests --

static int joins_count(void) {
	char *lines[JOINS_KEEP];
	return fed_publisher_of(g_net) ? tab_load(rel("join-requests"), lines, JOINS_KEEP) : 0;
}

static int leaves_count(void) {
	char *lines[LEAVES_KEEP];
	return fed_publisher_of(g_net) ? tab_load(rel("leave-requests"), lines, LEAVES_KEEP) : 0;
}

// Every network's requests this BBS's sysop has to decide.
int join_pending(void) {
	char was[33];
	int t = 0;
	memcpy(was, g_net, sizeof(was));
	for (int i = 0; i < fed_published(); i++) {
		snprintf(g_net, sizeof(g_net), "%s", fed_published_net(i));
		t += joins_count() + leaves_count();
	}
	memcpy(g_net, was, sizeof(was));
	return t;
}

// A node asks to be taken off the list: one request a node, the newest.
void leave_arrived(const char *net, const char *origin, uint32_t when) {
	char *lines[LEAVES_KEEP], id[70], line[120];
	snprintf(g_net, sizeof(g_net), "%s", net);
	int k = tab_load(rel("leave-requests"), lines, LEAVES_KEEP);
	for (int i = 0; i < k; i++) {
		tab_field(lines[i], 1, id, sizeof(id));
		if (!strncmp(id, origin, 64)) return;
	}
	snprintf(line, sizeof(line), "%u\t%.64s", (unsigned)when, origin);
	tab_store(rel("leave-requests"), lines, k, line, LEAVES_KEEP);
	bbs_logf("fed: node %.16s asks to be taken off the %s list", origin, g_net);
}

static void leave_drop(int i) {
	char *lines[LEAVES_KEEP];
	int k = tab_load(rel("leave-requests"), lines, LEAVES_KEEP);
	if (i < 0 || i >= k) return;
	memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(k - i - 1));
	tab_store(rel("leave-requests"), lines, k - 1, NULL, LEAVES_KEEP);
}

// This user's request, if they have one: its line number, else -1.
static int join_mine(node_t *n, char **lines, int k) {
	char id[16];
	for (int i = 0; i < k; i++) {
		tab_field(lines[i], 1, id, sizeof(id));
		if ((uint32_t)strtoul(id, NULL, 10) == n->user.id) return i;
	}
	return -1;
}

// The request written: this user's earlier one replaced.
static void join_store(node_t *n) {
	char *lines[JOINS_KEEP], line[600], h[USER_HANDLE_BYTES];
	int k = tab_load(rel("join-requests"), lines, JOINS_KEEP), mine = join_mine(n, lines, k);
	if (mine >= 0) { memmove(lines + mine, lines + mine + 1, sizeof(char *) * (size_t)(k - mine - 1)); k--; }
	tab_flat(h, sizeof(h), n->user.handle);
	snprintf(line, sizeof(line), "%u\t%u\t%s\t%s\t%s\t%s\t%s", (unsigned)plat_now(), (unsigned)n->user.id, h,
		n->jn.name, n->jn.line, n->jn.sysop, n->jn.addr);
	tab_store(rel("join-requests"), lines, k, line, JOINS_KEEP);
}

// Request number i taken out of the file.
static void join_drop(int i) {
	char *lines[JOINS_KEEP];
	int k = tab_load(rel("join-requests"), lines, JOINS_KEEP);
	if (i < 0 || i >= k) return;
	memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(k - i - 1));
	tab_store(rel("join-requests"), lines, k - 1, NULL, JOINS_KEEP);
}

// -- joining: the form, for any user, by SSH --

static void join_keys(node_t *n, const char *keys) {
	out_status(n, keys);
}

static void join_form(node_t *n);

// J on the main menu: which network -- the one this BBS publishes, or,
// if it publishes several, asked.
void join_show(node_t *n) {
	char pr[200], names[150], list[4][33];
	int k = fed_published();
	if (k <= 1) { snprintf(n->net_pub, sizeof(n->net_pub), "%s", k ? fed_published_net(0) : ""); join_form(n); return; }
	for (int i = 0; i < k && i < 4; i++) snprintf(list[i], sizeof(list[i]), "%s", fed_published_net(i));
	names_list(names, sizeof(names), list, k < 4 ? k : 4);
	out_title(n, "Join a network");
	snprintf(pr, sizeof(pr), "|15Which network|07 (%s): ", names);
	field(n, N_JOIN_NET, pr, 32, false, list[0]);
}

static void join_form(node_t *n) {
	char *lines[JOINS_KEEP], t[80];
	use_net(n);
	set_state(n, N_JOIN);
	snprintf(t, sizeof(t), "Join the %s network", g_net[0] ? g_net : "");
	out_title(n, t);
	if (!fed_publisher_of(g_net)) {
		out_text(n, "  This BBS cannot add nodes to its network.");
		out_nl(n);
		anykey(n, N_MENU);
		return;
	}
	out_text(n, "  Run your own BBS -- on a Zeitlos board, or on Linux -- and join this");
	out_nl(n);
	out_text(n, "  network: its forums shared, mail between the nodes. Your node needs to");
	out_nl(n);
	out_text(n, "  be set up first: github.com/machdyne/zeitlos, docs/bbs_deploy.md.");
	out_nl(n);
	out_nl(n);
	if (strcmp(n->transport, "ssh") && strcmp(n->transport, "local")) {
		// over telnet anyone in between could swap the key line for theirs
		out_text(n, "  Asking needs a call by SSH, which is encrypted: over telnet, anyone");
		out_nl(n);
		out_text(n, "  in between could swap the key line you send for their own.");
		out_nl(n);
		out_nl(n);
		out_mci(n, "  |15ssh bbs@<this BBS's address>|07, then J again.");
		out_nl(n);
		anykey(n, N_MENU);
		return;
	}
	int k = tab_load(rel("join-requests"), lines, JOINS_KEEP), mine = join_mine(n, lines, k);
	if (mine >= 0) {
		char name[40], t[16];
		tab_field(lines[mine], 3, name, sizeof(name));
		tab_field(lines[mine], 0, t, sizeof(t));
		out_text(n, "  You have asked already, for your node ");
		out_bold(n, true); out_text(n, name); out_bold(n, false);
		out_text(n, ": it is with the sysop.");
		out_nl(n);
		join_keys(n, " |15N|07 a new request, in its place   |15W|07 withdraw it   |15Q|07 back");
		return;
	}
	out_mci(n, "  On your node, |15fed key|07 prints its key line: |15zfed2:|07 and 128 hex digits.");
	out_nl(n);
	out_nl(n);
	memset(&n->jn, 0, sizeof(n->jn));
	n->net_code[0] = 0; field(n, N_JOIN_LINE, "|15Key line|07: ", FIELD_MAX - 1, false, NULL);
}

static void join_answer(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	char why[200], fp[24];
	if (n->state != N_JOIN_WAIT || n->net_tag != tag) return;
	use_net(n);		// no longer waiting for it
	int code = !strncmp(line, "OK ", 3) ? atoi(line + 3) : -1;
	if (code != 0) {
		if (code < 0) snprintf(why, sizeof(why), "%s", line);
		else first_line(why, sizeof(why), data, len);
		out_nl(n);
		out_mci(n, "|15That would not work:|07 ");
		out_text(n, why);
		out_nl(n);
		out_nl(n);
		set_state(n, N_JOIN_CONFIRM);
		n->net_confirm = 'A';								// "again?"
		out_mci(n, "Try again? |15[Y/n]|07 ");
		return;
	}
	fingerprint(n->jn.line, fp);
	out_nl(n);
	out_mci(n, "  |15Node|07         "); out_text(n, n->jn.name); out_nl(n);
	out_mci(n, "  |15Sysop|07        "); out_text(n, n->jn.sysop); out_nl(n);
	out_mci(n, "  |15Address|07      "); out_text(n, n->jn.addr[0] ? n->jn.addr : "(it connects out)"); out_nl(n);
	out_mci(n, "  |15Fingerprint|07  "); out_text(n, fp);
	out_text(n, "  -- the same as fed key shows on your node?"); out_nl(n);
	out_nl(n);
	set_state(n, N_JOIN_CONFIRM);
	n->net_confirm = 'S';
	out_mci(n, "Send it to the sysop? |15[Y/n]|07 ");
}

// The form filled: fed checks it as it would add it, publishing nothing.
static void join_check(node_t *n) {
	char req[500], sy[40];
	word(sy, sizeof(sy), n->jn.sysop);
	snprintf(n->jn.sysop, sizeof(n->jn.sysop), "%s", sy);
	int o = snprintf(req, sizeof(req), "ADMIN %s check-add %s %s", g_net, n->jn.name, n->jn.line);
	if (n->jn.sysop[0]) o += snprintf(req + o, sizeof(req) - (size_t)o, " sysop=%s", n->jn.sysop);
	if (n->jn.addr[0]) o += snprintf(req + o, sizeof(req) - (size_t)o, " addr=%s", n->jn.addr);
	snprintf(req + o, sizeof(req) - (size_t)o, "\n");
	set_state(n, N_JOIN_WAIT);
	n->net_tag++;
	out_nl(n);
	out_text(n, "Checking it ...");
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA2, req, join_answer)) {
		out_nl(n);
		out_text(n, "This BBS's fed is not there just now -- please try again later.");
		out_nl(n);
		anykey(n, N_MENU);
	}
}

// -- the sysop: the node list --

static char net_js[16384];			// the list's text, as fed last gave it
static uint32_t net_len;
static zjson_tok_t *net_tok;
static int net_nodes;					// its "nodes" array's token, after net_parse(); -1 none

static bool net_parse(void) {
	int cap;
	net_tok = fed_tokens(&cap);
	net_nodes = -1;
	if (!net_len) return true;
	int nt = zjson_parse(net_js, net_len, net_tok, (uint32_t)cap, NULL);
	if (nt < 1 || net_tok[0].type != ZJ_OBJECT) return false;
	net_nodes = zjson_get(net_js, net_tok, 0, "nodes");
	return net_nodes >= 0 && net_tok[net_nodes].type == ZJ_ARRAY;
}

static int net_count(void) { return net_nodes >= 0 ? (int)net_tok[net_nodes].size : 0; }

typedef struct { char name[40], id[70], pin[70], sysop[40], addr[80]; bool disabled; } row_t;

// Row i of the screen: the list's nodes, then the disabled ones.
static bool net_row(int i, row_t *r) {
	memset(r, 0, sizeof(*r));
	int k = net_count();
	if (i < k) {
		int t = net_nodes + 1;
		for (int j = 0; j < i; j++) t = zjson_next(net_tok, t);
		static const char *const keys[] = { "name", "id", "keys", "sysop", "addr" };
		char *dst[] = { r->name, r->id, r->pin, r->sysop, r->addr };
		size_t cap[] = { sizeof(r->name), sizeof(r->id), sizeof(r->pin), sizeof(r->sysop), sizeof(r->addr) };
		for (int f = 0; f < 5; f++) {
			int v = zjson_get(net_js, net_tok, t, keys[f]);
			if (v >= 0) zjson_str(net_js, &net_tok[v], dst[f], (uint32_t)cap[f]);
		}
		return true;
	}
	char *lines[DISABLED_KEEP], kl[160];
	int d = tab_load(rel("nodes-disabled"), lines, DISABLED_KEEP);
	if (i - k >= d) return false;
	tab_field(lines[i - k], 1, r->name, sizeof(r->name));
	tab_field(lines[i - k], 2, kl, sizeof(kl));
	tab_field(lines[i - k], 3, r->sysop, sizeof(r->sysop));
	tab_field(lines[i - k], 4, r->addr, sizeof(r->addr));
	if (!strncmp(kl, "zfed2:", 6) && strlen(kl) == 6 + 64 + 1 + 64) {
		memcpy(r->id, kl + 6, 64); r->id[64] = 0;
		memcpy(r->pin, kl + 71, 64); r->pin[64] = 0;
	}
	r->disabled = true;
	return true;
}

static int net_rows(void) {
	char *lines[DISABLED_KEEP];
	return net_count() + tab_load(rel("nodes-disabled"), lines, DISABLED_KEEP);
}

static void net_draw_row(node_t *n, int i) {
	row_t r;
	char line[300], c1[60], c2[60], c3[80], fp[24];
	if (!net_row(i, &r)) return;
	bool bar = n->ansi && i == n->ui_bar, self = !r.disabled && !strcmp(r.id, fed_self());
	if (n->ansi) out_goto(n, 3 + i - n->ui_row, 1);
	utf8_pad(c1, sizeof(c1), r.name, 16);
	utf8_pad(c2, sizeof(c2), r.sysop[0] ? r.sysop : "-", 12);
	utf8_pad(c3, sizeof(c3), r.disabled ? "(disabled)" : r.addr[0] ? r.addr : "(connects out)", 24);
	fingerprint(r.id, fp);
	snprintf(line, sizeof(line), "%c%c %s %s %s %s", !n->ansi && i == n->ui_bar ? '>' : ' ', self ? '*' : ' ', c1, c2, c3, fp);
	if (bar) out_rev(n, true);
	out_text(n, line);
	if (bar) out_rev(n, false);
	if (!n->ansi) out_nl(n);
}

static int net_page(node_t *n) { int p = out_rows(n) - 5; return p < 3 ? 3 : p; }

static void net_keys(node_t *n, const char *note) {
	char s[200];
	int j = join_pending();
	if (note) snprintf(s, sizeof(s), " %s", note);
	else if (j) snprintf(s, sizeof(s), " |15R|07 requests (%d)   |15D|07 disable/enable   |15X|07 remove   |15Q|07 back", j);
	else snprintf(s, sizeof(s), " |15D|07 disable/enable   |15X|07 remove   |15Q|07 back");
	out_status(n, s);
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void net_draw(node_t *n) {
	char right[60], t[80];
	int rows = net_rows(), j = join_pending();
	if (n->ui_id != UI_NETWORK) { n->ui_id = UI_NETWORK; n->ui_bar = 0; n->ui_row = 0; }
	n->ui_n = 0;
	if (n->ui_bar >= rows) n->ui_bar = rows ? rows - 1 : 0;
	int p = net_page(n);
	if (n->ui_bar < n->ui_row) n->ui_row = n->ui_bar;
	if (n->ui_bar >= n->ui_row + p) n->ui_row = n->ui_bar - p + 1;
	snprintf(t, sizeof(t), "Network: %s", g_net);
	snprintf(right, sizeof(right), "%d node%s%s", net_count(), net_count() == 1 ? "" : "s", "");
	if (j) snprintf(right + strlen(right), sizeof(right) - strlen(right), " \xC2\xB7 %d request%s", j, j == 1 ? "" : "s");
	set_state(n, N_NET);
	out_titlebar(n, t, right);
	out_mci(n, "|15   Node             Sysop        Address                  Fingerprint|07");
	out_nl(n);
	for (int i = n->ui_row; i < rows && i < n->ui_row + p; i++) net_draw_row(n, i);
	if (!rows) out_text(n, "  No list yet.");
	if (n->ansi) { out_goto(n, out_rows(n) - 2, 1); out_text(n, "  * this node"); }
	net_keys(n, NULL);
}

static void net_answer_list(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	if (n->state != N_NET_WAIT || n->net_tag != tag) return;
	use_net(n);
	if (strncmp(line, "OK", 2) || len >= sizeof(net_js)) {
		out_nl(n);
		out_text(n, "fed did not give the list: ");
		out_text(n, line);
		out_nl(n);
		anykey(n, N_NET_HOME);
		return;
	}
	memcpy(net_js, data, len);
	net_len = len;
	net_js[len] = 0;
	if (!net_parse()) { out_text(n, "\r\nThe list does not parse.\r\n"); anykey(n, N_NET_HOME); return; }
	if (n->net_req >= 0) {
		// on to the next join request, now that the list is fresh
		set_state(n, N_NET_REVIEW);
		network_key(n, 0);
		return;
	}
	net_draw(n);
}

// The list asked of fed again; drawn when it comes.
static void net_reload(node_t *n) {
	char req[60];
	snprintf(req, sizeof(req), "LIST %s\n", g_net);
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA, req, net_answer_list)) {
		out_text(n, "\r\nThis BBS's fed is not there just now.\r\n");
		anykey(n, N_NET_HOME);
	}
}

// The node list (the publisher's BBS): Sysop, Network, N.
static void nodes_show(node_t *n) {
	use_net(n);
	if (!is_sysop(n) || !fed_publisher_of(g_net)) return;
	n->net_req = -1;
	out_title(n, "Network");
	out_text(n, "  Asking fed for the list ...");
	net_reload(n);
}

// -- the sysop: a change, through fed --

static char net_pending_line[600];		// what to remember once fed has done it (nodes-disabled)
static int net_pending_drop = -1;		// ... or which disabled line to drop

static void net_answer_change(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	char why[200];
	if (n->state != N_NET_WAIT || n->net_tag != tag) return;
	use_net(n);
	int code = !strncmp(line, "OK ", 3) ? atoi(line + 3) : -1;
	if (code != 0) {
		if (code < 0) snprintf(why, sizeof(why), "%s", line); else first_line(why, sizeof(why), data, len);
		bbs_logf("node %d: %s: a network change refused: %s", nidx(n) + 1, n->user.handle, why);
		out_nl(n);
		out_mci(n, "|15fed would not:|07 ");
		out_text(n, why);
		out_nl(n);
		net_pending_line[0] = 0;
		net_pending_drop = -1;
		n->net_req = -1;
		anykey(n, N_NET_HOME);
		return;
	}
	char *lines[DISABLED_KEEP];
	if (net_pending_line[0]) {
		int k = tab_load(rel("nodes-disabled"), lines, DISABLED_KEEP);
		tab_store(rel("nodes-disabled"), lines, k, net_pending_line, DISABLED_KEEP);
	} else if (net_pending_drop >= 0) {
		int k = tab_load(rel("nodes-disabled"), lines, DISABLED_KEEP);
		if (net_pending_drop < k) {
			memmove(lines + net_pending_drop, lines + net_pending_drop + 1, sizeof(char *) * (size_t)(k - net_pending_drop - 1));
			tab_store(rel("nodes-disabled"), lines, k - 1, NULL, DISABLED_KEEP);
		}
	}
	net_pending_line[0] = 0;
	net_pending_drop = -1;
	if (n->net_confirm == 'Y' && n->net_req >= 0) {
		// approved: the request gone, and the letter with what their node needs
		char *jl[JOINS_KEEP], uid[16], h[USER_HANDLE_BYTES], name[40], addr[80], body[1400], self_addr[80] = "";
		int k = tab_load(rel("join-requests"), jl, JOINS_KEEP);
		if (n->net_req < k) {
			tab_field(jl[n->net_req], 1, uid, sizeof(uid));
			tab_field(jl[n->net_req], 2, h, sizeof(h));
			tab_field(jl[n->net_req], 3, name, sizeof(name));
			tab_field(jl[n->net_req], 6, addr, sizeof(addr));
			for (int i = 0; i < net_count(); i++) {
				row_t r;
				if (net_row(i, &r) && !strcmp(r.id, fed_self())) snprintf(self_addr, sizeof(self_addr), "%s", r.addr);
			}
			if (self_addr[0])
				snprintf(body, sizeof(body),
					"Your node %s is on the %s network now.\n\n"
					"Call your own BBS, go to Sysop, Network, choose J (join a network),\n"
					"and paste this join code -- all of it; line breaks do not matter:\n\n"
					"zfed2join:%s:%s:%s@%s\n\n"
					"Your node connects to this one, takes the network's list, and the\n"
					"network's forums arrive. Sysop, Network shows how it goes.\n\n"
					"Your node's address on the list: %s.\n",
					name, g_net, g_net, fed_publisher_of(g_net), fed_key_line() + 6, self_addr,
					addr[0] ? addr : "none -- it connects out");
			else
				snprintf(body, sizeof(body),
					"Your node %s is on the %s network now.\n\n"
					"This BBS's node has no address on the list yet: ask the sysop for\n"
					"it, and for the join code that goes with it.\n", name, g_net);
			letter((uint32_t)strtoul(uid, NULL, 10), h, "Your node is on the network", body);
			bbs_logf("node %d: %s approved %s's node %s", nidx(n) + 1, n->user.handle, h, name);
			join_drop(n->net_req);
		}
		n->net_req = 0;							// the next one is in its place
		out_text(n, "\r\nAdded, and told.\r\n");
		if (join_pending()) { net_reload(n); return; }		// fresh list, then the next request
		n->net_req = -1;
		net_reload(n);
		return;
	}
	if (n->net_confirm == 'L' && n->net_req >= 0) {
		// a leave request granted: gone from the queue
		leave_drop(n->net_req - joins_count());
		bbs_logf("node %d: %s took a node off the list, as it asked", nidx(n) + 1, n->user.handle);
		out_text(n, "\r\nTaken off the list.\r\n");
		if (join_pending()) { n->net_req = 0; net_reload(n); return; }
		n->net_req = -1;
		net_reload(n);
		return;
	}
	bbs_logf("node %d: %s changed the network's list (%c)", nidx(n) + 1, n->user.handle, n->net_confirm);
	n->net_req = -1;
	net_reload(n);
}

// fed's command, and what to do when it is done.
static void net_change(node_t *n, const char *words) {
	char req[600];
	snprintf(req, sizeof(req), "ADMIN %s %s\n", g_net, words);
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	out_nl(n);
	out_text(n, "Asking fed ...");
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA2, req, net_answer_change)) {
		out_text(n, "\r\nThis BBS's fed is not there just now.\r\n");
		anykey(n, N_NET_HOME);
	}
}

// -- the sysop: a join request on the screen --

// A leave request on the screen: the node's entry, by its id.
static bool leave_row(int li, row_t *r, char *when, size_t wcap) {
	char *lines[LEAVES_KEEP], id[70], t[16];
	int k = tab_load(rel("leave-requests"), lines, LEAVES_KEEP);
	if (li < 0 || li >= k) return false;
	tab_field(lines[li], 0, t, sizeof(t));
	tab_field(lines[li], 1, id, sizeof(id));
	fmt_time((uint32_t)strtoul(t, NULL, 10), when);
	(void)wcap;
	for (int i = 0; i < net_count(); i++) if (net_row(i, r) && !strcmp(r->id, id)) return true;
	memset(r, 0, sizeof(*r));
	snprintf(r->id, sizeof(r->id), "%s", id);
	return true;
}

static void review_leave(node_t *n, int li, int total) {
	row_t r;
	char when[24], fp[24], s[120];
	if (!leave_row(li, &r, when, sizeof(when))) { n->net_req = -1; net_draw(n); return; }
	if (!r.name[0]) {
		// not on the list (any more): nothing to decide
		leave_drop(li);
		if (join_pending()) { review_show(n); return; }
		n->net_req = -1;
		net_draw(n);
		return;
	}
	set_state(n, N_NET_REVIEW);
	snprintf(s, sizeof(s), "Request %d of %d: to leave", n->net_req + 1, total);
	out_title(n, s);
	fingerprint(r.id, fp);
	out_mci(n, "  |15Node|07         "); out_text(n, r.name); out_nl(n);
	out_mci(n, "  |15Sysop|07        "); out_text(n, r.sysop[0] ? r.sysop : "-"); out_nl(n);
	out_mci(n, "  |15Fingerprint|07  "); out_text(n, fp); out_nl(n);
	out_mci(n, "  |15Asked|07        "); out_text(n, when); out_text(n, " UTC"); out_nl(n);
	out_nl(n);
	out_text(n, "  The node asks to be taken off the list -- signed by its own key, so it is");
	out_nl(n);
	out_text(n, "  that node asking. Its BBS has made its forums local already.");
	out_nl(n);
	out_status(n, " |15Y|07 take it off the list   |15N|07 keep it   |15S|07 skip -- decide later   |15Q|07 back");
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void review_show(node_t *n) {
	char *lines[JOINS_KEEP], t[16], uid[16], h[USER_HANDLE_BYTES], name[40], kl[160], sysop[40], addr[80], fp[24], s[200], w[24];
	int jk = joins_count(), total = jk + leaves_count();
	if (n->net_req >= total) n->net_req = 0;
	if (!total) { n->net_req = -1; net_draw(n); return; }
	if (n->net_req >= jk) { review_leave(n, n->net_req - jk, total); return; }
	int k = tab_load(rel("join-requests"), lines, JOINS_KEEP);
	if (n->net_req >= k) n->net_req = 0;
	tab_field(lines[n->net_req], 0, t, sizeof(t));
	tab_field(lines[n->net_req], 1, uid, sizeof(uid));
	tab_field(lines[n->net_req], 2, h, sizeof(h));
	tab_field(lines[n->net_req], 3, name, sizeof(name));
	tab_field(lines[n->net_req], 4, kl, sizeof(kl));
	tab_field(lines[n->net_req], 5, sysop, sizeof(sysop));
	tab_field(lines[n->net_req], 6, addr, sizeof(addr));
	set_state(n, N_NET_REVIEW);
	snprintf(s, sizeof(s), "Request %d of %d: to join", n->net_req + 1, total);
	out_title(n, s);
	user_t u;
	int ui = users_find(h);
	out_mci(n, "  |15From|07         "); out_text(n, h);
	if (ui >= 0 && users_read(ui, &u)) {
		fmt_time(u.created, w);
		snprintf(s, sizeof(s), "  (here since %.10s, %u call%s)", w, (unsigned)u.calls, u.calls == 1 ? "" : "s");
		out_text(n, s);
	}
	out_nl(n);
	out_mci(n, "  |15Node|07         "); out_text(n, name); out_nl(n);
	out_mci(n, "  |15Sysop|07        "); out_text(n, sysop[0] ? sysop : "-"); out_nl(n);
	out_mci(n, "  |15Address|07      "); out_text(n, addr[0] ? addr : "(it connects out)"); out_nl(n);
	fingerprint(kl, fp);
	out_mci(n, "  |15Fingerprint|07  "); out_text(n, fp); out_nl(n);
	fmt_time((uint32_t)strtoul(t, NULL, 10), w);
	out_mci(n, "  |15Asked|07        "); out_text(n, w); out_text(n, " UTC"); out_nl(n);
	// the letter tells them where to connect: this node's address on the list
	bool here = false;
	for (int i = 0; i < net_count(); i++) { row_t r; if (net_row(i, &r) && !strcmp(r.id, fed_self()) && r.addr[0]) here = true; }
	if (!here) {
		out_nl(n);
		out_mci(n, "  |15This node has no address on the list|07: a node joining cannot reach it.");
		out_nl(n);
		out_text(n, "  On the server: fed set <this node> addr=HOST:PORT -- then approve.");
		out_nl(n);
	}
	out_status(n, " |15Y|07 approve   |15N|07 decline   |15S|07 skip -- decide later   |15Q|07 back");
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void review_key(node_t *n, uint32_t k) {
	char *lines[JOINS_KEEP], uid[16], h[USER_HANDLE_BYTES], name[40], kl[160], sysop[40], addr[80], words[500], body[400];
	int jk = joins_count(), total = jk + leaves_count();
	if (!k || n->net_req >= total) { review_show(n); return; }		// shown afresh
	if (n->net_req >= jk) {
		int li = n->net_req - jk;
		row_t r;
		char when[24];
		switch (upper(k)) {
		case 'Y':
			if (!leave_row(li, &r, when, sizeof(when)) || !r.name[0]) { review_show(n); return; }
			snprintf(words, sizeof(words), "remove %s", r.name);
			n->net_confirm = 'L';
			net_change(n, words);
			return;
		case 'N':
			if (leave_row(li, &r, when, sizeof(when))) bbs_logf("node %d: %s kept %s on the list, though it asked to leave", nidx(n) + 1, n->user.handle, r.name);
			leave_drop(li);
			review_show(n);
			return;
		case 'S':
			n->net_req = n->net_req + 1 < total ? n->net_req + 1 : 0;
			review_show(n);
			return;
		case 'Q': case K_ESC:
			n->net_req = -1;
			net_draw(n);
			return;
		}
		return;
	}
	int count = tab_load(rel("join-requests"), lines, JOINS_KEEP);
	if (n->net_req >= count) { review_show(n); return; }
	switch (upper(k)) {
	case 'Y':
		tab_field(lines[n->net_req], 3, name, sizeof(name));
		tab_field(lines[n->net_req], 4, kl, sizeof(kl));
		tab_field(lines[n->net_req], 5, sysop, sizeof(sysop));
		tab_field(lines[n->net_req], 6, addr, sizeof(addr));
		{
			int o = snprintf(words, sizeof(words), "add %s %s", name, kl);
			if (sysop[0]) o += snprintf(words + o, sizeof(words) - (size_t)o, " sysop=%s", sysop);
			if (addr[0]) snprintf(words + o, sizeof(words) - (size_t)o, " addr=%s", addr);
		}
		n->net_confirm = 'Y';
		net_change(n, words);
		return;
	case 'N':
		tab_field(lines[n->net_req], 1, uid, sizeof(uid));
		tab_field(lines[n->net_req], 2, h, sizeof(h));
		tab_field(lines[n->net_req], 3, name, sizeof(name));
		snprintf(body, sizeof(body), "Your request to add your node %s to the %s network was declined.\n"
			"Questions: write to the sysop here.\n", name, g_net);
		letter((uint32_t)strtoul(uid, NULL, 10), h, "Your request to join the network", body);
		bbs_logf("node %d: %s declined %s's node %s", nidx(n) + 1, n->user.handle, h, name);
		join_drop(n->net_req);
		review_show(n);
		return;
	case 'S':
		n->net_req = n->net_req + 1 < total ? n->net_req + 1 : 0;
		review_show(n);
		return;
	case 'Q': case K_ESC:
		n->net_req = -1;
		net_draw(n);
		return;
	}
}

// -- the sysop: this node and its networks (every BBS with a fed) --

static char home_st[6144 + 1];			// fed's STATUS, as it last said
static char g_leave[4][33];				// networks this node could leave (not its own)
static int g_nleave;

// "t, g2": the names, for a prompt.
static void names_list(char *out, size_t cap, char list[][33], int k) {
	size_t o = 0;
	out[0] = 0;
	for (int i = 0; i < k && o < cap; i++) o += (size_t)snprintf(out + o, cap - o, "%s%s", i ? ", " : "", list[i]);
}
static uint32_t home_len;

static void ago(uint32_t s, char *out, size_t cap) {
	if (s < 10) snprintf(out, cap, "just now");
	else if (s < 90) snprintf(out, cap, "%u s ago", (unsigned)s);
	else if (s < 5400) snprintf(out, cap, "%u min ago", (unsigned)(s / 60));
	else if (s < 2 * 86400) snprintf(out, cap, "%u h ago", (unsigned)(s / 3600));
	else snprintf(out, cap, "%u days ago", (unsigned)(s / 86400));
}

// A "word=value" of a STATUS line; why= is the rest of the line.
static void st_val(const char *line, const char *key, char *out, size_t cap) {
	char k[24];
	snprintf(k, sizeof(k), " %s=", key);
	const char *s = strstr(line, k);
	out[0] = 0;
	if (!s) return;
	s += strlen(k);
	size_t l = !strcmp(key, "why") ? strlen(s) : strcspn(s, " ");
	if (l >= cap) l = cap - 1;
	memcpy(out, s, l);
	out[l] = 0;
}

// STATUS's lines, split where they are (it is asked again for each drawing).
static int st_lines(char **out, int max) {
	int k = 0;
	home_st[home_len] = 0;
	for (char *s = home_st; *s && k < max; ) {
		char *e = strchr(s, '\n');
		if (e) *e = 0;
		out[k++] = s;
		if (!e) break;
		s = e + 1;
	}
	return k;
}

static void home_draw(node_t *n) {
	char *ln[40], w[8][140], fp[24], s[200];
	int k = st_lines(ln, 40), nets = 0;
	static char key_line[160], netname[34];
	bool pub = false, member = false, leaving = false;
	g_nleave = 0;
	int r = 3, more = 0;				// the screen's next row: below the title bar and a blank line
#define NL() do { out_nl(n); r++; } while (0)
	set_state(n, N_NET_HOME);
	out_title(n, "Network");
	key_line[0] = netname[0] = 0;
	for (int i = 0; i < k; i++) {
		if (strncmp(ln[i], "node ", 5)) continue;
		int c = 0;
		for (char *t = ln[i], *e; c < 8 && *t; t = e + (*e ? 1 : 0)) {
			e = t + strcspn(t, " ");
			snprintf(w[c++], sizeof(w[0]), "%.*s", (int)(e - t), t);
		}
		if (c >= 4) {
			fingerprint(w[1], fp);
			out_mci(n, "  |15This node|07   ");
			out_text(n, strcmp(w[3], "-") ? w[3] : "(no name)");
			out_text(n, "    fingerprint ");
			out_text(n, fp);
			NL();
		}
	}
	snprintf(key_line, sizeof(key_line), "%s", fed_key_line());
	if (key_line[0]) {
		out_mci(n, "  |15Key line|07 -- what a publisher needs to add this node; copy it whole:");
		NL();
		out_text(n, key_line);				// at the left edge, nothing around it: a clean copy
		NL();
		if ((int)strlen(key_line) >= out_cols(n)) r++;	// it wrapped
	}
	NL();
	for (int i = 0; i < k; i++) {
		if (strncmp(ln[i], "network ", 8)) continue;
		char name[34], list[12], mem[8], pb[8];
		snprintf(name, sizeof(name), "%.*s", (int)strcspn(ln[i] + 8, " "), ln[i] + 8);
		st_val(ln[i], "list", list, sizeof(list));
		st_val(ln[i], "member", mem, sizeof(mem));
		st_val(ln[i], "publisher", pb, sizeof(pb));
		bool here = bbs_net_find(name) >= 0;
		pub = !strcmp(pb, "yes");
		member = !strcmp(mem, "yes");
		leaving = strstr(ln[i], " leaving") != NULL;
		if (!pub && !leaving && g_nleave < 4) snprintf(g_leave[g_nleave++], sizeof(g_leave[0]), "%.32s", name);
		char lab[40];
		utf8_pad(lab, sizeof(lab), name, 12);
		out_mci(n, "  |15");
		out_text(n, lab);
		out_mci(n, "|07");
		if (strstr(ln[i], " leaving")) out_text(n, "leaving: the request goes out at the next session");
		else if (!strcmp(mem, "yes")) {
			snprintf(s, sizeof(s), "on the list%s%s%s", !strcmp(list, "-") ? "" : " of ", !strcmp(list, "-") ? "" : list,
				!strcmp(list, "-") ? "" : " nodes");
			out_text(n, s);
			if (!strcmp(pb, "yes")) out_text(n, " -- this node publishes it");
		} else if (!strcmp(list, "-")) out_text(n, "no list yet: waiting for the first session with a peer");
		else out_mci(n, "|15NOT on the list yet|07: send your key line (J on the publisher's BBS)");
		if (!here && !leaving) out_text(n, "   (not carried here: 4 networks at most)");
		NL();
		nets++;
	}
	if (!nets) {
		out_text(n, "  This node is in no network yet: join one with the code from its");
		NL();
		out_text(n, "  publisher's letter, or start one.");
		NL();
	}
	// peers: how the last sessions went
	int np = 0;
	for (int i = 0; i < k; i++) {
		if (strncmp(ln[i], "peer ", 5)) continue;
		char id[70], hp[80], state[12], last[12], ok[12], nw[12], why[100], a1[24], a2[24], who[40];
		snprintf(id, sizeof(id), "%.*s", (int)strcspn(ln[i] + 5, " "), ln[i] + 5);
		const char *h = ln[i] + 5 + strlen(id) + 1;
		snprintf(hp, sizeof(hp), "%.*s", (int)strcspn(h, " "), h);
		st_val(ln[i], "state", state, sizeof(state));
		st_val(ln[i], "last", last, sizeof(last));
		st_val(ln[i], "ok", ok, sizeof(ok));
		st_val(ln[i], "new", nw, sizeof(nw));
		st_val(ln[i], "why", why, sizeof(why));
		if (r > out_rows(n) - 14) { more++; continue; }	// room for the menu below
		const char *nm = fed_name_of(id);
		if (nm[0]) snprintf(who, sizeof(who), "%s", nm); else fingerprint(id, who);
		if (!np++) { NL(); out_mci(n, "  |15Peers|07"); NL(); }
		utf8_pad(a1, sizeof(a1), who, 20);
		out_text(n, "    ");
		out_text(n, a1);
		if (!strcmp(state, "never")) out_text(n, strcmp(hp, "-") ? "not reached yet" : "it connects here; not yet");
		else if (!strcmp(state, "busy")) out_text(n, "talking now");
		else if (!strcmp(state, "ok")) {
			ago((uint32_t)strtoul(last, NULL, 10), a2, sizeof(a2));
			snprintf(s, sizeof(s), "%s, %s new", a2, nw);
			out_text(n, s);
		} else {
			ago((uint32_t)strtoul(last, NULL, 10), a2, sizeof(a2));
			out_mci(n, "|15failed|07 ");
			out_text(n, a2);
			out_text(n, ": ");
			out_text(n, why);
			if (strcmp(ok, "-")) { ago((uint32_t)strtoul(ok, NULL, 10), a1, sizeof(a1)); out_text(n, " (last good "); out_text(n, a1); out_text(n, ")"); }
		}
		NL();
	}
	if (more) { snprintf(s, sizeof(s), "    ... and %d more", more); out_text(n, s); NL(); }
	ui_begin(n, UI_NETHOME);
	ui_add(n, 'J', "Join a network (paste a join code)", NULL);
	if (nets < 4) ui_add(n, 'S', "Start a network", NULL);
	static char leave_lab[60];
	if (g_nleave == 1) { snprintf(leave_lab, sizeof(leave_lab), "Leave %s", g_leave[0]); ui_add(n, 'L', leave_lab, NULL); }
	else if (g_nleave) ui_add(n, 'L', "Leave a network", NULL);
	ui_add(n, 'F', "Forums", NULL);
	if (fed_published()) {
		static char cnt[8], lab[60];
		int j = join_pending();
		snprintf(cnt, sizeof(cnt), "%d", j);
		if (fed_published() == 1) snprintf(lab, sizeof(lab), "Nodes of %s, join and leave requests", fed_published_net(0));
		else snprintf(lab, sizeof(lab), "Nodes, join and leave requests");
		ui_add(n, 'N', lab, j ? cnt : NULL);
	}
	(void)netname; (void)pub; (void)leaving;
	ui_add(n, 'R', "Refresh", NULL);
	ui_add(n, 'Q', "Back", NULL);
	(void)member;
	NL();
	ui_draw(n, r, NULL);
#undef NL
}

static void home_answer(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	if (node < 0 || !n || n->state != N_NET_WAIT || n->net_tag != tag) return;
	if (strncmp(line, "OK", 2) || len >= sizeof(home_st)) {
		out_nl(n);
		out_text(n, !strncmp(line, "ERR ?", 5) ? "This fed is older: it does not say its status. Update fed." : line);
		out_nl(n);
		anykey(n, N_SYSOP);
		return;
	}
	memcpy(home_st, data, len);
	home_len = len;
	home_draw(n);
}

static void home_show(node_t *n) {
	if (!is_sysop(n)) return;
	if (!bbs_cfg.fed[0]) {
		out_title(n, "Network");
		out_text(n, "  This BBS has no fed: line in bbs.cfg -- it runs alone. A node of its own");
		out_nl(n);
		out_text(n, "  (fed) joins it to a network: docs/quickstart.md.");
		out_nl(n);
		anykey(n, N_SYSOP);
		return;
	}
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA, "STATUS\n", home_answer)) {
		out_title(n, "Network");
		out_text(n, "  This BBS's fed is not running just now (bbs.cfg: fed: ");
		out_text(n, bbs_cfg.fed);
		out_text(n, ").");
		out_nl(n);
		anykey(n, N_SYSOP);
	}
}

void network_show(node_t *n) { n->ui_id = 0; home_show(n); }

// fed's answer to JOIN, NETWORK NEW or LEAVE.
static void home_done(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	char net[34] = "", word[12] = "";
	(void)data; (void)len;
	if (node < 0 || !n || n->state != N_NET_WAIT || n->net_tag != tag) return;
	out_nl(n);
	bool ok = !strncmp(line, "OK ", 3);
	if (ok) {
		snprintf(word, sizeof(word), "%.*s", (int)strcspn(line + 3, " "), line + 3);
		const char *nm = line + 3 + strlen(word);
		if (*nm == ' ') nm++;
		snprintf(net, sizeof(net), "%.*s", (int)strcspn(nm, " :"), nm);
	}
	if (!ok) {
		out_mci(n, "|15fed would not:|07 ");
		out_text(n, !strncmp(line, "ERR ", 4) ? line + 4 : line);
		out_nl(n);
		bbs_logf("node %d: %s: fed would not: %s", nidx(n) + 1, n->user.handle, line);
		anykey(n, N_NET_HOME);
		return;
	}
	bbs_logf("node %d: %s: %s", nidx(n) + 1, n->user.handle, line);
	out_mci(n, "|15Done.|07 ");
	if (!strcmp(word, "started")) { out_text(n, net); out_text(n, " started, this node its publisher."); }
	else out_text(n, line + 3);
	out_nl(n);
	out_nl(n);
	if (!strcmp(word, "joined") || !strcmp(word, "updated") || !strcmp(word, "already")) {
		fed_network_add(net);
		if (bbs_net_find(net) >= 0) {
			out_text(n, "The network's forums arrive once this node is on its list and has");
			out_nl(n);
			out_text(n, "talked with its peer -- a few minutes. This screen shows how it goes.");
		} else {
			out_text(n, "This BBS carries the forums of 4 networks at most: fed follows the new");
			out_nl(n);
			out_text(n, "one, but its forums are not carried here.");
		}
		out_nl(n);
		anykey(n, N_NET_HOME);
		return;
	}
	if (!strcmp(word, "started")) {
		const char *key = strchr(line + 3 + strlen(word) + 1, ' ');
		fed_network_add(net);
		snprintf(n->net_new, sizeof(n->net_new), "%s", net);
		out_mci(n, "|15The publisher key|07 -- publish it where joining sysops can check it:");
		out_nl(n);
		out_text(n, key ? key + 1 : "?");
		out_nl(n);
		out_nl(n);
		out_mci(n, "|15Back up publisher-");
		out_text(n, net);
		out_mci(n, ".key|07 (beside fed.cfg) somewhere safe:");
		out_nl(n);
		out_text(n, "the network's list can be signed with nothing else.");
		out_nl(n);
		out_nl(n);
		if (bbs_net_find(net) < 0) { anykey(n, N_NET_HOME); return; }
		set_state(n, N_NET_SHARE);
		out_mci(n, "Put all of this BBS's forums on it? |15[Y/n]|07 ");
		return;
	}
	if (!strcmp(word, "leaving") || !strcmp(word, "left")) {
		if (bbs_net_find(net) >= 0) { forums_left(net); fed_network_drop(net); }
		out_text(n, "This BBS's forums of that network are local now, their messages kept.");
		out_nl(n);
	}
	anykey(n, N_NET_HOME);
}

static void home_ask(node_t *n, const char *req) {
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	out_nl(n);
	out_text(n, "Asking fed ...");
	if (!fed_ask(nidx(n), n->net_tag, ASK_LINE, req, home_done)) {
		out_text(n, "\r\nThis BBS's fed is not there just now.\r\n");
		anykey(n, N_NET_HOME);
	}
}

static void home_key(node_t *n, uint32_t k) {
	if (!(k = ui_key(n, k))) return;
	switch (upper(k)) {
	case 'J':
		out_cls(n);
		out_title(n, "Join a network");
		out_text(n, "  Paste the join code from the publisher's letter: zfed2join:... -- all of");
		out_nl(n);
		out_text(n, "  it; if it comes in pieces, paste each, and Enter after each.");
		out_nl(n);
		out_nl(n);
		n->net_code[0] = 0;
		field(n, N_NET_CODE, "|15Join code|07: ", FIELD_MAX - 1, false, NULL);
		return;
	case 'S':
		out_cls(n);
		out_title(n, "Start a network");
		out_text(n, "  This node becomes its publisher: it keeps the list of nodes, and the");
		out_nl(n);
		out_text(n, "  sysops who want to join ask here (J on the main menu, by SSH).");
		out_nl(n);
		out_nl(n);
		field(n, N_NET_NEWNAME, "|15Its name|07 (a-z 0-9 -, at most 32): ", 32, false, NULL);
		return;
	case 'L': {
		char pr[200], names[150];
		if (!g_nleave) return;
		if (g_nleave > 1) {
			names_list(names, sizeof(names), g_leave, g_nleave);
			snprintf(pr, sizeof(pr), "|15Leave which network|07 (%s): ", names);
			out_nl(n);
			field(n, N_NET_LEAVENAME, pr, 32, false, NULL);
			return;
		}
		leave_ask(n, g_leave[0]);
		return;
	}
	case 'F': forums_edit_show(n); return;
	case 'N': {
		char pr[200], names[150], list[4][33];
		int k = fed_published();
		if (!k) return;
		if (k == 1) { snprintf(n->net_pub, sizeof(n->net_pub), "%s", fed_published_net(0)); nodes_show(n); return; }
		for (int i = 0; i < k && i < 4; i++) snprintf(list[i], sizeof(list[i]), "%s", fed_published_net(i));
		names_list(names, sizeof(names), list, k < 4 ? k : 4);
		snprintf(pr, sizeof(pr), "|15Which network's nodes|07 (%s): ", names);
		out_nl(n);
		field(n, N_NET_PUBNAME, pr, 32, false, list[0]);
		return;
	}
	case 'R': home_show(n); return;
	case 'Q': case K_ESC: n->ui_id = 0; sysop_menu(n); return;
	}
}

// Leave net? -- asked, then fed's LEAVE.
static void leave_ask(node_t *n, const char *net) {
	{
		snprintf(n->net_new, sizeof(n->net_new), "%s", net);
		out_nl(n);
		out_mci(n, "  Leave |15");
		out_text(n, net);
		out_mci(n, "|07? fed asks its publisher to take this node off the list, signed by");
		out_nl(n);
		out_text(n, "  this node's key, and takes the network out of fed.cfg; this BBS's forums of");
		out_nl(n);
		out_text(n, "  it become local, their messages kept.");
		out_nl(n);
		set_state(n, N_NET_LEAVE);
		out_mci(n, "  Leave it? |15[y/N]|07 ");
	}
}

// A join code or key line arriving in pieces: what has come so far,
// whitespace out. 1 complete, 0 more to come, -1 not one.
static int code_piece(node_t *n, const char *piece, bool key_line) {
	size_t o = strlen(n->net_code);
	for (const char *s = piece; *s && o + 1 < sizeof(n->net_code); s++)
		if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') n->net_code[o++] = *s;
	n->net_code[o] = 0;
	const char *pre = key_line ? "zfed2:" : "zfed2join:";
	size_t pl = strlen(pre);
	if (strncmp(n->net_code, pre, o < pl ? o : pl)) return -1;
	if (key_line) {
		if (o > 135) return -1;
		for (size_t i = 6; i < o; i++) {
			char c = n->net_code[i];
			bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
			if (i == 70 ? c != ':' : !hex) return -1;
		}
		return o == 135 ? 1 : 0;
	}
	for (size_t i = pl; i < o; i++) {
		char c = n->net_code[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == ':' || c == '.' || c == '@'))
			return -1;
	}
	// complete: five fields, three of 64 hex digits, then @host:port
	const char *at = strchr(n->net_code, '@');
	if (!at) return o + 1 >= sizeof(n->net_code) ? -1 : 0;
	const char *pc = strrchr(at, ':');
	return pc && pc[1] >= '0' && pc[1] <= '9' ? 1 : 0;
}

// -- keys and fields --

void network_key(node_t *n, uint32_t k) {
	use_net(n);
	char *lines[JOINS_KEEP];
	if (n->state == N_NET_HOME) { home_key(n, k); return; }
	if (n->state == N_NET_LEAVE) {
		char req[60];
		if (k != 'y' && k != 'Y') { home_show(n); return; }
		snprintf(req, sizeof(req), "LEAVE %s\n", n->net_new);
		home_ask(n, req);
		return;
	}
	if (n->state == N_NET_SHARE) {
		bool yes = k == 'y' || k == 'Y' || k == K_ENTER;
		out_nl(n);
		if (yes) {
			int c = forums_share_all(n->net_new);
			out_fmt(n, "%d forum%s on %s now. Sysop, F changes which.\r\n", c, c == 1 ? "" : "s", n->net_new);
			bbs_logf("node %d: %s put %d forums on %s", nidx(n) + 1, n->user.handle, c, n->net_new);
		} else out_text(n, "None yet: Sysop, F, T puts a forum on it.\r\n");
		anykey(n, N_NET_HOME);
		return;
	}
	if (n->state == N_NET_REVIEW) { review_key(n, k); return; }
	if (n->state == N_JOIN) {
		switch (upper(k)) {
		case 'N': {
			out_nl(n);
			memset(&n->jn, 0, sizeof(n->jn));
			n->net_code[0] = 0; field(n, N_JOIN_LINE, "|15Key line|07: ", FIELD_MAX - 1, false, NULL);
			return;
		}
		case 'W': {
			int c = tab_load(rel("join-requests"), lines, JOINS_KEEP), mine = join_mine(n, lines, c);
			if (mine >= 0) join_drop(mine);
			out_text(n, "\r\nWithdrawn.\r\n");
			anykey(n, N_MENU);
			return;
		}
		default: show_menu(n); return;
		}
	}
	if (n->state == N_JOIN_CONFIRM) {
		bool yes = k == 'y' || k == 'Y' || k == K_ENTER;
		if (n->net_confirm == 'A') {			// try again?
			if (yes) { out_nl(n); memset(&n->jn, 0, sizeof(n->jn)); n->net_code[0] = 0; field(n, N_JOIN_LINE, "|15Key line|07: ", FIELD_MAX - 1, false, NULL); }
			else show_menu(n);
			return;
		}
		if (!yes) { out_text(n, "\r\nNot sent.\r\n"); anykey(n, N_MENU); return; }
		join_store(n);
		bbs_logf("node %d: %s asks to join with node %s", nidx(n) + 1, n->user.handle, n->jn.name);
		out_nl(n);
		out_mci(n, "|15Your request is with the sysop.|07 A letter comes here when they decide.");
		out_nl(n);
		anykey(n, N_MENU);
		return;
	}
	if (n->state == N_NET_CONFIRM) {
		row_t r;
		char kl[160], words[500];
		bool yes = k == 'y' || k == 'Y';
		if (!yes || !net_parse() || !net_row(n->ui_bar, &r)) { net_draw(n); return; }
		snprintf(kl, sizeof(kl), "zfed2:%s:%s", r.id, r.pin);
		if (n->net_confirm == 'D') {
			// off the list, and remembered here: enabling it is one key
			char sy[40], ad[80];
			tab_flat(sy, sizeof(sy), r.sysop);
			tab_flat(ad, sizeof(ad), r.addr);
			snprintf(net_pending_line, sizeof(net_pending_line), "%u\t%s\t%s\t%s\t%s", (unsigned)plat_now(), r.name, kl, sy, ad);
			snprintf(words, sizeof(words), "remove %s", r.name);
		} else if (n->net_confirm == 'E') {
			char sy[40], ad[80];
			word(sy, sizeof(sy), r.sysop);
			word(ad, sizeof(ad), r.addr);
			int o = snprintf(words, sizeof(words), "add %s %s", r.name, kl);
			if (sy[0]) o += snprintf(words + o, sizeof(words) - (size_t)o, " sysop=%s", sy);
			if (ad[0]) snprintf(words + o, sizeof(words) - (size_t)o, " addr=%s", ad);
			net_pending_drop = n->ui_bar - net_count();
		} else if (r.disabled) {
			// a disabled node removed: it is only here
			int c = tab_load(rel("nodes-disabled"), lines, DISABLED_KEEP), i = n->ui_bar - net_count();
			if (i >= 0 && i < c) {
				memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(c - i - 1));
				tab_store(rel("nodes-disabled"), lines, c - 1, NULL, DISABLED_KEEP);
			}
			bbs_logf("node %d: %s forgot the disabled node %s", nidx(n) + 1, n->user.handle, r.name);
			net_draw(n);
			return;
		} else snprintf(words, sizeof(words), "remove %s", r.name);
		net_change(n, words);
		return;
	}
	if (n->state != N_NET) return;
	int rows = net_rows(), was = n->ui_bar;
	if (!net_parse()) { net_reload(n); return; }
	switch (k < 128 ? upper(k) : k) {
	case K_UP: if (n->ui_bar > 0) n->ui_bar--; break;
	case K_DOWN: if (n->ui_bar + 1 < rows) n->ui_bar++; break;
	case K_HOME: case K_PGUP: n->ui_bar = 0; break;
	case K_END: case K_PGDN: n->ui_bar = rows ? rows - 1 : 0; break;
	case 'R':
		if (!join_pending()) { net_keys(n, "No join requests."); return; }
		n->net_req = 0;
		review_show(n);
		return;
	case 'D': case 'X': {
		row_t r;
		char q[120];
		if (!net_row(n->ui_bar, &r)) return;
		if (!r.disabled && !strcmp(r.id, fed_self())) { net_keys(n, "Not this node: it holds the list."); return; }
		n->net_confirm = (char)upper(k) == 'D' ? (r.disabled ? 'E' : 'D') : 'X';
		snprintf(q, sizeof(q), " %s %s%s? |15y/n|07", n->net_confirm == 'E' ? "Enable" : n->net_confirm == 'D' ? "Disable" : "Remove",
			r.name, n->net_confirm == 'X' && !r.disabled ? " from the network" : "");
		set_state(n, N_NET_CONFIRM);
		net_keys(n, q);
		return;
	}
	case 'Q': case K_ESC: case K_ENTER:
		n->ui_id = 0;
		home_show(n);
		return;
	default: return;
	}
	if (was == n->ui_bar) return;
	int p = net_page(n);
	if (!n->ansi || n->ui_bar < n->ui_row || n->ui_bar >= n->ui_row + p) { net_draw(n); return; }
	net_draw_row(n, was);
	net_draw_row(n, n->ui_bar);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

void network_field(node_t *n) {
	use_net(n);
	char v[FIELD_MAX];
	snprintf(v, sizeof(v), "%s", n->field);
	// a pasted line: its blanks at either end let go
	char *s = v;
	while (*s == ' ') s++;
	for (size_t l = strlen(s); l && s[l - 1] == ' '; ) s[--l] = 0;
	switch (n->state) {
	case N_JOIN_NET:
		if (!s[0]) { show_menu(n); return; }
		if (!fed_publisher_of(s)) { out_mci(n, "|12Not a network this BBS adds nodes to.|07\r\n"); join_show(n); return; }
		snprintf(n->net_pub, sizeof(n->net_pub), "%.32s", s);
		join_form(n);
		return;
	case N_NET_LEAVENAME: {
		bool ok = false;
		for (int i = 0; i < g_nleave; i++) if (!strcmp(g_leave[i], s)) ok = true;
		if (!ok) { home_show(n); return; }
		leave_ask(n, s);
		return;
	}
	case N_NET_PUBNAME:
		if (!s[0] || !fed_publisher_of(s)) { home_show(n); return; }
		snprintf(n->net_pub, sizeof(n->net_pub), "%.32s", s);
		nodes_show(n);
		return;
	case N_JOIN_LINE: {
		// a key line, whole or in pieces (a wrapped copy): whitespace ignored
		if (!s[0] && !n->net_code[0]) { show_menu(n); return; }
		int c = code_piece(n, s, true);
		if (c < 0 || (!s[0] && c == 0)) {
			n->net_code[0] = 0;
			out_mci(n, "|15That is not a key line|07 -- zfed2: and 128 hex digits, from |15fed key|07.\r\n");
			field(n, N_JOIN_LINE, "|15Key line|07: ", FIELD_MAX - 1, false, NULL);
			return;
		}
		if (!c) { field(n, N_JOIN_LINE, "|15... the rest|07: ", FIELD_MAX - 1, false, NULL); return; }
		for (char *q = n->net_code; *q; q++) if (*q >= 'A' && *q <= 'F') *q = (char)(*q + 32);
		snprintf(n->jn.line, sizeof(n->jn.line), "%.135s", n->net_code);
		n->net_code[0] = 0;
		field(n, N_JOIN_NAME, "|15Your node's name|07 (a-z 0-9 -): ", 32, false, NULL);
		return;
	}
	case N_NET_CODE: {
		if (!s[0] && !n->net_code[0]) { home_show(n); return; }
		int c = code_piece(n, s, false);
		if (c < 0 || (!s[0] && c == 0)) {
			n->net_code[0] = 0;
			out_mci(n, "|15That is not a join code|07 -- zfed2join:..., from the publisher's letter.\r\n");
			field(n, N_NET_CODE, "|15Join code|07: ", FIELD_MAX - 1, false, NULL);
			return;
		}
		if (!c) { field(n, N_NET_CODE, "|15... the rest|07: ", FIELD_MAX - 1, false, NULL); return; }
		char req[FIELD_MAX + 16];
		snprintf(req, sizeof(req), "JOIN %s\n", n->net_code);
		n->net_code[0] = 0;
		home_ask(n, req);
		return;
	}
	case N_NET_NEWNAME: {
		if (!s[0]) { home_show(n); return; }
		bool ok = strlen(s) <= 32;
		for (const char *q = s; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '-')) ok = false;
		if (!ok) { out_mci(n, "|12a-z 0-9 -, at most 32.|07\r\n"); field(n, N_NET_NEWNAME, "|15Its name|07: ", 32, false, NULL); return; }
		snprintf(n->net_new, sizeof(n->net_new), "%.32s", s);
		out_text(n, "  Where nodes that join reach this one: its host name and fed's port (listen:");
		out_nl(n);
		out_text(n, "  in fed.cfg) -- bbs.example.com:9070.");
		out_nl(n);
		field(n, N_NET_NEWADDR, "|15This node's address|07: ", 79, false, NULL);
		return;
	}
	case N_NET_NEWADDR: {
		char req[160], a[80];
		word(a, sizeof(a), s);
		const char *pc = strrchr(a, ':');
		if (!pc || pc == a || atoi(pc + 1) < 1 || atoi(pc + 1) > 65535) {
			out_mci(n, "|12host:port|07, as nodes that join will reach it.\r\n");
			field(n, N_NET_NEWADDR, "|15This node's address|07: ", 79, false, NULL);
			return;
		}
		snprintf(req, sizeof(req), "NETWORK NEW %s addr=%s\n", n->net_new, a);
		home_ask(n, req);
		return;
	}
	case N_JOIN_NAME:
		if (!s[0]) { field(n, N_JOIN_NAME, "|15Your node's name|07 (a-z 0-9 -): ", 32, false, NULL); return; }
		word(n->jn.name, sizeof(n->jn.name), s);
		field(n, N_JOIN_ADDR, "|15Its address|07 (host:port; Enter if it connects out): ", 79, false, NULL);
		return;
	case N_JOIN_ADDR: {
		word(n->jn.addr, sizeof(n->jn.addr), s);
		char h[40];
		word(h, sizeof(h), n->user.handle);
		field(n, N_JOIN_SYSOP, "|15Its sysop|07 (one word): ", 32, false, h);
		return;
	}
	case N_JOIN_SYSOP:
		word(n->jn.sysop, sizeof(n->jn.sysop), s);
		join_check(n);
		return;
	default:
		return;
	}
}
