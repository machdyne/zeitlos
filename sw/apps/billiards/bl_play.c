/*
 * Zeitlos billiards -- a session at the table. See bl_play.h.
 */

#include <stdio.h>
#include <string.h>

#include "bl_play.h"

/* zkbd.h's codes, written out: this file includes no Zeitlos header */
#define K_UP     0x110000u
#define K_DOWN   0x110001u
#define K_LEFT   0x110002u
#define K_RIGHT  0x110003u
#define K_HOME   0x110004u
#define K_END    0x110005u
#define MOD_CTRL  0x11
#define MOD_SHIFT 0x22

/* the gamepad's buttons (zarcade.h's AR_BTN_*), written out for the same reason */
#define PB_LEFT   (1u << 0)
#define PB_RIGHT  (1u << 1)
#define PB_UP     (1u << 2)
#define PB_DOWN   (1u << 3)
#define PB_A      (1u << 4)
#define PB_B      (1u << 5)
#define PB_START  (1u << 6)
#define PB_X      (1u << 7)
#define PB_Y      (1u << 8)
#define PB_SELECT (1u << 9)

#define DEG       11930465      /* one degree in bl_angle units */

static void say(bl_play_t *p, const char *s)
{
	strncpy(p->say, s, sizeof(p->say) - 1);
	p->say[sizeof(p->say) - 1] = 0;
}

static void sound(bl_play_t *p, int type, int level, bl_q16 x)
{
	bl_sound_t *s;
	int32_t pan;

	if (p->nsnd >= BL_SOUNDS)
		return;
	s = &p->snd[p->nsnd++];
	s->type = (uint8_t)type;
	s->level = (uint8_t)(level < 0 ? 0 : level > 2 ? 2 : level);
	pan = (int32_t)(((int64_t)(x - p->tab.w / 2) * 254) / (p->tab.w ? p->tab.w : 1));
	s->pan = (int8_t)(pan < -127 ? -127 : pan > 127 ? 127 : pan);
}

/* what is shown: the table at rest */
static void show_live(bl_play_t *p)
{
	int i;

	p->doff = 0;
	for (i = 0; i < p->live.n; i++) {
		p->dx[i] = p->live.b[i].x;
		p->dy[i] = p->live.b[i].y;
		if (p->live.b[i].state == BL_OFF)
			p->doff |= 1u << i;
	}
}

/*
 * The call (8-ball, WPA 1.7) follows the aim: the ball the cue ball
 * will meet, and the pocket its line runs closest to -- unless the
 * player called another pocket for that ball (K, or a click on it).
 */
static void auto_call(bl_play_t *p)
{
	const bl_aim_t *a = &p->ac;
	int k, best = -1;
	int64_t bp = 0, ba = 1;

	if (a->hit != BL_AIM_BALL) {
		p->call_ball = -1;
		if (!p->call_manual)
			p->call_pocket = -1;
		return;
	}
	if (a->ball != p->call_ball)
		p->call_manual = false;
	p->call_ball = a->ball;
	if (p->call_manual)
		return;
	for (k = 0; k < p->tab.npockets; k++) {
		const bl_pocket_t *pk = &p->tab.pocket[k];
		int64_t dx = pk->mx - a->ox, dy = pk->my - a->oy;
		int64_t along = (dx * a->nx + dy * a->ny) >> 30;
		int64_t perp = (dx * a->ny - dy * a->nx) >> 30;

		if (along <= 0)
			continue;
		if (perp < 0)
			perp = -perp;
		/* the smallest angle off the line: perp / along */
		if (best < 0 || perp * ba < bp * along) {
			best = k;
			bp = perp;
			ba = along;
		}
	}
	p->call_pocket = best;
}

void bl_play_update_aim(bl_play_t *p)
{
	if (p->state == BL_ST_RUN || p->live.b[0].state == BL_OFF) {
		p->ac.hit = BL_AIM_NONE;
		return;
	}
	bl_aim_cast(&p->live, 0, p->aim, &p->ac);
	auto_call(p);
}

/* the aim at the nearest object ball, for a new rack or a new turn */
static void aim_somewhere(bl_play_t *p)
{
	const bl_ball_t *c = &p->live.b[0];
	int i, best = -1;
	int64_t bd = 0;

	for (i = 1; i < p->live.n; i++) {
		const bl_ball_t *b = &p->live.b[i];
		int64_t dx = b->x - c->x, dy = b->y - c->y, d = dx * dx + dy * dy;

		if (b->state == BL_OFF)
			continue;
		/* a ball the shooter may hit first, before any other */
		if (best >= 0 && bl_game_legal_ball(&p->g, &p->live, best) != bl_game_legal_ball(&p->g, &p->live, i)) {
			if (bl_game_legal_ball(&p->g, &p->live, i)) {
				best = i;
				bd = d;
			}
			continue;
		}
		if (best < 0 || d < bd) {
			best = i;
			bd = d;
		}
	}
	if (best >= 0)
		p->aim = bl_atan2(p->live.b[best].y - c->y, p->live.b[best].x - c->x);
}

