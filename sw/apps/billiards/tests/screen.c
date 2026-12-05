/*
 * Zeitlos billiards -- the screen face through the arcade runtime, on
 * the build machine.
 *
 *   cd sw/apps/billiards && make screen   -> tests/out/scr_*.ppm
 *
 * The runtime's host build (sw/common/games/tests/ar_host.c) is a
 * framebuffer with the real zarcade.c on it: the window in black and
 * white, the colour window, full screen in colour and in mono, another
 * window over ours. This runs bl_face.c -- the same paint() and update
 * the app uses -- and a session through all of them, with the pointer
 * aiming and stroking, and AR_HOST_VERIFY on: after every frame the
 * runtime repaints everything from nothing and compares.
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../common/tests/zrender.h"

#include "../bl_face.h"
#include "../../../common/games/tests/ar_host.h"

static bl_play_t P;
static int fails;

static ar_desc_t desc = {
	.name = "billiards",
	.paint = bl_face_paint,
	.pointer = true,
};

static int shots_before;

void ar_host_hook(uint32_t frame)
{
	/* the pointer's stroke (frames 20-30) took a shot */
	if (frame == 21)
		shots_before = P.have_last;
	if (frame == 40 && P.state != BL_ST_RUN && !P.have_last) {
		printf("FAIL: the pointer's stroke took no shot\n");
		fails++;
	}
}

#define K(f, k)       { (f), ARH_TAP, (k), 0, NULL, 0, 0, 0, 0 }
#define SHOT(f, n)    { (f), ARH_SHOT, 0, 0, (n), 0, 0, 0, 0 }
#define MODE(f, m)    { (f), (m), 0, 0, NULL, 0, 0, 0, 0 }
#define WCOL(f, on)   { (f), ARH_WCOLOR, (on), 0, NULL, 0, 0, 0, 0 }
#define COVER(f, x, y, w, h) { (f), ARH_COVER, 0, 0, NULL, (x), (y), (w), (h) }
#define MOUSE(f, x, y, b) { (f), ARH_MOUSE, (b), 0, NULL, (x), (y), 0, 0 }
#define END(f)        { (f), ARH_END, 0, 0, NULL, 0, 0, 0, 0 }

static const ar_host_step_t script[] = {
	SHOT(3, "scr_window"),
	WCOL(4, 1),
	SHOT(10, "scr_colour_window"),
	/* ball in hand: the pointer moves it, a click puts it down */
	MOUSE(11, 70, 70, 0),
	MOUSE(12, 72, 80, 0),
	MOUSE(13, 72, 80, 1),
	MOUSE(14, 72, 80, 0),
	/* aim at the rack with the pointer, then press, draw back, let go */
	MOUSE(16, 250, 86, 0),
	MOUSE(18, 251, 87, 0),
	MOUSE(20, 251, 87, 1),
	MOUSE(22, 241, 87, 1),
	MOUSE(24, 221, 87, 1),
	MOUSE(26, 191, 87, 1),
	SHOT(27, "scr_stroke"),
	MOUSE(28, 191, 87, 0),
	SHOT(36, "scr_break"),
	SHOT(60, "scr_break_later"),
	MODE(70, ARH_FULL_COLOR),
	SHOT(80, "scr_full_colour"),
	K(90, ' '),
	SHOT(95, "scr_full_after"),
	/* the spin, by clicking the ball in the panel; the loupe */
	MOUSE(100, 290, 200, 1),
	MOUSE(101, 290, 200, 0),
	K(102, 'e'),
	K(103, 'e'),
	SHOT(106, "scr_spin"),
	MODE(110, ARH_FULL_MONO),
	SHOT(115, "scr_full_mono"),
	MODE(120, ARH_WINDOW),
	COVER(122, 100, 60, 90, 60),
	K(124, ARH_K_LEFT),
	K(125, ARH_K_LEFT),
	K(126, ' '),
	COVER(140, 0, 0, 0, 0),
	SHOT(150, "scr_window_after"),
	K(160, ' '),
	K(170, 't'),
	K(172, 't'),
	K(174, 't'),
	SHOT(180, "scr_snooker"),
	K(182, 't'),
	SHOT(190, "scr_carom"),
	END(200),
};

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "tests/out";
	ar_event_t e;
	bool quit = false;

	bl_play_init(&P, 99);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	memcpy(desc.palette, bl_palette_for(BL_TABLE_POOL9), sizeof(desc.palette));
	memcpy(desc.ink, bl_inks, sizeof(desc.ink));
	ar_window_colour(true);
	ar_host_run(script, dir);
	if (!ar_init(&desc))
		return 1;
	ar_set_colours(64);
	bl_face_begin(false);

	while (!quit) {
		uint32_t dt, k;

		while (ar_poll(&e)) {
			if (e.type == AR_EV_QUIT)
				quit = true;
			else if (e.type == AR_EV_KEY && e.pressed)
				bl_play_key(&P, e.key, e.mods);
			else if (e.type == AR_EV_MOUSE)
				bl_view_mouse(&bl_v, &P, e.x, e.y, e.buttons);
			else if (e.type == AR_EV_MODE)
				bl_face_palette(&P);
		}
		bl_face_check(&P);
		bl_face_update(&P);
		if (quit)
			break;
		dt = ar_frame();
		for (k = 0; k < dt && k < 4; k++)
			bl_play_frame(&P);
	}
	printf("screen: %d pictures in %s, %u frames verified, %u differ; composed %d times\n",
		ar_host_shots(), dir, ar_host_verified(), ar_host_verify_bad(), bl_face_composes);
	(void)shots_before;
	return ar_host_verify_bad() || fails ? 1 : 0;
}
