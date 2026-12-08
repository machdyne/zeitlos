/*
 * settings -- system preferences, and the editor for /sys/zeitlos.cfg
 *
 *   > run wm
 *   > run settings            or: run settings time   (a page by name)
 *
 * Categories down the left, each with an icon; the chosen one's settings
 * on the right (docs/settings_app.md):
 *
 *   Display      display colour (system.video.mode), desktop colours
 *                (system.video.desktop_theme)                applied at once
 *   Mouse        pointer speed (system.mouse.speed)           applied at once
 *   Keyboard     layouts (system.keyboard.layouts), Japanese text
 *                (system.font.japanese), the language
 *                (system.language)                 the next key / at once / restart
 *   Date & time  time zone (system.rtc.timezone)              clock, cal, date
 *   Security     password and screen lock                     the flash store
 *   Terminal     what new term windows connect to (apps.term.auto_connect)
 *   Services     what runs at start: the BBS and its zfed node (cron's
 *                at-boot jobs apps.cron.job.fed, .bbs), speech
 *                (system.tts.enabled)        saved; Turn on starts it now
 *   System       what the machine opens with (system.start); the file
 *                itself: what else is in it, Reload
 *
 * -- it edits the FILE, one line at a time --
 *
 * Every change reads /sys/zeitlos.cfg, replaces the one line for the key
 * being changed with z_cfg_text_set() (sw/common/zcfg.h), writes it
 * back and asks the kernel to reload. Every other line -- comments,
 * blank lines, keys this app has never heard of, even lines that are
 * not valid settings -- is copied back byte for byte. That is the whole
 * reason it does not keep its own model of the file and write that out:
 * a model only holds what the app understands, and writing it back is
 * how an editor clobbers everything else.
 *
 * -- keyboard-only --
 *
 * Fully usable with no pointer. The category list has focus at first:
 * Up and Down choose a page, Tab (or Right, or Enter) goes into it. In
 * a page, Tab and Shift+Tab move through its controls and out the far
 * end back to the list; Esc goes back at once; Enter or Space presses
 * a button. Ctrl+PgUp and Ctrl+PgDn change page from anywhere. A
 * settings app you can only reach with a mouse is exactly the wrong
 * thing to have on a machine whose pointer might be the thing you are
 * trying to fix.
 *
 * -- applying immediately --
 *
 * Choosing a display colour applies it there and then and saves it;
 * there is no OK button. For a setting whose entire effect is visible
 * the instant it changes, a confirmation step asks the user to commit
 * to something they can already see.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "../../common/zeitlos.h"
#include "../../common/zi18n.h"
#include "../../common/zlangs.h"
#include "../../common/zsoc.h"
#include "../../common/zwm.h"
#include "../../common/zwin.h"
#include "../../common/zgfx.h"
#include "../../common/zfont.h"
#include "../../common/zkbd.h"
#include "../../common/zjfont.h"		// Z_JFONT_NAME
#include "../../common/zwidget.h"
#include "../../common/zdialog.h"
#include "../../common/zfsapp.h"
#include "../../common/zcfg.h"
#include "../../common/zrtc.h"		// the city table, z_tz_parse(), the clock
#include "../../common/zauth.h"		// the password and screen lock: docs/security.md
#include "../../common/zpaths.h"
#include "../../common/zaccent.h"	// the desktop colour themes
#include "../../common/zpointer.h"	// pointer speed
#include "../../common/zbt.h"		// Bluetooth: bt0's requests (docs/bluetooth.md)
#include "../../common/zkv.h"		// the BBS's at-boot jobs, for cron (Services)

// Fixed size, not resizable: a preferences panel has no content to
// reveal.
#define WIN_W   420
#define WIN_H   300

static z_win_t win;
static z_dialog_ctx_t dlg;

#define MARGIN      8
#define LINE_H      (z_font_5x8.h + 2)
#define BTN_H       16
#define EDIT_W      44
#define EDIT_H      14
#define GAP         4	// at least 2px, for the focus ring
#define STEP_W      18	// the < and > buttons
#define PW_BTN_W    48

// -- the categories --

enum { P_DISPLAY, P_SOUND, P_MOUSE, P_KEYBOARD, P_BT, P_LANG, P_TIME, P_SECURITY, P_TERMINAL, P_SERVICES, P_SYSTEM, P_COUNT };

#define SB_W        104		// the category list
#define SB_ROW_H    24
#define PX          (SB_W + MARGIN)	// where a page begins

typedef struct {
	const char	*label;
	const char	*name;			// for `run settings NAME`
	const char	*note;			// under the page's title: when and where it applies
	const char	*art[16];		// the icon, '#' for ink
} page_t;

static const page_t pages[P_COUNT] = {
	{ "Display", "display", "Applied at once, and saved", {
		"................", ".##############.", ".#............#.", ".#.##########.#.",
		".#.#........#.#.", ".#.#........#.#.", ".#.#........#.#.", ".#.#........#.#.",
		".#.##########.#.", ".#............#.", ".##############.", ".......##.......",
		".......##.......", "....########....", "................", "................" } },
	{ "Sound", "sound", "Applied at once, and saved", {
		"................", ".......#........", "......##........", ".....#.#....#...",
		"....#..#.....#..", "####...#..#...#.", "#......#...#..#.", "#......#...#..#.",
		"#......#...#..#.", "#......#...#..#.", "####...#..#...#.", "....#..#.....#..",
		".....#.#....#...", "......##........", ".......#........", "................" } },
	{ "Mouse", "mouse", "Applied at once, and saved", {
		".......#........", ".......#........", ".....######.....", "....#...#..#....",
		"...#....#...#...", "...#....#...#...", "...#....#...#...", "...##########...",
		"...#........#...", "...#........#...", "...#........#...", "...#........#...",
		"...#........#...", "....#......#....", ".....######.....", "................" } },
	{ "Keyboard", "keyboard", "Saved; used from the next key", {
		"................", "................", "................", "################",
		"#..............#", "#.##.##.##.##..#", "#..............#", "#.##.##.##.##..#",
		"#..............#", "#.##.######.##.#", "#..............#", "################",
		"................", "................", "................", "................" } },
	{ "Bluetooth", "bluetooth", "Keyboards and mice, through a USB dongle", {
		"................", ".......##.......", ".......#.#......", ".......#..#.....",
		"...#...#...#....", "....#..#..#.....", ".....#.#.#......", "......###.......",
		"......###.......", ".....#.#.#......", "....#..#..#.....", "...#...#...#....",
		".......#..#.....", ".......#.#......", ".......##.......", "................" } },
	{ "Language", "language", "Saved; used from the next start", {
		"................", ".....######.....", "...##..##..##...", "..#...#..#...#..",
		".#....#..#....#.", ".##############.", "#.....#..#.....#", "#.....#..#.....#",
		"#.....#..#.....#", "#.....#..#.....#", ".##############.", ".#....#..#....#.",
		"..#...#..#...#..", "...##..##..##...", ".....######.....", "................" } },
	{ "Date & time", "time", "Used by clock, cal and date", {
		".....######.....", "...##......##...", "..#....#.....#..", ".#.....#......#.",
		".#.....#......#.", "#......#.......#", "#......#.......#", "#......#####...#",
		"#..............#", "#..............#", ".#............#.", ".#............#.",
		"..#..........#..", "...##......##...", ".....######.....", "................" } },
	{ "Security", "security", "Kept in the flash, not in the file", {
		"................", ".....######.....", "....##....##....", "....#......#....",
		"....#......#....", "....#......#....", "..############..", "..############..",
		"..#####..#####..", "..####....####..", "..#####..#####..", "..######.#####..",
		"..######.#####..", "..############..", "..############..", "................" } },
	{ "Terminal", "terminal", "Used by new term windows", {
		"################", "#..............#", "################", "#..............#",
		"#.##...........#", "#..##..........#", "#...##.........#", "#..##..........#",
		"#.##...######..#", "#..............#", "#..............#", "################",
		"................", "................", "................", "................" } },
	{ "Services", "services", "What runs at start", {
		"................", ".######..######.", ".#....#..#....#.", ".#.##.#..#.##.#.",
		".#....#..#....#.", ".######..######.", "................", "................",
		".######..######.", ".#....#..#....#.", ".#.##.#..#.##.#.", ".#....#..#....#.",
		".######..######.", "................", "................", "................" } },
	{ "System", "system", "What it opens with, and the settings file", {
		"................", "...##########...", "...#.......#.#..", "...#.......#..#.",
		"...#.......####.", "...#..........#.", "...#.######...#.", "...#..........#.",
		"...#.######...#.", "...#..........#.", "...#.######...#.", "...#..........#.",
		"...#.####.....#.", "...#..........#.", "...############.", "................" } },
};

static uint8_t icons[P_COUNT][32];	// pages[].art, as 16x16 bitmaps

static int page = P_DISPLAY;
static bool sidebar_focus = true;	// keyboard focus: the category list, or the page

// -- controls --
//
// One array, in page order, and a widget set over each page's slice of
// it: a page's set draws and hit-tests only its own controls. A
// control's index here is its name everywhere else (activate()).

#define GROUP_VIDEO 1
#define GROUP_RES   2

static const uint32_t video_modes[] = {
	Z_VIDEO_MODE_WHITE, Z_VIDEO_MODE_AMBER, Z_VIDEO_MODE_GREEN, Z_VIDEO_MODE_PAPER,
};
static const char *video_labels[] = { "White", "Amber", "Green", "Paper" };
#define MODE_COUNT 4

enum {
	// Display: the four modes are 0..3, then the screen's resolutions
	// (the desktop colours are a list, not widgets)
	W_RES0 = MODE_COUNT,
	W_RES_LAST = W_RES0 + Z_VMODE_COUNT - 1,
	// Sound
	W_TOGGLE_HDMI,
	// Mouse
	W_SPEED_PREV,
	W_SPEED_NEXT,
	// Keyboard
	W_EDIT_KBD,
	W_TOGGLE_JA,
	// Bluetooth (and its list of devices)
	W_BT_SEARCH,
	W_BT_PAIR,
	W_BT_CONNECT,
	W_BT_FORGET,
	// Language (and its list)
	W_SET_LANG,
	// Date & time (and the list, which is not a widget)
	W_SET_TZ,
	// Security
	W_PW_SET,
	W_PW_REMOVE,
	W_LOCK_EDIT,
	// Terminal
	W_EDIT_TERM,
	// Services
	W_SVC0,
	W_SVC_LAST = W_SVC0 + 1,
	// System
	W_EDIT_START,
	W_RELOAD,
	W_COUNT
};

// Each page's first control; the next page's first ends it.
static const int page_first[P_COUNT + 1] = {
	0, W_TOGGLE_HDMI, W_SPEED_PREV, W_EDIT_KBD, W_BT_SEARCH, W_SET_LANG, W_SET_TZ, W_PW_SET, W_EDIT_TERM, W_SVC0, W_EDIT_START, W_COUNT,
};

static z_widget_t widgets[W_COUNT];
static z_widget_set_t psets[P_COUNT];
static z_widget_set_t *ws = &psets[P_DISPLAY];	// the shown page's

// -- desktop colour: off, or one of zaccent.h's themes --
//
// A list of Off and the themes, each saved at once as it is selected,
// as the display colours are: a colour scheme is judged by looking
// at it. Choosing one writes system.video.desktop_theme (the default,
// phosphor, as no line at all), turns desktop colour on, and removes any
// custom desktop_accents/desktop_base -- otherwise they would go on
// overriding what was chosen and the panel would seem to do nothing.
static bool can_theme;			// an eight-plane board with the colour window
static bool colour_on;			// system.video.desktop_colour
static int theme_idx;			// z_accent_themes, 0 for an unknown name
static bool theme_in_file, theme_custom;

// True if this bitstream can change the display mode. Probed once --
// see z_video_mode_present() in zsoc.h.
static bool can_set_video;

// -- sound over HDMI (docs/ddmi_audio.md) --
//
// system.video.ddmi_audio: data islands on the DDMI output -- the sound,
// and the InfoFrames that tell a TV what the picture is. A switch that
// acts at once (socctl's DDMI EN, from the next frame) and is saved, so
// the kernel sets it again at boot. Only on a bitstream with
// GPU_DDMI_AUDIO; elsewhere the row says so and the button is off.
static bool can_hdmi;			// z_ddmi_audio_available()
static bool hdmi_sound;			// ... and the audio block: there is sound to send
static bool hdmi_in_file;

// -- what the preference rows show --

typedef struct {
	const char	*key;
	const char	*title;
	int			widget;
	char		value[Z_CFG_VAL_MAX];
	bool		in_file;
} pref_t;

// -- what runs at start (docs/settings_app.md, "Services") --
//
// A switch each, saved at once. Turning one on also starts it now, if
// it is not running; turning one off leaves it running until the next
// start (stopping a BBS with callers on it is not a settings app's
// call).
//
// The BBS starts at boot as two of cron's jobs in the flash key/value
// store -- apps.cron.job.fed "at boot fed", apps.cron.job.bbs "at boot
// bbs" (docs/cron.md) -- so init needs nothing new: it starts cron when
// a job exists. Speech is system.tts.enabled, which init reads. netserve
// is shown, not switched: init starts it whenever a port is set
// (netsettings).
typedef struct {
	const char	*title;
	const char	*app;			// what to start
	const char	*running;		// its registered name, when it runs
} svc_t;

#define SVC_COUNT 2
static const svc_t svcs[SVC_COUNT] = {
	{ "BBS, with its zfed node (bbs, fed)", "bbs", "bbs0" },
	{ "Speech (tts)", "tts", "tts0" },
};
static bool svc_on[SVC_COUNT];
static bool netserve_set;		// an SSH, telnet or HTTP port is set: netserve starts

static pref_t prefs[] = {
	{ "apps.term.auto_connect", "New terminal windows connect to", W_EDIT_TERM, "", false },
	{ "system.keyboard.layouts", "Keyboard layouts", W_EDIT_KBD, "", false },
	{ "system.font.japanese", "Japanese text", W_TOGGLE_JA, "", false },
	{ "system.start", "Opens at start", W_EDIT_START, "", false },
};

// -- the language (docs/i18n.md) --
//
// A list of English and the languages whose catalogs the card has
// (the "lang" set), each saved at once as it is selected; it takes effect at the next start,
// because every app reads system.language once, as it starts. The
// names are each language's own, in UTF-8: drawn with jfont's glyphs
// when it is running, and the English name beside them for when not.
#define langs z_lang_names
#define LANG_COUNT Z_LANG_NAME_COUNT
static bool lang_avail[LANG_COUNT];
static int lang_idx;
static bool lang_in_file;
static bool lang_live;		// jfont started for it: new windows have it now
static int lang_rows[LANG_COUNT], lang_nrows;	// the list's rows: langs[] indexes
static z_listbox_t lang_list, theme_list;

static const char *lang_label(void *user, int row) {
	static char b[48];
	(void)user;
	int i = lang_rows[row];
	if (!strcmp(langs[i].own, langs[i].english)) return langs[i].own;
	snprintf(b, sizeof b, "%s -- %s", langs[i].own, langs[i].english);
	return b;
}

// The Japanese font switch -- defined with its button, further down.
static void set_svc_labels(void);
static bool japanese_on(void);
static void set_japanese_label(void);
static void set_hdmi_label(void);
#define PREF_COUNT (int)(sizeof(prefs) / sizeof(prefs[0]))

static int other_keys;			// settings in the file this app does not show
static char status[64];
static bool status_is_hint;		// status holds the "selected -- Set" hint

// -- pointer speed (zpointer.h): "< >" through Z_POINTER_LEVELS, each
// about a fifth faster than the last, applied and saved at once, as the
// colours are: a speed is judged by moving the mouse. The kernel applies
// the saved value at boot (sw/os/cfg.c).
static bool can_speed;			// a HID port with the speed register (zpointer.h)
static int speed_idx = Z_POINTER_LEVEL_NORMAL;
static bool speed_in_file;

// where things are on the page shown (layout())
static int y_page, y_status, tz_rows;

// -- security: the password and the screen lock (docs/security.md) --
//
// Not in /sys/zeitlos.cfg: the kernel keeps them in the flash key/value
// store, so they hold with no card, and it changes them only when
// given the current password (Z_SYS_AUTH, zauth.h).
static z_auth_status_t auth;
static bool auth_ok;			// the kernel answered: it has Z_SYS_AUTH
static void read_auth(void);		// with read_values()

// -- the time zone list --
//
// Row 0 is UTC, then every city in z_tz_cities, then the whole-hour
// offsets UTC-12..UTC+14 for anywhere not listed. A fixed offset with
// minutes (UTC+5:30 set by hand in the file) has no row; the list then
// shows no selection and the line above it shows the value.

#define TZ_OFFSET_MIN   -12
#define TZ_OFFSET_MAX    14
#define TZ_OFFSETS      (TZ_OFFSET_MAX - TZ_OFFSET_MIN)	// excluding 0
#define TZ_ITEMS        (1 + z_tz_city_count + TZ_OFFSETS)

static z_listbox_t tz_list;

// -- Bluetooth (docs/bluetooth.md) --
//
// The page is a client of bt0, as `bt` typed in a shell is: requests
// as lines (zbt.h), answers as text. Its picture of things comes from
// `bt state`, asked every second or so while the page is shown, so it
// follows keyboards connecting and going by themselves; a search, a
// pairing and the buttons' actions are requests of their own, each
// answered when done. A pairing's passkey comes before its answer, as a
// line marked "more", and is shown large until the pairing ends.
//
// bt is a card app, started by usbx when a dongle is plugged in; if it
// is on the card and not running, the page starts it.

#define BT_ROWS_MAX 32
#define BT_TAG_STATE  0x62740001u
#define BT_TAG_SCAN   0x62740002u
#define BT_TAG_PAIR   0x62740003u
#define BT_TAG_ACT    0x62740004u

typedef struct {
	char	addr[18];
	uint8_t	paired, le, link;		// link: 0 none, 1 connecting, 2 connected
	int8_t	rssi;
	char	kind[16];
	char	name[33];
} bt_row_t;

static bt_row_t bt_rows[BT_ROWS_MAX];
static int bt_nrows;
static char bt_state[12] = "";		// bt state's: none, nousb, starting, ready, failed; ours: nobt, wait
static char bt_ctl[96];				// the controller, as `bt state` says it
static char bt_busy[10] = "idle";
static char bt_passkey[64];			// while a pairing shows one
static uint32_t bt_asked_at;
static bool bt_state_out;			// a state request awaits its answer
static bool bt_started;			// the page started bt itself
static bool bt_scan_out, bt_pair_out;
static z_listbox_t bt_list;

static void bt_update_buttons(void);
static void repaint(void);
static void set_status(const char *s);

// Milliseconds since boot, from the tick count.
static uint32_t bt_ms(void) { return (uint32_t)((uint64_t)z_uptime_ticks() * 1000u / Z_TICK_HZ); }

// The list on the page shown, or NULL: the zones, the languages, or
// the desktop colours (where the board has them).
static z_listbox_t *page_list(void) {
	if (page == P_TIME) return &tz_list;
	if (page == P_LANG) return &lang_list;
	if (page == P_DISPLAY && can_theme) return &theme_list;
	if (page == P_BT) return &bt_list;
	return NULL;
}

// Off, then the themes, by the names settings shows.
static const char *theme_label(void *user, int row) {
	(void)user;
	return row == 0 ? "Off" : z_accent_theme_names[row - 1];
}
static bool list_focus;			// keyboard focus is on the list (Date & time)

static char tz_value[Z_CFG_VAL_MAX];
static bool tz_in_file;

// The whole-hour offset shown at row `i`, for i past the cities.
static int tz_row_hours(int i) {
	int h = TZ_OFFSET_MIN + (i - 1 - z_tz_city_count);
	return h >= 0 ? h + 1 : h;		// skip 0, which is row 0 ("UTC")
}

// What saving row `i` writes to the file.
static void tz_row_value(int i, char *out, int n) {
	if (i <= 0) snprintf(out, (size_t)n, "UTC");
	else if (i <= z_tz_city_count) snprintf(out, (size_t)n, "%s", z_tz_cities[i - 1].city);
	else z_tz_format_offset(tz_row_hours(i) * 60, out, n);
}

static const char *tz_label(void *user, int i) {

	static char buf[64];
	char off[Z_TZ_NAME_MAX];

	(void)user;

	if (i == 0) return "UTC";

	if (i <= z_tz_city_count) {
		const z_tz_city_t *c = &z_tz_cities[i - 1];
		z_tz_format_offset(c->std_min, off, sizeof(off));
		snprintf(buf, sizeof(buf), "%-14s %-9s%s", c->city, off,
			c->dst != Z_DST_NONE ? "  summer +1" : "");
		return buf;
	}

	z_tz_format_offset(tz_row_hours(i) * 60, buf, sizeof(buf));
	return buf;

}

// The row for a configured value, or -1.
static int tz_row_for(const char *value) {

	z_tz_t tz;

	if (!z_tz_parse(value, &tz)) return -1;

	if (tz.city) return 1 + (int)(tz.city - z_tz_cities);
	if (tz.std_off == 0) return 0;
	if (tz.std_off % 3600) return -1;

	int h = tz.std_off / 3600;
	if (h < TZ_OFFSET_MIN || h > TZ_OFFSET_MAX) return -1;
	return 1 + z_tz_city_count + (h < 0 ? h - TZ_OFFSET_MIN : h - TZ_OFFSET_MIN - 1);

}

static void zone_selection_changed(void);

static const char *bt_label(void *user, int row) {
	static char b[80];
	const bt_row_t *r = &bt_rows[row];
	char st[24];
	(void)user;
	if (r->paired)
		snprintf(st, sizeof st, "%s", r->link == 2 ? "connected" : r->link ? "connecting" : "paired");
	else if (r->rssi != 127)
		snprintf(st, sizeof st, "%d dBm", r->rssi);
	else st[0] = 0;
	snprintf(b, sizeof b, "%-22.22s %-2s %-14.14s %s", r->name[0] ? r->name : r->addr,
		r->le ? "LE" : "", r->kind, st);
	return b;
}

// A line to bt0. Each kind of request has its own buffer: the message
// carries a pointer, and bt reads it when it gets to it.
static bool bt_send(uint32_t tag, const char *line) {
	static char buf[4][Z_BT_LINE_MAX];
	static z_blob_t blob[4];
	uint32_t pid;
	int i = (int)(tag - BT_TAG_STATE) & 3;
	z_obj_t o;
	if (!z_pid_lookup(Z_BT_SERVICE, &pid)) return false;
	snprintf(buf[i], sizeof buf[i], "%s", line);
	blob[i].data = (uint8_t *)buf[i];
	blob[i].len = (uint32_t)strlen(buf[i]);
	o.type = Z_BLOB;
	o.val.ptr = &blob[i];
	return z_msg_new_send(pid, Z_BT_REQ, tag, o) == Z_OK;
}

// The selected row, or NULL.
static const bt_row_t *bt_selected(void) {
	int r = z_listbox_selected(&bt_list);
	return r >= 0 && r < bt_nrows ? &bt_rows[r] : NULL;
}

// One field of a tab-separated line, into out; the rest after it.
static const char *bt_field(const char *p, char *out, int n) {
	int k = 0;
	while (*p && *p != '\t' && *p != '\n') { if (k < n - 1) out[k++] = *p; p++; }
	out[k] = 0;
	return *p == '\t' ? p + 1 : p;
}

// `bt state`'s answer, into the page.
static void bt_take_state(const char *t, uint32_t len) {
	char line[200], f[48], sel[18] = "";
	const bt_row_t *was = bt_selected();
	uint32_t at = 0;
	if (was) snprintf(sel, sizeof sel, "%s", was->addr);
	bt_nrows = 0;
	while (at < len) {
		int k = 0;
		while (at < len && t[at] != '\n') { if (k < (int)sizeof line - 1) line[k++] = t[at]; at++; }
		line[k] = 0;
		at++;
		const char *p = bt_field(line, f, sizeof f);
		if (!strcmp(f, "C")) {
			char addr[18], ver[8], le[4], sc[4], name[48];
			p = bt_field(p, bt_state, sizeof bt_state);
			p = bt_field(p, addr, sizeof addr);
			p = bt_field(p, ver, sizeof ver);
			p = bt_field(p, le, sizeof le);
			p = bt_field(p, sc, sizeof sc);
			p = bt_field(p, name, sizeof name);
			bt_field(p, bt_busy, sizeof bt_busy);
			snprintf(bt_ctl, sizeof bt_ctl, "%.30s%sBluetooth %s%s", name, name[0] ? ", " : "",
				ver, le[0] == '1' ? (sc[0] == '1' ? ", LE Secure Connections" : ", LE") : "");
		} else if ((!strcmp(f, "B") || !strcmp(f, "S")) && bt_nrows < BT_ROWS_MAX) {
			bt_row_t *r = &bt_rows[bt_nrows];
			char v[12];
			memset(r, 0, sizeof *r);
			r->paired = f[0] == 'B';
			r->rssi = 127;
			p = bt_field(p, r->addr, sizeof r->addr);
			p = bt_field(p, v, sizeof v); r->le = v[0] == '1';
			if (r->paired) {
				p = bt_field(p, r->kind, sizeof r->kind);
				p = bt_field(p, v, sizeof v); r->link = (uint8_t)atoi(v);
			} else {
				p = bt_field(p, v, sizeof v);			// address type
				p = bt_field(p, v, sizeof v); r->rssi = (int8_t)atoi(v);
				p = bt_field(p, r->kind, sizeof r->kind);
			}
			bt_field(p, r->name, sizeof r->name);
			bt_nrows++;
		}
	}
	z_listbox_set_items(&bt_list, bt_nrows, bt_label, NULL);
	for (int i = 0; i < bt_nrows; i++)
		if (sel[0] && !strcmp(bt_rows[i].addr, sel)) z_listbox_select(&bt_list, i);
	if (z_listbox_selected(&bt_list) < 0 && bt_nrows) z_listbox_select(&bt_list, 0);
}

// What the Dongle row says, when there is no controller to describe.
static const char *bt_why_not(void) {
	if (!strcmp(bt_state, "nobt")) return "needs bt and usbx on the card (the Base set)";
	if (!strcmp(bt_state, "wait") || !bt_state[0]) return "asking bt...";
	if (!strcmp(bt_state, "nousb")) return "the USB driver has no Bluetooth: usbx must be on the card";
	if (!strcmp(bt_state, "none")) return "none: no USB dongle, and no ESP32 with Bluetooth";
	if (!strcmp(bt_state, "starting")) return "starting...";
	if (!strcmp(bt_state, "failed")) return "it does not answer -- unplug it and plug it in again";
	return NULL;
}

static void bt_redraw(void) {
	if (page != P_BT) return;
	repaint();
}

// While the page is shown: bt running (started if it is on the card),
// and its state asked again every second.
static void bt_poll(void) {
	uint32_t pid, t = bt_ms();
	if (page != P_BT) return;
	if (!z_pid_lookup(Z_BT_SERVICE, &pid)) {
		if (!bt_started && z_exec_exists("bt")) {
			bt_started = true;
			z_proc_run("bt");
			snprintf(bt_state, sizeof bt_state, "wait");
		} else if (!bt_started) {
			if (strcmp(bt_state, "nobt")) {
				snprintf(bt_state, sizeof bt_state, "nobt");
				bt_nrows = 0;
				z_listbox_set_items(&bt_list, 0, bt_label, NULL);
				bt_update_buttons();
				bt_redraw();
			}
		}
		bt_state_out = false;
		return;
	}
	if (bt_state_out && t - bt_asked_at < 3000) return;
	if (t - bt_asked_at < 1000 && bt_asked_at) return;
	bt_asked_at = t;
	bt_state_out = bt_send(BT_TAG_STATE, "state");
}

static void bt_ask_now(void) {
	bt_asked_at = 0;
	bt_state_out = false;
	bt_poll();
}

static void bt_update_buttons(void) {
	const bt_row_t *r = bt_selected();
	bool ready = !strcmp(bt_state, "ready"), idle = !strcmp(bt_busy, "idle");
	bool scanning = !strcmp(bt_busy, "scan"), pairing = !strcmp(bt_busy, "pair");
	z_widget_t *w;

	w = &widgets[W_BT_SEARCH];
	w->label = scanning ? "Stop" : "Search";
	w->enabled = ready && (idle || scanning);
	w = &widgets[W_BT_PAIR];
	w->label = pairing ? "Cancel" : "Pair";
	w->enabled = ready && (pairing || (idle && r && !r->paired));
	w = &widgets[W_BT_CONNECT];
	w->label = r && r->paired && r->link ? "Disconnect" : "Connect";
	w->enabled = ready && idle && r && r->paired;
	w = &widgets[W_BT_FORGET];
	w->enabled = ready && idle && r && r->paired;
	for (int i = W_BT_SEARCH; i <= W_BT_FORGET; i++) widgets[i].dirty = true;
}

// Our request's answer (or a pairing's line before it).
static void bt_reply(const z_msg_t *m) {
	const z_bt_rep_t *r = (const z_bt_rep_t *)z_blob_data(&m->obj);
	uint32_t n = z_blob_len(&m->obj);
	const char *t;
	char first[64];
	int k;
	if (!r || n < sizeof *r || r->len > n - sizeof *r) return;
	t = (const char *)(r + 1);
	for (k = 0; k < (int)r->len && k < (int)sizeof first - 1 && t[k] != '\n'; k++) first[k] = t[k];
	first[k] = 0;
	switch (m->tag) {
	case BT_TAG_STATE:
		bt_state_out = false;
		bt_take_state(t, r->len);
		break;
	case BT_TAG_SCAN:
		bt_scan_out = false;
		set_status(r->result ? first : "search done");
		bt_ask_now();
		break;
	case BT_TAG_PAIR:
		if (r->flags & Z_BT_REP_MORE) {
			if (!strncmp(first, "type ", 5)) {
				snprintf(bt_passkey, sizeof bt_passkey, "%s", first);
				bt_passkey[0] = 'T';
			}
			else set_status(first);
		} else {
			bt_pair_out = false;
			bt_passkey[0] = 0;
			set_status(first);
			bt_ask_now();
		}
		break;
	case BT_TAG_ACT:
		set_status(first);
		bt_ask_now();
		break;
	default:
		return;
	}
	bt_update_buttons();
	bt_redraw();
}

static void bt_action(int idx) {
	const bt_row_t *r = bt_selected();
	char line[48];
	if (idx == W_BT_SEARCH) {
		if (!strcmp(bt_busy, "scan")) { bt_send(BT_TAG_ACT, "cancel"); return; }
		if (bt_send(BT_TAG_SCAN, "scan 5")) {
			bt_scan_out = true;
			snprintf(bt_busy, sizeof bt_busy, "scan");
			set_status("searching -- put the keyboard or mouse in pairing mode");
		}
	} else if (idx == W_BT_PAIR) {
		if (!strcmp(bt_busy, "pair")) { bt_send(BT_TAG_ACT, "cancel"); return; }
		if (!r || r->paired) return;
		snprintf(line, sizeof line, "pair %s", r->addr);
		if (bt_send(BT_TAG_PAIR, line)) {
			bt_pair_out = true;
			snprintf(bt_busy, sizeof bt_busy, "pair");
			set_status("pairing...");
		}
	} else if (idx == W_BT_CONNECT) {
		if (!r || !r->paired) return;
		snprintf(line, sizeof line, "%s %s", r->link ? "disconnect" : "connect", r->addr);
		if (bt_send(r->link ? BT_TAG_ACT : BT_TAG_PAIR, line)) {
			if (!r->link) { bt_pair_out = true; snprintf(bt_busy, sizeof bt_busy, "connect"); }
			set_status(r->link ? "disconnecting" : "connecting...");
		}
	} else if (idx == W_BT_FORGET) {
		if (!r || !r->paired) return;
		snprintf(line, sizeof line, "forget %s", r->addr);
		bt_send(BT_TAG_ACT, line);
	}
	bt_update_buttons();
	bt_redraw();
}

// -- reading --

static void read_values(void) {

	char k[Z_CFG_KEY_MAX], v[Z_CFG_VAL_MAX];

	for (int i = 0; i < PREF_COUNT; i++)
		prefs[i].in_file = z_cfg_get(prefs[i].key, prefs[i].value,
			sizeof(prefs[i].value));

	tz_in_file = z_cfg_get("system.rtc.timezone", tz_value, sizeof(tz_value));
	if (!tz_in_file) snprintf(tz_value, sizeof(tz_value), "UTC");

	colour_on = z_cfg_get_bool("system.video.desktop_colour", true);
	theme_in_file = z_cfg_get("system.video.desktop_theme", v, sizeof(v));
	theme_idx = z_accent_theme_find(v);
	if (theme_idx < 0) theme_idx = 0;
	theme_custom = z_cfg_get("system.video.desktop_accents", v, sizeof(v)) ||
		z_cfg_get("system.video.desktop_base", v, sizeof(v));
	speed_in_file = z_cfg_get("system.mouse.speed", v, sizeof(v));
	speed_idx = z_pointer_level_of(z_cfg_get_int("system.mouse.speed", 16));
	widgets[W_SPEED_PREV].enabled = can_speed && speed_idx > 0;
	widgets[W_SPEED_NEXT].enabled = can_speed && speed_idx < Z_POINTER_LEVELS - 1;
	set_japanese_label();
	{
		char jb[32];
		uint32_t jl;
		svc_on[0] = z_kv_get("apps.cron.job.bbs", jb, sizeof(jb), &jl) == Z_KV_OK;
	}
	svc_on[1] = z_cfg_get_bool("system.tts.enabled", false);
	netserve_set = false;
	{
		static const char *const nk[] = { "apps.netserve.ssh", "apps.netserve.telnet", "apps.netserve.http" };
		for (int i = 0; i < 3; i++)
			if (z_cfg_get(nk[i], v, sizeof(v)) && v[0] && strcmp(v, "off") && strcmp(v, "no")) netserve_set = true;
	}
	set_svc_labels();
	hdmi_in_file = z_cfg_get("system.video.ddmi_audio", v, sizeof(v));
	set_hdmi_label();
	{
		char lv[16];
		lang_in_file = z_cfg_get("system.language", lv, sizeof lv) && lv[0];
		if (!lang_in_file) strcpy(lv, "en");
		lang_idx = 0;
		for (int i = 0; i < LANG_COUNT; i++) {
			lang_avail[i] = z_lang_on_card(i);
			if (!strcmp(lv, langs[i].code)) lang_idx = i;
		}
		lang_avail[lang_idx] = true;
		lang_nrows = 0;
		for (int i = 0; i < LANG_COUNT; i++)
			if (lang_avail[i]) lang_rows[lang_nrows++] = i;
		z_listbox_set_items(&lang_list, lang_nrows, lang_label, NULL);
		for (int r = 0; r < lang_nrows; r++)
			if (lang_rows[r] == lang_idx) z_listbox_select(&lang_list, r);
	}
	z_listbox_select(&theme_list, colour_on ? 1 + theme_idx : 0);
	read_auth();
	z_listbox_select(&tz_list, tz_row_for(tz_value));
	zone_selection_changed();

	// Counted so the panel can say they exist and are being kept --
	// otherwise a person who put something else in the file has no way
	// to tell from here that this app will not throw it away.
	other_keys = 0;
	for (uint32_t i = 0; z_cfg_entry(i, k, sizeof(k), v, sizeof(v)); i++) {
		bool shown = !strcmp(k, "system.video.mode") ||
			!strcmp(k, "system.video.ddmi_audio") ||
			!strcmp(k, "system.mouse.speed") ||
			!strcmp(k, "system.rtc.timezone") ||
			!strncmp(k, "system.video.desktop_", 21);
		for (int j = 0; j < PREF_COUNT; j++)
			if (!strcmp(k, prefs[j].key)) shown = true;
		if (!shown) other_keys++;
	}

}

static void read_auth(void) {
	auth_ok = z_auth_status(&auth) == Z_AUTH_OK;
	if (!auth_ok) memset(&auth, 0, sizeof(auth));
	bool w = auth_ok && (auth.flags & Z_AUTH_WRITABLE);
	bool has = (auth.flags & Z_AUTH_HAS_PASSWORD) != 0;
	widgets[W_PW_SET].label = has ? "Change" : "Set";
	widgets[W_PW_SET].enabled = w;
	widgets[W_PW_REMOVE].enabled = w && has;
	widgets[W_LOCK_EDIT].enabled = w;
}

// -- the screen's resolution (docs/screen_modes.md) --
//
// A button for each mode this machine has; choosing one asks wm
// (z_screen_set_mode()), which switches and asks whether to keep it --
// fifteen seconds without an answer and it goes back. Ctrl+Super+Esc
// does the same from anywhere. wm remembers the mode kept.
static uint32_t res_avail;
static const char *res_labels[Z_VMODE_COUNT] = { "640x480", "800x600", "1024x768", "1280x720",
	"800x480", "1280x800", "1920x1080" };
// The resolutions go four to a row: one row, or two where the machine
// has more than four (the 45F boards).
static int res_rows = 1;

// A resolution asked for, while wm's question about it is open:
// res_trial is the mode (-1: none), res_asked set once the question has
// frozen this window. The question gone (the window thawed), the
// status line's "Keep...?" is stale and goes; a Z_WM_SCREEN to another
// mode right after (res_back_by) is wm going back, and says so.
static int res_trial = -1;
static bool res_asked;
static uint32_t res_back_by;

static void select_current_res(void) {
	z_widget_select(&psets[P_DISPLAY], W_RES0 + (int)z_vmode_get());
}

static void select_current_mode(void) {

	uint32_t now = z_video_get_mode();

	for (int i = 0; i < MODE_COUNT; i++) {
		if (video_modes[i] == now) {
			z_widget_select(&psets[P_DISPLAY], i);
			break;
		}
	}

}

// -- layout --
//
// Every page's controls are placed at once; a page draws and hit-tests
// only its own (psets[]), so they may overlap from page to page.

static int page_w(void) { return z_win_content_w(&win) - PX - MARGIN; }
static int right_x(int w) { return PX + page_w() - w; }

// A setting's row: its title at y, its value a line below, its
// buttons at the right of the title line.
#define ROW_H       (2 * LINE_H + 10)

static void place(int idx, int x, int y, int w, int h) {
	widgets[idx].x = (int16_t)x;
	widgets[idx].y = (int16_t)y;
	widgets[idx].w = (int16_t)w;
	widgets[idx].h = (int16_t)h;
}

static void layout(void) {

	int cw = z_win_content_w(&win), ch = z_win_content_h(&win);
	int pw = cw - PX - MARGIN;

	(void)cw;
	y_page = MARGIN + z_font_6x12.h + LINE_H + 10;		// below the title and its note
	y_status = ch - LINE_H - 4;

	// Display: the four modes across, the resolutions across, then the
	// desktop colours row
	int bw = (pw - (MODE_COUNT - 1) * GAP) / MODE_COUNT;
	for (int i = 0; i < MODE_COUNT; i++)
		place(i, PX + i * (bw + GAP), y_page + LINE_H + 2, bw, BTN_H);
	{
		int y_res = y_page + LINE_H + 2 + BTN_H + 6 + LINE_H + 2;
		int k = 0;
		for (int i = 0; i < Z_VMODE_COUNT; i++) {
			if (!(res_avail & (1u << i))) { place(W_RES0 + i, -1000, -1000, 1, 1); continue; }
			place(W_RES0 + i, PX + (k % MODE_COUNT) * (bw + GAP),
				y_res + (k / MODE_COUNT) * (BTN_H + GAP), bw, BTN_H);
			k++;
		}
		res_rows = k > MODE_COUNT ? 2 : 1;
	}
	{
		// the desktop colours: their row, then the list to the bottom
		int yt = y_page + LINE_H + 2 + BTN_H + 6 + LINE_H + 2 + BTN_H + 2 * LINE_H + 6 +
			(res_rows - 1) * (BTN_H + GAP);
		int yl = yt + 2 * LINE_H + 2;
		int rows = (y_status - 6 - yl - 2) / (z_font_5x8.h + 2);
		if (rows < 3) rows = 3;
		z_listbox_set_geom(&theme_list, PX, yl, pw, rows * (z_font_5x8.h + 2) + 2);
	}

	// Mouse
	place(W_SPEED_PREV, right_x(2 * STEP_W + GAP), y_page - 3, STEP_W, EDIT_H);
	place(W_SPEED_NEXT, right_x(STEP_W), y_page - 3, STEP_W, EDIT_H);

	// Keyboard: layouts, then Japanese text
	place(W_EDIT_KBD, right_x(EDIT_W), y_page - 3, EDIT_W, EDIT_H);
	place(W_TOGGLE_JA, right_x(EDIT_W + 12), y_page + ROW_H + LINE_H + 4 - 3, EDIT_W + 12, EDIT_H);
	{
		// Language: its row and a note, the list, then Use
		int yl = y_page + 3 * LINE_H + 6;
		int ys = y_status - BTN_H - 6;
		int rows = (ys - 6 - yl - 2) / (z_font_5x8.h + 2);
		if (rows < 3) rows = 3;
		z_listbox_set_geom(&lang_list, PX, yl, pw, rows * (z_font_5x8.h + 2) + 2);
		place(W_SET_LANG, right_x(130), ys, 130, BTN_H);
	}

	{
		// Bluetooth: the dongle, Search at its right, the devices, then
		// what can be done with the one selected
		int yl = y_page + 2 * LINE_H + 8;
		int ys = y_status - BTN_H - 6;
		int rows = (ys - 6 - yl - 2) / (z_font_5x8.h + 2);
		if (rows < 3) rows = 3;
		z_listbox_set_geom(&bt_list, PX, yl, pw, rows * (z_font_5x8.h + 2) + 2);
		place(W_BT_SEARCH, right_x(56), y_page - 3, 56, EDIT_H);
		place(W_BT_PAIR, PX, ys, 64, BTN_H);
		place(W_BT_CONNECT, PX + 64 + GAP, ys, 84, BTN_H);
		place(W_BT_FORGET, PX + 64 + 84 + 2 * GAP, ys, 64, BTN_H);
	}

	// Date & time: the zone and the clock, the list, then Set
	int yl = y_page + 2 * LINE_H + 6;
	int ys = y_status - BTN_H - 6;
	tz_rows = (ys - 6 - yl - 2) / (z_font_5x8.h + 2);
	if (tz_rows < 3) tz_rows = 3;
	z_listbox_set_geom(&tz_list, PX, yl, pw, tz_rows * (z_font_5x8.h + 2) + 2);
	place(W_SET_TZ, right_x(110), ys, 110, BTN_H);

	// Security: the password, then the screen lock
	place(W_PW_SET, right_x(2 * PW_BTN_W + GAP), y_page - 3, PW_BTN_W, EDIT_H);
	place(W_PW_REMOVE, right_x(PW_BTN_W), y_page - 3, PW_BTN_W, EDIT_H);
	place(W_LOCK_EDIT, right_x(EDIT_W), y_page + ROW_H - 3, EDIT_W, EDIT_H);

	// Terminal
	place(W_EDIT_TERM, right_x(EDIT_W), y_page - 3, EDIT_W, EDIT_H);

	// Services: a row each, its switch at the right
	for (int i = 0; i < SVC_COUNT; i++)
		place(W_SVC0 + i, right_x(EDIT_W + 12), y_page + (i + 1) * ROW_H - 3, EDIT_W + 12, EDIT_H);

	// Sound: over HDMI
	if (can_hdmi) place(W_TOGGLE_HDMI, right_x(EDIT_W + 12), y_page - 3, EDIT_W + 12, EDIT_H);
	else place(W_TOGGLE_HDMI, -1000, -1000, 1, 1);

	// System: what it opens with, then the file
	place(W_EDIT_START, right_x(EDIT_W), y_page - 3, EDIT_W, EDIT_H);
	place(W_RELOAD, PX, y_page + ROW_H + 3 * LINE_H + 8, 96, BTN_H);

	for (int p = 0; p < P_COUNT; p++) z_widget_invalidate(&psets[p]);
	z_listbox_invalidate(&tz_list);
	z_listbox_invalidate(&lang_list);
	z_listbox_invalidate(&theme_list);
	z_listbox_invalidate(&bt_list);

}

// -- drawing --

// The value line under a preference: what is in effect, and where it
// came from.
static void describe(const pref_t *p, char *out, size_t n) {

	int max = (page_w() - 8) / z_font_5x8.w;
	const char *v = p->value;
	const char *suffix = p->in_file ? "" : "  (default)";

	if (!strcmp(p->key, "apps.term.auto_connect") &&
		(!v[0] || !strcmp(v, "none")))
		v = "the start panel";
	if (!strcmp(p->key, "system.keyboard.layouts") && !v[0])
		v = "us";
	if (!strcmp(p->key, "system.font.japanese"))
		v = japanese_on() ? "on -- jfont holds the font, about 190KB" : "off";
	if (!strcmp(p->key, "system.start") && (!v[0] || !strcmp(v, "none") || !strcmp(v, "desktop")))
		v = "the desktop";

	snprintf(out, n, "%.*s%s", max - (int)strlen(suffix), v, suffix);

}

static void draw_text(int x, int y, const char *s) {
	z_win_draw_text(&win, x, y, s, 1, &z_font_5x8);
}

// A title, and its value a line below, indented.
static void draw_row(int y, const char *title, const char *value) {
	draw_text(PX, y, title);
	if (value) draw_text(PX + 8, y + LINE_H, value);
}

static void describe_theme(char *out, size_t n) {
	if (!can_theme)
		snprintf(out, n, "not on this bitstream (eight colour planes)");
	else if (!colour_on)
		snprintf(out, n, "off");
	else if (theme_custom)
		snprintf(out, n, "custom colours, from the file");
	else
		snprintf(out, n, "%s%s", z_accent_theme_names[theme_idx],
			theme_in_file ? "" : "  (default)");
}

static void describe_password(char *out, size_t n) {
	if (!auth_ok)
		snprintf(out, n, "unavailable: this kernel has no password support");
	else if (!(auth.flags & Z_AUTH_WRITABLE))
		snprintf(out, n, "read-only: this bitstream cannot write the flash");
	else if (!(auth.flags & Z_AUTH_HAS_PASSWORD))
		snprintf(out, n, "not set");
	else
		snprintf(out, n, "set%s", (auth.flags & Z_AUTH_NET_OK) ? "" :
			" -- too short for network use");
}

static void describe_lock(char *out, size_t n) {
	int k = 0;
	out[0] = 0;
	if (auth.lock_boot)
		k += snprintf(out + k, n - (size_t)k, "at start");
	if (auth.lock_idle_min && (size_t)k < n)
		k += snprintf(out + k, n - (size_t)k, "%safter %lu min idle", k ? ", " : "",
			(unsigned long)auth.lock_idle_min);
	if (auth.lock_console && (size_t)k < n)
		k += snprintf(out + k, n - (size_t)k, "%sconsole too", k ? ", " : "");
	if (!k) snprintf(out, n, "only on Super+L");
	else if (!(auth.flags & Z_AUTH_HAS_PASSWORD) && (size_t)k < n)
		snprintf(out + k, n - (size_t)k, " (needs a password)");
}

static void draw_status(void) {

	z_win_fill_rect(&win, PX, y_status, page_w(), LINE_H, 0);
	if (status[0]) draw_text(PX, y_status, status);

}

// One category: its icon and label, inverted when it is the page shown
// -- and tinted too, on a board with desktop colour, while the list has
// the keyboard; with the keyboard in the page, framed instead, so it is
// plain where Tab has gone.
static void draw_category(int p) {

	z_clip_t c;
	int y = MARGIN + p * SB_ROW_H, x0 = 4, w = SB_W - 8;
	bool sel = p == page, solid = sel && sidebar_focus;

	z_win_content_rect(&win, &c);
	z_win_fill_rect(&win, x0, y, w, SB_ROW_H - 2, solid ? 1 : 0);
	if (sel && !solid)
		z_win_hw_box(&win, c.x0 + x0, c.y0 + y, c.x0 + x0 + w - 1, c.y0 + y + SB_ROW_H - 3, 1);

	int ix = c.x0 + x0 + 4, iy = c.y0 + y + (SB_ROW_H - 2 - 16) / 2;
	for (int r = 0; r < 16; r++)
		for (int b = 0; b < 16; b++)
			if (icons[p][r * 2 + (b >> 3)] & (0x80u >> (b & 7)))
				z_fb_set_pixel(ix + b, iy + r, solid ? 0 : 1, &c);

	z_win_draw_text2(&win, x0 + 24, y + (SB_ROW_H - 2 - z_font_5x8.h) / 2, pages[p].label,
		solid ? 0 : 1, solid ? 1 : 0, &z_font_5x8);

	if (z_win_accent_ok())
		z_win_accent_rect(&win, c.x0 + x0, c.y0 + y, c.x0 + x0 + w - 1, c.y0 + y + SB_ROW_H - 3, solid);

}

static void draw_sidebar(void) {
	int ch = z_win_content_h(&win);
	for (int p = 0; p < P_COUNT; p++) draw_category(p);
	z_win_fill_rect(&win, SB_W, 0, 1, ch, 1);		// the line between
}

// The pointer speed as a scale: a box per level, filled up to the one
// in use, the normal one marked below.
static void draw_speed_scale(int y) {
	int bx = PX + 8, step = 9;
	z_clip_t c;
	z_win_content_rect(&win, &c);
	draw_text(bx, y, "slower");
	int sx = bx + 7 * z_font_5x8.w;
	for (int i = 0; i < Z_POINTER_LEVELS; i++) {
		int x = sx + i * step;
		z_win_fill_rect(&win, x, y, 7, 7, 0);
		z_win_hw_box(&win, c.x0 + x, c.y0 + y, c.x0 + x + 6, c.y0 + y + 6, 1);
		if (can_speed && i <= speed_idx) z_win_fill_rect(&win, x + 1, y + 1, 5, 5, 1);
		if (i == Z_POINTER_LEVEL_NORMAL) z_win_fill_rect(&win, x + 2, y + 9, 3, 3, 1);	// normal
	}
	draw_text(sx + Z_POINTER_LEVELS * step + 2, y, "faster");
}

static void draw_page(void) {

	char line[96];
	int y = y_page;

	z_win_draw_text(&win, PX, MARGIN, pages[page].label, 1, &z_font_6x12);
	draw_text(PX, MARGIN + z_font_6x12.h + 3, pages[page].note);

	switch (page) {

	case P_DISPLAY:
		draw_row(y, can_set_video ? "Display colour" : "Display colour (not on this bitstream)", NULL);
		y += LINE_H + 2 + BTN_H + 6;
		draw_row(y, res_avail == 1u ? "Resolution (640x480 only on this bitstream)" :
			"Resolution (Ctrl+Super+Esc; kept if you say so)", NULL);
		y += LINE_H + 2 + BTN_H + 2 * LINE_H + 6 + (res_rows - 1) * (BTN_H + GAP);
		describe_theme(line, sizeof(line));
		draw_row(y, "Desktop colours (Super+F10)", line);
		break;

	case P_SOUND:
		if (!can_hdmi)
			snprintf(line, sizeof(line), "not on this bitstream (GPU_DDMI_AUDIO)");
		else
			snprintf(line, sizeof(line), "%s%s%s", z_ddmi_audio_on() ? "on" : "off",
				hdmi_sound ? "" : " -- display info only, no audio block",
				hdmi_in_file ? "" : "  (default)");
		draw_row(y, "Sound over HDMI", line);
		y += ROW_H + 4;
		if (can_hdmi) {
			draw_text(PX, y, "The sound goes to the TV with the picture,");
			draw_text(PX, y + LINE_H, "and the TV is told the picture is 640x480, 4:3.");
			draw_text(PX, y + 2 * LINE_H, "If the screen goes blank: ddmi off at the");
			draw_text(PX, y + 3 * LINE_H, "serial console, or edit the file from a PC.");
		} else {
			draw_text(PX, y, "The sound goes to the board's own output.");
			draw_text(PX, y + LINE_H, "A bitstream built with GPU_DDMI_AUDIO can send");
			draw_text(PX, y + 2 * LINE_H, "it over HDMI too (docs/ddmi_audio.md).");
		}
		break;

	case P_MOUSE:
		if (!can_speed)
			snprintf(line, sizeof(line), "fixed on this bitstream");
		else {
			// "Normal", or "+3 faster: x1.68": the level and its factor
			int d = speed_idx - Z_POINTER_LEVEL_NORMAL;
			int m = z_pointer_levels[speed_idx];
			int n = d ? snprintf(line, sizeof(line), "%+d %s: x%d.%02d", d, d > 0 ? "faster" : "slower",
					m / 16, (m % 16) * 100 / 16) : snprintf(line, sizeof(line), "Normal");
			if (!speed_in_file && n < (int)sizeof(line))
				snprintf(line + n, sizeof(line) - (size_t)n, "  (default)");
		}
		draw_row(y, "Pointer speed", line);
		draw_speed_scale(y + 2 * LINE_H + 6);
		break;

	case P_KEYBOARD:
		describe(&prefs[1], line, sizeof(line));
		draw_row(y, prefs[1].title, line);
		draw_text(PX + 8, y + 2 * LINE_H, "Super+Space changes between them");
		y += ROW_H + LINE_H + 4;
		describe(&prefs[2], line, sizeof(line));
		draw_row(y, prefs[2].title, line);
		draw_text(PX + 8, y + 2 * LINE_H, "drawn at 6x12; typed with romaji (Super+Space)");
		break;

	case P_LANG: {
		char cur[16];
		if (!z_cfg_get("system.language", cur, sizeof cur) || !cur[0]) strcpy(cur, "en");
		snprintf(line, sizeof(line), "%s (%s)%s", langs[lang_idx].own,
			langs[lang_idx].english, lang_in_file ? "" : "  (default)");
		draw_row(y, "Language", line);
		draw_text(PX + 8, y + 2 * LINE_H, !strcmp(cur, z_tr_lang()) ?
			"more come with the card's Languages set" : lang_live ?
			"saved -- new windows use it now, all of it after a restart" :
			"saved -- used from the next start");
		break;
	}

	case P_BT: {
		const char *why = bt_why_not();
		draw_text(PX, y, "Dongle");
		if (bt_passkey[0]) {
			// The pairing's passkey: large, where it is looked for.
			z_win_draw_text(&win, PX + 8, y + LINE_H - 1, bt_passkey, 1, &z_font_6x12);
		} else draw_text(PX + 8, y + LINE_H, why ? why : bt_ctl);
		break;
	}

	case P_TIME: {
		// What is in effect and the time it makes, on two lines: the
		// list below shows the choice, but a value with no row
		// (UTC+5:30 typed into the file) still has to be visible.
		snprintf(line, sizeof(line), "Time zone: %.32s%s", tz_value, tz_in_file ? "" : "  (default)");
		draw_text(PX, y, line);
		z_tz_t tz;
		bool dst = false;
		if (z_rtc_available() && z_rtc_valid()) {
			z_tm_t tm;
			z_tz_parse(tz_value, &tz);
			z_time_to_tm(z_tz_local(&tz, z_rtc_seconds(), &dst), &tm);
			snprintf(line, sizeof(line), "now %s %u %s %02u:%02u %s", z_wday_name(tm.wday),
				(unsigned)tm.day, z_month_name(tm.month), (unsigned)tm.hour, (unsigned)tm.min,
				z_tz_name(&tz, dst));
		} else snprintf(line, sizeof(line), "the clock is not set (the network sets it)");
		draw_text(PX + 8, y + LINE_H, line);
		break;
	}

	case P_SECURITY:
		describe_password(line, sizeof(line));
		draw_row(y, "Password", line);
		describe_lock(line, sizeof(line));
		draw_row(y + ROW_H, "Screen lock", line);
		y += 2 * ROW_H + 4;
		draw_text(PX, y, "The password opens the screen lock (Super+L),");
		draw_text(PX, y + LINE_H, "the console, and SSH and telnet logins.");
		break;

	case P_TERMINAL:
		describe(&prefs[0], line, sizeof(line));
		draw_row(y, prefs[0].title, line);
		y += ROW_H + 4;
		draw_text(PX, y, "port repl0, port posix0, telnet HOST,");
		draw_text(PX, y + LINE_H, "ssh USER@HOST, serial [BAUD], or none --");
		draw_text(PX, y + 2 * LINE_H, "the start panel lets you choose each time.");
		break;

	case P_SERVICES:
	{
		uint32_t pid;
		snprintf(line, sizeof(line), "%s%s", netserve_set ? "on: a port is set (netsettings)" : "off: no port is set (netsettings)",
			z_pid_lookup("netserve0", &pid) ? " -- running" : "");
		draw_row(y, "SSH, telnet and HTTP server (netserve)", line);
		y += ROW_H;
		for (int i = 0; i < SVC_COUNT; i++, y += ROW_H) {
			bool running = z_pid_lookup(svcs[i].running, &pid);
			if (!svc_on[i]) snprintf(line, sizeof(line), "off%s", running ? " -- running now, until the next start" : "");
			else snprintf(line, sizeof(line), "on%s%s", i == 0 ? ", fed with it" : "", running ? " -- running" : "");
			draw_row(y, svcs[i].title, line);
		}
		draw_text(PX, y, "The BBS starts once the clock is set (cron).");
		draw_text(PX, y + LINE_H, "It joins a network from its own Sysop,");
		draw_text(PX, y + 2 * LINE_H, "Network screen: call it, ssh or port bbs0.");
		break;
	}

	case P_SYSTEM:
		describe(&prefs[3], line, sizeof(line));
		draw_row(y, prefs[3].title, line);
		y += ROW_H;
		draw_row(y, "Settings file", Z_CFG_PATH);
		if (other_keys)
			snprintf(line, sizeof(line), "%d other setting%s in it, kept as %s", other_keys,
				other_keys == 1 ? "" : "s", other_keys == 1 ? "it is" : "they are");
		else snprintf(line, sizeof(line), "nothing else in it");
		draw_text(PX + 8, y + 2 * LINE_H, line);
		y = widgets[W_RELOAD].y + BTN_H + 8;
		draw_text(PX, y, "Reload reads the file again after it was");
		draw_text(PX, y + LINE_H, "edited elsewhere -- in text or vi.");
		break;
	}

	z_widget_draw_all(ws, true);
	if (page_list()) z_listbox_draw(page_list(), true);

}

static void repaint(void) {
	z_win_clear(&win);
	draw_sidebar();
	draw_page();
	draw_status();
}

// -- writing --

static void set_status(const char *s) {
	snprintf(status, sizeof(status), "%s", s);
	status_is_hint = false;
}

// Enables "Set time zone" exactly when the list's selection is a zone
// other than the one in use, and says so on the status line -- so the
// way to save is visible the moment there is something to save.
static void zone_selection_changed(void) {

	char v[Z_CFG_VAL_MAX];
	int row = z_listbox_selected(&tz_list);
	bool pending = false;

	if (row >= 0) {
		tz_row_value(row, v, sizeof(v));
		pending = strcmp(v, tz_value) != 0;
	}

	if (widgets[W_SET_TZ].enabled != pending) {
		widgets[W_SET_TZ].enabled = pending;
		widgets[W_SET_TZ].dirty = true;
	}

	if (pending) {
		snprintf(status, sizeof(status), "%.14s selected -- Set time zone to use it", v);
		status_is_hint = true;
	} else if (status_is_hint) {
		status[0] = 0;
		status_is_hint = false;
	}

	if (ws->count && page == P_TIME) {
		z_widget_draw_all(ws, false);
		draw_status();
	}

}

// The file before and after an edit.
//
// STATIC, and that is the fix for a real bug: these used to be
// malloc'd (8KB for the output, plus fs_mallocfile() for the input),
// and on the device save() reported "out of memory" and wrote nothing.
// An app's heap and stack share one 16KB allowance
// (the default tier, docs/executables.md), and _sbrk() refuses to
// grow the heap past the stack pointer -- so an allocation that is
// trivial on a build machine does not fit here. The host test could
// not see it; it now fails if save() allocates at all.
//
// 8KB of .bss is paid whether or not anything is ever saved, which is
// the right trade for an app whose job is saving.
static char cfg_in[Z_CFG_FILE_MAX + 1];
static char cfg_out[Z_CFG_FILE_MAX];

// Sets `key` to `val` in the file (NULL removes it), then reloads.
// Everything else in the file is left exactly as it was.
static bool save(const char *key, const char *val) {

	int insize = fs_read_file(Z_CFG_PATH, cfg_in, Z_CFG_FILE_MAX);
	char *out = cfg_out;
	bool ok = false;

	if (insize < 0) {
		set_status(fs_size(Z_CFG_PATH) > Z_CFG_FILE_MAX
			? "zeitlos.cfg is too large to edit here"
			: "could not read " Z_CFG_PATH);
		goto done;
	}

	int n = z_cfg_text_set(cfg_in, (size_t)insize, key, val, out,
		Z_CFG_FILE_MAX);

	if (n < 0) {
		set_status("that value cannot be saved");
		goto done;
	}

	// fs_write_file() reports bytes written, so an empty result could
	// not be told apart from a failed write. A file that has lost its
	// last setting keeps a line saying what it is instead.
	if (n == 0) {
		n = snprintf(out, Z_CFG_FILE_MAX, "# " Z_CFG_PATH " -- see docs/config.md\n");
	}

	if (fs_write_file(Z_CFG_PATH, out, n) != n) {
		set_status("could not write " Z_CFG_PATH " -- no sdcard?");
		goto done;
	}

	int loaded = z_cfg_reload(NULL);
	if (loaded < 0) set_status("saved, but this kernel cannot reload it");
	else set_status("saved and reloaded");
	ok = true;

done:
	read_values();
	return ok;

}

// Several keys in one write and one reload (NULL removes a key).
static bool save_many(const char *const *keys, const char *const *vals, int nkeys) {

	int insize = fs_read_file(Z_CFG_PATH, cfg_in, Z_CFG_FILE_MAX);
	bool ok = false;

	if (insize < 0) {
		set_status(fs_size(Z_CFG_PATH) > Z_CFG_FILE_MAX
			? "zeitlos.cfg is too large to edit here"
			: "could not read " Z_CFG_PATH);
		goto done;
	}

	// z_cfg_text_set() one key at a time, ping-ponging between the
	// two buffers; each step leaves every other line as it was
	int n = insize;
	for (int i = 0; i < nkeys; i++) {
		n = z_cfg_text_set(cfg_in, (size_t)n, keys[i], vals[i], cfg_out,
			Z_CFG_FILE_MAX);
		if (n < 0) {
			set_status("that value cannot be saved");
			goto done;
		}
		memcpy(cfg_in, cfg_out, (size_t)n);
	}
	if (n == 0)
		n = snprintf(cfg_in, Z_CFG_FILE_MAX, "# " Z_CFG_PATH " -- see docs/config.md\n");

	if (fs_write_file(Z_CFG_PATH, cfg_in, n) != n) {
		set_status("could not write " Z_CFG_PATH " -- no sdcard?");
		goto done;
	}

	if (z_cfg_reload(NULL) < 0) set_status("saved, but this kernel cannot reload it");
	else set_status("saved and reloaded");
	ok = true;

done:
	read_values();
	return ok;

}

// -- actions --

// One step through Off, then the themes, wrapping. wm picks the change
// up within a second (it rereads the file's generation).
static void choose_theme(int pos) {

	int count = z_accent_theme_count + 1;		// Off first
	static const char *const keys[4] = {
		"system.video.desktop_colour", "system.video.desktop_theme",
		"system.video.desktop_accents", "system.video.desktop_base",
	};
	const char *vals[4] = { NULL, NULL, NULL, NULL };

	if (!can_theme || pos < 0 || pos >= count) return;
	if (pos == (colour_on ? 1 + theme_idx : 0) && !theme_custom) return;

	if (pos == 0) {
		// off keeps the theme for when it comes back on
		vals[0] = "no";
		save_many(keys, vals, 1);
	} else {
		// on is the default, phosphor the default theme: no lines
		vals[1] = pos == 1 ? NULL : z_accent_themes[pos - 1].id;
		save_many(keys, vals, 4);
	}
	repaint();

}

// Use is on exactly when the list's selection is not the language in use.
static void lang_selection_changed(void) {
	int row = z_listbox_selected(&lang_list);
	bool pending = row >= 0 && row < lang_nrows && lang_rows[row] != lang_idx;
	if (widgets[W_SET_LANG].enabled != pending) {
		widgets[W_SET_LANG].enabled = pending;
		widgets[W_SET_LANG].dirty = true;
		z_widget_draw_all(ws, false);
	}
}

// The language at list row `row`, saved. English is saved as no line at
// all. Every app reads it as it starts; jfont, which holds what the
// apps read, is started if it is not running yet -- once, so windows
// opened from now on have the language. A second choice is for the
// next start: jfont keeps the language it started with.
static void choose_lang(int row) {
	static bool started_jfont;
	if (row < 0 || row >= lang_nrows) return;
	int i = lang_rows[row];
	if (i == lang_idx) return;
	lang_live = false;
	if (!save("system.language", i == 0 ? NULL : langs[i].code)) { repaint(); return; }
	// From English, with jfont not running: start it, and every window
	// opened from now on speaks the language (wm, after a restart).
	if (i != 0 && !started_jfont && !z_lang_service_up()) {
		started_jfont = true;
		lang_live = z_proc_run("jfont");
	}
	widgets[W_SET_LANG].enabled = false;
	lang_idx = i;
	lang_in_file = i != 0;
	repaint();
}

// One level slower or faster, applied at once and saved; no wrap (the
// ends are the ends). Normal (16) is saved as no line at all.
static void step_speed(int dir) {
	int i = speed_idx + dir;
	char v[4];
	if (!can_speed || i < 0 || i >= Z_POINTER_LEVELS) return;
	z_pointer_speed_set(z_pointer_levels[i]);
	snprintf(v, sizeof(v), "%d", z_pointer_levels[i]);
	save("system.mouse.speed", i == Z_POINTER_LEVEL_NORMAL ? NULL : v);
	repaint();
}

static void apply_video(int idx) {

	if (idx < 0 || idx >= MODE_COUNT) return;

	if (!can_set_video) {
		// No register in this bitstream (an RTL change: `make flash`,
		// not `make dev-flash`). Put the selection back where the
		// display actually is.
		select_current_mode();
		z_widget_draw_all(ws, false);
		return;
	}

	z_video_set_mode(video_modes[idx]);

	// Read back rather than trusting the write -- the group must show
	// what the display is doing, not what was asked for.
	select_current_mode();

	if (z_video_get_mode() == video_modes[idx])
		save("system.video.mode", z_video_mode_name(video_modes[idx]));

	repaint();

}

static bool valid_auto_connect(const char *v) {
	static const char *words[] = { "port ", "serial", "telnet ", "ssh ", "none" };
	for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++)
		if (!strncmp(v, words[i], strlen(words[i]))) return true;
	return false;
}

// True if every name in a comma- or space-separated list is a layout
// zkbd knows, and there is at least one. `bad` gets the first one that
// is not.
static bool valid_layouts(const char *v, char *bad, size_t badlen) {

	char name[24];
	int n = 0;

	while (*v) {
		while (*v == ',' || *v == ' ') v++;
		size_t k = 0;
		while (*v && *v != ',' && *v != ' ') {
			if (k + 1 < sizeof(name)) name[k++] = *v;
			v++;
		}
		name[k] = 0;
		if (!k) break;
		if (z_kbd_layout_find(name) < 0) {
			snprintf(bad, badlen, "%s", name);
			return false;
		}
		n++;
	}

	if (!n) snprintf(bad, badlen, "(none)");
	return n > 0;

}

// -- sound over HDMI --

static void set_hdmi_label(void) {
	widgets[W_TOGGLE_HDMI].label = can_hdmi && z_ddmi_audio_on() ? "Turn off" : "Turn on";
	widgets[W_TOGGLE_HDMI].enabled = can_hdmi;
}

static void toggle_hdmi(void) {
	bool on;
	if (!can_hdmi) return;
	on = !z_ddmi_audio_on();
	z_ddmi_audio_set(on);
	if (save("system.video.ddmi_audio", on ? "yes" : "no")) {
		hdmi_in_file = true;
		set_status(on ? "on -- if the screen goes blank, ddmi off at the console" : "off");
	}
	set_hdmi_label();
	repaint();
}

// -- the Japanese font -- docs/text_encoding.md, "Japanese" --
//
// Not a prompt but a switch, and it acts at once: turning it on saves
// the setting AND starts jfont, so Japanese draws in the next repaint;
// turning it off saves it and stops jfont, giving its ~190KB back. wm
// reads the setting only at boot, so without starting and stopping it
// here the change would wait for a reboot.

static bool japanese_on(void) {
	const char *v = prefs[2].value;
	return !strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "true") || !strcmp(v, "1");
}

static void set_japanese_label(void) {
	widgets[W_TOGGLE_JA].label = japanese_on() ? "Turn off" : "Turn on";
}

static void toggle_japanese(void) {

	bool on = !japanese_on();
	if (!save("system.font.japanese", on ? "yes" : "no")) { repaint(); return; }

	if (on) {
		if (!z_proc_run("jfont"))
			set_status("saved; could not start jfont -- is " Z_DIR_APPS "/jfont on the card?");
	} else {
		uint32_t pid;
		if (z_pid_lookup(Z_JFONT_NAME, &pid)) z_proc_kill(pid);
	}

	set_japanese_label();
	repaint();

}

static void set_svc_labels(void) {
	for (int i = 0; i < SVC_COUNT; i++) widgets[W_SVC0 + i].label = svc_on[i] ? "Turn off" : "Turn on";
}

// A service on or off at start: saved; on, and not running, also started
// now -- the BBS with its fed first.
static void toggle_service(int i) {
	bool on = !svc_on[i];
	uint32_t pid;
	if (i == 0) {
		// cron's at-boot jobs, in the flash store: fed, then the BBS
		int r = on ? z_kv_set("apps.cron.job.fed", "at boot fed", 11) : z_kv_del("apps.cron.job.fed");
		if (r == Z_KV_OK || (!on && r == Z_KV_E_NOENT))
			r = on ? z_kv_set("apps.cron.job.bbs", "at boot bbs", 11) : z_kv_del("apps.cron.job.bbs");
		if (r != Z_KV_OK && !(!on && r == Z_KV_E_NOENT)) {
			set_status(r == Z_KV_E_READONLY ? "This bitstream cannot write the flash." : "The flash store would not take it.");
			repaint();
			return;
		}
	} else if (!save("system.tts.enabled", on ? "yes" : "no")) { repaint(); return; }
	svc_on[i] = on;
	if (on && !z_pid_lookup(svcs[i].running, &pid)) {
		bool ok = true;
		if (i == 0 && !z_pid_lookup("fed0", &pid)) ok = z_proc_run("fed");
		ok = z_proc_run(svcs[i].app) && ok;
		set_status(ok ? "Saved, and started." : "Saved; it could not be started now -- is it on the card?");
	} else if (!on && z_pid_lookup(svcs[i].running, &pid))
		set_status("Saved: it stops at the next start.");
	else set_status("Saved.");
	set_svc_labels();
	repaint();
}

static void edit_layouts(const pref_t *p) {

	// The names, wrapped for the dialog, from zkbd's own table -- so a
	// layout added there shows up here with no change to this app.
	char msg[200];
	size_t o = 0, col = 0;
	o += (size_t)snprintf(msg + o, sizeof(msg) - o, "First is used at start:\n");
	for (int i = 0; i < z_kbd_layout_count && o < sizeof(msg) - 20; i++) {
		size_t len = strlen(z_kbd_layouts[i].name);
		if (col + len + 1 > 38) { msg[o++] = '\n'; col = 0; }
		o += (size_t)snprintf(msg + o, sizeof(msg) - o, "%s%s",
			z_kbd_layouts[i].name, i + 1 < z_kbd_layout_count ? " " : "");
		col += len + 1;
	}

	char v[Z_CFG_VAL_MAX], bad[24];
	if (!z_dialog_prompt(&dlg, "Keyboard layouts", msg, p->value, v, sizeof(v)))
		return;

	if (!strcmp(v, "default")) {
		save(p->key, NULL);
	} else if (!valid_layouts(v, bad, sizeof(bad))) {
		char m[64];
		snprintf(m, sizeof(m), "Unknown layout: %.20s\nnothing saved.", bad);
		z_dialog_confirm(&dlg, "Keyboard layouts", m, Z_DIALOG_OK_CANCEL);
		return;
	} else {
		save(p->key, v);
	}

	repaint();

}

// system.start (docs/config.md): an app's name, then optionally its
// argument -- "text /home/book.txt". wm starts it when boot has
// finished. 'default' (or 'desktop') removes the line. Only the name is
// checked, for being one: whether it is on this card is a question for
// the next boot, and the console says so then.
static bool valid_start(const char *v) {
	int n = 0;
	for (; *v && *v != ' '; v++, n++)
		if (!((*v >= 'a' && *v <= 'z') || (*v >= 'A' && *v <= 'Z') ||
			(*v >= '0' && *v <= '9') || *v == '_' || *v == '-')) return false;
	return n > 0;
}

static void edit_start(const pref_t *p) {

	char v[Z_CFG_VAL_MAX];

	if (!z_dialog_prompt(&dlg, p->title,
		"An app, and what to open in it:\n"
		"text, text " Z_DIR_HOME "/book.txt, learn, term\n"
		"'default' removes the line (the desktop)", p->value, v, sizeof(v)))
		return;

	if (!strcmp(v, "default") || !strcmp(v, "desktop")) save(p->key, NULL);
	else if (!valid_start(v)) {
		z_dialog_confirm(&dlg, p->title, "An app's name first, as in\n"
			"text " Z_DIR_HOME "/book.txt -- nothing saved.", Z_DIALOG_OK_CANCEL);
		return;
	} else save(p->key, v);

	repaint();

}

static void edit(const pref_t *p) {

	char v[Z_CFG_VAL_MAX];
	const char *msg;

	if (!strcmp(p->key, "system.keyboard.layouts")) { edit_layouts(p); return; }
	if (!strcmp(p->key, "system.start")) { edit_start(p); return; }

	msg = "port repl0, port posix0, telnet <host>,\n"
	      "ssh <user@host>, serial [baud], or none\n"
	      "'default' removes the line (start panel)";

	// z_dialog_prompt() returns false for an EMPTY field as well as for
	// Cancel, so "clear this setting" needs a word of its own -- hence
	// 'default'.
	if (!z_dialog_prompt(&dlg, p->title, msg, p->value, v, sizeof(v)))
		return;

	if (!strcmp(v, "default")) {
		save(p->key, NULL);
	} else {
		if (!valid_auto_connect(v)) {
			z_dialog_confirm(&dlg, p->title,
				"Start with port, serial, telnet, ssh\n"
				"or none -- nothing saved.", Z_DIALOG_OK_CANCEL);
			return;
		}
		save(p->key, v);
	}

	repaint();

}

static void reload(void) {

	uint32_t ignored = 0;
	int n = z_cfg_reload(&ignored);
	char s[64];

	if (n < 0)
		snprintf(s, sizeof(s), "this kernel has no config support");
	else if (n == 0)
		snprintf(s, sizeof(s), "no settings in " Z_CFG_PATH " -- defaults");
	else
		snprintf(s, sizeof(s), "reloaded: %d setting%s%s", n, n == 1 ? "" : "s",
			ignored ? ", some lines ignored" : "");

	set_status(s);
	read_values();
	select_current_mode();
	repaint();

}

static void choose_zone_and_return(void);

// -- security actions --

static void wipe(char *p, size_t n) {
	volatile char *v = p;
	while (n--) *v++ = 0;
}

static void auth_result(int rc, uint32_t w, const char *ok) {
	char m[64];
	switch (rc) {
	case Z_AUTH_OK:        set_status(ok); return;
	case Z_AUTH_E_BAD:     set_status("wrong password -- nothing changed"); return;
	case Z_AUTH_E_WAIT:
		snprintf(m, sizeof(m), "too many attempts -- wait %lu s", (unsigned long)((w + 999) / 1000));
		set_status(m);
		return;
	case Z_AUTH_E_STORE:   set_status("the flash store refused (kv at the console)"); return;
	case Z_AUTH_E_NOSYS:   set_status("this kernel has no password support"); return;
	default:               set_status("not accepted -- nothing changed"); return;
	}
}

// The current password, if there is one: false if the user cancelled.
static bool ask_current(const char *title, char *cur, size_t n) {
	cur[0] = 0;
	if (!(auth.flags & Z_AUTH_HAS_PASSWORD)) return true;
	return z_dialog_prompt_secret(&dlg, title, "Current password:", cur, (int)n);
}

static void set_password(void) {
	char cur[Z_AUTH_PW_MAX + 1], n1[Z_AUTH_PW_MAX + 1], n2[Z_AUTH_PW_MAX + 1];
	const char *title = (auth.flags & Z_AUTH_HAS_PASSWORD) ? "Change password" : "Set password";
	uint32_t w = 0;
	int rc;

	n1[0] = n2[0] = 0;
	if (!ask_current(title, cur, sizeof(cur))) goto out;
	if (!z_dialog_prompt_secret(&dlg, title,
			"New password -- for the screen lock and\nthe console; 10 characters or more\n"
			"for network logins.", n1, sizeof(n1)))
		goto out;
	if (!z_dialog_prompt_secret(&dlg, title, "The new password again:", n2, sizeof(n2)))
		goto out;
	if (strcmp(n1, n2)) {
		set_status("the two differ -- nothing changed");
		goto out;
	}
	set_status("working...");
	draw_status();
	rc = z_auth_set(cur, (uint32_t)strlen(cur), n1, (uint32_t)strlen(n1), &w);
	auth_result(rc, w, strlen(n1) < Z_AUTH_NET_MIN ?
		"password set -- too short for network logins" : "password set");
	if (rc == Z_AUTH_OK) z_wm_lock_request(Z_WM_LOCK_RELOAD);
out:
	wipe(cur, sizeof(cur));
	wipe(n1, sizeof(n1));
	wipe(n2, sizeof(n2));
	read_auth();
	repaint();
}

static void remove_password(void) {
	char cur[Z_AUTH_PW_MAX + 1];
	uint32_t w = 0;
	int rc;

	if (z_dialog_confirm(&dlg, "Remove password",
			"Remove the password? The screen lock\nwill then open with Enter.",
			Z_DIALOG_YES_NO) != Z_DIALOG_YES)
		return;
	if (!ask_current("Remove password", cur, sizeof(cur))) goto out;
	set_status("working...");
	draw_status();
	rc = z_auth_set(cur, (uint32_t)strlen(cur), NULL, 0, &w);
	auth_result(rc, w, "password removed");
	if (rc == Z_AUTH_OK) z_wm_lock_request(Z_WM_LOCK_RELOAD);
out:
	wipe(cur, sizeof(cur));
	read_auth();
	repaint();
}

static void edit_lock(void) {
	z_auth_status_t p = auth;
	char mins[8], init[12], cur[Z_AUTH_PW_MAX + 1];
	uint32_t w = 0, v = 0;
	int r, rc, i;

	cur[0] = 0;
	r = z_dialog_confirm(&dlg, "Screen lock", "Lock the screen when the machine starts?",
		Z_DIALOG_YES_NO_CANCEL);
	if (r == Z_DIALOG_CANCEL) return;
	p.lock_boot = (r == Z_DIALOG_YES);

	snprintf(init, sizeof(init), "%lu", (unsigned long)p.lock_idle_min);
	if (!z_dialog_prompt(&dlg, "Screen lock",
			"Lock after how many minutes without\ninput? 0 for never, 1440 at most.",
			init, mins, sizeof(mins)))
		return;
	for (i = 0; mins[i]; i++) {
		if (mins[i] < '0' || mins[i] > '9' || v > 1440) { v = 9999; break; }
		v = v * 10 + (uint32_t)(mins[i] - '0');
	}
	if (v > 1440) {
		set_status("minutes: a number from 0 to 1440");
		repaint();
		return;
	}
	p.lock_idle_min = v;

	r = z_dialog_confirm(&dlg, "Screen lock",
		"Ask for the password on the serial\nconsole too?", Z_DIALOG_YES_NO_CANCEL);
	if (r == Z_DIALOG_CANCEL) return;
	p.lock_console = (r == Z_DIALOG_YES);

	if (!ask_current("Screen lock", cur, sizeof(cur))) goto out;
	rc = z_auth_policy(cur, (uint32_t)strlen(cur), &p, &w);
	auth_result(rc, w, "screen lock saved");
	if (rc == Z_AUTH_OK) z_wm_lock_request(Z_WM_LOCK_RELOAD);
out:
	wipe(cur, sizeof(cur));
	read_auth();
	repaint();
}

static void focus_list(bool on);

static void activate(int idx) {
	if (idx < 0) return;
	if (idx < MODE_COUNT) { apply_video(idx); return; }
	if (idx >= W_RES0 && idx <= W_RES_LAST) {
		if (!z_screen_set_mode(idx - W_RES0)) {
			set_status("wm cannot change the resolution here");
			select_current_res();
			z_widget_draw_all(ws, false);
		} else if (idx - W_RES0 != (int)z_vmode_get()) {
			set_status("Keep the new resolution? (wm asks; it goes back in 15 s)");
			res_trial = idx - W_RES0;
			res_asked = false;
			res_back_by = 0;
		}
		return;
	}
	if (idx == W_SPEED_PREV) { step_speed(-1); return; }
	if (idx == W_SPEED_NEXT) { step_speed(1); return; }
	if (idx == W_EDIT_TERM) { edit(&prefs[0]); return; }
	if (idx == W_EDIT_KBD) { edit(&prefs[1]); return; }
	if (idx == W_TOGGLE_JA) { toggle_japanese(); return; }
	if (idx >= W_SVC0 && idx <= W_SVC_LAST) { toggle_service(idx - W_SVC0); return; }
	if (idx == W_SET_TZ) { choose_zone_and_return(); return; }
	if (idx == W_RELOAD) { reload(); return; }
	if (idx == W_EDIT_START) { edit(&prefs[3]); return; }
	if (idx == W_TOGGLE_HDMI) { toggle_hdmi(); return; }
	if (idx == W_SET_LANG) {
		choose_lang(z_listbox_selected(&lang_list));
		focus_list(true);
		return;
	}
	if (idx >= W_BT_SEARCH && idx <= W_BT_FORGET) { bt_action(idx); return; }
	if (idx == W_PW_SET) { set_password(); return; }
	if (idx == W_PW_REMOVE) { remove_password(); return; }
	if (idx == W_LOCK_EDIT) { edit_lock(); return; }
}

// A page's control as activate() names it, from its set's index.
static int global_of(int local) {
	return local < 0 ? -1 : page_first[page] + local;
}

// Saves the time zone at the list's selection.
static void choose_zone(void) {

	char v[Z_CFG_VAL_MAX];
	int row = z_listbox_selected(&tz_list);

	if (row < 0) return;

	tz_row_value(row, v, sizeof(v));
	save("system.rtc.timezone", v);
	repaint();

}

// Moves keyboard focus onto or off the list.
static void focus_list(bool on) {
	list_focus = on && page_list();
	z_listbox_set_focus(&tz_list, list_focus && page == P_TIME);
	z_listbox_set_focus(&lang_list, list_focus && page == P_LANG);
	z_listbox_set_focus(&theme_list, list_focus && page == P_DISPLAY);
	z_listbox_set_focus(&bt_list, list_focus && page == P_BT);
	if (list_focus) z_widget_focus_set(ws, -1);
	if (page_list()) {
		z_widget_draw_all(ws, false);
		z_listbox_draw(page_list(), false);
	}
}

// What a list said (Z_LIST_*), for the page it is on.
static void list_event(int r) {
	if (r == Z_LIST_NONE) return;
	if (page == P_TIME) {
		if (r == Z_LIST_ACTIVATED) choose_zone();
		else if (r == Z_LIST_SELECTED) zone_selection_changed();
	} else if (page == P_LANG) {
		// Moving through the list chooses nothing yet: a language
		// changes every window. Enter, a double-click or Use does.
		if (r == Z_LIST_ACTIVATED) choose_lang(z_listbox_selected(&lang_list));
		else lang_selection_changed();
	} else if (page == P_DISPLAY) {
		choose_theme(z_listbox_selected(&theme_list));
	} else if (page == P_BT) {
		// Enter or a double-click: pair a device found, connect a
		// paired one.
		int r_act = r;
		const bt_row_t *rr = bt_selected();
		bt_update_buttons();
		if (r_act == Z_LIST_ACTIVATED && rr) bt_action(rr->paired ? W_BT_CONNECT : W_BT_PAIR);
		z_widget_draw_all(ws, false);
	}
}

// The Set button, from a click or Enter on it. It disables itself once
// the zone is saved, so focus goes back to the list -- where a keyboard
// user was, and the one control near it still worth pressing.
static void choose_zone_and_return(void) {
	choose_zone();
	focus_list(true);
}

// -- pages and focus --

// Shows page p. The keyboard stays where it was: on the list of
// categories, or -- from Ctrl+PgUp/PgDn in a page -- at the new page's
// first control.
static void show_page(int p) {
	if (p < 0 || p >= P_COUNT || p == page) return;
	focus_list(false);
	z_widget_focus_set(ws, -1);
	page = p;
	ws = &psets[page];
	if (page == P_BT) { bt_update_buttons(); bt_ask_now(); }
	if (status_is_hint && page != P_TIME) { status[0] = 0; status_is_hint = false; }
	else if (!status_is_hint) status[0] = 0;
	repaint();
}

// The places Tab stops in the page shown, in order: on Date & time the
// list first, then every enabled control. STOP_LIST is the list.
#define STOP_LIST   (-2)
#define STOP_NONE   (-1)

static int page_stops(int *out) {
	int n = 0;
	if (page == P_TIME || page == P_LANG || page == P_BT) out[n++] = STOP_LIST;
	for (int g = page_first[page]; g < page_first[page + 1]; g++)
		if (widgets[g].enabled) out[n++] = g;
	if (page == P_DISPLAY && page_list()) out[n++] = STOP_LIST;	// after the colours
	return n;
}

static int current_stop(void) {
	if (list_focus) return STOP_LIST;
	return global_of(ws->focused);
}

static void focus_stop(int s) {
	if (s == STOP_LIST) { focus_list(true); return; }
	focus_list(false);
	z_widget_focus_set(ws, s - page_first[page]);
	z_widget_draw_all(ws, false);
}

static void focus_sidebar(bool on) {
	if (sidebar_focus == on) return;
	sidebar_focus = on;
	if (on) {
		focus_list(false);
		z_widget_focus_set(ws, -1);
		z_widget_draw_all(ws, false);
	}
	draw_category(page);
}

// Into the page: its first stop (or its last, coming back with
// Shift+Tab). A page with nothing to press keeps the keyboard on the
// list.
static void enter_page(bool from_end) {
	int st[W_COUNT + 1], n = page_stops(st);
	if (!n) return;
	focus_sidebar(false);
	focus_stop(st[from_end ? n - 1 : 0]);
}

// Tab, Shift+Tab: the next stop in the page, and out of either end to
// the list of categories.
static void step_focus(bool back) {
	int st[W_COUNT + 1], n = page_stops(st), cur = current_stop(), i;
	for (i = 0; i < n && st[i] != cur; i++) ;
	int next = i == n ? (back ? n - 1 : 0) : i + (back ? -1 : 1);
	if (next < 0 || next >= n) { focus_sidebar(true); return; }
	focus_stop(st[next]);
}

// -- input --

static void handle_mouse(uint32_t packed) {

	int cx, cy;
	bool inside = z_win_mouse_content_xy(&win, packed, &cx, &cy);
	uint8_t buttons = (uint8_t)Z_WM_UNPACK_MOUSE_BUTTONS(packed);
	static uint8_t last;
	bool down = (buttons & Z_MOUSE_BTN_LEFT) && !(last & Z_MOUSE_BTN_LEFT);
	last = buttons;

	// Samples over the titlebar reach us too. Same guard as text/term.
	if (!inside && ws->pressed < 0 && !tz_list.sb.dragging) return;

	// A category: that page, the keyboard on the list.
	if (down && cx < SB_W && ws->pressed < 0 && !(page_list() && page_list()->sb.dragging)) {
		int p = (cy - MARGIN) / SB_ROW_H;
		if (cy >= MARGIN && p >= 0 && p < P_COUNT) {
			focus_sidebar(true);
			show_page(p);
		}
		return;
	}

	// The list first, and for the whole of a scrollbar drag it started.
	if (page_list()) {
		z_listbox_t *lb = page_list();
		if (ws->pressed < 0 && z_listbox_has_pointer(lb, cx, cy)) {
			if ((buttons & Z_MOUSE_BTN_LEFT) && !list_focus) {
				focus_sidebar(false);
				focus_list(true);
			}
			list_event(z_listbox_mouse(lb, cx, cy, buttons));
			return;
		}
		z_listbox_mouse(lb, cx, cy, buttons);		// keep its edges fed
	}

	int act = z_widget_mouse(ws, cx, cy, buttons);
	if (act >= 0) {
		if (list_focus) focus_list(false);
		if (sidebar_focus) focus_sidebar(false);
	}
	activate(global_of(act));

}

static void handle_key(uint32_t keysym, uint8_t mods) {

	if (keysym == Z_KEY_HELP) {	// docs/app_help.md
		static const char help[] =
			"System preferences, saved to " Z_PATH_SYS_CONFIG ".\n\n"
			"Up/Down\tChoose a category\n"
			"Tab, Enter\tInto its page (Shift+Tab back)\n"
			"Esc\tBack to the categories\n"
			"Ctrl+PgUp/Dn\tThe category before or after\n"
			"Enter/Space\tPress the focused button\n"
			"A-Z, 0-9\tDate & time: jump to a zone\n\n"
			"Bluetooth: Search, choose a keyboard or mouse, Pair "
			"(type the number shown on it, then Enter).\n\n"
			"Display colours, desktop colour themes and the pointer "
			"speed (< >) apply at once. Pick a time zone, then "
			"Set time zone. System reloads the file after it was "
			"edited elsewhere.";
		z_dialog_help(&dlg, "Settings help", help, "settings_app");
		return;
	}

	bool back = (mods & Z_KBD_MOD_SHIFT) != 0;

	// Ctrl+PgUp/PgDn: the page before or after, from anywhere.
	if ((mods & Z_KBD_MOD_CTRL) && (keysym == Z_KEY_PAGEUP || keysym == Z_KEY_PAGEDOWN)) {
		int p = page + (keysym == Z_KEY_PAGEUP ? -1 : 1);
		bool was = sidebar_focus;
		show_page(p);
		if (!was) enter_page(false);
		return;
	}

	// -- the list of categories --
	if (sidebar_focus) {
		switch (keysym) {
		case Z_KEY_UP:   show_page(page - 1); return;
		case Z_KEY_DOWN: show_page(page + 1); return;
		case Z_KEY_HOME: show_page(0); return;
		case Z_KEY_END:  show_page(P_COUNT - 1); return;
		case '\t': enter_page(back); return;
		case Z_KEY_RIGHT: case 0x0d: case ' ': enter_page(false); return;
		}
		// a letter on Date & time finds a zone, as it does in its page
		if (page == P_TIME && ((keysym >= 'a' && keysym <= 'z') ||
				(keysym >= 'A' && keysym <= 'Z') || (keysym >= '0' && keysym <= '9'))) {
			focus_sidebar(false);
			focus_list(true);
			int r = z_listbox_key(&tz_list, keysym);
			if (r == Z_LIST_SELECTED) list_event(r);
		}
		return;
	}

	if (keysym == 0x1b) { focus_sidebar(true); return; }

	// -- the list of zones has focus --
	//
	// Every key it uses goes to it -- arrows move the selection there,
	// not the focus -- and Tab leaves it.
	if (list_focus && page_list()) {
		if (keysym == '\t') { step_focus(back); return; }
		list_event(z_listbox_key(page_list(), keysym));
		return;
	}

	// A letter or digit on Date & time belongs to the list wherever
	// focus is: "press B, get Bangkok" should not first require finding
	// the list with Tab.
	if (page == P_TIME && ((keysym >= 'a' && keysym <= 'z') || (keysym >= 'A' && keysym <= 'Z') ||
		(keysym >= '0' && keysym <= '9'))) {
		focus_list(true);
		if (z_listbox_key(&tz_list, keysym) == Z_LIST_SELECTED)
			zone_selection_changed();
		return;
	}

	switch (keysym) {

		case '\t':
			step_focus(back);
			return;

		case Z_KEY_UP:
		case Z_KEY_LEFT: {
			// Left from the first control is back to the categories
			int st[W_COUNT + 1], n = page_stops(st);
			if (keysym == Z_KEY_LEFT && n && current_stop() == st[0]) { focus_sidebar(true); return; }
			step_focus(true);
			if (sidebar_focus && keysym == Z_KEY_UP) enter_page(false);	// Up stops at the top
			return;
		}

		case Z_KEY_DOWN:
		case Z_KEY_RIGHT: {
			int st[W_COUNT + 1], n = page_stops(st);
			if (n && current_stop() == st[n - 1]) return;		// stops at the end
			step_focus(false);
			return;
		}

		case 0x0d:
		case ' ':
			activate(global_of(z_widget_key_activate(ws)));
			return;

		default:
			return;

	}

}

// Messages that arrive while a dialog is up and are not the dialog's
// own. The redraw ack is not optional -- see zdialog.h.
static void on_dialog_msg(z_msg_t *msg, void *user) {

	(void)user;

	switch (msg->subject) {
		case Z_WM_SET_CLIP:
			z_win_apply_clip(&win, &msg->obj);
			if (res_trial < 0 || res_back_by) break;
			if (z_win_frozen(&win)) {
				res_asked = true;
			} else if (res_asked) {
				// answered, or out of time: going back is a Z_WM_SCREEN
				// that follows at once; keeping sends nothing more
				res_back_by = z_uptime_ticks() + Z_TICK_HZ;
				set_status("");
				draw_status();
			}
			break;
		case Z_WM_REDRAW:
			if (msg->obj.type != Z_UINT32) break;
			if (z_win_redraw_id(msg->obj.val.uint32) != win.id) break;
			z_win_apply_redraw(&win, msg->obj.val.uint32);
			z_listbox_invalidate(&tz_list);
			z_listbox_invalidate(&lang_list);
			z_listbox_invalidate(&theme_list);
			repaint();
			z_win_redraw_done(&win);
			break;
		case Z_WM_WINDOW_MOVED:
			z_win_parse_rect(&win, &msg->obj);
			break;
		case Z_WM_SCREEN:
			// the resolution changed (or went back): show which
			select_current_res();
			if (res_trial >= 0 && msg->obj.type == Z_UINT32 &&
			    (int)Z_WM_UNPACK_SCREEN_MODE(msg->obj.val.uint32) != res_trial) {
				if (!res_back_by || (int32_t)(z_uptime_ticks() - res_back_by) < 0) {
					char s[48];
					snprintf(s, sizeof(s), "not kept -- back to %s",
						res_labels[Z_WM_UNPACK_SCREEN_MODE(msg->obj.val.uint32) % Z_VMODE_COUNT]);
					set_status(s);
					draw_status();
				}
				res_trial = -1;
			}
			break;
		default:
			break;
	}

}

static void widgets_init(void) {

	memset(widgets, 0, sizeof(widgets));

	for (int i = 0; i < MODE_COUNT; i++) {
		widgets[i].type = Z_WIDGET_TOGGLE;
		widgets[i].group = GROUP_VIDEO;
		widgets[i].label = video_labels[i];
		widgets[i].enabled = true;
	}

	for (int i = 0; i < Z_VMODE_COUNT; i++) {
		widgets[W_RES0 + i].type = Z_WIDGET_TOGGLE;
		widgets[W_RES0 + i].group = GROUP_RES;
		widgets[W_RES0 + i].label = res_labels[i];
		widgets[W_RES0 + i].enabled = (res_avail & (1u << i)) != 0;
	}


	widgets[W_SPEED_PREV].type = Z_WIDGET_BUTTON;
	widgets[W_SPEED_PREV].label = "<";
	widgets[W_SPEED_NEXT].type = Z_WIDGET_BUTTON;
	widgets[W_SPEED_NEXT].label = ">";
	widgets[W_SPEED_PREV].enabled = can_speed && speed_idx > 0;
	widgets[W_SPEED_NEXT].enabled = can_speed && speed_idx < Z_POINTER_LEVELS - 1;

	widgets[W_EDIT_TERM].type = Z_WIDGET_BUTTON;
	widgets[W_EDIT_TERM].label = "Edit";
	widgets[W_EDIT_TERM].enabled = true;

	widgets[W_EDIT_KBD].type = Z_WIDGET_BUTTON;
	widgets[W_EDIT_KBD].label = "Edit";
	widgets[W_EDIT_KBD].enabled = true;

	widgets[W_TOGGLE_JA].type = Z_WIDGET_BUTTON;
	widgets[W_TOGGLE_JA].label = "Turn on";	// set_japanese_label() after reading
	widgets[W_TOGGLE_JA].enabled = true;

	for (int i = 0; i < SVC_COUNT; i++) {
		widgets[W_SVC0 + i].type = Z_WIDGET_BUTTON;
		widgets[W_SVC0 + i].label = "Turn on";	// set_svc_labels() after reading
		widgets[W_SVC0 + i].enabled = true;
	}


	widgets[W_BT_SEARCH].type = Z_WIDGET_BUTTON;
	widgets[W_BT_SEARCH].label = "Search";
	widgets[W_BT_PAIR].type = Z_WIDGET_BUTTON;
	widgets[W_BT_PAIR].label = "Pair";
	widgets[W_BT_CONNECT].type = Z_WIDGET_BUTTON;
	widgets[W_BT_CONNECT].label = "Connect";
	widgets[W_BT_FORGET].type = Z_WIDGET_BUTTON;
	widgets[W_BT_FORGET].label = "Forget";

	widgets[W_SET_LANG].type = Z_WIDGET_BUTTON;
	widgets[W_SET_LANG].label = "Use this language";
	widgets[W_SET_LANG].enabled = false;		// see lang_selection_changed()

	widgets[W_SET_TZ].type = Z_WIDGET_BUTTON;
	widgets[W_SET_TZ].label = "Set time zone";
	widgets[W_SET_TZ].enabled = false;		// see zone_selection_changed()

	widgets[W_EDIT_START].type = Z_WIDGET_BUTTON;
	widgets[W_EDIT_START].label = "Edit";
	widgets[W_EDIT_START].enabled = true;

	can_hdmi = z_ddmi_audio_available();
	hdmi_sound = z_ddmi_sound_available();
	widgets[W_TOGGLE_HDMI].type = Z_WIDGET_BUTTON;
	set_hdmi_label();

	widgets[W_RELOAD].type = Z_WIDGET_BUTTON;
	widgets[W_RELOAD].label = "Reload file";
	widgets[W_RELOAD].enabled = true;

	widgets[W_PW_SET].type = Z_WIDGET_BUTTON;
	widgets[W_PW_SET].label = "Set";		// read_auth() after reading
	widgets[W_PW_REMOVE].type = Z_WIDGET_BUTTON;
	widgets[W_PW_REMOVE].label = "Remove";
	widgets[W_LOCK_EDIT].type = Z_WIDGET_BUTTON;
	widgets[W_LOCK_EDIT].label = "Edit";

	for (int p = 0; p < P_COUNT; p++)
		z_widget_set_init(&psets[p], &widgets[page_first[p]], page_first[p + 1] - page_first[p], &win);
	ws = &psets[page];

	select_current_mode();
	select_current_res();

}

// The icons, from their pictures in pages[].
static void icons_init(void) {
	memset(icons, 0, sizeof(icons));
	for (int p = 0; p < P_COUNT; p++)
		for (int r = 0; r < 16; r++)
			for (int b = 0; b < 16; b++)
				if (pages[p].art[r][b] == '#') icons[p][r * 2 + (b >> 3)] |= (uint8_t)(0x80u >> (b & 7));
}

// The values, then the widgets, then the values the widgets carry.
// One function, so tests/render.c starts up exactly as the app does:
// the Security buttons once came up disabled -- drawn as empty boxes --
// because widgets_init() zeroed what read_values() had set, and a test
// that re-read the values later could not see it.
static void startup(void) {

	// The languages and the desktop colours (the zones' list is set up
	// by the caller, which the host test does itself).
	z_listbox_init(&lang_list, &win);
	z_listbox_init(&theme_list, &win);
	z_listbox_init(&bt_list, &win);
	z_listbox_set_items(&bt_list, 0, bt_label, NULL);
	z_listbox_set_items(&theme_list, z_accent_theme_count + 1, theme_label, NULL);

	icons_init();
	read_values();
	widgets_init();
	read_auth();
}

// `run settings time`: the page whose name the argument begins.
static int page_named(const char *a) {
	size_t n = strlen(a);
	if (!n) return -1;
	for (int p = 0; p < P_COUNT; p++)
		if (!strncmp(pages[p].name, a, n)) return p;
	return -1;
}

int main(void) {

	printf("settings: starting\n");

	can_set_video = z_video_mode_present();
	res_avail = z_vmode_avail();
	can_theme = z_color_desktop_available();
	can_speed = z_pointer_speed_available();

	if (!can_set_video)
		printf("settings: this bitstream has no video mode register "
			"-- needs `make flash`, not `make dev-flash`\n");

	if (z_win_create_flags(&win, "settings", WIN_W, WIN_H, -1, -1,
		Z_WIN_FLAG_CLOSE_ICON | Z_WIN_FLAG_CLOSE_KILLS_OWNER) != Z_OK) {
		printf("settings: failed to create window -- is wm running?\n");
		return 1;
	}

	// The page to open on, if one was named. Taken even when empty:
	// leaving one pending would hand it to whatever opens next.
	{
		char arg[24];
		if (z_launch_arg_take(arg, sizeof(arg)) && page_named(arg) >= 0)
			page = page_named(arg);
	}

	dlg.parent = &win;
	dlg.on_msg = on_dialog_msg;
	dlg.user = NULL;

	z_listbox_init(&tz_list, &win);
	z_listbox_set_items(&tz_list, TZ_ITEMS, tz_label, NULL);

	startup();
	layout();
	repaint();

	for (;;) {

		z_msg_t msg;

		while (z_msg_read(&msg) == Z_OK) {

			switch (msg.subject) {

				case Z_WM_KEY:
					if (msg.obj.type != Z_UINT32) break;
					if (!Z_WM_UNPACK_KEY_PRESSED(msg.obj.val.uint32)) break;
					handle_key(Z_WM_UNPACK_KEY_KEYSYM(msg.obj.val.uint32),
						(uint8_t)Z_WM_UNPACK_KEY_MODIFIERS(msg.obj.val.uint32));
					break;

				case Z_WM_MOUSE:
					if (msg.obj.type == Z_UINT32)
						handle_mouse(msg.obj.val.uint32);
					break;

				case Z_BT_REPLY:
					if (msg.obj.type == Z_BLOB) bt_reply(&msg);
					break;

				default:
					on_dialog_msg(&msg, NULL);
					break;

			}

		}

		// Only the Bluetooth page polls (bt's state, every second);
		// otherwise block until something arrives.
		bt_poll();
		z_proc_wait(page == P_BT ? Z_TICK_HZ / 4 : 0);

	}

	return 0;

}
