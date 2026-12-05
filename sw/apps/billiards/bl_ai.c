/*
 * Zeitlos billiards -- the computer player. See bl_ai.h.
 */

#include <string.h>

#include "bl_ai.h"

#define DEG     11930465        /* a degree in bl_angle units */
#define Q30     (1 << 30)

/* what each level does: how much it looks at, and how well it plays */
static const struct level {
	int8_t pots;            /* pot (bank, combination) lines played */
	int8_t variants;        /* speeds and spins played for each */
	int8_t safes;           /* safeties played */
	int8_t banks;           /* one-rail banks looked for */
	int8_t combos;          /* combinations: 0 none, 1 on the 9 (9-ball), 2 all */
	int8_t position;        /* the next shot counts */
	int8_t robust, runs;    /* the best few played again with its own error, how often */
	int8_t places;          /* ball in hand: places tried */
	int16_t aim_md;         /* aim error, one sigma, thousandths of a degree */
	int8_t speed_pct;       /* speed error, one sigma, % */
	int8_t tip_pm;          /* tip error, one sigma, thousandths of R */
	int16_t make;           /* how much of the geometry's ease it makes, per mille */
} LV[BL_AI_LEVELS + 1] = {
	{ 0 },
	{ 1, 1, 0, 0, 0, 0, 0, 0, 1, 1500, 18, 80, 500 },
	{ 2, 1, 0, 0, 0, 0, 0, 0, 1,  900, 14, 60, 560 },
	{ 2, 2, 2, 0, 1, 0, 0, 0, 1,  550, 11, 45, 620 },
	{ 3, 3, 2, 0, 1, 1, 0, 0, 2,  350,  8, 35, 690 },
	{ 3, 4, 3, 1, 1, 1, 2, 2, 2,  220,  6, 25, 760 },
	{ 4, 5, 3, 1, 2, 1, 2, 2, 3,  140,  4, 18, 830 },
	{ 4, 6, 4, 1, 2, 1, 3, 2, 3,   80,  3, 12, 900 },
	{ 5, 6, 4, 1, 2, 1, 3, 3, 4,   40,  2,  8, 960 },
};

/* the speeds and spins a line is played with: speed x 1/16, tip height x 1/1000 R */
static const struct { uint8_t f16; int16_t h; } VAR[9] = {
	{ 16, 0 }, { 26, 0 }, { 16, -350 }, { 16, 300 }, { 26, -350 }, { 11, 0 }, { 26, 300 }, { 38, 0 }, { 38, -350 },
};

enum { PH_GEN, PH_SIM, PH_ROBUST, PH_PUSH_GEN, PH_PUSH, PH_DONE };

#define V_WIN    200000
#define V_AGAIN   60000
#define V_FOUL    30000
#define V_FAIL   (-18000)       /* a pot missed: what the other player is usually left */

/* -- small geometry -- */

static uint32_t rnd(uint32_t *s)
{
	return bl_rand(s);
}

/* about N(0, 1), x 1024 */
static int32_t gauss(uint32_t *s)
{
	int32_t sum = 0;
	int k;

	for (k = 0; k < 4; k++)
		sum += (int32_t)(rnd(s) & 1023);
	return (sum - 2048) * 1773 / 1024;
}

static int64_t dot30(int32_t ax, int32_t ay, int32_t bx, int32_t by)
{
	return ((int64_t)ax * bx + (int64_t)ay * by) >> 30;
}

/* is the segment a-b at least `clear` from every ball on the table not in `except`? */
static bool seg_clear(const bl_sim_t *s, bl_q16 ax, bl_q16 ay, bl_q16 bx, bl_q16 by, bl_q16 clear, uint32_t except)
{
	int64_t dx = (bx - ax) >> 8, dy = (by - ay) >> 8, dd = dx * dx + dy * dy, c = clear >> 8;
	int i;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		int64_t px, py, t, qx, qy;

		if (b->state == BL_OFF || (except & (1u << i)))
			continue;
		px = (b->x - ax) >> 8;
		py = (b->y - ay) >> 8;
		t = dd ? px * dx + py * dy : 0;
		if (t <= 0) {
			qx = px;
			qy = py;
		} else if (t >= dd) {
			qx = px - dx;
			qy = py - dy;
		} else {
			qx = px - dx * t / dd;
			qy = py - dy * t / dd;
		}
		if (qx * qx + qy * qy < c * c)
			return false;
	}
	return true;
}

static bool on_cloth(const bl_table_t *t, bl_q16 x, bl_q16 y)
{
	bl_q16 r = t->k.r - BL_ONE / 2;

	return x >= r && y >= r && x <= t->w - r && y <= t->h - r;
}

/*
 * The chance (per mille) that an aim error of one sigma `sigma` stays
 * within `tol` (both thousandths of a degree): erf(x / sqrt 2), x = tol /
 * sigma, from a table in steps of a quarter.
 */
static int32_t within(int32_t tol, int32_t sigma)
{
	static const int16_t erf_q[17] = {
		0, 197, 383, 547, 683, 789, 866, 920, 954, 975, 988, 994, 997, 999, 1000, 1000, 1000,
	};
	int64_t x4;
	int k, f;

	if (tol <= 0)
		return 0;
	if (sigma <= 0)
		return 1000;
	x4 = (int64_t)tol * 4 * 256 / sigma;     /* x in quarters, x 256 */
	k = (int)(x4 >> 8);
	if (k >= 16)
		return 1000;
	f = (int)(x4 & 255);
	return erf_q[k] + (erf_q[k + 1] - erf_q[k]) * f / 256;
}

#define SIGMA_REF 200           /* the ease: the chance at a fifth of a degree's error */

/* the chance (per mille) the level makes a pot whose aim may be `tol` off */
static int32_t make_pm(int level, int32_t tol)
{
	int32_t p = within(tol, LV[level].aim_md);

	return p > 985 ? 985 : p;
}

/*
 * How easy it is to pot ball o (at ox, oy) along the line from it to
 * (tx, ty) -- a pocket, or a pocket's image in a rail -- with the cue
 * ball at (cx, cy); 0 for not at all. `len` is the object ball's whole
 * way (longer than the straight line for a bank). Gives the aim, and the
 * ball speed needed (Q16 mm/s).
 */
