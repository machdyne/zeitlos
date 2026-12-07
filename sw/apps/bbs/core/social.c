/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- the screens around a call: the notice before login, what is
 * new after it, the last callers and the one-liners. docs/bbs.md,
 * "Arriving".
 *
 *   <datadir>/text/notice.txt   the sysop's notice, framed on the welcome
 *                               screen (a first line "# Title" titles it)
 *   <datadir>/callers           the last CALLERS_KEEP logins
 *   <datadir>/oneliners         the last ONELINERS_KEEP one-liners
 *
 * Both lists are text, a record a line, fields separated by tabs:
 * "time<TAB>handle<TAB>location<TAB>how" and "time<TAB>handle<TAB>text".
 * Kept short, and rewritten whole (to a new file, renamed into place).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bbs_int.h"

#define CALLERS_KEEP   20
#define ONELINERS_KEEP 30
#define ONELINER_MAX   70			// characters

// One buffer for these small files: one caller at a time uses it.
static char sbuf[8192];

// The file's lines into lines[], at most `max`, the LAST ones kept; how many.
int tab_load(const char *rel, char **lines, int max) {
	char p[BBS_PATH_MAX];
	sbuf[0] = 0;
	if (!bbs_path(p, rel)) return 0;
	int h = plat_open(p, PLAT_READ);
	if (h < 0) return 0;
	int got = plat_read(h, sbuf, (int)sizeof(sbuf) - 1);
	plat_close(h);
	if (got <= 0) return 0;
	sbuf[got] = 0;
	int k = 0;
	for (char *s = sbuf; *s; ) {
		char *e = strchr(s, '\n');
		if (e) *e = 0;
		if (*s) {
			if (k == max) { memmove(lines, lines + 1, sizeof(char *) * (size_t)(max - 1)); k--; }
			lines[k++] = s;
		}
		if (!e) break;
		s = e + 1;
	}
	return k;
}

// The lines, and one more, written back: the last `keep` of them.
void tab_store(const char *rel, char **lines, int k, const char *more, int keep) {
	char p[BBS_PATH_MAX], tmp[BBS_PATH_MAX], tr[48];
	snprintf(tr, sizeof(tr), "%s.new", rel);
	if (!bbs_path(p, rel) || !bbs_path(tmp, tr)) return;
	int h = plat_open(tmp, PLAT_CREATE);
	if (h < 0) return;
	int total = k + (more ? 1 : 0), skip = total > keep ? total - keep : 0;
	for (int i = 0; i < k; i++) {
		if (skip) { skip--; continue; }
		plat_write(h, lines[i], (int)strlen(lines[i]));
		plat_write(h, "\n", 1);
	}
	if (more) { plat_write(h, more, (int)strlen(more)); plat_write(h, "\n", 1); }
	plat_close(h);
	plat_rename(tmp, p);
}

// A field of a stored line, by number (0-based), into out.
void tab_field(const char *line, int f, char *out, size_t cap) {
	const char *s = line;
	for (int i = 0; i < f && s; i++) { s = strchr(s, '\t'); if (s) s++; }
	if (!s) { out[0] = 0; return; }
	size_t l = strcspn(s, "\t");
	if (l >= cap) l = cap - 1;
	memcpy(out, s, l);
	out[l] = 0;
}

// Text for a stored line: no tabs, no line ends.
void tab_flat(char *dst, size_t cap, const char *src) {
	utf8_copy(dst, cap, src);
	for (char *p = dst; *p; p++) if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
}

// "today 16:58", "yesterday 22:41", "Dec 05 21:12" (UTC).
static void when(uint32_t t, char out[24]) {
	static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	char f[20];
	uint32_t day = t / 86400, today = plat_now() / 86400;
	fmt_time(t, f);
	int m = atoi(f + 5);
	if (day == today) snprintf(out, 24, "today %.5s", f + 11);
	else if (day + 1 == today) snprintf(out, 24, "yesterday %.5s", f + 11);
	else if (m >= 1 && m <= 12) snprintf(out, 24, "%s %.2s %.5s", mon[m - 1], f + 8, f + 11);
	else snprintf(out, 24, "%s", f);
}