void bl_play_new(bl_play_t *p, int game, int table, uint32_t seed)
{
	if (table < 0 || table >= BL_TABLE_COUNT)
		table = BL_TABLE_POOL9;
	/* 8-ball and 9-ball want a pool table */
	if (game != BL_GAME_PRACTICE && table != BL_TABLE_POOL9 && table != BL_TABLE_POOL8 && table != BL_TABLE_POOL7)
		table = BL_TABLE_POOL9;
	if (p->tab.kind != table || !p->tab.name)
		p->relayout = true;
	bl_table_build(&p->tab, table);
	p->seed = seed;
	bl_game_new(&p->g, &p->live, &p->tab, game, &p->opts, seed);
	p->call_ball = p->call_pocket = -1;
	p->call_manual = false;
	p->opt_sel = 0;
	p->ai_phase = BL_AIP_IDLE;
	p->g_before = p->g;
	p->before = p->live;
	p->have_last = false;
	p->replaying = false;
	p->ring_n = 0;
	p->stroke = 0;
	p->pull = 0;
	p->state = p->g.in_hand ? BL_ST_PLACE : BL_ST_AIM;
	p->side = p->height = 0;
	p->elev = 0;
	/* the break: hard; otherwise a medium pace */
	p->power = game != BL_GAME_PRACTICE ? 900 : 500;
	if (table == BL_TABLE_SNOOKER)
		p->power = 450;
	aim_somewhere(p);
	if (table != BL_TABLE_CAROM && table != BL_TABLE_SNOOKER) {
		/* straight at the head ball */
		p->aim = bl_atan2(p->live.b[1].y - p->live.b[0].y, p->live.b[1].x - p->live.b[0].x);
	}
	show_live(p);
	bl_play_update_aim(p);
	say(p, p->g.msg);
}

void bl_play_init(bl_play_t *p, uint32_t seed)
{
	memset(p, 0, sizeof(*p));
	bl_game_default_opts(&p->opts);
	/* you against the computer, at level 3 */
	p->ai_level = 3;
	p->who[1] = p->ai_level;
	p->ai_rng = seed | 1;
	p->aids = BL_AIDS_FULL;
	p->loupe = true;
	bl_play_new(p, BL_GAME_8BALL, BL_TABLE_POOL9, seed);
}

bl_q16 bl_play_speed(const bl_play_t *p, int power)
{
	return bl_power_speed(&p->tab, power);
}

/* -- the cue -- */

void bl_play_turn(bl_play_t *p, int32_t delta)
{
	if (p->state != BL_ST_AIM)
		return;
	p->aim += (bl_angle)delta;
	bl_play_update_aim(p);
}

void bl_play_aim_at(bl_play_t *p, bl_q16 x, bl_q16 y)
{
	const bl_ball_t *c = &p->live.b[0];

	if (p->state != BL_ST_AIM || (x == c->x && y == c->y))
		return;
	p->aim = bl_atan2(y - c->y, x - c->x);
	bl_play_update_aim(p);
}

void bl_play_set_power(bl_play_t *p, int power)
{
	p->power = power < 0 ? 0 : power > BL_POWER_MAX ? BL_POWER_MAX : power;
}

void bl_play_set_tip(bl_play_t *p, bl_q16 side, bl_q16 height)
{
	int64_t r2 = (int64_t)side * side + (int64_t)height * height;
	int64_t m2 = (int64_t)BL_TIP_MAX * BL_TIP_MAX;

	if (r2 > m2) {
		/* back onto the edge of where the tip may go */
		int32_t r = (int32_t)bl_isqrt64((uint64_t)r2);

		side = bl_muldiv(side, BL_TIP_MAX, r);
		height = bl_muldiv(height, BL_TIP_MAX, r);
	}
	p->side = side;
	p->height = height;
}

void bl_play_set_elev(bl_play_t *p, int deg)
{
	p->elev = deg < 0 ? 0 : deg > BL_ELEV_MAX ? BL_ELEV_MAX : deg;
}

/* -- the shot -- */

/* the physics on by a frame, into the ring */
static bool compute_frame(bl_play_t *p)
{
	bl_frame_t *f;
	int i, slot;

	if (!p->run.moving || p->ring_n >= BL_RING)
		return false;
	bl_advance(&p->run, BL_SEC / 60);
	if (!p->replaying)
		bl_report_sample(&p->rep, &p->run);
	slot = (p->ring_head + p->ring_n) % BL_RING;
	f = &p->ring[slot];
	f->off = 0;
	for (i = 0; i < p->run.n; i++) {
		f->x[i] = p->run.b[i].x;
		f->y[i] = p->run.b[i].y;
		if (p->run.b[i].state == BL_OFF)
			f->off |= 1u << i;
	}
	f->ev = (uint16_t)p->run.nev;
	p->ring_n++;
	return true;
}

