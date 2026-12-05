/*
 * Zeitlos billiards -- the rules: practice, 8-ball and 9-ball, judged
 * from the shot report. WPA Rules of Play, effective 2025-09-15; the
 * numbers in the comments are its rules. See bl_game.h and
 * docs/billiards_rules.md.
 */

#include <stdio.h>
#include <string.h>

#include "bl_game.h"

static int popcount(uint32_t v)
{
	int n = 0;

	while (v) {
		v &= v - 1;
		n++;
	}
	return n;
}

/* the object balls of a group (or the 8: grp BL_GRP_OPEN, kind EIGHT) */
static int of_group(int kind, int grp)
{
	return (grp == BL_GRP_SOLIDS && kind == BL_K_SOLID) || (grp == BL_GRP_STRIPES && kind == BL_K_STRIPE);
}

/* balls of a group among the bits `on` */
static int left_of(const bl_game_t *g, uint32_t on, int grp)
{
	int i, n = 0;

	for (i = 1; i < g->n; i++)
		if ((on & (1u << i)) && of_group(g->id[i].kind, grp))
			n++;
	return n;
}

static uint32_t on_table(const bl_sim_t *sim)
{
	uint32_t on = 0;
	int i;

	for (i = 0; i < sim->n; i++)
		if (sim->b[i].state != BL_OFF)
			on |= 1u << i;
	return on;
}

static int lowest_of(const bl_game_t *g, uint32_t on)
{
	int i, best = -1;

	for (i = 1; i < g->n; i++)
		if ((on & (1u << i)) && (best < 0 || g->id[i].num < g->id[best].num))
			best = i;
	return best;
}

/* may the shooter hit ball i first, with the balls `on` on the table (3.2, 4.4) */
static bool legal_first(const bl_game_t *g, uint32_t on, int i)
{
	int kind, grp;

	if (i <= 0 || i >= g->n || !(on & (1u << i)))
		return false;
	kind = g->id[i].kind;
	switch (g->game) {
	case BL_GAME_9BALL:
		return i == lowest_of(g, on);
	case BL_GAME_8BALL:
		if (g->breaking)
			return true;
		grp = g->group[g->turn];
		if (grp == BL_GRP_OPEN) {
			/* on an open table anything but the 8 -- unless a whole
			 * group is down already: the shooter may claim it and
			 * play the 8 (4.4) */
			if (kind == BL_K_EIGHT)
				return left_of(g, on, BL_GRP_SOLIDS) == 0 || left_of(g, on, BL_GRP_STRIPES) == 0;
			return kind == BL_K_SOLID || kind == BL_K_STRIPE;
		}
		if (left_of(g, on, grp))
			return of_group(kind, grp);
		return kind == BL_K_EIGHT;
	default:
		return true;
	}
}

bool bl_game_legal_ball(const bl_game_t *g, const bl_sim_t *sim, int i)
{
	return legal_first(g, on_table(sim), i);
}

int bl_game_lowest(const bl_game_t *g, const bl_sim_t *sim)
{
	return lowest_of(g, on_table(sim));
}

int bl_game_needs_call(const bl_game_t *g, const bl_sim_t *sim)
{
	if (g->game != BL_GAME_8BALL || g->breaking || g->over || g->o.calls == BL_CALL_NONE)
		return 0;
	if (g->o.calls == BL_CALL_ALL)
		return 2;
	/* only the 8: when it is the ball on */
	return legal_first(g, on_table(sim), bl_game_ball(g, 8)) ? 1 : 0;
}

/* the pocket a ball went into, or -1 */
static int pocket_of(const bl_report_t *r, int ball)
{
	int k;

	for (k = 0; k < r->npot; k++)
		if (r->pot_ball[k] == ball)
			return (r->potted & (1u << ball)) ? r->pot_pocket[k] : -1;
	return -1;
}

/* the fouls every discipline here shares: 3.1, 3.5, 3.3 (no ball hit), 3.2 */
static int common_foul(const bl_game_t *g, const bl_report_t *r, bool wrong_ball_applies)
{
	int k;
	bool any_legal = false;

	if (r->scratch)
		return BL_FOUL_SCRATCH;
	if (r->off & ~1u)
		return BL_FOUL_OFF_TABLE;
	if (!r->hit_any)
		return BL_FOUL_NO_HIT;
	if (!wrong_ball_applies)
		return BL_FOUL_NONE;
	/* a legal and an illegal ball at nearly the same instant: the legal one was first */
	for (k = 0; k < r->nfirst; k++)
		if (legal_first(g, r->on_start, r->first[k]))
			any_legal = true;
	return any_legal ? BL_FOUL_NONE : BL_FOUL_WRONG_BALL;
}

/* 3.3: nothing potted, and no ball to a rail after the contact */
static bool no_rail(const bl_report_t *r)
{
	return r->npot == 0 && !r->rail_after;
}