static int32_t line_ease(const bl_sim_t *s, int o, bl_q16 ox, bl_q16 oy, bl_q16 tx, bl_q16 ty, bl_q16 len,
	bl_q16 cx, bl_q16 cy, uint32_t except, bl_angle *aim, bl_q16 *speed, int32_t margin_mm, int32_t *tol)
{
	const bl_table_t *t = s->tab;
	bl_q16 R = t->k.r, gx, gy, d1;
	int32_t ux, uy, vx, vy;
	int64_t cosc, c_pm, e, a, v2;

	*tol = 0;
	*speed = 0;
	if (!bl_unit(tx - ox, ty - oy, &ux, &uy))
		return 0;
	gx = ox - bl_mulu(2 * R, ux);
	gy = oy - bl_mulu(2 * R, uy);
	if (!on_cloth(t, gx, gy) || !bl_unit(gx - cx, gy - cy, &vx, &vy))
		return 0;
	cosc = dot30(ux, uy, vx, vy);
	if (cosc < Q30 / 6)     /* past about 80 degrees */
		return 0;
	if (!seg_clear(s, cx, cy, gx, gy, 2 * R - BL_ONE / 4, except | 1u | (1u << o)))
		return 0;
	d1 = bl_hypot(gx - cx, gy - cy);
	c_pm = cosc >> 20;                      /* x 1024 */
	/*
	 * How far off the aim may be: the object ball may miss the middle
	 * of the pocket by `margin` over its way `len`, and it turns d1 /
	 * (2R cos cut) times as far as the aim does.
	 */
	{
		int64_t l = (int64_t)len >> 16, d = ((int64_t)d1 >> 16) + 20, tl;

		if (l < 30)
			l = 30;
		tl = (int64_t)margin_mm * ((int64_t)(2 * R) >> 16) * c_pm * 57296 / 1024 / (l * d);
		*tol = (int32_t)(tl > 20000 ? 20000 : tl);
	}
	e = within(*tol, SIGMA_REF);
	*aim = bl_atan2(gy - cy, gx - cx);
	/* the speed: the object ball to the pocket and a little more, the cue ball to it */
	a = s->murg >> 16;
	if (a < 1)
		a = 1;
	v2 = 2 * a * (((int64_t)len >> 16) + 600);
	v2 = v2 * 1024 * 1024 / (c_pm * c_pm);
	v2 += 2 * a * ((int64_t)d1 >> 16);
	v2 = v2 * 5 / 2;        /* the cue ball slides first: only 5/7 of its speed is left to roll */
	*speed = (bl_q16)((int64_t)bl_isqrt64((uint64_t)v2) << 16);
	return (int32_t)e;
}

/* the pocket's line: from (ox, oy) to the fall circle, clear to the mouth */
static int32_t pot_ease(const bl_sim_t *s, int o, int k, bl_q16 cx, bl_q16 cy, bl_angle *aim, bl_q16 *speed,
	int32_t *tol)
{
	const bl_table_t *t = s->tab;
	const bl_pocket_t *pk = &t->pocket[k];
	const bl_ball_t *b = &s->b[o];
	int32_t ux, uy;
	int64_t cosp;
	int32_t e;

	if (!bl_unit(pk->x - b->x, pk->y - b->y, &ux, &uy))
		return 0;
	/* into the pocket, not across its mouth */
	cosp = dot30(ux, uy, pk->ax, pk->ay);
	if (cosp < Q30 / 3)
		return 0;
	if (!seg_clear(s, b->x, b->y, pk->mx, pk->my, 2 * t->k.r - BL_ONE / 4, 1u | (1u << o)))
		return 0;
	{
		/* the mouth as the ball sees it, less the ball */
		int64_t mouth = (int64_t)bl_hypot(pk->jx[1] - pk->jx[0], pk->jy[1] - pk->jy[0]) >> 16;
		int32_t margin = (int32_t)(mouth * (cosp >> 20) / 1024 / 2 - ((int64_t)t->k.r >> 16) * 4 / 5);

		if (margin < 3)
			margin = 3;
		e = line_ease(s, o, b->x, b->y, pk->x, pk->y, bl_hypot(pk->x - b->x, pk->y - b->y), cx, cy, 0, aim,
			speed, margin, tol);
	}
	return e;
}

/* a game as seen by player who: the legal balls are theirs */
static bool legal_for(const bl_game_t *g, const bl_sim_t *s, int who, int i)
{
	bl_game_t h = *g;

	h.turn = who;
	return bl_game_legal_ball(&h, s, i);
}

/* the easiest pot for the shooter from (cx, cy) */
static int32_t best_from(const bl_game_t *g, const bl_sim_t *s, int who, bl_q16 cx, bl_q16 cy)
{
	int32_t best = 0, e, tl;
	bl_angle a;
	bl_q16 v;
	int i, k;

	for (i = 1; i < s->n; i++) {
		if (s->b[i].state == BL_OFF || !legal_for(g, s, who, i))
			continue;
		for (k = 0; k < s->tab->npockets; k++) {
			e = pot_ease(s, i, k, cx, cy, &a, &v, &tl);
			if (e > best)
				best = e;
		}
	}
	return best;
}

/*
 * Places for the cue ball in hand: behind the ghost of each pot, near
 * and further back, straight and at an angle (for position). The best
 * `n` by ease, apart from each other.
 */
