/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- lightbar menus: a framed list of items, a bar moved with the
 * arrow keys, Enter for the item under it. Every item keeps its hot key,
 * so a menu's key handler stays as it was: ui_key() turns Enter into the
 * chosen item's key. docs/bbs.md, "Screens".
 *
 * VT100 only: the bar is reverse video, keys are bold. A terminal
 * without ANSI gets the items as a list and a prompt -- the hot keys do
 * everything there.
 */
#include <stdio.h>
#include <string.h>
#include "bbs_int.h"

void ui_begin(node_t *n, int id) {
	if (n->ui_id != id) n->ui_bar = 0;
	n->ui_id = id;
	n->ui_n = 0;
}

void ui_add(node_t *n, char key, const char *label, const char *right) {
	if (n->ui_n >= UI_ITEMS) return;
	n->ui[n->ui_n].key = key;
	n->ui[n->ui_n].label = label;
	snprintf(n->ui[n->ui_n].right, sizeof(n->ui[0].right), "%s", right ? right : "");
	n->ui_n++;
}

// One item's row inside the frame: "  K  Label .... right  ".
static void ui_row(node_t *n, int i) {
	char line[160];
	int inner = n->ui_w;
	out_goto(n, n->ui_row + 1 + i, n->ui_col + 1);
	bool on = i == n->ui_bar;
	if (on) out_rev(n, true);
	snprintf(line, sizeof(line), "  ");
	out_text(n, line);
	if (!on) out_bold(n, true);
	char k[2] = { n->ui[i].key, 0 };
	out_text(n, k);
	if (!on) out_bold(n, false);
	int rl = utf8_chars(n->ui[i].right);
	char lab[120];
	utf8_pad(lab, sizeof(lab), n->ui[i].label, inner - 5 - rl - 2);
	out_text(n, "  ");
	out_text(n, lab);
	if (rl) { if (!on) out_bold(n, true); out_text(n, n->ui[i].right); if (!on) out_bold(n, false); }
	out_text(n, "  ");
	if (on) out_rev(n, false);
}

void ui_draw(node_t *n, int row, const char *status) {
	if (n->ui_bar >= n->ui_n) n->ui_bar = n->ui_n ? n->ui_n - 1 : 0;
	if (!n->ansi) {
		// no cursor movement: a list, and the prompt
		for (int i = 0; i < n->ui_n; i++) {
			if (n->ui[i].right[0]) {
				char s[140];
				snprintf(s, sizeof(s), "%s  (%s)", n->ui[i].label, n->ui[i].right);
				item(n, n->ui[i].key, s);
			} else item(n, n->ui[i].key, n->ui[i].label);
		}
		out_nl(n);
		out_mci(n, "Your choice: ");
		return;
	}
	// the frame's width: the longest label, and room for its right part
	int w = 20;
	for (int i = 0; i < n->ui_n; i++) {
		int l = 5 + utf8_chars(n->ui[i].label) + 2 + utf8_chars(n->ui[i].right) + 2;
		if (l > w) w = l;
	}
	if (w > out_cols(n) - 6) w = out_cols(n) - 6;
	n->ui_w = w;
	n->ui_row = row;
	n->ui_col = 3;
	out_goto(n, row, n->ui_col);
	out_glyph(n, 0x250C);
	for (int i = 0; i < w; i++) out_glyph(n, 0x2500);
	out_glyph(n, 0x2510);
	for (int i = 0; i < n->ui_n; i++) {
		out_goto(n, row + 1 + i, n->ui_col);
		out_glyph(n, 0x2502);
		ui_row(n, i);
		out_glyph(n, 0x2502);
	}
	out_goto(n, row + 1 + n->ui_n, n->ui_col);
	out_glyph(n, 0x2514);
	for (int i = 0; i < w; i++) out_glyph(n, 0x2500);
	out_glyph(n, 0x2518);
	out_status(n, status ? status : " |15Up/Dn|07 move   |15Enter|07 choose   or press a letter");
}

uint32_t ui_key(node_t *n, uint32_t k) {
	if (!n->ui_n || !n->ansi) return k;
	int was = n->ui_bar;
	// no wrapping round: Up past the first item would land on Goodbye
	if (k == K_UP) { if (n->ui_bar > 0) n->ui_bar--; }
	else if (k == K_DOWN) { if (n->ui_bar + 1 < n->ui_n) n->ui_bar++; }
	else if (k == K_HOME || k == K_PGUP) n->ui_bar = 0;
	else if (k == K_END || k == K_PGDN) n->ui_bar = n->ui_n - 1;
	else if (k == K_ENTER) return (uint32_t)(unsigned char)n->ui[n->ui_bar].key;
	else {
		// a hot key: the bar goes there too, so coming back finds it
		for (int i = 0; i < n->ui_n; i++)
			if (upper(k) == (uint32_t)(unsigned char)n->ui[i].key) { n->ui_bar = i; break; }
		return k;
	}
	if (was != n->ui_bar) {
		ui_row(n, was);
		ui_row(n, n->ui_bar);
		out_goto(n, out_rows(n), out_cols(n) - 1);		// the cursor out of the way
	}
	return 0;
}
