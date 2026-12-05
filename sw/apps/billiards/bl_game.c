/*
 * Zeitlos billiards -- the balls, the racks, the match, the choices.
 * The rules themselves are in bl_rules.c. See bl_game.h.
 */

#include <stdio.h>
#include <string.h>

#include "bl_game.h"

/* the colours of pool's 1..8 (9..15 are 1..7 with a stripe) */
static const uint8_t pool_colour[9] = {
	BL_BC_WHITE, BL_BC_YELLOW, BL_BC_BLUE, BL_BC_RED, BL_BC_PURPLE,
	BL_BC_ORANGE, BL_BC_GREEN, BL_BC_MAROON, BL_BC_BLACK,
};

/* snooker's colours, in bl_snooker_spots() order: yellow, green, brown, blue, pink, black */
static const uint8_t snooker_colour[6] = {
	BL_BC_YELLOW, BL_BC_GREEN, BL_BC_BROWN, BL_BC_BLUE, BL_BC_PINK, BL_BC_BLACK,
};

static void set_id(bl_game_t *g, int i, int num, int kind, int colour, int stripe)
{
	g->id[i].num = (uint8_t)num;
	g->id[i].kind = (uint8_t)kind;
	g->id[i].colour = (uint8_t)colour;
	g->id[i].stripe = (uint8_t)stripe;
}

static void set_pool_id(bl_game_t *g, int i, int num)
{
	set_id(g, i, num, num == 8 ? BL_K_EIGHT : num < 8 ? BL_K_SOLID : BL_K_STRIPE,
		pool_colour[num > 8 ? num - 8 : num], num > 8);
}

static int is_pool(int table)
{
	return table == BL_TABLE_POOL9 || table == BL_TABLE_POOL8 || table == BL_TABLE_POOL7;
}

void bl_game_default_opts(bl_opts_t *o)
{
	o->calls = BL_CALL_ALL;
	o->three_ball = 1;
	o->break_rule = BL_BREAK_ALTERNATE;
	o->race = 1;
}

int bl_game_ball(const bl_game_t *g, int num)
{
	int i;

	for (i = 1; i < g->n; i++)
		if (g->id[i].num == num && g->id[i].kind != BL_K_CUE)
			return i;
	return -1;
}

void bl_game_hand_spot(const bl_game_t *g, const bl_table_t *t, bl_q16 *x, bl_q16 *y)
{
	if (g->table == BL_TABLE_SNOOKER) {
		/* in the D, behind the brown */
		*x = t->head_x - t->d_r / 2;
		*y = t->h / 2 + t->d_r / 3;
	} else if (g->table == BL_TABLE_CAROM) {
		*x = t->w / 4;
		*y = t->h / 2 - BL_MM(152);
	} else {
		*x = t->head_x - BL_MM(60);
		*y = t->h / 2;
	}
}

/* shuffles a[0..n-1] */
static void shuffle(uint8_t *a, int n, uint32_t *rs)
{
	int i;

	for (i = n - 1; i > 0; i--) {
		int j = (int)(bl_rand(rs) % (uint32_t)(i + 1));
		uint8_t t = a[i];

		a[i] = a[j];
		a[j] = t;
	}
}

/*
 * Which number goes in each place of a pool rack, front to back.
 *
 * 8-ball (WPA 4.2): the 8 in the middle of the third row (the first
 * ball straight behind the apex), a solid in one back corner and a
 * stripe in the other, the rest as they come.
 *
 * 9-ball (5.2): the 1 at the apex, the 9 in the middle, the rest as
 * they come.
 */
static void pool_order(int game, uint32_t seed, uint8_t *num, int *n)
{
	uint32_t rs = seed * 2654435761u + 12345u;
	int i, k;

	if (game == BL_GAME_9BALL) {
		uint8_t rest[7] = { 2, 3, 4, 5, 6, 7, 8 };

		shuffle(rest, 7, &rs);
		*n = 9;
		num[0] = 1;
		num[4] = 9;
		for (i = 1, k = 0; i < 9; i++)
			if (i != 4)
				num[i] = rest[k++];
		return;
	}
	{
		uint8_t solids[7] = { 1, 2, 3, 4, 5, 6, 7 }, stripes[7] = { 9, 10, 11, 12, 13, 14, 15 };
		uint8_t rest[12];
		int left = bl_rand(&rs) & 1;

		shuffle(solids, 7, &rs);
		shuffle(stripes, 7, &rs);
		*n = 15;
		num[4] = 8;
		num[10] = left ? solids[0] : stripes[0];
		num[14] = left ? stripes[0] : solids[0];
		for (i = 0; i < 6; i++) {
			rest[i] = solids[1 + i];
			rest[6 + i] = stripes[1 + i];
		}
		shuffle(rest, 12, &rs);
		for (i = 0, k = 0; i < 15; i++)
			if (i != 4 && i != 10 && i != 14)
				num[i] = rest[k++];
	}
}