static int places(const bl_game_t *g, bl_sim_t *s, int who, int n, bl_q16 *px, bl_q16 *py)
{
	static const int16_t back[2] = { 220, 480 };
	static const int8_t turn[3] = { 0, 18, -18 };
	int32_t pe[BL_AI_PLACES];
	const bl_table_t *t = s->tab;
	bl_q16 R = t->k.r, keep_x = s->b[0].x, keep_y = s->b[0].y;
	uint8_t keep_state = s->b[0].state;
	int i, k, d, a, m = 0, j, w;

	bl_remove(s, 0);
	for (i = 1; i < s->n; i++) {
		if (s->b[i].state == BL_OFF || !legal_for(g, s, who, i))
			continue;
		for (k = 0; k < t->npockets; k++) {
			const bl_pocket_t *pk = &t->pocket[k];
			int32_t ux, uy;
			bl_q16 gx, gy;

			if (!bl_unit(pk->x - s->b[i].x, pk->y - s->b[i].y, &ux, &uy))
				continue;
			gx = s->b[i].x - bl_mulu(2 * R, ux);
			gy = s->b[i].y - bl_mulu(2 * R, uy);
			for (d = 0; d < 2; d++)
				for (a = 0; a < 3; a++) {
					int32_t wx, wy, e, tl;
					bl_q16 cx, cy, v;
					bl_angle aim;

					bl_cossin(bl_atan2(uy, ux) + (bl_angle)(turn[a] * DEG), &wx, &wy);
					cx = gx - bl_mulu(BL_MM(back[d]), wx);
					cy = gy - bl_mulu(BL_MM(back[d]), wy);
					if (!on_cloth(t, cx, cy) || !bl_game_may_place(g, s, cx, cy))
						continue;
					e = pot_ease(s, i, k, cx, cy, &aim, &v, &tl);
					if (e <= 0)
						continue;
					/* apart from the places kept */
					for (j = 0; j < m; j++) {
						int64_t ex = (px[j] - cx) >> 16, ey = (py[j] - cy) >> 16;

						if (ex * ex + ey * ey < 80 * 80)
							break;
					}
					if (j < m) {
						if (e > pe[j]) {
							pe[j] = e;
							px[j] = cx;
							py[j] = cy;
						}
						continue;
					}
					if (m < n) {
						j = m++;
					} else {
						for (j = 0, w = 1; w < m; w++)
							if (pe[w] < pe[j])
								j = w;
						if (pe[j] >= e)
							continue;
					}
					pe[j] = e;
					px[j] = cx;
					py[j] = cy;
				}
		}
	}
	if (m == 0) {
		/* nothing to pot from anywhere it may go: the first place on a grid */
		bl_q16 x, y;

		for (x = R + BL_MM(50); x < t->w - R && !m; x += BL_MM(100))
			for (y = R + BL_MM(50); y < t->h - R && !m; y += BL_MM(100))
				if (bl_game_may_place(g, s, x, y)) {
					px[0] = x;
					py[0] = y;
					m = 1;
				}
	}
	/* the table as it was */
	if (keep_state != BL_OFF)
		bl_place(s, 0, keep_x, keep_y);
	else
		bl_remove(s, 0);
	/* best first */
	for (i = 1; i < m; i++)
		for (j = i; j > 0 && pe[j] > pe[j - 1]; j--) {
			int32_t te = pe[j];
			bl_q16 tx = px[j], ty = py[j];

			pe[j] = pe[j - 1];
			px[j] = px[j - 1];
			py[j] = py[j - 1];
			pe[j - 1] = te;
			px[j - 1] = tx;
			py[j - 1] = ty;
		}
	return m;
}

int32_t bl_ai_ease(const bl_game_t *g, const bl_sim_t *sim)
{
	static bl_sim_t s;
	bl_q16 px[1], py[1];

	if (g->in_hand) {
		s = *sim;
		s.hook = NULL;
		if (!places(g, &s, g->turn, 1, px, py))
			return 0;
		return best_from(g, &s, g->turn, px[0], py[0]);
	}
	if (sim->b[0].state == BL_OFF)
		return 0;
	return best_from(g, sim, g->turn, sim->b[0].x, sim->b[0].y);
}

/* -- candidates -- */

typedef struct {
	int8_t kind, ball, pocket, via, place;
	bl_angle aim;
	bl_q16 speed;
	bl_q16 tx, ty;          /* where the first object ball is meant to go */
	int32_t ease, tol;      /* how easy (at SIGMA_REF); how far off the aim may be, millidegrees */
} geo_t;

#define GEOS 32

static void geo_keep(geo_t *list, int *n, const geo_t *x)
{
	int i, j;

	if (x->ease <= 0)
		return;
	if (*n < GEOS) {
		i = (*n)++;
	} else {
		if (list[GEOS - 1].ease >= x->ease)
			return;
		i = GEOS - 1;
	}
	list[i] = *x;
	for (j = i; j > 0 && list[j].ease > list[j - 1].ease; j--) {
		geo_t t = list[j];

		list[j] = list[j - 1];
		list[j - 1] = t;
	}
}

static bl_ai_cand_t *add_cand(bl_ai_t *ai, int kind, int ball, int pocket, int via, int place, bl_angle aim,
	int power, bl_q16 height, int32_t ease)
{
	bl_ai_cand_t *c;

	if (ai->ncand >= BL_AI_CANDS)
		return NULL;
	c = &ai->cand[ai->ncand++];
	memset(c, 0, sizeof(*c));
	c->kind = (int8_t)kind;
	c->ball = (int8_t)ball;
	c->pocket = (int8_t)pocket;
	c->via = (int8_t)via;
	c->place = (int8_t)place;
	c->aim = aim;
	c->power = (int16_t)(power < 60 ? 60 : power > BL_POWER_MAX ? BL_POWER_MAX : power);
	c->height = height;
	c->ease = ease;
	return c;
}

