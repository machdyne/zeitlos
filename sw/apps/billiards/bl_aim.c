/*
 * Zeitlos billiards -- what the aim aids show. See bl_aim.h.
 */

#include "bl_aim.h"

static int32_t dot(int32_t ax, int32_t ay, int32_t ux, int32_t uy)
{
	return (int32_t)(((int64_t)ax * ux + (int64_t)ay * uy) >> 30);
}

bl_q16 bl_aim_to_cushion(const bl_table_t *t, bl_q16 px, bl_q16 py, int32_t ux, int32_t uy)
{
	bl_q16 R = t->k.r;
	int64_t best = (int64_t)1 << 40, d;

	/* the box the centre stays in: the noses, less a radius */
	if (ux > 0)
		d = ((int64_t)(t->w - R - px) << 30) / ux;
	else if (ux < 0)
		d = ((int64_t)(R - px) << 30) / ux;
	else
		d = best;
	if (d < best)
		best = d;
	if (uy > 0)
		d = ((int64_t)(t->h - R - py) << 30) / uy;
	else if (uy < 0)
		d = ((int64_t)(R - py) << 30) / uy;
	else
		d = best;
	if (d < best)
		best = d;
	return best < 0 ? 0 : (bl_q16)best;
}

void bl_aim_cast(const bl_sim_t *s, int cue, bl_angle aim, bl_aim_t *a)
{
	const bl_table_t *t = s->tab;
	const bl_ball_t *c = &s->b[cue];
	bl_q16 D = 2 * t->k.r, best;
	int32_t ux, uy, along, perp;
	int64_t back2;
	int i;

	bl_cossin(aim, &ux, &uy);
	a->hit = BL_AIM_CUSHION;
	a->ball = -1;
	a->tx = a->ty = 0;
	best = bl_aim_to_cushion(t, c->x, c->y, ux, uy);

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		int32_t dx = b->x - c->x, dy = b->y - c->y, k;

		if (i == cue || b->state == BL_OFF)
			continue;
		along = dot(dx, dy, ux, uy);
		if (along <= 0)
			continue;
		perp = (int32_t)(((int64_t)dy * ux - (int64_t)dx * uy) >> 30);
		if (perp >= D || perp <= -D)
			continue;
		back2 = (int64_t)D * D - (int64_t)perp * perp;
		k = along - (int32_t)bl_isqrt64((uint64_t)back2);
		if (k < 0)
			k = 0;          /* touching already */
		if (k < best) {
			best = k;
			a->hit = BL_AIM_BALL;
			a->ball = i;
		}
	}
	a->gx = c->x + bl_mulu(best, ux);
	a->gy = c->y + bl_mulu(best, uy);
	if (a->hit != BL_AIM_BALL)
		return;

	/* the object ball goes along the centres; a stunned cue ball along the tangent */
	{
		const bl_ball_t *o = &s->b[a->ball];
		int32_t un;

		a->ox = o->x;
		a->oy = o->y;
		bl_unit(o->x - a->gx, o->y - a->gy, &a->nx, &a->ny);
		a->oex = o->x + bl_mulu(bl_aim_to_cushion(t, o->x, o->y, a->nx, a->ny), a->nx);
		a->oey = o->y + bl_mulu(bl_aim_to_cushion(t, o->x, o->y, a->nx, a->ny), a->ny);
		un = dot(ux, uy, a->nx, a->ny);
		if (un < BL_UNIT - (BL_UNIT >> 12)) {
			int32_t vx = ux - bl_mulu(un, a->nx), vy = uy - bl_mulu(un, a->ny);

			bl_unit(vx, vy, &a->tx, &a->ty);
			best = bl_aim_to_cushion(t, a->gx, a->gy, a->tx, a->ty);
			a->tex = a->gx + bl_mulu(best, a->tx);
			a->tey = a->gy + bl_mulu(best, a->ty);
		}
	}
}

/* -- the power scale and the cue, shared by the session and the AI -- */

bl_q16 bl_power_speed(const bl_table_t *t, int power)
{
	int64_t lo = BL_MM(250), hi = t->k.max_speed;

	if (power < 0)
		power = 0;
	if (power > BL_POWER_MAX)
		power = BL_POWER_MAX;
	return (bl_q16)(lo + (hi - lo) * power / BL_POWER_MAX * power / BL_POWER_MAX);
}

int bl_speed_power(const bl_table_t *t, bl_q16 v)
{
	int64_t lo = BL_MM(250), hi = t->k.max_speed, f;

	if (v <= lo)
		return 0;
	if (v >= hi)
		return BL_POWER_MAX;
	/* power^2 = (v - lo) / (hi - lo) * MAX^2 */
	f = (v - lo) * BL_POWER_MAX * BL_POWER_MAX / (hi - lo);
	return (int)bl_isqrt64((uint64_t)f);
}

void bl_cue_for(const bl_table_t *t, bl_angle aim, int power, bl_q16 side, bl_q16 height,
	int elev, bl_cue_t *cue)
{
	int64_t v = bl_power_speed(t, power);

	/* the cue's speed for that ball speed, a centre-ball hit: v (1 + m/M) / 2 */
	cue->speed = (bl_q16)(v * (BL_ONE + t->k.ball_cue_mass) / (2 * BL_ONE));
	cue->aim = aim;
	cue->side = side;
	cue->height = height;
	cue->elev = (bl_angle)((int64_t)elev * 11930465);
}
