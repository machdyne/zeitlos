/*
 * Host test and render for sw/apps/settings: the REAL settings.c, with
 * a scripted kernel that keeps /zeitlos.cfg in memory and a config
 * store loaded from it by the same parser the kernel uses.
 *
 *   sudo sysctl -w vm.mmap_min_addr=0      # see sw/common/tests/ztramp.h
 *   cc -std=gnu99 -Wall -no-pie -I sw/common -o /tmp/settings_render \
 *      sw/apps/settings/tests/render.c sw/common/zwin.c \
 *      sw/common/zwidget.c sw/common/zfont_data.c sw/common/zobj.c \
 *      sw/common/zeitlos.c sw/common/zfsapp.c sw/common/zcfg.c \
 *      sw/common/zrtc.c sw/common/zkbd.c sw/common/zspeak.c sw/common/zaccent.c \
 *      sw/common/zaccent_names.c
 *   /tmp/settings_render /tmp/settings
 *
 * Exit 0 pass, 1 fail, 77 skipped.
 *
 * The check that matters is the one the app exists to get right:
 * saving a setting through it leaves every OTHER line of the file --
 * comments, keys nothing here knows, lines that are not settings at
 * all -- exactly as it was. See docs/config.md.
 *
 * Dialogs are replaced by a scripted answer: zdialog.c needs a real wm
 * round trip, and what is being tested is what the app does with the
 * answer.
 */

#include "../../../common/tests/zrender.h"

#include <stdlib.h>
#include "zfs.h"		// the FS_SIZE/READ/WRITE argument blocks

// save() must not allocate: on the device an app's heap and stack share
// 16KB, and an 8KB malloc there failed with "out of memory" while
// succeeding here. Every allocation settings.c makes is counted, and
// the test fails if saving makes any.
static int app_allocs;
__attribute__((unused)) static void *counted_malloc(size_t n) { app_allocs++; return malloc(n); }
__attribute__((unused)) static char *counted_mallocfile(char *name) { (void)name; app_allocs++; return NULL; }
#define malloc(n) counted_malloc(n)
#define fs_mallocfile(n) counted_mallocfile(n)

#define main settings_main_unused
#include "../settings.c"
#undef main
#undef malloc
#undef fs_mallocfile

// -- scripted dialogs --

static const char *prompt_answer;	// NULL = the user cancels
static int confirms;

bool z_dialog_prompt(const z_dialog_ctx_t *c, const char *t, const char *m,
	const char *initial, char *out, int n) {
	(void)c; (void)t; (void)m; (void)initial;
	if (!prompt_answer || !*prompt_answer) return false;
	snprintf(out, (size_t)n, "%s", prompt_answer);
	return true;
}

// Masked prompts take their answers from a queue, one per prompt; an
// empty queue is Cancel.
static const char *secret_q[8];
static int secret_n, secret_i, secret_prompts;
static void secrets(const char *a, const char *b, const char *c) {
	secret_q[0] = a; secret_q[1] = b; secret_q[2] = c;
	secret_n = (a != NULL) + (b != NULL) + (c != NULL);
	secret_i = 0;
}
bool z_dialog_prompt_secret(const z_dialog_ctx_t *c, const char *t, const char *m,
	char *out, int n) {
	(void)c; (void)t; (void)m;
	secret_prompts++;
	if (secret_i >= secret_n) { out[0] = 0; return false; }
	snprintf(out, (size_t)n, "%s", secret_q[secret_i++]);
	return out[0] != 0;
}

void z_dialog_help(const z_dialog_ctx_t *c, const char *t, const char *x, const char *d) { (void)c; (void)t; (void)x; (void)d; }

static int confirm_answer = Z_DIALOG_YES;
int z_dialog_confirm(const z_dialog_ctx_t *c, const char *t, const char *m, int b) {
	(void)c; (void)t; (void)m; (void)b;
	confirms++;
	return confirm_answer;
}

// -- a scripted kernel: one file, and a store loaded from it --

static char file[Z_CFG_FILE_MAX + 1];	// always NUL-terminated at file_len
static int file_len = -1;		// -1: no file

static struct { char k[Z_CFG_KEY_MAX], v[Z_CFG_VAL_MAX]; } store[32];
static int store_n;
static uint32_t generation = 1;
static z_obj_t k_ok, k_fail;
static uint32_t ticks = 5000;
static void ticks_bump(void) { ticks += 2 * 732; }

// -- a scripted Z_SYS_AUTH: the kernel's rules, without the hashing --
static struct {
	bool has, writable, nosys;
	char pw[Z_AUTH_PW_MAX + 1];
	uint32_t boot, idle, console;
	int sets, policies, checks_bad;
} ka = { false, true, false, "", 0, 0, 0, 0, 0, 0 };

static bool ka_matches(const z_auth_args_t *a) {
	return a->pwlen == strlen(ka.pw) && !memcmp(a->pw, ka.pw, a->pwlen);
}

static void k_auth_script(z_auth_args_t *a) {
	if (ka.nosys) return;           // the wrapper's Z_AUTH_E_NOSYS stands
	a->result = Z_AUTH_OK;
	switch (a->op) {
	case Z_AUTH_STATUS:
		memset(a->st, 0, sizeof(*a->st));
		a->st->flags = (ka.has ? Z_AUTH_HAS_PASSWORD : 0) | (ka.writable ? Z_AUTH_WRITABLE : 0) |
			(ka.has && strlen(ka.pw) >= Z_AUTH_NET_MIN ? Z_AUTH_NET_OK : 0);
		a->st->lock_boot = ka.boot;
		a->st->lock_idle_min = ka.idle;
		a->st->lock_console = ka.console;
		break;
	case Z_AUTH_SET:
		if (ka.has && !ka_matches(a)) { a->result = Z_AUTH_E_BAD; ka.checks_bad++; break; }
		ka.sets++;
		ka.has = a->newlen > 0;
		snprintf(ka.pw, sizeof(ka.pw), "%.*s", (int)a->newlen, a->newlen ? a->newpw : "");
		break;
	case Z_AUTH_POLICY:
		if (ka.has && !ka_matches(a)) { a->result = Z_AUTH_E_BAD; ka.checks_bad++; break; }
		if (a->st->lock_idle_min > 1440) { a->result = Z_AUTH_E_INVAL; break; }
		ka.policies++;
		ka.boot = a->st->lock_boot;
		ka.idle = a->st->lock_idle_min;
		ka.console = a->st->lock_console;
		break;
	default:
		a->result = Z_AUTH_E_INVAL;
	}
}