/* the lines from one place of the cue ball: pots, banks, combinations */
static void lines_from(bl_ai_t *ai, bl_sim_t *s, int place, bl_q16 cx, bl_q16 cy, geo_t *list, int *n)
{
	const struct level *L = &LV[ai->level];
	const bl_table_t *t = s->tab;
	const bl_game_t *g = &ai->g;
	bl_q16 R = t->k.r;
	int i, j, k, r, e9 = bl_game_ball(g, 9);
	geo_t x;

	for (i = 1; i < s->n; i++) {
		if (s->b[i].state == BL_OFF || !legal_for(g, s, ai->me, i))
			continue;
		for (k = 0; k < t->npockets; k++) {
			const bl_pocket_t *pk = &t->pocket[k];

			memset(&x, 0, sizeof(x));
			x.kind = BL_AK_POT;
			x.ball = (int8_t)i;
			x.pocket = (int8_t)k;
			x.via = -1;
			x.place = (int8_t)place;
			x.ease = pot_ease(s, i, k, cx, cy, &x.aim, &x.speed, &x.tol);
			x.tx = pk->x;
			x.ty = pk->y;
			geo_keep(list, n, &x);

			/* one-rail banks: the pocket's image in each rail */
			for (r = 0; L->banks && r < 4; r++) {
				bl_q16 lx = r == 0 ? R : r == 1 ? t->w - R : 0, ly = r == 2 ? R : r == 3 ? t->h - R : 0;
				bl_q16 mx = r < 2 ? 2 * lx - pk->x : pk->x, my = r < 2 ? pk->y : 2 * ly - pk->y;
				bl_q16 ox = s->b[i].x, oy = s->b[i].y, bx, by, reach = s->corner_reach + R;
				int64_t num, den;

				/* where the line from the ball to the image meets the rail */
				if (r < 2) {
					den = mx - ox;
					if (!den)
						continue;
					num = lx - ox;
					if (num * den <= 0)
						continue;
					bx = lx;
					by = oy + (bl_q16)((int64_t)(my - oy) * num / den);
					if (by < reach || by > t->h - reach)
						continue;
				} else {
					den = my - oy;
					if (!den)
						continue;
					num = ly - oy;
					if (num * den <= 0)
						continue;
					by = ly;
					bx = ox + (bl_q16)((int64_t)(mx - ox) * num / den);
					if (bx < reach || bx > t->w - reach ||
					    (bx > t->w / 2 - reach && bx < t->w / 2 + reach))
						continue;
				}
				if (!seg_clear(s, ox, oy, bx, by, 2 * R - BL_ONE / 4, 1u | (1u << i)) ||
				    !seg_clear(s, bx, by, pk->mx, pk->my, 2 * R - BL_ONE / 4, 1u | (1u << i)))
					continue;
				x.kind = BL_AK_BANK;
				x.via = (int8_t)r;
				x.ease = line_ease(s, i, ox, oy, mx, my,
					bl_hypot(bx - ox, by - oy) + bl_hypot(pk->x - bx, pk->y - by), cx, cy, 0, &x.aim, &x.speed,
					12, &x.tol);
				/* a bank's angle off the rail is less sure than a straight line */
				x.tol /= 2;
				x.ease = x.ease ? within(x.tol, SIGMA_REF) : 0;
				x.tx = mx;
				x.ty = my;
				geo_keep(list, n, &x);
			}

			/* combinations: ball i into ball j, j into the pocket */
			for (j = 1; L->combos && j < s->n; j++) {
				const bl_ball_t *bj = &s->b[j];
				int32_t ux, uy, wx, wy;
				bl_q16 gx, gy, hx, hy, v;
				int64_t c2;
				bl_angle a;
				int32_t e;

				if (j == i || bj->state == BL_OFF)
					continue;
				if (L->combos == 1 && j != e9)
					continue;
				if (g->game == BL_GAME_8BALL && !legal_for(g, s, ai->me, j))
					continue;
				if (!bl_unit(pk->x - bj->x, pk->y - bj->y, &ux, &uy) ||
				    dot30(ux, uy, pk->ax, pk->ay) < Q30 / 3 ||
				    !seg_clear(s, bj->x, bj->y, pk->mx, pk->my, 2 * R - BL_ONE / 4, 1u | (1u << i) | (1u << j)))
					continue;
				gx = bj->x - bl_mulu(2 * R, ux);
				gy = bj->y - bl_mulu(2 * R, uy);
				if (!bl_unit(gx - s->b[i].x, gy - s->b[i].y, &wx, &wy))
					continue;
				c2 = dot30(wx, wy, ux, uy);
				if (c2 < Q30 / 10 * 7)
					continue;
				if (!seg_clear(s, s->b[i].x, s->b[i].y, gx, gy, 2 * R - BL_ONE / 4, 1u | (1u << i) | (1u << j)))
					continue;
				hx = s->b[i].x - bl_mulu(2 * R, wx);
				hy = s->b[i].y - bl_mulu(2 * R, wy);
				(void)hx;
				(void)hy;
				{
					int32_t tl;

					e = line_ease(s, i, s->b[i].x, s->b[i].y, gx, gy,
						bl_hypot(gx - s->b[i].x, gy - s->b[i].y) + 2 * bl_hypot(pk->x - bj->x, pk->y - bj->y),
						cx, cy, 1u << j, &a, &v, 15, &tl);
					/* two balls' errors: the second turns the first's further */
					if (e <= 0)
						continue;
					tl = (int32_t)((int64_t)tl * (c2 >> 20) / 1024 / 3);
					x.tol = tl;
					e = within(tl, SIGMA_REF);
				}
				x.kind = BL_AK_COMBO;
				x.via = (int8_t)j;
				x.aim = a;
				x.speed = v;
				x.ease = e;
				x.tx = gx;
				x.ty = gy;
				geo_keep(list, n, &x);
			}
		}
	}
}

/* can the cue ball at (cx, cy) hit some legal ball full? */
static bool any_hit(const bl_ai_t *ai, const bl_sim_t *s, bl_q16 cx, bl_q16 cy)
{
	int i;

	for (i = 1; i < s->n; i++)
		if (s->b[i].state != BL_OFF && legal_for(&ai->g, s, ai->me, i) &&
		    seg_clear(s, cx, cy, s->b[i].x, s->b[i].y, 2 * s->tab->k.r - BL_ONE / 4, 1u | (1u << i)))
			return true;
	return false;
}

/* safeties: each legal ball the cue ball can reach, full and half-ball either side, soft and firmer */
static void safeties(bl_ai_t *ai, bl_sim_t *s, int place, bl_q16 cx, bl_q16 cy, int want)
{
	const bl_table_t *t = s->tab;
	int order[BL_MAX_BALLS], n = 0, i, j, k, made = 0;
	int64_t dist[BL_MAX_BALLS];

	for (i = 1; i < s->n; i++) {
		int64_t dx = (s->b[i].x - cx) >> 16, dy = (s->b[i].y - cy) >> 16;

		if (s->b[i].state == BL_OFF || !legal_for(&ai->g, s, ai->me, i) ||
		    !seg_clear(s, cx, cy, s->b[i].x, s->b[i].y, 2 * t->k.r - BL_ONE / 4, 1u | (1u << i)))
			continue;
		dist[i] = dx * dx + dy * dy;
		for (j = n++; j > 0 && dist[order[j - 1]] > dist[i]; j--)
			order[j] = order[j - 1];
		order[j] = i;
	}
	for (k = 0; k < 6 && made < want; k++)
		for (j = 0; j < n && made < want; j++) {
			static const int8_t off[3] = { 0, 1, -1 };
			int o = order[j];
			bl_q16 d = bl_hypot(s->b[o].x - cx, s->b[o].y - cy);
			bl_angle a = bl_atan2(s->b[o].y - cy, s->b[o].x - cx);
			int32_t half = (int32_t)((int64_t)t->k.r * DEG * 57 / (d ? d : 1)); /* R/d radians */
			int64_t am = s->murg >> 16, v2;
			int power;

			if (am < 1)
				am = 1;
			v2 = 4 * am * (((int64_t)d >> 16) + (k / 3 ? 1400 : 500));
			power = bl_speed_power(t, (bl_q16)((int64_t)bl_isqrt64((uint64_t)v2) << 16));
			add_cand(ai, BL_AK_SAFE, o, -1, -1, place, a + (bl_angle)(off[k % 3] * half), power, 0, 0);
			made++;
		}
}

