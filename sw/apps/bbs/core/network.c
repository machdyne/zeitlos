/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- joining the network from the BBS, and the sysop's network
 * screens. docs/bbs.md, "The network".
 *
 * Only where this BBS's fed holds the network's publisher key (PUBLISHER):
 *
 *   J (main menu, any user, by SSH)  a form: a node's key line, its name,
 *                                    address and sysop -- checked by fed
 *                                    (ADMIN check-add) before the sysop
 *                                    ever sees it
 *   S, N (the sysop)                 the node list; disable, enable,
 *                                    remove; R the join requests: yes,
 *                                    no, or later
 *
 * fed owns the list: every change is fed's own command run through its
 * local interface (ADMIN add / remove), checked as members check it. The
 * BBS owns the requests -- they are from its users -- and remembers the
 * nodes it disabled, to put them back with one key:
 *
 *   <datadir>/join-requests   time, user id, handle, node, key line, sysop, address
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
#define DISABLED_KEEP 200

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

int join_pending(void) {
	char *lines[JOINS_KEEP];
	return fed_publisher() ? tab_load("join-requests", lines, JOINS_KEEP) : 0;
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
	int k = tab_load("join-requests", lines, JOINS_KEEP), mine = join_mine(n, lines, k);
	if (mine >= 0) { memmove(lines + mine, lines + mine + 1, sizeof(char *) * (size_t)(k - mine - 1)); k--; }
	tab_flat(h, sizeof(h), n->user.handle);
	snprintf(line, sizeof(line), "%u\t%u\t%s\t%s\t%s\t%s\t%s", (unsigned)plat_now(), (unsigned)n->user.id, h,
		n->jn.name, n->jn.line, n->jn.sysop, n->jn.addr);
	tab_store("join-requests", lines, k, line, JOINS_KEEP);
}

// Request number i taken out of the file.
static void join_drop(int i) {
	char *lines[JOINS_KEEP];
	int k = tab_load("join-requests", lines, JOINS_KEEP);
	if (i < 0 || i >= k) return;
	memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(k - i - 1));
	tab_store("join-requests", lines, k - 1, NULL, JOINS_KEEP);
}

// -- joining: the form, for any user, by SSH --

static void join_keys(node_t *n, const char *keys) {
	out_status(n, keys);
}

void join_show(node_t *n) {
	char *lines[JOINS_KEEP];
	set_state(n, N_JOIN);
	out_title(n, "Join the network");
	if (!fed_publisher()) {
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
	int k = tab_load("join-requests", lines, JOINS_KEEP), mine = join_mine(n, lines, k);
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
	field(n, N_JOIN_LINE, "|15Key line|07: ", 136, false, NULL);
}

static void join_answer(int node, uint32_t tag, const char *line, const char *data, uint32_t len) {
	node_t *n = bbs_node[node];
	char why[200], fp[24];
	if (n->state != N_JOIN_WAIT || n->net_tag != tag) return;		// no longer waiting for it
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
	int o = snprintf(req, sizeof(req), "ADMIN %s check-add %s %s", bbs_fed_network, n->jn.name, n->jn.line);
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
	int d = tab_load("nodes-disabled", lines, DISABLED_KEEP);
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
	return net_count() + tab_load("nodes-disabled", lines, DISABLED_KEEP);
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
	else if (j) snprintf(s, sizeof(s), " |15R|07 join requests (%d)   |15D|07 disable/enable   |15X|07 remove   |15Q|07 back", j);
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
	snprintf(t, sizeof(t), "Network: %s", bbs_fed_network);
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
	if (strncmp(line, "OK", 2) || len >= sizeof(net_js)) {
		out_nl(n);
		out_text(n, "fed did not give the list: ");
		out_text(n, line);
		out_nl(n);
		anykey(n, N_SYSOP);
		return;
	}
	memcpy(net_js, data, len);
	net_len = len;
	net_js[len] = 0;
	if (!net_parse()) { out_text(n, "\r\nThe list does not parse.\r\n"); anykey(n, N_SYSOP); return; }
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
	snprintf(req, sizeof(req), "LIST %s\n", bbs_fed_network);
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA, req, net_answer_list)) {
		out_text(n, "\r\nThis BBS's fed is not there just now.\r\n");
		anykey(n, N_SYSOP);
	}
}