static void store_load(void) {
	char k[Z_CFG_KEY_MAX], v[Z_CFG_VAL_MAX];
	int pos = 0;
	store_n = 0;
	generation++;
	while (file_len > 0 && pos < file_len) {
		int start = pos;
		while (pos < file_len && file[pos] != '\n') pos++;
		if (z_cfg_parse_line(file + start, (size_t)(pos - start), k, sizeof(k),
			v, sizeof(v)) == Z_CFG_LINE_ENTRY) {
			int i;
			for (i = 0; i < store_n; i++) if (!strcmp(store[i].k, k)) break;
			if (i == store_n && store_n < 32) store_n++;
			snprintf(store[i].k, sizeof(store[i].k), "%s", k);
			snprintf(store[i].v, sizeof(store[i].v), "%s", v);
		}
		pos++;
	}
}

// The flash key/value store: a few keys (cron's jobs, from Services).
static struct { char k[32]; char v[64]; bool used; } kv[8];

static void k_kv(z_kv_args_t *a) {
	int f = -1, free_ = -1;
	for (int i = 0; i < 8; i++) {
		if (kv[i].used && a->key && !strcmp(kv[i].k, a->key)) f = i;
		if (!kv[i].used && free_ < 0) free_ = i;
	}
	switch (a->op) {
	case Z_KV_GET:
		if (f < 0) { a->result = Z_KV_E_NOENT; return; }
		a->len = (uint32_t)strlen(kv[f].v);
		memcpy(a->val, kv[f].v, a->len);
		a->result = Z_KV_OK;
		return;
	case Z_KV_SET:
		if (f < 0) f = free_;
		if (f < 0) { a->result = Z_KV_E_NOSPC; return; }
		kv[f].used = true;
		snprintf(kv[f].k, sizeof(kv[f].k), "%s", a->key);
		snprintf(kv[f].v, sizeof(kv[f].v), "%.*s", (int)a->len, (const char *)a->val);
		a->result = Z_KV_OK;
		return;
	case Z_KV_DEL:
		if (f < 0) { a->result = Z_KV_E_NOENT; return; }
		kv[f].used = false;
		a->result = Z_KV_OK;
		return;
	default:
		a->result = Z_KV_E_NOSYS;
	}
}

static const char *kv_val(const char *k) {
	for (int i = 0; i < 8; i++) if (kv[i].used && !strcmp(kv[i].k, k)) return kv[i].v;
	return NULL;
}