/* kicks: off one rail at a legal ball, when none can be hit straight */
static void kicks(bl_ai_t *ai, bl_sim_t *s, int place, bl_q16 cx, bl_q16 cy)
{
	const bl_table_t *t = s->tab;
	bl_q16 R = t->k.r;
	int i, r;

	for (i = 1; i < s->n; i++) {
		if (s->b[i].state == BL_OFF || !legal_for(&ai->g, s, ai->me, i))
			continue;
		for (r = 0; r < 4; r++) {
			bl_q16 lx = r == 0 ? R : r == 1 ? t->w - R : 0, ly = r == 2 ? R : r == 3 ? t->h - R : 0;
			bl_q16 ox = s->b[i].x, oy = s->b[i].y;
			bl_q16 mx = r < 2 ? 2 * lx - ox : ox, my = r < 2 ? oy : 2 * ly - oy, bx, by;
			int64_t num, den, am, v2;
			int power;

			if (r < 2) {
				den = mx - cx;
				num = lx - cx;
				if (!den || num * den <= 0)
					continue;
				bx = lx;
				by = cy + (bl_q16)((int64_t)(my - cy) * num / den);
				if (by < R || by > t->h - R)
					continue;
			} else {
				den = my - cy;
				num = ly - cy;
				if (!den || num * den <= 0)
					continue;
				by = ly;
				bx = cx + (bl_q16)((int64_t)(mx - cx) * num / den);
				if (bx < R || bx > t->w - R)
					continue;
			}
			if (!seg_clear(s, cx, cy, bx, by, 2 * R - BL_ONE / 4, 1u) ||
			    !seg_clear(s, bx, by, ox, oy, 2 * R - BL_ONE / 4, 1u | (1u << i)))
				continue;
			am = s->murg >> 16;
			if (am < 1)
				am = 1;
			v2 = 4 * am * (((int64_t)(bl_hypot(bx - cx, by - cy) + bl_hypot(ox - bx, oy - by)) >> 16) + 900);
			power = bl_speed_power(t, (bl_q16)((int64_t)bl_isqrt64((uint64_t)v2) << 16));
			add_cand(ai, BL_AK_KICK, i, -1, r, place, bl_atan2(my - cy, mx - cx), power, 0, 100);
			add_cand(ai, BL_AK_KICK, i, -1, r, place, bl_atan2(my - cy, mx - cx), power * 5 / 4, 0, 100);
		}
	}
}

/* every candidate, for every place of the cue ball */
static void generate(bl_ai_t *ai)
{
	const struct level *L = &LV[ai->level];
	static geo_t list[GEOS];
	int n = 0, p, k, v;

	for (p = 0; p < ai->nplace; p++) {
		bl_q16 cx = ai->placex[p], cy = ai->placey[p];

		if (ai->g.in_hand) {
			bl_place(&ai->base, 0, cx, cy);
			lines_from(ai, &ai->base, p, cx, cy, list, &n);
		} else {
			lines_from(ai, &ai->base, -1, cx, cy, list, &n);
		}
	}
	/* the best lines, each at the level's speeds and spins */
	for (k = 0; k < n && k < L->pots; k++)
		for (v = 0; v < L->variants; v++) {
			bl_q16 sp = (bl_q16)((int64_t)list[k].speed * VAR[v].f16 / 16);

			if (list[k].place >= 0)
				bl_place(&ai->base, 0, ai->placex[list[k].place], ai->placey[list[k].place]);
			bl_ai_cand_t *c = add_cand(ai, list[k].kind, list[k].ball, list[k].pocket, list[k].via,
				list[k].place, list[k].aim, bl_speed_power(ai->base.tab, sp),
				(bl_q16)(VAR[v].h * 65536 / 1000), list[k].ease);

			if (c) {
				c->tx = list[k].tx;
				c->ty = list[k].ty;
				c->tol = list[k].tol;
			}
		}
	/* safeties and kicks from the first place (the best one) */
	{
		int p0 = ai->g.in_hand ? 0 : -1;
		bl_q16 cx = ai->placex[0], cy = ai->placey[0];

		if (ai->g.in_hand)
			bl_place(&ai->base, 0, cx, cy);
		safeties(ai, &ai->base, p0, cx, cy, L->safes ? L->safes : (n ? 0 : 1));
		if (!any_hit(ai, &ai->base, cx, cy))
			kicks(ai, &ai->base, p0, cx, cy);
	}
	if (ai->ncand == 0) {
		/* nothing at all: straight at the first legal ball, firmly */
		int i;

		for (i = 1; i < ai->base.n; i++)
			if (ai->base.b[i].state != BL_OFF && legal_for(&ai->g, &ai->base, ai->me, i))
				break;
		if (i >= ai->base.n)
			i = 1;
		add_cand(ai, BL_AK_SAFE, i, -1, -1, ai->g.in_hand ? 0 : -1,
			bl_atan2(ai->base.b[i].y - ai->placey[0], ai->base.b[i].x - ai->placex[0]), 600, 0, 0);
	}
}

/* -- a candidate played -- */

/*
 * The aim allowing for throw (and squirt, and swerve): the shot played
 * on a table with only the cue ball and its object ball (and, for a
 * combination, the ball it is to send in) up to their contact; the
 * object ball's way off compared with the way it should go, and the aim
 * moved by the cut's geometry -- an object ball turns d1 / (2R cos cut)
 * times as far as the aim, the other way. Three times at most.
 */
