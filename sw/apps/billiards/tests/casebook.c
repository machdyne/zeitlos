/*
 * Zeitlos billiards -- the rules' casebook.
 *
 * 1. Rulings: hand-made shot reports, each with the ruling the WPA's
 *    Rules of Play (2025-09-15) give for it -- the rule is named in
 *    each case. The rules see only the report and the table, so a
 *    report written by hand is as good as one from a shot.
 * 2. Reports: real shots through the physics, and what their reports
 *    say: the pocket, the first ball, rails after contact (with 2.7's
 *    frozen balls), the head string.
 * 3. Racks: whole racks of 8-ball and 9-ball played by a simple player
 *    through the session (bl_play.c) -- calls, choices, ball in hand,
 *    the match -- checking that every rack ends, nothing is ever stuck,
 *    the scores add up; and what breaks do (how often the 8 or the 9
 *    goes down, how often a break is short of three).
 *
 *   cc -O2 -o casebook tests/casebook.c $(GAMESRC) && ./casebook [racks]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../bl_play.h"

static int fails, checks;
static const char *case_name = "";

#define CHECK(cond, ...) do { \
	checks++; \
	if (!(cond)) { \
		fails++; \
		printf("FAIL %s: ", case_name); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

/* pockets, as bl_table.c makes them */
enum { P_HEAD_LOW, P_SIDE_LOW, P_FOOT_LOW, P_FOOT_HIGH, P_SIDE_HIGH, P_HEAD_HIGH };

static bl_table_t T;
static bl_sim_t S;
static bl_game_t G;
static bl_report_t R;
static bl_opts_t O;

/* -- 1. rulings -- */

/* a new rack of `game`; `play`: past the break, player 1 to shoot, no ball in hand */
static void start(const char *name, int game, int play)
{
	case_name = name;
	bl_table_build(&T, BL_TABLE_POOL9);
	bl_game_new(&G, &S, &T, game, &O, 7);
	if (play) {
		G.breaking = false;
		G.in_hand = G.in_kitchen = false;
		G.turn = 0;
	}
}

/* the shot begins: the table as it is now */
static void shot(void)
{
	bl_report_begin(&R, &S);
}

static int ball(int num)
{
	return num == 0 ? 0 : bl_game_ball(&G, num);
}

static void hit(int num)
{
	int i = ball(num);

	R.first[R.nfirst] = (uint8_t)i;
	R.first_x[R.nfirst] = S.b[i].x;
	R.nfirst++;
	R.hit_any = true;
	R.first_t = 0;
}

static void pot(int num, int pocket)
{
	int i = ball(num);

	R.pot_ball[R.npot] = (uint8_t)i;
	R.pot_pocket[R.npot] = (uint8_t)pocket;
	R.npot++;
	R.potted |= 1u << i;
	if (i == 0)
		R.scratch = true;
	bl_remove(&S, i);
}

static void off(int num)
{
	int i = ball(num);

	R.pot_ball[R.npot] = (uint8_t)i;
	R.pot_pocket[R.npot] = BL_NONE;
	R.npot++;
	R.off |= 1u << i;
	if (i == 0)
		R.scratch = true;
	bl_remove(&S, i);
}

/* n object balls reached a rail; and so a rail after contact */
static void rails(int n)
{
	int i;

	for (i = 1; i < G.n && n > 0; i++)
		if (S.b[i].state != BL_OFF) {
			R.railed |= 1u << i;
			n--;
		}
	R.rail_after = true;
}

static void crossed(int n)
{
	int i;

	for (i = 1; i < G.n && n > 0; i++)
		if (S.b[i].state != BL_OFF && !(R.railed & (1u << i))) {
			R.crossed |= 1u << i;
			n--;
		}
}

static void call(int num, int pocket)
{
	G.call_ball = ball(num);
	G.call_pocket = pocket;
}

static void after(void)
{
	bl_game_after(&G, &S, &R);
}

static int opt_index(int opt)
{
	int k;

	for (k = 0; k < G.nopts; k++)
		if (G.opt[k] == opt)
			return k;
	return -1;
}

static void choose(int opt)
{
	int k = opt_index(opt);

	CHECK(k >= 0, "option %s not offered", bl_option_name(opt));
	if (k >= 0)
		bl_game_choose(&G, &S, k);
}

static void groups(int p1)
{
	G.group[0] = p1;
	G.group[1] = p1 == BL_GRP_SOLIDS ? BL_GRP_STRIPES : BL_GRP_SOLIDS;
}

/* takes a group off the table */
static void clear(int grp)
{
	int n;

	for (n = 1; n <= 15; n++)
		if ((grp == BL_GRP_SOLIDS && n < 8) || (grp == BL_GRP_STRIPES && n > 8))
			bl_remove(&S, ball(n));
}

static int on(int num)
{
	return S.b[ball(num)].state != BL_OFF;
}

