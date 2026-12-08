/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- reading and writing messages: the forum list, an area's menu,
 * the reader, the new-scan, and the editor. docs/bbs.md, "Messages".
 *
 * The mail is area 0 and goes through all of it too; what makes it mail
 * is that a caller only sees the messages addressed to them, and that
 * "read" is a flag on the message rather than a last-read number.
 *
 * The editor is a line editor, so it works on every terminal, plain
 * ASCII included: a numbered prompt per line, words wrapped as they are
 * typed, and commands on a line of their own that start with /.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bbs_int.h"
#include "../../../common/zetta.h"

#define ED_LINE_CHARS 76
#define ED_LINES_MAX  200
#define QUOTE_LINES   40

static void editor_prompt(node_t *n, const char *carry);
static void zed_start(node_t *n, bool reply);
static void editor_save(node_t *n);

// A letter's To: a handle here, or handle@node on the network. NULL if
// it will do -- `norm` then the address as it is to be kept (the user's
// own spelling; @this-node dropped) -- else why not.
static const char *mail_to_check(const char *v, char *norm, size_t cap) {
	char handle[USER_HANDLE_BYTES];
	user_t u;
	if (!v[0]) return "Who to? A handle, or handle@node.";
	const char *at = strchr(v, '@');
	if (at) {
		const char *node = at + 1;
		if (at == v || !*node || strchr(node, '@') || strchr(v, ' ')) return "An address is handle@node.";
		snprintf(handle, sizeof(handle), "%.*s", (int)(at - v), v);
		if (utf8_chars(handle) > BBS_HANDLE_MAX) return "That handle is too long to be one.";
		if (!fed_node_name()[0] || strcmp(node, fed_node_name())) {
			char nm[33], net[33];
			const char *why = fed_node_resolve(node, nm, net);
			if (why) return why;
			if (norm) snprintf(norm, cap, "%s", v);
			return NULL;
		}
		v = handle;							// @this node: a letter here
	}
	int idx = users_find(v);
	if (idx < 0 || !users_read(idx, &u) || (u.flags & USER_F_DISABLED)) return "No such user.";
	if (norm) snprintf(norm, cap, "%s", u.handle);
	return NULL;
}

// Writing full-screen (zetta): with ANSI, unless the caller chose a line
// at a time in their profile.
static bool full_screen(const node_t *n) {
	return n->ansi && !(n->user.flags & USER_F_LINE_EDITOR);
}
static void post_subject(node_t *n);

static bool can_read(node_t *n, int a) {
	if (a > 0 && bbs_area[a].gone) return false;			// deleted by the sysop
	return a == 0 ? n->user.level >= 1 : n->user.level >= bbs_area[a].rlevel;
}

static bool can_write(node_t *n, int a) {
	if (a > 0 && bbs_area[a].gone) return false;
	return n->user.level >= bbs_area[a].wlevel;
}

static bool is_sysop(node_t *n) {
	return (n->user.flags & USER_F_SYSOP) != 0;
}

// A reply to this caller: its parent is theirs, and it is not.
static bool reply_to_me(node_t *n, int a, const idx_t *e) {
	idx_t p;
	return a != 0 && e->reply && e->from_id != n->user.id && n->user.id &&
		msg_idx(a, (int)e->reply, &p) && p.from_id == n->user.id;
}

// Is message `e` one this caller sees here?
static bool visible(node_t *n, int a, const idx_t *e) {
	if (e->flags & IDX_DELETED) return false;
	if (n->scan && n->scan_me) return reply_to_me(n, a, e);
	if (a != 0) return true;
	if (e->to_id != n->user.id) return false;
	return !(n->scan && (e->flags & IDX_READ));       // a new-scan: unread mail only
}

// The next message this caller sees, from `from` on (dir +1) or back
// (dir -1); 0 if there is none.
static int find_visible(node_t *n, int a, int from, int dir) {
	idx_t e[16];
	if (dir > 0) {
		for (int i = from < 1 ? 1 : from; i <= msg_count(a); ) {
			int k = msg_idx_many(a, i, e, 16);
			if (k <= 0) return 0;
			for (int j = 0; j < k; j++) if (visible(n, a, &e[j])) return i + j;
			i += k;
		}
		return 0;
	}
	for (int i = from > msg_count(a) ? msg_count(a) : from; i >= 1; i--)
		if (msg_idx(a, i, &e[0]) && visible(n, a, &e[0])) return i;
	return 0;
}

int mail_new(node_t *n) {
	return area_new(n, 0);
}

// ------------------------------------------------------------------
// the forum list
// ------------------------------------------------------------------

// Forums are numbered on screen as the caller sees them: those they
// may read, in forums.cfg's order.
static int forum_by_number(node_t *n, int want) {
	int k = 0;
	for (int a = 1; a < bbs_nareas; a++)
		if (can_read(n, a) && ++k == want) return a;
	return -1;
}

static int forums_count(node_t *n) {
	int k = 0;
	for (int a = 1; a < bbs_nareas; a++) if (can_read(n, a)) k++;
	return k;
}

// The forum list's rows: from row 3, at most this many.
static int forums_rows(node_t *n) { int r = out_rows(n) - 4; return r < 3 ? 3 : r; }

// One forum's row; the i-th the caller may read (0-based), at screen row `row`.
static void forum_row(node_t *n, int i, int row) {
	char line[400], name[24 * 4 + 1];
	int a = forum_by_number(n, i + 1);
	if (a < 0) return;
	bool bar = n->ansi && i == n->ui_bar;
	int nw = area_new(n, a), w = out_cols(n) - 1;
	if (n->ansi) out_goto(n, row, 1);
	utf8_pad(name, sizeof(name), bbs_area[a].name, 24);
	snprintf(line, sizeof(line), "%c%3d  %s %4d %6d  ", !n->ansi && i == n->ui_bar ? '>' : ' ', i + 1, name, nw, msg_count(a));
	if (bar) out_rev(n, true); else if (nw) out_bold(n, true);
	out_text(n, line);
	if (!bar && nw) out_bold(n, false);
	// the description cut to the line -- never wrapping, and never into
	// the last column, which some terminals wrap on
	int room = w - utf8_chars(line);
	if (room > 0) {
		char d[sizeof(bbs_area[0].desc) * 4 + 8];
		utf8_pad(d, sizeof(d), bbs_area[a].desc, room);
		out_text(n, d);
	}
	if (bar) out_rev(n, false);
	if (!n->ansi) out_nl(n);
}