static void start_run(bl_play_t *p, const bl_sim_t *from, const bl_cue_t *cue, bool replay)
{
	int k;

	p->run = *from;
	p->run.hook = NULL;
	p->replaying = replay;
	if (!replay) {
		/* the rules' report, from every event (a replay needs none) */
		bl_report_begin(&p->rep, &p->run);
		p->run.hook = bl_report_hook;
		p->run.hook_user = &p->rep;
	}
	bl_new_shot(&p->run);
	bl_strike(&p->run, 0, cue);
	p->after_state = p->state;
	p->state = BL_ST_RUN;
	p->ring_head = p->ring_n = 0;
	p->ev_shown = 0;
	p->frames = 0;
	p->stroke = BL_STROKE;
	p->ac.hit = BL_AIM_NONE;
	/* the first half second at once: the stroke is shown meanwhile */
	for (k = 0; k < BL_LEAD; k++)
		if (!compute_frame(p))
			break;
	if (replay) {
		/* from the table as it was */
		int i;

		p->doff = 0;
		for (i = 0; i < from->n; i++) {
			p->dx[i] = from->b[i].x;
			p->dy[i] = from->b[i].y;
			if (from->b[i].state == BL_OFF)
				p->doff |= 1u << i;
		}
	}
}

void bl_play_shoot(bl_play_t *p)
{
	bl_cue_t cue;

	if (p->state != BL_ST_AIM || p->live.b[0].state == BL_OFF || p->g.over || p->g.choice)
		return;
	/* the call goes with the shot */
	if (bl_game_needs_call(&p->g, &p->live) && !p->g.safety) {
		p->g.call_ball = p->call_ball;
		p->g.call_pocket = p->call_pocket;
	}
	if (p->ai_phase == BL_AIP_HOLD) {
		/* the computer calls what it meant: a combination's second ball, a bank's pocket */
		p->g.call_ball = p->ai.move.call_ball;
		p->g.call_pocket = p->ai.move.call_pocket;
	}
	bl_cue_for(&p->tab, p->aim, p->power, p->side, p->height, p->elev, &cue);
	p->before = p->live;
	p->g_before = p->g;
	p->last_cue = cue;
	p->have_last = true;
	start_run(p, &p->live, &cue, false);
}

void bl_play_replay(bl_play_t *p)
{
	if (!p->have_last || p->state == BL_ST_RUN)
		return;
	start_run(p, &p->before, &p->last_cue, true);
}

void bl_play_undo(bl_play_t *p)
{
	if (!p->have_last || p->state == BL_ST_RUN || p->g.game != BL_GAME_PRACTICE)
		return;
	p->live = p->before;
	p->g = p->g_before;
	p->have_last = false;
	p->state = p->g.in_hand ? BL_ST_PLACE : BL_ST_AIM;
	show_live(p);
	bl_play_update_aim(p);
	say(p, "Undone");
}

/* the shot has ended: the table at rest becomes the live one */
static void next_turn(bl_play_t *p);

static void finish(bl_play_t *p)
{
	char was[64];

	p->stroke = 0;
	p->ring_n = 0;
	p->pull = 0;
	if (p->replaying) {
		p->replaying = false;
		p->state = p->after_state;
		show_live(p);
		bl_play_update_aim(p);
		return;
	}
	p->live = p->run;
	p->live.hook = NULL;
	bl_report_end(&p->rep, &p->live);
	strcpy(was, p->g.msg);
	bl_game_after(&p->g, &p->live, &p->rep);
	next_turn(p);
	if (strcmp(was, p->g.msg) || p->g.over || p->g.in_hand || p->g.choice)
		say(p, p->g.msg);
}

/* the table as the rules left it: the cue ball in hand or at rest, the aim */
static void next_turn(bl_play_t *p)
{
	bl_q16 hx, hy;

	p->call_manual = false;
	p->opt_sel = 0;
	p->ai_phase = BL_AIP_IDLE;
	if (p->g.in_hand) {
		/* the cue ball back on the table, where the game puts it */
		bl_game_hand_spot(&p->g, &p->tab, &hx, &hy);
		if (p->live.b[0].state != BL_OFF && bl_game_may_place(&p->g, &p->live, p->live.b[0].x, p->live.b[0].y)) {
			hx = p->live.b[0].x;
			hy = p->live.b[0].y;
		}
		while (!bl_game_may_place(&p->g, &p->live, hx, hy) && hx > p->tab.k.r)
			hx -= BL_MM(5);
		bl_place(&p->live, 0, hx, hy);
		p->state = BL_ST_PLACE;
	} else {
		p->state = BL_ST_AIM;
	}
	bl_new_shot(&p->live);
	if (p->g.in_hand || p->g.breaking)
		aim_somewhere(p);
	show_live(p);
	bl_play_update_aim(p);
}

void bl_play_skip(bl_play_t *p)
{
	if (p->state != BL_ST_RUN)
		return;
	bl_run(&p->run, 100 * BL_SEC);
	p->ev_shown = p->run.nev;
	finish(p);
}