static void eight_ball(void)
{
	/* -- the break (4.3) -- */
	start("8: break, a ball potted (4.3c)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(2); pot(3, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.turn == 0 && G.group[0] == BL_GRP_OPEN && !G.choice,
		"foul %d turn %d group %d", G.last.foul, G.turn, G.group[0]);

	start("8: break, four to a rail", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(4); after();
	CHECK(!G.last.foul && G.turn == 1 && !G.in_hand && !G.choice, "turn %d", G.turn);

	start("8: illegal break, three to a rail (4.3d)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(3); after();
	CHECK(G.choice == BL_CH_ILLEGAL_BREAK && G.chooser == 1 && G.nopts == 3, "choice %d by %d", G.choice, G.chooser);
	choose(BL_OPT_REBREAK_YOU);
	CHECK(G.breaking && G.breaker == 0 && G.turn == 0 && G.in_kitchen && G.score[0] + G.score[1] == 0,
		"the offender to break again: breaking %d breaker %d", G.breaking, G.breaker);

	start("8: illegal break, accepted", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(2); after();
	choose(BL_OPT_ACCEPT);
	CHECK(G.turn == 1 && !G.in_hand && !G.breaking && !G.choice, "turn %d in_hand %d", G.turn, G.in_hand);

	start("8: illegal break, the other player breaks", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(2); after();
	choose(BL_OPT_REBREAK_ME);
	CHECK(G.breaking && G.breaker == 1 && G.turn == 1, "breaker %d", G.breaker);

	start("8: the 8 on a legal break (4.3e)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(3); pot(8, P_SIDE_LOW); after();
	CHECK(!G.last.foul && !G.over && G.choice == BL_CH_EIGHT_BREAK && G.chooser == 0, "choice %d by %d", G.choice, G.chooser);
	choose(BL_OPT_SPOT8);
	CHECK(on(8) && G.turn == 0 && !G.in_hand && S.b[ball(8)].x >= T.foot_x, "the 8 spotted, player 1 on");

	start("8: the 8 on a legal break, re-break", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(3); pot(8, P_SIDE_LOW); after();
	choose(BL_OPT_REBREAK_ME);
	CHECK(G.breaking && G.breaker == 0 && on(8), "re-racked, player 1 breaks");

	start("8: the 8 and the cue ball on the break (4.3f)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(3); pot(8, P_SIDE_LOW); pot(0, P_FOOT_LOW); after();
	CHECK(!G.over && G.choice == BL_CH_EIGHT_FOUL_BREAK && G.chooser == 1, "not lost (4.8 is not for the break): choice %d", G.choice);
	choose(BL_OPT_SPOT8_KITCHEN);
	CHECK(on(8) && G.turn == 1 && G.in_hand && G.in_kitchen, "the 8 spotted, player 2 in hand behind the line");

	start("8: scratch on the break, a ball potted (4.3h)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(3); pot(4, P_FOOT_LOW); pot(0, P_HEAD_LOW); after();
	CHECK(G.last.foul == BL_FOUL_SCRATCH && !G.choice && G.turn == 1 && G.in_hand && G.in_kitchen && !on(4),
		"player 2 in hand behind the line, the 4 stays down: choice %d kitchen %d", G.choice, G.in_kitchen);

	start("8: an object ball off on the break (4.3g)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(4); off(5); after();
	CHECK(G.last.foul == BL_FOUL_OFF_TABLE && G.choice == BL_CH_BREAK_FOUL && G.chooser == 1 && !on(5),
		"the 5 stays off, player 2 decides");
	choose(BL_OPT_KITCHEN);
	CHECK(G.turn == 1 && G.in_hand && G.in_kitchen, "ball in hand behind the line");

	start("8: the 8 off on the break (4.3g)", BL_GAME_8BALL, 0);
	shot(); hit(1); rails(4); off(8); after();
	CHECK(!G.over && on(8) && G.choice == BL_CH_BREAK_FOUL, "the 8 spotted, not lost");
	choose(BL_OPT_ACCEPT);
	CHECK(G.turn == 1 && !G.in_hand, "table accepted as it lies");

	/* -- open table, calls (4.4, 1.7) -- */
	start("8: open, the called ball in the called pocket (4.4)", BL_GAME_8BALL, 1);
	shot(); call(3, P_FOOT_HIGH); hit(3); pot(3, P_FOOT_HIGH); after();
	CHECK(G.group[0] == BL_GRP_SOLIDS && G.group[1] == BL_GRP_STRIPES && G.turn == 0, "solids for player 1");

	start("8: open, the called ball in another pocket", BL_GAME_8BALL, 1);
	shot(); call(3, P_FOOT_HIGH); hit(3); pot(3, P_SIDE_HIGH); after();
	CHECK(!G.last.foul && G.group[0] == BL_GRP_OPEN && G.turn == 1 && !G.in_hand && !on(3),
		"no foul, still open, play passes, the 3 stays down");

	start("8: open, another ball goes in", BL_GAME_8BALL, 1);
	shot(); call(3, P_FOOT_HIGH); hit(3); pot(11, P_SIDE_LOW); rails(1); after();
	CHECK(!G.last.foul && G.group[0] == BL_GRP_OPEN && G.turn == 1, "open, play passes");

	start("8: open, a stripe first to pot a called solid (4.4)", BL_GAME_8BALL, 1);
	shot(); call(2, P_FOOT_LOW); hit(12); pot(2, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.group[0] == BL_GRP_SOLIDS && G.turn == 0, "legal: solids");

	start("8: open, the 8 first (4.4)", BL_GAME_8BALL, 1);
	shot(); call(2, P_FOOT_LOW); hit(8); pot(2, P_FOOT_LOW); after();
	CHECK(G.last.foul == BL_FOUL_WRONG_BALL && G.turn == 1 && G.in_hand && !G.in_kitchen && G.group[0] == BL_GRP_OPEN,
		"foul, ball in hand anywhere, still open");

	start("8: open, the solids all down: the 8 may be played (4.4)", BL_GAME_8BALL, 1);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); pot(8, P_SIDE_HIGH); after();
	CHECK(G.over && G.winner == 0, "player 1 claims solids and wins: over %d winner %d", G.over, G.winner);

	start("8: open, a legal ball and the 8 at once: the legal one first (3.2)", BL_GAME_8BALL, 1);
	shot(); call(5, P_HEAD_HIGH); hit(8); hit(5); pot(5, P_HEAD_HIGH); after();
	CHECK(!G.last.foul && G.group[0] == BL_GRP_SOLIDS, "foul %d", G.last.foul);

	/* -- groups set -- */
	start("8: the other group first (3.2)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); hit(13); pot(4, P_FOOT_LOW); after();
	CHECK(G.last.foul == BL_FOUL_WRONG_BALL && G.turn == 1 && G.in_hand && !on(4), "foul; the 4 stays down (4.7)");

	start("8: nothing hit (3.3)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); after();
	CHECK(G.last.foul == BL_FOUL_NO_HIT && G.turn == 1 && G.in_hand, "foul %d", G.last.foul);

	start("8: no rail after contact (3.3)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); hit(4); after();
	CHECK(G.last.foul == BL_FOUL_NO_RAIL && G.turn == 1 && G.in_hand, "foul %d", G.last.foul);

	start("8: a ball potted needs no rail (3.3)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); hit(4); pot(4, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.turn == 0, "foul %d", G.last.foul);

	start("8: scratch (3.1): ball in hand anywhere (4.9)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); hit(4); pot(4, P_FOOT_LOW); pot(0, P_FOOT_HIGH); after();
	CHECK(G.last.foul == BL_FOUL_SCRATCH && G.turn == 1 && G.in_hand && !G.in_kitchen && !on(4), "foul %d", G.last.foul);

	start("8: an object ball off the table (3.5): not spotted (4.7)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(4, P_FOOT_LOW); hit(4); rails(1); off(14); after();
	CHECK(G.last.foul == BL_FOUL_OFF_TABLE && !on(14) && G.turn == 1, "foul %d", G.last.foul);

	start("8: safety: the ball potted stays down, play passes (2.16)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	G.safety = true;
	shot(); hit(4); pot(4, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.turn == 1 && !on(4) && !G.safety, "turn %d", G.turn);

	start("8: three fouls do not lose an 8-ball rack (3.13)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	{
		int k;

		for (k = 0; k < 3; k++) {
			G.turn = 0;
			G.in_hand = false;
			shot(); after();
		}
	}
	CHECK(!G.over, "the rack ended");

	/* -- the 8 (4.8) -- */
	start("8: the 8 too soon (4.8b)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(3, P_FOOT_LOW); hit(3); pot(8, P_FOOT_LOW); after();       /* a combination */
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_EARLY && G.score[1] == 1, "winner %d lose %d", G.winner, G.last.lose);

	start("8: the 8 first and in, on solids (4.8a)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	shot(); call(8, P_FOOT_LOW); hit(8); pot(8, P_FOOT_LOW); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_FOUL, "lose %d", G.last.lose);

	start("8: the 8 with the last of the group (4.8b)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	bl_place(&S, ball(7), T.w / 2, T.h / 3);
	shot(); call(7, P_FOOT_LOW); hit(7); pot(7, P_FOOT_LOW); pot(8, P_SIDE_LOW); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_EARLY, "lose %d", G.last.lose);

	start("8: the 8 as called: the rack (4.5)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); pot(8, P_SIDE_HIGH); after();
	CHECK(G.over && G.winner == 0 && G.match_over && G.score[0] == 1, "winner %d", G.winner);

	start("8: the 8 in another pocket (4.8c)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); pot(8, P_HEAD_HIGH); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_POCKET, "lose %d", G.last.lose);

	start("8: the 8 and the cue ball (4.8a)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); pot(8, P_SIDE_HIGH); pot(0, P_FOOT_LOW); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_FOUL, "lose %d", G.last.lose);

	start("8: on the 8, a scratch alone is a foul, not the rack", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); rails(1); pot(0, P_FOOT_LOW); after();
	CHECK(!G.over && G.last.foul == BL_FOUL_SCRATCH && G.turn == 1 && G.in_hand, "over %d", G.over);

	start("8: the 8 off the table (4.8d)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	shot(); call(8, P_SIDE_HIGH); hit(8); off(8); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_OFF, "lose %d", G.last.lose);

	start("8: the 8 on a safety (4.8c)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_SOLIDS);
	G.safety = true;
	shot(); hit(8); pot(8, P_SIDE_HIGH); after();
	CHECK(G.over && G.winner == 1, "winner %d", G.winner);

	/* -- 3.11 -- */
	start("8: from the kitchen at a ball in it (3.11)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	bl_place(&S, ball(2), T.head_x - BL_MM(200), T.h / 3);
	G.in_hand = G.in_kitchen = true;
	shot(); call(2, P_HEAD_LOW); hit(2); pot(2, P_HEAD_LOW); after();
	CHECK(G.last.foul == BL_FOUL_KITCHEN && G.turn == 1 && G.in_hand && !G.in_kitchen, "foul %d", G.last.foul);

	start("8: from the kitchen, the cue ball out and back first (3.11)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	bl_place(&S, ball(2), T.head_x - BL_MM(200), T.h / 3);
	G.in_hand = G.in_kitchen = true;
	shot(); R.cue_crossed = true; call(2, P_HEAD_LOW); hit(2); pot(2, P_HEAD_LOW); after();
	CHECK(!G.last.foul && G.turn == 0, "foul %d", G.last.foul);

	start("8: from the kitchen at a ball on the head string (3.11)", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	bl_place(&S, ball(2), T.head_x, T.h / 3);
	G.in_hand = G.in_kitchen = true;
	shot(); call(2, P_FOOT_LOW); hit(2); pot(2, P_FOOT_LOW); after();
	CHECK(!G.last.foul, "foul %d", G.last.foul);

	/* -- the options -- */
	O.calls = BL_CALL_NONE;
	start("8, no calls: any ball of the group", BL_GAME_8BALL, 1);
	shot(); hit(6); pot(6, P_SIDE_HIGH); pot(10, P_FOOT_LOW); after();
	CHECK(G.group[0] == BL_GRP_SOLIDS && G.turn == 0, "the first down decides: group %d", G.group[0]);
	shot(); hit(2); pot(12, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.turn == 1, "only the other group's: play passes");
	G.turn = 0;
	clear(BL_GRP_SOLIDS);
	shot(); hit(8); pot(8, P_HEAD_LOW); after();
	CHECK(G.over && G.winner == 0, "the 8 anywhere");

	O.calls = BL_CALL_EIGHT;
	start("8, the 8 called: the 8 elsewhere loses", BL_GAME_8BALL, 1);
	groups(BL_GRP_STRIPES);
	shot(); hit(9); pot(9, P_FOOT_LOW); after();
	CHECK(G.turn == 0, "an uncalled stripe counts");
	clear(BL_GRP_STRIPES);
	shot(); call(8, P_FOOT_LOW); hit(8); pot(8, P_FOOT_HIGH); after();
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_EIGHT_POCKET, "lose %d", G.last.lose);
	bl_game_default_opts(&O);
}

static void nine_ball(void)
{
	int k;

	/* -- the break (5.3, regulation 16) -- */
	start("9: break, the 1 first, a ball potted", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(2); crossed(2); pot(4, P_FOOT_LOW); after();
	CHECK(!G.last.foul && G.turn == 0 && G.may_push && !G.choice, "foul %d may_push %d", G.last.foul, G.may_push);

	start("9: break, another ball first (3.2)", BL_GAME_9BALL, 0);
	shot(); hit(2); rails(4); crossed(3); after();
	CHECK(G.last.foul == BL_FOUL_WRONG_BALL && G.turn == 1 && G.in_hand && !G.in_kitchen && G.fouls[0] == 1 && !G.may_push,
		"foul %d", G.last.foul);

	start("9: break, nothing potted, three to a rail (5.3)", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(3); crossed(3); after();
	CHECK(G.last.foul == BL_FOUL_BREAK && G.turn == 1 && G.in_hand, "foul %d", G.last.foul);

	start("9: the 9 on the break (5.5)", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); pot(9, P_SIDE_LOW); pot(6, P_FOOT_LOW); crossed(1); after();
	CHECK(G.over && G.winner == 0, "winner %d", G.winner);

	start("9: the 9 on a foul break (5.6)", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(3); pot(9, P_SIDE_LOW); pot(0, P_HEAD_LOW); after();
	CHECK(!G.over && on(9) && G.last.foul == BL_FOUL_SCRATCH && G.turn == 1 && G.in_hand, "the 9 spotted");

	start("9: short of three (regulation 16), handed back", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(2); after();
	CHECK(!G.last.foul && G.choice == BL_CH_THREE_BALL && G.chooser == 1, "choice %d", G.choice);
	choose(BL_OPT_PASS);
	CHECK(G.turn == 0 && G.may_push && !G.breaking, "the breaker shoots, and may push out");

	start("9: short of three, accepted: no push out", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(1); pot(3, P_FOOT_LOW); after();
	choose(BL_OPT_SHOOT);
	CHECK(G.turn == 1 && !G.may_push, "may_push %d", G.may_push);

	start("9: the 9 down on a break short of three", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); pot(9, P_FOOT_LOW); crossed(1); after();
	CHECK(!G.over && on(9) && G.choice == BL_CH_THREE_BALL, "spotted, not won");

	O.three_ball = 0;
	start("9: without regulation 16, four to a rail is enough", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); after();
	CHECK(!G.choice && !G.last.foul && G.turn == 1 && G.may_push, "choice %d", G.choice);
	O.three_ball = 1;

	/* -- the push out (5.4) -- */
	start("9: push out: nothing hit is no foul", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(3); after();
	CHECK(G.turn == 1 && G.may_push, "player 2 may push");
	G.push = true;
	shot(); after();
	CHECK(!G.last.foul && G.choice == BL_CH_PUSH_OUT && G.chooser == 0, "foul %d choice %d", G.last.foul, G.choice);
	choose(BL_OPT_PASS);
	CHECK(G.turn == 1 && !G.may_push && !G.in_hand, "the pusher shoots again");

	start("9: push out with a scratch is a foul", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(3); after();
	G.push = true;
	shot(); pot(0, P_SIDE_LOW); after();
	CHECK(G.last.foul == BL_FOUL_SCRATCH && G.turn == 0 && G.in_hand && !G.choice, "foul %d", G.last.foul);

	start("9: the 9 on a push out comes back (5.6)", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(3); after();
	G.push = true;
	shot(); hit(9); pot(9, P_FOOT_LOW); after();
	CHECK(!G.over && on(9) && G.choice == BL_CH_PUSH_OUT, "spotted");
	choose(BL_OPT_SHOOT);
	CHECK(G.turn == 0, "player 1 shoots");

	start("9: no push out after the first shot", BL_GAME_9BALL, 0);
	shot(); hit(1); rails(4); crossed(3); after();
	shot(); hit(1); rails(1); after();
	CHECK(!G.may_push, "may_push %d", G.may_push);

	/* -- play (5.5) -- */
	start("9: a combination on the 9 wins", BL_GAME_9BALL, 1);
	shot(); hit(1); pot(9, P_FOOT_HIGH); after();
	CHECK(G.over && G.winner == 0, "winner %d", G.winner);

	start("9: any ball potted goes on", BL_GAME_9BALL, 1);
	shot(); hit(1); pot(6, P_FOOT_HIGH); after();
	CHECK(G.turn == 0 && !G.last.foul, "turn %d", G.turn);

	start("9: the lowest ball first (5.7)", BL_GAME_9BALL, 1);
	bl_remove(&S, ball(1));
	shot(); hit(3); pot(9, P_FOOT_HIGH); after();
	CHECK(G.last.foul == BL_FOUL_WRONG_BALL && on(9) && !G.over && G.turn == 1 && G.in_hand, "the 9 spotted");

	start("9: the 9 off the table on a foul is spotted", BL_GAME_9BALL, 1);
	shot(); hit(1); off(9); after();
	CHECK(G.last.foul == BL_FOUL_OFF_TABLE && on(9) && !G.over, "spotted");

	start("9: three fouls in a row lose the rack (3.13)", BL_GAME_9BALL, 1);
	for (k = 0; k < 3; k++) {
		G.turn = 0;
		G.in_hand = false;
		shot(); hit(1); after();           /* no rail */
		if (k == 1)
			CHECK(strstr(G.msg, "two fouls") != NULL, "no warning: \"%s\"", G.msg);
		/* the other player misses, legally */
		if (k < 2) {
			shot(); hit(ball(1) ? 1 : 2); rails(1); after();
		}
	}
	CHECK(G.over && G.winner == 1 && G.last.lose == BL_LOSE_THREE_FOULS, "over %d lose %d", G.over, G.last.lose);

	start("9: a legal shot clears the fouls", BL_GAME_9BALL, 1);
	shot(); hit(1); after();
	G.turn = 0; G.in_hand = false;
	shot(); hit(1); after();
	G.turn = 0; G.in_hand = false;
	shot(); hit(1); rails(1); after();
	CHECK(G.fouls[0] == 0, "fouls %d", G.fouls[0]);
	G.turn = 0;
	shot(); hit(1); after();
	CHECK(!G.over && G.fouls[0] == 1, "over %d", G.over);
}

static void match(void)
{
	int r;

	O.race = 3;
	start("match: race to 3, breaks in turn", BL_GAME_9BALL, 0);
	for (r = 0; r < 5 && !G.match_over; r++) {
		int b = G.breaker;

		CHECK(G.breaking && G.turn == b, "rack %d: breaker %d turn %d", r, b, G.turn);
		/* the breaker always pots the 9 on the break */
		shot(); hit(1); rails(4); pot(9, P_FOOT_LOW); crossed(2); after();
		CHECK(G.over && G.winner == b, "rack %d", r);
		bl_game_next_rack(&G, &S);
		if (!G.match_over)
			CHECK(G.breaker == (b ^ 1), "alternate breaks");
	}
	CHECK(G.match_over && G.score[0] == 3 && G.score[1] == 2 && G.racks == 5, "score %d-%d", G.score[0], G.score[1]);

	O.break_rule = BL_BREAK_WINNER;
	start("match: the winner breaks", BL_GAME_8BALL, 1);
	groups(BL_GRP_SOLIDS);
	clear(BL_GRP_STRIPES);
	G.turn = 1;
	shot(); call(8, P_SIDE_HIGH); hit(8); pot(8, P_SIDE_HIGH); after();
	CHECK(G.over && G.winner == 1 && !G.match_over, "player 2 took a rack early: winner %d", G.winner);
	bl_game_next_rack(&G, &S);
	CHECK(G.breaker == 1 && G.turn == 1 && G.breaking && !G.over && on(8) && G.group[0] == BL_GRP_OPEN, "player 2 breaks");
	bl_game_default_opts(&O);
}

static void spotting(void)
{
	int i, n;
	bl_q16 x;

	start("spot (1.5): on the foot spot when it is free", BL_GAME_9BALL, 1);
	bl_remove(&S, ball(9));
	bl_game_spot(&S, ball(9));
	CHECK(on(9) && S.b[ball(9)].x == T.foot_x && S.b[ball(9)].y == T.h / 2, "x %d", S.b[ball(9)].x);

	start("spot (1.5): behind the rack, as close as it goes", BL_GAME_9BALL, 1);
	bl_remove(&S, ball(1));
	bl_game_spot(&S, ball(1));
	CHECK(on(1) && S.b[ball(1)].x > T.foot_x && S.b[ball(1)].y == T.h / 2, "x %d", S.b[ball(1)].x);
	CHECK(bl_free_spot(&S, S.b[ball(1)].x, S.b[ball(1)].y, ball(1)), "overlaps");
	/* touching (or all but) the ball it stopped against */
	{
		int64_t best = -1;

		for (i = 2; i <= 9; i++) {
			int64_t dx = S.b[ball(i)].x - S.b[ball(1)].x, dy = S.b[ball(i)].y - S.b[ball(1)].y;
			int64_t d = dx * dx + dy * dy;

			if (best < 0 || d < best)
				best = d;
		}
		CHECK(best < (int64_t)(2 * T.k.r + BL_MM(1)) * (2 * T.k.r + BL_MM(1)), "not against the rack");
	}

	start("spot (1.5): the line behind taken: in front", BL_GAME_8BALL, 1);
	for (i = 1; i <= 15; i++)
		bl_remove(&S, ball(i));
	for (n = 1, x = T.foot_x; x <= T.w - T.k.r && n <= 15; n++, x += 2 * T.k.r + BL_MM(2))
		if (n != 8)
			bl_place(&S, ball(n), x, T.h / 2);
		else
			x -= 2 * T.k.r + BL_MM(2);
	bl_game_spot(&S, ball(8));
	CHECK(on(8) && S.b[ball(8)].x < T.foot_x && bl_free_spot(&S, S.b[ball(8)].x, T.h / 2, ball(8)),
		"x %d", S.b[ball(8)].x);
}

/* -- 2. reports from real shots -- */

static bl_cue_t aim_at(bl_q16 tx, bl_q16 ty, int speed_mm)
{
	bl_cue_t c;

	memset(&c, 0, sizeof(c));
	c.aim = bl_atan2(ty - S.b[0].y, tx - S.b[0].x);
	c.speed = BL_MM(speed_mm);
	return c;
}

/* a table with only the cue ball and ball 1 (the 1 of a 9-ball rack) */
static void two_balls(const char *name, bl_q16 cx, bl_q16 cy, bl_q16 ox, bl_q16 oy)
{
	int i;

	start(name, BL_GAME_9BALL, 1);
	for (i = 1; i < G.n; i++)
		bl_remove(&S, i);
	bl_place(&S, 0, cx, cy);
	bl_place(&S, ball(1), ox, oy);
}

static void reports(void)
{
	bl_q16 r = T.k.r;
	bl_cue_t c;
	const bl_pocket_t *pk;

	/* straight into the foot corner */
	bl_table_build(&T, BL_TABLE_POOL9);
	pk = &T.pocket[P_FOOT_HIGH];
	two_balls("report: a pot into the foot corner", T.w / 2, T.h / 2, T.w * 3 / 4, T.h * 3 / 4);
	{
		/* the ghost ball: behind the 1 on its line to the pocket */
		bl_q16 ox = S.b[ball(1)].x, oy = S.b[ball(1)].y;
		int32_t ux, uy;

		bl_unit(pk->mx - ox, pk->my - oy, &ux, &uy);
		c = aim_at(ox - (bl_q16)(((int64_t)ux * 2 * r) >> 30), oy - (bl_q16)(((int64_t)uy * 2 * r) >> 30), 2000);
	}
	bl_report_shot(&R, &S, &c);
	CHECK(R.nfirst == 1 && R.first[0] == ball(1), "first %d", R.nfirst ? R.first[0] : -1);
	CHECK((R.potted & (1u << ball(1))) && R.npot >= 1 && R.pot_pocket[0] == P_FOOT_HIGH, "pocket %d", R.npot ? R.pot_pocket[0] : -1);

	/* a soft touch: nothing reaches a rail */
	two_balls("report: a soft touch, no rail", T.w / 2, T.h / 2, T.w / 2 + BL_MM(300), T.h / 2);
	c = aim_at(S.b[ball(1)].x, S.b[ball(1)].y, 500);
	bl_report_shot(&R, &S, &c);
	CHECK(R.hit_any && !R.rail_after && R.npot == 0, "rail_after %d", R.rail_after);
	bl_game_judge(&G, &R, &S, &G.last);
	CHECK(G.last.foul == BL_FOUL_NO_RAIL, "foul %d", G.last.foul);

	/* the same, harder: the 1 to the foot rail */
	two_balls("report: rail after contact", T.w / 2, T.h / 2, T.w / 2 + BL_MM(300), T.h / 2);
	c = aim_at(S.b[ball(1)].x, S.b[ball(1)].y, 2500);
	bl_report_shot(&R, &S, &c);
	CHECK(R.rail_after && (R.railed & (1u << ball(1))), "rail_after %d railed %x", R.rail_after, R.railed);

	/* 2.7: the 1 frozen to the side rail, pushed into it softly */
	two_balls("report: a frozen ball into its rail (2.7)", T.w / 2, T.h - r - BL_MM(200), T.w / 2, T.h - r);
	c = aim_at(S.b[ball(1)].x, S.b[ball(1)].y, 700);
	bl_report_shot(&R, &S, &c);
	CHECK(R.hit_any && !(R.railed & (1u << ball(1))), "the frozen ball's own rail counted: railed %x", R.railed);
	CHECK(!R.rail_after || (R.railed & 1u) == 0, "rail_after %d", R.rail_after);

	/* ... hard: it comes off and back? It leaves the rail only if it bounces; a
	 * firm hit sends the cue ball back off it -- either way, no frozen count */

	/* the cue ball frozen to a rail, played away from it: no rail */
	two_balls("report: the cue ball off its own rail (2.7)", T.w / 2, r, T.w / 2, r + BL_MM(150));
	c = aim_at(S.b[ball(1)].x, S.b[ball(1)].y, 300);
	bl_report_shot(&R, &S, &c);
	CHECK(R.hit_any && !R.rail_after, "rail_after %d", R.rail_after);

	/* 3.11: from the kitchen, to the foot rail and back onto a ball in the kitchen */
	two_balls("report: out past the head string and back (3.11)", T.head_x - BL_MM(100), T.h / 2 - BL_MM(150),
		T.head_x - BL_MM(300), T.h / 2 + BL_MM(150));
	c = aim_at(T.w - r, T.h / 2, 3500);
	bl_report_shot(&R, &S, &c);
	CHECK(R.cue_crossed && R.rail_after == R.rail_after, "cue_crossed %d", R.cue_crossed);

	two_balls("report: straight at a ball in the kitchen (3.11)", T.head_x - BL_MM(100), T.h / 2,
		T.head_x - BL_MM(400), T.h / 2);
	c = aim_at(S.b[ball(1)].x, S.b[ball(1)].y, 1500);
	bl_report_shot(&R, &S, &c);
	CHECK(R.nfirst == 1 && !R.cue_crossed && bl_report_above(&R, R.first_x[0]), "crossed %d", R.cue_crossed);
	G.in_kitchen = true;
	G.game = BL_GAME_8BALL;     /* the 1 is a solid; an open table */
	bl_game_judge(&G, &R, &S, &G.last);
	CHECK(G.last.foul == BL_FOUL_KITCHEN, "foul %d", G.last.foul);
}

/* -- 3. racks -- */

static struct {
	int racks, unfinished, shots, fouls[BL_FOUL_COUNT], choices[8], lose[8], wins, declared;
	int breaks, break_legal, break_pot, eight_break, nine_break, short3, scratch_break;
} st[BL_GAME_COUNT];

static bl_play_t P;
static uint32_t rs = 12345;

static int rnd(int n)
{
	return (int)(bl_rand(&rs) % (uint32_t)n);
}

/* the cut to pot ball i in pocket k: the aim and how thin (0 full .. 2^30 a graze), or -1 */
static int64_t plan(int i, int k, bl_angle *aim)
{
	const bl_ball_t *c = &P.live.b[0], *o = &P.live.b[i];
	const bl_pocket_t *pk = &P.tab.pocket[k];
	int32_t ux, uy, vx, vy;
	bl_q16 gx, gy, r = P.tab.k.r;
	int64_t cosv;

	bl_unit(pk->mx - o->x, pk->my - o->y, &ux, &uy);
	gx = o->x - (bl_q16)(((int64_t)ux * 2 * r) >> 30);
	gy = o->y - (bl_q16)(((int64_t)uy * 2 * r) >> 30);
	if (gx == c->x && gy == c->y)
		return -1;
	bl_unit(gx - c->x, gy - c->y, &vx, &vy);
	cosv = ((int64_t)ux * vx + (int64_t)uy * vy) >> 30;
	if (cosv < (1 << 28))       /* thinner than ~75 degrees */
		return -1;
	*aim = bl_atan2(gy - c->y, gx - c->x);
	return (1 << 30) - cosv;
}

/* a simple player: the easiest cut of a legal ball, with some error */
static void take_shot(void)
{
	int i, k, bi = -1, bk = -1;
	int64_t best = 0;
	bl_angle aim = 0, a;

	if (P.g.breaking) {
		/* the break: hard, straight at the head ball */
		P.aim = bl_atan2(P.live.b[1].y - P.live.b[0].y, P.live.b[1].x - P.live.b[0].x) +
			(bl_angle)((rnd(2001) - 1000) * 2000);
		bl_play_update_aim(&P);
		P.power = 850 + rnd(150);
		P.side = P.height = 0;
		bl_play_shoot(&P);
		bl_play_skip(&P);
		return;
	}
	for (i = 1; i < P.live.n; i++) {
		if (P.live.b[i].state == BL_OFF || !bl_game_legal_ball(&P.g, &P.live, i))
			continue;
		for (k = 0; k < P.tab.npockets; k++) {
			int64_t thin = plan(i, k, &a);

			if (thin >= 0 && (bi < 0 || thin < best)) {
				best = thin;
				bi = i;
				bk = k;
				aim = a;
			}
		}
	}
	if (bi < 0) {
		/* nothing to pot: straight at a legal ball */
		for (i = 1; i < P.live.n; i++)
			if (P.live.b[i].state != BL_OFF && bl_game_legal_ball(&P.g, &P.live, i))
				break;
		if (i >= P.live.n)
			i = 1;
		aim = bl_atan2(P.live.b[i].y - P.live.b[0].y, P.live.b[i].x - P.live.b[0].x);
	}
	P.aim = aim + (bl_angle)((rnd(2001) - 1000) * 2000);   /* up to ~0.17 degrees off */
	bl_play_update_aim(&P);
	if (bk >= 0 && P.call_ball == bi && rnd(4))
		bl_play_call_pocket(&P, bk);
	P.power = 250 + rnd(450);
	P.side = P.height = 0;
	/* now and then: a push out (9-ball), a safety (8-ball), another pocket */
	if (P.g.may_push && rnd(3) == 0)
		bl_play_declare(&P);
	else if (P.g.game == BL_GAME_8BALL && rnd(25) == 0)
		bl_play_declare(&P);
	else if (P.g.game == BL_GAME_8BALL && rnd(25) == 0)
		bl_play_call_pocket(&P, -1);
	if (P.g.push || P.g.safety)
		st[P.g.game].declared++;
	bl_play_shoot(&P);
	bl_play_skip(&P);
}


static void play_racks(int game, int nracks)
{
	int r, n;

	bl_play_init(&P, 99);
	P.who[0] = P.who[1] = 0;    /* two people: the computer has its own tests */
	P.opts.race = 1;
	bl_play_new(&P, game, BL_TABLE_POOL9, 1000 + game);
	for (r = 0; r < nracks; r++) {
		char name[64];

		snprintf(name, sizeof(name), "racks: %s rack %d", bl_game_name(game), r);
		case_name = name;
		for (n = 0; n < 400 && !P.g.over; n++) {
			bool brk = P.g.breaking;
			int before = P.g.score[0] + P.g.score[1];

			if (P.g.choice) {
				st[game].choices[P.g.choice]++;
				bl_play_choose(&P, rnd(P.g.nopts));
				continue;
			}
			if (P.state == BL_ST_PLACE && P.g.breaking) {
				/* behind the head string, somewhere along it */
				bl_play_hand_to(&P, P.tab.head_x - BL_MM(100), P.tab.h / 4 + rnd((int)(P.tab.h >> 17)) * BL_ONE);
				bl_play_hand_place(&P);
			}
			if (P.state == BL_ST_PLACE) {
				int tries;

				/* somewhere random it may go */
				for (tries = 0; tries < 50; tries++) {
					bl_q16 x = P.tab.k.r + rnd((int)((P.tab.w - 2 * P.tab.k.r) >> 16)) * BL_ONE;
					bl_q16 y = P.tab.k.r + rnd((int)((P.tab.h - 2 * P.tab.k.r) >> 16)) * BL_ONE;

					if (bl_game_may_place(&P.g, &P.live, x, y)) {
						bl_play_hand_to(&P, x, y);
						break;
					}
				}
				bl_play_hand_place(&P);
				CHECK(P.state == BL_ST_AIM, "the cue ball could not be put down");
				if (P.state != BL_ST_AIM)
					break;
			}
			CHECK(P.state == BL_ST_AIM && P.live.b[0].state != BL_OFF, "stuck: state %d", P.state);
			if (P.state != BL_ST_AIM)
				break;
			take_shot();
			st[game].shots++;
			st[game].fouls[P.g.last.foul]++;
			if (brk) {
				uint32_t obj = P.rep.potted & ~1u;
				int k, q = 0, cr = 0;

				for (k = 1; k < 24; k++) {
					q += (obj >> k) & 1;
					cr += ((P.rep.crossed & ~P.rep.potted) >> k) & 1;
				}
				st[game].breaks++;
				st[game].break_legal += P.g.last.foul == 0 && P.g.last.choice != BL_CH_ILLEGAL_BREAK;
				st[game].break_pot += obj != 0;
				st[game].scratch_break += P.rep.scratch;
				st[game].eight_break += game == BL_GAME_8BALL && (obj & (1u << bl_game_ball(&P.g, 8)));
				st[game].nine_break += game == BL_GAME_9BALL && (obj & (1u << bl_game_ball(&P.g, 9)));
				st[game].short3 += q + cr < 3;
			}
			/* nothing overlaps (touching is fine) */
			{
				int a, b;
				bl_q16 rr = P.tab.k.r;
				int64_t lim = 2 * (int64_t)rr - BL_ONE / 100;

				for (a = 0; a < P.live.n; a++) {
					const bl_ball_t *ba = &P.live.b[a];

					if (ba->state == BL_OFF)
						continue;
					for (b = a + 1; b < P.live.n; b++) {
						const bl_ball_t *bb = &P.live.b[b];
						int64_t dx = ba->x - bb->x, dy = ba->y - bb->y;

						if (bb->state != BL_OFF)
							CHECK(dx * dx + dy * dy >= lim * lim, "balls %d and %d overlap", a, b);
					}
				}
			}
			CHECK(P.g.score[0] + P.g.score[1] == before + (P.g.over ? 1 : 0), "the score");
		}
		st[game].racks++;
		if (!P.g.over) {
			st[game].unfinished++;
			bl_play_new(&P, game, BL_TABLE_POOL9, P.seed + 1);
			continue;
		}
		st[game].lose[P.g.last.lose]++;
		st[game].wins += P.g.last.win;
		CHECK(P.g.match_over && P.g.score[P.g.winner] == 1, "a one-rack match");
		bl_play_next_rack(&P);
		CHECK(!P.g.over && P.g.breaking, "a new rack");
	}
}

static void print_stats(int game)
{
	int k;

	printf("%s: %d racks, %d unfinished, %.1f shots a rack; won on the %s %d, lost on",
		bl_game_name(game), st[game].racks, st[game].unfinished,
		(double)st[game].shots / (st[game].racks ? st[game].racks : 1),
		game == BL_GAME_8BALL ? "8" : "9", st[game].wins);
	for (k = 1; k < 6; k++)
		if (st[game].lose[k])
			printf(" %d:%d", k, st[game].lose[k]);
	printf("\n  fouls:");
	for (k = 1; k < BL_FOUL_COUNT; k++)
		if (st[game].fouls[k])
			printf(" %s %d,", bl_foul_name(k), st[game].fouls[k]);
	printf("\n  pushes / safeties declared %d; choices:", st[game].declared);
	for (k = 1; k < 7; k++)
		if (st[game].choices[k])
			printf(" %d:%d", k, st[game].choices[k]);
	printf("\n  breaks %d: legal %d, a ball down %d, the %s down %d, scratched %d, short of three %d\n",
		st[game].breaks, st[game].break_legal, st[game].break_pot, game == BL_GAME_8BALL ? "8" : "9",
		game == BL_GAME_8BALL ? st[game].eight_break : st[game].nine_break, st[game].scratch_break,
		st[game].short3);
}

int main(int argc, char **argv)
{
	int nracks = argc > 1 ? atoi(argv[1]) : 100;

	bl_game_default_opts(&O);
	eight_ball();
	nine_ball();
	match();
	spotting();
	reports();
	case_name = "racks";
	play_racks(BL_GAME_8BALL, nracks);
	play_racks(BL_GAME_9BALL, nracks);
	print_stats(BL_GAME_8BALL);
	print_stats(BL_GAME_9BALL);
	CHECK(st[BL_GAME_8BALL].unfinished * 20 <= st[BL_GAME_8BALL].racks, "too many 8-ball racks unfinished");
	CHECK(st[BL_GAME_9BALL].unfinished * 20 <= st[BL_GAME_9BALL].racks, "too many 9-ball racks unfinished");
	if (nracks >= 100) {
		CHECK(st[BL_GAME_9BALL].choices[BL_CH_PUSH_OUT] > 0, "no push out was played");
		CHECK(st[BL_GAME_9BALL].choices[BL_CH_THREE_BALL] > 0, "no break was short of three");
		CHECK(st[BL_GAME_8BALL].choices[BL_CH_EIGHT_BREAK] > 0, "the 8 never went down on a break");
	}
	printf("casebook: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