static void forums_keys(node_t *n) {
	char s[160];
	if (n->ml_go[0]) snprintf(s, sizeof(s), " Forum #|15%s|07_   |15Enter|07 open   |15Esc|07 cancel", n->ml_go);
	else if (!n->ansi) snprintf(s, sizeof(s), " |15Forum number|07 (Enter: back): ");
	else snprintf(s, sizeof(s), " |15Up/Dn|07 move   |15Enter|07 open   |15N|07 new-scan   |15Y|07 replies to you   |15Q|07 back");
	out_status(n, s);
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

void forums_show(node_t *n) {
	char right[48];
	int k = forums_count(n), nw = 0, nf = 0;
	if (n->ui_id != UI_FORUMS) { n->ui_id = UI_FORUMS; n->ui_bar = 0; n->ui_row = 0; }
	n->ui_n = 0;
	n->ml_go[0] = 0;
	if (n->ui_bar >= k) n->ui_bar = k ? k - 1 : 0;
	for (int a = 1; a < bbs_nareas; a++) if (can_read(n, a)) { int x = area_new(n, a); nw += x; nf += x > 0; }
	if (nw) snprintf(right, sizeof(right), "%d new in %d forum%s", nw, nf, nf == 1 ? "" : "s");
	else snprintf(right, sizeof(right), "%d forum%s", k, k == 1 ? "" : "s");
	set_state(n, N_AREAS_BAR);
	out_titlebar(n, "Forums", right);
	// no dim colours for what must be read: in many colour schemes the dim
	// one IS the background
	out_mci(n, "|15    #  Forum                     New    All  About|07");
	out_nl(n);
	// a page of them, the bar on it
	int rows = forums_rows(n);
	if (n->ui_bar < n->ui_row) n->ui_row = n->ui_bar;
	if (n->ui_bar >= n->ui_row + rows) n->ui_row = n->ui_bar - rows + 1;
	for (int i = n->ui_row; i < k && i < n->ui_row + rows; i++) forum_row(n, i, 3 + i - n->ui_row);
	if (!k) out_mci(n, "\r\n  There are no forums you can read.\r\n");
	forums_keys(n);
}

static void forums_key(node_t *n, uint32_t k) {
	int count = forums_count(n), was = n->ui_bar;
	size_t gl = strlen(n->ml_go);
	if (k >= '0' && k <= '9') {
		if (gl + 1 < 4) { n->ml_go[gl] = (char)k; n->ml_go[gl + 1] = 0; }
		if (n->ansi) forums_keys(n); else { char c[2] = { (char)k, 0 }; out_text(n, c); }
		return;
	}
	if (gl && (k == K_BS || k == K_ESC)) {
		if (k == K_BS) n->ml_go[gl - 1] = 0; else n->ml_go[0] = 0;
		if (n->ansi) forums_keys(n); else if (k == K_BS) OUT_LIT(n, "\b \b");
		return;
	}
	if (k == K_ENTER) {
		int a = gl ? forum_by_number(n, atoi(n->ml_go)) : n->ansi && count ? forum_by_number(n, n->ui_bar + 1) : -1;
		n->ml_go[0] = 0;
		if (a > 0) {
			n->ui_bar = 0;
			for (int i = 0; i < count; i++) if (forum_by_number(n, i + 1) == a) n->ui_bar = i;
			n->ml_mode = ML_ALL;
			mlist_open(n, a, 0);			// entered afresh: the first new one
			return;
		}
		if (gl) { forums_show(n); return; }
		show_menu(n);						// Enter alone, no bar: back
		return;
	}
	switch (k < 128 ? upper(k) : k) {
	case K_UP: if (n->ui_bar > 0) n->ui_bar--; break;
	case K_DOWN: if (n->ui_bar + 1 < count) n->ui_bar++; break;
	case K_HOME: case K_PGUP: n->ui_bar = 0; break;
	case K_END: case K_PGDN: n->ui_bar = count ? count - 1 : 0; break;
	case 'N': newscan_start(n); return;
	case 'Y': replies_start(n); return;
	case 'Q': case K_ESC: show_menu(n); return;
	default: return;
	}
	if (was == n->ui_bar) return;
	int rows = forums_rows(n);
	if (!n->ansi || n->ui_bar < n->ui_row || n->ui_bar >= n->ui_row + rows) { forums_show(n); return; }
	forum_row(n, was, 3 + was - n->ui_row);
	forum_row(n, n->ui_bar, 3 + n->ui_bar - n->ui_row);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

// ------------------------------------------------------------------
// for the message list (msglist.c)
// ------------------------------------------------------------------

int reader_find(node_t *n, int a, int from, int dir) { return find_visible(n, a, from, dir); }
bool reader_can_read(node_t *n, int a) { return can_read(n, a); }
bool reader_can_write(node_t *n, int a) { return can_write(n, a); }

void reader_write(node_t *n, int a) {
	if (!can_write(n, a)) return;
	n->area = a;
	n->msgnum = 0;
	memset(&n->post, 0, sizeof(n->post));
	if (full_screen(n)) { zed_start(n, false); return; }
	out_nl(n);
	if (a == 0) field(n, N_POST_TO, "|15To|07 (a handle, or handle@node): ", 50, false, NULL);
	else post_subject(n);
}

// ------------------------------------------------------------------
// the reader
//
// VT100: a frame with the header, the text in a window under it that
// scrolls, the keys at the bottom. Without ANSI: the header, the text a
// page at a time (the pager), and a prompt.
// ------------------------------------------------------------------

// The message's text, while it is drawn: one caller at a time uses it.
static char rd_body[16384];
static uint32_t rd_len;

// The next line of text from *p, at most w characters, broken at a
// space where it can be; its length in bytes, *p moved past it.
static uint32_t rd_next(const char **p, const char *end, int w) {
	const char *s = *p, *q = s, *brk = NULL;
	int c = 0;
	bool over = false;
	while (q < end && *q != '\n') {
		const char *at = q;
		if (c == w) { over = true; break; }
		if (*at == ' ') brk = at;
		utf8_next(&q, end);
		c++;
	}
	if (over && brk && brk > s) { *p = brk + 1; return (uint32_t)(brk - s); }
	if (over) { *p = q; return (uint32_t)(q - s); }
	*p = q < end ? q + 1 : q;
	return (uint32_t)(q - s);
}

static int rd_width(node_t *n) { return out_cols(n) - 4; }
static int rd_height(node_t *n) { int h = out_rows(n) - 8; return h < 3 ? 3 : h; }

static int rd_count(node_t *n) {
	int k = 0, w = rd_width(n);
	for (const char *p = rd_body, *end = rd_body + rd_len; p < end; ) { rd_next(&p, end, w); k++; }
	return k;
}

// The signature, as words (docs/fed.md, "Signatures"); NULL for a local message.
static const char *sig_words(uint32_t flags) {
	static const char *const what[] = { NULL, "unsigned (not verified)", "not checked here", "Ed25519 (classical)",
		"ML-DSA-65", "SLH-DSA", "a newer algorithm" };
	int sig = (int)((flags & IDX_SIG_MASK) >> IDX_SIG_SHIFT);
	return what[sig <= SIG_NEWER ? sig : SIG_UNCHECKED];
}

// Its replies here: how many, and the first after `after` (0: any).
static int replies(int a, int num, int after, int *first) {
	idx_t e[16];
	int k = 0, last = msg_count(a);
	if (first) *first = 0;
	for (int i = num + 1; i <= last && i <= num + 2000; ) {
		int got = msg_idx_many(a, i, e, 16);
		if (got <= 0) break;
		for (int j = 0; j < got; j++)
			if (e[j].reply == (uint32_t)num && !(e[j].flags & IDX_DELETED)) {
				k++;
				if (first && !*first && i + j > after) *first = i + j;
			}
		i += got;
	}
	return k;
}

// The text's window and the line under it.
static void rd_window(node_t *n) {
	int w = rd_width(n), h = rd_height(n), row = 7;
	const char *p = rd_body, *end = rd_body + rd_len;
	for (int i = 0; i < n->rd_top && p < end; i++) rd_next(&p, end, w);
	for (int i = 0; i < h; i++) {
		out_goto(n, row + i, 1);
		out_eol(n);
		if (p < end) {
			const char *s = p;
			uint32_t l = rd_next(&p, end, w);
			out_text(n, "  ");
			out_textn(n, s, l);
		}
	}
	// the line: how far down, or the end
	char label[24];
	if (n->rd_lines <= h) snprintf(label, sizeof(label), " end of message ");
	else if (n->rd_top + h >= n->rd_lines) snprintf(label, sizeof(label), " end ");
	else snprintf(label, sizeof(label), " %d%% more ", 100 - (n->rd_top + h) * 100 / n->rd_lines);
	out_goto(n, out_rows(n) - 1, 1);
	int dashes = out_cols(n) - 1 - (int)strlen(label) - 2;
	for (int i = 0; i < dashes; i++) out_glyph(n, 0x2500);
	out_text(n, label);
	out_glyph(n, 0x2500); out_glyph(n, 0x2500);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void rd_keys(node_t *n, const char *note) {
	char s[160];
	out_goto(n, out_rows(n), 1);
	out_eol(n);
	if (note) snprintf(s, sizeof(s), " %s", note);
	else if (n->rd_jump) snprintf(s, sizeof(s), " Jump to #|15%s|07_   |15Enter|07 go   |15Esc|07 cancel", n->rd_go);
	else if (out_cols(n) < 60) snprintf(s, sizeof(s), " |15Lt/Rt [ ] R L J D ? Q|07");
	else snprintf(s, sizeof(s), " |15Lt/Rt|07 prev/next  |15[ ]|07 thread  |15R|07 reply  |15L|07 list  |15J|07 jump  "
		"|15D|07 delete  |15?|07 keys  |15Q|07");
	out_mci(n, s);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

// One header line inside the frame: a label and its value at `col`.
static void rd_field(node_t *n, int row, int col, const char *label, const char *value, int room) {
	char v[300];
	out_goto(n, row, col);
	out_bold(n, true);
	out_text(n, label);
	out_bold(n, false);
	utf8_pad(v, sizeof(v), value, room - utf8_chars(label));
	out_text(n, v);
}

static void rd_draw(node_t *n, const msg_t *m, const idx_t *e) {
	char line[200], when[20];
	int a = n->area, num = n->msgnum, cols = out_cols(n), fw = cols - 4;
	bool wide = cols >= 60;
	int nw = a == 0 ? mail_new(n) : area_new(n, a);
	if (nw) snprintf(line, sizeof(line), "#%d of %d  \xC2\xB7  %d new", num, msg_count(a), nw);
	else snprintf(line, sizeof(line), "#%d of %d", num, msg_count(a));
	out_titlebar(n, a == 0 ? "Mail" : bbs_area[a].name, line);
	// the frame
	out_goto(n, 2, 2);
	out_glyph(n, 0x250C); for (int i = 0; i < fw; i++) out_glyph(n, 0x2500); out_glyph(n, 0x2510);
	for (int r = 3; r <= 5; r++) {
		out_goto(n, r, 2); out_glyph(n, 0x2502);
		out_goto(n, r, 3 + fw); out_glyph(n, 0x2502);
	}
	out_goto(n, 6, 2);
	out_glyph(n, 0x2514); for (int i = 0; i < fw; i++) out_glyph(n, 0x2500); out_glyph(n, 0x2518);
	// inside: two columns when there is room for them
	int half = wide ? (fw - 2) / 2 : fw - 2, right = 4 + half;
	fmt_time(m->date, when);
	const char *sig = sig_words(e->flags);
	char thread[80] = "", sigs[60] = "";
	if (a == 0) snprintf(thread, sizeof(thread), "%s", m->to);
	else {
		int k = replies(a, num, 0, NULL);
		if (m->reply) snprintf(thread, sizeof(thread), "reply to #%u%s", (unsigned)m->reply, k ? "  \xC2\xB7  " : "");
		if (k) snprintf(thread + strlen(thread), sizeof(thread) - strlen(thread), "%d repl%s", k, k == 1 ? "y" : "ies");
		if (!thread[0]) snprintf(thread, sizeof(thread), "-");
	}
	if (sig) snprintf(sigs, sizeof(sigs), "%s%s", sig, (e->flags & IDX_AIR) ? ", by radio" : (e->flags & IDX_RADIO) ? ", radio" : "");
	rd_field(n, 3, 4, "From     ", m->from, half);
	rd_field(n, 4, 4, "Subject  ", m->subject, half);
	if (wide) rd_field(n, 5, 4, a == 0 ? "To       " : "Thread   ", thread, half);
	if (wide) {
		snprintf(line, sizeof(line), "%s UTC", when);
		rd_field(n, 3, right, "Date    ", line, fw - half - 2);
		if (sig) rd_field(n, 4, right, "Signed  ", sigs, fw - half - 2);
	} else {
		// narrow: one column, so the third row is the date and the
		// signature, short -- the thread is under the [ and ] keys
		static const char *const brief[] = { "", "unsigned", "not checked", "Ed25519", "ML-DSA-65", "SLH-DSA", "newer" };
		int sg = (int)((e->flags & IDX_SIG_MASK) >> IDX_SIG_SHIFT);
		snprintf(line, sizeof(line), "%.5s %.5s%s%s", when + 5, when + 11, sg ? "  " : "", sg <= SIG_NEWER ? brief[sg] : "");
		if (a == 0) rd_field(n, 5, 4, "To       ", thread, half);
		else rd_field(n, 5, 4, "Date     ", line, half);
		(void)right;
	}
	n->rd_lines = rd_count(n);
	rd_window(n);
	rd_keys(n, NULL);
}

// The keys, in the text's window, until the next key.
static void rd_help(node_t *n) {
	static const char *const help[] = {
		"Lt/Rt  N P      the next and previous message",
		"Enter           the next message",
		"Up/Dn  PgUp/PgDn  Home/End  Space   scroll the text",
		"[               the message this one replies to",
		"]               its next reply (or the next one in the thread)",
		"R               reply          D   delete (yours, or as sysop)",
		"L               the list, at this message",
		"J               jump to a message by its number",
		"Q               back to the list",
		"",
		"Any key goes back to the message.",
	};
	int h = rd_height(n);
	for (int i = 0; i < h; i++) {
		out_goto(n, 7 + i, 1);
		out_eol(n);
		if (i < (int)(sizeof(help) / sizeof(help[0]))) { out_text(n, "  "); out_text(n, help[i]); }
	}
	n->rd_help = true;
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

// A federated message's signature, and radio: one line, kept short for
// 40 columns (docs/fed.md, "Signatures"). False for a local one.
static bool show_label(node_t *n, uint32_t flags) {
	const char *sig = sig_words(flags);
	if (!sig) return false;
	out_mci(n, "  |03Signed|07   ");
	out_text(n, sig);
	if (flags & IDX_AIR) out_text(n, ", by radio");
	else if (flags & IDX_RADIO) out_text(n, ", radio");
	out_nl(n);
	return true;
}

static void show_msg(node_t *n, int num) {
	msg_t m;
	idx_t e;
	char when[20], line[300];
	int a = n->area;
	if (!msg_head(a, num, &m, &e)) {
		out_mci(n, "|12That message cannot be read.|07\r\n");
		anykey(n, N_MENU);
		return;
	}
	n->msgnum = num;
	n->rd_top = 0;
	n->rd_jump = n->rd_help = false;

	// Read, as far as this caller goes.
	if (a == 0) {
		if (e.to_id == n->user.id && !(e.flags & IDX_READ)) { e.flags |= IDX_READ; msg_idx_write(a, num, &e); }
	} else if (n->scan && n->scan_me) {
		// the replies scan: seen, without the rest of the forum marked read
		if ((uint32_t)num > n->repread[a]) { n->repread[a] = (uint32_t)num; n->lastread_dirty = true; }
	} else if ((uint32_t)num > n->lastread[a]) {
		n->lastread[a] = (uint32_t)num;
		n->lastread_dirty = true;
	}

	if (n->ansi) {
		rd_len = msg_body(a, &m, rd_body, sizeof(rd_body) - 1);
		rd_body[rd_len] = 0;
		set_state(n, N_READ);
		rd_draw(n, &m, &e);
		return;
	}

	snprintf(line, sizeof(line), "%s  #%d of %d", bbs_area[a].name, num, msg_count(a));
	out_title(n, line);
	fmt_time(m.date, when);
	out_mci(n, "  |03From|07     |15"); out_text(n, m.from); out_mci(n, "|07\r\n");
	if (m.to[0]) { out_mci(n, "  |03To|07       "); out_text(n, m.to); out_nl(n); }
	out_mci(n, "  |03Subject|07  |15"); out_text(n, m.subject); out_mci(n, "|07\r\n");
	bool labelled = show_label(n, e.flags);
	snprintf(line, sizeof(line), "  %s UTC", when);
	out_mci(n, "  |03Date|07   "); out_text(n, line);
	if (m.reply) { snprintf(line, sizeof(line), "   (a reply to #%u)", (unsigned)m.reply); out_text(n, line); }
	out_nl(n);
	out_rule(n);

	// the body, a page at a time; then the reader's prompt
	if (!msg_log_path(a, n->pg_path)) { reader_after_body(n); return; }
	n->pg_kind = PG_MSG;
	n->pg_then = N_READ;
	n->pg_off = m.body_off;
	n->pg_end = m.body_off + m.body_len;
	n->pg_line = labelled ? 8 : 7;
	set_state(n, N_PAGER);
	pager_run(n);
}

void reader_show(node_t *n, int a, int num) {
	n->area = a;
	show_msg(n, num);
}

// Back to the message: the whole reader with ANSI, the prompt without.
void reader_after_body(node_t *n) {
	set_state(n, N_READ);
	if (n->ansi && n->msgnum) {
		msg_t m;
		idx_t e;
		if (msg_head(n->area, n->msgnum, &m, &e)) {
			rd_len = msg_body(n->area, &m, rd_body, sizeof(rd_body) - 1);
			rd_body[rd_len] = 0;
			rd_draw(n, &m, &e);
			return;
		}
	}
	out_nl(n);
	out_mci(n, "|07[|15N|07]|07ext |07[|15P|07]|07rev");
	if (can_write(n, n->area)) out_mci(n, " |07[|15R|07]|07eply");
	out_mci(n, " |07[|15D|07]|07elete |07[|15L|07]|07ist |07[|15J|07]|07ump |07[|15Q|07]|07uit: ");
}

static void scan_next(node_t *n, int after);

static void read_from(node_t *n, int a, int from) {
	n->area = a;
	int num = find_visible(n, a, from, +1);
	if (num) { show_msg(n, num); return; }
	if (n->scan) { scan_next(n, a); return; }
	mlist_open(n, a, 0);
}

static bool may_delete(node_t *n, const idx_t *e) {
	return is_sysop(n) || e->from_id == n->user.id || (n->area == 0 && e->to_id == n->user.id);
}

static void post_reply(node_t *n);

// A short word to the caller: on the reader's key line with ANSI, a line of its own without.
static void rd_note(node_t *n, const char *s) {
	if (n->ansi) { rd_keys(n, s); return; }
	out_nl(n);
	out_text(n, s);
	reader_after_body(n);
}

// The text moved: by lines, to a line.
static void rd_scroll(node_t *n, int to) {
	int h = rd_height(n), max = n->rd_lines > h ? n->rd_lines - h : 0;
	if (to > max) to = max;
	if (to < 0) to = 0;
	if (to == n->rd_top) return;
	n->rd_top = to;
	msg_t m;
	if (!msg_head(n->area, n->msgnum, &m, NULL)) return;
	rd_len = msg_body(n->area, &m, rd_body, sizeof(rd_body) - 1);
	rd_body[rd_len] = 0;
	rd_window(n);
}

void reader_key(node_t *n, uint32_t k) {
	int a = n->area, num;
	idx_t e;
	if (n->rd_help) {
		n->rd_help = false;
		reader_after_body(n);
		return;
	}
	if (n->rd_jump) {
		size_t gl = strlen(n->rd_go);
		if (k >= '0' && k <= '9' && gl + 1 < sizeof(n->rd_go)) {
			n->rd_go[gl] = (char)k; n->rd_go[gl + 1] = 0;
			if (n->ansi) rd_keys(n, NULL); else { char c[2] = { (char)k, 0 }; out_text(n, c); }
		} else if (k == K_BS && gl) {
			n->rd_go[gl - 1] = 0;
			if (n->ansi) rd_keys(n, NULL); else OUT_LIT(n, "\b \b");
		} else if (k == K_ESC || (k == K_ENTER && !gl)) {
			n->rd_jump = false;
			if (n->ansi) rd_keys(n, NULL); else reader_after_body(n);
		} else if (k == K_ENTER) {
			int want = atoi(n->rd_go);
			n->rd_jump = false;
			num = find_visible(n, a, want, +1);
			if (!num) num = find_visible(n, a, want, -1);
			if (num) show_msg(n, num); else rd_note(n, "There is no such message.");
		}
		return;
	}
	if (n->ansi) {
		int h = rd_height(n);
		switch (k) {
		case K_UP: rd_scroll(n, n->rd_top - 1); return;
		case K_DOWN: rd_scroll(n, n->rd_top + 1); return;
		case K_PGUP: rd_scroll(n, n->rd_top - (h - 1)); return;
		case K_PGDN: rd_scroll(n, n->rd_top + (h - 1)); return;
		case K_HOME: rd_scroll(n, 0); return;
		case K_END: rd_scroll(n, n->rd_lines); return;
		case ' ':
			// a page more, then the next message
			if (n->rd_top + h < n->rd_lines) { rd_scroll(n, n->rd_top + (h - 1)); return; }
			k = 'N';
			break;
		case K_RIGHT: k = 'N'; break;
		case K_LEFT: k = 'P'; break;
		}
	}
	switch (k < 128 ? upper(k) : k) {
	case 'N': case K_ENTER: case ' ':
		num = find_visible(n, a, n->msgnum + 1, +1);
		if (num) { show_msg(n, num); return; }
		if (n->scan) { scan_next(n, a); return; }
		rd_note(n, "That was the last message here.");
		return;
	case 'P':
		num = find_visible(n, a, n->msgnum - 1, -1);
		if (num) { show_msg(n, num); return; }
		rd_note(n, "That was the first.");
		return;
	case '[': {
		msg_t m;
		if (a == 0 || !msg_head(a, n->msgnum, &m, NULL) || !m.reply) { rd_note(n, "It starts its thread."); return; }
		if (msg_idx(a, (int)m.reply, &e) && visible(n, a, &e)) { show_msg(n, (int)m.reply); return; }
		rd_note(n, "What it replies to is not here any more.");
		return;
	}
	case ']': {
		// its first reply; with none, the next reply to what it replies to
		int first;
		if (a != 0 && replies(a, n->msgnum, 0, &first) && first) { show_msg(n, first); return; }
		msg_t m;
		if (a != 0 && msg_head(a, n->msgnum, &m, NULL) && m.reply &&
				replies(a, (int)m.reply, n->msgnum, &first) && first) { show_msg(n, first); return; }
		rd_note(n, "No more replies in this thread.");
		return;
	}
	case 'J':
		n->rd_jump = true;
		n->rd_go[0] = 0;
		if (n->ansi) rd_keys(n, NULL); else out_mci(n, "\r\n|15Jump to #|07");
		return;
	case '?':
		if (n->ansi) rd_help(n);
		return;
	case 'R':
		if (can_write(n, a)) post_reply(n);
		return;
	case 'D':
		if (!msg_idx(a, n->msgnum, &e) || !may_delete(n, &e)) {
			rd_note(n, "Only its writer, or the sysop, can delete it.");
			return;
		}
		e.flags |= IDX_DELETED;
		msg_idx_write(a, n->msgnum, &e);
		bbs_logf("node %d: %s deleted %s #%d", node_index(n) + 1, n->user.handle, bbs_area[a].tag, n->msgnum);
		{
			// federated: a cancel too -- honoured by other nodes where this
			// caller wrote it, or is a moderator of the forum (fed.md, "Moderation")
			msg_t m;
			bool cx = bbs_area[a].topic[0] && msg_head(a, n->msgnum, &m, NULL) && strlen(m.id) == 64 && fed_cancel(a, m.id) >= 0;
			num = find_visible(n, a, n->msgnum + 1, +1);
			if (!num) num = find_visible(n, a, n->msgnum - 1, -1);
			const char *said = cx ? "Deleted here, and a cancel sent to the network." : "Deleted.";
			if (!n->ansi) { out_nl(n); out_text(n, said); out_nl(n); }
			if (num) { show_msg(n, num); if (n->ansi) rd_keys(n, said); return; }
			mlist_open(n, a, 0);
			return;
		}
	case 'L':
		lastread_save(n);
		n->scan = n->scan_me = false;
		mlist_open(n, a, n->msgnum);
		return;
	case 'Q': case K_ESC:
		lastread_save(n);
		if (n->scan) { n->scan = n->scan_me = false; show_menu(n); return; }
		mlist_open(n, a, n->msgnum);
		return;
	}
}

// ------------------------------------------------------------------
// the new-scan: the mail, then every forum with something new
// ------------------------------------------------------------------

static void scan_next(node_t *n, int after) {
	lastread_save(n);
	for (int a = after + 1; a < bbs_nareas; a++) {
		if (!can_read(n, a)) continue;
		if (n->scan_me) {
			if (a == 0 || !replies_new(n, a)) continue;
			n->area = a;
			uint32_t from = n->lastread[a] > n->repread[a] ? n->lastread[a] : n->repread[a];
			read_from(n, a, (int)from + 1);
			return;
		}
		if (area_new(n, a) == 0) continue;
		n->area = a;
		read_from(n, a, a == 0 ? 1 : (int)n->lastread[a] + 1);
		return;
	}
	bool me = n->scan_me;
	n->scan = n->scan_me = false;
	out_mci(n, me ? "\r\n|15That is every new reply to you.|07\r\n" : "\r\n|15That is everything new.|07\r\n");
	anykey(n, N_MENU);
}

int replies_new(node_t *n, int a) {
	idx_t e[16];
	int k = 0, last = msg_count(a);
	if (a <= 0 || !can_read(n, a)) return 0;
	uint32_t from = (n->lastread[a] > n->repread[a] ? n->lastread[a] : n->repread[a]) + 1;
	if (last - (int)from > 2000) from = (uint32_t)(last - 2000);		// a forum never read: its recent part
	for (int i = (int)from; i <= last; ) {
		int got = msg_idx_many(a, i, e, 16);
		if (got <= 0) break;
		for (int j = 0; j < got; j++) if (!(e[j].flags & IDX_DELETED) && reply_to_me(n, a, &e[j])) k++;
		i += got;
	}
	return k;
}

void replies_start(node_t *n) {
	n->scan = n->scan_me = true;
	scan_next(n, 0);
}

void newscan_start(node_t *n) {
	n->scan = true;
	n->scan_me = false;
	scan_next(n, -1);
}

// ------------------------------------------------------------------
// writing
// ------------------------------------------------------------------

static void post_subject(node_t *n) {
	field(n, N_POST_SUBJ, "|15Subject|07: ", SUBJECT_MAX, false, n->post.subject);
}

static void post_reply(node_t *n) {
	msg_t m;
	if (!msg_head(n->area, n->msgnum, &m, NULL)) return;
	memset(&n->post, 0, sizeof(n->post));
	n->post.reply = (uint32_t)n->msgnum;
	utf8_copy(n->post.reply_id, sizeof(n->post.reply_id), m.id);
	if (n->area == 0) {
		utf8_copy(n->post.to, sizeof(n->post.to), m.from);
		n->post.to_id = m.from_id;
	}
	if (strncmp(m.subject, "Re: ", 4)) {
		char s[sizeof(m.subject) + 4];
		snprintf(s, sizeof(s), "Re: %s", m.subject);
		utf8_copy(n->post.subject, sizeof(n->post.subject), s);
	} else utf8_copy(n->post.subject, sizeof(n->post.subject), m.subject);
	if (utf8_chars(n->post.subject) > SUBJECT_MAX) {
		// cut to SUBJECT_MAX characters, at a character boundary
		const char *p = n->post.subject, *end = p + strlen(p);
		for (int i = 0; i < SUBJECT_MAX; i++) utf8_next(&p, end);
		n->post.subject[p - n->post.subject] = 0;
	}
	if (full_screen(n)) { zed_start(n, true); return; }	// with the quote window
	out_nl(n);
	out_nl(n);
	post_subject(n);
}

static const char *ed_help =
	"|07Write a line and press Enter; words wrap by themselves.\r\n"
	"On a line of its own: |15/s|07 saves  |15/a|07 abandons  |15/l|07 lists  "
	"|15/d 3|07 deletes line 3  |15/?|07 this.|07\r\n";

static bool ed_add(node_t *n, const char *line) {
	size_t l = strlen(line);
	if (n->ed_lines >= ED_LINES_MAX || n->ed_len + l + 1 >= MSG_BODY_MAX) return false;
	memcpy(n->ed + n->ed_len, line, l);
	n->ed_len += (uint32_t)l;
	n->ed[n->ed_len++] = '\n';
	n->ed[n->ed_len] = 0;
	n->ed_lines++;
	return true;
}

// Adds `text` as quoted lines, each "> " and at most ED_LINE_CHARS.
static void ed_quote(node_t *n, const char *from, const char *text, uint32_t len) {
	char line[FIELD_MAX], hdr[USER_HANDLE_BYTES + 16];
	snprintf(hdr, sizeof(hdr), "%s wrote:", from);
	ed_add(n, hdr);
	const char *p = text, *end = text + len;
	int lines = 0;
	while (p < end && lines < QUOTE_LINES) {
		const char *eol = memchr(p, '\n', (size_t)(end - p));
		if (!eol) eol = end;
		// "> " or ">" before text already quoted (">> ")
		int o = snprintf(line, sizeof(line), p < eol && *p == '>' ? ">" : "> ");
		const char *q = p;
		int chars = o;
		while (q < eol && chars < ED_LINE_CHARS) {
			const char *c = q;
			utf8_next(&q, eol);
			if ((size_t)(o + (q - c)) >= sizeof(line)) break;
			memcpy(line + o, c, (size_t)(q - c));
			o += (int)(q - c);
			chars++;
		}
		line[o] = 0;
		if (!ed_add(n, line)) break;
		lines++;
		p = eol + 1;
	}
	ed_add(n, "");
}

static void ed_list(node_t *n) {
	char num[16];
	const char *p = n->ed;
	for (int i = 1; i <= n->ed_lines; i++) {
		const char *eol = strchr(p, '\n');
		if (!eol) break;
		snprintf(num, sizeof(num), "%3d> ", i);
		out_fg(n, 7); out_text(n, num); out_fg(n, 7);
		out_textn(n, p, (uint32_t)(eol - p));
		out_nl(n);
		p = eol + 1;
	}
}

static bool ed_delete(node_t *n, int which) {
	char *p = n->ed;
	if (which < 1 || which > n->ed_lines) return false;
	for (int i = 1; i < which; i++) p = strchr(p, '\n') + 1;
	char *eol = strchr(p, '\n') + 1;
	memmove(p, eol, (size_t)(n->ed + n->ed_len - eol) + 1);
	n->ed_len -= (uint32_t)(eol - p);
	n->ed_lines--;
	return true;
}

void editor_free(node_t *n) {
	free(n->zed);
	n->zed = NULL;
	free(n->ed);
	n->ed = NULL;
	n->ed_len = 0;
	n->ed_lines = 0;
}

// ------------------------------------------------------------------
// writing full-screen: zetta (docs/zetta.md), for callers with ANSI
// ------------------------------------------------------------------

#define ZED_ORIG     3072			// the message replied to, for the quote window
#define ZED_LINES    128

typedef struct {
	zetta_t z;
	node_t *n;
	bool mail;
	char clip[1024];
	char orig[ZED_ORIG];
	uint16_t line_at[ZED_LINES + 1];
	int nlines;
	char line[FIELD_MAX];
} zed_t;

enum { ZA_POST = 1, ZA_QUOTE = 2 };
enum { ZT_DISCARD = 1, ZT_QUOTE = 2 };

// zetta's output: escape sequences as they are, text in the caller's
// charset (out_textn() would drop the escapes' ESC as a control).
static void zed_write(void *ctx, const char *b, uint32_t len) {
	node_t *n = ctx;
	uint32_t i = 0;
	while (i < len) {
		uint32_t j = i;
		if (b[i] == 0x1b) {
			j = i + 1;
			if (j < len && b[j] == '[') {
				j++;
				while (j < len && !(b[j] >= 0x40 && b[j] <= 0x7e)) j++;
				if (j < len) j++;
			}
			out_raw(n, b + i, j - i);
		} else {
			while (j < len && b[j] != 0x1b) j++;
			out_textn(n, b + i, j - i);
		}
		i = j;
	}
}

static const char *zed_check_to(const char *v, void *ctx) {
	(void)ctx;
	return mail_to_check(v, NULL, 0);
}

// The quote window's line i: "> " before it, or ">" before text already
// quoted -- as the line editor quotes (ed_quote()).
static const char *zed_line(void *ctx, int i) {
	zed_t *zd = ctx;
	if (i < 0 || i >= zd->nlines) return NULL;
	uint32_t a = zd->line_at[i], e = zd->line_at[i + 1];
	if (e > a && zd->orig[e - 1] == '\n') e--;
	uint32_t n = e - a;
	if (n >= sizeof(zd->line)) n = sizeof(zd->line) - 1;
	memcpy(zd->line, zd->orig + a, n);
	zd->line[n] = 0;
	return zd->line;
}

static void zed_end(node_t *n) {
	free(n->zed);
	n->zed = NULL;
	out_cls(n);
}

static void zed_start(node_t *n, bool reply) {
	editor_free(n);
	zed_t *zd = malloc(sizeof(zed_t));
	n->ed = malloc(MSG_BODY_MAX);
	if (!zd || !n->ed) {
		free(zd);
		editor_free(n);
		out_mci(n, "|12Not enough memory to write just now -- try again in a moment.|07\r\n");
		bbs_logf("node %d: no memory for the editor", node_index(n) + 1);
		anykey(n, N_MENU);
		return;
	}
	memset(zd, 0, sizeof(*zd));
	n->zed = zd;
	n->ed[0] = 0;
	zd->n = n;
	zd->mail = n->area == 0;
	int a = n->area;

	// replying: the original's lines, for the quote window
	if (reply) {
		msg_t m;
		if (msg_head(a, (int)n->post.reply, &m, NULL)) {
			uint32_t bl = msg_body(a, &m, zd->orig, sizeof(zd->orig));
			uint32_t p = 0;
			while (p < bl && zd->nlines < ZED_LINES) {
				zd->line_at[zd->nlines++] = (uint16_t)p;
				while (p < bl && zd->orig[p] != '\n') p++;
				if (p < bl) p++;
			}
			zd->line_at[zd->nlines] = (uint16_t)p;
		}
	}

	static char title[120];
	snprintf(title, sizeof(title), "%s -- %s%s", bbs_cfg.name, zd->mail ? "a letter" : bbs_area[a].name,
		reply ? " (a reply)" : "");
	zetta_cfg_t c;
	memset(&c, 0, sizeof(c));
	c.rows = n->rows > 0 ? n->rows : 25;
	c.cols = n->cols > 0 && n->cols < 80 ? n->cols : 80;
	c.title = title;
	if (zd->mail) {
		c.fields[c.nfields].label = "To";
		c.fields[c.nfields].buf = n->post.to;
		c.fields[c.nfields].cap = sizeof(n->post.to);
		c.fields[c.nfields].check = zed_check_to;
		c.nfields++;
	}
	c.fields[c.nfields].label = "Subject";
	c.fields[c.nfields].buf = n->post.subject;
	c.fields[c.nfields].cap = sizeof(n->post.subject);
	c.nfields++;
	c.actions[c.nactions].key = ZK_CTRL('S');
	c.actions[c.nactions].label = zd->mail ? "Send" : "Post";
	c.actions[c.nactions].id = ZA_POST;
	c.nactions++;
	if (zd->nlines) {
		c.actions[c.nactions].key = ZK_CTRL('Q');
		c.actions[c.nactions].label = "Quote";
		c.actions[c.nactions].id = ZA_QUOTE;
		c.nactions++;
	}
	c.main_action = ZA_POST;
	c.clip = zd->clip;
	c.clip_cap = sizeof(zd->clip);
	c.write = zed_write;
	c.ctx = n;
	set_state(n, N_ZETTA);
	// room kept after the text: wrapping at 79 can add a line end where a
	// word is cut
	zetta_init(&zd->z, &c, n->ed, MSG_BODY_MAX - 256);
}

static void zed_abandon(node_t *n) {
	zed_end(n);
	editor_free(n);
	out_mci(n, "|07Not written.|07\r\n");
	anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
}

static void zed_post(node_t *n) {
	zed_t *zd = n->zed;
	static char wrapped[MSG_BODY_MAX];
	if (zd->mail) {
		char norm[sizeof(n->post.to)];
		const char *why = mail_to_check(n->post.to, norm, sizeof(norm));
		if (why) { zetta_error(&zd->z, why); return; }
		utf8_copy(n->post.to, sizeof(n->post.to), norm);
		n->post.to_id = 0;
		if (!strchr(norm, '@')) {
			int idx = users_find(norm);
			user_t u;
			if (idx >= 0 && users_read(idx, &u)) n->post.to_id = u.id;
		}
	}
	if (!n->post.subject[0]) { zetta_error(&zd->z, "A subject, please."); return; }
	uint32_t wl = zetta_text(&zd->z, wrapped, sizeof(wrapped), 79);
	bool any = false;
	for (uint32_t i = 0; i < wl; i++) if (wrapped[i] != ' ' && wrapped[i] != '\n') any = true;
	if (!any) { zetta_error(&zd->z, "Nothing written yet."); return; }
	memcpy(n->ed, wrapped, wl);
	n->ed_len = wl;
	n->ed[wl] = 0;
	zed_end(n);
	editor_save(n);				// the same way on as the line editor's /s: forums, mail, federation
}

static void zed_event(node_t *n, int r) {
	zed_t *zd = n->zed;
	if (!zd) return;
	switch (r) {
	case ZE_ACTION:
		if (zd->z.action == ZA_POST) zed_post(n);
		else if (zd->z.action == ZA_QUOTE) zetta_pick(&zd->z, "Quote", zed_line, zd, "> ", ZT_QUOTE);
		return;
	case ZE_EXIT:
		if (zd->z.len || zd->z.modified) zetta_confirm(&zd->z, "Discard this message?", ZT_DISCARD);
		else zed_abandon(n);
		return;
	case ZE_ANSWER:
		if (zd->z.answer_tag == ZT_DISCARD && zd->z.answer == 'y') zed_abandon(n);
		return;
	}
}

void zed_input(node_t *n, const uint8_t *d, uint32_t len) {
	// zetta takes ZETTA_HOLD bytes a call on top of what it holds, and
	// drops the rest: a paste is fed a piece at a time, each piece's
	// event handled before the next -- a long paste lost its middle
	do {
		if (!n->zed) return;
		uint32_t k = len > ZETTA_HOLD ? ZETTA_HOLD : len;
		zed_event(n, zetta_key(&((zed_t *)n->zed)->z, d, k, plat_ms()));
		d += k;
		len -= k;
	} while (len);
}

void zed_tick(node_t *n) {
	if (!n->zed) return;
	zed_event(n, zetta_tick(&((zed_t *)n->zed)->z, plat_ms()));
}

static void editor_start(node_t *n, bool quote) {
	editor_free(n);
	n->ed = malloc(MSG_BODY_MAX);
	if (!n->ed) {
		out_mci(n, "|12Not enough memory to write just now -- try again in a moment.|07\r\n");
		bbs_logf("node %d: no memory for the editor", node_index(n) + 1);
		anykey(n, N_MENU);
		return;
	}
	n->ed[0] = 0;
	out_nl(n);
	out_mci(n, ed_help);
	out_nl(n);
	if (quote) {
		msg_t m;
		static char body[4096];
		if (msg_head(n->area, (int)n->post.reply, &m, NULL)) {
			uint32_t bl = msg_body(n->area, &m, body, sizeof(body));
			ed_quote(n, m.from, body, bl);
			ed_list(n);
		}
	}
	editor_prompt(n, NULL);
}

static void editor_prompt(node_t *n, const char *carry) {
	char p[24];
	snprintf(p, sizeof(p), "|03%3d>|07 ", n->ed_lines + 1);
	field(n, N_EDIT, p, ED_LINE_CHARS, false, carry);
}

// A character past the end of the line: the last word moves down.
bool editor_wrap(node_t *n, uint32_t k) {
	char carry[FIELD_MAX], one[5];
	int kl = utf8_put(k, one);
	one[kl] = 0;
	carry[0] = 0;
	if (k != ' ') {
		char *sp = strrchr(n->field, ' ');
		if (sp && sp != n->field) {
			// erase the word on screen, keep it for the next line
			for (int i = utf8_chars(sp + 1); i > 0; i--) OUT_LIT(n, "\b \b");
			snprintf(carry, sizeof(carry), "%s", sp + 1);
			*sp = 0;
		}
		size_t cl = strlen(carry);
		if (cl + (size_t)kl < sizeof(carry)) memcpy(carry + cl, one, (size_t)kl + 1);
	}
	n->field_on = false;
	out_nl(n);
	if (!ed_add(n, n->field)) {
		out_mci(n, "|12The message is full: /s to save it.|07\r\n");
		editor_prompt(n, NULL);
		return true;
	}
	editor_prompt(n, carry);
	return true;
}

// Signing that takes a while here (SLH-DSA on a board): said, so that a
// post not appearing at once is no surprise.
static void send_wait_note(node_t *n, int secs) {
	if (secs < 5) return;
	char s[90];
	snprintf(s, sizeof(s), "|07Signing it takes about %d seconds first.|07\r\n", secs);
	out_mci(n, s);
}

static void editor_send(node_t *n);
static void send_ask(node_t *n);

static void editor_save(node_t *n) {
	int a = n->area;
	// no trailing blank lines
	while (n->ed_len >= 2 && n->ed[n->ed_len - 1] == '\n' && n->ed[n->ed_len - 2] == '\n') {
		n->ed[--n->ed_len] = 0;
		n->ed_lines--;
	}
	if (n->ed_len == 0 || (n->ed_len == 1 && n->ed[0] == '\n')) {
		out_mci(n, "|12Nothing written -- not saved.|07\r\n");
		editor_free(n);
		anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
		return;
	}
	msg_t *m = &n->post;
	utf8_copy(m->from, sizeof(m->from), n->user.handle);
	m->from_id = n->user.id;
	if ((a == 0 && strchr(m->to, '@')) || (a != 0 && bbs_area[a].topic[0])) {
		// to the network: how to sign it first, and radio, where there is a choice
		n->radio = false;
		n->sig = bbs_cfg.sign_default;
		if (fed_sign_cost(n->sig) < 0) {
			n->sig = FED_ALG_NONE;
			for (int i = FED_ALGS - 1; i > FED_ALG_NONE; i--) if (i != FED_ALG_SLH && fed_sign_cost(i) >= 0) { n->sig = i; break; }
		}
		int choices = 0;
		for (int i = 0; i < FED_ALGS; i++) if (fed_sign_cost(i) >= 0) choices++;
		if (choices > 1 || (a != 0 && bbs_cfg.radio)) { send_ask(n); return; }
		editor_send(n);
		return;
	}
	n->sig = FED_ALG_NONE;
	n->radio = false;
	editor_send(n);
}

// -- written: how it goes to the network (docs/bbs.md, "Signatures and radio") --

// The keys, in the menu's order.
static const struct { char key; int alg; const char *what; } send_opt[] = {
	{ 'M', FED_ALG_MLDSA,   "post-quantum" },
	{ 'S', FED_ALG_SLH,     "strongest" },
	{ 'E', FED_ALG_ED25519, "classical, small" },
	{ 'N', FED_ALG_NONE,    "shown as unsigned" },
};
static const char *const send_label[FED_ALGS] = { "none", "Ed25519", "ML-DSA-65", "SLH-DSA" };

// Subject and text, in characters: what radio_max limits.
static int send_chars(node_t *n) {
	return utf8_chars(n->post.subject) + utf8_chars(n->ed);
}

static void send_ask(node_t *n) {
	char s[80];
	bool forum = n->area != 0;
	set_state(n, N_SEND);
	out_nl(n);
	out_mci(n, "|15How should it be signed?|07\r\n");
	for (unsigned i = 0; i < sizeof(send_opt) / sizeof(send_opt[0]); i++) {
		int alg = send_opt[i].alg, c = fed_sign_cost(alg);
		if (c < 0) continue;
		bool dim = n->radio && alg != FED_ALG_NONE && alg != FED_ALG_ED25519;
		char cost[16] = "";
		if (c >= 5) snprintf(cost, sizeof(cost), ", ~%d s", c);
		// within 40 columns: "  S  SLH-DSA   strongest, ~60 s  <"
		snprintf(s, sizeof(s), "  %s%c  %-10s%s%s%s|07\r\n", alg == n->sig ? "|15" : dim ? "|08" : "|07",
			send_opt[i].key, send_label[alg], dim ? "not by radio" : send_opt[i].what, dim ? "" : cost,
			alg == n->sig ? "  <" : "");
		out_mci(n, s);
	}
	if (forum && bbs_cfg.radio) {
		snprintf(s, sizeof(s), "  |07R  radio: %s|07, at most %d chars\r\n", n->radio ? "|11yes" : "no", bbs_cfg.radio_max);
		out_mci(n, s);
	}
	out_mci(n, "|15Enter|07 sends it, |15A|07 abandons it: ");
}

static void send_key(node_t *n, uint32_t k) {
	uint32_t u = k < 128 ? (uint32_t)upper(k) : k;
	if (u == K_ENTER) { out_nl(n); editor_send(n); return; }
	if (u == 'A') {
		editor_free(n);
		out_mci(n, "\r\n|07Not sent.|07\r\n");
		anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
		return;
	}
	if (u == 'R' && n->area != 0 && bbs_cfg.radio) {
		if (!n->radio) {
			int c = send_chars(n);
			if (c > bbs_cfg.radio_max) {
				char s[100];
				snprintf(s, sizeof(s), "\r\n|12Too long for radio: %d characters, at most %d.|07\r\n", c, bbs_cfg.radio_max);
				out_mci(n, s);
				send_ask(n);
				return;
			}
			// over the air only Ed25519 fits, or nothing
			if (n->sig != FED_ALG_NONE && n->sig != FED_ALG_ED25519)
				n->sig = fed_sign_cost(FED_ALG_ED25519) >= 0 ? FED_ALG_ED25519 : FED_ALG_NONE;
			if (fed_sign_cost(n->sig) < 0) {
				out_mci(n, "\r\n|12Radio posts are signed with Ed25519 or not at all, and neither is allowed here.|07\r\n");
				send_ask(n);
				return;
			}
		}
		n->radio = !n->radio;
		out_nl(n);
		send_ask(n);
		return;
	}
	for (unsigned i = 0; i < sizeof(send_opt) / sizeof(send_opt[0]); i++) {
		if (u != (uint32_t)send_opt[i].key || fed_sign_cost(send_opt[i].alg) < 0) continue;
		int alg = send_opt[i].alg;
		out_nl(n);
		if (n->radio && alg != FED_ALG_NONE && alg != FED_ALG_ED25519) {
			out_mci(n, "|12Radio posts are signed with Ed25519, or not at all.|07\r\n");
		} else n->sig = alg;
		send_ask(n);
		return;
	}
}

// To the network, as chosen; or into the area here.
static void editor_send(node_t *n) {
	int a = n->area;
	msg_t *m = &n->post;
	int sig = n->sig;
	bool radio = n->radio;
	int wait = fed_sign_cost(sig);
	if (a == 0 && strchr(m->to, '@')) {
		// a letter to another node: sealed to it by fed (docs/fed.md)
		int r = fed_mail(m, n->ed, n->ed_len, sig);
		editor_free(n);
		if (r < 0) {
			out_mci(n, "|12It could not be sent -- please tell the sysop.|07\r\n");
			anykey(n, N_MENU);
			return;
		}
		bbs_logf("node %d: %s wrote to %s", node_index(n) + 1, n->user.handle, m->to);
		out_fg(n, 10);
		out_text(n, r ? "Sent over the network, sealed: only that node can read it." :
			"Waiting for this node's fed: it is sent when it can be.");
		out_fg(n, 7); out_nl(n);
		send_wait_note(n, wait);
		anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
		return;
	}
	if (bbs_area[a].topic[0]) {
		// federated: published, and in the forum when fed delivers it back
		int r = fed_post(a, m, n->ed, n->ed_len, sig, radio);
		editor_free(n);
		if (r < 0) {
			out_mci(n, "|12It could not be sent -- please tell the sysop.|07\r\n");
			anykey(n, N_MENU);
			return;
		}
		bbs_logf("node %d: %s wrote to %s (%s)", node_index(n) + 1, n->user.handle, bbs_area[a].tag, bbs_area[a].topic);
		out_fg(n, 10);
		out_text(n, r ? "Sent to the network: it appears here when the network has it." :
			"Waiting for this node's fed: it is sent when it can be.");
		out_fg(n, 7); out_nl(n);
		send_wait_note(n, wait);
		anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
		return;
	}
	m->id[0] = 0;						// a local message: msg_post() names it
	int num = msg_post(a, m, n->ed, n->ed_len);
	editor_free(n);
	if (num < 0) {
		out_mci(n, "|12It could not be saved -- please tell the sysop.|07\r\n");
		anykey(n, N_MENU);
		return;
	}
	// your own message is not news to you
	if (a != 0 && n->lastread[a] == (uint32_t)num - 1) { n->lastread[a] = (uint32_t)num; n->lastread_dirty = true; }
	bbs_logf("node %d: %s wrote %s #%d", node_index(n) + 1, n->user.handle, bbs_area[a].tag, num);
	char s[80];
	snprintf(s, sizeof(s), "Saved, #%d.", num);
	out_fg(n, 10); out_text(n, s); out_fg(n, 7); out_nl(n);
	anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
}

// ------------------------------------------------------------------
// fields and keys, from session.c's dispatch
// ------------------------------------------------------------------

bool reader_field(node_t *n) {
	switch (n->state) {
	case N_POST_TO: {
		if (!n->field[0]) { area_menu(n, n->area); return true; }
		char norm[sizeof(n->post.to)];
		const char *why = mail_to_check(n->field, norm, sizeof(norm));
		if (why) {
			out_mci(n, "|12"); out_text(n, why); out_mci(n, "|07\r\n");
			field(n, N_POST_TO, "|15To|07 (a handle, or handle@node): ", 50, false, NULL);
			return true;
		}
		utf8_copy(n->post.to, sizeof(n->post.to), norm);
		n->post.to_id = 0;
		if (!strchr(norm, '@')) {
			user_t u;
			int idx = users_find(norm);
			if (idx >= 0 && users_read(idx, &u)) n->post.to_id = u.id;
		}
		post_subject(n);
		return true;
	}
	case N_POST_SUBJ:
		if (!n->field[0]) {
			out_mci(n, "|07Not written.|07\r\n");
			if (n->msgnum) reader_after_body(n); else area_menu(n, n->area);
			return true;
		}
		utf8_copy(n->post.subject, sizeof(n->post.subject), n->field);
		if (n->post.reply) {
			set_state(n, N_QUOTE_ASK);
			out_mci(n, "Quote the message? |15[Y/n]|07 ");
			return true;
		}
		editor_start(n, false);
		return true;
	case N_EDIT: {
		const char *f = n->field;
		if (f[0] == '/' && f[1] && (f[2] == 0 || f[2] == ' ')) {
			switch (f[1]) {
			case 's': case 'S': editor_save(n); return true;
			case 'a': case 'A':
				editor_free(n);
				out_mci(n, "|07Abandoned.|07\r\n");
				anykey(n, n->msgnum ? N_READ : N_AREA_MENU);
				return true;
			case 'l': case 'L': ed_list(n); editor_prompt(n, NULL); return true;
			case 'd': case 'D':
				if (!ed_delete(n, atoi(f + 2))) out_mci(n, "|12No such line.|07\r\n");
				else ed_list(n);
				editor_prompt(n, NULL);
				return true;
			case '?': out_mci(n, ed_help); editor_prompt(n, NULL); return true;
			}
		}
		if (!ed_add(n, f)) out_mci(n, "|12The message is full: /s to save it.|07\r\n");
		editor_prompt(n, NULL);
		return true;
	}
	default:
		return false;
	}
}

bool reader_keyed(node_t *n, uint32_t k) {
	switch (n->state) {
	case N_SEND: send_key(n, k); return true;
	case N_AREAS_BAR: forums_key(n, k); return true;
	case N_AREA_MENU: mlist_key(n, k); return true;
	case N_READ: reader_key(n, k); return true;
	case N_QUOTE_ASK:
		out_nl(n);
		editor_start(n, k == 'y' || k == 'Y' || k == K_ENTER);
		return true;
	default:
		return false;
	}
}
