/*
 * Zeitlos billiards -- what the computer player's thinking costs on
 * the board's CPU: run like rvview.c (make rvbench). For each level, a
 * decision on a table after the break and on two later tables, 8-ball
 * and 9-ball: the cycles, the physics runs, the physics steps.
 */

#define RVVIEW_LIB
#include "rvview.c"         /* the small C library, puts_, putu, cycles */

#include "../../bl_ai.h"

static bl_table_t T;
static bl_sim_t S;
static bl_game_t G;
static bl_report_t R;
static bl_ai_t AI;

/* plays the AI's move on the table, at level 8 with its error */
static void play(uint32_t seed)
{
	bl_ai_move_t m;
	bl_cue_t cue;

	bl_ai_start(&AI, &G, &S, 8, seed);
	bl_ai_step(&AI, 0);
	m = AI.move;
	if (m.kind == BL_AI_CHOOSE) {
		bl_game_choose(&G, &S, m.option);
		return;
	}
	if (m.place)
		bl_place(&S, 0, m.px, m.py);
	G.push = m.push;
	G.safety = m.safety;
	G.call_ball = m.call_ball;
	G.call_pocket = m.call_pocket;
	bl_ai_noise(8, &seed, &m);
	bl_cue_for(&T, m.aim, m.power, m.side, m.height, 0, &cue);
	bl_report_shot(&R, &S, &cue);
	bl_game_after(&G, &S, &R);
}

static void bench(int game, const char *name)
{
	static const int levels[5] = { 1, 3, 5, 7, 8 };
	int pos, k;

	for (pos = 0; pos < 3; pos++) {
		bl_table_build(&T, BL_TABLE_POOL9);
		bl_game_new(&G, &S, &T, game, (void *)0, 40 + pos);
		/* the break, then a few shots to get to a later table */
		for (k = 0; k < 1 + 3 * pos && !G.over; k++)
			play(100 + k);
		while (G.choice && !G.over)
			play(200);
		if (G.over)
			continue;
		for (k = 0; k < 5; k++) {
			uint64_t c0 = cycles();

			bl_ai_start(&AI, &G, &S, levels[k], 7);
			bl_ai_step(&AI, 0);
			puts_(name);
			puts_(" table ");
			putu((uint64_t)pos);
			puts_(" level ");
			putu((uint64_t)levels[k]);
			puts_(": cycles ");
			putu(cycles() - c0);
			puts_(" runs ");
			putu(AI.trials);
			puts_(" steps ");
			putu(AI.steps);
			puts_("\n");
		}
	}
}

int main(void)
{
	bench(BL_GAME_8BALL, "8-ball");
	bench(BL_GAME_9BALL, "9-ball");
	puts_("done\n");
	return 0;
}
