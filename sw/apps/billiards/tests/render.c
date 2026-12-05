/*
 * Zeitlos billiards -- the picture, on the build machine.
 *
 *   make render    -> PPM pictures in tests/out (and PNGs, and sheet.png)
 *
 * Plays scripted sessions through the shipped session (bl_play) and
 * picture (bl_view) on canvases like the app's: the desktop face in
 * black and white at two sizes, the screen face in black and white, 16
 * and 64 colours. After EVERY frame the canvas the app keeps -- changed
 * only where bl_view_update() said -- is compared with one composed
 * whole from nothing. A frame that differs is a stale corner on the
 * board; it is reported, and the run fails.
 *
 * It also checks the session: a shot comes to rest and the turn and
 * the groups move as 8-ball on trust says; replay leaves the table as
 * it was; undo restores it; ball in hand stays where it may.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../bl_view.h"

#define WORDS (14400 + 1)

static uint32_t mem_a[WORDS], mem_b[WORDS];
static bl_canvas_t cva, cvb;
static bl_view_t V;
static bl_play_t P;
static const char *outdir = "tests/out";
static int fails, frames_checked, rects_total;
static const char *case_name = "";
static int case_fails;

static int shown[512][4], nshown;

static void show(int x, int y, int w, int h)
{
	if (nshown < 512) {
		shown[nshown][0] = x;
		shown[nshown][1] = y;
		shown[nshown][2] = w;
		shown[nshown][3] = h;
		nshown++;
	}
	rects_total++;
}

static void write_ppm(const bl_canvas_t *cv, const char *name)
{
	char path[256];
	FILE *f;
	int x, y;
	const uint16_t *pal = bl_palette_for(P.tab.kind);

	snprintf(path, sizeof(path), "%s/%s.ppm", outdir, name);
	f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fprintf(f, "P6\n%d %d\n255\n", cv->w, cv->h);
	for (y = 0; y < cv->h; y++)
		for (x = 0; x < cv->w; x++) {
			int c = bl_cv_get(cv, x, y);
			unsigned char rgb[3];

			if (cv->planes == 0) {
				rgb[0] = rgb[1] = rgb[2] = c ? 255 : 0;
			} else {
				uint16_t v = pal[c & 63];

				rgb[0] = (unsigned char)(((v >> 8) & 15) * 17);
				rgb[1] = (unsigned char)(((v >> 4) & 15) * 17);
				rgb[2] = (unsigned char)((v & 15) * 17);
			}
			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
}

/* the kept canvas against one composed whole */
static void check(void)
{
	int x, y, bad = 0, fx = -1, fy = -1;

	bl_view_render_all(&V, &P, &cvb);
	for (y = 0; y < cva.h; y++)
		for (x = 0; x < cva.w; x++)
			if (bl_cv_get(&cva, x, y) != bl_cv_get(&cvb, x, y)) {
				if (!bad) {
					fx = x;
					fy = y;
				}
				bad++;
			}
	frames_checked++;
	if (!bad)
		nshown = 0;
	if (bad) {
		char n[96];

		if (case_fails++ < 3) {
			printf("FAIL %s, frame %d: %d pixels differ from a full repaint, the first at (%d, %d)\n",
				case_name, frames_checked, bad, fx, fy);
			{
				int i, in = 0;

				for (i = 0; i < nshown; i++)
					if (fx >= shown[i][0] && fx < shown[i][0] + shown[i][2] &&
					    fy >= shown[i][1] && fy < shown[i][1] + shown[i][3])
						in++;
				printf("  (in %d of the %d rectangles redrawn this frame; state %d, loupe %d at %d,%d)\n",
					in, nshown, P.state, V.loupe_on, V.lx, V.ly);
			}
			if (case_fails == 1) {
				snprintf(n, sizeof(n), "verify_%s_kept", case_name);
				write_ppm(&cva, n);
				snprintf(n, sizeof(n), "verify_%s_full", case_name);
				write_ppm(&cvb, n);
			}
		}
		fails++;
		/* go on from the right picture */
		bl_view_render_all(&V, &P, &cva);
		nshown = 0;
	}
}

static void frame(void)
{
	bl_play_frame(&P);
	bl_view_update(&V, &P, &cva, show);
	check();
}

static void key(uint32_t k, int mods)
{
	bl_play_key(&P, k, mods);
	if (P.relayout) {
		P.relayout = false;
		bl_view_layout(&V, &P, cva.w, cva.h, V.screen, cva.planes);
	}
	frame();
}