void network_show(node_t *n) {
	if (!is_sysop(n) || !fed_publisher()) return;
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
		anykey(n, N_SYSOP);
		return;
	}
	char *lines[DISABLED_KEEP];
	if (net_pending_line[0]) {
		int k = tab_load("nodes-disabled", lines, DISABLED_KEEP);
		tab_store("nodes-disabled", lines, k, net_pending_line, DISABLED_KEEP);
	} else if (net_pending_drop >= 0) {
		int k = tab_load("nodes-disabled", lines, DISABLED_KEEP);
		if (net_pending_drop < k) {
			memmove(lines + net_pending_drop, lines + net_pending_drop + 1, sizeof(char *) * (size_t)(k - net_pending_drop - 1));
			tab_store("nodes-disabled", lines, k - 1, NULL, DISABLED_KEEP);
		}
	}
	net_pending_line[0] = 0;
	net_pending_drop = -1;
	if (n->net_confirm == 'Y' && n->net_req >= 0) {
		// approved: the request gone, and the letter with what their node needs
		char *jl[JOINS_KEEP], uid[16], h[USER_HANDLE_BYTES], name[40], addr[80], body[1400], self_addr[80] = "";
		int k = tab_load("join-requests", jl, JOINS_KEEP);
		if (n->net_req < k) {
			tab_field(jl[n->net_req], 1, uid, sizeof(uid));
			tab_field(jl[n->net_req], 2, h, sizeof(h));
			tab_field(jl[n->net_req], 3, name, sizeof(name));
			tab_field(jl[n->net_req], 6, addr, sizeof(addr));
			for (int i = 0; i < net_count(); i++) {
				row_t r;
				if (net_row(i, &r) && !strcmp(r.id, fed_self())) snprintf(self_addr, sizeof(self_addr), "%s", r.addr);
			}
			snprintf(body, sizeof(body),
				"Your node %s is on the %s network now.\n\n"
				"Put these two lines in your node's fed.cfg, as they are:\n\n"
				"network: %s %s\n"
				"peer: %s%s%s\n\n"
				"Then restart fed (on Linux: sudo systemctl restart fed; on a board:\n"
				"run fed again). Your node connects to this one, takes the network's\n"
				"list, and the forums arrive.\n\n"
				"Its address on the list: %s.\n"
				"docs/bbs_deploy.md in github.com/machdyne/zeitlos has the details.\n",
				name, bbs_fed_network, bbs_fed_network, fed_publisher(), fed_key_line(), " ",
				self_addr[0] ? self_addr : "<this BBS's node's address: ask the sysop>",
				addr[0] ? addr : "none -- it connects out");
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
	bbs_logf("node %d: %s changed the network's list (%c)", nidx(n) + 1, n->user.handle, n->net_confirm);
	n->net_req = -1;
	net_reload(n);
}

// fed's command, and what to do when it is done.
static void net_change(node_t *n, const char *words) {
	char req[600];
	snprintf(req, sizeof(req), "ADMIN %s %s\n", bbs_fed_network, words);
	set_state(n, N_NET_WAIT);
	n->net_tag++;
	out_nl(n);
	out_text(n, "Asking fed ...");
	if (!fed_ask(nidx(n), n->net_tag, ASK_DATA2, req, net_answer_change)) {
		out_text(n, "\r\nThis BBS's fed is not there just now.\r\n");
		anykey(n, N_SYSOP);
	}
}

// -- the sysop: a join request on the screen --

static void review_show(node_t *n) {
	char *lines[JOINS_KEEP], t[16], uid[16], h[USER_HANDLE_BYTES], name[40], kl[160], sysop[40], addr[80], fp[24], s[200], w[24];
	int k = tab_load("join-requests", lines, JOINS_KEEP);
	if (n->net_req >= k) n->net_req = 0;
	if (!k) { n->net_req = -1; net_draw(n); return; }
	tab_field(lines[n->net_req], 0, t, sizeof(t));
	tab_field(lines[n->net_req], 1, uid, sizeof(uid));
	tab_field(lines[n->net_req], 2, h, sizeof(h));
	tab_field(lines[n->net_req], 3, name, sizeof(name));
	tab_field(lines[n->net_req], 4, kl, sizeof(kl));
	tab_field(lines[n->net_req], 5, sysop, sizeof(sysop));
	tab_field(lines[n->net_req], 6, addr, sizeof(addr));
	set_state(n, N_NET_REVIEW);
	snprintf(s, sizeof(s), "Join request %d of %d", n->net_req + 1, k);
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
	int count = tab_load("join-requests", lines, JOINS_KEEP);
	if (!k || n->net_req >= count) { review_show(n); return; }		// shown afresh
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
			"Questions: write to the sysop here.\n", name, bbs_fed_network);
		letter((uint32_t)strtoul(uid, NULL, 10), h, "Your request to join the network", body);
		bbs_logf("node %d: %s declined %s's node %s", nidx(n) + 1, n->user.handle, h, name);
		join_drop(n->net_req);
		review_show(n);
		return;
	case 'S':
		n->net_req = n->net_req + 1 < count ? n->net_req + 1 : 0;
		review_show(n);
		return;
	case 'Q': case K_ESC:
		n->net_req = -1;
		net_draw(n);
		return;
	}
}

