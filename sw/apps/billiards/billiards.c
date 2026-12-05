/*
 * Zeitlos billiards -- pool, snooker and carom, seen from above.
 *
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A dual app (docs/app_kinds.md): a resizable black-and-white window
 * on the desktop, and the same table on a 320x240 screen in colour --
 * in the window (F10, or the colour icon) or full screen (F11).
 * docs/billiards_app.md; the physics, docs/billiards_physics.md.
 *
 * -- who does what --
 *
 *   bl_phys    the physics, and bl_table the tables
 *   bl_game    the balls, the racks, the rules
 *   bl_play    the session: the cue, the shot computed ahead, replay
 *   bl_view    the picture, composed on a canvas, and the pointer
 *   bl_face    the canvas on the screen face (the arcade runtime)
 *   billiards.c  this file: the window, the two faces, sound, speech
 *
 * Nothing but this file and bl_face/bl_sound does I/O, which is what
 * lets the host tests drive the shipped code.
 *
 * -- one canvas, two ways to show it --
 *
 * As mahjong: the table is composed in memory and copied, only where
 * something changed -- on the desktop face with z_fb_hw_blit_mem()
 * into the window's visible pieces, on the screen face by the
 * runtime's paint() (bl_face.c). The canvas's memory is one static
 * array the faces take turns with.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/zeitlos.h"
#include "../../common/zwin.h"
#include "../../common/zwm.h"
#include "../../common/zgfx.h"
#include "../../common/zsoc.h"
#include "../../common/zkbd.h"
#include "../../common/zdialog.h"
#include "../../common/zspeak.h"
#include "../../common/ztts.h"
#include "../../common/games/zarcade.h"
#include "../../common/games/zsfx.h"

#include "bl_face.h"
#include "bl_sound.h"

/* the window: a 600 x 380 table and panel inside */
#define WIN_W 604
#define WIN_H 395

static z_win_t   win;
static bl_play_t P;

static bool running = true;
static bool scr;                /* the screen face: the runtime has the window */
static bool want_desktop;
static bool hw_blit;
static bool sound_ok;
static int  cw, ch;             /* the desktop canvas, as last set up */
static int  ox, oy;             /* where it sits on the screen */
static uint32_t last_tick;      /* the desktop face's frames, from the tick clock */
static uint32_t pad_held, pad_pressed;

static char help_text[2048];

static ar_desc_t desc = {
	.name = "billiards",
	.help_title = "Billiards help",
	.help_text = help_text,
	.help_doc = "billiards_app",
	.paint = bl_face_paint,
	.pointer = true,
};

/* -- the desktop face -- */

/* Canvas rectangle (x, y, w, h) onto the window, into the parts nothing covers */
static void blit(int x, int y, int w, int h)
{
	z_clip_t c;
	int dx, dy, i, passes;

	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > bl_cv.w) w = bl_cv.w - x;
	if (y + h > bl_cv.h) h = bl_cv.h - y;
	if (w <= 0 || h <= 0) return;

	z_win_content_rect(&win, &c);
	dx = c.x0 + x;
	dy = c.y0 + y;
	if (!hw_blit) {
		int px, py;

		for (py = 0; py < h; py++)
			for (px = 0; px < w; px++)
				z_fb_set_pixel(dx + px, dy + py, bl_cv_get(&bl_cv, x + px, y + py), &c);
		return;
	}
	/* the scissor is the blitter's, kept between calls: set per piece, reset after */
	passes = z_gfx_visible_count();
	if (passes < 1) passes = 1;
	for (i = 0; i < passes; i++) {
		z_clip_t r;

		r.x0 = dx; r.y0 = dy; r.x1 = dx + w - 1; r.y1 = dy + h - 1;
		if (!z_gfx_blit_scissor(i, &r)) continue;
		z_fb_hw_blit_mem(bl_cv.plane[0], bl_cv.stride * 4, x, y, dx, dy, w, h);
	}
	z_gfx_blit_scissor_reset();
}