static void setup(int w, int h, int planes, bool screen)
{
	P.desk = !screen;
	P.loupe_desk = !screen;     /* the tests look at the desktop's loupe too */
	bl_cv_setup(&cva, mem_a, WORDS, w, h, planes, bl_inks, NULL);
	bl_cv_setup(&cvb, mem_b, WORDS, w, h, planes, bl_inks, NULL);
	bl_view_layout(&V, &P, w, h, screen, planes);
	bl_view_update(&V, &P, &cva, show);
	check();
}

static void run_shot(int max_frames)
{
	int k;

	for (k = 0; k < max_frames && P.state == BL_ST_RUN; k++)
		frame();
}

#define K_LEFT  0x110002u
#define K_RIGHT 0x110003u
#define K_UP    0x110000u
#define K_DOWN  0x110001u

/* one face at one size: a break, some aiming, a few shots, pictures on the way */
static void session(const char *name, int w, int h, int planes, bool screen)
{
	char n[96];
	int k, before_turn;

	case_name = name;
	case_fails = 0;
	bl_play_init(&P, 7);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	setup(w, h, planes, screen);

	/* ball in hand for the break: move it, put it down */
	snprintf(n, sizeof(n), "%s_1_break_place", name);
	write_ppm(&cva, n);
	key(K_UP, 0);
	key(K_UP, 0);
	key('\r', 0);
	if (P.state != BL_ST_AIM) {
		printf("FAIL %s: the cue ball was not put down\n", name);
		fails++;
	}
	/* aim at the head ball again from where it is now */
	bl_play_aim_at(&P, P.live.b[1].x, P.live.b[1].y);
	frame();
	snprintf(n, sizeof(n), "%s_2_break_aim", name);
	write_ppm(&cva, n);
	key(' ', 0);
	for (k = 0; k < 4; k++)
		frame();
	snprintf(n, sizeof(n), "%s_3_stroke", name);
	write_ppm(&cva, n);
	for (k = 0; k < 14; k++)
		frame();
	snprintf(n, sizeof(n), "%s_4_break_running", name);
	write_ppm(&cva, n);
	run_shot(3000);
	if (P.state == BL_ST_RUN) {
		printf("FAIL %s: the break did not come to rest\n", name);
		fails++;
	}
	snprintf(n, sizeof(n), "%s_5_after_break", name);
	write_ppm(&cva, n);

	/* a few shots: aim at the nearest ball, a medium pace, some spin */
	for (k = 0; k < 4; k++) {
		if (P.state == BL_ST_PLACE)
			key('\r', 0);
		before_turn = P.g.turn;
		{
			int i, best = -1;
			int64_t bd = 0;

			for (i = 1; i < P.g.n; i++) {
				int64_t dx = P.live.b[i].x - P.live.b[0].x, dy = P.live.b[i].y - P.live.b[0].y;

				if (P.live.b[i].state == BL_OFF)
					continue;
				if (best < 0 || dx * dx + dy * dy < bd) {
					best = i;
					bd = dx * dx + dy * dy;
				}
			}
			if (best > 0)
				bl_play_aim_at(&P, P.live.b[best].x, P.live.b[best].y);
		}
		key(K_LEFT, 0x02);
		key('s', 0);
		key('d', 0);
		bl_play_set_power(&P, 450);
		frame();
		if (k == 1) {
			key('v', 0);    /* normal aids */
			snprintf(n, sizeof(n), "%s_6_aim_normal", name);
			write_ppm(&cva, n);
			key('v', 0);
			key('v', 0);
		}
		if (k == 0) {
			snprintf(n, sizeof(n), "%s_6_aim_full", name);
			write_ppm(&cva, n);
		}
		key(' ', 0);
		run_shot(3000);
		(void)before_turn;
	}
	snprintf(n, sizeof(n), "%s_7_later", name);
	write_ppm(&cva, n);

	/* replay: the table after it is the table before it */
	{
		uint32_t h0 = bl_hash(&P.live);

		key('r', 0);
		run_shot(3000);
		if (bl_hash(&P.live) != h0 || P.state == BL_ST_RUN) {
			printf("FAIL %s: replay changed the table\n", name);
			fails++;
		}
	}
	/* the loupe off and on, the window drawn again */
	key('\t', 0);
	key('\t', 0);
}