// -- keys and fields --

void network_key(node_t *n, uint32_t k) {
	char *lines[JOINS_KEEP];
	if (n->state == N_NET_REVIEW) { review_key(n, k); return; }
	if (n->state == N_JOIN) {
		switch (upper(k)) {
		case 'N': {
			out_nl(n);
			memset(&n->jn, 0, sizeof(n->jn));
			field(n, N_JOIN_LINE, "|15Key line|07: ", 136, false, NULL);
			return;
		}
		case 'W': {
			int c = tab_load("join-requests", lines, JOINS_KEEP), mine = join_mine(n, lines, c);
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
			if (yes) { out_nl(n); memset(&n->jn, 0, sizeof(n->jn)); field(n, N_JOIN_LINE, "|15Key line|07: ", 136, false, NULL); }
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
			int c = tab_load("nodes-disabled", lines, DISABLED_KEEP), i = n->ui_bar - net_count();
			if (i >= 0 && i < c) {
				memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(c - i - 1));
				tab_store("nodes-disabled", lines, c - 1, NULL, DISABLED_KEEP);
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
		sysop_menu(n);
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
	char v[FIELD_MAX];
	snprintf(v, sizeof(v), "%s", n->field);
	// a pasted line: its blanks at either end let go
	char *s = v;
	while (*s == ' ') s++;
	for (size_t l = strlen(s); l && s[l - 1] == ' '; ) s[--l] = 0;
	switch (n->state) {
	case N_JOIN_LINE:
		if (!s[0]) { show_menu(n); return; }
		if (strncmp(s, "zfed2:", 6) || strlen(s) != 135) {
			out_mci(n, "|15That is not a key line|07 -- zfed2: and 128 hex digits, from |15fed key|07.\r\n");
			field(n, N_JOIN_LINE, "|15Key line|07: ", 136, false, NULL);
			return;
		}
		snprintf(n->jn.line, sizeof(n->jn.line), "%s", s);
		field(n, N_JOIN_NAME, "|15Your node's name|07 (a-z 0-9 -): ", 32, false, NULL);
		return;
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