/* 3.11: with the cue ball in hand above the head string, the first ball
 * met was above it too, and the cue ball never crossed it first */
static bool kitchen_foul(const bl_report_t *r)
{
	int k;

	if (r->cue_crossed || !r->nfirst)
		return false;
	for (k = 0; k < r->nfirst; k++)
		if (!bl_report_above(r, r->first_x[k]))
			return false;
	return true;
}

static void judge_8ball(const bl_game_t *g, const bl_report_t *r, const bl_sim_t *sim, bl_ruling_t *u)
{
	int me = g->turn, e8 = bl_game_ball(g, 8), i;
	uint32_t objects = r->potted & ~1u;
	bool down8 = e8 > 0 && (r->potted & (1u << e8)), off8 = e8 > 0 && (r->off & (1u << e8));

	if (g->breaking) {
		/* 4.3: no call; any ball first; a legal break pots a ball or
		 * drives four object balls to a rail */
		bool legal = objects || popcount(r->railed) >= 4;

		u->foul = r->scratch ? BL_FOUL_SCRATCH : (r->off & ~1u) ? BL_FOUL_OFF_TABLE : BL_FOUL_NONE;
		if (off8)
			u->spot |= 1u << e8;    /* 4.3(g): the 8 is spotted */
		if (!legal) {
			/* 4.3(d) */
			u->choice = BL_CH_ILLEGAL_BREAK;
			u->chooser = me ^ 1;
		} else if (down8 && !u->foul) {
			/* 4.3(e): not a foul; the breaker decides */
			u->choice = BL_CH_EIGHT_BREAK;
			u->chooser = me;
		} else if (down8) {
			/* 4.3(f) */
			u->choice = BL_CH_EIGHT_FOUL_BREAK;
			u->chooser = me ^ 1;
		} else if (u->foul) {
			/* 4.3(g), (h): accept the table, or ball in hand behind
			 * the line -- with the cue ball gone, only the latter */
			if (sim->b[0].state != BL_OFF) {
				u->choice = BL_CH_BREAK_FOUL;
				u->chooser = me ^ 1;
			} else {
				u->in_hand = u->in_kitchen = true;
			}
		} else {
			u->again = u->legal_pot = objects != 0;
		}
		return;
	}

	u->foul = common_foul(g, r, true);
	if (!u->foul && g->in_kitchen && kitchen_foul(r))
		u->foul = BL_FOUL_KITCHEN;
	if (!u->foul && no_rail(r))
		u->foul = BL_FOUL_NO_RAIL;

	/* 4.8: the rack is lost */
	if (off8) {
		u->lose = BL_LOSE_EIGHT_OFF;
		return;
	}
	if (down8) {
		bool on8 = legal_first(g, r->on_start, e8);
		int called = g->o.calls != BL_CALL_NONE;

		if (u->foul)
			u->lose = BL_LOSE_EIGHT_FOUL;
		else if (!on8)
			u->lose = BL_LOSE_EIGHT_EARLY;
		else if (called && (g->safety || g->call_ball != e8 || g->call_pocket != pocket_of(r, e8)))
			u->lose = BL_LOSE_EIGHT_POCKET;
		else
			u->win = true;
		return;
	}
	if (u->foul) {
		/* 4.9: ball in hand anywhere; what went down stays down */
		u->in_hand = true;
		return;
	}
	if (g->safety)
		return;                 /* 2.16: play passes; potted balls stay potted */

	{
		int grp = g->group[me], taken = BL_GRP_OPEN;

		if (g->o.calls == BL_CALL_ALL) {
			/* 4.4, 4.5: the called ball in the called pocket */
			int c = g->call_ball;

			if (c > 0 && c < g->n && legal_first(g, r->on_start, c) &&
			    g->id[c].kind != BL_K_EIGHT && pocket_of(r, c) == g->call_pocket && g->call_pocket >= 0) {
				u->again = u->legal_pot = true;
				taken = g->id[c].kind == BL_K_SOLID ? BL_GRP_SOLIDS : BL_GRP_STRIPES;
			}
		} else {
			/* no calls (house rule): any ball of the group; on an open
			 * table the first one down decides */
			for (i = 0; i < r->npot; i++) {
				int b = r->pot_ball[i], kind = g->id[b].kind;

				if (b == 0 || !(r->potted & (1u << b)))
					continue;
				if (grp == BL_GRP_OPEN && (kind == BL_K_SOLID || kind == BL_K_STRIPE)) {
					if (taken == BL_GRP_OPEN)
						taken = kind == BL_K_SOLID ? BL_GRP_SOLIDS : BL_GRP_STRIPES;
					u->again = u->legal_pot = true;
				} else if (grp != BL_GRP_OPEN && of_group(kind, grp)) {
					u->again = u->legal_pot = true;
				}
			}
		}
		if (grp == BL_GRP_OPEN && u->again)
			u->grp = taken;
	}
}