// "Mon 07 Dec 17:45" (UTC)
static void stamp(uint32_t t, char out[24]) {
	static const char *wd[] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
	static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	char f[20];
	fmt_time(t, f);
	int m = atoi(f + 5);
	snprintf(out, 24, "%s %.2s %s %.5s", wd[(t / 86400) % 7], f + 8, m >= 1 && m <= 12 ? mon[m - 1] : "?", f + 11);
}

// -- the notice, before login --

// Characters a line of |codes shows.
static int shown_chars(const char *s) {
	char plain[400];
	int o = 0;
	for (const char *p = s; *p && o < (int)sizeof(plain) - 1; ) {
		if (p[0] == '|' && p[1] == '|') { plain[o++] = '|'; p += 2; continue; }
		if (p[0] == '|' && p[1] && p[2] &&
				((p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9') ||
				 (p[1] >= 'A' && p[1] <= 'Z' && p[2] >= 'A' && p[2] <= 'Z'))) { p += 3; continue; }
		plain[o++] = *p++;
	}
	plain[o] = 0;
	return utf8_chars(plain);
}

void notice_show(node_t *n) {
	char *lines[24];
	int k = tab_load("text/notice.txt", lines, 24);
	if (!k) return;
	const char *title = NULL;
	if (!strncmp(lines[0], "# ", 2)) { title = lines[0] + 2; memmove(lines, lines + 1, sizeof(char *) * (size_t)--k); }
	int w = title ? utf8_chars(title) + 4 : 0;
	for (int i = 0; i < k; i++) { int c = shown_chars(lines[i]) + 2; if (c > w) w = c; }
	if (w > out_cols(n) - 5) w = out_cols(n) - 5;
	out_text(n, "  ");
	out_glyph(n, 0x250C);
	int used = 0;
	if (title) {
		out_glyph(n, 0x2500); out_text(n, " "); out_bold(n, true); out_text(n, title); out_bold(n, false); out_text(n, " ");
		used = utf8_chars(title) + 3;
	}
	for (int i = used; i < w; i++) out_glyph(n, 0x2500);
	out_glyph(n, 0x2510);
	out_nl(n);
	for (int i = 0; i < k; i++) {
		out_text(n, "  ");
		out_glyph(n, 0x2502);
		out_text(n, " ");
		out_mci(n, lines[i]);
		out_attr_reset(n);
		for (int c = shown_chars(lines[i]) + 1; c < w; c++) out_text(n, " ");
		out_glyph(n, 0x2502);
		out_nl(n);
	}
	out_text(n, "  ");
	out_glyph(n, 0x2514);
	for (int i = 0; i < w; i++) out_glyph(n, 0x2500);
	out_glyph(n, 0x2518);
	out_nl(n);
	out_nl(n);
}

// -- last callers --

void callers_add(node_t *n) {
	char *lines[CALLERS_KEEP], line[200], h[USER_HANDLE_BYTES], loc[sizeof(n->user.location)];
	int k = tab_load("callers", lines, CALLERS_KEEP);
	tab_flat(h, sizeof(h), n->user.handle);
	tab_flat(loc, sizeof(loc), n->user.location);
	snprintf(line, sizeof(line), "%u\t%s\t%s\t%s", (unsigned)plat_now(), h, loc, n->transport);
	tab_store("callers", lines, k, line, CALLERS_KEEP);
}

// The last `max` callers, newest first, from the cursor's row on.
static void callers_rows(node_t *n, int max) {
	char *lines[CALLERS_KEEP], h[USER_HANDLE_BYTES], loc[64], how[12], t[16], w[24], cell[80];
	int k = tab_load("callers", lines, CALLERS_KEEP);
	if (!k) { out_text(n, "   Nobody yet."); out_nl(n); return; }
	for (int i = k - 1, shown = 0; i >= 0 && shown < max; i--, shown++) {
		tab_field(lines[i], 0, t, sizeof(t));
		tab_field(lines[i], 1, h, sizeof(h));
		tab_field(lines[i], 2, loc, sizeof(loc));
		tab_field(lines[i], 3, how, sizeof(how));
		when((uint32_t)strtoul(t, NULL, 10), w);
		out_text(n, "   ");
		utf8_pad(cell, sizeof(cell), h, 14); out_text(n, cell);
		if (out_cols(n) >= 60) {
			utf8_pad(cell, sizeof(cell), loc[0] ? loc : "-", 20); out_text(n, cell);
			utf8_pad(cell, sizeof(cell), w, 18); out_text(n, cell);
			out_text(n, how);
		} else out_text(n, w);
		out_nl(n);
	}
}

void callers_show(node_t *n) {
	out_title(n, "Last callers");
	callers_rows(n, out_rows(n) - 6 < CALLERS_KEEP ? out_rows(n) - 6 : CALLERS_KEEP);
	anykey(n, N_MENU);
}

// -- one-liners --

static void oneliner_rows(node_t *n, int max, bool numbered) {
	char *lines[ONELINERS_KEEP], h[USER_HANDLE_BYTES], text[ONELINER_MAX * 4 + 1], cell[80];
	int k = tab_load("oneliners", lines, ONELINERS_KEEP);
	if (!k) { out_text(n, "   Nobody has written one yet."); out_nl(n); return; }
	for (int i = k > max ? k - max : 0; i < k; i++) {
		tab_field(lines[i], 1, h, sizeof(h));
		tab_field(lines[i], 2, text, sizeof(text));
		if (numbered) { snprintf(cell, sizeof(cell), "%3d ", i + 1); out_text(n, cell); }
		else out_text(n, "   ");
		out_bold(n, true);
		utf8_pad(cell, sizeof(cell), h, 12);
		out_text(n, cell);
		out_bold(n, false);
		utf8_pad(cell, sizeof(cell), text, out_cols(n) - 1 - 16);
		out_text(n, cell);
		out_nl(n);
	}
}

void oneliners_show(node_t *n) {
	bool sysop = (n->user.flags & USER_F_SYSOP) != 0;
	set_state(n, N_ONELINERS);
	out_title(n, "One-liners");
	oneliner_rows(n, out_rows(n) - 6 < ONELINERS_KEEP ? out_rows(n) - 6 : ONELINERS_KEEP, sysop);
	out_status(n, sysop ? " |15A|07 add a line   |15D|07 delete one   |15Q|07 back" : " |15A|07 add a line   |15Q|07 back");
}

void oneliners_key(node_t *n, uint32_t k) {
	switch (upper(k)) {
	case 'A':
		out_nl(n);
		field(n, N_ONELINER_ADD, "|15Your line|07: ", ONELINER_MAX, false, NULL);
		return;
	case 'D':
		if (!(n->user.flags & USER_F_SYSOP)) return;
		out_nl(n);
		field(n, N_ONELINER_DEL, "|15Delete line number|07: ", 3, false, NULL);
		return;
	case 'Q': case K_ESC: case K_ENTER:
		show_menu(n);
		return;
	}
}

// A field finished on the one-liners' screen.
void oneliners_field(node_t *n) {
	char *lines[ONELINERS_KEEP];
	if (n->state == N_ONELINER_ADD && n->field[0]) {
		char line[ONELINER_MAX * 4 + USER_HANDLE_BYTES + 32], h[USER_HANDLE_BYTES], t[ONELINER_MAX * 4 + 1];
		int k = tab_load("oneliners", lines, ONELINERS_KEEP);
		tab_flat(h, sizeof(h), n->user.handle);
		tab_flat(t, sizeof(t), n->field);
		bool blank = true;
		for (const char *p = t; *p; p++) if (*p != ' ') blank = false;
		if (!blank) {
			snprintf(line, sizeof(line), "%u\t%s\t%s", (unsigned)plat_now(), h, t);
			tab_store("oneliners", lines, k, line, ONELINERS_KEEP);
			bbs_logf("node %d: %s added a one-liner", node_index(n) + 1, n->user.handle);
		}
	} else if (n->state == N_ONELINER_DEL && n->field[0] && (n->user.flags & USER_F_SYSOP)) {
		int k = tab_load("oneliners", lines, ONELINERS_KEEP), which = atoi(n->field);
		if (which >= 1 && which <= k) {
			memmove(lines + which - 1, lines + which, sizeof(char *) * (size_t)(k - which));
			tab_store("oneliners", lines, k - 1, NULL, ONELINERS_KEEP);
			bbs_logf("node %d: %s deleted one-liner %d", node_index(n) + 1, n->user.handle, which);
		}
	}
	oneliners_show(n);
}

// -- arriving: after login, before the menu --

void arrive_show(node_t *n) {
	char line[200], s[24];
	user_t *u = &n->user;
	set_state(n, N_ARRIVE);
	snprintf(line, sizeof(line), "Welcome back, %s", u->handle);
	stamp(plat_now(), s);
	out_titlebar(n, u->calls > 1 ? line : "Welcome", s);
	out_nl(n);
	if (u->prev_login) {
		stamp(u->prev_login, s);
		snprintf(line, sizeof(line), "  Your last call: %s UTC.  This is call %u.", s, (unsigned)u->calls);
	} else snprintf(line, sizeof(line), "  Welcome, %s -- this is your first call.", u->handle);
	out_text(n, line);
	out_nl(n);
	out_nl(n);

	// what is new for this caller
	int mail = mail_new(n), msgs = 0, forums = 0, rep = 0;
	for (int a = 1; a < bbs_nareas; a++) {
		if (!reader_can_read(n, a)) continue;
		int k = area_new(n, a);
		if (k) { msgs += k; forums++; }
		rep += replies_new(n, a);
	}
	char parts[3][48];
	int np = 0;
	if (mail) snprintf(parts[np++], 48, "%d new letter%s", mail, mail == 1 ? "" : "s");
	if (msgs) snprintf(parts[np++], 48, "%d new message%s in %d forum%s", msgs, msgs == 1 ? "" : "s", forums, forums == 1 ? "" : "s");
	if (rep) snprintf(parts[np++], 48, "%d repl%s to you", rep, rep == 1 ? "y" : "ies");
	char jp[48];
	int jn = (u->flags & USER_F_SYSOP) ? join_pending() : 0;
	if (jn) snprintf(jp, sizeof(jp), "%d pending join request%s", jn, jn == 1 ? "" : "s");
	out_bold(n, true);
	out_text(n, "  For you   ");
	if (!np) { out_bold(n, false); out_text(n, u->prev_login ? "nothing new since your last call" : "nothing waiting for you yet"); }
	for (int i = 0; i < np; i++) {
		if (i) { out_bold(n, false); out_text(n, "  \xC2\xB7  "); out_bold(n, true); }
		out_text(n, parts[i]);
	}
	out_bold(n, false);
	out_nl(n);
	if (jn) { out_text(n, "            "); out_bold(n, true); out_text(n, jp); out_bold(n, false); out_text(n, " -- Sysop, then Network"); out_nl(n); }
	out_nl(n);

	// the room left, shared by the two lists
	int room = out_rows(n) - 10, each = room / 2 - 2;
	if (each > 5) each = 5;
	if (each < 2) each = 2;
	out_bold(n, true); out_text(n, "  Last callers"); out_bold(n, false); out_nl(n);
	callers_rows(n, each);
	out_nl(n);
	out_bold(n, true); out_text(n, "  One-liners"); out_bold(n, false); out_nl(n);
	oneliner_rows(n, each, false);
	out_status(n, rep ? " |15N|07 new-scan   |15Y|07 replies to you   |15O|07 add a one-liner   |15Enter|07 main menu"
		: " |15N|07 new-scan   |15O|07 add a one-liner   |15Enter|07 main menu");
}

void arrive_key(node_t *n, uint32_t k) {
	switch (upper(k)) {
	case 'N': newscan_start(n); return;
	case 'Y': replies_start(n); return;
	case 'O': oneliners_show(n); return;
	default: show_menu(n); return;
	}
}