static uint32_t *k_syscall(uint32_t id, uint32_t *args, uint32_t b) {

	(void)b;

	switch (id) {

	case Z_SYS_MSG_READ:
		return (uint32_t *)&k_fail;

	case Z_SYS_UPTIME:
		((z_obj_t *)args)->type = Z_UINT32;
		((z_obj_t *)args)->val.uint32 = ticks;
		return (uint32_t *)&k_ok;

	case Z_SYS_FS_SIZE: {
		z_fs_size_args_t *a = (z_fs_size_args_t *)args;
		a->size = (!strcmp(a->name, Z_CFG_PATH) && file_len > 0) ? (uint32_t)file_len : 0;
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_FS_READ: {
		z_fs_read_args_t *a = (z_fs_read_args_t *)args;
		a->len = 0;
		if (!strcmp(a->name, Z_CFG_PATH) && file_len > 0) {
			a->len = (uint32_t)file_len < a->maxlen ? (uint32_t)file_len : a->maxlen;
			memcpy(a->buf, file, a->len);
		}
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_FS_WRITE: {
		z_fs_write_args_t *a = (z_fs_write_args_t *)args;
		if (strcmp(a->name, Z_CFG_PATH) || a->len > Z_CFG_FILE_MAX) {
			a->written = 0;
			return (uint32_t *)&k_ok;
		}
		memcpy(file, a->buf, a->len);
		file_len = (int)a->len;
		file[file_len] = 0;
		a->written = a->len;
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_CFG_GET: {
		z_cfg_get_args_t *a = (z_cfg_get_args_t *)args;
		a->generation = generation;
		a->found = 0;
		for (int i = 0; a->key && i < store_n; i++)
			if (!strcmp(store[i].k, a->key)) {
				snprintf(a->val, a->vallen, "%s", store[i].v);
				a->found = 1;
			}
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_CFG_ENTRY: {
		z_cfg_entry_args_t *a = (z_cfg_entry_args_t *)args;
		a->found = 0;
		if (a->index < (uint32_t)store_n) {
			snprintf(a->key, a->keylen, "%s", store[a->index].k);
			snprintf(a->val, a->vallen, "%s", store[a->index].v);
			a->found = 1;
		}
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_CFG_RELOAD: {
		z_cfg_reload_args_t *a = (z_cfg_reload_args_t *)args;
		store_load();
		a->count = store_n;
		a->generation = generation;
		a->done = 1;
		return (uint32_t *)&k_ok;
	}

	case Z_SYS_AUTH:
		k_auth_script((z_auth_args_t *)args);
		return (uint32_t *)&k_ok;

	case Z_SYS_KV:
		k_kv((z_kv_args_t *)args);
		return (uint32_t *)&k_ok;

	default:
		return (uint32_t *)&k_ok;

	}

}

static bool k_install(void) {
	if ((uintptr_t)(void *)k_syscall > 0xFFFFFFFFu) return false;
	if (mmap((void *)0, 4096, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED)
		return false;
	// socctl, for z_video_mode_present(): reads 0, "no register".
	if (mmap((void *)0x70000000UL, 4096, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED)
		return false;
	k_ok.type = Z_UINT32; k_ok.val.uint32 = Z_OK;
	k_fail.type = Z_UINT32; k_fail.val.uint32 = Z_FAIL;
	*(volatile uint32_t *)0x0000000c = (uint32_t)(uintptr_t)k_syscall;
	return true;
}

// -- checks --

static int checks, failures;

static void expect(bool ok, const char *what) {
	checks++;
	if (!ok) { failures++; printf("  FAIL: %s\n", what); }
}

// Pointer at a content-relative point: press, then release.
static void click(int cx, int cy) {
	z_clip_t c;
	z_win_content_rect(&win, &c);
	handle_mouse(Z_WM_PACK_MOUSE(c.x0 + cx, c.y0 + cy, Z_MOUSE_BTN_LEFT, 1));
	handle_mouse(Z_WM_PACK_MOUSE(c.x0 + cx, c.y0 + cy, 0, 1));
}

// Clicks list row `row`, scrolling it into view first without selecting
// it (the row above is selected, then the click moves the selection).
static void click_row(int row) {
	z_listbox_select(&tz_list, row > 0 ? row - 1 : row);
	int r = row - tz_list.top;
	click(tz_list.x + 20, tz_list.y + 1 + r * (z_font_5x8.h + 2) + 4);
}

static void click_widget(int idx) {
	click(widgets[idx].x + widgets[idx].w / 2, widgets[idx].y + widgets[idx].h / 2);
}

// The focused control on the page shown, by its activate() name.
static int focused(void) { return global_of(ws->focused); }

static void render(const char *prefix, const char *name) {
	char path[256];
	z_render_clear();
	repaint();
	snprintf(path, sizeof(path), "%s-%s.pbm", prefix, name);
	z_render_write(path, &win, 2);
}

// Every page, as it looks now: NAME-pN.pbm
static void render_pages(const char *prefix, const char *name) {
	int was = page;
	bool sb = sidebar_focus;
	for (int p = 0; p < P_COUNT; p++) {
		char n[64];
		show_page(p);
		snprintf(n, sizeof(n), "%s-p%d-%s", name, p, pages[p].name);
		render(prefix, n);
	}
	show_page(was);
	sidebar_focus = sb;
}

int main(int argc, char **argv) {

	const char *prefix = argc > 1 ? argv[1] : "/tmp/settings";

	if (!z_render_open(&win, WIN_W, WIN_H) || !k_install()) {
		printf("settings render: skipped (cannot map fixed addresses)\n");
		return 77;
	}

	// -- 1. no file: defaults --
	printf("1. no /zeitlos.cfg\n");
	z_listbox_init(&tz_list, &win);
	z_listbox_set_items(&tz_list, TZ_ITEMS, tz_label, NULL);
	startup();                      // exactly as main() starts
	expect(page == P_DISPLAY && sidebar_focus, "it opens on Display, the keyboard on the categories");
	// On the board the Security buttons came up disabled (drawn as empty
	// boxes): widgets_init() had wiped what read_values() set. Checked
	// here, right after startup, not after a later re-read that hides it.
	expect(widgets[W_PW_SET].enabled && widgets[W_LOCK_EDIT].enabled && widgets[W_PW_SET].label,
		"the Security buttons are enabled and labelled at startup");
	layout();
	expect(!prefs[0].in_file && !tz_in_file, "nothing from the file");
	expect(!strcmp(tz_value, "UTC"), "time zone shows its default");
	expect(z_listbox_selected(&tz_list) == 0, "UTC row selected");

	// every row's value parses back to that row
	{
		bool round = true;
		char v[Z_CFG_VAL_MAX];
		for (int i = 0; i < TZ_ITEMS; i++) {
			tz_row_value(i, v, sizeof(v));
			if (tz_row_for(v) != i) { round = false; printf("  row %d '%s'\n", i, v); }
		}
		expect(round, "every list row saves a value that selects the same row");
	}
	render(prefix, "1-defaults");
	render_pages(prefix, "1");

	// -- the categories: clicked, and from the keyboard --
	{
		z_clip_t c;
		z_win_content_rect(&win, &c);
		click(30, MARGIN + P_SECURITY * SB_ROW_H + 10);
		expect(page == P_SECURITY && sidebar_focus, "clicking a category shows its page");
		handle_key(Z_KEY_DOWN, 0);
		expect(page == P_TERMINAL, "Down: the next category");
		handle_key(Z_KEY_HOME, 0);
		expect(page == P_DISPLAY, "Home: the first");
		handle_key(Z_KEY_UP, 0);
		expect(page == P_DISPLAY, "Up at the first stays");
		handle_key(Z_KEY_END, 0);
		expect(page == P_SYSTEM, "End: the last");
		handle_key(Z_KEY_PAGEUP, Z_KBD_MOD_LCTRL);
		expect(page == P_SERVICES && sidebar_focus, "Ctrl+PgUp from the list: the page before, still on the list");
		handle_key(Z_KEY_PAGEUP, Z_KBD_MOD_LCTRL);
		handle_key('\t', 0);
		expect(!sidebar_focus && focused() == W_EDIT_TERM, "Tab: into the page, its first control");
		handle_key(Z_KEY_PAGEUP, Z_KBD_MOD_LCTRL);
		expect(page == P_SECURITY && !sidebar_focus && focused() == W_PW_SET,
			"Ctrl+PgUp in a page: the page before, at its first control");
		handle_key(0x1b, 0);
		expect(sidebar_focus && ws->focused < 0, "Esc: back to the categories");
		handle_key('\t', Z_KBD_MOD_LSHIFT);
		expect(!sidebar_focus && focused() == W_LOCK_EDIT, "Shift+Tab: into the page from its end");
		handle_key(Z_KEY_LEFT, 0);
		expect(!sidebar_focus && focused() == W_PW_SET, "Left: the control before");
		handle_key(Z_KEY_LEFT, 0);
		expect(sidebar_focus, "Left from the first control: the categories");
		click_widget(W_PW_SET);
		click(30, MARGIN + P_DISPLAY * SB_ROW_H + 10);
		expect(page == P_DISPLAY, "back to Display");
		(void)c;
	}

	// the launch argument names a page
	expect(page_named("time") == P_TIME && page_named("sec") == P_SECURITY &&
		page_named("nope") < 0 && page_named("") < 0, "`run settings time`: pages by name");

	// Widgets must stay inside the content area and clear of each other.
	{
		int cw = z_win_content_w(&win), ch = z_win_content_h(&win);
		bool inside = true;
		for (int i = 0; i < W_COUNT; i++) {
			// a resolution this machine does not have is parked off
			// the window, disabled (layout())
			if (i >= W_RES0 && i <= W_RES_LAST && !widgets[i].enabled) continue;
			// so is sound over HDMI on a bitstream without it
			if (i == W_TOGGLE_HDMI && !widgets[i].enabled) continue;
			if (widgets[i].x < 0 || widgets[i].y < 0 ||
				widgets[i].x + widgets[i].w > cw || widgets[i].y + widgets[i].h > ch)
				inside = false;
		}
		expect(inside, "every control inside the window");
		expect(y_status + LINE_H <= ch, "status line inside the window");
	}

	// All seven resolutions (a 45F board): two rows of four, inside the
	// window and clear of each other, and what is below still fits.
	{
		int cw = z_win_content_w(&win), ch = z_win_content_h(&win);
		uint32_t was = res_avail;
		bool ok = true;
		res_avail = 0x7fu;
		for (int i = 0; i < Z_VMODE_COUNT; i++) widgets[W_RES0 + i].enabled = true;
		layout();
		expect(res_rows == 2, "seven resolutions: two rows");
		for (int i = W_RES0; i <= W_RES_LAST; i++) {
			if (widgets[i].x < 0 || widgets[i].y < 0 ||
				widgets[i].x + widgets[i].w > cw || widgets[i].y + widgets[i].h > ch)
				ok = false;
			for (int j = W_RES0; j < i; j++)
				if (widgets[i].x < widgets[j].x + widgets[j].w && widgets[j].x < widgets[i].x + widgets[i].w &&
					widgets[i].y < widgets[j].y + widgets[j].h && widgets[j].y < widgets[i].y + widgets[i].h)
					ok = false;
		}
		expect(ok, "seven resolutions: every button inside, none over another");
		expect(theme_list.y > widgets[W_RES_LAST].y + widgets[W_RES_LAST].h &&
			theme_list.y + theme_list.h <= y_status, "seven resolutions: the theme list below them, above the status line");
		res_avail = was;
		for (int i = 0; i < Z_VMODE_COUNT; i++)
			widgets[W_RES0 + i].enabled = (res_avail & (1u << i)) != 0;
		layout();
		expect(res_rows == 1, "one resolution: one row again");
	}

	// -- pointer speed: shown, saved, read back --
	// (the register itself is not here: z_pointer_speed_set() finds no
	// USB host on the build machine and writes nothing)
	expect(!can_speed && !widgets[W_SPEED_NEXT].enabled, "no USB host here: speed fixed, buttons off");
	can_speed = true;
	read_values();
	expect(speed_idx == Z_POINTER_LEVEL_NORMAL && !speed_in_file, "speed: normal, the default");
	step_speed(1);
	expect(speed_idx == Z_POINTER_LEVEL_NORMAL + 1 && speed_in_file, "speed: one faster, saved");
	expect(strstr(file, "system.mouse.speed: 19") != NULL, "  as system.mouse.speed: 19");
	for (int i = 0; i < 20; i++) step_speed(1);
	expect(speed_idx == Z_POINTER_LEVELS - 1 && strstr(file, "system.mouse.speed: 63"),
		"speed: the fastest is the end, 63");
	for (int i = 0; i < 40; i++) step_speed(-1);
	expect(speed_idx == 0 && strstr(file, "system.mouse.speed: 4"), "speed: the slowest, 4");
	render(prefix, "1b-speed-slowest");
	while (speed_idx < Z_POINTER_LEVEL_NORMAL) step_speed(1);
	expect(speed_idx == Z_POINTER_LEVEL_NORMAL && !strstr(file, "system.mouse.speed"),
		"speed: back to normal removes the line");
	// a value typed into the file goes to the nearest level
	file_len = snprintf(file, sizeof(file), "system.mouse.speed: 30\n");
	store_load();
	read_values();
	expect(speed_idx == 12, "speed: 30 in the file shows as the level of 32");
	file_len = 0;
	file[0] = 0;
	store_load();
	can_speed = false;
	read_values();

	// -- 2. a file with things settings does not know about --
	printf("2. editing preserves the rest of the file\n");
	file_len = snprintf(file, sizeof(file),
		"# my config\r\n"
		"\r\n"
		"apps.someone.else: keep this = exactly\r\n"
		"system.rtc.timezone: UTC\r\n"
		"not a valid line!\r\n"
		"apps.term.auto_connect: port repl0\r\n");
	store_load();
	read_values();
	expect(prefs[0].in_file && !strcmp(prefs[0].value, "port repl0"), "auto_connect read");
	expect(other_keys == 1, "one other key counted");
	render(prefix, "2-from-file");

	// Tab order on Keyboard: layouts, the Japanese switch, then out to
	// the categories; on Date & time the list comes first.
	focus_sidebar(true);
	show_page(P_KEYBOARD);
	handle_key('\t', 0);
	expect(focused() == W_EDIT_KBD, "Keyboard: Tab reaches Edit");
	handle_key('\t', 0);
	expect(focused() == W_TOGGLE_JA, "then the Japanese text switch");
	handle_key('\t', 0);
	expect(sidebar_focus, "Tab from the last control: back to the categories");
	show_page(P_LANG);
	handle_key('\t', 0);
	expect(list_focus && page_list() == &lang_list, "Language: Tab enters its list (docs/i18n.md)");
	expect(z_listbox_selected(&lang_list) >= 0 && lang_rows[z_listbox_selected(&lang_list)] == lang_idx,
		"  the language in use is the one selected");
	handle_key('\t', 0);
	expect(sidebar_focus, "  and Tab leaves it");
	show_page(P_TIME);
	handle_key('\t', 0);
	expect(list_focus && ws->focused < 0, "Date & time: Tab enters the list first");

	// type-to-find, then Enter saves
	// "mu" is Mumbai (it sorts first); "mun" is Munich
	handle_key('m', 0);
	handle_key('u', 0);
	expect(z_listbox_selected(&tz_list) >= 1 &&
		!strcmp(z_tz_cities[z_listbox_selected(&tz_list) - 1].city, "Mumbai"),
		"typing 'mu' finds Mumbai");
	handle_key('n', 0);
	expect(z_listbox_selected(&tz_list) >= 1 &&
		!strcmp(z_tz_cities[z_listbox_selected(&tz_list) - 1].city, "Munich"),
		"typing 'mun' finds Munich");
	expect(!strstr(file, "Munich"), "selecting alone writes nothing");
	expect(widgets[W_SET_TZ].enabled, "Set time zone enabled once a different zone is selected");
	expect(strstr(status, "Munich selected") != NULL, "status line says how to use it");
	handle_key(0x0d, 0);
	expect(strstr(file, "system.rtc.timezone: Munich\n") != NULL, "Enter saves the zone");
	expect(app_allocs == 0, "saving allocates nothing (static buffers)");
	expect(!widgets[W_SET_TZ].enabled, "Set disabled once the selection is the zone in use");
	expect(strstr(file, "# my config\r\n\r\napps.someone.else: keep this = exactly\r\n") == file,
		"comment, blank line and unknown key untouched");
	expect(strstr(file, "not a valid line!\r\n") != NULL, "invalid line untouched");
	expect(strstr(file, "apps.term.auto_connect: port repl0\r\n") != NULL,
		"the other known key untouched");
	expect(!strcmp(tz_value, "Munich") && tz_in_file, "reloaded value shown");
	render(prefix, "3-after-edit");

	// a repeated letter walks the matches: Nairobi, then New York
	tz_list.find_tick = 0;
	ticks_bump();
	handle_key('n', 0);
	int first = z_listbox_selected(&tz_list);
	handle_key('n', 0);
	int second = z_listbox_selected(&tz_list);
	expect(first >= 1 && !strcmp(z_tz_cities[first - 1].city, "Nairobi") &&
		second >= 1 && !strcmp(z_tz_cities[second - 1].city, "New York"),
		"repeating a letter moves to the next match");

	// A letter jumps to the FIRST row with it; the same letter again
	// walks the matches; a fresh press on a row that already starts
	// with it moves on rather than staying put.
	{
		#define SEL_CITY() (z_listbox_selected(&tz_list) >= 1 && \
			z_listbox_selected(&tz_list) <= z_tz_city_count ? \
			z_tz_cities[z_listbox_selected(&tz_list) - 1].city : "?")
		ticks_bump();
		z_listbox_select(&tz_list, tz_row_for("Tokyo"));
		handle_key('b', 0);
		expect(!strcmp(SEL_CITY(), "Bangkok"), "B from Tokyo is Bangkok");
		handle_key('b', 0);
		expect(!strcmp(SEL_CITY(), "Beijing"), "B again is Beijing");
		handle_key('b', 0);
		expect(!strcmp(SEL_CITY(), "Berlin"), "and again Berlin");
		ticks_bump();
		z_listbox_select(&tz_list, tz_row_for("Brussels"));
		handle_key('b', 0);
		expect(!strcmp(SEL_CITY(), "Bucharest"),
			"B on Brussels, after a pause, moves on (used to stay put)");
		ticks_bump();
		handle_key('B', Z_KBD_MOD_LSHIFT);
		expect(!strcmp(SEL_CITY(), "Buenos Aires"), "capital B works the same");
		ticks_bump();
		handle_key('b', 0);
		expect(!strcmp(SEL_CITY(), "Bangkok"), "wraps back to the first B");
		ticks_bump();
		handle_key('x', 0);
		expect(!strcmp(SEL_CITY(), "Bangkok"), "a letter with no rows leaves the selection");
	}

	handle_key(Z_KEY_END, 0);
	expect(z_listbox_selected(&tz_list) == TZ_ITEMS - 1, "End reaches UTC+14");
	handle_key('\t', 0);
	expect(!list_focus && focused() == W_SET_TZ,
		"Tab leaves the list for Set while the selection is unsaved");

	char before[sizeof(file)];
	memcpy(before, file, sizeof(file));

	// cancel writes nothing
	prompt_answer = NULL;
	activate(W_EDIT_TERM);
	expect(!memcmp(before, file, sizeof(file)), "cancel writes nothing");

	// 'default' removes the line
	prompt_answer = "default";
	activate(W_EDIT_TERM);
	expect(strstr(file, "auto_connect") == NULL, "'default' removes the line");
	expect(strstr(file, "apps.someone.else: keep this = exactly") != NULL,
		"unknown key still there after a removal");
	expect(!prefs[0].in_file, "auto_connect back to its default");

	prompt_answer = "telnet bbs.example.com";
	activate(W_EDIT_TERM);
	expect(strstr(file, "apps.term.auto_connect: telnet bbs.example.com\n") != NULL,
		"auto_connect appended");

	prompt_answer = "launch the missiles";
	confirms = 0;
	memcpy(before, file, sizeof(file));
	activate(W_EDIT_TERM);
	expect(confirms == 1 && !memcmp(before, file, sizeof(file)),
		"a value that is not a connection is refused");

	// with the keyboard on the categories, a letter on Date & time
	// still goes to the list
	focus_sidebar(true);
	ticks_bump();
	handle_key('b', 0);
	expect(list_focus && !sidebar_focus && !strcmp(SEL_CITY(), "Bangkok"),
		"a letter on the categories moves focus to the list and jumps");
	expect(!strstr(file, "Bangkok"), "jumping does not save");
	handle_key('\t', 0);
	// ... and on another page, a letter does nothing
	focus_sidebar(true);
	show_page(P_MOUSE);
	z_listbox_select(&tz_list, 0);
	handle_key('b', 0);
	expect(z_listbox_selected(&tz_list) == 0 && sidebar_focus, "a letter on Mouse moves nothing");
	show_page(P_TIME);

	// -- the mouse path: single click selects, the button saves --
	ticks_bump();
	click_row(tz_row_for("Berlin"));
	expect(z_listbox_selected(&tz_list) == tz_row_for("Berlin"), "single click selects Berlin");
	expect(!strstr(file, "Berlin"), "a single click does not save");
	expect(widgets[W_SET_TZ].enabled && strstr(status, "Berlin selected"),
		"button enabled and the hint shown");
	render(prefix, "5-selected-unsaved");
	click_widget(W_SET_TZ);
	expect(strstr(file, "system.rtc.timezone: Berlin\n") != NULL, "clicking Set time zone saves");
	expect(!strcmp(tz_value, "Berlin") && !widgets[W_SET_TZ].enabled,
		"now in use; button disabled again");
	expect(strstr(status, "saved") != NULL, "status confirms the save");
	expect(list_focus, "focus returns to the list after Set");

	// Tab from the list goes to Set while there is something to set
	ticks_bump();
	handle_key('t', 0);			// Taipei
	handle_key('\t', 0);
	expect(!list_focus && focused() == W_SET_TZ, "Tab from the list reaches Set");
	handle_key(0x0d, 0);
	expect(strstr(file, "system.rtc.timezone: Taipei\n") != NULL, "Enter on Set saves");
	handle_key('\t', 0);

	// a hand-written offset with minutes has no row, and is shown
	file_len = snprintf(file, sizeof(file), "system.rtc.timezone: UTC+5:30\n");
	store_load();
	read_values();
	expect(z_listbox_selected(&tz_list) < 0 && !strcmp(tz_value, "UTC+5:30"),
		"a value with no row: no selection, value still shown");

	render(prefix, "4-final");

	// -- 6. security: the password and the screen lock --
	printf("6. security\n");
	read_values();
	expect(auth_ok && !strcmp(widgets[W_PW_SET].label, "Set") && !widgets[W_PW_REMOVE].enabled,
		"no password: Set, and Remove disabled");
	{
		char d[80];
		describe_lock(d, sizeof(d));
		expect(!strcmp(d, "only on Super+L"), "no lock policy described as such");
	}
	render(prefix, "6-security-none");

	// Security's buttons, in order
	focus_sidebar(true);
	show_page(P_SECURITY);
	handle_key('\t', 0);
	expect(focused() == W_PW_SET, "Security: Tab reaches the password button");
	handle_key('\t', 0);
	expect(focused() == W_LOCK_EDIT, "then the screen lock's (Remove is off: no password)");

	secrets("correct horse", "correct horse", NULL);
	activate(W_PW_SET);
	expect(ka.has && !strcmp(ka.pw, "correct horse") && ka.sets == 1, "set a password");
	expect(!strcmp(status, "password set"), "status: password set");
	expect(!strcmp(widgets[W_PW_SET].label, "Change") && widgets[W_PW_REMOVE].enabled,
		"with a password: Change, and Remove enabled");

	secrets("nope", "new-one-long", "new-one-long");
	activate(W_PW_SET);
	expect(!strcmp(ka.pw, "correct horse") && strstr(status, "wrong password"),
		"a wrong current password changes nothing");

	secrets("correct horse", "aaaa", "bbbb");
	int sets_before = ka.sets;
	activate(W_PW_SET);
	expect(ka.sets == sets_before && strstr(status, "differ"), "two different new passwords: no call");

	secrets("correct horse", NULL, NULL);
	activate(W_PW_SET);
	expect(ka.sets == sets_before && !strcmp(ka.pw, "correct horse"), "cancel at the new password");

	secrets("correct horse", "short", "short");
	activate(W_PW_SET);
	expect(!strcmp(ka.pw, "short") && strstr(status, "too short for network"),
		"a short password is accepted, with the network warning");
	{
		char d[80];
		describe_password(d, sizeof(d));
		expect(strstr(d, "too short") != NULL, "and the row says so");
	}

	// the lock policy: yes to both questions, 5 minutes, the password
	confirm_answer = Z_DIALOG_YES;
	prompt_answer = "5";
	secrets("short", NULL, NULL);
	activate(W_LOCK_EDIT);
	expect(ka.boot == 1 && ka.idle == 5 && ka.console == 1 && ka.policies == 1,
		"policy saved: boot, 5 min, console");
	{
		char d[80];
		describe_lock(d, sizeof(d));
		expect(!strcmp(d, "at start, after 5 min idle, console too"), "policy described");
	}
	render(prefix, "7-security-set");

	prompt_answer = "99999";
	secrets("short", NULL, NULL);
	activate(W_LOCK_EDIT);
	expect(ka.policies == 1 && strstr(status, "0 to 1440"), "an out-of-range minute count is refused");

	prompt_answer = "5x";
	activate(W_LOCK_EDIT);
	expect(ka.policies == 1, "a minute count with a letter in it is refused");

	confirm_answer = Z_DIALOG_CANCEL;
	activate(W_LOCK_EDIT);
	expect(ka.policies == 1, "cancel at the first question changes nothing");

	confirm_answer = Z_DIALOG_NO;
	prompt_answer = "0";
	secrets("wrong", NULL, NULL);
	activate(W_LOCK_EDIT);
	expect(ka.boot == 1 && strstr(status, "wrong password"), "policy with a wrong password refused");

	secrets("short", NULL, NULL);
	activate(W_LOCK_EDIT);
	expect(ka.boot == 0 && ka.idle == 0 && ka.console == 0, "policy turned off");

	// remove
	confirm_answer = Z_DIALOG_NO;
	secret_prompts = 0;
	activate(W_PW_REMOVE);
	expect(ka.has && secret_prompts == 0, "declining the removal asks for nothing");
	confirm_answer = Z_DIALOG_YES;
	secrets("short", NULL, NULL);
	activate(W_PW_REMOVE);
	expect(!ka.has && strstr(status, "removed"), "password removed");
	expect(!widgets[W_PW_REMOVE].enabled, "Remove disabled again");

	// without the flash writer, and on a kernel without Z_SYS_AUTH
	ka.writable = false;
	read_auth();
	expect(!widgets[W_PW_SET].enabled && !widgets[W_LOCK_EDIT].enabled,
		"read-only store: the buttons are disabled");
	ka.writable = true;
	ka.nosys = true;
	read_auth();
	{
		char d[80];
		describe_password(d, sizeof(d));
		expect(!auth_ok && !widgets[W_PW_SET].enabled && strstr(d, "no password support"),
			"an old kernel: disabled, and says why");
	}
	ka.nosys = false;
	read_auth();

	// -- 8. desktop colour themes --
	printf("8. desktop colour themes\n");
	{
		char d[80];
		describe_theme(d, sizeof(d));
		show_page(P_DISPLAY);
		expect(!can_theme && !page_list() && strstr(d, "not on this bitstream"),
			"no desktop colour: the row says so, and there is no list");
		can_theme = true;
		read_values();
		describe_theme(d, sizeof(d));
		expect(colour_on && theme_idx == 0 && strstr(d, "Phosphor") && strstr(d, "(default)"),
			"nothing in the file: phosphor, default");
		expect(page_list() == &theme_list && z_listbox_selected(&theme_list) == 1,
			"the list: Off, then the themes; phosphor selected");
		handle_key('\t', 0);
		while (!list_focus && !sidebar_focus) handle_key('\t', 0);
		expect(list_focus, "Tab reaches the list after the display colours");
		handle_key(Z_KEY_DOWN, 0);
		expect(strstr(file, "system.video.desktop_theme: slate\n") && theme_idx == 1 && theme_in_file,
			"Down: the next theme, saved at once");
		handle_key(Z_KEY_UP, 0);
		expect(!strstr(file, "desktop_theme") && theme_idx == 0, "Up: back to phosphor, no line");
		handle_key(Z_KEY_HOME, 0);
		expect(strstr(file, "system.video.desktop_colour: no\n") && !colour_on, "Home: Off");
		describe_theme(d, sizeof(d));
		expect(!strcmp(d, "off"), "the row says off");
		handle_key(Z_KEY_END, 0);
		expect(colour_on && theme_idx == z_accent_theme_count - 1 && !strstr(file, "desktop_colour"),
			"End: the last theme, on again");
		render(prefix, "8-theme");
		// custom colours in the file: shown, and cleared by a choice
		save("system.video.desktop_accents", "112,EEF");
		describe_theme(d, sizeof(d));
		expect(theme_custom && strstr(d, "custom"), "custom accents shown as such");
		handle_key(Z_KEY_HOME, 0);
		expect(!colour_on && theme_custom, "Off: the custom colours kept");
		handle_key(Z_KEY_DOWN, 0);
		expect(!theme_custom && !strstr(file, "desktop_accents") && colour_on && theme_idx == 0,
			"then phosphor, and the custom accents dropped");
		expect(strstr(file, "system.rtc.timezone: UTC+5:30\n") != NULL, "the rest of the file kept");
	}

	// The resolution's question: when wm goes back (Esc, Go back, or
	// fifteen seconds), its Z_WM_SCREEN replaces the "Keep...?" line.
	{
		z_msg_t m;
		memset(&m, 0, sizeof(m));
		set_status("Keep the new resolution? (wm asks; it goes back in 15 s)");
		res_trial = Z_VMODE_1280X720;
		res_asked = false;
		res_back_by = 0;
		m.subject = Z_WM_SCREEN;
		m.obj = z_obj_uint32(Z_WM_PACK_SCREEN(Z_VMODE_1280X720, 1280, 720));
		on_dialog_msg(&m, NULL);
		expect(res_trial == Z_VMODE_1280X720 && strstr(status, "Keep"),
			"the switch itself: the question stays");
		m.obj = z_obj_uint32(Z_WM_PACK_SCREEN(Z_VMODE_640X480, 640, 480));
		on_dialog_msg(&m, NULL);
		expect(res_trial < 0 && strstr(status, "back to 640x480") && !strstr(status, "Keep"),
			"gone back: the status line says so");
		set_status("");
	}

	render_pages(prefix, "9");

	printf("--- final /zeitlos.cfg ---\n%.*s--- end ---\n", file_len, file);
	// -- Services: the BBS at start, as cron's two at-boot jobs --
	{
		printf("services\n");
		show_page(P_SERVICES);
		read_values();
		expect(!svc_on[0] && !strcmp(widgets[W_SVC0].label, "Turn on"), "Services: the BBS off, Turn on");
		activate(W_SVC0);
		const char *f = kv_val("apps.cron.job.fed"), *bb = kv_val("apps.cron.job.bbs");
		expect(f && !strcmp(f, "at boot fed") && bb && !strcmp(bb, "at boot bbs"), "on: cron starts fed and the BBS at boot");
		read_values();
		expect(svc_on[0] && !strcmp(widgets[W_SVC0].label, "Turn off"), "read back: on, Turn off");
		render(prefix, "services-bbs-on");
		activate(W_SVC0);
		expect(!kv_val("apps.cron.job.fed") && !kv_val("apps.cron.job.bbs"), "off: both jobs gone");
		activate(W_SVC0 + 1);
		read_values();
		expect(svc_on[1] && strstr(file, "system.tts.enabled") && strstr(file, "yes"), "speech on: system.tts.enabled in the file");
		activate(W_SVC0 + 1);
	}

	// -- system.start: what the machine opens with (docs/config.md) --
	{
		printf("system.start\n");
		show_page(P_SYSTEM);
		read_values();
		char d[96];
		describe(&prefs[3], d, sizeof(d));
		expect(!prefs[3].in_file && strstr(d, "the desktop") != NULL, "system.start: absent reads as the desktop");
		int before = confirms;
		prompt_answer = "text /home/book.txt";
		activate(W_EDIT_START);
		expect(strstr(file, "system.start: text /home/book.txt\n") != NULL, "  saved with its argument");
		prompt_answer = "/apps/text";
		activate(W_EDIT_START);
		expect(confirms == before + 1 && strstr(file, "system.start: text /home/book.txt\n") != NULL,
			"  a value that is not an app's name: refused, nothing written");
		prompt_answer = "desktop";
		activate(W_EDIT_START);
		expect(strstr(file, "system.start") == NULL, "  'desktop' removes the line");
		prompt_answer = NULL;
		render(prefix, "10-system-start");
	}

	// -- 9. Bluetooth: the page from bt's state, and a pairing's passkey --
	{
		static const char st[] =
			"C\tready\t00:1a:7d:da:71:13\t4.0\t1\t0\tQualcomm (CSR), CSR8510 A10\tidle\n"
			"B\tdc:2c:26:01:02:03\t0\tkeyboard+mouse\t2\tRii i8+\n"
			"S\tc6:05:04:03:02:01\t1\t1\t-52\tkeyboard\tMX Keys Mini\n"
			"S\t16:15:14:13:12:11\t0\t0\t-70\tphone\tPixel 7\n";
		static struct { z_bt_rep_t h; char t[160]; } rp;
		static z_blob_t bl;
		z_msg_t m;
		printf("9. Bluetooth\n");
		show_page(P_BT);
		memset(&m, 0, sizeof m);
		rp.h.result = 0; rp.h.len = sizeof st - 1; rp.h.flags = 0;
		bt_take_state(st, sizeof st - 1);
		bt_update_buttons();
		expect(bt_nrows == 3 && bt_rows[0].paired && bt_rows[0].link == 2, "the paired keyboard, connected, first");
		expect(!bt_rows[1].paired && bt_rows[1].le && bt_rows[1].rssi == -52, "a device found, LE, with its signal");
		expect(widgets[W_BT_SEARCH].enabled && !widgets[W_BT_PAIR].enabled, "Search; nothing to pair on a paired row");
		expect(widgets[W_BT_CONNECT].enabled && !strcmp(widgets[W_BT_CONNECT].label, "Disconnect"),
			"a connected device: Disconnect");
		z_listbox_select(&bt_list, 1);
		bt_update_buttons();
		expect(widgets[W_BT_PAIR].enabled && !widgets[W_BT_FORGET].enabled, "a device found: Pair, nothing to forget");
		repaint();
		render(prefix, "9-bluetooth");
		// a pairing's passkey arrives before its answer
		memcpy(rp.t, "type 482913 on the keyboard, then Enter\n", 40);
		rp.h.len = 40; rp.h.flags = Z_BT_REP_MORE;
		bl.data = (uint8_t *)&rp; bl.len = sizeof rp.h + rp.h.len;
		m.subject = Z_BT_REPLY; m.tag = BT_TAG_PAIR; m.obj.type = Z_BLOB; m.obj.val.ptr = &bl;
		snprintf(bt_busy, sizeof bt_busy, "pair");
		bt_reply(&m);
		expect(!strcmp(bt_passkey, "Type 482913 on the keyboard, then Enter"), "the passkey is shown");
		expect(widgets[W_BT_PAIR].enabled && !strcmp(widgets[W_BT_PAIR].label, "Cancel"), "while pairing: Cancel");
		render(prefix, "9-bluetooth-passkey");
		memcpy(rp.t, "paired with MX Keys Mini\n", 25);
		rp.h.len = 25; rp.h.flags = 0;
		bl.len = sizeof rp.h + rp.h.len;
		bt_reply(&m);
		expect(!bt_passkey[0] && !strcmp(status, "paired with MX Keys Mini"), "done: the passkey goes, the answer stays");
	}

	printf("settings render: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;

}
