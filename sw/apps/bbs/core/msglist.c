/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- the message list: a forum's messages, or the caller's mail, a
 * screen at a time, with a bar on one of them. What Enter on a forum
 * opens. docs/bbs.md, "Reading".
 *
 *    #   From               Subject                                  Date
 *  203 * carl@gamma       ≈ LoRa test from the lake                  Dec 05
 *
 * `*` new for this caller, `≈` its writer asked for radio. VT100: the
 * bar is reverse video; moving it redraws two rows, not the screen (4 KB
 * of output a caller on a board). Without ANSI the list is printed a
 * page at a time: a number reads that message, Enter the next page.
 *
 * Only the numbers of the messages on the screen are kept; a row's
 * header is read from the log when the row is drawn.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bbs_int.h"

// Replies to this caller: messages whose parent they wrote (and not
// their own replies to themselves).
static bool to_me(node_t *n, int a, int num) {
	idx_t e, p;
	if (!msg_idx(a, num, &e) || !e.reply || e.from_id == n->user.id) return false;
	return msg_idx(a, (int)e.reply, &p) && p.from_id == n->user.id && n->user.id;
}

// The next message in the list from `from` on (dir +1) or back (-1); 0 none.
static int ml_find(node_t *n, int a, int from, int dir) {
	for (int num = reader_find(n, a, from, dir); num; num = reader_find(n, a, num + dir, dir))
		if (n->ml_mode == ML_ALL || to_me(n, a, num)) return num;
	return 0;
}

static bool is_new(node_t *n, int a, int num, const idx_t *e) {
	return a == 0 ? !(e->flags & IDX_READ) : (uint32_t)num > n->lastread[a];
}

static int page_rows(node_t *n) {
	int p = out_rows(n) - (n->ansi ? 4 : 6);
	if (p < 3) p = 3;
	return p > ML_ROWS ? ML_ROWS : p;
}

static void fill(node_t *n, int top) {
	int p = page_rows(n);
	n->ml_n = 0;
	for (int num = top; num && n->ml_n < p; num = ml_find(n, n->area, num + 1, +1)) n->ml_num[n->ml_n++] = num;
}

// A page with `num` on it, about the middle, and the bar on it; a page
// near the end is filled from further back.
static void place(node_t *n, int num) {
	int a = n->area, p = page_rows(n), top = num;
	for (int i = 0; i < p / 2; i++) { int prev = ml_find(n, a, top - 1, -1); if (!prev) break; top = prev; }
	fill(n, top);
	while (n->ml_n < p) {
		int prev = ml_find(n, a, n->ml_num[0] - 1, -1);
		if (!prev) break;
		fill(n, prev);
	}
	n->ml_bar = 0;
	for (int i = 0; i < n->ml_n; i++) if (n->ml_num[i] == num) n->ml_bar = i;
}

// "Dec 06", or the year for an older one.
static void short_date(uint32_t t, char out[8]) {
	static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	char a[20], b[20];
	fmt_time(t, a);
	fmt_time(plat_now(), b);
	int m = atoi(a + 5);
	if (!t || m < 1 || m > 12) { snprintf(out, 8, "      "); return; }
	if (memcmp(a, b, 4)) snprintf(out, 8, "%.4s  ", a);
	else snprintf(out, 8, "%s %.2s", mon[m - 1], a + 8);
}

static void row(node_t *n, int i) {
	char line[800], from[USER_HANDLE_BYTES * 2], subj[SUBJECT_MAX * 8], d[8];
	int a = n->area, num = n->ml_num[i];
	int w = out_cols(n) - 1;
	bool wide = out_cols(n) >= 60, bar = i == n->ml_bar && n->ansi;
	msg_t m;
	idx_t e;
	if (n->ansi) out_goto(n, 3 + i, 1);
	if (!msg_head(a, num, &m, &e)) { out_eol(n); if (!n->ansi) out_nl(n); return; }
	bool nw = is_new(n, a, num, &e);
	if (bar) out_rev(n, true);
	if (wide) {
		int sw = w - 38;
		utf8_pad(from, sizeof(from), m.from, 18);
		utf8_pad(subj, sizeof(subj), m.subject, sw);
		short_date(m.date, d);
		snprintf(line, sizeof(line), "%c%5d %c %s ", !n->ansi && i == n->ml_bar ? '>' : ' ', num, nw ? '*' : ' ', from);
		out_text(n, line);
		if (e.flags & IDX_RADIO) out_glyph(n, 0x2248); else out_text(n, " ");	// ≈
		out_text(n, " ");
		out_text(n, subj);
		out_text(n, " ");
		out_text(n, d);
	} else {
		utf8_pad(from, sizeof(from), m.from, 10);
		utf8_pad(subj, sizeof(subj), m.subject, w - 18);
		snprintf(line, sizeof(line), "%c%4d%c %s %s", !n->ansi && i == n->ml_bar ? '>' : ' ', num, nw ? '*' : ' ', from, subj);
		out_text(n, line);
	}
	if (bar) out_rev(n, false);
	if (!n->ansi) out_nl(n);
}