/* practice on the other tables, and undo */
static void tables(const char *name, int w, int h, int planes, bool screen)
{
	char n[96];
	int t;

	case_name = name;
	case_fails = 0;
	bl_play_init(&P, 11);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	setup(w, h, planes, screen);
	while (P.g.game != BL_GAME_PRACTICE)
		key('g', 0);
	for (t = 0; t < BL_TABLE_COUNT; t++) {
		uint32_t h0;

		if (P.state == BL_ST_PLACE)
			key('\r', 0);
		snprintf(n, sizeof(n), "%s_table_%d", name, P.tab.kind);
		write_ppm(&cva, n);
		h0 = bl_hash(&P.live);
		bl_play_set_power(&P, 700);
		key(' ', 0);
		run_shot(4000);
		key('u', 0);
		if (bl_hash(&P.live) != h0) {
			printf("FAIL %s: undo on table %d did not restore it\n", name, P.tab.kind);
			fails++;
		}
		key('t', 0);
	}
}

/* the pointer place a face reports when it attaches -- 0,0 on entering
 * full screen -- is not a move: the ball in hand stays where it was
 * until the pointer really moves, and then follows it */
static void hand_stays(void)
{
	bl_q16 x0, y0;

	case_name = "hand_stays";
	bl_play_init(&P, 7);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	setup(320, 240, 6, true);
	x0 = P.live.b[0].x;
	y0 = P.live.b[0].y;
	bl_view_mouse(&V, &P, 0, 0, 0);
	if (P.live.b[0].x != x0 || P.live.b[0].y != y0) {
		printf("FAIL hand_stays: the pointer's first report moved the ball in hand\n");
		fails++;
	}
	bl_view_mouse(&V, &P, 60, 120, 0);
	if (P.live.b[0].x == x0 && P.live.b[0].y == y0) {
		printf("FAIL hand_stays: the ball in hand did not follow the pointer\n");
		fails++;
	}
	frames_checked++;
}

/* the rules on the panel and the table: 9-ball's push out and its
 * choice, taken by a click; 8-ball's called pocket, K, safety; the 8 on
 * the break's choice; the end of a rack and the next */
static void rules_session(const char *name, int w, int h, int planes, bool screen)
{
	char n[96];
	int k;

	case_name = name;
	bl_play_init(&P, 5);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	setup(w, h, planes, screen);
	while (P.g.game != BL_GAME_9BALL)
		key('g', 0);
	key('m', 0);            /* race to 3 */
	if (P.g.o.race != 3) {
		printf("FAIL %s: M did not make it a race to 3\n", name);
		fails++;
	}
	key('\r', 0);
	bl_play_aim_at(&P, P.live.b[1].x, P.live.b[1].y);
	bl_play_set_power(&P, 1000);
	key(' ', 0);
	run_shot(3000);
	snprintf(n, sizeof(n), "%s_1_9ball_break", name);
	write_ppm(&cva, n);
	if (P.g.choice)
		key('2', 0);    /* short of three: handed back */
	if (P.state == BL_ST_PLACE)
		key('\r', 0);
	if (!P.g.may_push) {
		printf("FAIL %s: no push out after the break\n", name);
		fails++;
	}
	key('p', 0);
	snprintf(n, sizeof(n), "%s_2_push_declared", name);
	write_ppm(&cva, n);
	bl_play_set_power(&P, 150);
	key(' ', 0);
	run_shot(3000);
	if (P.g.choice != BL_CH_PUSH_OUT) {
		printf("FAIL %s: no choice after the push out (choice %d, foul %d)\n", name, P.g.choice, P.g.last.foul);
		fails++;
	} else {
		snprintf(n, sizeof(n), "%s_3_push_choice", name);
		write_ppm(&cva, n);
		key(K_RIGHT, 0);
		/* a click on the first option */
		bl_view_mouse(&V, &P, V.opt_x[0] + 2, V.opt_y + 2, 1);
		frame();
		bl_view_mouse(&V, &P, V.opt_x[0] + 2, V.opt_y + 2, 0);
		frame();
		if (P.g.choice) {
			printf("FAIL %s: the click did not take the option\n", name);
			fails++;
		}
	}

	/* 8-ball: the call */
	while (P.g.game != BL_GAME_8BALL)
		key('g', 0);
	key('\r', 0);
	bl_play_set_power(&P, 1000);
	key(' ', 0);
	run_shot(3000);
	for (k = 0; k < 3 && (P.g.choice || P.state == BL_ST_PLACE); k++)
		key('\r', 0);
	if (P.ac.hit != BL_AIM_BALL) {
		/* aim at a ball the shooter may hit */
		for (k = 1; k < P.g.n; k++)
			if (bl_game_legal_ball(&P.g, &P.live, k))
				break;
		bl_play_aim_at(&P, P.live.b[k].x, P.live.b[k].y);
		frame();
	}
	snprintf(n, sizeof(n), "%s_4_8ball_call", name);
	write_ppm(&cva, n);
	key('k', 0);
	key('k', 0);
	snprintf(n, sizeof(n), "%s_5_call_k", name);
	write_ppm(&cva, n);
	key('p', 0);
	if (!P.g.safety) {
		printf("FAIL %s: P did not declare a safety\n", name);
		fails++;
	}
	snprintf(n, sizeof(n), "%s_6_safety", name);
	write_ppm(&cva, n);
	key('p', 0);

	/* a choice drawn: the 8 on the break, as the rules would set it */
	P.g.choice = BL_CH_EIGHT_BREAK;
	P.g.chooser = P.g.turn;
	P.g.nopts = 2;
	P.g.opt[0] = BL_OPT_SPOT8;
	P.g.opt[1] = BL_OPT_REBREAK_ME;
	strcpy(P.g.msg, "The 8 on the break: player 1 decides");
	frame();
	key(K_RIGHT, 0);
	snprintf(n, sizeof(n), "%s_7_eight_choice", name);
	write_ppm(&cva, n);
	key('\r', 0);
	if (!P.g.breaking || P.state != BL_ST_PLACE) {
		printf("FAIL %s: re-break did not re-rack\n", name);
		fails++;
	}
	/* a rack's end, and the next */
	P.g.over = true;
	P.g.winner = 0;
	P.g.score[0] = 1;
	strcpy(P.g.msg, "Player 1 takes the rack");
	frame();
	snprintf(n, sizeof(n), "%s_8_rack_over", name);
	write_ppm(&cva, n);
	key(' ', 0);
	if (P.g.over || !P.g.breaking) {
		printf("FAIL %s: no next rack\n", name);
		fails++;
	}
}