/* the sounds of the events shown in this frame */
static void sounds_to(bl_play_t *p, int upto)
{
	for (; p->ev_shown < upto && p->ev_shown < p->run.nev; p->ev_shown++) {
		const bl_event_t *e = &p->run.ev[p->ev_shown];
		bl_q16 x = p->run.b[e->a].x, sp = e->speed;
		int lvl = sp > BL_MM(2500) ? 2 : sp > BL_MM(600) ? 1 : 0;

		switch (e->type) {
		case BL_EV_STRIKE:
			sound(p, BL_SND_STRIKE, lvl, x);
			break;
		case BL_EV_MISCUE:
			sound(p, BL_SND_MISCUE, 1, x);
			break;
		case BL_EV_BALL:
			if (sp > BL_MM(20))
				sound(p, BL_SND_BALL, lvl, x);
			break;
		case BL_EV_CUSHION:
			if (sp > BL_MM(60))
				sound(p, BL_SND_CUSHION, lvl, x);
			break;
		case BL_EV_POCKET:
			sound(p, BL_SND_POCKET, 1, x);
			break;
		default:
			break;
		}
	}
}

/* -- the computer -- */

#define AIM_FRAMES   24         /* the cue swinging round to its line */
#define HOLD_FRAMES  18         /* and still on it, before the stroke */
#define CHOOSE_FRAMES 45        /* a choice shown, then taken */
#define NEXT_FRAMES 150         /* computer v computer: a rack's end shown */

static int actor(const bl_play_t *p)
{
	return p->g.choice ? p->g.chooser : p->g.turn;
}

bool bl_play_ai_turn(const bl_play_t *p)
{
	if (p->g.game == BL_GAME_PRACTICE || p->state == BL_ST_RUN)
		return false;
	if (p->g.over)
		return p->who[0] && p->who[1];         /* the demo racks on by itself */
	return p->who[actor(p)] > 0;
}

/* the computer's answer: shown before it is carried out */
static void ai_act(bl_play_t *p)
{
	const bl_ai_move_t *m = &p->ai.move;

	p->ai_frames = 0;
	if (m->kind == BL_AI_CHOOSE) {
		p->opt_sel = m->option;
		p->ai_phase = BL_AIP_CHOOSE;
		return;
	}
	if (m->place && p->state == BL_ST_PLACE) {
		bl_play_hand_to(p, m->px, m->py);
		bl_play_hand_place(p);
		if (p->state == BL_ST_PLACE) {
			/* where it may go, though the pointer's way of getting there
			 * found it blocked: straight there */
			bl_place(&p->live, 0, m->px, m->py);
			show_live(p);
			p->state = BL_ST_AIM;
		}
	}
	p->ai_from = p->aim;
	p->power = m->power;
	p->side = m->side;
	p->height = m->height;
	p->elev = m->elev;
	p->g.push = m->push;
	p->g.safety = m->safety;
	p->ai_phase = BL_AIP_AIM;
}

static void ai_shoot(bl_play_t *p)
{
	bl_ai_move_t m = p->ai.move;

	bl_ai_noise(p->who[actor(p)], &p->ai_rng, &m);
	p->aim = m.aim;
	p->power = m.power;
	p->side = m.side;
	p->height = m.height;
	bl_play_shoot(p);
	p->ai_phase = BL_AIP_IDLE;
}

bool bl_play_think(bl_play_t *p)
{
	if (!bl_play_ai_turn(p) || p->g.over)
		return false;
	if (p->ai_phase == BL_AIP_IDLE) {
		bl_ai_start(&p->ai, &p->g, &p->live, p->who[actor(p)], p->ai_rng++);
		p->ai_phase = BL_AIP_THINK;
		p->ai_frames = 0;
	}
	if (p->ai_phase != BL_AIP_THINK)
		return false;
	if (!bl_ai_step(&p->ai, BL_AI_STEPS))
		return true;
	ai_act(p);
	return false;
}

/* the computer's turn, a frame on: patience, the swing, the hold, the stroke */
static void ai_frame(bl_play_t *p)
{
	if (p->g.over) {
		if (bl_play_ai_turn(p)) {
			if (p->ai_phase != BL_AIP_NEXT) {
				p->ai_phase = BL_AIP_NEXT;
				p->ai_frames = 0;
			} else if (++p->ai_frames >= NEXT_FRAMES) {
				p->ai_phase = BL_AIP_IDLE;
				bl_play_next_rack(p);
			}
		}
		return;
	}
	if (!bl_play_ai_turn(p)) {
		p->ai_phase = BL_AIP_IDLE;
		return;
	}
	switch (p->ai_phase) {
	case BL_AIP_THINK:
		if (++p->ai_frames == BL_AI_PATIENCE)
			bl_ai_hurry(&p->ai);
		break;
	case BL_AIP_AIM: {
		int32_t d = (int32_t)(p->ai.move.aim - p->ai_from);
		int n = ++p->ai_frames;

		/* eased in and out */
		if (n >= AIM_FRAMES) {
			p->aim = p->ai.move.aim;
			p->ai_phase = BL_AIP_HOLD;
			p->ai_frames = 0;
		} else {
			int64_t f = (int64_t)n * n * (3 * AIM_FRAMES - 2 * n);   /* smoothstep x AIM_FRAMES^3 */

			p->aim = p->ai_from + (bl_angle)(int32_t)(d * f / ((int64_t)AIM_FRAMES * AIM_FRAMES * AIM_FRAMES));
		}
		bl_play_update_aim(p);
		break;
	}
	case BL_AIP_HOLD:
		if (++p->ai_frames >= HOLD_FRAMES)
			ai_shoot(p);
		break;
	case BL_AIP_CHOOSE:
		if (++p->ai_frames >= CHOOSE_FRAMES) {
			p->ai_phase = BL_AIP_IDLE;
			bl_play_choose(p, p->ai.move.option);
		}
		break;
	default:
		break;
	}
}