static void status(node_t *n, const char *note) {
	char s[240];
	bool wide = out_cols(n) >= 60, w = reader_can_write(n, n->area) && n->ml_mode == ML_ALL;
	if (note) snprintf(s, sizeof(s), " %s", note);
	else if (n->ml_finding || n->ml_go[0]) {
		// typing: the last line alone, redrawn a key at a time -- the whole
		// bottom each time overran a board's 4 KB of output on a burst
		if (n->ansi) { out_goto(n, out_rows(n), 1); out_eol(n); }
		if (n->ml_finding) {
			// the text as typed is a caller's: shown without its codes
			out_text(n, " Find (writer, subject): ");
			out_text(n, n->ml_find);
			out_text(n, "_");
		} else out_mci(n, " Go to #");
		if (!n->ml_finding) { out_text(n, n->ml_go); out_mci(n, "_   |15Enter|07 go   |15Esc|07 cancel"); }
		if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
		return;
	}
	else if (!n->ansi)
		snprintf(s, sizeof(s), " A |15number|07 reads it, |15Enter|07 next page, |15P|07 back, %s|15Q|07 quit: ",
			w ? "|15W|07 write, " : "");
	else if (!wide) snprintf(s, sizeof(s), " |15Up/Dn Enter|07 read %s|15Q|07", w ? "|15W|07 write " : "");
	else if (n->ml_mode == ML_TO_ME)
		snprintf(s, sizeof(s), " |15Up/Dn PgUp/Dn|07  |15Enter|07 read  |15#|07 jump  |15Y|07 all messages  |15Q|07 back");
	else snprintf(s, sizeof(s), " |15Up/Dn PgUp/Dn|07  |15Enter|07 read  |15/|07 find  %s%s|15Q|07 back",
		w ? "|15W|07 write  " : "", n->area ? "|15N|07 next forum  |15Y|07 replies  " : "");
	out_status(n, s);
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void title(node_t *n) {
	char right[48];
	int a = n->area, all = 0, nw = 0;
	if (a == 0 || n->ml_mode == ML_TO_ME) {
		// the mail's count is the caller's own letters
		idx_t e;
		for (int num = ml_find(n, a, 1, +1); num; num = ml_find(n, a, num + 1, +1))
			if (all++ < 5000 && msg_idx(a, num, &e) && is_new(n, a, num, &e)) nw++;
	} else { all = msg_count(a); nw = area_new(n, a); }
	if (nw) snprintf(right, sizeof(right), "%d new of %d", nw, all);
	else snprintf(right, sizeof(right), "%d", all);
	char t[120];
	snprintf(t, sizeof(t), "%s%s", a == 0 ? "Mail" : bbs_area[a].name, n->ml_mode == ML_TO_ME ? " \xC2\xB7 replies to you" : "");
	out_titlebar(n, t, right);
}

static void draw(node_t *n) {
	title(n);
	// over the columns row() draws: the number ends at 6, From at 10, Subject at 31
	if (out_cols(n) >= 60) out_mci(n, "|15     #   From                 Subject|07");
	else out_mci(n, "|15    #  From       Subject|07");
	if (n->ansi && out_cols(n) >= 60) { out_goto(n, 2, out_cols(n) - 7); out_mci(n, "|15Date|07"); }
	else if (out_cols(n) >= 60) { for (int i = 38; i < out_cols(n) - 7; i++) out_text(n, " "); out_text(n, "Date"); }
	out_nl(n);
	if (!n->ml_n) {
		out_mci(n, n->ml_mode == ML_TO_ME ? "\r\n  No replies to you here yet.\r\n" :
			n->area == 0 ? "\r\n  No letters for you yet. |15W|07 writes one.\r\n" :
			reader_can_write(n, n->area) ? "\r\n  No messages here yet. |15W|07 writes the first.\r\n" :
		"\r\n  No messages here yet.\r\n");
	}
	for (int i = 0; i < n->ml_n; i++) row(n, i);
	status(n, NULL);
}

// The bar from one row to another, the screen otherwise as it was.
static void bar_to(node_t *n, int i) {
	int was = n->ml_bar;
	n->ml_bar = i;
	if (!n->ansi) { draw(n); return; }
	row(n, was);
	row(n, i);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

// The rows redrawn after the page moved (the title and keys stay).
static void rows(node_t *n) {
	if (!n->ansi) { draw(n); return; }
	for (int i = 0; i < page_rows(n); i++) {
		if (i < n->ml_n) row(n, i);
		else { out_goto(n, 3 + i, 1); out_eol(n); }
	}
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

void mlist_open(node_t *n, int a, int num) {
	n->area = a;
	n->scan = false;
	n->ml_go[0] = 0;
	n->ml_finding = false;
	set_state(n, N_AREA_MENU);
	int at = 0;
	if (num) at = ml_find(n, a, num, +1) ? ml_find(n, a, num, +1) : ml_find(n, a, num, -1);
	if (num && at != num && ml_find(n, a, num, -1)) {
		// num itself is gone: the nearest before it, if it is nearer
		int before = ml_find(n, a, num, -1);
		if (!at || num - before < at - num) at = before;
	}
	if (!at) {
		// the first new one, else the last
		idx_t e;
		for (int k = ml_find(n, a, a == 0 ? 1 : (int)n->lastread[a] + 1, +1); k; k = ml_find(n, a, k + 1, +1))
			if (msg_idx(a, k, &e) && is_new(n, a, k, &e)) { at = k; break; }
		if (!at) at = ml_find(n, a, msg_count(a), -1);
	}
	if (at) place(n, at); else n->ml_n = n->ml_bar = 0;
	draw(n);
}

void area_menu(node_t *n, int a) {
	// back to the list: the bar where it was, when it is the same list
	int at = n->area == a && n->ml_n ? n->ml_num[n->ml_bar] : 0;
	if (n->area != a) n->ml_mode = ML_ALL;
	mlist_open(n, a, at);
}

static void rows(node_t *n);
static void draw(node_t *n);

// Does `hay` hold `needle`, ASCII letters in either case?
static bool has_text(const char *hay, const char *needle) {
	size_t nl = strlen(needle);
	if (!nl) return false;
	for (const char *h = hay; *h; h++) {
		size_t i = 0;
		while (i < nl && h[i]) {
			char x = h[i], y = needle[i];
			if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
			if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
			if (x != y) break;
			i++;
		}
		if (i == nl) return true;
	}
	return false;
}

// The next message after the bar whose writer or subject has the text --
// round to the start past the end; 0 if none. At most 2,000 looked at.
static int find_text(node_t *n) {
	int a = n->area, from = n->ml_n ? n->ml_num[n->ml_bar] : 0, looked = 0;
	msg_t m;
	for (int pass = 0; pass < 2; pass++) {
		for (int num = ml_find(n, a, pass ? 1 : from + 1, +1); num && looked < 2000; num = ml_find(n, a, num + 1, +1), looked++) {
			if (pass && num > from) return 0;
			if (msg_head(a, num, &m, NULL) && (has_text(m.from, n->ml_find) || has_text(m.subject, n->ml_find))) return num;
		}
	}
	return 0;
}

// A key while the text to find is typed.
static void finding_key(node_t *n, uint32_t k) {
	size_t l = strlen(n->ml_find);
	if (k == K_ESC) { n->ml_finding = false; status(n, NULL); return; }
	if (k == K_BS) {
		// a character back, however many bytes it was
		while (l && (n->ml_find[l - 1] & 0xC0) == 0x80) l--;
		if (l) { l--; if (!n->ansi) OUT_LIT(n, "\b \b"); }
		n->ml_find[l] = 0;
		if (n->ansi) status(n, NULL);
		return;
	}
	if (k == K_ENTER) {
		n->ml_finding = false;
		if (!n->ml_find[0]) { status(n, NULL); return; }
		int num = find_text(n);
		if (!num) { status(n, "Not found."); return; }
		place(n, num);
		if (n->ansi) { rows(n); status(n, NULL); } else draw(n);
		return;
	}
	if (k < 0x20 || k >= 0x110000 || (k >= 0x7F && k < 0xA0)) return;		// keys, controls
	char b[4];
	int bl = utf8_put(k, b);
	if (l + (size_t)bl < sizeof(n->ml_find)) {
		memcpy(n->ml_find + l, b, (size_t)bl);
		n->ml_find[l + (size_t)bl] = 0;
		if (!n->ansi) out_textn(n, b, (uint32_t)bl);		// typed where the cursor is
	}
	if (n->ansi) status(n, NULL);
}

void mlist_key(node_t *n, uint32_t k) {
	int a = n->area, p = page_rows(n);
	if (n->ml_finding) { finding_key(n, k); return; }
	size_t gl = strlen(n->ml_go);
	if (k >= '0' && k <= '9') {
		if (gl + 1 < sizeof(n->ml_go)) { n->ml_go[gl] = (char)k; n->ml_go[gl + 1] = 0; }
		if (n->ansi) status(n, NULL); else { char c[2] = { (char)k, 0 }; out_text(n, c); }
		return;
	}
	if (gl && (k == K_BS || k == K_ESC)) {
		if (k == K_BS) n->ml_go[gl - 1] = 0; else n->ml_go[0] = 0;
		if (n->ansi) status(n, NULL); else if (k == K_BS) OUT_LIT(n, "\b \b");
		return;
	}
	if (gl && k == K_ENTER) {
		int want = atoi(n->ml_go);
		n->ml_go[0] = 0;
		if (!n->ansi) {
			// a number, with no bar to move: read it
			int num = want ? ml_find(n, a, want, +1) : 0;
			if (num == want && num) { reader_show(n, a, num); return; }
			out_nl(n);
		}
		mlist_open(n, a, want ? want : 1);
		return;
	}
	int last = n->ml_n ? n->ml_num[n->ml_n - 1] : 0, first = n->ml_n ? n->ml_num[0] : 0;
	switch (k < 128 ? upper(k) : k) {
	case K_UP:
		if (n->ml_bar > 0) { bar_to(n, n->ml_bar - 1); return; }
		if (first && (first = ml_find(n, a, first - 1, -1))) { fill(n, first); n->ml_bar = 0; rows(n); }
		return;
	case K_DOWN:
		if (n->ml_bar + 1 < n->ml_n) { bar_to(n, n->ml_bar + 1); return; }
		if (last && ml_find(n, a, last + 1, +1)) { fill(n, ml_find(n, a, first + 1, +1)); n->ml_bar = n->ml_n - 1; rows(n); }
		return;
	case K_PGDN: case K_RIGHT: case ' ':
		if (last && ml_find(n, a, last + 1, +1)) {
			fill(n, ml_find(n, a, last + 1, +1));
			if (n->ml_bar >= n->ml_n) n->ml_bar = n->ml_n - 1;
			rows(n);
		} else if (n->ml_n) bar_to(n, n->ml_n - 1);
		return;
	case K_PGUP: case K_LEFT: case 'P': {
		int top = first;
		for (int i = 0; i < p && top; i++) { int prev = ml_find(n, a, top - 1, -1); if (!prev) break; top = prev; }
		if (top && top != first) { fill(n, top); rows(n); }
		else if (n->ml_n) bar_to(n, 0);
		return;
	}
	case K_HOME: { int f = ml_find(n, a, 1, +1); if (f) { fill(n, f); n->ml_bar = 0; rows(n); } return; }
	case K_END: { int l = ml_find(n, a, msg_count(a), -1); if (l) { place(n, l); rows(n); } return; }
	case K_ENTER:
		if (!n->ansi) {
			// no bar: Enter turns the page
			if (last && ml_find(n, a, last + 1, +1)) { fill(n, ml_find(n, a, last + 1, +1)); n->ml_bar = 0; draw(n); }
			else { out_nl(n); status(n, "That is the end of the list."); }
			return;
		}
		if (n->ml_n) reader_show(n, a, n->ml_num[n->ml_bar]);
		return;
	case 'R': {
		// the first new one
		idx_t e;
		for (int num = ml_find(n, a, a == 0 ? 1 : (int)n->lastread[a] + 1, +1); num; num = ml_find(n, a, num + 1, +1))
			if (msg_idx(a, num, &e) && is_new(n, a, num, &e)) { reader_show(n, a, num); return; }
		status(n, "Nothing new here.");
		return;
	}
	case 'A': { int f = ml_find(n, a, 1, +1); if (f) reader_show(n, a, f); return; }
	case '/':
		// what was found last, offered again: Enter finds the next one
		n->ml_finding = true;
		if (n->ansi) status(n, NULL);
		else { out_nl(n); out_text(n, "Find (writer, subject): "); out_text(n, n->ml_find); }
		return;
	case 'W':
		if (n->ml_mode == ML_ALL) reader_write(n, a);
		return;
	case 'N':
		if (a == 0 || n->ml_mode != ML_ALL) return;
		for (int b = a + 1; b < bbs_nareas; b++)
			if (reader_can_read(n, b) && area_new(n, b)) { n->ml_mode = ML_ALL; mlist_open(n, b, 0); return; }
		status(n, "Nothing new in the forums after this one.");
		return;
	case 'Y':
		if (a == 0) return;
		n->ml_mode = n->ml_mode == ML_ALL ? ML_TO_ME : ML_ALL;
		mlist_open(n, a, n->ml_mode == ML_ALL && n->ml_n ? n->ml_num[n->ml_bar] : 0);
		return;
	case 'Q': case K_ESC:
		if (n->ml_mode == ML_TO_ME) { n->ml_mode = ML_ALL; mlist_open(n, a, n->ml_n ? n->ml_num[n->ml_bar] : 0); }
		else if (a == 0) show_menu(n);
		else forums_show(n);
		return;
	}
}