static void judge_9ball(const bl_game_t *g, const bl_report_t *r, bl_ruling_t *u)
{
	int me = g->turn, e9 = bl_game_ball(g, 9);
	uint32_t objects = r->potted & ~1u;
	bool down9 = e9 > 0 && (r->potted & (1u << e9)), off9 = e9 > 0 && (r->off & (1u << e9));

	if (g->breaking) {
		/* 5.3: the 1 first; a ball potted or four to a rail */
		u->foul = common_foul(g, r, true);
		if (!u->foul && !objects && popcount(r->railed) < 4)
			u->foul = BL_FOUL_BREAK;
		if (!u->foul && g->o.three_ball &&
		    popcount(objects) + popcount(r->crossed & ~r->potted & ~r->off) < 3) {
			/* regulation 16: an illegal break, not a foul */
			if (down9)
				u->spot |= 1u << e9;
			u->choice = BL_CH_THREE_BALL;
			u->chooser = me ^ 1;
			return;
		}
	} else if (g->push) {
		/* 5.4: 3.2 and 3.3 do not apply */
		u->foul = common_foul(g, r, false);
		if (u->foul == BL_FOUL_NO_HIT)
			u->foul = BL_FOUL_NONE;
		if (!u->foul) {
			if (down9)
				u->spot |= 1u << e9;    /* 5.6: potted on a push out */
			u->choice = BL_CH_PUSH_OUT;
			u->chooser = me ^ 1;
			return;
		}
	} else {
		u->foul = common_foul(g, r, true);
		if (!u->foul && no_rail(r))
			u->foul = BL_FOUL_NO_RAIL;
	}

	if (u->foul) {
		/* 5.6, 5.7: the 9 comes back; ball in hand anywhere */
		if (down9 || off9)
			u->spot |= 1u << e9;
		if (g->fouls[me] + 1 >= 3)
			u->lose = BL_LOSE_THREE_FOULS;  /* 3.13 */
		u->in_hand = true;
		return;
	}
	if (down9) {
		u->win = true;                  /* 5.5, on the break too */
		return;
	}
	u->again = u->legal_pot = objects != 0;
}

static void judge_practice(const bl_game_t *g, const bl_report_t *r, bl_ruling_t *u)
{
	(void)g;
	if (r->scratch) {
		u->foul = BL_FOUL_SCRATCH;
		u->in_hand = true;
	}
	u->again = true;
}

void bl_game_judge(const bl_game_t *g, const bl_report_t *r, const bl_sim_t *sim, bl_ruling_t *u)
{
	memset(u, 0, sizeof(*u));
	u->chooser = -1;
	if (g->game == BL_GAME_8BALL)
		judge_8ball(g, r, sim, u);
	else if (g->game == BL_GAME_9BALL)
		judge_9ball(g, r, u);
	else
		judge_practice(g, r, u);
}

/* -- the ruling applied -- */

static void end_rack(bl_game_t *g, int winner)
{
	g->over = true;
	g->winner = winner;
	g->score[winner]++;
	g->racks++;
	if (g->score[winner] >= g->o.race)
		g->match_over = true;
}

static const char *lose_text(int why)
{
	switch (why) {
	case BL_LOSE_EIGHT_FOUL: return "the 8 on a foul";
	case BL_LOSE_EIGHT_EARLY: return "the 8 too soon";
	case BL_LOSE_EIGHT_POCKET: return "the 8, not as called";
	case BL_LOSE_EIGHT_OFF: return "the 8 off the table";
	case BL_LOSE_THREE_FOULS: return "three fouls";
	default: return "";
	}
}

static void rack_msg(bl_game_t *g, const char *how)
{
	int w = g->winner;

	if (g->match_over && g->o.race > 1)
		snprintf(g->msg, sizeof(g->msg), "Player %d wins the match %d-%d%s%s", w + 1,
			g->score[w], g->score[w ^ 1], *how ? ": " : "", how);
	else if (g->match_over)
		snprintf(g->msg, sizeof(g->msg), "Player %d wins%s%s", w + 1, *how ? ": " : "", how);
	else
		snprintf(g->msg, sizeof(g->msg), "Player %d takes the rack%s%s", w + 1, *how ? ": " : "", how);
}