static void calibrate(bl_ai_t *ai, bl_ai_cand_t *c, int64_t *left)
{
	static bl_sim_t m;
	const bl_table_t *t = ai->base.tab;
	int it, i, k, o = c->ball;

	if (c->kind != BL_AK_POT && c->kind != BL_AK_BANK && c->kind != BL_AK_COMBO)
		return;
	for (it = 0; it < 3; it++) {
		bl_cue_t cue;
		bl_q16 cx, cy, ox, oy, d1;
		int32_t err, ux, uy, wx, wy;
		int64_t cosc, delta;
		bool met = false;

		m = ai->base;
		m.hook = NULL;
		if (c->place >= 0)
			bl_place(&m, 0, ai->placex[c->place], ai->placey[c->place]);
		for (i = 1; i < m.n; i++)
			if (i != o && !(c->kind == BL_AK_COMBO && i == c->via))
				bl_remove(&m, i);
		cx = m.b[0].x;
		cy = m.b[0].y;
		ox = m.b[o].x;
		oy = m.b[o].y;
		bl_new_shot(&m);
		bl_cue_for(t, c->aim, c->power, c->side, c->height, 0, &cue);
		bl_strike(&m, 0, &cue);
		while (m.moving && m.t < 4 * BL_SEC && !met) {
			int n0 = m.nev;
			uint32_t s0 = m.steps;

			bl_advance(&m, BL_SEC / 120);
			*left -= m.steps - s0;
			ai->steps += m.steps - s0;
			for (k = n0; k < m.nev; k++)
				if (m.ev[k].type == BL_EV_BALL && ((m.ev[k].a == 0 && m.ev[k].b == o) || (m.ev[k].a == o && m.ev[k].b == 0)))
					met = true;
		}
		if (!met || m.b[o].state == BL_OFF || (m.b[o].vx == 0 && m.b[o].vy == 0))
			return;
		err = (int32_t)(bl_atan2(m.b[o].vy, m.b[o].vx) - bl_atan2(c->ty - oy, c->tx - ox));
		if (err > -DEG / 40 && err < DEG / 40)
			return;
		/* how the aim turns the object ball: d1 / (2R cos cut) */
		if (!bl_unit(c->tx - ox, c->ty - oy, &ux, &uy))
			return;
		bl_cossin(c->aim, &wx, &wy);
		cosc = dot30(ux, uy, wx, wy);
		if (cosc < Q30 / 8)
			cosc = Q30 / 8;
		d1 = bl_hypot(ox - cx, oy - cy) - 2 * t->k.r;
		if (d1 < BL_MM(10))
			d1 = BL_MM(10);
		/* aimed further left, a cut sends the object ball further right: the other way */
		delta = (int64_t)err * 2 * t->k.r / d1 * cosc >> 30;
		c->aim += (bl_angle)(int32_t)(delta * 9 / 10);
	}
}

static void trial_begin(bl_ai_t *ai, const bl_ai_cand_t *c)
{
	bl_cue_t cue;

	ai->trial = ai->base;
	ai->trial.hook = NULL;
	if (c->place >= 0)
		bl_place(&ai->trial, 0, ai->placex[c->place], ai->placey[c->place]);
	bl_new_shot(&ai->trial);
	bl_report_begin(&ai->rep, &ai->trial);
	ai->trial.hook = bl_report_hook;
	ai->trial.hook_user = &ai->rep;
	bl_cue_for(ai->trial.tab, c->aim, c->power, c->side, c->height, 0, &cue);
	bl_strike(&ai->trial, 0, &cue);
	ai->now = *c;
	ai->trying = true;
	ai->trials++;
}

/* on with the trial; true when it is at rest */
static bool trial_on(bl_ai_t *ai, int64_t *left)
{
	while (ai->trial.moving && ai->trial.t < 60 * BL_SEC) {
		uint32_t s0 = ai->trial.steps;

		if (*left <= 0)
			return false;
		bl_advance(&ai->trial, BL_SEC / 8);
		*left -= ai->trial.steps - s0;
		ai->steps += ai->trial.steps - s0;
	}
	bl_report_end(&ai->rep, &ai->trial);
	ai->trial.hook = NULL;
	ai->trying = false;
	return true;
}

/* the declarations a candidate goes with */
static void declare(const bl_ai_t *ai, const bl_ai_cand_t *c, bl_game_t *g)
{
	g->push = c->kind == BL_AK_PUSH;
	g->safety = false;
	g->call_ball = g->call_pocket = -1;
	if (g->game != BL_GAME_8BALL)
		return;
	if (c->kind == BL_AK_POT || c->kind == BL_AK_BANK) {
		g->call_ball = c->ball;
		g->call_pocket = c->pocket;
	} else if (c->kind == BL_AK_COMBO) {
		g->call_ball = c->via;
		g->call_pocket = c->pocket;
	} else if (ai->g.o.calls != BL_CALL_NONE && !ai->g.breaking) {
		g->safety = true;
	}
}

/* what the table after the trial is worth to the AI */
static int32_t evaluate(bl_ai_t *ai)
{
	const struct level *L = &LV[ai->level];
	static bl_game_t g2;
	int32_t v, e;

	if (ai->trial.moving || ai->trial.stuck)
		return -V_WIN;
	g2 = ai->g;
	declare(ai, &ai->now, &g2);
	bl_game_after(&g2, &ai->trial, &ai->rep);
	if (g2.last.win)
		return V_WIN;
	if (g2.last.lose)
		return -V_WIN;
	if (ai->now.kind == BL_AK_PUSH) {
		/* the other player shoots or passes: the best push leaves a shot
		 * as hard for them to take as to hand back */
		if (g2.choice != BL_CH_PUSH_OUT)
			return -V_FOUL - 20000;
		g2.turn = ai->me ^ 1;
		e = bl_ai_ease(&g2, &ai->trial);
		return -5000 - 20 * (e > 380 ? e - 380 : 380 - e);
	}
	if (g2.choice)
		return 0;
	if (g2.turn == ai->me) {
		v = V_AGAIN;
		if (L->position)
			v += 30 * bl_ai_ease(&g2, &ai->trial);
		return v;
	}
	v = g2.last.foul ? -V_FOUL : 0;
	if (L->safes || L->position) {
		e = g2.in_hand ? 850 : bl_ai_ease(&g2, &ai->trial);
		v -= 30 * e;
	}
	return v;
}

