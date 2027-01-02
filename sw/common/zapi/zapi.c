/*
 * Zeitlos
 * Copyright (c) 2025 Lone Dynamics Corporation. All rights reserved.
 *
 * The Zeitlos Scheme API -- Files. See zapi.h and docs/scheme_api.md.
 *
 * Every procedure here has exactly the shape ms.c's own bi_* builtins
 * do (ms_val *(*)(ms_val *args), args pre-evaluated by ms_eval()
 * before this ever runs) -- nothing Zeitlos-specific about the
 * calling convention itself, see ms_api.h's own comment on
 * ms_builtin. Bad argument types raise a real Scheme panic
 * (ms_log(MS_PANIC, ...), caught by repl.c's existing
 * setjmp/longjmp recovery around every eval), same as ms's own
 * "expected a string"/"expected a number" builtins already do --
 * deliberately not a second, quieter error convention just for
 * Zeitlos-added procedures.
 *
 * THE REFERENCE IS MADE FROM THIS FILE. Each procedure has an entry in
 * `//:` lines, under the latest `//@ Section` line above it, which
 * tools/gen_zapi.py turns into /docs/zapi.txt (in flash, what (help)
 * and (apropos) read) and docs/zapi.md:
 *
 *   //@ Files
 *   //: (file-size "file")
 *   //:   The file's size in bytes, or #f if it is missing or empty.
 *   //:   > (file-size "/docs/repl.md")  =>  5981
 *
 * The build fails on a procedure with no entry, and on an entry with
 * no procedure. docs/scheme_api.md has the rules.
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>	// snprintf() -- see zapi_read_form() below
#include <unistd.h>	// sbrk() -- see the `free` procedure below

#include "ms_api.h"
#include "../zfsapp.h"
#include "../zwm.h"
#include "../zwin.h"
#include "../zfont.h"
#include "../zkbd.h"	// Z_KEY_*, for window key events
#include "../zdns.h"
#include "../znet.h"
#include "../zstream.h"
#include "../zproc.h"
#include "../zrtc.h"	// the wall clock -- see (current-time)/
								// (current-date) below
#include "../zrng.h"	// the system CSPRNG -- see (random) below
#include "../zpad.h"	// gamepads -- see (gamepad ...) below
#include "../zcolor.h"	// game-mode colour -- see (color-mode ...)
#include "../zuart.h"	// UART1 -- see (uart1-* ...) below
#include "../zi2c.h"	// bit-bang I2C -- see (i2c-* ...) below
#include "../zi2cx.h"	// ...or a bus by name: a bench bus, "pmodN"
#include "../zspi.h"	// bit-bang SPI -- see (spi-* ...) below
#include "../zgpio.h"	// the GPIO ports -- see (gpio-* ...)
								// below. Direct MMIO, no syscall: this is
								// a peripheral an app touches itself, same
								// as zpad.h above. See docs/gpio.md.
#include "../zsoc.h"	// Z_VIDEO_MODE_*, z_video_mode_name(),
								// z_video_mode_from_name() -- the naming
								// helpers only. The actual get/set go
								// through zeitlos.h's syscall wrappers
								// (z_video_mode_get/_set), not zsoc.h's
								// direct-MMIO inlines.
#include "zapi.h"
#include "zapi_doc.h"
#include "../zpaths.h"

// -- small shared helpers --

static const char *zapi_arg_str(ms_val *v, const char *who) {
	if (!ms_is_str(v)) ms_log(MS_PANIC, "%s: expected a string", who);
	return ms_str_val(v);
}

static int zapi_arg_int(ms_val *v, const char *who) {
	if (!ms_is_num(v)) ms_log(MS_PANIC, "%s: expected a number", who);
	return (int)ms_num_val(v);
}

// Is this argument a "yes"? Used by the GPIO setters below.
//
// ms_api.h exports no boolean predicate -- only ms_mk_bool() -- and
// this file is deliberately the place where new procedures live
// WITHOUT touching the ms submodule (see docs/scheme_api.md). It does
// not need one: #t and #f are singletons in ms.c, so ms_mk_bool(false)
// hands back the one and only #f object and identity against it is the
// entire test. That is precisely ms.c's own truthy().
//
// WITH ONE DELIBERATE DEVIATION: a NUMBER is judged by its value, so 0
// is false here where Scheme says every number is true. This is for
// hardware, and `(gpio-set 0 3 0)` meaning "drive it high" would be an
// afternoon lost -- especially since the shell's own `gpio 0 3 0`
// (sw/os/sh.c) means low, and somebody moving between the two should
// not have to hold two rules. #f is still false, so both spellings
// work and neither surprises.
static bool zapi_arg_truthy(ms_val *v) {
	if (ms_is_num(v)) return ms_num_val(v) != 0;
	return v != ms_mk_bool(false);
}

// -- Files --

//@ Files
//: (ls)
//: (ls "path")
//:   The names in a directory, each a full path, as a list of strings.
//:   () for an empty or missing directory. No path: the root.
//:   > (ls "/docs")
//
// (ls) or (ls "path") -- list of filenames (each a full "/"-prefixed
// path, e.g. "/WM") as strings. An empty or missing directory just
// returns an empty list, not an error -- consistent with fs_list()'s
// own "NULL means nothing to show" convention (zfsapp.h).
static ms_val *zapi_ls(ms_val *args) {

	const char *path = NULL;
	if (!ms_is_nil(args)) path = zapi_arg_str(ms_car(args), "ls");

	uint32_t count = 0;
	char **names = fs_list(path, 0, &count);

	if (!names) return ms_mk_str_list(NULL, 0);

	// ms_mk_str_list() takes ownership of each STRING (frees them
	// itself, eventually, via GC) but not of the ARRAY fs_list()
	// itself malloc'd to hold the pointers -- that's this function's
	// own to free, same as any other fs_list() caller would need to.
	ms_val *result = ms_mk_str_list(names, (int)count);
	free(names);
	return result;

}

//: (file-size "file")
//:   The file's size in bytes, or #f if it is missing or empty.
//:   > (file-size "/docs/repl.md")  =>  5981
//
// (file-size "name") -- size in bytes, or #f if missing (or
// genuinely empty -- fs_size()'s own documented ambiguity, zfsapp.h).
static ms_val *zapi_file_size(ms_val *args) {
	const char *name = zapi_arg_str(ms_car(args), "file-size");
	int sz = fs_size((char *)name);
	if (sz <= 0) return ms_mk_bool(false);
	return ms_mk_num(sz);
}

//: (read-file "file")
//:   The whole file as a string; #f if it is missing, empty or cannot
//:   be read. For text: a zero byte ends the string.
//:   > (read-file "/ram/a.txt")  =>  "hi"
//
// (read-file "name") -- whole file contents as a string, or #f if
// missing/unreadable.
static ms_val *zapi_read_file(ms_val *args) {

	const char *name = zapi_arg_str(ms_car(args), "read-file");

	int sz = fs_size((char *)name);
	if (sz <= 0) return ms_mk_bool(false);

	char *raw = fs_mallocfile((char *)name);
	if (!raw) return ms_mk_bool(false);

	// fs_mallocfile() returns exactly `sz` raw bytes, NOT
	// NUL-terminated (sw/ext/te/te.c's own te_load(), the other
	// current caller, tracks the size separately rather than relying
	// on a terminator -- see its own for-loop). ms's T_STR values
	// ARE plain NUL-terminated C strings throughout ms.c (strlen()
	// etc.), so a fresh, terminated copy is needed here --
	// ms_mk_str() takes ownership of whatever it's handed, so this
	// copy becomes that value's storage for its whole lifetime, no
	// further copy beyond this one.
	//
	// A file containing an embedded NUL byte will read back
	// truncated at that byte (ms strings have no embedded-NUL
	// support) -- fine for ordinary text, not a safe way to read an
	// arbitrary binary file. Worth knowing, not fixed here.
	char *s = malloc((size_t)sz + 1);
	if (!s) { free(raw); return ms_mk_bool(false); }
	memcpy(s, raw, (size_t)sz);
	s[sz] = 0;
	free(raw);

	return ms_mk_str(s);

}

//: (write-file "file" "text")
//:   Creates or replaces the file with the text. #t, or #f on failure.
//:   > (write-file "/ram/a.txt" "hi")  =>  #t
//
// (write-file "name" "contents") -- creates/truncates + writes;
// #t/#f. Same embedded-NUL caveat as read-file above, in reverse:
// strlen() is what decides how much of `contents` gets written.
static ms_val *zapi_write_file(ms_val *args) {

	const char *name = zapi_arg_str(ms_car(args), "write-file");
	const char *content = zapi_arg_str(ms_car(ms_cdr(args)), "write-file");

	int len = (int)strlen(content);
	int written = fs_write_file((char *)name, (char *)content, len);

	return ms_mk_bool(written == len);

}

//: (delete-file "file")
//:   Deletes the file. #t, or #f on failure.
//:   > (delete-file "/ram/a.txt")  =>  #t
//
// (delete-file "name") -- #t/#f.
static ms_val *zapi_delete_file(ms_val *args) {
	const char *name = zapi_arg_str(ms_car(args), "delete-file");
	return ms_mk_bool(fs_unlink((char *)name) != 0);
}

// -- Windows --
//
// A window created here is owned by `repl`'s OWN pid, not whichever
// `term` connection happened to type the command -- z_win_create()
// runs inside repl's process regardless of which connection's line
// triggered it, so this falls out for free (docs/scheme_api.md, "Writing a procedure in C",
// "Window ownership"). A window's lifetime is tied to repl itself,
// not to any one connection -- it survives a `term` disconnect the
// same way a Scheme `define` already does (both live in the same
// shared ms_global_env/process state), and there's deliberately no
// cleanup-on-Z_PORT_CLOSE the way te_bridge.c's single editor session
// needs.
//
// Repainting: a window with a handler or widgets is repainted when wm
// asks (Z_WM_REDRAW, "Apps" below): repl clears it, the handler draws
// the app's content and repl draws the widgets over it. A plain
// drawing window -- no (win-on ...), no widgets -- keeps the old
// behaviour: what it drew stays on the glass until something
// overdraws it, and a REDRAW for it is not answered.

// small, fixed-size, bounded table -- same "small on purpose" spirit
// as Z_REPL_MAX_CONNS (repl.c) itself. Maps a window's own wm-
// assigned id (exposed to Scheme as a plain number, see
// docs/scheme_api.md's "Handles" note) to the
// z_win_t (x/y/w/h) z_win_fill_rect()/z_win_draw_text()/z_win_hw_*()
// all need to compute the right clip/offset. Raise if real usage
// needs more than a handful of windows open via Scheme at once.
#define ZAPI_WIN_MAX 4	// a z_win_t is ~450 bytes of repl's RAM budget each

typedef struct {
	bool	used;
	z_win_t	win;
	// -- an app's window (docs/repl.md): (win-on ...) has given it a
	// handler, which repl calls with its events; `conn` is the term
	// connection that created it, where the handler's output goes.
	bool	handler;
	int8_t	conn;
	int8_t	focus;		// zapi_widgets[] index with the keyboard, or -1
	int8_t	pressed;	// the button the pointer went down on, or -1
	uint8_t	buttons;	// the mouse buttons as last reported
} zapi_win_slot_t;

static zapi_win_slot_t zapi_windows[ZAPI_WIN_MAX];

static z_win_t *zapi_find_window(int id) {
	for (int i = 0; i < ZAPI_WIN_MAX; i++)
		if (zapi_windows[i].used && zapi_windows[i].win.id == id)
			return &zapi_windows[i].win;
	return NULL;
}

// like zapi_find_window(), but raises a real Scheme error instead of
// silently returning NULL -- used by every drawing/clear procedure
// below, where a missing window is virtually always a usage mistake
// (wrong id, a window id that belongs to some OTHER app entirely --
// e.g. `term`'s own window, id 1, owner != repl's own pid -- or one
// this process already destroyed) rather than a legitimate, expected
// outcome the caller would want to branch on quietly. This is
// deliberately NOT how the Files procedures handle "not found"
// (file-size/read-file return #f for a missing file, no panic) --
// a missing FILE is common and often exactly what a caller is
// checking for ("does this exist yet"); a missing WINDOW handed to a
// drawing call essentially never is, there's nothing useful to draw
// into. win-destroy is the one exception (still returns #f, not a
// panic, on an already-gone id) -- destroying something twice is a
// common, often-intentional pattern (e.g. an unconditional cleanup
// step) worth tolerating quietly, unlike trying to draw into nothing.
static z_win_t *zapi_win_or_panic(int id, const char *who) {
	z_win_t *win = zapi_find_window(id);
	if (!win)
		ms_log(MS_PANIC,
			"%s: no window with id %d -- create one with win-create "
			"first, or it may already be destroyed (window ids from "
			"other apps, e.g. term's own window, don't work here --"
			" only ones this process created itself)", who, id);
	return win;
}

// converts WINDOW-relative coordinates -- (0,0) is the window's own
// content top-left, i.e. already past the 1px frame border AND the
// 1px breathing-room margin z_win_content_rect() (zwin.c) insets by
// on every edge -- into absolute framebuffer coordinates, and hands
// back the same clip rect every drawing call needs to stay inside
// this window's own bounds.
//
// Deliberately NOT going through z_win_hw_line()/z_win_hw_box()/
// z_win_draw_text() (zwin.c) for this: those three are inconsistent
// with each other about what "0,0" even means. z_win_hw_line()/
// z_win_hw_box() take screen coordinates outright (clipped to the
// window, but never offset by win->x/win->y at all) -- passing them a
// small x0/y0 draws near the SCREEN origin, nowhere near this window,
// unless it happens to already be near (0,0) on screen. z_win_draw_
// text() DOES offset, but by `win->x` on the X axis specifically
// (the window's outer, BORDER-inclusive edge) while using `clip.y0`
// (the true content-area edge, past the margin) on Y -- so text at
// x=0 has its leftmost ~2px silently clipped, since clip.x0 is
// win->x+2, past where x=0 actually lands.
//
// Going straight to z_fb_hw_line()/z_fb_hw_box()/z_fb_draw_text()
// (zgfx.h) here sidesteps all of that: every zapi_* drawing procedure
// below uses the exact same (0,0) = content top-left convention,
// documented in docs/scheme_api.md, with no cross-axis inconsistency
// -- and without touching zwin.c itself, so nothing else that already
// calls z_win_hw_line()/z_win_hw_box()/z_win_draw_text() (e.g.
// sw/apps/hello_win) has its existing behavior changed underneath it.
static void zapi_win_rect(const z_win_t *win, z_clip_t *clip) {
	z_win_content_rect(win, clip);
}

// -- Apps: buttons, text fields and events (docs/repl.md) --
//
// A window becomes an app's when (win-on w handler) gives it a
// handler. repl's message loop (repl.c) then turns what wm sends that
// window into events and calls the handler with each, as a list:
//
//   (redraw)        the window needs its content drawn again
//   (key k)         a key: a character, or up down left right enter
//                   escape tab backspace delete home end page-up
//                   page-down f1..f12
//   (click x y)     a mouse button pressed, window coordinates
//   (button n)      button n was pressed (click, or Enter/Space on it)
//   (enter n)       Enter in text field n; (field-text w n) is its text
//   (close)         the close icon; the window goes after the handler
//
// Buttons and fields are drawn and run here, in C, so an app gets the
// system's look, Tab between them and typing in a field without a
// line of Scheme for any of it. They live in two small pools shared by
// every window, not per window: the RAM is repl's budget
// (docs/flash_apps.md, "Budgets").

#define ZAPI_WIDGETS	16	// buttons and fields, every window together
#define ZAPI_FIELDS	6
#define ZAPI_FIELD_CAP	64
#define ZAPI_LABEL_MAX	20

typedef struct {
	bool	used;
	uint8_t	slot;		// zapi_windows[] index
	uint8_t	num;		// the number Scheme knows it by
	int8_t	field;		// zapi_fields[] index, or -1 for a button
	int16_t	x, y, w, h;
	char	label[ZAPI_LABEL_MAX];
} zapi_widget_t;

static zapi_widget_t zapi_widgets[ZAPI_WIDGETS];

// A text field: ASCII, one line, a caret and nothing else. Not zedit
// (sw/common/zedit.c, the dialogs' field): that and the UTF-8 it
// brings were 5 KB of repl's flash budget, for accented letters a
// beginner's form rarely needs.
typedef struct {
	bool	used;
	uint8_t	len, cur, scroll;
	char	buf[ZAPI_FIELD_CAP];
} zapi_field_t;
static zapi_field_t zapi_fields[ZAPI_FIELDS];

static void zapi_field_set_text(zapi_field_t *f, const char *s) {
	f->len = 0;
	while (s && *s && f->len < ZAPI_FIELD_CAP - 1) f->buf[f->len++] = *s++;
	f->buf[f->len] = 0;
	f->cur = f->len;
	f->scroll = 0;
}

// The keys a field takes; false for one it leaves to the window.
static bool zapi_field_key(zapi_field_t *f, uint32_t k) {
	if (k >= ' ' && k < 0x7f) {
		if (f->len >= ZAPI_FIELD_CAP - 1) return true;
		memmove(f->buf + f->cur + 1, f->buf + f->cur, (size_t)(f->len - f->cur + 1));
		f->buf[f->cur++] = (char)k;
		f->len++;
	} else if ((k == 0x7f || k == 8) && f->cur) {
		memmove(f->buf + f->cur - 1, f->buf + f->cur, (size_t)(f->len - f->cur + 1));
		f->cur--; f->len--;
	} else if (k == Z_KEY_DELETE && f->cur < f->len) {
		memmove(f->buf + f->cur, f->buf + f->cur + 1, (size_t)(f->len - f->cur));
		f->len--;
	} else if (k == Z_KEY_LEFT) { if (f->cur) f->cur--; }
	else if (k == Z_KEY_RIGHT) { if (f->cur < f->len) f->cur++; }
	else if (k == Z_KEY_HOME) f->cur = 0;
	else if (k == Z_KEY_END) f->cur = f->len;
	else return false;
	return true;
}

int repl_cur_conn = -1;		// set by repl.c around each command

static void zapi_widget_draw(int k) {

	zapi_widget_t *w = &zapi_widgets[k];
	zapi_win_slot_t *s = &zapi_windows[w->slot];
	const z_win_t *win = &s->win;
	bool focus = s->focus == k;

	z_clip_t c;
	z_win_select(win);
	zapi_win_rect(win, &c);
	int x0 = c.x0 + w->x, y0 = c.y0 + w->y, x1 = x0 + w->w - 1, y1 = y0 + w->h - 1;
	int fg = s->pressed == k ? 0 : 1;
	z_fb_hw_fill_rect(x0, y0, w->w, w->h, !fg);
	z_fb_hw_fill_rect(x0, y0, w->w, 1, fg);
	z_fb_hw_fill_rect(x0, y1, w->w, 1, fg);
	z_fb_hw_fill_rect(x0, y0, 1, w->h, fg);
	z_fb_hw_fill_rect(x1, y0, 1, w->h, fg);
	z_clip_t in = { x0 + 1, y0 + 1, x1 - 1, y1 - 1 };

	if (w->field >= 0) {
		// the text from `scroll`, kept so the caret is in the box
		zapi_field_t *f = &zapi_fields[w->field];
		int cols = (w->w - 6) / z_font_6x12.w;
		if (cols < 1) cols = 1;
		if (f->cur < f->scroll) f->scroll = f->cur;
		if (f->cur > f->scroll + cols) f->scroll = (uint8_t)(f->cur - cols);
		z_fb_draw_text(x0 + 3, y0 + 2, f->buf + f->scroll, 1, &z_font_6x12, &in);
		if (focus)
			z_fb_hw_fill_rect(x0 + 3 + (f->cur - f->scroll) * z_font_6x12.w, y0 + 2,
				1, w->h - 4, 1);
		return;
	}

	// a button: framed, the label centred; inverted while pressed,
	// a second frame inside while it has the keyboard
	if (focus) {
		z_fb_hw_fill_rect(x0 + 2, y0 + 2, w->w - 4, 1, fg);
		z_fb_hw_fill_rect(x0 + 2, y1 - 2, w->w - 4, 1, fg);
		z_fb_hw_fill_rect(x0 + 2, y0 + 2, 1, w->h - 4, fg);
		z_fb_hw_fill_rect(x1 - 2, y0 + 2, 1, w->h - 4, fg);
	}
	int tw = (int)strlen(w->label) * z_font_6x12.w;
	z_fb_draw_text(x0 + (w->w - tw) / 2, y0 + (w->h - z_font_6x12.h) / 2,
		w->label, fg, &z_font_6x12, &in);

}

static void zapi_widgets_draw(int slot) {
	for (int k = 0; k < ZAPI_WIDGETS; k++)
		if (zapi_widgets[k].used && zapi_widgets[k].slot == slot)
			zapi_widget_draw(k);
}

// Destroys window `slot`, and its buttons and fields with it.
static void zapi_slot_free(int slot) {
	for (int k = 0; k < ZAPI_WIDGETS; k++) {
		if (!zapi_widgets[k].used || zapi_widgets[k].slot != slot) continue;
		if (zapi_widgets[k].field >= 0) zapi_fields[zapi_widgets[k].field].used = false;
		zapi_widgets[k].used = false;
	}
	z_win_destroy(&zapi_windows[slot].win);
	zapi_windows[slot].used = false;
}

static int zapi_slot_of(int id) {
	for (int i = 0; i < ZAPI_WIN_MAX; i++)
		if (zapi_windows[i].used && zapi_windows[i].win.id == id) return i;
	return -1;
}

// The widget numbered `num` in window slot `slot`, or -1.
static int zapi_widget_of(int slot, int num) {
	for (int k = 0; k < ZAPI_WIDGETS; k++)
		if (zapi_widgets[k].used && zapi_widgets[k].slot == slot && zapi_widgets[k].num == num)
			return k;
	return -1;
}

// Adds a widget to window `id`'s, numbered from 1 in each window.
static int zapi_widget_new(int id, int x, int y, int w, int h, const char *who) {
	(void)zapi_win_or_panic(id, who);
	int slot = zapi_slot_of(id), num = 1, k;
	for (k = 0; k < ZAPI_WIDGETS; k++)
		if (zapi_widgets[k].used && zapi_widgets[k].slot == slot && zapi_widgets[k].num >= num)
			num = zapi_widgets[k].num + 1;
	for (k = 0; k < ZAPI_WIDGETS && zapi_widgets[k].used; k++) ;
	if (k == ZAPI_WIDGETS)
		ms_log(MS_PANIC, "%s: no room for more (%d buttons and fields in all)", who, ZAPI_WIDGETS);
	memset(&zapi_widgets[k], 0, sizeof(zapi_widgets[k]));
	zapi_widgets[k].used = true;
	zapi_widgets[k].slot = (uint8_t)slot;
	zapi_widgets[k].num = (uint8_t)num;
	zapi_widgets[k].field = -1;
	zapi_widgets[k].x = (int16_t)x; zapi_widgets[k].y = (int16_t)y;
	zapi_widgets[k].w = (int16_t)w; zapi_widgets[k].h = (int16_t)h;
	return k;
}

//@ Windows and apps
//: (button w x y width height "label")
//:   A push button in window w; returns its number. Pressing it sends
//:   the window's handler (button n).
//:   > (button w 4 30 50 16 "+1")  =>  1
//
// (button w x y width height "label") -- a push button in window w;
// returns its number. Pressing it sends the window's handler
// (button n).
static ms_val *zapi_button(ms_val *args) {
	int v[5];
	for (int i = 0; i < 5; i++) { v[i] = zapi_arg_int(ms_car(args), "button"); args = ms_cdr(args); }
	const char *label = zapi_arg_str(ms_car(args), "button");
	int k = zapi_widget_new(v[0], v[1], v[2], v[3], v[4], "button");
	snprintf(zapi_widgets[k].label, ZAPI_LABEL_MAX, "%s", label);
	zapi_widget_draw(k);
	return ms_mk_num(zapi_widgets[k].num);
}

//: (field w x y width)
//: (field w x y width "text")
//:   A one-line text field in window w; returns its number. Enter in it
//:   sends the handler (enter n).
//:   > (field w 4 4 100 "type here")  =>  2
//
// (field w x y width) or (field w x y width "text") -- a one-line text
// field; returns its number. Enter in it sends (enter n).
static ms_val *zapi_field(ms_val *args) {
	int v[4];
	for (int i = 0; i < 4; i++) { v[i] = zapi_arg_int(ms_car(args), "field"); args = ms_cdr(args); }
	const char *init = ms_is_nil(args) ? NULL : zapi_arg_str(ms_car(args), "field");
	int f;
	for (f = 0; f < ZAPI_FIELDS && zapi_fields[f].used; f++) ;
	if (f == ZAPI_FIELDS)
		ms_log(MS_PANIC, "field: no room for more (%d text fields in all)", ZAPI_FIELDS);
	int k = zapi_widget_new(v[0], v[1], v[2], v[3], z_font_6x12.h + 4, "field");
	zapi_fields[f].used = true;
	zapi_field_set_text(&zapi_fields[f], init);
	zapi_widgets[k].field = (int8_t)f;
	if (zapi_windows[zapi_widgets[k].slot].focus < 0)
		zapi_windows[zapi_widgets[k].slot].focus = (int8_t)k;	// typing goes here
	zapi_widget_draw(k);
	return ms_mk_num(zapi_widgets[k].num);
}

static zapi_widget_t *zapi_field_or_panic(ms_val *args, const char *who) {
	int id = zapi_arg_int(ms_car(args), who);
	int num = zapi_arg_int(ms_car(ms_cdr(args)), who);
	(void)zapi_win_or_panic(id, who);
	int k = zapi_widget_of(zapi_slot_of(id), num);
	if (k < 0 || zapi_widgets[k].field < 0)
		ms_log(MS_PANIC, "%s: window %d has no text field %d", who, id, num);
	return &zapi_widgets[k];
}

//: (field-text w n)
//:   The text in field n of window w, as a string.
//:   > (field-text w 2)  =>  "type here"
//
// (field-text w n) -- what text field n holds, as a string.
static ms_val *zapi_field_text(ms_val *args) {
	zapi_widget_t *w = zapi_field_or_panic(args, "field-text");
	char *s = strdup(zapi_fields[w->field].buf);
	if (!s) return ms_mk_bool(false);
	return ms_mk_str(s);
}

//: (field-set! w n "text")
//:   Replaces the text in field n of window w. #t.
//:   > (field-set! w 2 "")  =>  #t
//
// (field-set! w n "text") -- replaces it.
static ms_val *zapi_field_set(ms_val *args) {
	zapi_widget_t *w = zapi_field_or_panic(args, "field-set!");
	const char *s = zapi_arg_str(ms_car(ms_cdr(ms_cdr(args))), "field-set!");
	zapi_field_set_text(&zapi_fields[w->field], s);
	zapi_widget_draw((int)(w - zapi_widgets));
	return ms_mk_bool(true);
}

// (%win-mark w) -- called by win-on (the Scheme side, zapi_register()):
// this window has a handler now.
static ms_val *zapi_win_mark(ms_val *args) {
	int slot = zapi_slot_of(zapi_arg_int(ms_car(args), "win-on"));
	if (slot < 0) return ms_mk_bool(false);
	zapi_windows[slot].handler = true;
	return ms_mk_bool(true);
}

// -- turning wm's messages into events --

static int zapi_pending_redraw = -1;	// slot to finish after the handler
static int zapi_pending_close = -1;	// slot to destroy after the handler

static const char *zapi_key_name(uint32_t k) {
	static const struct { uint32_t k; const char *n; } names[] = {
		{ '\r', "enter" }, { 27, "escape" }, { '\t', "tab" }, { 0x7f, "backspace" },
		{ 8, "backspace" }, { Z_KEY_UP, "up" }, { Z_KEY_DOWN, "down" },
		{ Z_KEY_LEFT, "left" }, { Z_KEY_RIGHT, "right" }, { Z_KEY_HOME, "home" },
		{ Z_KEY_END, "end" }, { Z_KEY_PAGEUP, "page-up" },
		{ Z_KEY_PAGEDOWN, "page-down" }, { Z_KEY_DELETE, "delete" },
	};
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (names[i].k == k) return names[i].n;
	return NULL;
}

// Tab: the next widget in the window, round to the first.
static void zapi_focus_next(int slot) {
	zapi_win_slot_t *s = &zapi_windows[slot];
	int old = s->focus, k = old;
	for (int n = 0; n < ZAPI_WIDGETS; n++) {
		k = (k + 1) % ZAPI_WIDGETS;
		if (zapi_widgets[k].used && zapi_widgets[k].slot == slot) break;
	}
	s->focus = (int8_t)k;
	if (old >= 0 && old != k) zapi_widget_draw(old);
	zapi_widget_draw(k);
}

bool zapi_win_owns(int id) { return zapi_slot_of(id) >= 0; }

int zapi_win_event(z_msg_t *msg, char *expr, int cap, int *conn) {

	int slot, k;
	zapi_win_slot_t *s;
	uint32_t v = msg->obj.val.uint32;

	if (msg->obj.type != Z_UINT32) return 0;

	switch (msg->subject) {

	case Z_WM_REDRAW:
		slot = zapi_slot_of((int)Z_WM_UNPACK_ID(v));
		if (slot < 0) return 0;
		s = &zapi_windows[slot];
		// a plain drawing window keeps what it drew, as it always has
		if (!s->handler) {
			int any = 0;
			for (k = 0; k < ZAPI_WIDGETS; k++)
				any |= zapi_widgets[k].used && zapi_widgets[k].slot == slot;
			if (!any) return 0;
		}
		z_win_apply_redraw(&s->win, v);
		z_win_clear(&s->win);
		zapi_pending_redraw = slot;
		*conn = s->conn;
		if (!s->handler) { zapi_win_event_done(); return 0; }
		snprintf(expr, (size_t)cap, "(%%win-event %ld '(redraw))", (long)s->win.id);
		return 1;

	case Z_WM_CLOSE:
		slot = zapi_slot_of((int)v);
		if (slot < 0) return 0;
		if (!zapi_windows[slot].handler) { zapi_slot_free(slot); return 0; }
		zapi_pending_close = slot;
		*conn = zapi_windows[slot].conn;
		snprintf(expr, (size_t)cap, "(%%win-event %ld '(close))", (long)v);
		return 1;

	case Z_WM_KEY: {
		// the window wm gave the keyboard is in the tag (wm.c)
		slot = zapi_slot_of((int)msg->tag);
		if (slot < 0 || !Z_WM_UNPACK_KEY_PRESSED(v)) return 0;
		s = &zapi_windows[slot];
		uint32_t key = Z_WM_UNPACK_KEY_KEYSYM(v);
		int f = s->focus;
		*conn = s->conn;
		if (key == '\t' && f >= 0) { zapi_focus_next(slot); return 0; }
		if (f >= 0 && zapi_widgets[f].field >= 0) {
			if (key == '\r') {
				snprintf(expr, (size_t)cap, "(%%win-event %ld '(enter %d))",
					(long)s->win.id, zapi_widgets[f].num);
				return 1;
			}
			if (zapi_field_key(&zapi_fields[zapi_widgets[f].field], key)) {
				zapi_widget_draw(f);
				return 0;
			}
		} else if (f >= 0 && (key == '\r' || key == ' ')) {
			snprintf(expr, (size_t)cap, "(%%win-event %ld '(button %d))",
				(long)s->win.id, zapi_widgets[f].num);
			return 1;
		}
		if (!s->handler) return 0;
		const char *name = zapi_key_name(key);
		if (name)
			snprintf(expr, (size_t)cap, "(%%win-event %ld '(key %s))", (long)s->win.id, name);
		else if (key >= Z_KEY_F1 && key <= Z_KEY_F12)
			snprintf(expr, (size_t)cap, "(%%win-event %ld '(key f%d))",
				(long)s->win.id, (int)(key - Z_KEY_F1 + 1));
		else if (key >= ' ' && key < Z_KEY_NAMED_BASE)
			snprintf(expr, (size_t)cap, "(%%win-event %ld (list 'key (integer->char %lu)))",
				(long)s->win.id, (unsigned long)key);
		else
			return 0;
		return 1;
	}

	case Z_WM_MOUSE: {
		slot = zapi_slot_of((int)msg->tag);
		if (slot < 0) return 0;
		s = &zapi_windows[slot];
		uint8_t b = (uint8_t)Z_WM_UNPACK_MOUSE_BUTTONS(v), was = s->buttons;
		int cx, cy;
		s->buttons = b;
		*conn = s->conn;
		z_win_mouse_content_xy(&s->win, v, &cx, &cy);
		if (b && !was) {
			// pressed: on a widget, or a click for the app
			for (k = 0; k < ZAPI_WIDGETS; k++) {
				zapi_widget_t *w = &zapi_widgets[k];
				if (!w->used || w->slot != slot || cx < w->x || cy < w->y ||
				    cx >= w->x + w->w || cy >= w->y + w->h) continue;
				int old = s->focus;
				s->focus = (int8_t)k;
				if (old >= 0 && old != k) zapi_widget_draw(old);
				if (w->field >= 0) {
					// the caret to the column clicked
					zapi_field_t *fd = &zapi_fields[w->field];
					int col = fd->scroll + (cx - w->x - 3 + z_font_6x12.w / 2) / z_font_6x12.w;
					fd->cur = (uint8_t)(col < 0 ? 0 : col > fd->len ? fd->len : col);
				} else
					s->pressed = (int8_t)k;
				zapi_widget_draw(k);
				return 0;
			}
			if (!s->handler) return 0;
			snprintf(expr, (size_t)cap, "(%%win-event %ld '(click %d %d))",
				(long)s->win.id, cx, cy);
			return 1;
		}
		if (!b && was && s->pressed >= 0) {
			// released: a button press counts if it ends on the button
			zapi_widget_t *w = &zapi_widgets[s->pressed];
			bool on = cx >= w->x && cy >= w->y && cx < w->x + w->w && cy < w->y + w->h;
			int num = w->num;
			k = s->pressed;
			s->pressed = -1;
			zapi_widget_draw(k);
			if (!on) return 0;
			snprintf(expr, (size_t)cap, "(%%win-event %ld '(button %d))", (long)s->win.id, num);
			return 1;
		}
		return 0;
	}

	default:
		return 0;

	}

}

void zapi_win_event_done(void) {
	if (zapi_pending_redraw >= 0) {
		int slot = zapi_pending_redraw;
		zapi_pending_redraw = -1;
		if (zapi_windows[slot].used) {
			zapi_widgets_draw(slot);
			z_win_redraw_done(&zapi_windows[slot].win);
		}
	}
	if (zapi_pending_close >= 0) {
		int slot = zapi_pending_close;
		zapi_pending_close = -1;
		if (zapi_windows[slot].used) zapi_slot_free(slot);
	}
}

//: (win-create)
//: (win-create "title")
//: (win-create "title" width height)
//: (win-create "title" width height x y)
//:   Opens a window and returns its number, or #f if it cannot. Without
//:   x y the window manager places it. The drawing area is 4 pixels
//:   narrower and 15 shorter than the size given.
//:   > (define w (win-create "Drawing" 200 120))
//
// (win-create) or (win-create "title") or (win-create "title" w h) or
// (win-create "title" w h x y) -- title/w/h/x/y all optional, but
// positional (can't skip w/h to give just x/y) -- x/y (both or
// neither) place the window at that exact screen position instead of
// letting the wm auto-cascade it (z_win_create_ex(), zwin.c/.h) --
// see docs/scheme_api.md's own "window placement" note for why this
// exists and why it's safe with no dependency on the wm's redraw-ack
// protocol at all (creation is exempt from it). Returns the new
// window's id (a plain number) or #f (window-table full, or the wm
// refused/didn't reply).
static ms_val *zapi_win_create(ms_val *args) {

	const char *title = "";
	uint32_t w = 0, h = 0;
	int32_t x = -1, y = -1;

	if (!ms_is_nil(args)) {
		title = zapi_arg_str(ms_car(args), "win-create");
		args = ms_cdr(args);
	}
	if (!ms_is_nil(args)) {
		w = (uint32_t)zapi_arg_int(ms_car(args), "win-create");
		args = ms_cdr(args);
	}
	if (!ms_is_nil(args)) {
		h = (uint32_t)zapi_arg_int(ms_car(args), "win-create");
		args = ms_cdr(args);
	}
	if (!ms_is_nil(args)) {
		x = zapi_arg_int(ms_car(args), "win-create");
		args = ms_cdr(args);
	}
	if (!ms_is_nil(args)) {
		y = zapi_arg_int(ms_car(args), "win-create");
	}

	int slot = -1;
	for (int i = 0; i < ZAPI_WIN_MAX; i++) {
		if (!zapi_windows[i].used) { slot = i; break; }
	}
	if (slot < 0) return ms_mk_bool(false);

	z_win_t win;
	// Z_WIN_FLAG_CLOSE_ICON only -- NOT Z_WIN_FLAG_CLOSE_KILLS_OWNER.
	// A single repl process can own several of these at once (that's
	// the entire point of zapi_windows[] being a table, not a single
	// slot), so clicking one window's close icon must not take repl
	// itself, or any of its OTHER windows, down with it -- see
	// Z_WIN_FLAG_CLOSE_KILLS_OWNER's own comment in zwm.h. wm instead
	// sends Z_WM_CLOSE for just this window id, handled in repl.c's
	// main loop by zapi_win_close() below (destroys this one table
	// entry, same bookkeeping as an explicit (win-destroy id) call).
	z_rv rv = z_win_create_flags(&win, title, w, h, x, y, Z_WIN_FLAG_CLOSE_ICON);
	if (rv != Z_OK) return ms_mk_bool(false);

	memset(&zapi_windows[slot], 0, sizeof(zapi_windows[slot]));
	zapi_windows[slot].used = true;
	zapi_windows[slot].win = win;
	zapi_windows[slot].conn = (int8_t)repl_cur_conn;
	zapi_windows[slot].focus = -1;
	zapi_windows[slot].pressed = -1;

	return ms_mk_num(win.id);

}

// destroys the Scheme-owned window with this wm window id, if this
// process still has one open under it -- same bookkeeping
// zapi_win_destroy() (the Scheme-facing (win-destroy id), just above
// it in the source) does, just callable directly from C. Added for
// repl.c's Z_WM_CLOSE handling (zwm.h) -- the titlebar close icon on
// a Scheme-created window (zapi_win_create() above) was clicked, and
// wm is leaving the decision of what that means up to repl, per
// Z_WM_CLOSE's own contract; "destroy the window Scheme itself was
// tracking under this id" is the obvious, minimal thing to do with
// that notification without inventing a second, Scheme-visible event
// system just for this. A window id repl doesn't currently own
// (already destroyed some other way, or was never one of repl's --
// shouldn't happen in practice, but Z_WM_CLOSE carries no ownership
// guarantee of its own) is silently ignored, same as
// zapi_win_destroy()'s own "not found" case.
void zapi_win_close(int id) {

	int slot = zapi_slot_of(id);
	if (slot >= 0) zapi_slot_free(slot);

}

// Applies a compositor message that is addressed to one of this
// process's Scheme-created windows. Returns true if one of them took
// it, false if it belongs to something else and the caller should go
// on looking.
//
// Every other windowed app handles Z_WM_SET_CLIP by calling
// z_win_apply_clip() on the one window it owns. repl cannot: a single
// repl process can have several windows open at once (that is what
// zapi_windows[] is a table for), and a region carries the id of the
// window it belongs to (Z_WM_CLIP_WINDOW, zwm.h), so
// z_win_apply_clip() returns false -- without acking -- for a region
// that is not this window's. Offering the message to every open slot
// in turn is what routes it, and what makes sure wm gets exactly one
// ack for it.
//
// Not applying the region at all is not the cosmetic omission it used
// to be. A window is born invisible (z_win_create_flags() loads the
// empty rectangle, zwin.c), so a window that never gets its region
// applied draws nothing at all, forever -- (win-create ...) followed
// by (win-line ...) put not one pixel on the glass.
bool zapi_win_msg(z_msg_t *msg) {

	if (!msg) return false;

	switch (msg->subject) {

	case Z_WM_SET_CLIP:
		for (int i = 0; i < ZAPI_WIN_MAX; i++) {
			if (!zapi_windows[i].used) continue;
			if (z_win_apply_clip(&zapi_windows[i].win, &msg->obj))
				return true;
		}
		return false;

	case Z_WM_WINDOW_MOVED: {
		// Unlike a region, this payload has no "not mine" answer to
		// give: z_win_parse_rect() writes the id it finds straight
		// into the window handed to it, so calling it on the wrong
		// one would rename that window rather than be refused. The
		// id is read out of the map first and the window looked up
		// by it.
		z_obj_t *id = z_map_find(&msg->obj, "id");
		if (!id || id->type != Z_INT32) return false;
		z_win_t *win = zapi_find_window(id->val.int32);
		if (!win) return false;
		return z_win_parse_rect(win, &msg->obj);
	}

	default:
		return false;

	}

}

//: (win-destroy w)
//:   Closes window w. #t, or #f if there is no such window.
//:   > (win-destroy w)  =>  #t
//
// (win-destroy id) -- #t/#f.
static ms_val *zapi_win_destroy(ms_val *args) {

	int id = zapi_arg_int(ms_car(args), "win-destroy");

	for (int i = 0; i < ZAPI_WIN_MAX; i++) {
		if (zapi_windows[i].used && zapi_windows[i].win.id == id) {
			zapi_slot_free(i);
			return ms_mk_bool(true);
		}
	}

	return ms_mk_bool(false);

}

//: (win-clear w)
//:   Blanks window w's drawing area. #t.
//:   > (win-clear w)  =>  #t
//
// (win-clear id) -- #t, or raises an error for an id this process
// didn't create (see zapi_win_or_panic()'s own comment).
static ms_val *zapi_win_clear(ms_val *args) {
	z_win_t *win = zapi_win_or_panic(zapi_arg_int(ms_car(args), "win-clear"), "win-clear");
	z_win_clear(win);
	return ms_mk_bool(true);
}

//: (line w x0 y0 x1 y1 colour)
//:   A line in window w, in window coordinates (0 0 is the top left of
//:   the drawing area). Colour 1 is the foreground (white, amber, green,
//:   or black on paper: see video-mode), 0 the background. #t.
//:   > (line w 0 0 195 104 1)  =>  #t
//
// (line id x0 y0 x1 y1 color) -- hardware-accelerated
// (z_fb_hw_line(), the GPU line rasterizer). Coordinates are WINDOW-
// relative -- (0,0) is this window's own content top-left (see
// zapi_win_rect()'s own comment). #t, or raises an error for an id
// this process didn't create (zapi_win_or_panic()'s own comment).
static ms_val *zapi_line(ms_val *args) {

	int id = zapi_arg_int(ms_car(args), "line"); args = ms_cdr(args);
	int x0 = zapi_arg_int(ms_car(args), "line"); args = ms_cdr(args);
	int y0 = zapi_arg_int(ms_car(args), "line"); args = ms_cdr(args);
	int x1 = zapi_arg_int(ms_car(args), "line"); args = ms_cdr(args);
	int y1 = zapi_arg_int(ms_car(args), "line"); args = ms_cdr(args);
	int color = zapi_arg_int(ms_car(args), "line");

	z_win_t *win = zapi_win_or_panic(id, "line");

	z_clip_t clip;
	zapi_win_rect(win, &clip);
	z_win_select(win);

	z_fb_hw_line(clip.x0 + x0, clip.y0 + y0, clip.x0 + x1, clip.y0 + y1, color, &clip);
	return ms_mk_bool(true);

}

//: (box w x0 y0 x1 y1 colour)
//:   A filled rectangle in window w, corners included. #t.
//:   > (box w 20 20 60 50 1)  =>  #t
//
// (box id x0 y0 x1 y1 color) -- hardware-accelerated filled box
// (z_fb_hw_box()). Window-relative coordinates, same as `line` above.
// #t, or raises an error (zapi_win_or_panic()'s own comment).
static ms_val *zapi_box(ms_val *args) {

	int id = zapi_arg_int(ms_car(args), "box"); args = ms_cdr(args);
	int x0 = zapi_arg_int(ms_car(args), "box"); args = ms_cdr(args);
	int y0 = zapi_arg_int(ms_car(args), "box"); args = ms_cdr(args);
	int x1 = zapi_arg_int(ms_car(args), "box"); args = ms_cdr(args);
	int y1 = zapi_arg_int(ms_car(args), "box"); args = ms_cdr(args);
	int color = zapi_arg_int(ms_car(args), "box");

	z_win_t *win = zapi_win_or_panic(id, "box");

	z_clip_t clip;
	zapi_win_rect(win, &clip);
	z_win_select(win);

	z_fb_hw_box(clip.x0 + x0, clip.y0 + y0, clip.x0 + x1, clip.y0 + y1, color, &clip);
	return ms_mk_bool(true);

}

//: (text w x y "text" colour)
//:   Text in window w in the 6x12 font, x y its top left. #t.
//:   > (text w 70 30 "Hello" 1)  =>  #t
//
// (text id x y "s" color) -- z_font_6x12 (dense/compact, a reasonable
// default for arbitrary program output; nothing yet exposes a way to
// pick a different one -- z_font_8x16/_5x7/_5x8 all exist, zfont.h,
// if a future revision wants a size argument). Window-relative
// coordinates, same as `line`/`box` above. #t, or raises an error
// (zapi_win_or_panic()'s own comment).
static ms_val *zapi_text(ms_val *args) {

	int id = zapi_arg_int(ms_car(args), "text"); args = ms_cdr(args);
	int x = zapi_arg_int(ms_car(args), "text"); args = ms_cdr(args);
	int y = zapi_arg_int(ms_car(args), "text"); args = ms_cdr(args);
	const char *s = zapi_arg_str(ms_car(args), "text"); args = ms_cdr(args);
	int color = zapi_arg_int(ms_car(args), "text");

	z_win_t *win = zapi_win_or_panic(id, "text");

	z_clip_t clip;
	zapi_win_rect(win, &clip);
	z_win_select(win);

	z_fb_draw_text(clip.x0 + x, clip.y0 + y, s, color, &z_font_6x12, &clip);
	return ms_mk_bool(true);

}

// -- Messaging --

//@ Processes and messages
//: (getpid)
//:   This process's pid (repl's own).
//:   > (getpid)  =>  9
//
// (getpid) -- this process's own pid.
static ms_val *zapi_getpid(ms_val *args) {
	(void)args;
	return ms_mk_num(z_getpid());
}

//: (pid-lookup "name")
//:   The pid registered under a name, such as "wm0" or "net0", or #f.
//:   > (pid-lookup "wm0")  =>  3
//
// (pid-lookup "name") -- resolves a registered name ("wm0", "net0",
// ...) to a pid, or #f.
static ms_val *zapi_pid_lookup(ms_val *args) {
	const char *name = zapi_arg_str(ms_car(args), "pid-lookup");
	uint32_t pid;
	if (!z_pid_lookup(name, &pid)) return ms_mk_bool(false);
	return ms_mk_num(pid);
}

//: (msg-send pid subject tag "text")
//:   Sends a string message to a process, without waiting. #t, or #f if
//:   it could not be sent.
//:   > (msg-send (pid-lookup "myapp") 100 1 "hello")  =>  #t
//
// (msg-send pid subject tag "data") -- fire-and-forget Z_STR message.
// #t/#f. Deliberately Z_STR-only for v1 (matches Z_REPL_EVAL's own
// Z_STR-first convention, sw/common/zrepl.h) -- richer payloads
// (Z_MAP/Z_BLOB) are a natural follow-up once something actually
// needs one, not built speculatively ahead of a real caller.
static ms_val *zapi_msg_send(ms_val *args) {

	int pid = zapi_arg_int(ms_car(args), "msg-send"); args = ms_cdr(args);
	int subject = zapi_arg_int(ms_car(args), "msg-send"); args = ms_cdr(args);
	int tag = zapi_arg_int(ms_car(args), "msg-send"); args = ms_cdr(args);
	const char *data = zapi_arg_str(ms_car(args), "msg-send");

	z_rv rv = z_msg_new_send((uint32_t)pid, (uint32_t)subject, (uint32_t)tag,
		z_obj_str(data));

	return ms_mk_bool(rv == Z_OK);

}

// polls for a message matching (subject, tag), for up to
// `timeout_ticks` (z_uptime_ticks() units, ~732Hz) -- shared by
// `msg-wait`'s own optional-timeout case below AND `tput` (see its
// own comment for why it needs exactly this same loop). There's no
// z_msg_wait_timeout() reachable from app code (sw/os/msg.h's own
// version references the kernel's raw z_kernel_ticks global directly
// and is compiled only into kernel.elf -- not something an app can
// link against) and no sleep/yield primitive in this OS at all, so
// this is a genuine busy-wait: non-blocking z_msg_read() calls,
// checked against elapsed z_uptime_ticks(), discarding any
// non-matching message along the way -- exactly what z_msg_wait()
// itself already documents doing for the no-timeout case, just with
// a deadline added. Burns real cycles on real hardware for however
// long nothing matching arrives, though it doesn't change how long
// repl is unresponsive to its OTHER connections either way (already
// blocked for the same duration regardless of whether it's spinning
// or sleeping). Worth a real OS-level timeout primitive if this
// proves costly in practice; not built here.
static bool zapi_msg_wait_timeout(z_msg_t *msg, uint32_t subject, uint32_t tag,
	uint32_t timeout_ticks) {

	uint32_t start = z_uptime_ticks();

	while (z_uptime_ticks() - start < timeout_ticks) {
		if (z_msg_read(msg) != Z_OK) continue;
		if (msg->subject == subject && msg->tag == tag) return true;
		// not the one we're waiting for -- discard, same as
		// z_msg_wait()'s own documented behavior
	}

	return false;

}

//: (msg-wait subject tag)
//: (msg-wait subject tag timeout-ms)
//:   Waits for a message with that subject and tag and returns its text;
//:   #f on a timeout or a message that is not a string. Without a
//:   timeout it can wait for ever, and repl answers nothing meanwhile.
//:   > (msg-wait 101 1 1000)  =>  "hi"
//
// (msg-wait subject tag) or (msg-wait subject tag timeout-ms) --
// blocks for a matching reply, returns its payload as a string (or
// #f if the reply wasn't a Z_STR, or on timeout). With no timeout
// given, this can block indefinitely -- z_msg_wait()'s own contract
// exactly, same accepted-blocking-call tradeoff class this process
// already has for `te`/`tget`/`tput` (docs/editor.md,
// docs/scheme_api.md, "Writing a procedure in C": blocking). With a timeout given,
// see zapi_msg_wait_timeout()'s own comment for what that actually
// costs.
static ms_val *zapi_msg_wait(ms_val *args) {

	int subject = zapi_arg_int(ms_car(args), "msg-wait"); args = ms_cdr(args);
	int tag = zapi_arg_int(ms_car(args), "msg-wait"); args = ms_cdr(args);

	bool has_timeout = !ms_is_nil(args);
	int timeout_ms = has_timeout ? zapi_arg_int(ms_car(args), "msg-wait") : 0;

	z_msg_t msg;
	bool found;

	if (!has_timeout) {
		found = (z_msg_wait(&msg, (uint32_t)subject, (uint32_t)tag) == Z_OK);
	} else {
		// timeout_ms * 732 / 1000, a part at a time so that it stays in
		// 32 bits: the only signed 64-bit division in repl, which cost
		// it 1.2KB of libgcc (__divdi3).
		uint32_t timeout_ticks = (uint32_t)(timeout_ms / 1000 * 732 +
			timeout_ms % 1000 * 732 / 1000);
		found = zapi_msg_wait_timeout(&msg, (uint32_t)subject, (uint32_t)tag, timeout_ticks);
	}

	if (!found) return ms_mk_bool(false);
	if (msg.obj.type != Z_STR || !msg.obj.val.str) return ms_mk_bool(false);

	char *s = strdup(msg.obj.val.str);
	if (!s) return ms_mk_bool(false);

	return ms_mk_str(s);

}

// -- Networking --
//
// `tget`/`tput` are a direct port of `sh.c`'s own existing commands
// (sw/os/sh.c) -- the TFTP-over-zstream plumbing they use already
// exists and works, this just makes it reachable from Scheme. See
// docs/scheme_api.md, "Writing a procedure in C", for the
// writeup, including the accepted tradeoff both share with `te`
// (docs/editor.md): both block this whole process for the duration
// of the transfer (matching zstream.h's own "the consumer side IS
// allowed to block... a consumer with nothing else to do while it
// waits (e.g. the shell)" reasoning -- Scheme code running inside
// repl IS exactly that shell), and `tput` specifically also
// discards any unrelated message that arrives mid-transfer (its own
// producer loop reads repl's mailbox directly, same as sh.c's own
// version already does) rather than queueing it for later.

static uint32_t zapi_net_pid_cache;
static bool zapi_net_pid_resolved = false;

// Returns 0 if net isn't running. Same lookup-then-cache pattern as
// zwin.c's resolve_wm_pid(); see zdns.c's copy for why there is no
// fallback to the fixed Z_PID_NET constant any more.
//
// A failed lookup is not cached: repl may start before net has
// registered.
static uint32_t zapi_resolve_net_pid(void) {
	if (!zapi_net_pid_resolved) {
		if (!z_pid_lookup("net0", &zapi_net_pid_cache)) return 0;
		zapi_net_pid_resolved = true;
	}
	return zapi_net_pid_cache;
}

// a fresh tag per tput call, not a constant 0 -- same reasoning as
// sh.c's own next_tftp_tag(): otherwise a stale reply from a timed-
// out call could get matched to a later, unrelated one.
static uint32_t zapi_next_tftp_tag(void) {
	static uint32_t tag = 0;
	return ++tag;
}

// how long tput waits for net to open its return stream, and
// separately for net's own Z_NET_TFTP_PUT_REPLY once the transfer
// itself finishes -- same 10s sh.c's own TFTP_REPLY_TIMEOUT_TICKS
// uses (z_uptime_ticks() is ~732Hz).
#define ZAPI_TFTP_TIMEOUT_TICKS (10 * 732)

//@ Network
//: (tget "host" "remote-file")
//: (tget "host" "remote-file" "local-file")
//:   Fetches a file by TFTP (needs `net` running); returns the number of
//:   bytes written. Raises an error saying what failed.
//:   > (tget "192.168.1.10" "notes.txt" "/ram/notes.txt")  =>  1834
//
// (tget ip-or-host remote-file) or (tget ip-or-host remote-file
// local-file) -- fetches a file via TFTP (needs `run net`), returns
// the number of bytes written on success. Any failure (DNS/host
// resolution, opening the remote or local file, a transfer error)
// raises a real Scheme error describing what went wrong -- a bare
// #f here would lose exactly the information that matters most for
// a network operation (see zapi_win_or_panic()'s own comment on the
// same reasoning applied to windows).
static ms_val *zapi_tget(ms_val *args) {

	const char *ip_str = zapi_arg_str(ms_car(args), "tget"); args = ms_cdr(args);
	const char *remote = zapi_arg_str(ms_car(args), "tget"); args = ms_cdr(args);
	const char *local = remote;
	if (!ms_is_nil(args)) local = zapi_arg_str(ms_car(args), "tget");

	uint32_t ip;
	char err[64];
	if (!z_resolve_host(ip_str, &ip, err, sizeof(err)))
		ms_log(MS_PANIC, "tget: %s", err);

	z_obj_t req = z_obj_map(2);
	z_map_set(&req, "ip", z_obj_uint32(ip));
	z_map_set(&req, "filename", z_obj_str(remote));
	// note: `req` intentionally never freed -- same borrowed-payload
	// reasoning docs/messaging.md documents throughout, and sh.c's
	// own tget already relies on for this exact call.

	zstream_consumer_t cons;
	if (!zstream_open(&cons, zapi_resolve_net_pid(), req, err, sizeof(err)))
		ms_log(MS_PANIC, "tget: failed to open: %s", err);

	int handle = fs_open_write(local);
	if (handle < 0) {
		zstream_abort(&cons);
		ms_log(MS_PANIC, "tget: failed to open '%s' for writing", local);
	}

	uint32_t total = 0;

	while (1) {

		const uint8_t *data;
		uint32_t len;
		zstream_result_t r = zstream_pull(&cons, &data, &len, err, sizeof(err));

		if (r == ZSTREAM_EOF) break;

		if (r == ZSTREAM_ERROR) {
			fs_close_handle(handle);
			ms_log(MS_PANIC, "tget: %s", err);
		}

		if (fs_write_chunk(handle, data, (int)len) != (int)len) {
			fs_close_handle(handle);
			zstream_abort(&cons);
			ms_log(MS_PANIC, "tget: local write failed");
		}

		total += len;

	}

	fs_close_handle(handle);

	return ms_mk_num(total);

}

//: (tput "host" "local-file")
//: (tput "host" "local-file" "remote-file")
//:   Sends a file by TFTP (needs `net` running). #t, or an error saying
//:   what failed.
//:   > (tput "192.168.1.10" "/ram/notes.txt")  =>  #t
//
// (tput ip-or-host local-file) or (tput ip-or-host local-file
// remote-file) -- sends a file via TFTP (needs `run net`). #t on
// success; any failure raises a real Scheme error, same reasoning as
// `tget` above.
static ms_val *zapi_tput(ms_val *args) {

	const char *ip_str = zapi_arg_str(ms_car(args), "tput"); args = ms_cdr(args);
	const char *local = zapi_arg_str(ms_car(args), "tput"); args = ms_cdr(args);
	const char *remote = local;
	if (!ms_is_nil(args)) remote = zapi_arg_str(ms_car(args), "tput");

	uint32_t ip;
	char err[64];
	if (!z_resolve_host(ip_str, &ip, err, sizeof(err)))
		ms_log(MS_PANIC, "tput: %s", err);

	int size = fs_size((char *)local);
	if (size <= 0)
		ms_log(MS_PANIC, "tput: local file '%s' not found/empty", local);

	int handle = fs_open_read(local);
	if (handle < 0)
		ms_log(MS_PANIC, "tput: failed to open '%s' for reading", local);

	uint32_t tag = zapi_next_tftp_tag();
	z_obj_t req = z_obj_map(2);
	z_map_set(&req, "ip", z_obj_uint32(ip));
	z_map_set(&req, "filename", z_obj_str(remote));
	z_msg_new_send(zapi_resolve_net_pid(), Z_NET_TFTP_PUT, tag, req);
	// note: `req` intentionally never freed -- same reasoning as
	// `tget` above.

	// act as a zstream *producer* now -- net is about to open a
	// stream back to us to pull this file's bytes. We have nothing
	// else to do while this runs (this whole call already blocks
	// repl), so a simple loop reading our own mailbox directly is
	// fine here -- exactly sh.c's own tput, down to reusing the same
	// timeout duration (ZAPI_TFTP_TIMEOUT_TICKS above).
	zstream_producer_t prod;
	bool have_stream = false;
	bool producer_ok = true;
	uint8_t chunk[ZSTREAM_CHUNK_SIZE_DEFAULT];
	uint32_t start = z_uptime_ticks();

	while (z_uptime_ticks() - start < ZAPI_TFTP_TIMEOUT_TICKS) {

		z_msg_t msg;
		if (z_msg_read(&msg) != Z_OK) continue;

		if (!have_stream) {
			if (msg.subject != Z_STREAM_OPEN) continue;	// discard anything else while waiting to start
			zstream_accept(&prod, msg.from, msg.tag);
			have_stream = true;
			start = z_uptime_ticks();
			continue;
		}

		if (msg.subject == Z_STREAM_ABORT) {
			producer_ok = false;
			break;
		}

		if (msg.subject != Z_STREAM_PULL) continue;

		if (zstream_producer_handle(&prod, &msg) != ZSTREAM_EVENT_PULL)
			continue;	// stale/retry pull, already handled internally

		int n = fs_read_chunk(handle, chunk, sizeof(chunk));

		if (n < 0) {
			zstream_send_error(&prod, "local read failed");
			producer_ok = false;
			break;
		}

		if (n == 0) {
			zstream_send_eof(&prod);
			break;	// our part is done -- net finishes talking to the server on its own
		}

		zstream_send_chunk(&prod, chunk, (uint32_t)n);
		start = z_uptime_ticks();

	}

	fs_close_handle(handle);

	if (!have_stream)
		ms_log(MS_PANIC, "tput: no reply from net after 10s -- is it running? (`run net`)");

	if (!producer_ok)
		ms_log(MS_PANIC, "tput: failed sending local data");

	z_msg_t reply;
	if (!zapi_msg_wait_timeout(&reply, Z_NET_TFTP_PUT_REPLY, tag, ZAPI_TFTP_TIMEOUT_TICKS))
		ms_log(MS_PANIC, "tput: no reply from net after 10s -- is it running? (`run net`)");

	z_obj_t *ok = z_map_find(&reply.obj, "ok");
	if (ok && ok->val.uint32) return ms_mk_bool(true);

	z_obj_t *e = z_map_find(&reply.obj, "error");
	ms_log(MS_PANIC, "tput: failed: %s",
		(e && e->type == Z_STR && e->val.str) ? e->val.str : "unknown error");

	return ms_mk_bool(false);	// unreachable -- ms_log(MS_PANIC, ...) never returns

}

// -- returning structured (nested) values to Scheme --
//
// ms.c's embedder API (ms_api.h) hands out the scalar constructors
// (ms_mk_num/_str/_bool/_nil) plus exactly one composite,
// ms_mk_str_list() -- and its own comment is explicit that this is
// deliberate: building anything bigger than one cell from OUTSIDE ms.c
// means getting GC protection right by hand across several
// allocations, which is precisely what it doesn't want every embedder
// re-deriving. There is no exposed `cons`, so there is no way to build
// a list of lists with what's there.
//
// Rather than patch ms.c to expose PUSH/POP (or a builder API) purely
// so `ps` and `free` can return tables, these two build their result
// as Scheme SOURCE TEXT and hand it to ms_read() -- which is already
// public, already used by repl.c's own eval path, and returns exactly
// the parsed structure we want. ms_read() does all its own GC
// protection internally, so this is safe by construction rather than
// by careful hand-auditing.
//
// The tradeoffs, honestly: it costs a snprintf() pass and a parse over
// a small buffer, and it's only safe for data we ourselves format
// (every value below is a number or a fixed label -- no user-supplied
// string is ever interpolated, so nothing can inject syntax). For the
// sizes involved -- at most Z_PROCS_MAX rows of six numbers -- that is
// far cheaper in CODE SIZE than the alternative, which matters here:
// see docs/scheme_api.md's own note on this app's memory budget. If a
// future API needs to return large or user-derived nested data, this
// is the wrong tool and a real builder in ms.c is the right one.
static ms_val *zapi_read_form(const char *src) {
	const char *p = src;
	ms_val *v = ms_read(&p);
	// a parse failure here would mean this file formatted its own
	// buffer wrong (or overflowed it) -- an empty list is a safer
	// answer than NULL, which callers of a builtin never expect.
	return v ? v : ms_nil_val();
}

// -- Processes --

// how many process rows one (ps) call can report. Matches the kernel's
// own Z_PROCS_MAX (sw/os/kernel.h) -- redefined here rather than
// included, because kernel.h is KERNEL-side code (it pulls in the
// process table, the syscall handler declarations, and fs.h's
// kernel-native prototypes, which collide with the app-facing ones in
// zfsapp.h -- see zeitlos.h's own note on exactly that collision).
// If the kernel's table ever grows past this, the two must be updated
// together -- but so must every already-flashed binary, since the
// syscall's own arg struct is shared, so this is not a case where one
// side can drift silently.
#define ZAPI_PS_MAX 32		// was 16, below the kernel's 32: rows past it went unreported

//@ Processes and messages
//: (ps)
//:   The process table, one list per process: (pid base size pc sp
//:   flags).
//:   > (map car (ps))  =>  (1 2 3 4 5 9)
//
// (ps) -- a snapshot of the process table as a list of lists, one row
// per live process:
//
//   ((pid base size pc sp flags) ...)
//
// Same information sh.c's own `ps` prints (k_proc_dump(), which stays
// exactly as it is) -- but as data, so it can be filtered, sorted, or
// fed to (kill ...). Values are plain numbers, decimal rather than the
// hex the console dump uses: hex is right for reading addresses by
// eye, numbers are right for a caller doing arithmetic, and a caller
// that wants hex can format it.
//
// The pid is the process TABLE INDEX, which is what (kill ...),
// k_proc_base() and k_proc_kill() all take -- so a pid from here can
// go straight back into (kill ...) with no translation.
static ms_val *zapi_ps(ms_val *args) {

	(void)args;

	// From the heap for the call, not static: 4 KB of .bss is 4 KB of
	// repl's RAM budget all the time, for a procedure run now and then
	// (docs/flash_apps.md, "Budgets").
	z_proc_info_t *procs = malloc(sizeof(z_proc_info_t) * ZAPI_PS_MAX);
	char *buf = malloc(ZAPI_PS_MAX * 72 + 8);
	const size_t bufsz = ZAPI_PS_MAX * 72 + 8;
	if (!procs || !buf) { free(procs); free(buf); return ms_mk_bool(false); }
	uint32_t truncated = 0;
	uint32_t n = z_proc_list(procs, ZAPI_PS_MAX, &truncated);
	// `truncated` is deliberately not surfaced to Scheme: it can only
	// be set if the kernel's own table outgrew ZAPI_PS_MAX, which the
	// comment on that constant explains is a rebuild-both situation,
	// not a runtime condition a script could usefully handle.
	(void)truncated;

	// worst case: Z_PROCS_MAX rows of six 10-digit numbers plus
	// separators. Sized generously and bounds-checked below anyway.
	uint32_t o = 0;

	buf[o++] = '(';

	for (uint32_t i = 0; i < n && o < bufsz - 80; i++) {
		o += (uint32_t)snprintf(buf + o, bufsz - o,
			"(%lu %lu %lu %lu %lu %lu)",
			(unsigned long)procs[i].pid, (unsigned long)procs[i].base,
			(unsigned long)procs[i].size, (unsigned long)procs[i].pc,
			(unsigned long)procs[i].sp, (unsigned long)procs[i].flags);
	}

	buf[o++] = ')';
	buf[o] = 0;

	ms_val *r = zapi_read_form(buf);
	free(procs);
	free(buf);
	return r;

}

//: (run "name")
//: (run "name" "argument")
//:   Starts an app by its bare name, found as the kernel finds it (see
//:   layout.md), with an argument for it if one is given -- a file to
//:   open, as `files` would. "name argument" in one string is the same.
//:   Returns the new pid, or #f if it could not start.
//:   > (run "text")  =>  10
//
// (run "name") -- starts a process from a file on the filesystem (bare
// name, no path or extension: "net", not "/NET.BIN"), exactly as sh.c's
// own `run` and wm's dock do. Returns the new pid, or #f if it
// couldn't start (file missing/empty, no free process slot, or not
// enough memory in the pool -- (free) below is the thing to check
// next if this returns #f unexpectedly).
//
// #f rather than a raised error, deliberately: unlike the networking
// procedures below (where losing the specific reason costs the caller
// real diagnostic information), "it didn't start" is a single, plainly
// visible outcome that a script may well want to branch on -- the same
// distinction file-size/read-file already draw against the window
// procedures.
static ms_val *zapi_run(ms_val *args) {
	const char *name = zapi_arg_str(ms_car(args), "run");
	char app[64];
	const char *arg = NULL;
	uint32_t pid;
	int i = 0;
	// "view /media/x.jpg": the app, and its argument
	while (name[i] && name[i] != ' ' && i < (int)sizeof(app) - 1) { app[i] = name[i]; i++; }
	app[i] = 0;
	if (name[i] == ' ') { arg = name + i; while (*arg == ' ') arg++; }
	if (!ms_is_nil(ms_cdr(args))) arg = zapi_arg_str(ms_car(ms_cdr(args)), "run");
	if (arg && *arg) z_launch_arg_set(arg);
	pid = z_proc_run(app);
	if (!pid) return ms_mk_bool(false);
	return ms_mk_num(pid);
}

//: (kill pid)
//:   Ends a process, any process, with no question asked. #t or #f.
//:   > (kill 10)  =>  #t
//
// (kill pid) -- #t/#f. No ownership check anywhere in this path: any
// process can kill any other, the same trust model the rest of this
// kernel has (see z_proc_kill()'s own comment, zeitlos.h).
//
// Killing repl's own pid works and is exactly as final as it sounds --
// there's no confirmation step here, and (getpid) is right there if a
// script wants to check first.
static ms_val *zapi_kill(ms_val *args) {
	int pid = zapi_arg_int(ms_car(args), "kill");
	if (pid <= 0) return ms_mk_bool(false);
	return ms_mk_bool(z_proc_kill((uint32_t)pid) == Z_OK);
}

//@ Time and memory
//: (uptime)
//:   Timer ticks since boot (about 732 a second; wraps after 68 days).
//:   > (/ (uptime) 732)  =>  1520.4
//
// (uptime) -- ticks since boot, as a number.
//
// This replaces the old BUILTIN `uptime` command, which printed a
// fixed string and gave a caller nothing to compute with. Ticks rather
// than seconds because ticks are what the hardware actually counts
// (the KTIMER IRQ, ~732Hz -- see z_uptime_ticks(), zeitlos.c); dividing
// to seconds in Scheme is one obvious expression, while recovering
// ticks from a pre-rounded seconds value isn't possible at all. The
// counter is 32-bit and wraps after roughly 68 days of uptime.
static ms_val *zapi_uptime(ms_val *args) {
	(void)args;
	return ms_mk_num(z_uptime_ticks());
}

//: (delay-ms n)
//:   Waits at least n milliseconds, then returns #t. repl answers
//:   nothing else while it waits.
//:   > (delay-ms 500)  =>  #t
//
// (delay-ms n) -- busy-waits at least n milliseconds, then returns #t.
//
// BLOCKS THIS ENTIRE PROCESS, which on `repl` means every other
// connected `term` window stops being serviced for the duration, not
// just the one that ran this -- repl's single main loop drains one
// shared mailbox (see repl.c). There is no sleep/yield primitive in
// this OS at all, so this genuinely burns cycles rather than giving
// them up; delay_ms() (zeitlos.c) is a spin on z_uptime_ticks(). Fine
// for pacing a short animation or a retry loop, actively antisocial
// for anything long.
static ms_val *zapi_delay_ms(ms_val *args) {
	int ms = zapi_arg_int(ms_car(args), "delay-ms");
	if (ms > 0) delay_ms((uint32_t)ms);
	return ms_mk_bool(true);
}

// -- Memory --

//: (free)
//:   Memory figures as an association list, in bytes: "scheme-cells-used",
//:   "scheme-cells-total" (cells, not bytes), "scheme-bytes", "c-heap",
//:   "static", "mem-total", "mem-used", "mem-free", "mem-largest-free",
//:   and block counts.
//:   > (cadr (assoc "mem-free" (free)))  =>  412160
//
// (free) -- an association list of memory figures, all in BYTES except
// the two cell counts:
//
//   (("scheme-cells-used" N) ("scheme-cells-total" N)
//    ("scheme-bytes" N) ("c-heap" N) ("static" N)
//    ("mem-total" N) ("mem-used" N) ("mem-free" N)
//    ("mem-largest-free" N) ("mem-used-blocks" N)
//    ("mem-free-blocks" N) ("mem-blocks-used" N) ("mem-blocks-max" N))
//
// so (cadr (assoc "mem-free" (free))) gets one figure out.
//
// TWO DIFFERENT THINGS are reported here and conflating them is the
// easy mistake this layout exists to prevent:
//
//   - the "scheme-"/"c-heap"/"static" figures describe THIS PROCESS's
//     own footprint inside the block it was already given -- the same
//     numbers the old builtin `free` command showed.
//   - the "mem-" figures describe the KERNEL POOL (k_mem_alloc(),
//     sw/os/mem.c): the memory whole processes get carved out of, and
//     what sh.c's own `free` shows. This is what determines whether
//     the next (run ...) succeeds.
//
// A process can be comfortable while the pool is nearly exhausted, and
// vice versa; neither number predicts the other.
//
// If Scheme failed to initialize at boot the three "scheme-" figures
// are reported as 0 rather than omitted, so the shape of the returned
// list never varies and a caller's (assoc ...) can't suddenly fail.
static ms_val *zapi_free(ms_val *args) {

	(void)args;

	// _end/_start and sbrk(0): the same linker-provided symbols and
	// the same "just tell me where the break is" idiom the old builtin
	// used -- see docs/app_runtime.md. _end is the top of this
	// process's static footprint, _start its fixed base (0x80000000,
	// riscv-app.ld); the gap between sbrk(0) and _end is everything
	// malloc()'d since boot, which for repl is dominated by ms's own
	// T_STR/T_VECTOR payloads.
	extern char _end, _start;
	uint32_t static_footprint = (uint32_t)&_end - (uint32_t)&_start;
	uint32_t heap_grown = (uint32_t)sbrk(0) - (uint32_t)&_end;

	// No "is Scheme ready?" check here, unlike the old builtin `free`
	// command this replaces: that ran from repl.c's dispatcher, which
	// is reachable whether or not Scheme came up. This is a Scheme
	// PROCEDURE -- if it's executing at all, the interpreter it would
	// be reporting on is demonstrably working.
	long used = ms_heap_used();
	long total = MS_HEAP_SIZE;
	uint32_t cell_bytes = (uint32_t)ms_cell_size();

	z_mem_stats_args_t m;
	memset(&m, 0, sizeof(m));
	z_mem_stats(&m);	// all-zero figures on failure -- see above on
						// why the list's shape stays fixed regardless

	char buf[640];
	snprintf(buf, sizeof(buf),
		"((\"scheme-cells-used\" %ld) (\"scheme-cells-total\" %ld)"
		" (\"scheme-bytes\" %lu) (\"c-heap\" %lu) (\"static\" %lu)"
		" (\"mem-total\" %lu) (\"mem-used\" %lu) (\"mem-free\" %lu)"
		" (\"mem-largest-free\" %lu) (\"mem-used-blocks\" %lu)"
		" (\"mem-free-blocks\" %lu) (\"mem-blocks-used\" %lu)"
		" (\"mem-blocks-max\" %lu))",
		used, total,
		(unsigned long)((uint32_t)used * cell_bytes),
		(unsigned long)heap_grown, (unsigned long)static_footprint,
		(unsigned long)m.total, (unsigned long)m.used,
		(unsigned long)m.free, (unsigned long)m.largest_free,
		(unsigned long)m.used_blocks, (unsigned long)m.free_blocks,
		(unsigned long)m.blocks_used, (unsigned long)m.blocks_max);

	return zapi_read_form(buf);

}

// -- Files (continued) --

//@ Files
//: (mkdir "path")
//:   Makes a directory. #t or #f.
//:   > (mkdir "/ram/notes")  =>  #t
//
// (mkdir "path") -- #t/#f. (touch-file "path") -- creates an empty
// file, #t/#f.
//
// `touch-file`, not `touch`: R4RS has no `touch`, but "touch" is a
// tempting name for a caller to bind themselves, and more importantly
// the bare-word command syntax (docs/scheme_api.md, "How a line reaches Scheme") means ANY bound
// callable becomes a typeable command -- so a short, generic name here
// is a name taken away from the user's own global environment for
// good. The `-file` suffix also matches the existing read-file/
// write-file/delete-file family, which is what a reader will expect
// this to sit alongside.
static ms_val *zapi_mkdir(ms_val *args) {
	const char *path = zapi_arg_str(ms_car(args), "mkdir");
	return ms_mk_bool(fs_mkdir(path) != 0);
}

//: (touch-file "file")
//:   Makes an empty file. #t or #f.
//:   > (touch-file "/ram/notes/todo.txt")  =>  #t
static ms_val *zapi_touch_file(ms_val *args) {
	const char *path = zapi_arg_str(ms_car(args), "touch-file");
	return ms_mk_bool(fs_touch(path) != 0);
}

//: (load "file")
//:   Reads a file of Scheme and evaluates every expression in it. #t, or
//:   #f if the file is missing, empty or cannot be read.
//:   > (load "/data/repl/examples/todo.scm")  =>  #t
//
// (load "file.l") -- reads a file and evaluates EVERY form in it
// against the shared global environment, returning #t (or #f if the
// file couldn't be read).
//
// Note this is genuinely more than the (eval (read (read-file ...)))
// it replaces: that evaluates the FIRST form only and silently ignores
// the rest of the file, which is almost never what someone loading a
// script wants.
//
// Implemented with ms_load_string() (already public, see ms_api.h),
// NOT by enabling upstream ms.c's own `load`/`file->str`: those live
// inside `#ifndef LIX` and go through fopen()/fread(), which is why
// sw/common/ms_platform/fs.h is a deliberately empty stub in this
// build -- there is no stdio file layer here to enable. Routing them
// through Zeitlos's fs_* calls instead would mean putting
// Zeitlos-specific I/O inside ms.c, which is exactly the kind of
// change that makes a submodule harder to upstream rather than
// easier. So: no ms.c patch needed for this at all.
//
// A parse or evaluation error inside the loaded file raises a normal
// Scheme panic, caught by repl.c's existing recovery -- with whatever
// forms already ran having already taken effect. There is no
// transactional "load it all or none of it" behavior, same as any
// other Scheme's `load`.
static ms_val *zapi_load(ms_val *args) {

	const char *name = zapi_arg_str(ms_car(args), "load");

	int sz = fs_size((char *)name);
	if (sz <= 0) return ms_mk_bool(false);

	char *raw = fs_mallocfile((char *)name);
	if (!raw) return ms_mk_bool(false);

	// fs_mallocfile() returns exactly `sz` raw bytes and does NOT
	// NUL-terminate -- same contract read-file above documents, and
	// ms_load_string() needs a real C string.
	char *s = malloc((size_t)sz + 1);
	if (!s) { free(raw); return ms_mk_bool(false); }
	memcpy(s, raw, (size_t)sz);
	s[sz] = 0;
	free(raw);

	// ms_load_string() can panic (a malformed form, an error inside
	// the file). That longjmp's back to repl.c's recovery point,
	// skipping the free() below -- a bounded, one-off leak of this
	// file's text on a failed load, accepted rather than worked around
	// with a setjmp() here: ms_api.h's own contract is explicit that
	// the protected region has to live in the frame that goes on to
	// call ms_eval(), and adding a second recovery point inside a
	// builtin would fight the one repl.c already establishes.
	ms_load_string(s, ms_global_env);
	free(s);

	return ms_mk_bool(true);

}

//@ Output
//: (print-console x)
//: (print-console)
//:   As print, but always to the serial console, not to the terminal
//:   that ran the command. For tracing. Alone, a new line. #f.
//:   > (print-console "step 2")  =>  #f
//
// (print-console x) -- prints to the SERIAL CONSOLE, deliberately, no
// matter where this process's stdout is currently pointed.
//
// The console counterpart to ordinary `print`: since repl now
// redirects stdout to the requesting `term` connection while a command
// runs (z_stdout_hook, sw/common/zeitlos.h -- see repl.c's own
// repl_stdout_hook()), `display`/`print` correctly show text to the
// person who typed the command. This one deliberately does the
// opposite, which is what you want when the console is a second window
// onto a running system: tracing what a procedure does without that
// trace scrolling through the output you're trying to read, watching a
// long-running loop while a `term` window shows only its result, or
// getting anything at all out of code that runs with no connection
// attached.
//
// Semantics match `print` (ms.c's bi_print), NOT `display` -- the name
// sets the expectation and the behavior follows it: a trailing newline
// is added, non-string values print in READABLE form (strings inside a
// list come out quoted, the way `write` does), a string argument
// prints raw, and no argument at all emits just a newline. Returns #f,
// same as bi_print. The automatic newline is also the right default
// for the debugging this exists for -- a trace line that needs an
// explicit "\n" every time is a trace line that eventually won't have
// one.
//
// Implemented by writing to stderr rather than by temporarily removing
// the hook. Both would reach the UART, but the hook dance has a real
// hazard: stdout is line-buffered, so bytes from an earlier `display`
// may still be sitting inside libc, and flushing them with the hook
// removed would misroute that earlier output to the console. stderr is
// unbuffered and _write() only ever redirects fd 1, so this needs no
// coordination with the capture buffer at all and can't reorder or
// steal anything already in flight. (That path is already proven in
// this build -- ms_log() writes its [info]/[error]/[panic] lines to
// stderr.)
//
// Consequence worth knowing: this shares the console with those
// "[panic] ..." diagnostics. That's the intent -- one debugging
// stream, in the order things actually happened.
static ms_val *zapi_print_console(ms_val *args) {

	if (ms_is_nil(args)) {
		fputs("\n", stderr);
		fflush(stderr);
		return ms_mk_bool(false);
	}

	ms_val *x = ms_car(args);

	if (ms_is_str(x)) {
		fputs(ms_str_val(x), stderr);
	} else {
		// readable = true: `print`'s own convention (bi_print calls
		// ms_print(x, true)), as opposed to display form.
		char *s = ms_to_string(x, true);
		if (s) { fputs(s, stderr); free(s); }
	}

	fputs("\n", stderr);
	fflush(stderr);

	return ms_mk_bool(false);

}

//@ Files
//: (df)
//:   Card capacity as an association list, in KB: "total-kb", "used-kb",
//:   "free-kb".
//:   > (df)  =>  (("total-kb" 7744512) ("used-kb" 20480) ("free-kb" 7724032))
//
// (df) -- filesystem capacity, as an association list, all figures in
// KILOBYTES:
//
//   (("total-kb" N) ("used-kb" N) ("free-kb" N))
//
// KB rather than bytes because these are 32-bit all the way down and a
// 32GB card's byte count overflows a uint32_t -- see z_fs_df_args_t
// (sw/common/zfs.h). A caller wanting bytes can multiply; a caller
// handed a pre-overflowed number could not have recovered it.
//
// This is the SD card. (free) above is main memory. The two are
// unrelated and the names deliberately match the shell commands
// (`df`/`free`, sw/os/sh.c) that report the same things.
//
// An absent or unmounted card reports all zeros rather than raising --
// "how much space is there" has a truthful answer of "none" in that
// state, and a script polling for a card shouldn't have to catch an
// error to find out it isn't there yet.
static ms_val *zapi_df(ms_val *args) {

	(void)args;

	uint32_t total = 0, freek = 0;
	fs_df(&total, &freek);

	char buf[160];
	snprintf(buf, sizeof(buf),
		"((\"total-kb\" %lu) (\"used-kb\" %lu) (\"free-kb\" %lu))",
		(unsigned long)total, (unsigned long)(total - freek),
		(unsigned long)freek);

	return zapi_read_form(buf);

}

// -- Time --
//
// The wall clock (rtl/rtc.v, sw/common/zrtc.h), as opposed to
// (uptime) further up, which counts ticks since boot. Both are here
// and they answer different questions: uptime is monotonic and is what
// you time things with, this has an epoch and can jump backwards the
// moment net's NTP client lands a correction. Using the wrong one is
// how you get a negative duration.
//
// Everything below is UTC. There is no timezone conversion anywhere in
// Zeitlos yet -- see sw/common/zrtc.h's own note on why that is a
// decision rather than an oversight.

// True only if the clock is both present in this bitstream and has
// actually been set. Both halves are needed and neither implies the
// other: a board can have an RTC nobody has told the time to (the
// normal state for the first few seconds after boot, and the permanent
// state with no network), and a board can have no RTC at all.
//
// z_rtc_available() rather than z_rtc_present(): the latter would HANG
// on a bitstream predating rtl/rtc.v, which is exactly the sort of
// machine somebody might type (current-time) at. See zrtc.h.
static bool zapi_clock_ok(void) {
	return z_rtc_available() && z_rtc_valid();
}

//@ Time and memory
//: (current-time)
//:   Seconds since 1970 (Unix time, UTC), or #f if the clock was never
//:   set.
//:   > (current-time)  =>  1791810000
//
// (current-time) -- seconds since the Unix epoch, UTC, as a number.
// #f if the clock is unavailable or has never been set.
//
// #f rather than a panic, deliberately, and this is the opposite call
// from the one (video-mode ...) makes for missing gateware. Setting
// the display is something the caller asked to DO, and failing it
// silently would hide a reflash they need to know about. Asking what
// time it is is a QUESTION, and "I don't know" is a real answer to it
// -- on a machine with no network that is the permanent, correct,
// entirely unexceptional answer, and blowing up a one-liner over it
// would be obnoxious. It also composes: (if (current-time) ... ).
//
// Seconds rather than the RTC's own sub-second units, unlike
// (uptime)'s ticks -- the reasoning there was that dividing to seconds
// is easy while recovering ticks isn't, and here the raw unit IS
// seconds. The 1/1024s fraction is deliberately not exposed: nothing
// in Scheme runs anywhere near that fast, and a two-element return
// would complicate every caller for the benefit of none of them.
static ms_val *zapi_current_time(ms_val *args) {
	(void)args;
	if (!zapi_clock_ok()) return ms_mk_bool(false);
	return ms_mk_num(z_rtc_seconds());
}

//: (current-date)
//: (current-date unix-time)
//:   The date and time in UTC as (year month day hour minute second
//:   weekday yearday); month 1-12, weekday 0 for Sunday. #f if the clock
//:   was never set.
//:   > (current-date 0)  =>  (1970 1 1 0 0 0 4 0)
//
// (current-date) -- the clock broken into calendar fields, UTC:
//
//   (year month day hour minute second weekday yearday)
//
// e.g. (2026 8 27 14 31 2 4 238). month is 1-12 and day 1-31 (not the
// 0-based months a C struct tm uses -- this is a value people read,
// and a 1-based month is what they expect); weekday is 0 for Sunday;
// yearday is 0-365.
//
// #f if the clock is unavailable or unset, same as (current-time) and
// for the same reason.
//
// (current-date t) -- decode an arbitrary Unix timestamp instead of
// the current one. That makes this a general calendar function rather
// than only a clock reading, which matters for the obvious things --
// formatting a file's timestamp, working out what day some computed
// second falls on -- and it needs no RTC at all, so (current-date 0)
// answers (1970 1 1 0 0 0 4 0) even on a board with no clock. The
// optional-argument shape matches (ls)/(ls path) and
// (video-mode)/(video-mode m) elsewhere in this file.
//
// A positional list rather than an association list, unlike (free) and
// (df) above. Those return a dozen unrelated figures where a name is
// the only thing telling them apart; a date is eight fields in an
// order every calendar has used for a very long time, and
// (cadr (assoc "hour" (current-date))) would be a worse way to ask for
// the hour than (list-ref (current-date) 3).
//
// Numbers rather than a preformatted string, matching (ps) and
// (uptime): a string is one str-append away from a list of numbers,
// and a list of numbers cannot be recovered from a string without
// parsing it back.
static ms_val *zapi_current_date(ms_val *args) {

	uint32_t t;

	if (!ms_is_nil(args)) {
		int n = zapi_arg_int(ms_car(args), "current-date");
		if (n < 0)
			ms_log(MS_PANIC, "current-date: timestamp is before the "
				"epoch (want 0 or more)");
		t = (uint32_t)n;
	} else {
		if (!zapi_clock_ok()) return ms_mk_bool(false);
		t = z_rtc_seconds();
	}

	z_tm_t tm;
	z_time_to_tm(t, &tm);

	char buf[80];
	snprintf(buf, sizeof(buf), "(%ld %d %d %d %d %d %d %d)",
		(long)tm.year, tm.month, tm.day, tm.hour, tm.min, tm.sec,
		tm.wday, tm.yday);

	// Source text handed to ms_read(), the same way (ps)/(free)/(df)
	// build their results -- see zapi_read_form()'s own comment. Every
	// value here is a number this file formatted itself, so there is
	// nothing a caller could inject.
	return zapi_read_form(buf);

}

// -- registration --

//@ Display
//: (screen-size)
//:   The screen's size in pixels, as (width height): what to lay a
//:   window out against, rather than 640x480 (docs/screen.md).
//:   > (screen-size)  =>  (640 480)
static ms_val *zapi_screen_size(ms_val *args) {
	(void)args;
	char buf[32];
	int w, h;
	z_screen_size(&w, &h);
	snprintf(buf, sizeof(buf), "'(%d %d)", w, h);
	return zapi_read_form(buf);
}

//: (video-mode)
//: (video-mode "mode")
//: (video-mode n)
//:   The screen's phosphor: "white", "amber", "green" or "paper" (0-3).
//:   Returns the mode in effect afterwards.
//:   > (video-mode "amber")  =>  "amber"
//
// (video-mode) -- current virtual phosphor mode as a string, one of
// "white", "amber", "green", "paper".
//
// (video-mode "amber") or (video-mode 1) -- set it, returning the mode
// actually in effect afterwards (again as a string), NOT #t. Returning
// the resulting state rather than a success flag means the common
// interactive case reads the same either way -- (video-mode) and
// (video-mode "amber") both answer "what is the screen doing now" --
// and a caller that wants to check can compare against what it asked
// for.
//
// Both a name and a number are accepted because both are natural here:
// a person types the name, and generated or looping code ((video-mode
// (modulo n 4))) wants the number. An unrecognised name or an
// out-of-range number is a panic, like every other bad argument in
// this file, rather than silently falling back to white -- a typo that
// quietly reset the display would be a confusing thing to debug.
//
// One getter/setter procedure rather than a video-mode/video-mode!
// pair: this is a single register with no compound state, so there is
// nothing a separate setter would clarify. Not named `color` -- that
// word already means the 1-bit pixel value in (line ...), (box ...)
// and (text ...) just above, and reusing it for something screen-wide
// would be actively misleading.
static ms_val *zapi_video_mode(ms_val *args) {

	if (!ms_is_nil(args)) {

		ms_val *a = ms_car(args);
		uint32_t mode;

		if (ms_is_str(a)) {
			const char *name = ms_str_val(a);
			mode = z_video_mode_from_name(name);
			if (mode >= Z_VIDEO_MODE_COUNT)
				ms_log(MS_PANIC, "video-mode: unknown mode '%s' "
					"(want white, amber, green or paper)", name);
		}
		else if (ms_is_num(a)) {
			double n = ms_num_val(a);
			if (n < 0 || n >= (double)Z_VIDEO_MODE_COUNT)
				ms_log(MS_PANIC, "video-mode: mode out of range "
					"(want 0..%d)", (int)Z_VIDEO_MODE_COUNT - 1);
			mode = (uint32_t)n;
		}
		else {
			ms_log(MS_PANIC, "video-mode: expected a string or a number");
			return ms_mk_bool(false);	// not reached -- ms_log(MS_PANIC)
										// longjmps out, see this file's
										// own header comment
		}

		// A failure here is gateware that predates the register, not a
		// bad argument -- worth saying so explicitly, because the fix
		// is a reflash rather than anything the caller can change.
		if (!z_video_mode_set(mode))
			ms_log(MS_PANIC, "video-mode: this bitstream has no video "
				"mode register (needs `make flash`)");

	}

	// Read back rather than returning the requested mode, for the same
	// reason sh.c's `color` does: it reports the screen's actual state.
	char *s = strdup(z_video_mode_name(z_video_mode_get()));
	if (!s) ms_log(MS_PANIC, "video-mode: out of memory");

	return ms_mk_str(s);	// takes ownership

}

// -- Game mode and gamepads --

// (game-mode)         -- current mode as a string: "off", "on" or
//                        "wrap"
// (game-mode "wrap")  -- set it, returning the mode actually in effect
// (game-mode 2)       -- same, by number
//
// Deliberately the same SHAPE as (video-mode) above -- one
// getter/setter, a name or a number accepted, the resulting state
// returned rather than #t -- because it is the same kind of thing: a
// single screen-wide register with no compound state. Two procedures
// that behave alike are worth more than two that each fit their own
// register slightly better.
//
// Names rather than #t/#f even though the underlying enable is a
// single bit, because there are genuinely three states a person cares
// about here. Wrap is a separate bit in the hardware, but "game mode,
// clamped" and "game mode, toroidal" are different enough to a caller
// (see docs/game_mode.md) that folding them into one boolean and a
// second procedure would make the common case -- turning it on the way
// a scrolling game wants -- take two calls instead of one.
//
// Entering game mode from the REPL is a genuinely useful thing to do
// interactively; it is how you see what the viewport does without
// writing a program. It is also a good way to lose sight of the
// terminal you typed it into, since the REPL's own window may well be
// outside the 320x240 view. Alt+Esc (sw/apps/wm) toggles back
// regardless of what any program has done, which is exactly why that
// hotkey lives in the window manager rather than in a library.
#define ZAPI_GAME_OFF  0u
#define ZAPI_GAME_ON   1u
#define ZAPI_GAME_WRAP 2u
#define ZAPI_GAME_COUNT 3u

static const char *zapi_game_mode_name(uint32_t m) {
	switch (m) {
		case ZAPI_GAME_OFF:  return "off";
		case ZAPI_GAME_ON:   return "on";
		case ZAPI_GAME_WRAP: return "wrap";
		default: return "unknown";
	}
}

//: (game-mode)
//: (game-mode "mode")
//: (game-mode n)
//:   Game mode: "off", "on" or "wrap" (0-2), shown as a 320x240 view of
//:   the framebuffer. Returns the mode in effect. Alt+Esc leaves it.
//:   > (game-mode "on")  =>  "on"
static ms_val *zapi_game_mode(ms_val *args) {

	if (!ms_is_nil(args)) {

		ms_val *a = ms_car(args);
		uint32_t mode;

		if (ms_is_str(a)) {
			const char *s = ms_str_val(a);
			if (s[0] == 'o' && s[1] == 'f' && s[2] == 'f' && s[3] == '\0')
				mode = ZAPI_GAME_OFF;
			else if (s[0] == 'o' && s[1] == 'n' && s[2] == '\0')
				mode = ZAPI_GAME_ON;
			else if (s[0] == 'w' && s[1] == 'r' && s[2] == 'a' &&
				s[3] == 'p' && s[4] == '\0')
				mode = ZAPI_GAME_WRAP;
			else {
				ms_log(MS_PANIC, "game-mode: unknown mode '%s' "
					"(want off, on or wrap)", s);
				return ms_mk_bool(false);	// not reached -- see this
											// file's header comment
			}
		}
		else if (ms_is_num(a)) {
			double n = ms_num_val(a);
			if (n < 0 || n >= (double)ZAPI_GAME_COUNT)
				ms_log(MS_PANIC, "game-mode: mode out of range "
					"(want 0..%d)", (int)ZAPI_GAME_COUNT - 1);
			mode = (uint32_t)n;
		}
		else {
			ms_log(MS_PANIC, "game-mode: expected a string or a number");
			return ms_mk_bool(false);	// not reached
		}

		// A failure is gateware without game mode, not a bad
		// argument -- worth saying so, because the fix is a reflash
		// rather than anything the caller can change. Same treatment
		// (video-mode) gives the same situation.
		if (!z_game_set_enabled(mode != ZAPI_GAME_OFF,
			mode == ZAPI_GAME_WRAP))
			ms_log(MS_PANIC, "game-mode: this bitstream has no game "
				"mode (needs `make flash`)");

	}

	// Read back from the hardware rather than returning what was
	// asked for, for the same reason (video-mode) does: it reports the
	// screen's actual state.
	{
		uint32_t cur = !z_game_enabled() ? ZAPI_GAME_OFF :
			(z_game_wrap_enabled() ? ZAPI_GAME_WRAP : ZAPI_GAME_ON);
		char *s = strdup(zapi_game_mode_name(cur));
		if (!s) ms_log(MS_PANIC, "game-mode: out of memory");
		return ms_mk_str(s);	// takes ownership
	}

}

//: (game-view)
//: (game-view x y)
//:   The game-mode view's top left, in framebuffer pixels, as (x y).
//:   > (game-view 100 50)  =>  (100 50)
//
// (game-view)       -- the viewport origin, as a list (x y)
// (game-view x y)   -- move it, returning the origin afterwards
//
// Coordinates are FRAMEBUFFER pixels -- the same space every drawing
// procedure in this file already uses, not viewport-relative ones.
//
// The value read back is what was WRITTEN, which is not always what is
// being scanned out: with wrap off the hardware clamps the origin to
// (320,240) so the viewport cannot hang off the edge, and that clamp
// is applied at scanout rather than on the write path. See
// docs/game_mode.md.
static ms_val *zapi_game_view(ms_val *args) {

	char buf[64];

	if (!ms_is_nil(args)) {

		ms_val *ax = ms_car(args);
		ms_val *rest = ms_cdr(args);
		double x, y;

		if (ms_is_nil(rest))
			ms_log(MS_PANIC, "game-view: expected two arguments (x y)");

		if (!ms_is_num(ax) || !ms_is_num(ms_car(rest)))
			ms_log(MS_PANIC, "game-view: expected numbers");

		x = ms_num_val(ax);
		y = ms_num_val(ms_car(rest));

		if (x < 0 || x > 639 || y < 0 || y > 479)
			ms_log(MS_PANIC, "game-view: out of range "
				"(want 0..639, 0..479)");

		if (!z_game_set_view((uint32_t)x, (uint32_t)y))
			ms_log(MS_PANIC, "game-view: this bitstream has no game "
				"mode (needs `make flash`)");

	}

	snprintf(buf, sizeof(buf), "'(%lu %lu)",
		(unsigned long)z_game_get_view_x(),
		(unsigned long)z_game_get_view_y());

	return zapi_read_form(buf);

}

// -- Game-mode colour (docs/color.md) --

// The layout (color-fill) draws through: the one this file last set,
// or -- if colour was turned on by something else -- read back from
// the hardware.
static z_color_layout_t zapi_color_layout(void) {
	z_color_layout_t l;
	l.planes = (uint8_t)z_color_planes();
	l.offsets = (uint8_t)z_color_offsets();
	return l;
}

//: (color-mode)
//: (color-mode n)
//: (color-mode 4 "layout")
//:   Game-mode colour: #f when off, else 2, 4, 8 or 16 colours; 0 or #f
//:   turns it off. A 4-colour layout is "below" (default) or "right".
//:   Returns the state in effect.
//:   > (color-mode 16)  =>  16
//
// (color-mode)            -- #f if colour is off, else the number of
//                            colours: 2, 4, 8 or 16
// (color-mode 16)         -- set it: 0 or #f is off, 2/4/8/16 on
// (color-mode 4 "right")  -- a 4-colour layout by name: "below" (the
//                            default: plane 1 under the viewport) or
//                            "right" (plane 1 beside it)
//
// Same shape as (game-mode): the state actually in effect is
// returned, read back from the hardware. Colour only shows in game
// mode, and leaving game mode turns it off -- so (game-mode "on")
// first, and again after Super+Esc. The 16- and 8-colour layouts use
// the quadrants, so the viewport belongs at (0 0): (game-view 0 0).
static ms_val *zapi_color_mode(ms_val *args) {

	if (!ms_is_nil(args)) {

		ms_val *a = ms_car(args);
		int n;
		const z_color_layout_t *l;

		if (!z_color_available())
			ms_log(MS_PANIC, "color-mode: this bitstream has no colour "
				"(see docs/color.md)");

		if (a == ms_mk_bool(false)) n = 0;
		else if (ms_is_num(a)) n = (int)ms_num_val(a);
		else {
			ms_log(MS_PANIC, "color-mode: expected #f or 0, 2, 4, 8, 16");
			return ms_mk_bool(false);	// not reached
		}

		if (n == 0) l = NULL;
		else if (n == 2) l = &z_color_mono;
		else if (n == 8) l = &z_color_8;
		else if (n == 16) l = &z_color_16;
		else if (n == 4) {
			l = &z_color_4_below;
			if (!ms_is_nil(ms_cdr(args))) {
				ms_val *b = ms_car(ms_cdr(args));
				const char *s = ms_is_str(b) ? ms_str_val(b) : "";
				if (strcmp(s, "right") == 0) l = &z_color_4_right;
				else if (strcmp(s, "below") != 0)
					ms_log(MS_PANIC, "color-mode: unknown layout "
						"(want \"below\" or \"right\")");
			}
		}
		else {
			ms_log(MS_PANIC, "color-mode: want 0, 2, 4, 8 or 16 colours");
			return ms_mk_bool(false);	// not reached
		}

		if (l) z_color_begin(l);
		else z_color_end();

	}

	if (!z_color_enabled()) return ms_mk_bool(false);
	return ms_mk_num((double)(1u << z_color_planes()));

}

//: (palette i r g b)
//: (palette "name")
//:   Sets colour i (0-15) to r g b (each 0-15), or the whole palette to
//:   "c64" or "ega" (the power-on colours). #t.
//:   > (palette 1 15 0 0)  =>  #t
//
// (palette i r g b)  -- palette entry i (0-15), each channel 0-15
// (palette "c64")    -- a whole palette: "c64" or "ega" (the power-on
//                       colours)
//
// Takes effect immediately, so a change can show half-way down one
// frame. #t.
static ms_val *zapi_palette(ms_val *args) {

	ms_val *a;

	if (!z_color_available())
		ms_log(MS_PANIC, "palette: this bitstream has no colour "
			"(see docs/color.md)");

	if (ms_is_nil(args))
		ms_log(MS_PANIC, "palette: expected (palette i r g b) or "
			"(palette \"c64\")");

	a = ms_car(args);

	if (ms_is_str(a)) {
		const char *s = ms_str_val(a);
		if (strcmp(s, "c64") == 0)
			z_color_palette_load_now(z_color_palette_c64, 16);
		else if (strcmp(s, "ega") == 0)
			z_color_palette_load_now(z_color_palette_ega, 16);
		else
			ms_log(MS_PANIC, "palette: unknown palette '%s' "
				"(want c64 or ega)", s);
		return ms_mk_bool(true);
	}

	{
		double v[4];
		int i;
		for (i = 0; i < 4; i++) {
			if (ms_is_nil(args) || !ms_is_num(ms_car(args)))
				ms_log(MS_PANIC, "palette: expected four numbers (i r g b)");
			v[i] = ms_num_val(ms_car(args));
			if (v[i] < 0 || v[i] > 15)
				ms_log(MS_PANIC, "palette: each value is 0-15");
			args = ms_cdr(args);
		}
		z_color_set_palette((uint32_t)v[0],
			((uint32_t)v[1] << 8) | ((uint32_t)v[2] << 4) | (uint32_t)v[3]);
	}

	return ms_mk_bool(true);

}

//: (composite-color)
//: (composite-color on)
//:   On a composite colour board: #t if the output is in colour, #f for
//:   black and white (only #f turns colour off). Returns the state in
//:   effect.
//:   > (composite-color #f)  =>  #f
//
// (composite-color)     -- on a composite colour board: #t if the
//                          output is in colour, #f if black and white
// (composite-color #f)  -- black and white; #t for colour again
//
// For a TV, cable or region where composite colour does not work: the
// picture stays, in greys, with no colour burst. Returns the state in
// effect. Panics on a board without composite colour.
static ms_val *zapi_composite_color(ms_val *args) {
	if (!z_cvbs_available())
		ms_log(MS_PANIC, "composite-color: this board has no composite "
			"colour (see docs/composite.md)");
	if (!ms_is_nil(args))
		z_cvbs_set_mono(ms_car(args) == ms_mk_bool(false));
	return ms_mk_bool(!z_cvbs_mono());
}

//: (color-fill x y width height c)
//:   Fills a rectangle of the framebuffer with colour c (0-15), in
//:   game-mode colour. #t.
//:   > (color-fill 0 0 320 240 6)  =>  #t
//
// (color-fill x y w h c) -- a rectangle in colour c (0-15), in
// framebuffer coordinates of plane 0 (the viewport's), through the
// current layout: every plane set or cleared to match c. #t.
static ms_val *zapi_color_fill(ms_val *args) {

	double v[5];
	int i;
	z_color_layout_t l;

	for (i = 0; i < 5; i++) {
		if (ms_is_nil(args) || !ms_is_num(ms_car(args)))
			ms_log(MS_PANIC, "color-fill: expected (color-fill x y w h c)");
		v[i] = ms_num_val(ms_car(args));
		args = ms_cdr(args);
	}
	if (v[2] < 1 || v[2] > 640 || v[3] < 1 || v[3] > 480)
		ms_log(MS_PANIC, "color-fill: size out of range");
	if (v[4] < 0 || v[4] > 15)
		ms_log(MS_PANIC, "color-fill: colour is 0-15");

	l = zapi_color_layout();
	z_color_fill_rect(&l, (int)v[0], (int)v[1], (int)v[2], (int)v[3],
		(int)v[4]);

	return ms_mk_bool(true);

}

//: (game-frame)
//:   The display's frame counter, 0-65535; wraps. Compare for change,
//:   not with >.
//:   > (game-frame)  =>  4711
//
// (game-frame) -- the display's own frame counter, 0..65535.
//
// Wraps every ~18 minutes at 60Hz. Compare for inequality or subtract;
// do not test with `>`.
static ms_val *zapi_game_frame(ms_val *args) {
	(void)args;
	return ms_mk_num(z_game_frame());
}

//: (game-wait)
//:   Waits for the next frame to start, then returns #t.
//:   > (game-wait)  =>  #t
//
// (game-wait) -- block until the next frame boundary, returning #t.
//
// BLOCKS THIS ENTIRE PROCESS for up to 16.7ms, with the same
// consequences (delay-ms) has and for the same reason -- see its own
// comment. On `repl` that means every connected `term` window stops
// being serviced for the duration. Fine for a one-shot at a prompt;
// a Scheme loop calling this sixty times a second is not what this
// interpreter is for, and the answer to wanting that is a C program.
static ms_val *zapi_game_wait(ms_val *args) {
	(void)args;
	z_game_wait_frame();
	return ms_mk_bool(true);
}

//@ Gamepads
//: (gamepad-count)
//:   How many USB gamepads are attached, 0-2.
//:   > (gamepad-count)  =>  1
//
// (gamepad-count) -- how many USB gamepads are attached right now, 0-2.
//
// Reads the hardware every call rather than caching, so plugging a pad
// in and asking again just works. See docs/gamepad.md on why nothing
// binds a device to a particular port.
static ms_val *zapi_gamepad_count(ms_val *args) {
	(void)args;
	return ms_mk_num(z_pad_count());
}

//: (gamepad)
//: (gamepad n)
//:   The buttons held on pad n (default 0), as a list of left right up
//:   down a b x y select start; #f if there is no such pad.
//:   > (gamepad)  =>  (right a)
//
// (gamepad)   -- state of pad 0
// (gamepad n) -- state of pad n (0 or 1)
//
// Returns a list of the symbols currently pressed, e.g. (right a), or
// the empty list if nothing is. Returns #f -- NOT the empty list --
// when there is no such pad, because "no pad" and "a pad with nothing
// pressed" are genuinely different answers and a caller writing a
// "press start" screen needs to tell them apart.
//
// Symbols rather than a bitmask because this is the interactive layer:
// `(memq 'a (gamepad))` reads as what it means, whereas
// `(> (bitwise-and (gamepad) 16) 0)` requires a table to understand
// and this interpreter has no bitwise operations anyway.
//
// `n` is a PAD INDEX, not a port: pad 0 is whichever port currently
// holds a gamepad. Unplug the pad from port 0 while a second sits in
// port 1 and the survivor becomes pad 0.
static ms_val *zapi_gamepad(ms_val *args) {

	static const struct { uint32_t bit; const char *name; } names[] = {
		{ Z_PAD_LEFT,   "left"   },
		{ Z_PAD_RIGHT,  "right"  },
		{ Z_PAD_UP,     "up"     },
		{ Z_PAD_DOWN,   "down"   },
		{ Z_PAD_A,      "a"      },
		{ Z_PAD_B,      "b"      },
		{ Z_PAD_X,      "x"      },
		{ Z_PAD_Y,      "y"      },
		{ Z_PAD_SELECT, "select" },
		{ Z_PAD_START,  "start"  },
	};

	int pad = 0;
	uint32_t st;
	char buf[128];
	size_t n = 0;

	if (!ms_is_nil(args)) {
		ms_val *a = ms_car(args);
		if (!ms_is_num(a))
			ms_log(MS_PANIC, "gamepad: expected a pad number");
		double d = ms_num_val(a);
		if (d < 0 || d >= Z_PAD_MAX_PORTS)
			ms_log(MS_PANIC, "gamepad: pad out of range (want 0..%d)",
				Z_PAD_MAX_PORTS - 1);
		pad = (int)d;
	}

	if (!z_pad_present(pad)) return ms_mk_bool(false);

	st = z_pad_read(pad);

	// Built as source text and handed to ms_read(), the same way (ps)
	// and (df) build their results -- see zapi_read_form(). Every
	// character here comes from the table above, so there is nothing a
	// caller could inject.
	n += (size_t)snprintf(buf + n, sizeof(buf) - n, "'(");
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!(st & names[i].bit)) continue;
		n += (size_t)snprintf(buf + n, sizeof(buf) - n, "%s%s",
			(n > 2) ? " " : "", names[i].name);
	}
	snprintf(buf + n, sizeof(buf) - n, ")");

	return zapi_read_form(buf);

}

// -- GPIO --
//
// rtl/gpio.v, via sw/common/zgpio.h. See docs/gpio.md.
//
// PORTS AND PINS ARE NUMBERS, both 0-based, and every procedure here
// takes them as two separate arguments. That is not just consistency
// with the C API -- it is what makes bare-word syntax work without
// quoting:
//
//     gpio-set 0 3 #t
//
// reaches (gpio-set 0 3 #t) directly, because repl's translator passes
// a token that parses wholly as a number through unquoted (see
// docs/scheme_api.md's argument translation table). A single-token pin
// name would have arrived as the string "0.3" and needed unpacking in
// every procedure below.
//
// Names mirror the REGISTERS for the whole-port procedures -- (gpio-dir),
// (gpio-out), (gpio-in) -- because those are what docs/gpio.md
// documents and what someone reading a register dump is holding in
// their head. The per-pin procedures use plain verbs instead, since at
// that level nobody is thinking about registers.

// Shared argument checking. Range is checked against what this
// BITSTREAM actually built, not against the map's reserved maximum:
// a write to a port that does not exist is silently dropped by the
// hardware (rtl/gpio.v, and there is no way to report an error on that
// bus), so this is the only place a caller can find out. Panicking is
// right rather than harsh -- a Scheme user who typed the wrong port
// number wants to be told, not to watch nothing happen.
static void zapi_gpio_check(int port, int pin, const char *who) {

	uint32_t n = z_gpio_port_count();

	if (n == 0)
		ms_log(MS_PANIC, "%s: this bitstream has no gpio "
			"(needs different gateware -- see docs/gpio.md)", who);

	if (port < 0 || (uint32_t)port >= n)
		ms_log(MS_PANIC, "%s: no port %d on this board (have 0..%d)",
			who, port, (int)n - 1);

	// pin < 0 is the check that matters here; a pin is not a thing
	// that varies per board, so 0..7 is always the answer.
	if (pin < 0 || pin >= Z_GPIO_PINS_PER_PORT)
		ms_log(MS_PANIC, "%s: no pin %d (a port has 0..%d)",
			who, pin, Z_GPIO_PINS_PER_PORT - 1);

}

// Same, for the whole-port procedures, which have no pin.
static void zapi_gpio_check_port(int port, const char *who) {
	zapi_gpio_check(port, 0, who);
}

//@ GPIO and LEDs
//: (gpio-ports)
//:   How many GPIO ports this board has; 0 means no GPIO.
//:   > (gpio-ports)  =>  2
//
// (gpio-ports) -- how many GPIO ports this bitstream has pins for.
//
// 0 on a board without GPIO, which makes this the presence test too:
// there is no separate (gpio?), because "how many" already answers
// "any" and one procedure is easier to remember than two.
static ms_val *zapi_gpio_ports(ms_val *args) {
	(void)args;
	return ms_mk_num((double)z_gpio_port_count());
}

//: (gpio-dir port)
//: (gpio-dir port mask)
//:   A port's direction register, a bit per pin, 1 = output. Returns
//:   what it reads back.
//:   > (gpio-dir 0 15)  =>  15
//
// (gpio-dir p)        -- the DIR register, 1 bit per pin, 1 = output
// (gpio-dir p mask)   -- set it, returning what it reads back as
static ms_val *zapi_gpio_dir(ms_val *args) {

	int port;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-dir: expected a port");

	port = zapi_arg_int(ms_car(args), "gpio-dir");
	zapi_gpio_check_port(port, "gpio-dir");

	args = ms_cdr(args);

	if (!ms_is_nil(args)) {
		int mask = zapi_arg_int(ms_car(args), "gpio-dir");
		if (mask < 0 || mask > 255)
			ms_log(MS_PANIC, "gpio-dir: mask out of range (want 0..255)");
		z_gpio_dir_set((uint32_t)port, (uint8_t)mask);
	}

	// Read back rather than echo, the same way (video-mode) and
	// (game-mode) do: it reports what the hardware is actually doing.
	return ms_mk_num((double)z_gpio_dir_get((uint32_t)port));

}

//: (gpio-out port)
//: (gpio-out port value)
//:   A port's output register (not the pins: see gpio-in). Returns what
//:   it reads back.
//:   > (gpio-out 0 5)  =>  5
//
// (gpio-out p)       -- the OUT register
// (gpio-out p v)     -- set it, returning what it reads back as
//
// NOT the pin state. On a pin configured as an input this is the value
// staged for whenever it becomes an output; (gpio-in) is what the wire
// is actually doing.
static ms_val *zapi_gpio_out(ms_val *args) {

	int port;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-out: expected a port");

	port = zapi_arg_int(ms_car(args), "gpio-out");
	zapi_gpio_check_port(port, "gpio-out");

	args = ms_cdr(args);

	if (!ms_is_nil(args)) {
		int v = zapi_arg_int(ms_car(args), "gpio-out");
		if (v < 0 || v > 255)
			ms_log(MS_PANIC, "gpio-out: value out of range (want 0..255)");
		z_gpio_out_put((uint32_t)port, (uint8_t)v);
	}

	return ms_mk_num((double)z_gpio_out_get((uint32_t)port));

}

//: (gpio-in port)
//:   A port's eight pins, as a number. 255 with nothing connected (each
//:   pin has a pull-up).
//:   > (gpio-in 0)  =>  255
//
// (gpio-in p) -- the pins, all eight, as a number.
//
// Read-only, unlike the two above: there is no writing to a pin.
// With nothing connected this reads 255, because every pin has a weak
// pull-up (docs/gpio.md) -- that is a working port at rest, not a
// fault.
static ms_val *zapi_gpio_in(ms_val *args) {

	int port;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-in: expected a port");

	port = zapi_arg_int(ms_car(args), "gpio-in");
	zapi_gpio_check_port(port, "gpio-in");

	return ms_mk_num((double)z_gpio_in_get((uint32_t)port));

}

//: (gpio-mode port pin)
//: (gpio-mode port pin "mode")
//:   A pin's mode: "in" or "out"; set "in", "out" or "od" (open drain,
//:   which then reads as "in").
//:   > (gpio-mode 0 3 "out")  =>  "out"
//
// (gpio-mode p n)          -- "in" or "out"
// (gpio-mode p n "out")    -- set it; also "in" and "od"
//
// Returns the mode read back from DIR, which is why asking after
// setting "od" answers "in": open drain is not a hardware mode and
// there is nowhere to record it (see sw/common/zgpio.h). A pin set to
// "od" is an input that (gpio-od) will drive low on demand, and that
// is exactly what DIR says about it.
static ms_val *zapi_gpio_mode(ms_val *args) {

	int port, pin;
	char *s;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-mode: expected a port");
	port = zapi_arg_int(ms_car(args), "gpio-mode");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-mode: expected a pin");
	pin = zapi_arg_int(ms_car(args), "gpio-mode");
	args = ms_cdr(args);

	zapi_gpio_check(port, pin, "gpio-mode");

	if (!ms_is_nil(args)) {

		const char *m = zapi_arg_str(ms_car(args), "gpio-mode");

		if (!strcmp(m, "in"))
			z_gpio_mode((uint32_t)port, (uint32_t)pin, Z_GPIO_IN);
		else if (!strcmp(m, "out"))
			z_gpio_mode((uint32_t)port, (uint32_t)pin, Z_GPIO_OUT);
		else if (!strcmp(m, "od"))
			z_gpio_mode((uint32_t)port, (uint32_t)pin, Z_GPIO_OD);
		else
			ms_log(MS_PANIC, "gpio-mode: unknown mode '%s' "
				"(want in, out or od)", m);

	}

	s = strdup(z_gpio_mode_get((uint32_t)port, (uint32_t)pin) == Z_GPIO_OUT
		? "out" : "in");
	if (!s) ms_log(MS_PANIC, "gpio-mode: out of memory");

	return ms_mk_str(s);	// takes ownership

}

//: (gpio-get port pin)
//:   A pin's level, #t or #f.
//:   > (gpio-get 0 3)  =>  #t
//
// (gpio-get p n) -- the pin, as #t or #f.
//
// Reads the PIN, not OUT: on an output this is normally what is being
// driven, but if something else is fighting it, this is what actually
// won.
static ms_val *zapi_gpio_get(ms_val *args) {

	int port, pin;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-get: expected a port");
	port = zapi_arg_int(ms_car(args), "gpio-get");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-get: expected a pin");
	pin = zapi_arg_int(ms_car(args), "gpio-get");

	zapi_gpio_check(port, pin, "gpio-get");

	return ms_mk_bool(z_gpio_read((uint32_t)port, (uint32_t)pin));

}

//: (gpio-set port pin level)
//:   Sets a pin's output to #t or #f (or 1 or 0); an input pin keeps it
//:   for when it is an output.
//:   Returns the pin's level afterwards.
//:   > (gpio-set 0 3 #f)  =>  #f
//
// (gpio-set p n v) -- drive a pin. Returns the pin afterwards.
//
// Does NOT change the mode. A pin still configured as an input will
// not start driving because of this; the value is staged for whenever
// it does. That is why the return value is a read of the PIN rather
// than an echo of `v` -- calling this on an input and getting `v` back
// would be a lie, and it is a mistake worth having reported by the
// value rather than by a silent nothing.
static ms_val *zapi_gpio_set(ms_val *args) {

	int port, pin;
	bool v;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-set: expected a port");
	port = zapi_arg_int(ms_car(args), "gpio-set");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-set: expected a pin");
	pin = zapi_arg_int(ms_car(args), "gpio-set");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-set: expected a value");

	// Accepts #t/#f or 1/0 -- see zapi_arg_truthy(). Both spellings
	// exist in the wild here: #f is what (gpio-get) hands back, so a
	// pin can be mirrored with (gpio-set 0 3 (gpio-get 0 2)), and 1/0
	// is what somebody types who has just been using the shell.
	v = zapi_arg_truthy(ms_car(args));

	zapi_gpio_check(port, pin, "gpio-set");

	z_gpio_write((uint32_t)port, (uint32_t)pin, v);

	return ms_mk_bool(z_gpio_read((uint32_t)port, (uint32_t)pin));

}

//: (gpio-toggle port pin)
//:   Flips a pin's output. Returns the pin's level afterwards.
//:   > (gpio-toggle 0 3)  =>  #t
//
// (gpio-toggle p n) -- flip OUT, returning the pin afterwards.
static ms_val *zapi_gpio_toggle(ms_val *args) {

	int port, pin;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-toggle: expected a port");
	port = zapi_arg_int(ms_car(args), "gpio-toggle");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-toggle: expected a pin");
	pin = zapi_arg_int(ms_car(args), "gpio-toggle");

	zapi_gpio_check(port, pin, "gpio-toggle");

	z_gpio_toggle((uint32_t)port, (uint32_t)pin);

	return ms_mk_bool(z_gpio_read((uint32_t)port, (uint32_t)pin));

}

//: (gpio-od port pin level)
//:   Open-drain write: #f (or 0) pulls the line low, #t lets it go.
//:   Returns the line's level afterwards.
//:   > (gpio-od 0 3 #t)  =>  #t
//
// (gpio-od p n v) -- open-drain write. Returns the pin afterwards.
//
// `v` is THE LEVEL THE LINE ENDS UP AT, not a direction: #f pulls it
// low, #t releases it and lets the pull-up (or whatever else is on the
// bus) decide. That is the mental model of an open-drain bus and it
// matches (gpio-set)'s argument, even though underneath it moves DIR
// rather than OUT.
//
// Which makes the return value more than a formality here: on a
// working bus with a pull-up, (gpio-od p n #t) reads back #t, and on a
// bus where another device is holding the line down it reads back #f.
// That is how you see a stuck I2C slave from a prompt.
//
// Assumes the pin's OUT bit is 0, which (gpio-mode p n "od") arranges
// and which is also the reset state of every pin -- so this is correct
// without any setup on a freshly booted machine.
static ms_val *zapi_gpio_od(ms_val *args) {

	int port, pin;
	bool v;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-od: expected a port");
	port = zapi_arg_int(ms_car(args), "gpio-od");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-od: expected a pin");
	pin = zapi_arg_int(ms_car(args), "gpio-od");
	args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "gpio-od: expected a value");

	v = zapi_arg_truthy(ms_car(args));

	zapi_gpio_check(port, pin, "gpio-od");

	z_gpio_od_write((uint32_t)port, (uint32_t)pin, v);

	return ms_mk_bool(z_gpio_read((uint32_t)port, (uint32_t)pin));

}

//: (led)
//: (led on)
//:   The board LED, #t or #f.
//:   > (led #t)  =>  #t
//
// (led)    -- the board LED, as #t/#f
// (led v)  -- set it
//
// Not gated on (gpio-ports): this is rtl/gpio.v's word 0 and it exists
// on every board whether or not any port has pins. It is the block's
// oldest register -- sw/bios/bios.c writes it before anything else in
// the system is alive.
static ms_val *zapi_led(ms_val *args) {

	if (!ms_is_nil(args))
		z_led_set(zapi_arg_truthy(ms_car(args)));

	return ms_mk_bool((reg_gpio_led & 1u) != 0);

}

//: (leds)
//: (leds n)
//:   The debug LED bar, as a number (on boards that have one).
//:   > (leds 170)  =>  170
//
// (leds)   -- the `LED_DEBUG LED bar, as a number
// (leds v) -- set it
//
// Harmless on a board with no pins for it: the register exists on
// every build and the bits simply go nowhere. Check
// Z_FEATURE_LED_DEBUG (sw/common/zsoc.h) if you need to know whether
// anyone can see them.
static ms_val *zapi_leds(ms_val *args) {

	if (!ms_is_nil(args)) {
		int v = zapi_arg_int(ms_car(args), "leds");
		if (v < 0 || v > 255)
			ms_log(MS_PANIC, "leds: value out of range (want 0..255)");
		z_led_bar_set((uint8_t)v);
	}

	return ms_mk_num((double)(reg_gpio_leds & 0xffu));

}

// -- I2C and SPI (bit-banged over GPIO) --
//
// sw/common/zi2c.h and sw/common/zspi.h. See docs/i2c.md and
// docs/spi.md.
//
// -- Buses are handles, and handles are numbers --
//
// Same convention as window handles (\S4): (i2c-init ...) returns a
// small integer and every other procedure takes it. The alternative --
// passing the pins to every call -- would mean five arguments on every
// read and no place to keep the derived timing, and it would make
// reconfiguring a bus mean remembering to change it everywhere.
//
// -- Scheme buses live on ONE port --
//
// The C API lets each pin be on any port; these procedures take a
// single port and then pin numbers within it. That is not a
// simplification for its own sake: (spi-init) would otherwise need ten
// arguments, and a four-pin SPI device is plugged into one PMOD
// connector essentially always. A bus genuinely spanning two ports is
// a C program.

#define ZAPI_I2C_MAX 2
#define ZAPI_SPI_MAX 2

static z_i2cx_t zapi_i2c[ZAPI_I2C_MAX];
static bool zapi_i2c_used[ZAPI_I2C_MAX];

static z_spi_t zapi_spi[ZAPI_SPI_MAX];
static bool zapi_spi_used[ZAPI_SPI_MAX];

static z_i2cx_t *zapi_i2c_bus(ms_val *v, const char *who) {
	int h = zapi_arg_int(v, who);
	if (h < 0 || h >= ZAPI_I2C_MAX || !zapi_i2c_used[h])
		ms_log(MS_PANIC, "%s: %d is not an open i2c bus "
			"(use the handle (i2c-init) returned)", who, h);
	return &zapi_i2c[h];
}

static z_spi_t *zapi_spi_bus(ms_val *v, const char *who) {
	int h = zapi_arg_int(v, who);
	if (h < 0 || h >= ZAPI_SPI_MAX || !zapi_spi_used[h])
		ms_log(MS_PANIC, "%s: %d is not an open spi bus "
			"(use the handle (spi-init) returned)", who, h);
	return &zapi_spi[h];
}

// Next positional argument as an int, or `dflt` if the list ran out.
static int zapi_opt_int(ms_val **args, int dflt, const char *who) {
	int v;
	if (ms_is_nil(*args)) return dflt;
	v = zapi_arg_int(ms_car(*args), who);
	*args = ms_cdr(*args);
	return v;
}

// A Scheme list of numbers, or a string, into bytes.
//
// Strings are accepted because (i2c-write bus 60 "hello") is what
// anyone talking to a character display will want to type, and the
// alternative is a list of 5 numbers they have to look up.
static uint32_t zapi_bytes_in(ms_val *v, uint8_t *out, uint32_t cap,
	const char *who) {

	uint32_t n = 0;

	if (ms_is_str(v)) {
		const char *p = ms_str_val(v);
		while (*p && n < cap) out[n++] = (uint8_t)*p++;
		return n;
	}

	while (ms_is_pair(v)) {
		int b;
		if (n >= cap)
			ms_log(MS_PANIC, "%s: at most %lu bytes at a time",
				who, (unsigned long)cap);
		b = zapi_arg_int(ms_car(v), who);
		if (b < 0 || b > 255)
			ms_log(MS_PANIC, "%s: %d is not a byte (want 0..255)", who, b);
		out[n++] = (uint8_t)b;
		v = ms_cdr(v);
	}

	return n;

}

// Bytes back out as a Scheme list, built as source text and read --
// the same approach (ps), (df) and (gamepad) use, and the same
// reasoning: far cheaper in code size than a builder, and everything
// in the buffer is generated here so there is nothing to inject. See
// zapi_read_form().
#define ZAPI_BB_MAX 32

static ms_val *zapi_bytes_out(const uint8_t *b, uint32_t n) {

	char buf[8 + ZAPI_BB_MAX * 5];
	size_t k = 0;
	uint32_t i;

	k += (size_t)snprintf(buf + k, sizeof(buf) - k, "'(");
	for (i = 0; i < n; i++)
		k += (size_t)snprintf(buf + k, sizeof(buf) - k, "%s%u",
			i ? " " : "", (unsigned)b[i]);
	snprintf(buf + k, sizeof(buf) - k, ")");

	return zapi_read_form(buf);

}

// Every i2c procedure that can fail reports the same way: #f, with the
// reason left for (i2c-error). Not a panic, because "nothing answered"
// is an ordinary result on a bus -- it is what a scan is made of and
// what you get for a device that is still busy -- and a procedure that
// blew up the whole expression on a NACK would be unusable in a loop.
//
// Setup mistakes DO panic (a bad handle, a byte out of range), because
// those are the caller's error rather than the bus's.
static int zapi_i2c_last = Z_I2C_OK;        // a z_i2c_rv, or Z_I2CX_NO_*

static ms_val *zapi_i2c_result(int rv) {
	zapi_i2c_last = rv;
	return ms_mk_bool(rv == Z_I2C_OK);
}

//@ I2C and SPI
//: (i2c-init port scl-pin sda-pin)
//: (i2c-init port scl-pin sda-pin khz)
//: (i2c-init "name")
//:   An I2C bus on two GPIO pins (100kHz by default), or by name: a
//:   bench bus, or "pmod1" for a PMOD port's pins 1-2. Returns a bus
//:   number, or #f: the lines are not both high (try i2c-recover), or
//:   no such bus (see i2c-error).
//:   > (define bus (i2c-init 0 0 1))
//
// (i2c-init port scl-pin sda-pin)        -- 100kHz
// (i2c-init port scl-pin sda-pin khz)
//
// Returns a bus handle, or #f if the bus is unusable right now -- both
// lines should be high on an idle bus, and if they are not, nothing
// this returns would work. (i2c-recover) is the thing to try.
static ms_val *zapi_i2c_init(ms_val *args) {

	int port, scl, sda, khz;
	int h;
	z_i2c_rv rv;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-init: expected a port, or a bus name");

	// (i2c-init "main") / (i2c-init "pmod1"): a bus by name, through
	// zi2cx -- a bench bus (docs/bench.md), or a PMOD port's pins 1-2
	if (ms_is_str(ms_car(args))) {
		const char *name = ms_str_val(ms_car(args));
		int r;
		for (h = 0; h < ZAPI_I2C_MAX; h++) if (!zapi_i2c_used[h]) break;
		if (h == ZAPI_I2C_MAX)
			ms_log(MS_PANIC, "i2c-init: no free bus (at most %d)", ZAPI_I2C_MAX);
		r = z_i2cx_open(&zapi_i2c[h], name);
		zapi_i2c_last = r;
		if (r != Z_I2C_OK) return ms_mk_bool(false);
		zapi_i2c_used[h] = true;
		return ms_mk_num((double)h);
	}

	port = zapi_arg_int(ms_car(args), "i2c-init"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-init: expected an scl pin");
	scl = zapi_arg_int(ms_car(args), "i2c-init"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-init: expected an sda pin");
	sda = zapi_arg_int(ms_car(args), "i2c-init"); args = ms_cdr(args);

	khz = zapi_opt_int(&args, 100, "i2c-init");

	zapi_gpio_check(port, scl, "i2c-init");
	zapi_gpio_check(port, sda, "i2c-init");

	if (scl == sda)
		ms_log(MS_PANIC, "i2c-init: scl and sda cannot be the same pin");

	for (h = 0; h < ZAPI_I2C_MAX; h++) if (!zapi_i2c_used[h]) break;
	if (h == ZAPI_I2C_MAX)
		ms_log(MS_PANIC, "i2c-init: no free bus (at most %d)", ZAPI_I2C_MAX);

	memset(&zapi_i2c[h], 0, sizeof(zapi_i2c[h]));    // pins, not bench
	zapi_i2c[h].pins.scl_port = (uint8_t)port;
	zapi_i2c[h].pins.scl_pin = (uint8_t)scl;
	zapi_i2c[h].pins.sda_port = (uint8_t)port;
	zapi_i2c[h].pins.sda_pin = (uint8_t)sda;
	zapi_i2c[h].pins.khz = (uint32_t)(khz < 0 ? 0 : khz);
	zapi_i2c[h].pins.timeout_us = 1000;

	rv = z_i2c_init(&zapi_i2c[h].pins);
	zapi_i2c_last = rv;

	if (rv != Z_I2C_OK) return ms_mk_bool(false);

	zapi_i2c_used[h] = true;

	return ms_mk_num((double)h);

}

//: (i2c-error)
//:   Why the last I2C call failed: "ok", "nack" (nobody answered),
//:   "timeout" (a line stuck low: pull-ups?), "busy", or for a named
//:   bus "no such bus" or "no bench running".
//:   > (i2c-error)  =>  "nack"
//
// (i2c-error) -- why the last i2c call failed: "ok", "nack",
// "timeout" or "busy".
//
// The distinction that matters: "nack" means the bus works and nobody
// answered, "timeout" means a released line never came up, which is a
// missing pull-up or a short and no amount of retrying will fix it.
static ms_val *zapi_i2c_error(ms_val *args) {
	char *s;
	(void)args;
	s = strdup(zapi_i2c_last == Z_I2CX_NO_BENCH ? "no bench running" :
		zapi_i2c_last == Z_I2CX_NO_BUS ? "no such bus" :
		z_i2c_strerror((z_i2c_rv)zapi_i2c_last));
	if (!s) ms_log(MS_PANIC, "i2c-error: out of memory");
	return ms_mk_str(s);
}

//: (i2c-scan bus)
//:   The 7-bit addresses that answer, as a list.
//:   > (i2c-scan bus)  =>  (60 104)
//
// (i2c-scan bus) -- addresses that answered, as a list.
static ms_val *zapi_i2c_scan(ms_val *args) {

	z_i2cx_t *b;
	uint8_t found[ZAPI_BB_MAX];
	int n;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-scan: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-scan");

	if (b->bench) {                     // a bench bus: probe each address
		n = 0;
		for (int a = 0x08; a <= 0x77 && n < ZAPI_BB_MAX; a++)
			if (z_i2cx_probe(b, (uint8_t)a) == Z_I2C_OK) found[n++] = (uint8_t)a;
	} else {
		n = z_i2c_scan(&b->pins, found, ZAPI_BB_MAX);
	}
	if (n > ZAPI_BB_MAX) n = ZAPI_BB_MAX;

	zapi_i2c_last = Z_I2C_OK;

	return zapi_bytes_out(found, (uint32_t)n);

}

//: (i2c-recover bus)
//:   Clocks the bus to free a device holding SDA low. #t or #f.
//:   > (i2c-recover bus)  =>  #t
//
// (i2c-recover bus) -- unwedge a slave stuck holding SDA down.
static ms_val *zapi_i2c_recover(ms_val *args) {
	z_i2cx_t *b;
	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-recover: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-recover");
	// a bench bus has no lines to free
	return zapi_i2c_result(b->bench ? Z_I2C_OK : z_i2c_recover(&b->pins));
}

//: (i2c-write bus addr data)
//: (i2c-write bus addr)
//:   Writes a list of bytes or a string (at most 32) to the device at a
//:   7-bit address; with no data, just the address. #t or #f.
//:   > (i2c-write bus 60 '(0 175))  =>  #t
//
// (i2c-write bus addr data) -- data is a list of bytes or a string.
// `addr` is the 7-BIT address (0x3c, not 0x78) as everywhere else.
static ms_val *zapi_i2c_write(ms_val *args) {

	z_i2cx_t *b;
	int addr;
	uint8_t buf[ZAPI_BB_MAX];
	uint32_t n;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-write: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-write"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-write: expected an address");
	addr = zapi_arg_int(ms_car(args), "i2c-write"); args = ms_cdr(args);
	if (addr < 0 || addr > 0x7f)
		ms_log(MS_PANIC, "i2c-write: %d is not a 7-bit address", addr);

	n = ms_is_nil(args) ? 0
		: zapi_bytes_in(ms_car(args), buf, ZAPI_BB_MAX, "i2c-write");

	return zapi_i2c_result(z_i2cx_write(b, (uint8_t)addr, buf, n));

}

//: (i2c-read bus addr n)
//: (i2c-read bus addr)
//:   Reads n bytes (1-32, default 1), as a list; #f on failure.
//:   > (i2c-read bus 104 2)  =>  (12 200)
//
// (i2c-read bus addr n) -- a list of n bytes, or #f.
static ms_val *zapi_i2c_read(ms_val *args) {

	z_i2cx_t *b;
	int addr, n;
	uint8_t buf[ZAPI_BB_MAX];
	z_i2c_rv rv;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-read: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-read"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-read: expected an address");
	addr = zapi_arg_int(ms_car(args), "i2c-read"); args = ms_cdr(args);

	n = zapi_opt_int(&args, 1, "i2c-read");

	if (addr < 0 || addr > 0x7f)
		ms_log(MS_PANIC, "i2c-read: %d is not a 7-bit address", addr);
	if (n < 1 || n > ZAPI_BB_MAX)
		ms_log(MS_PANIC, "i2c-read: want 1..%d bytes", ZAPI_BB_MAX);

	rv = (z_i2c_rv)z_i2cx_read(b, (uint8_t)addr, buf, (uint32_t)n);
	zapi_i2c_last = rv;

	if (rv != Z_I2C_OK) return ms_mk_bool(false);

	return zapi_bytes_out(buf, (uint32_t)n);

}

//: (i2c-reg bus addr reg)
//: (i2c-reg bus addr reg value)
//:   Reads one register (a byte, or #f), or writes it (#t or #f).
//:   > (i2c-reg bus 104 117)  =>  104
//
// (i2c-reg bus addr reg)     -- read one register, or #f
// (i2c-reg bus addr reg val) -- write it, returning #t or #f
//
// One procedure rather than two, on the pattern (gpio-dir) and
// (video-mode) already set here: the getter and the setter differ by
// one argument and reading like a getter is what a caller wants at a
// prompt.
//
// This is a write-then-REPEATED-START-read underneath, not a write,
// a stop and a read. Devices are entitled to forget a register
// pointer after a STOP and some do, intermittently, which is a
// miserable thing to debug.
static ms_val *zapi_i2c_reg(ms_val *args) {

	z_i2cx_t *b;
	int addr, reg;
	uint8_t v;
	z_i2c_rv rv;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-reg: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-reg"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-reg: expected an address");
	addr = zapi_arg_int(ms_car(args), "i2c-reg"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-reg: expected a register");
	reg = zapi_arg_int(ms_car(args), "i2c-reg"); args = ms_cdr(args);

	if (addr < 0 || addr > 0x7f)
		ms_log(MS_PANIC, "i2c-reg: %d is not a 7-bit address", addr);
	if (reg < 0 || reg > 255)
		ms_log(MS_PANIC, "i2c-reg: %d is not a register (want 0..255)", reg);

	if (!ms_is_nil(args)) {
		int val = zapi_arg_int(ms_car(args), "i2c-reg");
		if (val < 0 || val > 255)
			ms_log(MS_PANIC, "i2c-reg: %d is not a byte (want 0..255)", val);
		uint8_t w[2] = { (uint8_t)reg, (uint8_t)val };
		return zapi_i2c_result(z_i2cx_write(b, (uint8_t)addr, w, 2));
	}

	{
		uint8_t r8 = (uint8_t)reg;
		rv = (z_i2c_rv)z_i2cx_write_read(b, (uint8_t)addr, &r8, 1, &v, 1);
	}
	zapi_i2c_last = rv;

	if (rv != Z_I2C_OK) return ms_mk_bool(false);

	return ms_mk_num((double)v);

}

//: (i2c-khz bus)
//:   The speed the last transfer reached, in kHz (0 on a bench bus).
//:   Far below the asked speed means weak pull-ups.
//:   > (i2c-khz bus)  =>  92
//
// (i2c-khz bus) -- what the bus actually managed on the last transfer.
//
// Usually below what was asked for, and how far below is diagnostic:
// the delay loop cannot go under the cost of the bus transactions, and
// a weak pull-up adds real rise time to every released edge. Far under
// on a bus that should be fast means the pull-ups need help.
static ms_val *zapi_i2c_khz(ms_val *args) {
	z_i2cx_t *b;
	if (ms_is_nil(args)) ms_log(MS_PANIC, "i2c-khz: expected a bus");
	b = zapi_i2c_bus(ms_car(args), "i2c-khz");
	// measured on pins; a bench bus has no clock
	return ms_mk_num(b->bench ? 0.0 : (double)z_i2c_measured_khz(&b->pins));
}

//: (spi-init port sck mosi)
//: (spi-init port sck mosi miso)
//: (spi-init port sck mosi miso cs)
//: (spi-init port sck mosi miso cs mode)
//: (spi-init port sck mosi miso cs mode khz)
//:   An SPI bus on GPIO pins (mode 0, 1MHz by default); a miso or cs
//:   left out, or -1, is a pin the device lacks. Returns a bus number.
//:   > (define spi (spi-init 0 0 1 2 3))
//
// (spi-init port sck mosi miso cs)             -- mode 0, 1MHz
// (spi-init port sck mosi miso cs mode)
// (spi-init port sck mosi miso cs mode khz)
//
// -1 for miso or cs means the device has no such pin: a write-only
// display needs no MISO, and a lone device with CS tied low needs no
// chip select.
static ms_val *zapi_spi_init(ms_val *args) {

	int port, sck, mosi, miso, cs, mode, khz;
	int h;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-init: expected a port");
	port = zapi_arg_int(ms_car(args), "spi-init"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-init: expected an sck pin");
	sck = zapi_arg_int(ms_car(args), "spi-init"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-init: expected a mosi pin");
	mosi = zapi_arg_int(ms_car(args), "spi-init"); args = ms_cdr(args);

	miso = zapi_opt_int(&args, -1, "spi-init");
	cs = zapi_opt_int(&args, -1, "spi-init");
	mode = zapi_opt_int(&args, 0, "spi-init");
	khz = zapi_opt_int(&args, 1000, "spi-init");

	zapi_gpio_check(port, sck, "spi-init");
	zapi_gpio_check(port, mosi, "spi-init");
	if (miso >= 0) zapi_gpio_check(port, miso, "spi-init");
	if (cs >= 0) zapi_gpio_check(port, cs, "spi-init");

	if (mode < 0 || mode > 3)
		ms_log(MS_PANIC, "spi-init: mode %d is not 0..3", mode);

	for (h = 0; h < ZAPI_SPI_MAX; h++) if (!zapi_spi_used[h]) break;
	if (h == ZAPI_SPI_MAX)
		ms_log(MS_PANIC, "spi-init: no free bus (at most %d)", ZAPI_SPI_MAX);

	zapi_spi[h].sck_port = (uint8_t)port;
	zapi_spi[h].sck_pin = (uint8_t)sck;
	zapi_spi[h].mosi_port = (uint8_t)port;
	zapi_spi[h].mosi_pin = (uint8_t)mosi;
	zapi_spi[h].miso_port = miso < 0 ? Z_SPI_NO_PIN : (uint8_t)port;
	zapi_spi[h].miso_pin = miso < 0 ? 0 : (uint8_t)miso;
	zapi_spi[h].cs_port = cs < 0 ? Z_SPI_NO_PIN : (uint8_t)port;
	zapi_spi[h].cs_pin = cs < 0 ? 0 : (uint8_t)cs;
	zapi_spi[h].mode = (uint8_t)mode;
	zapi_spi[h].lsb_first = false;
	zapi_spi[h].cs_active_high = false;
	zapi_spi[h].khz = (uint32_t)(khz < 0 ? 0 : khz);

	if (!z_spi_init(&zapi_spi[h]))
		ms_log(MS_PANIC, "spi-init: rejected (mode out of range?)");

	zapi_spi_used[h] = true;

	return ms_mk_num((double)h);

}

//: (spi-select bus on)
//:   Asserts (#t) or releases (#f or 0) chip select. Returns #t or #f,
//:   as asserted.
//:   > (spi-select spi #t)  =>  #t
//
// (spi-select bus v) -- assert or release CS. A no-op with no CS pin.
//
// Separate from (spi-xfer) because almost every real device wants
// several transfers inside one selection -- a command, an address,
// then a burst -- and a select-per-transfer API cannot express that.
static ms_val *zapi_spi_select(ms_val *args) {

	z_spi_t *b;
	bool on;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-select: expected a bus");
	b = zapi_spi_bus(ms_car(args), "spi-select"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-select: expected a value");
	on = zapi_arg_truthy(ms_car(args));

	z_spi_select(b, on);

	return ms_mk_bool(on);

}

//: (spi-xfer bus data)
//: (spi-xfer bus n)
//:   Sends a list of bytes (or a string) and returns the bytes received,
//:   as many as were sent. With a count, sends n 255s.
//:   > (spi-xfer spi '(159 255 255 255))  =>  (255 239 64 24)
//
// (spi-xfer bus data) -- send bytes and return what came back.
//
// SPI is full duplex: every byte out produces a byte in, and this
// returns as many as were sent. To read without sending anything
// meaningful, send 255s -- which is what a device expects to see while
// it is talking, and is what (spi-xfer bus n) does if given a count
// instead of a list.
//
// CS IS NOT TOUCHED. Wrap this in (spi-select ...) calls; see there.
static ms_val *zapi_spi_xfer(ms_val *args) {

	z_spi_t *b;
	uint8_t buf[ZAPI_BB_MAX];
	uint32_t n;
	ms_val *d;

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-xfer: expected a bus");
	b = zapi_spi_bus(ms_car(args), "spi-xfer"); args = ms_cdr(args);

	if (ms_is_nil(args)) ms_log(MS_PANIC, "spi-xfer: expected data or a count");

	d = ms_car(args);

	if (ms_is_num(d)) {
		int k = zapi_arg_int(d, "spi-xfer");
		if (k < 1 || k > ZAPI_BB_MAX)
			ms_log(MS_PANIC, "spi-xfer: want 1..%d bytes", ZAPI_BB_MAX);
		n = (uint32_t)k;
		for (uint32_t i = 0; i < n; i++) buf[i] = Z_SPI_TX_IDLE;
	} else {
		n = zapi_bytes_in(d, buf, ZAPI_BB_MAX, "spi-xfer");
	}

	// In place: z_spi_xfer() reads tx[i] before writing rx[i]
	// precisely so this works.
	z_spi_xfer(b, buf, buf, n);

	return zapi_bytes_out(buf, n);

}

// -- UART1 --
//
// sw/common/zuart.h. See docs/uart1.md.
//
// These talk to UART1 DIRECTLY, which means this process is competing
// with sw/apps/serial for it if that is running. Nothing arbitrates
// MMIO (docs/app_runtime.md), and the honest reading of that is: these
// procedures are for poking at a serial port from a prompt --
// send an AT command, see what a device says on power-up, check a baud
// rate -- and (serial) in repl is for actually USING one. Doing both
// at once produces interleaved bytes and two processes that each think
// they set the baud rate.
//
// UART0 is deliberately absent from this API and from zuart.h. It is
// the console: sw/bios/bios.c writes to it before anything else in the
// system exists. A Scheme one-liner that changed its baud rate would
// take the machine's only diagnostic channel with it.

//@ UART1
//: (uart1?)
//:   #t if this board has a general-purpose second UART.
//:   > (uart1?)  =>  #t
//
// (uart1?) -- is there a general-purpose UART1 in this bitstream?
//
// #f on a ULX3S even though it has a UART1, because there that UART is
// soldered to the on-board ESP32 with no header and no second owner.
// See sw/common/zsoc.h's Z_FEATURE2_UART1.
static ms_val *zapi_uart1_p(ms_val *args) {
	(void)args;
	return ms_mk_bool(z_uart1_present());
}

//: (uart1-open)
//: (uart1-open baud)
//:   Opens UART1 at 8N1, 115200 by default. #f if there is no UART1 or
//:   the rate is more than 3% off at this clock.
//:   > (uart1-open 9600)  =>  #t
//
// (uart1-open)       -- 115200, 8N1
// (uart1-open baud)
//
// Returns #t, or #f if there is no UART1 or the rate cannot be
// produced from this clock. That second case is not hypothetical: at
// 48MHz the 16550's divisor makes 921600 land on 1 Mbaud, 8.5% off and
// far outside what a UART tolerates. (uart1-baud-error) says how far.
static ms_val *zapi_uart1_open(ms_val *args) {

	int baud = 115200;

	if (!ms_is_nil(args)) baud = zapi_arg_int(ms_car(args), "uart1-open");

	if (baud < 50 || baud > 3000000)
		ms_log(MS_PANIC, "uart1-open: %d is outside 50..3000000", baud);

	return ms_mk_bool(z_uart1_open((uint32_t)baud));

}

//: (uart1-baud-error baud)
//:   How far off a baud rate would be, in percent.
//:   > (uart1-baud-error 921600)  =>  8.5
//
// (uart1-baud-error baud) -- how far off `baud` would be, in percent.
//
// A real number, so 8.5 means 8.5%. Anything over 3 is refused by
// (uart1-open); a UART samples mid-bit and accumulates the error over
// ten bit times, so a few percent walks the sample point off the end
// of the byte.
//
// Worth asking BEFORE blaming a cable. The symptom of a bad divisor is
// a port that works at 115200 and produces garbage at 921600, which
// looks exactly like a hardware problem.
static ms_val *zapi_uart1_baud_error(ms_val *args) {

	int baud;

	if (ms_is_nil(args))
		ms_log(MS_PANIC, "uart1-baud-error: expected a baud rate");

	baud = zapi_arg_int(ms_car(args), "uart1-baud-error");
	if (baud < 1) ms_log(MS_PANIC, "uart1-baud-error: %d is not a rate", baud);

	return ms_mk_num((double)z_uart1_baud_error((uint32_t)baud) / 100.0);

}

//: (uart1-close)
//:   Closes UART1. #t.
//:   > (uart1-close)  =>  #t
//
// (uart1-close) -- stop. Leaves the divisor alone, so reopening at the
// same rate costs nothing.
static ms_val *zapi_uart1_close(ms_val *args) {
	(void)args;
	z_uart1_close();
	return ms_mk_bool(true);
}

//: (uart1-write data)
//:   Sends a string or a list of bytes; returns how many went. Waits
//:   until they are all taken. An error if there is no UART1.
//:   > (uart1-write "hello")  =>  5
//
// (uart1-write "text") or (uart1-write '(1 2 3)) -- returns how many
// bytes went out.
//
// BLOCKS until the transmitter has taken them all. Bounded by the
// length at the current baud rate, which at 9600 is about a
// millisecond per byte -- a 32-byte string is 33ms of this process not
// answering messages. Fine at a prompt; see zuart.h's
// z_uart1_write_nb() for the version a port server wants.
static ms_val *zapi_uart1_write(ms_val *args) {

	uint8_t buf[ZAPI_BB_MAX];
	uint32_t n;

	if (!z_uart1_present())
		ms_log(MS_PANIC, "uart1-write: no general-purpose uart1 in this "
			"bitstream (see docs/uart1.md)");

	if (ms_is_nil(args)) ms_log(MS_PANIC, "uart1-write: expected data");

	n = zapi_bytes_in(ms_car(args), buf, ZAPI_BB_MAX, "uart1-write");

	return ms_mk_num((double)z_uart1_write(buf, n));

}

//: (uart1-read)
//: (uart1-read n)
//:   The bytes waiting (up to n, 1-32, default 32), as a list; () if
//:   none. Never waits. An error if there is no UART1.
//:   > (list->str (uart1-read))  =>  "OK"
//
// (uart1-read)    -- up to 32 bytes, as a list. () if nothing waiting.
// (uart1-read n)
//
// NEVER BLOCKS, and returns what is there rather than waiting for `n`.
// A blocking read at a prompt with nothing on the other end would hang
// the REPL with no way out, and the 16550's FIFO is 16 bytes deep so
// there is rarely more to wait for anyway. Call it again.
static ms_val *zapi_uart1_read(ms_val *args) {

	uint8_t buf[ZAPI_BB_MAX];
	int n = ZAPI_BB_MAX;
	uint32_t got;

	if (!z_uart1_present())
		ms_log(MS_PANIC, "uart1-read: no general-purpose uart1 in this "
			"bitstream (see docs/uart1.md)");

	if (!ms_is_nil(args)) {
		n = zapi_arg_int(ms_car(args), "uart1-read");
		if (n < 1 || n > ZAPI_BB_MAX)
			ms_log(MS_PANIC, "uart1-read: want 1..%d bytes", ZAPI_BB_MAX);
	}

	got = z_uart1_read(buf, (uint32_t)n);

	return zapi_bytes_out(buf, got);

}

//: (uart1-ready?)
//:   #t if at least one byte is waiting.
//:   > (uart1-ready?)  =>  #f
//
// (uart1-ready?) -- is there at least one byte waiting?
static ms_val *zapi_uart1_ready(ms_val *args) {
	(void)args;
	return ms_mk_bool(z_uart1_rx_ready());
}

//: (uart1-status)
//:   Errors since the last call, as a list of overrun, framing, parity
//:   and break; () if none.
//:   > (uart1-status)  =>  ()
//
// (uart1-status) -- errors since the last call, as a list of symbols:
// (overrun), (framing), (parity), (break), or () if all is well.
//
// Sticky and cleared by reading, because the 16550's own error bits
// are cleared by any read of its status register and every data read
// goes past it -- an overrun between two (uart1-read) calls would
// otherwise be gone before anyone asked.
//
// OVERRUN MEANS BYTES WERE LOST, silently, from the middle of the
// stream. On a polled receiver at 115200 that is a real possibility:
// one scheduler slice is 15.7 bytes of arrival against a 16-byte FIFO.
// FRAMING usually means the baud rate is wrong rather than the wire
// being bad -- check (uart1-baud-error) first.
static ms_val *zapi_uart1_status(ms_val *args) {

	static const struct { uint32_t bit; const char *name; } names[] = {
		{ Z_UART1_OVERRUN, "overrun" },
		{ Z_UART1_FRAMING, "framing" },
		{ Z_UART1_PARITY,  "parity"  },
		{ Z_UART1_BREAK,   "break"   },
	};

	uint32_t st;
	char buf[64];
	size_t k = 0;
	size_t i;

	(void)args;

	st = z_uart1_status();

	// Built as source text and read back, same as (gamepad) and for
	// the same reason -- see zapi_read_form(). Every character comes
	// from the table above.
	k += (size_t)snprintf(buf + k, sizeof(buf) - k, "'(");
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!(st & names[i].bit)) continue;
		k += (size_t)snprintf(buf + k, sizeof(buf) - k, "%s%s",
			(k > 2) ? " " : "", names[i].name);
	}
	snprintf(buf + k, sizeof(buf) - k, ")");

	return zapi_read_form(buf);

}

// -- Randomness --

//@ Random numbers
//: (random)
//: (random n)
//:   A real from 0 up to 1, or an integer from 0 to n-1 (0 if n is not
//:   positive), from the system's secure generator.
//:   > (random 6)  =>  4
//
// (random)    -- a real in [0, 1)
// (random n)  -- an integer in [0, n), for a positive integer n
//
// Both forms come from the system CSPRNG (sw/common/zrng.h), which is
// seeded from rtl/trng.v's ring oscillators where the bitstream has
// them and from cycle-counter jitter where it doesn't. `(random-secure?)`
// below is how a program tells which it got.
//
// The integer form is rejection sampled inside z_rng_below(), so it is
// uniform rather than `mod n` with its bias toward small values.
//
// The real form divides a 32-bit draw by 2^32. ms numbers are doubles,
// whose 53-bit mantissa holds that exactly, so no precision is lost --
// but only 2^32 distinct values can come out, which is worth knowing
// before using this to sample a continuous distribution finely.
//
// A negative or zero argument returns 0 rather than raising: `(random
// (length lst))` on an empty list is a natural thing to write and a
// panic there would be more annoying than useful.
static ms_val *zapi_random(ms_val *args) {

	int n;

	if (ms_is_nil(args))
		return ms_mk_num((double)z_rng_u32() / 4294967296.0);

	n = zapi_arg_int(ms_car(args), "random");
	if (n <= 0) return ms_mk_num(0);

	return ms_mk_num((double)z_rng_below((uint32_t)n));

}

//: (random-hex n)
//:   n random bytes (at most 256) as 2n hex digits.
//:   > (random-hex 4)  =>  "9f03c2e1"
//
// (random-hex n) -- n random BYTES as a 2n-character lowercase hex
// string.
//
// Bytes rather than characters because the callers that want this want
// a key, a token or a nonce, and those are measured in bytes. Hex
// rather than raw because ms strings are NUL-terminated C strings and
// cannot hold a zero byte.
//
// Capped at 256 bytes per call -- not a security limit, just a bound
// on a single allocation from a heap that repl shares with everything
// else it is running (see kernel.h's stack-tier comment on repl).
static ms_val *zapi_random_hex(ms_val *args) {

	static const char hex[] = "0123456789abcdef";
	uint8_t buf[256];
	char *out;
	int n, i;

	n = zapi_arg_int(ms_car(args), "random-hex");
	if (n <= 0) return ms_mk_str(strdup(""));
	if (n > 256) ms_log(MS_PANIC, "random-hex: at most 256 bytes");

	z_rng_bytes(buf, (uint32_t)n);

	out = malloc(2 * n + 1);
	if (!out) ms_log(MS_PANIC, "random-hex: out of memory");

	for (i = 0; i < n; i++) {
		out[2 * i]     = hex[(buf[i] >> 4) & 0xf];
		out[2 * i + 1] = hex[buf[i] & 0xf];
	}
	out[2 * n] = 0;

	// The buffer held key material a moment ago. Clearing a stack
	// array whose lifetime ends here is close to ceremonial, but it
	// costs nothing and the habit is worth more than the instance.
	memset(buf, 0, sizeof(buf));

	return ms_mk_str(out);

}

//: (random-secure?)
//:   #t if the generator is seeded by working hardware; check before
//:   making keys.
//:   > (random-secure?)  =>  #t
//
// (random-secure?) -- #t if the generator is seeded from a present and
// healthy hardware source, #f if it is running on the fallback.
//
// A program generating anything an attacker will see should check this
// and stop, exactly as sw/apps/net's SSH client does. It is #f on a
// bitstream without `TRNG, and also -- importantly -- on one that HAS
// the hardware but whose oscillators are not oscillating, which is the
// failure a toolchain can introduce without anyone touching the code.
// See docs/trng.md.
static ms_val *zapi_random_secure(ms_val *args) {
	(void)args;
	return ms_mk_bool(z_rng_secure());
}

//: (random-stir "text")
//:   Mixes a string into the generator. Never makes it worse, and never
//:   makes random-secure? true. #t.
//:   > (random-stir "keypress timings")  =>  #t
//
// (random-stir s) -- mix a string into the entropy pool.
//
// For a program that has a source of unpredictability nothing else can
// see -- the timing of a person's keypresses, say. Absorption is
// one-way, so this cannot make the generator worse no matter what is
// passed in, and it never makes `(random-secure?)` true: nothing here
// can measure how much entropy a caller's bytes carried, and assuming
// generously is how a system ends up believing it is seeded when it
// isn't.
static ms_val *zapi_random_stir(ms_val *args) {
	const char *s = zapi_arg_str(ms_car(args), "random-stir");
	z_rng_stir(s, (uint32_t)strlen(s));
	return ms_mk_bool(true);
}

// -- Help: looking things up in /docs/zapi.txt --
//
// The reference is a core file in flash (CORE_FILES, docs/flash_apps.md),
// made by tools/gen_zapi.py from this file's `//:` entries and
// zapi_scheme.txt -- so it lists exactly what this build of repl has.
// The scanning is in zapi_doc.c, testable on the host.

#define ZAPI_DOC_FILE Z_PATH_DOCS_ZAPI

static int zapi_doc_read(void *ctx, void *buf, int max) {
	return fs_read_chunk(*(int *)ctx, buf, max);
}

// Opens the reference, or says why not. -1 if it cannot.
static int zapi_doc_open(void) {
	int h = fs_open_read(ZAPI_DOC_FILE);
	if (h < 0) printf("help: %s is missing\n", ZAPI_DOC_FILE);
	return h;
}

//@ Help
//: (help "name")
//: (help)
//:   Shows a procedure's entry: how to call it, what it does, an
//:   example; #f if there is none. At the prompt, help name does the
//:   same. Alone, says how to look things up.
//:   > (help "ls")  =>  #t
//
// #f, with a word about apropos, for a name with no entry. With no
// argument, the same pointer as repl's own `help` builtin gives.
static ms_val *zapi_help(ms_val *args) {

	if (ms_is_nil(args)) {
		printf("(help \"name\") for one procedure, (apropos \"text\") "
			"to search, page %s for all of them\n", ZAPI_DOC_FILE);
		return ms_mk_bool(true);
	}

	const char *name = zapi_arg_str(ms_car(args), "help");

	int h = zapi_doc_open();
	if (h < 0) return ms_mk_bool(false);
	int n = zdoc_help(name, zapi_doc_read, &h);
	fs_close_handle(h);

	if (!n) printf("help: no entry for %s -- try (apropos \"%s\")\n",
		name, name);
	return ms_mk_bool(n > 0);

}

//: (apropos "text")
//: (apropos)
//:   Lists the procedures whose name or description contains the text,
//:   ignoring case, each with the first line of its description.
//:   Returns how many there are. Alone, or with "", lists them all.
//:   > (apropos "file")  =>  9
static ms_val *zapi_apropos(ms_val *args) {

	const char *text = ms_is_nil(args) ? ""
		: zapi_arg_str(ms_car(args), "apropos");

	int h = zapi_doc_open();
	if (h < 0) return ms_mk_bool(false);
	int n = zdoc_apropos(text, zapi_doc_read, &h);
	fs_close_handle(h);

	return ms_mk_num(n);

}

void zapi_register(void) {
	ms_def_builtin("help", zapi_help);
	ms_def_builtin("apropos", zapi_apropos);
	ms_def_builtin("ls", zapi_ls);
	ms_def_builtin("file-size", zapi_file_size);
	ms_def_builtin("read-file", zapi_read_file);
	ms_def_builtin("write-file", zapi_write_file);
	ms_def_builtin("delete-file", zapi_delete_file);
	ms_def_builtin("win-create", zapi_win_create);
	ms_def_builtin("win-destroy", zapi_win_destroy);
	ms_def_builtin("win-clear", zapi_win_clear);
	ms_def_builtin("button", zapi_button);
	ms_def_builtin("field", zapi_field);
	ms_def_builtin("field-text", zapi_field_text);
	ms_def_builtin("field-set!", zapi_field_set);
	ms_def_builtin("%win-mark", zapi_win_mark);
	//@ Windows and apps
	//: (win-on w handler)
	//:   Makes window w an app's: handler is called with each event, a
	//:   list: (redraw), (key k), (click x y), (button n), (enter n) or
	//:   (close). repl.md shows how.
	//:   > (win-on w (lambda (e) (if (eq? (car e) 'redraw) (show))))
	//
	//@ Output
	//: (newline)
	//:   Starts a new line of output.
	//:   > (begin (display "a") (newline) (display "b"))
	//
	// The Scheme half of win-on: the handlers live in a list in the
	// global environment, which is what keeps them from being
	// collected, and %win-event is what repl.c calls with an event.
	ms_load_string(
		"(define %win-handlers '())"
		"(define (%win-drop w l) (cond ((null? l) '())"
		" ((eqv? (car (car l)) w) (cdr l)) (else (cons (car l) (%win-drop w (cdr l))))))"
		"(define (win-on w h) (set! %win-handlers (cons (cons w h) (%win-drop w %win-handlers)))"
		" (%win-mark w))"
		"(define (%win-event w e) (let ((p (assv w %win-handlers)))"
		" (if (eq? (car e) 'close) (set! %win-handlers (%win-drop w %win-handlers)))"
		" (if p ((cdr p) e))))"
		// R4RS's newline, which ms itself does not have
		"(define (newline) (display \"\\n\"))", ms_global_env);
	ms_def_builtin("line", zapi_line);
	ms_def_builtin("box", zapi_box);
	ms_def_builtin("text", zapi_text);
	ms_def_builtin("getpid", zapi_getpid);
	ms_def_builtin("pid-lookup", zapi_pid_lookup);
	ms_def_builtin("msg-send", zapi_msg_send);
	ms_def_builtin("msg-wait", zapi_msg_wait);
	ms_def_builtin("tget", zapi_tget);
	ms_def_builtin("tput", zapi_tput);
	ms_def_builtin("mkdir", zapi_mkdir);
	ms_def_builtin("touch-file", zapi_touch_file);
	ms_def_builtin("load", zapi_load);
	// `file->str` is upstream ms.c's own name for "whole file as a
	// string" (bi_file_to_str, compiled out under -DLIX along with the
	// rest of its stdio path). Bound to the SAME function read-file
	// already is, rather than a second implementation: code written
	// against either name works, and there's no behavior to keep in
	// sync because there's only one function.
	//@ Files
	//: (file->str "file")
	//:   The same as read-file.
	//:   > (file->str "/ram/a.txt")  =>  "hi"
	ms_def_builtin("file->str", zapi_read_file);
	ms_def_builtin("ps", zapi_ps);
	ms_def_builtin("run", zapi_run);
	ms_def_builtin("kill", zapi_kill);
	ms_def_builtin("uptime", zapi_uptime);
	ms_def_builtin("current-time", zapi_current_time);
	ms_def_builtin("current-date", zapi_current_date);
	ms_def_builtin("free", zapi_free);
	ms_def_builtin("delay-ms", zapi_delay_ms);
	ms_def_builtin("print-console", zapi_print_console);
	ms_def_builtin("df", zapi_df);
	ms_def_builtin("screen-size", zapi_screen_size);
	ms_def_builtin("video-mode", zapi_video_mode);
	ms_def_builtin("game-mode", zapi_game_mode);
	ms_def_builtin("game-view", zapi_game_view);
	ms_def_builtin("game-frame", zapi_game_frame);
	ms_def_builtin("game-wait", zapi_game_wait);
	ms_def_builtin("color-mode", zapi_color_mode);
	ms_def_builtin("palette", zapi_palette);
	ms_def_builtin("color-fill", zapi_color_fill);
	ms_def_builtin("composite-color", zapi_composite_color);
	ms_def_builtin("gamepad", zapi_gamepad);
	ms_def_builtin("gamepad-count", zapi_gamepad_count);
	ms_def_builtin("random", zapi_random);
	ms_def_builtin("random-hex", zapi_random_hex);
	ms_def_builtin("random-secure?", zapi_random_secure);
	ms_def_builtin("random-stir", zapi_random_stir);
	ms_def_builtin("gpio-ports", zapi_gpio_ports);
	ms_def_builtin("gpio-dir", zapi_gpio_dir);
	ms_def_builtin("gpio-out", zapi_gpio_out);
	ms_def_builtin("gpio-in", zapi_gpio_in);
	ms_def_builtin("gpio-mode", zapi_gpio_mode);
	ms_def_builtin("gpio-get", zapi_gpio_get);
	ms_def_builtin("gpio-set", zapi_gpio_set);
	ms_def_builtin("gpio-toggle", zapi_gpio_toggle);
	ms_def_builtin("gpio-od", zapi_gpio_od);
	ms_def_builtin("led", zapi_led);
	ms_def_builtin("leds", zapi_leds);
	ms_def_builtin("i2c-init", zapi_i2c_init);
	ms_def_builtin("i2c-error", zapi_i2c_error);
	ms_def_builtin("i2c-scan", zapi_i2c_scan);
	ms_def_builtin("i2c-recover", zapi_i2c_recover);
	ms_def_builtin("i2c-write", zapi_i2c_write);
	ms_def_builtin("i2c-read", zapi_i2c_read);
	ms_def_builtin("i2c-reg", zapi_i2c_reg);
	ms_def_builtin("i2c-khz", zapi_i2c_khz);
	ms_def_builtin("spi-init", zapi_spi_init);
	ms_def_builtin("spi-select", zapi_spi_select);
	ms_def_builtin("spi-xfer", zapi_spi_xfer);
	ms_def_builtin("uart1?", zapi_uart1_p);
	ms_def_builtin("uart1-open", zapi_uart1_open);
	ms_def_builtin("uart1-close", zapi_uart1_close);
	ms_def_builtin("uart1-baud-error", zapi_uart1_baud_error);
	ms_def_builtin("uart1-write", zapi_uart1_write);
	ms_def_builtin("uart1-read", zapi_uart1_read);
	ms_def_builtin("uart1-ready?", zapi_uart1_ready);
	ms_def_builtin("uart1-status", zapi_uart1_status);
}