/* the canvas set up for the window's content as it is now */
static void desk_setup(bool force)
{
	z_clip_t c;
	int w, h;

	z_win_content_rect(&win, &c);
	w = c.x1 - c.x0 + 1;
	h = c.y1 - c.y0 + 1;
	ox = c.x0;
	oy = c.y0;
	if (w > 640) w = 640;
	if (h > 480) h = 480;
	if (w < 64) w = 64;
	if (h < 64) h = 64;
	if (w == cw && h == ch && !force && !P.relayout) return;
	cw = w;
	ch = h;
	P.relayout = false;
	P.desk = true;
	bl_cv_setup(&bl_cv, bl_cvmem, BL_CV_WORDS, cw, ch, 0, bl_inks, NULL);
	bl_view_layout(&bl_v, &P, cw, ch, false, 0);
}

static void desk_paint(void)
{
	desk_setup(false);
	bl_view_render_all(&bl_v, &P, &bl_cv);
	blit(0, 0, bl_cv.w, bl_cv.h);
}

static void desk_show(int x, int y, int w, int h)
{
	blit(x, y, w, h);
}

/* -- the screen face -- */

static void screen_on(bool full)
{
	if (!scr) {
		scr = true;
		bl_face_begin(full);
		ar_attach(&win, &desc);
		ar_set_colours(64);
		bl_face_palette(&P);
		pad_held = pad_pressed = 0;
	}
	if (full && !ar_set_fullscreen(true))
		puts("billiards: this bitstream has no game mode");
}

static void screen_off(void)
{
	want_desktop = false;
	if (!scr) return;
	ar_detach();
	scr = false;
	bl_face_end();
	cw = ch = 0;    /* set up again at wm's REDRAW */
	last_tick = z_uptime_ticks();
}

/* -- what happened, onto the screen, the speakers and speech -- */

static void flush(void)
{
	if (scr) {
		if (P.relayout && bl_face_ready)
			bl_face_check(&P);
		bl_face_update(&P);
	} else if (cw) {
		if (P.relayout)
			desk_paint();
		else
			bl_view_update(&bl_v, &P, &bl_cv, desk_show);
	}
	if (P.say[0]) {
		z_speak(P.say, Z_TTS_F_INTERRUPT);
		P.say[0] = 0;
	}
	if (sound_ok)
		bl_sound_play(&P);
	P.nsnd = 0;
}

/* -- input -- */

static void help_on_msg(z_msg_t *msg, void *user)
{
	(void)user;
	if (msg->subject == Z_WM_SET_CLIP) {
		z_win_apply_clip(&win, &msg->obj);
	} else if (msg->subject == Z_WM_REDRAW && msg->obj.type == Z_UINT32 &&
		   z_win_redraw_id(msg->obj.val.uint32) == win.id) {
		z_win_apply_redraw(&win, msg->obj.val.uint32);
		desk_paint();
		z_win_redraw_done(&win);
	}
}

static void show_help(void)
{
	z_dialog_ctx_t ctx = { &win, help_on_msg, NULL };

	z_dialog_help(&ctx, "Billiards help", help_text, "billiards_app");
	desk_paint();
}

static void key(uint32_t sym, bool pressed, int mods)
{
	if (!pressed) return;
	if (!scr) {
		/* the desktop face's; on the screen face the runtime's */
		if (sym == Z_KEY_FULL_SCREEN) { screen_on(true); return; }
		if (sym == Z_KEY_COLOUR) { screen_on(false); return; }
		if (sym == Z_KEY_HELP) { show_help(); return; }
	}
	bl_play_key(&P, sym, mods);
}