/* Space on the computer's turn: on with it */
static void ai_hurry(bl_play_t *p)
{
	switch (p->ai_phase) {
	case BL_AIP_THINK:
		bl_ai_hurry(&p->ai);
		break;
	case BL_AIP_AIM:
		p->ai_frames = AIM_FRAMES - 1;
		break;
	case BL_AIP_HOLD:
		p->ai_frames = HOLD_FRAMES - 1;
		break;
	case BL_AIP_CHOOSE:
		p->ai_frames = CHOOSE_FRAMES - 1;
		break;
	case BL_AIP_NEXT:
		p->ai_frames = NEXT_FRAMES - 1;
		break;
	default:
		break;
	}
}

void bl_play_cycle_players(bl_play_t *p)
{
	int l = p->ai_level;

	/* you v computer -> two players -> computer v computer -> computer v you */
	if (!p->who[0] && p->who[1]) {
		p->who[1] = 0;
		say(p, "Two players");
	} else if (!p->who[0] && !p->who[1]) {
		p->who[0] = p->who[1] = l;
		say(p, "Computer v computer");
	} else if (p->who[0] && p->who[1]) {
		p->who[1] = 0;
		say(p, "Computer v you");
	} else {
		p->who[0] = 0;
		p->who[1] = l;
		say(p, "You v computer");
	}
	strcpy(p->g.msg, p->say);
	p->ai_phase = BL_AIP_IDLE;
}

void bl_play_cycle_level(bl_play_t *p)
{
	char s[32];

	p->ai_level = p->ai_level % BL_AI_LEVELS + 1;
	if (p->who[0])
		p->who[0] = p->ai_level;
	if (p->who[1])
		p->who[1] = p->ai_level;
	snprintf(s, sizeof(s), "Computer: level %d", p->ai_level);
	say(p, s);
	strcpy(p->g.msg, s);
	p->ai_phase = BL_AIP_IDLE;
}

bool bl_play_frame(bl_play_t *p)
{
	bl_frame_t *f;
	int i;

	p->nsnd = 0;
	if (p->state != BL_ST_RUN) {
		ai_frame(p);
		return false;
	}
	if (p->stroke > 0) {
		/* the cue goes through; the strike is heard as it arrives */
		if (--p->stroke == 0)
			sounds_to(p, 1);
		return true;
	}
	if (p->ring_n == 0 && !compute_frame(p)) {
		sounds_to(p, p->run.nev);
		finish(p);
		return false;
	}
	f = &p->ring[p->ring_head];
	for (i = 0; i < p->run.n; i++) {
		p->dx[i] = f->x[i];
		p->dy[i] = f->y[i];
	}
	p->doff = f->off;
	sounds_to(p, f->ev);
	p->ring_head = (p->ring_head + 1) % BL_RING;
	p->ring_n--;
	p->frames++;
	for (i = 0; i < BL_REFILL; i++)
		if (!compute_frame(p))
			break;
	return true;
}

/* -- ball in hand -- */

void bl_play_hand_to(bl_play_t *p, bl_q16 x, bl_q16 y)
{
	bl_q16 R = p->tab.k.r;

	if (p->state != BL_ST_PLACE)
		return;
	if (x < R) x = R;
	if (y < R) y = R;
	if (x > p->tab.w - R) x = p->tab.w - R;
	if (y > p->tab.h - R) y = p->tab.h - R;
	if (p->g.in_kitchen && p->g.table != BL_TABLE_SNOOKER && x > p->tab.head_x)
		x = p->tab.head_x;
	/* the ball follows where it may go; where it may not, it stays */
	if (!bl_free_spot(&p->live, x, y, 0))
		return;
	if (p->g.table == BL_TABLE_SNOOKER && !bl_game_may_place(&p->g, &p->live, x, y))
		return;
	bl_place(&p->live, 0, x, y);
	p->dx[0] = x;
	p->dy[0] = y;
	p->doff &= ~1u;
}

void bl_play_hand_place(bl_play_t *p)
{
	if (p->state != BL_ST_PLACE)
		return;
	if (!bl_game_may_place(&p->g, &p->live, p->live.b[0].x, p->live.b[0].y))
		return;
	p->state = BL_ST_AIM;
	bl_play_update_aim(p);
}

/* -- the rest of the keys -- */

