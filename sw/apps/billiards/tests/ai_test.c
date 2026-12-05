/*
 * Zeitlos billiards -- the computer player, tested.
 *
 * 1. The ladder: matches between levels, 8-ball and 9-ball -- each
 *    level should beat the ones below it.
 * 2. What each level does: how often its pots go in, fouls, racks run,
 *    what a decision costs (physics runs, steps).
 * 3. Sense checks: an easy pot is taken and made by the top level; a
 *    choice is answered; a ball in hand is placed where it may go; the
 *    break is a break.
 *
 *   cc -O2 -o ai_test tests/ai_test.c $(GAMESRC) bl_ai.c && ./ai_test [racks]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../bl_ai.h"

static int fails, checks;

#define CHECK(cond, ...) do { \
	checks++; \
	if (!(cond)) { \
		fails++; \
		printf("FAIL: "); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

static bl_table_t T;
static bl_sim_t S;
static bl_game_t G;
static bl_report_t R;
static bl_ai_t AI;

typedef struct {
	long decisions, trials, steps, max_trials, max_steps;
	long foulk[BL_FOUL_COUNT], whatk[8], whatfoul[8];
	long shots, pot_tries, pots_made, fouls, racks_won, racks, runouts, safeties, kicks, pushes, choices;
} stat_t;

/* one decision by the AI at `level`, played on the table */
static void ai_move(int level, uint32_t seed, stat_t *st)
{
	bl_ai_move_t m;
	bl_cue_t cue;
	int me = G.choice ? G.chooser : G.turn;

	bl_ai_start(&AI, &G, &S, level, seed);
	bl_ai_step(&AI, 0);
	m = AI.move;
	st->decisions++;
	st->trials += AI.trials;
	st->steps += AI.steps;
	if (AI.trials > st->max_trials)
		st->max_trials = AI.trials;
	if (AI.steps > st->max_steps)
		st->max_steps = AI.steps;
	if (m.kind == BL_AI_CHOOSE) {
		st->choices++;
		CHECK(m.option >= 0 && m.option < G.nopts, "option %d of %d", m.option, G.nopts);
		bl_game_choose(&G, &S, m.option);
		return;
	}
	if (m.place) {
		CHECK(G.in_hand, "placed without ball in hand");
		CHECK(bl_game_may_place(&G, &S, m.px, m.py) || S.b[0].state != BL_OFF,
			"placed where it may not go");
		bl_place(&S, 0, m.px, m.py);
	}
	CHECK(S.b[0].state != BL_OFF, "the cue ball is not on the table");
	G.push = m.push;
	G.safety = m.safety;
	G.call_ball = m.call_ball;
	G.call_pocket = m.call_pocket;
	bl_ai_noise(level, &seed, &m);
	bl_cue_for(&T, m.aim, m.power, m.side, m.height, m.elev, &cue);
	bl_report_shot(&R, &S, &cue);
	bl_game_after(&G, &S, &R);
	st->shots++;
	if (m.what == BL_AK_POT || m.what == BL_AK_BANK || m.what == BL_AK_COMBO) {
		st->pot_tries++;
		if ((G.turn == me && !G.last.foul && !G.over) || G.last.win)
			st->pots_made++;
	}
	st->safeties += m.what == BL_AK_SAFE;
	st->kicks += m.what == BL_AK_KICK;
	st->pushes += m.what == BL_AK_PUSH;
	st->fouls += G.last.foul != 0;
	st->foulk[G.last.foul]++;
	st->whatk[m.what]++;
	if (G.last.foul) st->whatfoul[m.what]++;
	(void)me;
}

/* a rack between levels a (player 1) and b; returns the winner, or -1 */
static int rack(int game, int la, int lb, uint32_t seed, stat_t *sa, stat_t *sb, int breaker)
{
	int n, lv[2] = { la, lb };
	stat_t *st[2] = { sa, sb };
	bl_opts_t o;

	bl_game_default_opts(&o);
	bl_table_build(&T, BL_TABLE_POOL9);
	bl_game_new(&G, &S, &T, game, &o, seed);
	G.breaker = G.turn = breaker;
	for (n = 0; n < 300 && !G.over; n++) {
		int who = G.choice ? G.chooser : G.turn;
		int before = G.turn, run_start = n;

		ai_move(lv[who], seed * 7919u + (uint32_t)n, st[who]);
		(void)before;
		(void)run_start;
	}
	if (!G.over)
		return -1;
	st[G.winner]->racks_won++;
	sa->racks++;
	sb->racks++;
	return G.winner;
}