static void pump(void)
{
	z_msg_t msg;

	if (scr) {
		ar_event_t e;

		while (ar_poll(&e)) {
			switch (e.type) {
			case AR_EV_KEY:
				key(e.key, e.pressed, e.mods);
				break;
			case AR_EV_BUTTON:
				/* the pad's own: the keyboard's arrive as keys too */
				if (e.source != 1) break;
				if (e.pressed) {
					pad_held |= e.key;
					pad_pressed |= e.key;
				} else {
					pad_held &= ~e.key;
				}
				break;
			case AR_EV_MOUSE:
				bl_view_mouse(&bl_v, &P, e.x, e.y, e.inside || e.buttons ? e.buttons : 0);
				break;
			case AR_EV_WHEEL:
				bl_view_wheel(&P, e.notches, (z_kbd_live_mods() & Z_KBD_MOD_SHIFT) != 0);
				break;
			case AR_EV_MODE:
				bl_face_palette(&P);
				break;
			case AR_EV_QUIT:
				running = false;
				break;
			case AR_EV_DESKTOP:
				want_desktop = true;
				break;
			default:
				break;
			}
		}
		return;
	}

	while (z_msg_read(&msg) == Z_OK) {
		switch (msg.subject) {
		case Z_WM_KEY:
			if (msg.obj.type == Z_UINT32)
				key(Z_WM_UNPACK_KEY_KEYSYM(msg.obj.val.uint32),
				    Z_WM_UNPACK_KEY_PRESSED(msg.obj.val.uint32) != 0,
				    (int)Z_WM_UNPACK_KEY_MODIFIERS(msg.obj.val.uint32));
			break;
		case Z_WM_MOUSE:
			if (msg.obj.type == Z_UINT32 && cw) {
				uint32_t u = msg.obj.val.uint32;
				int b = (int)Z_WM_UNPACK_MOUSE_BUTTONS(u);

				bl_view_mouse(&bl_v, &P, (int)Z_WM_UNPACK_MOUSE_X(u) - ox,
					(int)Z_WM_UNPACK_MOUSE_Y(u) - oy,
					((b & Z_MOUSE_BTN_LEFT) ? 1 : 0) | ((b & Z_MOUSE_BTN_RIGHT) ? 2 : 0));
			}
			break;
		case Z_WM_WHEEL:
			if (msg.obj.type == Z_UINT32)
				bl_view_wheel(&P, Z_WM_WHEEL_NOTCHES(msg.obj.val.uint32),
					(z_kbd_live_mods() & Z_KBD_MOD_SHIFT) != 0);
			break;
		case Z_WM_TITLEBAR_ICON:
			if (msg.obj.type == Z_UINT32 &&
			    Z_WM_UNPACK_TBICON_KIND(msg.obj.val.uint32) == Z_WM_TBICON_COLOUR)
				screen_on(false);
			break;
		case Z_WM_SET_CLIP:
			if (!z_win_apply_clip(&win, &msg.obj))
				puts("billiards: bad clip region message");
			break;
		case Z_WM_REDRAW:
			if (msg.obj.type != Z_UINT32) break;
			if (z_win_redraw_id(msg.obj.val.uint32) != win.id) break;
			z_win_apply_redraw(&win, msg.obj.val.uint32);
			desk_paint();
			z_win_redraw_done(&win);
			break;
		case Z_WM_WINDOW_MOVED:
			z_win_parse_rect(&win, &msg.obj);
			{
				z_clip_t c;

				z_win_content_rect(&win, &c);
				ox = c.x0;
				oy = c.y0;
			}
			break;
		case Z_WM_WINDOW_RESIZED:
			if (z_win_apply_resized(&win, &msg.obj))
				desk_paint();
			break;
		case Z_WM_CLOSE:
			running = false;
			break;
		default:
			break;
		}
	}
}

/* -- `bench`: what the physics costs on this board -- */