void bl_play_cycle_table(bl_play_t *p)
{
	int t = (p->tab.kind + 1) % BL_TABLE_COUNT;

	/* 8-ball and 9-ball on the pool tables only; past them, practice on the others */
	if (p->g.game != BL_GAME_PRACTICE && t == BL_TABLE_SNOOKER)
		t = BL_TABLE_POOL9;
	bl_play_new(p, p->g.game, t, p->seed + 1);
}

void bl_play_cycle_game(bl_play_t *p)
{
	int g = (p->g.game + 1) % BL_GAME_COUNT;

	bl_play_new(p, g, p->tab.kind, p->seed + 1);
}

void bl_play_call_pocket(bl_play_t *p, int k)
{
	if (p->state != BL_ST_AIM || p->g.game != BL_GAME_8BALL || p->g.breaking || p->g.over || p->g.choice)
		return;
	if (k < 0) {
		/* the next pocket; after the last, a safety; then the aim's own again */
		if (p->g.safety) {
			p->g.safety = false;
			p->call_manual = false;
			bl_play_update_aim(p);
			say(p, "Call: as aimed");
			return;
		}
		if (!p->call_manual) {
			k = 0;
		} else if (p->call_pocket + 1 >= p->tab.npockets) {
			p->g.safety = true;
			say(p, "Safety");
			return;
		} else {
			k = p->call_pocket + 1;
		}
	}
	if (k >= p->tab.npockets || p->call_ball < 0)
		return;
	p->call_pocket = k;
	p->call_manual = true;
	p->g.safety = false;
}

void bl_play_declare(bl_play_t *p)
{
	bl_game_t *g = &p->g;

	if (p->state == BL_ST_RUN || g->over || g->choice || g->breaking)
		return;
	if (g->game == BL_GAME_9BALL && g->may_push) {
		g->push = !g->push;
		say(p, g->push ? "Push out" : "No push out");
	} else if (g->game == BL_GAME_8BALL) {
		g->safety = !g->safety;
		say(p, g->safety ? "Safety" : "No safety");
	}
}

void bl_play_choose(bl_play_t *p, int k)
{
	if (p->state == BL_ST_RUN || !p->g.choice || k < 0 || k >= p->g.nopts)
		return;
	if (p->g.opt[k] == BL_OPT_REBREAK_ME || p->g.opt[k] == BL_OPT_REBREAK_YOU)
		p->power = 900;
	bl_game_choose(&p->g, &p->live, k);
	p->ai_phase = BL_AIP_IDLE;
	next_turn(p);
	if (p->g.breaking)
		p->aim = bl_atan2(p->live.b[1].y - p->live.b[0].y, p->live.b[1].x - p->live.b[0].x);
	bl_play_update_aim(p);
	say(p, p->g.msg);
}

void bl_play_next_rack(bl_play_t *p)
{
	if (!p->g.over || p->state == BL_ST_RUN)
		return;
	if (p->g.match_over || p->g.game == BL_GAME_PRACTICE) {
		bl_play_new(p, p->g.game, p->tab.kind, p->seed + 1);
		return;
	}
	bl_game_next_rack(&p->g, &p->live);
	p->have_last = false;
	p->ai_phase = BL_AIP_IDLE;
	p->power = 900;
	next_turn(p);
	p->aim = bl_atan2(p->live.b[1].y - p->live.b[0].y, p->live.b[1].x - p->live.b[0].x);
	bl_play_update_aim(p);
	say(p, p->g.msg);
}

void bl_play_cycle_option(bl_play_t *p, int which)
{
	static const int races[] = { 1, 3, 5, 7, 9, 11 };
	char s[64];
	int i;

	switch (which) {
	case 'm':
		for (i = 0; i < 6 && races[i] <= p->opts.race; i++)
			;
		p->opts.race = races[i % 6];
		break;
	case 'b':
		p->opts.break_rule = (p->opts.break_rule + 1) % BL_BREAK_COUNT;
		break;
	case 'o':
		if (p->g.game == BL_GAME_9BALL)
			p->opts.three_ball = !p->opts.three_ball;
		else
			p->opts.calls = (p->opts.calls + 1) % BL_CALL_COUNT;
		break;
	default:
		return;
	}
	bl_play_new(p, p->g.game, p->tab.kind, p->seed + 1);
	if (which == 'm')
		snprintf(s, sizeof(s), p->opts.race > 1 ? "New match: race to %d" : "New match: one rack", p->opts.race);
	else if (which == 'b')
		snprintf(s, sizeof(s), "New match: %s breaks",
			p->opts.break_rule == BL_BREAK_WINNER ? "the winner" : "each in turn");
	else if (p->g.game == BL_GAME_9BALL)
		snprintf(s, sizeof(s), "New match: three-ball break %s", p->opts.three_ball ? "on" : "off");
	else
		snprintf(s, sizeof(s), "New match: %s", bl_calls_name(p->opts.calls));
	strcpy(p->g.msg, s);
	say(p, s);
}