/* racks the balls for the rack about to start */
static void rack(bl_game_t *g, bl_sim_t *sim, const bl_table_t *t)
{
	bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX], hx, hy;
	uint32_t seed = g->seed++;
	int i, n;

	set_id(g, 0, 0, BL_K_CUE, BL_BC_WHITE, 0);
	g->in_hand = true;
	g->in_kitchen = false;
	if (is_pool(t->kind)) {
		uint8_t num[BL_RACK_MAX];
		int shape = g->game == BL_GAME_9BALL ? BL_RACK_DIAMOND9 : BL_RACK_TRIANGLE15;

		n = bl_rack_shape(t, shape, t->foot_x, t->h / 2, seed, px, py);
		if (shape == BL_RACK_DIAMOND9) {
			/* the 9 (the middle) on the foot spot, the 1 towards the head (5.2) */
			bl_q16 d = t->foot_x - px[4];

			for (i = 0; i < n; i++)
				px[i] += d;
		}
		if (g->game == BL_GAME_PRACTICE) {
			/* practice racks the 8-ball way, in order */
			static const uint8_t in_order[15] = { 1, 9, 2, 10, 8, 3, 4, 14, 11, 5, 12, 6, 15, 13, 7 };

			memcpy(num, in_order, 15);
		} else {
			pool_order(g->game, seed, num, &n);
		}
		g->n = n + 1;
		bl_sim_init(sim, t, g->n);
		for (i = 0; i < n; i++) {
			set_pool_id(g, i + 1, num[i]);
			bl_place(sim, i + 1, px[i], py[i]);
		}
		g->in_kitchen = g->game != BL_GAME_PRACTICE;
	} else if (t->kind == BL_TABLE_SNOOKER) {
		bl_q16 sx[6], sy[6];

		bl_snooker_spots(t, sx, sy);
		/* the reds' apex as close behind the pink as it can be without touching */
		n = bl_rack_shape(t, BL_RACK_SNOOKER15, sx[4] + 2 * t->k.r + BL_MM(1), t->h / 2, seed, px, py);
		g->n = 1 + 6 + n;
		bl_sim_init(sim, t, g->n);
		for (i = 0; i < 6; i++) {
			set_id(g, 1 + i, 2 + i, BL_K_COLOUR, snooker_colour[i], 0);
			bl_place(sim, 1 + i, sx[i], sy[i]);
		}
		for (i = 0; i < n; i++) {
			set_id(g, 7 + i, 1, BL_K_RED, BL_BC_RED, 0);
			bl_place(sim, 7 + i, px[i], py[i]);
		}
		g->in_kitchen = true;   /* in the D */
	} else {
		/* carom: the red on the foot spot, the yellow on the head spot */
		g->n = 3;
		bl_sim_init(sim, t, 3);
		set_id(g, 1, 1, BL_K_OBJECT, BL_BC_YELLOW, 0);
		set_id(g, 2, 2, BL_K_OBJECT, BL_BC_RED, 0);
		bl_place(sim, 1, t->w / 4, t->h / 2);
		bl_place(sim, 2, t->w - t->w / 4, t->h / 2);
		g->in_hand = false;
	}
	bl_game_hand_spot(g, t, &hx, &hy);
	bl_place(sim, 0, hx, hy);

	g->turn = g->breaker;
	g->group[0] = g->group[1] = BL_GRP_OPEN;
	g->fouls[0] = g->fouls[1] = 0;
	g->breaking = g->game != BL_GAME_PRACTICE;
	g->may_push = false;
	g->over = false;
	g->winner = -1;
	g->push = g->safety = false;
	g->call_ball = g->call_pocket = -1;
	g->choice = BL_CH_NONE;
	g->nopts = 0;
	memset(&g->last, 0, sizeof(g->last));
	if (g->game == BL_GAME_PRACTICE)
		strcpy(g->msg, "Practice");
	else if (g->o.race > 1)
		snprintf(g->msg, sizeof(g->msg), "Rack %d: player %d to break", g->racks + 1, g->breaker + 1);
	else
		snprintf(g->msg, sizeof(g->msg), "Player %d to break", g->breaker + 1);
}

void bl_game_new(bl_game_t *g, bl_sim_t *sim, const bl_table_t *t, int game,
	const bl_opts_t *o, uint32_t seed)
{
	memset(g, 0, sizeof(*g));
	g->game = game;
	g->table = t->kind;
	g->players = game == BL_GAME_PRACTICE ? 1 : 2;
	if (o)
		g->o = *o;
	else
		bl_game_default_opts(&g->o);
	if (g->o.race < 1)
		g->o.race = 1;
	g->seed = seed;
	g->breaker = 0;
	rack(g, sim, t);
}

void bl_game_next_rack(bl_game_t *g, bl_sim_t *sim)
{
	if (!g->over || g->match_over)
		return;
	if (g->o.break_rule == BL_BREAK_WINNER && g->winner >= 0)
		g->breaker = g->winner;
	else
		g->breaker ^= 1;
	rack(g, sim, sim->tab);
}

/* re-rack the same rack (4.3): the score stays, `who` breaks */
static void rerack(bl_game_t *g, bl_sim_t *sim, int who)
{
	g->breaker = who;
	rack(g, sim, sim->tab);
}