/* a candidate's value from its plain run: a pot weighed by the chance of making it */
static int32_t weigh(const bl_ai_t *ai, const bl_ai_cand_t *c, int32_t v)
{
	int64_t p;

	if (v < V_AGAIN)
		return v;
	/* a pot -- meant, or by luck (a safety's tol is 0) -- by the chance of making it */
	p = make_pm(ai->level, c->tol);
	return (int32_t)((p * v + (1000 - p) * V_FAIL) / 1000);
}

static int best_cand(const bl_ai_t *ai, int kind_from, int kind_to)
{
	int i, b = -1;

	for (i = 0; i < ai->ncand; i++) {
		const bl_ai_cand_t *c = &ai->cand[i];

		if (!c->done || c->kind < kind_from || c->kind > kind_to)
			continue;
		if (b < 0 || c->value > ai->cand[b].value)
			b = i;
	}
	return b;
}

static void finish(bl_ai_t *ai, int ci)
{
	const bl_ai_cand_t *c = &ai->cand[ci];
	bl_ai_move_t *m = &ai->move;
	bl_game_t g2 = ai->g;

	memset(m, 0, sizeof(*m));
	m->kind = BL_AI_SHOT;
	m->what = c->kind;
	m->aim = c->aim;
	m->power = c->power;
	m->side = c->side;
	m->height = c->height;
	m->value = c->value;
	if (c->place >= 0) {
		m->place = true;
		m->px = ai->placex[c->place];
		m->py = ai->placey[c->place];
	}
	declare(ai, c, &g2);
	m->call_ball = g2.call_ball;
	m->call_pocket = g2.call_pocket;
	m->push = g2.push;
	m->safety = g2.safety;
	ai->phase = PH_DONE;
	ai->done = true;
}

/* -- choices and the break: no physics -- */

static int opt_index(const bl_game_t *g, int opt)
{
	int k;

	for (k = 0; k < g->nopts; k++)
		if (g->opt[k] == opt)
			return k;
	return 0;
}

static void choose(bl_ai_t *ai)
{
	static bl_sim_t s;
	bl_game_t h = ai->g;
	int opt = ai->g.opt[0];
	int32_t e;

	h.turn = ai->me;
	h.choice = BL_CH_NONE;
	h.in_hand = h.in_kitchen = false;
	switch (ai->g.choice) {
	case BL_CH_ILLEGAL_BREAK:
		e = ai->base.b[0].state != BL_OFF ? bl_ai_ease(&h, &ai->base) : 0;
		opt = e >= 400 ? BL_OPT_ACCEPT : BL_OPT_REBREAK_ME;
		break;
	case BL_CH_EIGHT_BREAK:
		s = ai->base;
		s.hook = NULL;
		if (bl_game_ball(&h, 8) > 0)
			bl_game_spot(&s, bl_game_ball(&h, 8));
		e = bl_ai_ease(&h, &s);
		opt = e >= 300 ? BL_OPT_SPOT8 : BL_OPT_REBREAK_ME;
		break;
	case BL_CH_EIGHT_FOUL_BREAK:
		opt = BL_OPT_SPOT8_KITCHEN;
		break;
	case BL_CH_BREAK_FOUL: {
		int32_t ek;

		e = bl_ai_ease(&h, &ai->base);
		h.in_hand = h.in_kitchen = true;
		ek = bl_ai_ease(&h, &ai->base);
		opt = e >= ek ? BL_OPT_ACCEPT : BL_OPT_KITCHEN;
		break;
	}
	case BL_CH_PUSH_OUT:
	case BL_CH_THREE_BALL:
		e = bl_ai_ease(&h, &ai->base);
		opt = e >= 380 + (BL_AI_LEVELS - ai->level) * 15 ? BL_OPT_SHOOT : BL_OPT_PASS;
		break;
	default:
		break;
	}
	memset(&ai->move, 0, sizeof(ai->move));
	ai->move.kind = BL_AI_CHOOSE;
	ai->move.option = opt_index(&ai->g, opt);
	ai->move.call_ball = ai->move.call_pocket = -1;
	ai->phase = PH_DONE;
	ai->done = true;
}

static void break_shot(bl_ai_t *ai)
{
	const bl_table_t *t = ai->base.tab;
	bl_ai_move_t *m = &ai->move;
	bl_q16 x = t->head_x - BL_MM(60), y = t->h / 2;
	int apex = 1;

	if (ai->g.game == BL_GAME_9BALL) {
		/* the 9-ball break from near the side rail, as most break it */
		y = t->h / 2 - t->h / 4 + (bl_q16)(rnd(&ai->rng) % (uint32_t)BL_MM(60));
	} else {
		y = t->h / 2 + (bl_q16)(rnd(&ai->rng) % (uint32_t)BL_MM(40)) - BL_MM(20);
	}
	memset(m, 0, sizeof(*m));
	m->kind = BL_AI_SHOT;
	m->what = BL_AK_BREAK;
	if (ai->g.in_hand) {
		m->place = true;
		m->px = x;
		m->py = y;
	} else {
		x = ai->base.b[0].x;
		y = ai->base.b[0].y;
	}
	m->aim = bl_atan2(ai->base.b[apex].y - y, ai->base.b[apex].x - x);
	m->power = 790 + 25 * ai->level;
	m->height = -BL_ONE / 10;
	m->call_ball = m->call_pocket = -1;
	ai->phase = PH_DONE;
	ai->done = true;
}

/* -- 9-ball's push out -- */

static void push_candidates(bl_ai_t *ai)
{
	int k, p;

	ai->ncand = 0;
	for (k = 0; k < 8; k++)
		for (p = 0; p < 2; p++)
			add_cand(ai, BL_AK_PUSH, -1, -1, -1, -1, (bl_angle)((uint32_t)k * 45u * DEG + 7u * DEG), p ? 330 : 220, 0, 0);
}

/* -- thinking -- */