/* a choice the rules give: Left/Right (Up/Down) pick, Enter takes, 1-3 directly */
static bool choice_key(bl_play_t *p, uint32_t sym)
{
	int n = p->g.nopts;

	switch (sym) {
	case K_LEFT: case K_UP:
		p->opt_sel = (p->opt_sel + n - 1) % n;
		return true;
	case K_RIGHT: case K_DOWN: case '\t':
		p->opt_sel = (p->opt_sel + 1) % n;
		return true;
	case ' ': case '\r': case '\n':
		bl_play_choose(p, p->opt_sel);
		return true;
	case '1': case '2': case '3':
		bl_play_choose(p, (int)(sym - '1'));
		return true;
	default:
		return false;
	}
}

void bl_play_key(bl_play_t *p, uint32_t sym, int mods)
{
	bool shift = (mods & MOD_SHIFT) != 0, ctrl = (mods & MOD_CTRL) != 0;
	int32_t step = ctrl ? DEG / 100 : shift ? DEG / 10 : DEG;
	bl_q16 tip = shift ? BL_ONE / 100 : BL_ONE / 20;
	bl_q16 move = shift ? BL_MM(20) : BL_MM(2);

	if (sym >= 'A' && sym <= 'Z')
		sym += 'a' - 'A';

	if (bl_play_ai_turn(p)) {
		/* the computer's turn: Space hurries it; the settings stay yours */
		switch (sym) {
		case ' ': case '\r': case '\n':
			ai_hurry(p);
			return;
		case 'n': case 'g': case 't': case 'm': case 'b': case 'o': case 'i': case 'l':
		case 'v': case '\t': case 'z':
			break;
		default:
			return;
		}
	}
	if (p->state == BL_ST_RUN) {
		if (sym == ' ' || sym == '\r' || sym == '\n')
			bl_play_skip(p);
		return;
	}
	if (p->g.choice && choice_key(p, sym))
		return;
	if (p->g.over && (sym == ' ' || sym == '\r' || sym == '\n')) {
		bl_play_next_rack(p);
		return;
	}
	if (p->state == BL_ST_PLACE) {
		bl_q16 x = p->live.b[0].x, y = p->live.b[0].y;

		switch (sym) {
		case K_LEFT: bl_play_hand_to(p, x - move, y); return;
		case K_RIGHT: bl_play_hand_to(p, x + move, y); return;
		case K_UP: bl_play_hand_to(p, x, y + move); return;
		case K_DOWN: bl_play_hand_to(p, x, y - move); return;
		case ' ': case '\r': case '\n': bl_play_hand_place(p); return;
		default: break;
		}
	}

	switch (sym) {
	case K_LEFT: bl_play_turn(p, step); break;          /* counter-clockwise */
	case K_RIGHT: bl_play_turn(p, -step); break;
	case K_UP: bl_play_set_power(p, p->power + (shift ? 10 : 50)); break;
	case K_DOWN: bl_play_set_power(p, p->power - (shift ? 10 : 50)); break;
	case K_HOME: bl_play_set_power(p, BL_POWER_MAX); break;
	case K_END: bl_play_set_power(p, 0); break;
	case ' ': case '\r': case '\n': bl_play_shoot(p); break;
	case 'w': bl_play_set_tip(p, p->side, p->height + tip); break;
	case 's': bl_play_set_tip(p, p->side, p->height - tip); break;
	case 'a': bl_play_set_tip(p, p->side - tip, p->height); break;
	case 'd': bl_play_set_tip(p, p->side + tip, p->height); break;
	case 'x': bl_play_set_tip(p, 0, 0); break;
	case 'q': bl_play_set_elev(p, p->elev - 5); break;
	case 'e': bl_play_set_elev(p, p->elev + 5); break;
	case '\t': case 'z':
		if (p->desk)
			p->loupe_desk = !p->loupe_desk;
		else
			p->loupe = !p->loupe;
		break;
	case 'v': p->aids = (p->aids + 1) % BL_AIDS_COUNT; break;
	case 'r': bl_play_replay(p); break;
	case 'u': case 8: case 0x7f: bl_play_undo(p); break;
	case 'n': bl_play_new(p, p->g.game, p->tab.kind, p->seed + 1); break;
	case 't': bl_play_cycle_table(p); break;
	case 'g': bl_play_cycle_game(p); break;
	case 'k': bl_play_call_pocket(p, -1); break;
	case 'p': bl_play_declare(p); break;
	case 'm': case 'b': case 'o': bl_play_cycle_option(p, (int)sym); break;
	case 'i': bl_play_cycle_players(p); break;
	case 'l': bl_play_cycle_level(p); break;
	default:
		break;
	}
}