static void bench(void)
{
	static bl_sim_t s;
	bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX];
	uint32_t t0, t1, seed = 12345;
	int i, k, n;
	const bl_table_t *t = &P.tab;

	if (t->kind == BL_TABLE_SNOOKER || t->kind == BL_TABLE_CAROM) {
		puts("billiards: bench runs on a pool table (T to change)");
		return;
	}
	/* twenty shots of sixteen balls, run to rest, as the AI will */
	t0 = z_uptime_ticks();
	for (k = 0; k < 20; k++) {
		bl_cue_t cue;

		bl_sim_init(&s, t, 16);
		for (i = 0; i < 16; i++) {
			int tries;

			for (tries = 0; tries < 100; tries++) {
				bl_q16 x = t->k.r + (bl_q16)(bl_rand(&seed) % (uint32_t)(t->w - 2 * t->k.r));
				bl_q16 y = t->k.r + (bl_q16)(bl_rand(&seed) % (uint32_t)(t->h - 2 * t->k.r));

				if (bl_free_spot(&s, x, y, -1)) {
					bl_place(&s, i, x, y);
					break;
				}
			}
		}
		cue.speed = BL_MM(500) + (bl_q16)(bl_rand(&seed) % (uint32_t)BL_MM(3500));
		cue.aim = bl_rand(&seed);
		cue.side = (bl_q16)(bl_rand(&seed) % 60000) - 30000;
		cue.height = (bl_q16)(bl_rand(&seed) % 60000) - 30000;
		cue.elev = 0;
		bl_strike(&s, 0, &cue);
		bl_run(&s, 60 * BL_SEC);
	}
	t1 = z_uptime_ticks();
	printf("billiards: bench: %u ms a 16-ball shot run to rest\n",
		(unsigned)((t1 - t0) * 1000u / Z_TICK_HZ / 20));
	/* the break, at 9 m/s */
	n = bl_rack_shape(t, BL_RACK_TRIANGLE15, t->foot_x, t->h / 2, 1, px, py);
	bl_sim_init(&s, t, n + 1);
	bl_place(&s, 0, t->head_x, t->h / 2);
	for (i = 0; i < n; i++)
		bl_place(&s, i + 1, px[i], py[i]);
	{
		bl_cue_t cue = { BL_MM(5945), 0, 0, -BL_ONE / 10, 0 };

		bl_strike(&s, 0, &cue);
	}
	t0 = z_uptime_ticks();
	bl_run(&s, 60 * BL_SEC);
	t1 = z_uptime_ticks();
	printf("billiards: bench: the 8-ball break %u ms to rest\n",
		(unsigned)((t1 - t0) * 1000u / Z_TICK_HZ));
	snprintf(P.g.msg, sizeof(P.g.msg), "bench: see the console");
}

/* -- startup -- */