static void ladder(int game, int racks)
{
	static const int pairs[][2] = { { 8, 6 }, { 6, 4 }, { 4, 2 }, { 8, 4 }, { 6, 2 }, { 3, 1 } };
	int p;

	printf("%s, %d racks a pairing (breaks alternate):\n", bl_game_name(game), racks);
	for (p = 0; p < 6; p++) {
		stat_t sa, sb;
		int r, w[2] = { 0, 0 }, unfinished = 0;

		memset(&sa, 0, sizeof(sa));
		memset(&sb, 0, sizeof(sb));
		for (r = 0; r < racks; r++) {
			int win = rack(game, pairs[p][0], pairs[p][1], 1000u * (uint32_t)p + (uint32_t)r, &sa, &sb, r & 1);

			if (win < 0)
				unfinished++;
			else
				w[win]++;
		}
		printf("  level %d vs %d: %2d-%2d%s   pots made %3ld%% vs %3ld%%   fouls/rack %.1f vs %.1f   "
			"runs/decision %.1f (max %ld) vs %.1f\n",
			pairs[p][0], pairs[p][1], w[0], w[1], unfinished ? " (unfinished)" : "",
			sa.pot_tries ? 100 * sa.pots_made / sa.pot_tries : 0,
			sb.pot_tries ? 100 * sb.pots_made / sb.pot_tries : 0,
			racks ? (double)sa.fouls / racks : 0, racks ? (double)sb.fouls / racks : 0,
			sa.decisions ? (double)sa.trials / sa.decisions : 0, sa.max_trials,
			sb.decisions ? (double)sb.trials / sb.decisions : 0);
		if (getenv("AIDEBUG")) {
			int k;
			printf("     fouls:");
			for (k = 1; k < BL_FOUL_COUNT; k++) printf(" %s %ld/%ld", bl_foul_name(k), sa.foulk[k], sb.foulk[k]);
			printf("\n     shots by kind (fouls):");
			for (k = 0; k < 7; k++) printf(" %d:%ld(%ld)/%ld(%ld)", k, sa.whatk[k], sa.whatfoul[k], sb.whatk[k], sb.whatfoul[k]);
			printf("\n");
		}
		CHECK(unfinished * 10 <= racks, "%d unfinished racks", unfinished);
		if (racks >= 20)
			CHECK(w[0] > w[1], "level %d did not beat level %d (%d-%d)", pairs[p][0], pairs[p][1], w[0], w[1]);
	}
}

/* -- sense checks -- */

static void easy_pot(void)
{
	int k, made = 0, i;
	bl_opts_t o;

	bl_game_default_opts(&o);
	for (k = 0; k < 20; k++) {
		bl_table_build(&T, BL_TABLE_POOL9);
		bl_game_new(&G, &S, &T, BL_GAME_9BALL, &o, 5);
		G.breaking = false;
		G.in_hand = G.in_kitchen = false;
		for (i = 1; i < G.n; i++)
			bl_remove(&S, i);
		/* the 1 a foot from the foot corner, the cue ball a little behind it */
		bl_place(&S, bl_game_ball(&G, 1), T.w - BL_MM(400), T.h - BL_MM(400) + BL_MM(k * 5));
		bl_place(&S, bl_game_ball(&G, 9), T.w / 2, BL_MM(200));
		bl_place(&S, 0, T.w - BL_MM(900), T.h - BL_MM(900));
		bl_ai_start(&AI, &G, &S, 8, (uint32_t)k);
		bl_ai_step(&AI, 0);
		CHECK(AI.move.kind == BL_AI_SHOT && AI.move.what == BL_AK_POT, "level 8 did not go for an easy pot (%d)", AI.move.what);
		{
			bl_ai_move_t m = AI.move;
			bl_cue_t cue;
			uint32_t s = (uint32_t)k;

			bl_ai_noise(8, &s, &m);
			bl_cue_for(&T, m.aim, m.power, m.side, m.height, m.elev, &cue);
			bl_report_shot(&R, &S, &cue);
			made += (R.potted >> bl_game_ball(&G, 1)) & 1;
		}
	}
	printf("easy pot, level 8: %d of 20\n", made);
	CHECK(made >= 18, "level 8 made %d of 20 easy pots", made);
}