int bl_game_may_place(const bl_game_t *g, const bl_sim_t *sim, bl_q16 x, bl_q16 y)
{
	const bl_table_t *t = sim->tab;

	if (!bl_free_spot(sim, x, y, 0))
		return 0;
	if (!g->in_kitchen)
		return 1;
	if (g->table == BL_TABLE_SNOOKER) {
		int64_t dx = x - t->head_x, dy = y - t->h / 2;

		return x <= t->head_x && dx * dx + dy * dy <= (int64_t)t->d_r * t->d_r;
	}
	/* above the head string: not on it (WPA 2.1) */
	return x < t->head_x;
}

void bl_game_spot(bl_sim_t *sim, int i)
{
	const bl_table_t *t = sim->tab;
	bl_q16 y = t->h / 2, x, step = BL_ONE / 4;

	/* behind the foot spot towards the foot rail, as close to it as it goes */
	for (x = t->foot_x; x <= t->w - t->k.r; x += step)
		if (bl_free_spot(sim, x, y, i)) {
			bl_place(sim, i, x, y);
			return;
		}
	/* all taken: in front of it */
	for (x = t->foot_x; x >= t->k.r; x -= step)
		if (bl_free_spot(sim, x, y, i)) {
			bl_place(sim, i, x, y);
			return;
		}
}

/* -- the choices -- */

static void to_shoot(bl_game_t *g, int who)
{
	g->turn = who;
	snprintf(g->msg, sizeof(g->msg), "Player %d to shoot", who + 1);
}

void bl_game_choose(bl_game_t *g, bl_sim_t *sim, int k)
{
	int who = g->chooser, opt, ch = g->choice, e8 = bl_game_ball(g, 8);

	if (g->choice == BL_CH_NONE || k < 0 || k >= g->nopts)
		return;
	opt = g->opt[k];
	g->choice = BL_CH_NONE;
	g->nopts = 0;
	g->in_hand = g->in_kitchen = false;

	switch (opt) {
	case BL_OPT_ACCEPT:
		to_shoot(g, who);
		g->may_push = false;    /* regulation 16: no push out for who accepts */
		if (sim->b[0].state == BL_OFF) {
			g->in_hand = g->in_kitchen = true;
			snprintf(g->msg, sizeof(g->msg), "Player %d: ball in hand, behind the line", who + 1);
		}
		break;
	case BL_OPT_REBREAK_ME:
		rerack(g, sim, who);
		break;
	case BL_OPT_REBREAK_YOU:
		rerack(g, sim, who ^ 1);
		break;
	case BL_OPT_SPOT8:
		if (e8 > 0 && sim->b[e8].state == BL_OFF)
			bl_game_spot(sim, e8);
		to_shoot(g, who);
		break;
	case BL_OPT_SPOT8_KITCHEN:
		if (e8 > 0 && sim->b[e8].state == BL_OFF)
			bl_game_spot(sim, e8);
		/* fall through */
	case BL_OPT_KITCHEN:
		g->turn = who;
		g->in_hand = g->in_kitchen = true;
		snprintf(g->msg, sizeof(g->msg), "Player %d: ball in hand, behind the line", who + 1);
		break;
	case BL_OPT_SHOOT:
		to_shoot(g, who);
		g->may_push = false;
		break;
	case BL_OPT_PASS:
		to_shoot(g, who ^ 1);
		/* regulation 16: handed back, the breaker may push out */
		g->may_push = ch == BL_CH_THREE_BALL;
		break;
	default:
		break;
	}
	if (g->game == BL_GAME_9BALL && g->fouls[g->turn] == 2 && !g->breaking)
		snprintf(g->msg, sizeof(g->msg), "Player %d to shoot -- on two fouls", g->turn + 1);
}

/* -- names -- */

const char *bl_game_name(int game)
{
	return game == BL_GAME_8BALL ? "8-ball" : game == BL_GAME_9BALL ? "9-ball" : "Practice";
}

const char *bl_group_name(int grp)
{
	return grp == BL_GRP_SOLIDS ? "solids" : grp == BL_GRP_STRIPES ? "stripes" : "open";
}

const char *bl_foul_name(int foul)
{
	static const char *const names[BL_FOUL_COUNT] = {
		"no foul", "scratch", "no ball hit", "wrong ball first", "no rail",
		"ball off the table", "from the kitchen", "break: four to a rail",
	};

	return foul >= 0 && foul < BL_FOUL_COUNT ? names[foul] : "foul";
}

const char *bl_option_name(int opt)
{
	static const char *const names[BL_OPT_COUNT] = {
		"Play on", "Re-rack, I break", "Re-rack, you break", "Spot the 8",
		"Spot 8, ball in hand", "Ball in hand", "I shoot", "You shoot",
	};

	return opt >= 0 && opt < BL_OPT_COUNT ? names[opt] : "?";
}

const char *bl_calls_name(int calls)
{
	return calls == BL_CALL_EIGHT ? "call the 8" : calls == BL_CALL_NONE ? "no calls" : "call shots";
}