int main(void)
{
	char arg[Z_WM_ARG_MAX];

	puts("billiards: starting");
	bl_play_init(&P, z_uptime_ticks() | 1);

	/*
	 * `run billiards 9ball race5`: words, any order -- a game (8ball,
	 * 9ball, practice, snooker, carom), a table (7ft, 8ft), the match
	 * (race3 .. race11, winner: the winner breaks), 8-ball's calls
	 * (call8: only the 8, nocalls), nothree (9-ball: no three-ball
	 * break rule), the players (2p: two people; demo: the computer v
	 * itself; level1 .. level8: its level), bench. Claimed either way.
	 */
	if (z_launch_arg_take(arg, sizeof(arg)) && arg[0]) {
		int game = BL_GAME_8BALL, table = BL_TABLE_POOL9, bench_it = 0;
		char *w = arg, *e;

		for (; *w; w = e) {
			while (*w == ' ')
				w++;
			for (e = w; *e && *e != ' '; e++)
				;
			if (*e)
				*e++ = 0;
			if (!strcmp(w, "snooker")) {
				game = BL_GAME_PRACTICE;
				table = BL_TABLE_SNOOKER;
			} else if (!strcmp(w, "carom")) {
				game = BL_GAME_PRACTICE;
				table = BL_TABLE_CAROM;
			} else if (!strcmp(w, "practice")) {
				game = BL_GAME_PRACTICE;
			} else if (!strcmp(w, "8ball")) {
				game = BL_GAME_8BALL;
			} else if (!strcmp(w, "9ball")) {
				game = BL_GAME_9BALL;
			} else if (!strcmp(w, "7ft")) {
				table = BL_TABLE_POOL7;
			} else if (!strcmp(w, "8ft")) {
				table = BL_TABLE_POOL8;
			} else if (!strncmp(w, "race", 4) && w[4] >= '1' && w[4] <= '9') {
				P.opts.race = atoi(w + 4);
			} else if (!strcmp(w, "winner")) {
				P.opts.break_rule = BL_BREAK_WINNER;
			} else if (!strcmp(w, "call8")) {
				P.opts.calls = BL_CALL_EIGHT;
			} else if (!strcmp(w, "nocalls")) {
				P.opts.calls = BL_CALL_NONE;
			} else if (!strcmp(w, "nothree")) {
				P.opts.three_ball = 0;
			} else if (!strcmp(w, "2p") || !strcmp(w, "human")) {
				P.who[0] = P.who[1] = 0;
			} else if (!strcmp(w, "demo")) {
				P.who[0] = P.who[1] = P.ai_level;
			} else if (!strncmp(w, "level", 5) && w[5] >= '1' && w[5] <= '8') {
				P.ai_level = w[5] - '0';
				if (P.who[0])
					P.who[0] = P.ai_level;
				if (P.who[1])
					P.who[1] = P.ai_level;
			} else if (!strcmp(w, "bench")) {
				bench_it = 1;
			}
		}
		bl_play_new(&P, game, table, P.seed);
		if (bench_it)
			bench();
	}
	snprintf(help_text, sizeof(help_text), "%s", bl_play_help());
	memcpy(desc.palette, bl_palette_for(BL_TABLE_POOL9), sizeof(desc.palette));
	memcpy(desc.ink, bl_inks, sizeof(desc.ink));
	ar_window_colour(true);
	hw_blit = z_fb_hw_blit_mem_available();

	if (z_win_create_flags(&win, "billiards", WIN_W, WIN_H, -1, -1,
	    Z_WIN_FLAG_CLOSE_ICON | Z_WIN_FLAG_RESIZABLE | ar_window_flags(&desc)) != Z_OK) {
		puts("billiards: failed to create window -- is wm running?");
		return 1;
	}
	/* the mixer from the start, for the desktop face too (the runtime keeps it once attached) */
	sound_ok = zsfx_init();

	desk_paint();
	if (!strcmp(P.g.msg, "Player 1 to break"))
		snprintf(P.g.msg, sizeof(P.g.msg), "Player 1 to break -- F10 colour");
	last_tick = z_uptime_ticks();

	while (running) {
		pump();
		if (!running) break;
		if (want_desktop) {
			screen_off();
			continue;
		}
		if (scr) {
			uint32_t dt, k;

			bl_face_check(&P);
			bl_play_pad(&P, pad_held, pad_pressed);
			pad_pressed = 0;
			bl_play_think(&P);
			flush();
			dt = ar_frame();
			if (dt > 4) dt = 4;
			for (k = 0; k < dt; k++) {
				bl_play_frame(&P);
				if (P.nsnd) flush();
			}
		} else {
			/* the frames due since last time, at 60 a second */
			uint32_t now = z_uptime_ticks();
			uint32_t due = (now - last_tick) * 60u / Z_TICK_HZ, k;
			bool thinking = bl_play_think(&P);

			if (due) {
				if (due > 4) due = 4;
				last_tick = now;
				for (k = 0; k < due; k++) {
					bl_play_frame(&P);
					if (P.nsnd) flush();
				}
				if (sound_ok) zsfx_tick(due);
			}
			flush();
			if (!thinking)
				z_proc_wait(P.state == BL_ST_RUN || bl_play_ai_turn(&P) ? Z_TICK_HZ / 120 : Z_TICK_HZ / 30);
		}
	}

	if (scr) screen_off();
	ar_shutdown();          /* the mixer, if the runtime ever had it */
	if (sound_ok) zsfx_shutdown();
	z_win_destroy(&win);
	puts("billiards: bye");
	return 0;
}