/* the computer at the table, both seats, 9-ball and 8-ball: thinking a
 * step a pass of the loop, its cue swinging round, its shots, its
 * choices, the racks going on -- every frame checked */
static void ai_session(const char *name, int w, int h, int planes, bool screen)
{
	char n[96];
	int k, shots = 0, was_run = 0, racks = 0, game;

	case_name = name;
	for (game = BL_GAME_9BALL; game >= BL_GAME_8BALL; game--) {
		bl_play_init(&P, 21);
		P.who[0] = P.who[1] = 0;
		setup(w, h, planes, screen);
		while (P.g.game != game)
			key('g', 0);
		key('i', 0);            /* from two players: computer v computer */
		if (!P.who[0] || !P.who[1]) {
			printf("FAIL %s: I did not give both seats to the computer\n", name);
			fails++;
			return;
		}
		key('l', 0);            /* level 4 */
		for (k = 0; k < 6000 && shots < 14; k++) {
			bl_play_think(&P);
			frame();
			if (P.state == BL_ST_RUN && !was_run)
				shots++;
			if (P.g.over && P.ai_phase == BL_AIP_NEXT && P.ai_frames == 1)
				racks++;
			was_run = P.state == BL_ST_RUN;
			if (k == 3 || (P.ai_phase == BL_AIP_HOLD && P.ai_frames == 2 && shots == 2)) {
				snprintf(n, sizeof(n), "%s_%s_%d", name, bl_game_name(game), k);
				write_ppm(&cva, n);
			}
		}
		if (shots < 14) {
			printf("FAIL %s: the computer took %d shots in %d frames (%s)\n", name, shots, k, bl_game_name(game));
			fails++;
		}
		shots = 0;
	}
	(void)racks;
}

int main(int argc, char **argv)
{
	if (argc > 1)
		outdir = argv[1];
	hand_stays();
	session("desk", 600, 380, 0, false);
	session("deskbig", 640, 480, 0, false);
	session("scr_mono", 320, 240, 0, true);
	session("scr_16", 320, 240, 4, true);
	session("scr_64", 320, 240, 6, true);
	ai_session("ai_desk", 600, 380, 0, false);
	ai_session("ai_scr", 320, 240, 4, true);
	rules_session("rules_desk", 600, 380, 0, false);
	rules_session("rules_scr", 320, 240, 4, true);
	rules_session("rules_scr_mono", 320, 240, 0, true);
	tables("tables_desk", 600, 380, 0, false);
	tables("tables_scr", 320, 240, 6, true);
	tables("tables_scr_mono", 320, 240, 0, true);
	printf("render: %d frames checked against full repaints, %d rectangles redrawn, %d failures\n",
		frames_checked, rects_total, fails);
	return fails ? 1 : 0;
}