static void choices(void)
{
	bl_opts_t o;

	bl_game_default_opts(&o);
	bl_table_build(&T, BL_TABLE_POOL9);
	bl_game_new(&G, &S, &T, BL_GAME_9BALL, &o, 9);
	/* a push out to answer */
	G.breaking = false;
	G.in_hand = false;
	G.choice = BL_CH_PUSH_OUT;
	G.chooser = 1;
	G.turn = 1;
	G.nopts = 2;
	G.opt[0] = BL_OPT_SHOOT;
	G.opt[1] = BL_OPT_PASS;
	bl_ai_start(&AI, &G, &S, 5, 1);
	CHECK(AI.done && AI.move.kind == BL_AI_CHOOSE && AI.move.option >= 0 && AI.move.option < 2, "no answer to a push out");
}

static void in_hand_kitchen(void)
{
	bl_opts_t o;
	int k;

	bl_game_default_opts(&o);
	for (k = 0; k < 10; k++) {
		bl_table_build(&T, BL_TABLE_POOL9);
		bl_game_new(&G, &S, &T, BL_GAME_8BALL, &o, 30 + k);
		/* after a break foul: ball in hand behind the line, the rack still there */
		G.breaking = false;
		G.in_hand = G.in_kitchen = true;
		G.turn = 1;
		bl_remove(&S, 0);
		bl_ai_start(&AI, &G, &S, 6, (uint32_t)k);
		bl_ai_step(&AI, 0);
		CHECK(AI.move.place && AI.move.px < T.head_x && bl_game_may_place(&G, &S, AI.move.px, AI.move.py),
			"ball in hand behind the line placed at %d", AI.move.px >> 16);
	}
}

/* hurried: the best so far, a real shot; and the same table, the same move */
static void hurry_and_repeat(void)
{
	bl_opts_t o;
	bl_ai_move_t a, b;
	int k, n = 0;

	bl_game_default_opts(&o);
	bl_table_build(&T, BL_TABLE_POOL9);
	bl_game_new(&G, &S, &T, BL_GAME_8BALL, &o, 77);
	ai_move(8, 1, &(stat_t){ 0 });          /* the break */
	while (G.choice)
		ai_move(8, 2, &(stat_t){ 0 });
	bl_ai_start(&AI, &G, &S, 8, 5);
	for (k = 0; k < 3; k++)
		if (bl_ai_step(&AI, 40))
			break;
	bl_ai_hurry(&AI);
	while (!bl_ai_step(&AI, 40) && n < 10000)
		n++;
	CHECK(AI.done && AI.move.kind == BL_AI_SHOT && AI.trials < 20, "hurried: done %d trials %u", AI.done, AI.trials);
	bl_ai_start(&AI, &G, &S, 6, 9);
	bl_ai_step(&AI, 0);
	a = AI.move;
	bl_ai_start(&AI, &G, &S, 6, 9);
	while (!bl_ai_step(&AI, 25))
		;
	b = AI.move;
	CHECK(a.aim == b.aim && a.power == b.power && a.what == b.what && a.call_pocket == b.call_pocket,
		"the same table, a different move -- stepped in small pieces or not");
}

int main(int argc, char **argv)
{
	int racks = argc > 1 ? atoi(argv[1]) : 20;

	easy_pot();
	choices();
	in_hand_kitchen();
	hurry_and_repeat();
	ladder(BL_GAME_9BALL, racks);
	ladder(BL_GAME_8BALL, racks);
	printf("ai_test: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