void bl_play_pad(bl_play_t *p, uint32_t held, uint32_t pressed)
{
	int32_t rate;

	if (pressed & PB_START)
		bl_play_new(p, p->g.game, p->tab.kind, p->seed + 1);
	if (pressed & PB_SELECT)
		bl_play_replay(p);
	if (pressed & PB_Y)
		p->loupe = !p->loupe;   /* the pad is the screen face's */
	if (p->state == BL_ST_RUN) {
		if (pressed & PB_A)
			bl_play_skip(p);
		return;
	}
	if (bl_play_ai_turn(p)) {
		if (pressed & PB_A)
			ai_hurry(p);
		return;
	}
	if (p->g.choice) {
		if (pressed & (PB_LEFT | PB_UP))
			choice_key(p, K_LEFT);
		if (pressed & (PB_RIGHT | PB_DOWN))
			choice_key(p, K_RIGHT);
		if (pressed & PB_A)
			bl_play_choose(p, p->opt_sel);
		return;
	}
	if (p->g.over) {
		if (pressed & PB_A)
			bl_play_next_rack(p);
		return;
	}
	/* X tapped on its own: the call (8-ball), a push out (9-ball) */
	if ((pressed & PB_X) && !(held & (PB_LEFT | PB_RIGHT | PB_UP | PB_DOWN))) {
		if (p->g.game == BL_GAME_9BALL)
			bl_play_declare(p);
		else
			bl_play_call_pocket(p, -1);
	}
	if (p->state == BL_ST_PLACE) {
		bl_q16 x = p->live.b[0].x, y = p->live.b[0].y, m = BL_MM(4);

		if (held & PB_LEFT) x -= m;
		if (held & PB_RIGHT) x += m;
		if (held & PB_UP) y += m;
		if (held & PB_DOWN) y -= m;
		if (held & (PB_LEFT | PB_RIGHT | PB_UP | PB_DOWN))
			bl_play_hand_to(p, x, y);
		if (pressed & PB_A)
			bl_play_hand_place(p);
		return;
	}
	/* B held: the d-pad moves the tip on the ball */
	if (held & PB_B) {
		bl_q16 s = p->side, h = p->height, d = BL_ONE / 50;

		if (held & PB_LEFT) s -= d;
		if (held & PB_RIGHT) s += d;
		if (held & PB_UP) h += d;
		if (held & PB_DOWN) h -= d;
		bl_play_set_tip(p, s, h);
		return;
	}
	/* the aim: slow at first, faster the longer it is held; X held: very fine */
	if (held & (PB_LEFT | PB_RIGHT)) {
		p->pad_held++;
		rate = held & PB_X ? DEG / 100 : p->pad_held < 20 ? DEG / 20 : p->pad_held < 60 ? DEG / 4 : DEG;
		bl_play_turn(p, held & PB_LEFT ? rate : -rate);
	} else {
		p->pad_held = 0;
	}
	if (held & PB_UP)
		bl_play_set_power(p, p->power + 10);
	if (held & PB_DOWN)
		bl_play_set_power(p, p->power - 10);
	if (pressed & PB_A)
		bl_play_shoot(p);
}

const char *bl_play_help(void)
{
	return
		"Aim, set the power and the spin, and shoot.\n"
		"\n"
		"Left/Right\taim (Shift: fine, Ctrl: finer)\n"
		"Up/Down\tpower (Home: full, End: least)\n"
		"Space, Enter\tshoot; during a shot: to its end\n"
		"W A S D\twhere the tip meets the ball (X: centre)\n"
		"Q E\tthe cue lower, higher (swerve, masse)\n"
		"K\t8-ball: call another pocket; then safety\n"
		"P\tpush out (9-ball), safety (8-ball)\n"
		"1 2 3\tanswer a choice the rules give\n"
		"Tab, Z\tthe loupe on or off\n"
		"V\taim aids: full, normal, pro\n"
		"R\treplay the last shot\n"
		"U, Backspace\tundo (practice)\n"
		"N\tnew match\n"
		"G\tgame: 8-ball, 9-ball, practice\n"
		"T\ttable: 9, 8, 7 ft, snooker, carom\n"
		"M\tmatch: one rack, race to 3, 5 .. 11\n"
		"B\tbreaks: in turn, or the winner\n"
		"O\t8-ball: call shots, the 8 only, none; 9-ball: three-ball break\n"
		"I\tplayers: you v computer, two, computer v computer, computer v you\n"
		"L\tthe computer's level, 1 to 8\n"
		"F10\tcolour: the table in colour, and back\n"
		"F11\tfull screen\n"
		"\n"
		"Mouse: point to aim; press, draw back and let go to shoot; "
		"the wheel turns the aim finely; click the ball in the panel to "
		"set the spin; click a pocket to call it; the right button holds "
		"the loupe where you point; click a choice to take it.\n"
		"\n"
		"Ball in hand: move the cue ball with the mouse or the arrows, "
		"click or Enter to put it down.\n"
		"\n"
		"8-ball and 9-ball are played by the WPA rules: the called pocket "
		"is ringed on the table (it follows the aim); fouls give ball in "
		"hand; the panel asks when the rules give a choice.\n"
		"\n"
		"The computer thinks, swings its cue round and shoots; Space (A) "
		"hurries it.\n"
		"\n"
		"Gamepad: Left/Right aim (X held: fine), Up/Down power, A shoots, "
		"B held with the d-pad sets the spin, X tapped calls the next "
		"pocket (8-ball) or a push out (9-ball), Y the loupe, Start a "
		"new match, Select a replay.";
}