void bl_ai_start(bl_ai_t *ai, const bl_game_t *g, const bl_sim_t *live, int level, uint32_t seed)
{
	memset(ai, 0, sizeof(*ai));
	ai->level = level < 1 ? 1 : level > BL_AI_LEVELS ? BL_AI_LEVELS : level;
	ai->g = *g;
	ai->me = g->choice ? g->chooser : g->turn;
	ai->base = *live;
	ai->base.hook = NULL;
	ai->rng = seed * 2654435761u + 0x9e3779b9u;
	if (!ai->rng)
		ai->rng = 1;
	if (g->choice) {
		choose(ai);
		return;
	}
	if (g->breaking) {
		break_shot(ai);
		return;
	}
	if (g->in_hand) {
		ai->nplace = places(&ai->g, &ai->base, ai->me, LV[ai->level].places > 0 ? LV[ai->level].places : 1,
			ai->placex, ai->placey);
		if (ai->nplace == 0) {
			bl_game_hand_spot(g, live->tab, &ai->placex[0], &ai->placey[0]);
			ai->nplace = 1;
		}
	} else {
		ai->nplace = 1;
		ai->placex[0] = live->b[0].x;
		ai->placey[0] = live->b[0].y;
	}
	generate(ai);
	if (ai->g.in_hand && ai->base.b[0].state == BL_OFF)
		bl_place(&ai->base, 0, ai->placex[0], ai->placey[0]);
	ai->phase = PH_SIM;
	ai->ci = 0;
}

/* the candidates to play again with noise: the best few, best first */
static void robust_list(bl_ai_t *ai, int want)
{
	int i, j, n = 0;

	for (i = 0; i < ai->ncand; i++) {
		if (!ai->cand[i].done)
			continue;
		for (j = n < want ? n++ : n; j > 0 && ai->cand[ai->rob[j - 1]].value < ai->cand[i].value; j--)
			if (j < want)
				ai->rob[j] = ai->rob[j - 1];
		if (j < want)
			ai->rob[j] = i;
	}
	ai->nrob = n;
}

bool bl_ai_step(bl_ai_t *ai, uint32_t steps)
{
	const struct level *L = &LV[ai->level];
	int64_t left = steps ? (int64_t)steps : ((int64_t)1 << 40);

	while (!ai->done) {
		if (ai->trying && !trial_on(ai, &left))
			return false;
		switch (ai->phase) {
		case PH_SIM:
		case PH_PUSH:
			if (ai->phase == PH_PUSH && ai->hurry && ai->ci > 0 && ai->cand[ai->ci - 1].done)
				ai->ci = ai->ncand;
			if (ai->ci > 0 && !ai->cand[ai->ci - 1].done) {
				bl_ai_cand_t *c = &ai->cand[ai->ci - 1];

				c->value = weigh(ai, c, evaluate(ai));
				c->done = true;
			}
			if (ai->ci < ai->ncand && !(ai->hurry && ai->ci > 0)) {
				calibrate(ai, &ai->cand[ai->ci], &left);
				trial_begin(ai, &ai->cand[ai->ci++]);
				break;
			}
			if (ai->phase == PH_PUSH) {
				int b = best_cand(ai, BL_AK_PUSH, BL_AK_PUSH);

				if (b >= 0 && ai->cand[b].value > ai->move.value) {
					finish(ai, b);
				} else {
					ai->phase = PH_DONE;
					ai->done = true;
				}
				break;
			}
			ai->phase = PH_ROBUST;
			robust_list(ai, L->robust);
			ai->ci = 0;
			ai->run = ai->rob_counted = 0;
			break;
		case PH_ROBUST:
			if (ai->hurry && ai->run == 0)
				ai->nrob = ai->ci;      /* no more noisy runs */
			if (ai->run > 0 && ai->rob_counted < ai->run) {
				/* the noisy run just played */
				bl_ai_cand_t *k = &ai->cand[ai->rob[ai->ci]];

				k->sum += evaluate(ai) / 16;
				k->runs++;
				ai->rob_counted = ai->run;
			}
			if (ai->ci < ai->nrob) {
				bl_ai_cand_t *k = &ai->cand[ai->rob[ai->ci]];

				if (ai->run < L->runs && !ai->hurry) {
					bl_ai_move_t m;
					bl_ai_cand_t n = *k;

					memset(&m, 0, sizeof(m));
					m.aim = n.aim;
					m.power = n.power;
					m.side = n.side;
					m.height = n.height;
					bl_ai_noise(ai->level, &ai->rng, &m);
					n.aim = m.aim;
					n.power = (int16_t)m.power;
					n.side = m.side;
					n.height = m.height;
					trial_begin(ai, &n);
					ai->run++;
					break;
				}
				/* done with it: the plain run's value and the noisy runs' together */
				if (k->runs)
					k->value = (int32_t)(((int64_t)k->value + (int64_t)k->sum * 16 / k->runs) / 2);
				ai->ci++;
				ai->run = ai->rob_counted = 0;
				break;
			}
			{
				int b = best_cand(ai, BL_AK_POT, BL_AK_BREAK);

				finish(ai, b >= 0 ? b : 0);
				/* 9-ball, the shot after the break, nothing good: a push out */
				if (ai->g.game == BL_GAME_9BALL && ai->g.may_push && ai->move.value < 0) {
					ai->done = false;
					push_candidates(ai);
					ai->phase = PH_PUSH;
					ai->ci = 0;
				}
			}
			break;
		default:
			ai->done = true;
			break;
		}
	}
	return true;
}

void bl_ai_hurry(bl_ai_t *ai)
{
	ai->hurry = true;
}

void bl_ai_noise(int level, uint32_t *rng, bl_ai_move_t *m)
{
	const struct level *L;
	int64_t p;

	if (level < 1)
		level = 1;
	if (level > BL_AI_LEVELS)
		level = BL_AI_LEVELS;
	L = &LV[level];
	m->aim += (bl_angle)((int64_t)gauss(rng) * L->aim_md * (DEG / 1000) / 1024);
	/* the speed goes as the square of the power: half the error in the power */
	p = m->power + (int64_t)m->power * gauss(rng) * L->speed_pct / 2 / 100 / 1024;
	m->power = (int)(p < 0 ? 0 : p > BL_POWER_MAX ? BL_POWER_MAX : p);
	m->side += (bl_q16)((int64_t)gauss(rng) * L->tip_pm * 64 / 1000);
	m->height += (bl_q16)((int64_t)gauss(rng) * L->tip_pm * 64 / 1000);
}