void bl_game_after(bl_game_t *g, bl_sim_t *sim, const bl_report_t *r)
{
	bl_ruling_t u;
	int me = g->turn, i;
	bool was_break = g->breaking;

	bl_game_judge(g, r, sim, &u);
	g->last = u;
	g->potted += popcount(r->potted & ~1u);
	g->shots++;

	/* the declarations were for this shot only */
	g->push = g->safety = false;
	g->call_ball = g->call_pocket = -1;
	g->breaking = false;
	g->in_hand = g->in_kitchen = false;

	for (i = 1; i < g->n; i++)
		if (u.spot & (1u << i))
			bl_game_spot(sim, i);

	if (g->game == BL_GAME_PRACTICE) {
		int left = 0;

		if (u.in_hand) {
			g->in_hand = true;
			strcpy(g->msg, "Scratch: ball in hand");
			return;
		}
		for (i = 1; i < g->n; i++)
			left += sim->b[i].state != BL_OFF;
		if (!left && g->table != BL_TABLE_CAROM) {
			g->over = true;
			strcpy(g->msg, "Table cleared -- N for a new rack");
		} else {
			strcpy(g->msg, "Practice");
		}
		return;
	}

	/* 9-ball: fouls in a row (3.13) */
	if (u.foul)
		g->fouls[me]++;
	else if (g->game == BL_GAME_9BALL)
		g->fouls[me] = 0;
	/* a push out is offered only on the shot right after the break */
	g->may_push = g->game == BL_GAME_9BALL && was_break && !u.foul && u.choice == BL_CH_NONE && !u.win;

	if (u.lose) {
		end_rack(g, me ^ 1);
		rack_msg(g, lose_text(u.lose));
		return;
	}
	if (u.win) {
		end_rack(g, me);
		rack_msg(g, "");
		return;
	}
	if (u.grp != BL_GRP_OPEN) {
		g->group[me] = u.grp;
		g->group[me ^ 1] = u.grp == BL_GRP_SOLIDS ? BL_GRP_STRIPES : BL_GRP_SOLIDS;
	}
	if (u.choice != BL_CH_NONE) {
		static const char *const ask[] = {
			"", "Illegal break", "The 8 on the break", "The 8 on a foul break",
			"Foul on the break", "Push out", "Fewer than three on the break",
		};
		int n = 0;

		g->choice = u.choice;
		g->chooser = u.chooser;
		g->turn = u.chooser;
		switch (u.choice) {
		case BL_CH_ILLEGAL_BREAK:
			g->opt[n++] = BL_OPT_ACCEPT;
			g->opt[n++] = BL_OPT_REBREAK_ME;
			g->opt[n++] = BL_OPT_REBREAK_YOU;
			break;
		case BL_CH_EIGHT_BREAK:
			g->opt[n++] = BL_OPT_SPOT8;
			g->opt[n++] = BL_OPT_REBREAK_ME;
			break;
		case BL_CH_EIGHT_FOUL_BREAK:
			g->opt[n++] = BL_OPT_SPOT8_KITCHEN;
			g->opt[n++] = BL_OPT_REBREAK_YOU;
			break;
		case BL_CH_BREAK_FOUL:
			g->opt[n++] = BL_OPT_ACCEPT;
			g->opt[n++] = BL_OPT_KITCHEN;
			break;
		case BL_CH_PUSH_OUT:
		case BL_CH_THREE_BALL:
			g->opt[n++] = BL_OPT_SHOOT;
			g->opt[n++] = BL_OPT_PASS;
			break;
		default:
			break;
		}
		g->nopts = n;
		if (u.foul)
			snprintf(g->msg, sizeof(g->msg), "%s (%s): player %d decides", ask[u.choice],
				bl_foul_name(u.foul), u.chooser + 1);
		else
			snprintf(g->msg, sizeof(g->msg), "%s: player %d decides", ask[u.choice], u.chooser + 1);
		return;
	}
	if (u.foul) {
		g->turn = me ^ 1;
		g->in_hand = true;
		g->in_kitchen = u.in_kitchen;
		if (g->game == BL_GAME_9BALL && g->fouls[me] == 2)
			snprintf(g->msg, sizeof(g->msg), "Foul (%s): P%d on two fouls; P%d in hand",
				bl_foul_name(u.foul), me + 1, g->turn + 1);
		else
			snprintf(g->msg, sizeof(g->msg), "Foul (%s): player %d, ball in hand",
				bl_foul_name(u.foul), g->turn + 1);
		return;
	}
	if (u.again) {
		if (u.grp != BL_GRP_OPEN)
			snprintf(g->msg, sizeof(g->msg), "Player %d: %s, and again", me + 1, bl_group_name(u.grp));
		else
			snprintf(g->msg, sizeof(g->msg), "Player %d again", me + 1);
	} else {
		g->turn = me ^ 1;
		if (g->game == BL_GAME_9BALL && g->fouls[g->turn] == 2)
			snprintf(g->msg, sizeof(g->msg), "Player %d to shoot -- on two fouls", g->turn + 1);
		else
			snprintf(g->msg, sizeof(g->msg), "Player %d to shoot", g->turn + 1);
	}
	if (g->may_push)
		snprintf(g->msg + strlen(g->msg), sizeof(g->msg) - strlen(g->msg), " (may push)");
}
