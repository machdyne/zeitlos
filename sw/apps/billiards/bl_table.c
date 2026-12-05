/*
 * Zeitlos billiards -- tables. See bl_table.h and
 * docs/billiards_physics.md, "Tables".
 *
 * The cushion is walked counter-clockwise round the playing area, so
 * every segment has the playing side on its left and its normal is
 * its direction turned a quarter left.
 *
 * A pocket is described the way the rule books describe one:
 *
 *   mouth     the distance between the two points, where the noses end
 *             (for a corner pocket, measured straight across)
 *   angle     the jaw's angle: between the nose and the facing,
 *             measured through the cushion (WPA: 142 corner, 104 side)
 *   point     the radius the point is rounded to
 *   shelf     from the mouth to where the slate ends and a ball drops
 */

#include "bl_table.h"

typedef struct {
	int mouth10;            /* tenths of a mm */
	int angle;              /* degrees */
	int point10;            /* tenths of a mm */
	int shelf10;            /* tenths of a mm */
} pocket_spec_t;

typedef struct {
	const char *name;
	int w10, h10;           /* tenths of a mm */
	pocket_spec_t corner, side;
	int has_pockets;
	int mu_slide, mu_roll;  /* 1/10000 */
	int spin_rate10;        /* vertical spin decay, rad/s^2 * 10 */
	int e_ball, e_cush, mu_cush;    /* 1/1000 */
	int nose_pct10;         /* nose height, tenths of a percent of the diameter */
	int ball_g10, cue_g, tip_g10;   /* masses: tenths of a gram, grams, tenths of a gram */
	int max_speed;          /* mm/s */
	int rail_width;         /* mm */
	int hertz;              /* see bl_consts_t; from the balls' size, mass and resin */
} table_spec_t;

static const table_spec_t specs[BL_TABLE_COUNT] = {
	[BL_TABLE_POOL9] = {
		"9 ft pool", 25400, 12700,
		{ 1160, 142, 30, 350 }, { 1285, 104, 30, 60 }, 1,
		2000, 100, 109, 950, 850, 200, 635, 1700, 540, 100, 12000, 130, 91000000,
	},
	[BL_TABLE_POOL8] = {
		"8 ft pool", 22352, 11176,
		{ 1160, 142, 30, 350 }, { 1285, 104, 30, 60 }, 1,
		2000, 100, 109, 950, 850, 200, 635, 1700, 540, 100, 12000, 125, 91000000,
	},
	[BL_TABLE_POOL7] = {
		"7 ft pool", 19812, 9906,
		{ 1210, 142, 30, 300 }, { 1330, 104, 30, 60 }, 1,
		2000, 100, 109, 950, 850, 200, 635, 1700, 540, 100, 12000, 120, 91000000,
	},
	[BL_TABLE_SNOOKER] = {
		"12 ft snooker", 35690, 17780,
		{ 880, 135, 180, 100 }, { 1080, 100, 200, 50 }, 1,
		2000, 125, 109, 950, 800, 200, 635, 1420, 500, 70, 10000, 140, 105000000,
	},
	[BL_TABLE_CAROM] = {
		"carom", 28400, 14200,
		{ 0, 0, 0, 0 }, { 0, 0, 0, 0 }, 0,
		2000, 80, 109, 950, 880, 200, 630, 2100, 500, 120, 10000, 140, 76500000,
	},
};

/* ball radii, hundredths of a mm */
static const int radius_100[BL_TABLE_COUNT] = {
	[BL_TABLE_POOL9] = 2858, [BL_TABLE_POOL8] = 2858, [BL_TABLE_POOL7] = 2858,
	[BL_TABLE_SNOOKER] = 2625, [BL_TABLE_CAROM] = 3075,
};

const char *bl_table_name(int kind)
{
	if (kind < 0 || kind >= BL_TABLE_COUNT)
		return "?";
	return specs[kind].name;
}

static void add_seg(bl_table_t *t, bl_q16 x0, bl_q16 y0, bl_q16 x1, bl_q16 y1, int rail)
{
	bl_seg_t *s;

	if (t->nsegs >= BL_MAX_SEGS)
		return;
	s = &t->seg[t->nsegs++];
	s->x0 = x0;
	s->y0 = y0;
	s->len = bl_hypot(x1 - x0, y1 - y0);
	bl_unit(x1 - x0, y1 - y0, &s->tx, &s->ty);
	s->nx = -s->ty;
	s->ny = s->tx;
	s->rail = (uint8_t)rail;
}

static void add_circ(bl_table_t *t, bl_q16 x, bl_q16 y, bl_q16 r, int rail)
{
	bl_circ_t *c;

	if (t->ncircs >= BL_MAX_CIRCS)
		return;
	c = &t->circ[t->ncircs++];
	c->x = x;
	c->y = y;
	c->r = r;
	c->rail = (uint8_t)rail;
}

/* one jaw of a pocket */
typedef struct {
	bl_q16 vx, vy;          /* the sharp point */
	int32_t ex, ey;         /* along the nose, away from the pocket */
	int32_t fx, fy;         /* along the facing, into the pocket */
	bl_q16 tex, tey;        /* where the nose ends (the rounding begins) */
	bl_q16 tfx, tfy;        /* where the facing begins */
} jaw_t;

static void make_jaw(jaw_t *j, bl_q16 vx, bl_q16 vy, int32_t ex, int32_t ey,
	int32_t nx, int32_t ny, const pocket_spec_t *p, bl_table_t *t, int rail)
{
	int32_t c, s, ch, sh, bx, by;
	bl_q16 rho = BL_MM10(p->point10), te, tc;

	bl_cossin(BL_DEG(p->angle), &c, &s);
	bl_cossin(BL_DEG(p->angle) / 2, &ch, &sh);
	j->vx = vx;
	j->vy = vy;
	j->ex = ex;
	j->ey = ey;
	/* f = cos(angle) e - sin(angle) n: through the cushion from the nose */
	j->fx = bl_mulu(c, ex) - bl_mulu(s, nx);
	j->fy = bl_mulu(c, ey) - bl_mulu(s, ny);
	/* the rounded point: a circle tangent to the nose and the facing */
	te = bl_muldiv(rho, ch, sh);            /* rho / tan(angle / 2) */
	tc = bl_muldiv(rho, BL_UNIT, sh);       /* rho / sin(angle / 2) */
	j->tex = vx + bl_mulu(te, ex);
	j->tey = vy + bl_mulu(te, ey);
	j->tfx = vx + bl_mulu(te, j->fx);
	j->tfy = vy + bl_mulu(te, j->fy);
	bl_unit(ex / 2 + j->fx / 2, ey / 2 + j->fy / 2, &bx, &by);
	add_circ(t, vx + bl_mulu(tc, bx), vy + bl_mulu(tc, by), rho, rail);
}

/*
 * A pocket at (px, py) on the nose line (the corner of the noses, or
 * the middle of a side), between a rail walked in direction din and
 * one walked in dout. Adds the two facings and the two points, and
 * returns the jaws so the rails can be joined to them.
 */
static void make_pocket(bl_table_t *t, bl_q16 px, bl_q16 py, int32_t dinx, int32_t diny,
	int32_t doutx, int32_t douty, const pocket_spec_t *p, int corner,
	int rail_in, int rail_out, jaw_t *j1, jaw_t *j2)
{
	bl_pocket_t *pk = &t->pocket[t->npockets++];
	int32_t n1x = -diny, n1y = dinx, n2x = -douty, n2y = doutx;
	bl_q16 half, shelf = BL_MM10(p->shelf10), rf, depth, flen;
	int32_t ax, ay, fa;

	half = BL_MM10(p->mouth10) / 2;
	if (corner)
		half = bl_muldiv(half, 46341, 32768);   /* along each nose: mouth / sqrt 2 */
	make_jaw(j1, px - bl_mulu(half, dinx), py - bl_mulu(half, diny),
		-dinx, -diny, n1x, n1y, p, t, rail_in);
	make_jaw(j2, px + bl_mulu(half, doutx), py + bl_mulu(half, douty),
		doutx, douty, n2x, n2y, p, t, rail_out);

	/* halves: two Q30 unit vectors in the same direction sum past int32 */
	bl_unit(-(n1x / 2 + n2x / 2), -(n1y / 2 + n2y / 2), &ax, &ay);
	pk->ax = ax;
	pk->ay = ay;
	pk->mx = (j1->vx + j2->vx) / 2;
	pk->my = (j1->vy + j2->vy) / 2;
	/* the fall circle: half the mouth wide, its near edge at the shelf */
	rf = bl_hypot(j2->vx - j1->vx, j2->vy - j1->vy) / 2;
	pk->r = rf;
	pk->x = pk->mx + bl_mulu(shelf + rf, ax);
	pk->y = pk->my + bl_mulu(shelf + rf, ay);

	/* the facings reach past the middle of the fall circle */
	fa = (int32_t)(((int64_t)j1->fx * ax + (int64_t)j1->fy * ay) >> 30);
	depth = shelf + rf + BL_MM(10);
	flen = bl_muldiv(depth, BL_UNIT, fa > (BL_UNIT >> 3) ? fa : (BL_UNIT >> 3));
	pk->jx[0] = j1->vx;
	pk->jy[0] = j1->vy;
	pk->jx[1] = j2->vx;
	pk->jy[1] = j2->vy;
	pk->fx[0] = j1->fx;
	pk->fy[0] = j1->fy;
	pk->fx[1] = j2->fx;
	pk->fy[1] = j2->fy;
	pk->flen = flen;
	add_seg(t, j1->tfx, j1->tfy, j1->tfx + bl_mulu(flen, j1->fx),
		j1->tfy + bl_mulu(flen, j1->fy), rail_in);
	add_seg(t, j2->tfx + bl_mulu(flen, j2->fx), j2->tfy + bl_mulu(flen, j2->fy),
		j2->tfx, j2->tfy, rail_out);
}

static void build_pockets(bl_table_t *t, const table_spec_t *sp)
{
	bl_q16 w = t->w, h = t->h;
	jaw_t a[6][2];
	const int32_t U = BL_UNIT;

	/* counter-clockwise from the bottom-left corner */
	make_pocket(t, 0, 0, 0, -U, U, 0, &sp->corner, 1, BL_RAIL_LEFT, BL_RAIL_BOTTOM, &a[0][0], &a[0][1]);
	make_pocket(t, w / 2, 0, U, 0, U, 0, &sp->side, 0, BL_RAIL_BOTTOM, BL_RAIL_BOTTOM, &a[1][0], &a[1][1]);
	make_pocket(t, w, 0, U, 0, 0, U, &sp->corner, 1, BL_RAIL_BOTTOM, BL_RAIL_RIGHT, &a[2][0], &a[2][1]);
	make_pocket(t, w, h, 0, U, -U, 0, &sp->corner, 1, BL_RAIL_RIGHT, BL_RAIL_TOP, &a[3][0], &a[3][1]);
	make_pocket(t, w / 2, h, -U, 0, -U, 0, &sp->side, 0, BL_RAIL_TOP, BL_RAIL_TOP, &a[4][0], &a[4][1]);
	make_pocket(t, 0, h, -U, 0, 0, -U, &sp->corner, 1, BL_RAIL_TOP, BL_RAIL_LEFT, &a[5][0], &a[5][1]);

	/* the six noses, each from one pocket's outgoing jaw to the next one's incoming jaw */
	add_seg(t, a[0][1].tex, a[0][1].tey, a[1][0].tex, a[1][0].tey, BL_RAIL_BOTTOM);
	add_seg(t, a[1][1].tex, a[1][1].tey, a[2][0].tex, a[2][0].tey, BL_RAIL_BOTTOM);
	add_seg(t, a[2][1].tex, a[2][1].tey, a[3][0].tex, a[3][0].tey, BL_RAIL_RIGHT);
	add_seg(t, a[3][1].tex, a[3][1].tey, a[4][0].tex, a[4][0].tey, BL_RAIL_TOP);
	add_seg(t, a[4][1].tex, a[4][1].tey, a[5][0].tex, a[5][0].tey, BL_RAIL_TOP);
	add_seg(t, a[5][1].tex, a[5][1].tey, a[0][0].tex, a[0][0].tey, BL_RAIL_LEFT);
}

int bl_table_build(bl_table_t *t, int kind)
{
	const table_spec_t *sp;
	bl_consts_t *k;
	int32_t c, s;
	bl_q16 r, nose;

	if (kind < 0 || kind >= BL_TABLE_COUNT)
		return 0;
	sp = &specs[kind];
	*t = (bl_table_t){ 0 };
	t->name = sp->name;
	t->kind = kind;
	t->w = BL_MM10(sp->w10);
	t->h = BL_MM10(sp->h10);
	t->rail_width = BL_MM(sp->rail_width);

	k = &t->k;
	r = (bl_q16)(((int64_t)radius_100[kind] * 65536) / 100);
	k->r = r;
	k->g = BL_MM(9810);
	k->mu_slide = (bl_q16)((int64_t)sp->mu_slide * 65536 / 10000);
	k->mu_roll = (bl_q16)((int64_t)sp->mu_roll * 65536 / 10000);
	/* rad/s^2 times the radius is the surface speed lost per second */
	k->spin_decel = (bl_q16)((int64_t)r * sp->spin_rate10 / 10);
	k->e_ball = (bl_q16)((int64_t)sp->e_ball * 65536 / 1000);
	k->e_cush = (bl_q16)((int64_t)sp->e_cush * 65536 / 1000);
	k->mu_cush = (bl_q16)((int64_t)sp->mu_cush * 65536 / 1000);
	/* the nose is above the centre: sin = h / R - 1 */
	nose = (bl_q16)((int64_t)2 * r * sp->nose_pct10 / 1000);
	s = (int32_t)(((int64_t)(nose - r) << 30) / r);
	c = (int32_t)bl_isqrt64((uint64_t)((int64_t)BL_UNIT * BL_UNIT - (int64_t)s * s));
	k->cush_sin = s;
	k->cush_cos = c;
	k->ball_cue_mass = (bl_q16)((int64_t)sp->ball_g10 * 65536 / (sp->cue_g * 10));
	k->ball_tip_mass = (bl_q16)((int64_t)sp->ball_g10 * 65536 / sp->tip_g10);
	k->max_speed = BL_MM(sp->max_speed);
	k->hertz = sp->hertz;

	if (sp->has_pockets) {
		build_pockets(t, sp);
	} else {
		add_seg(t, 0, 0, t->w, 0, BL_RAIL_BOTTOM);
		add_seg(t, t->w, 0, t->w, t->h, BL_RAIL_RIGHT);
		add_seg(t, t->w, t->h, 0, t->h, BL_RAIL_TOP);
		add_seg(t, 0, t->h, 0, 0, BL_RAIL_LEFT);
	}

	switch (kind) {
	case BL_TABLE_SNOOKER:
		t->head_x = BL_MM(737);         /* the baulk line, 29 in */
		t->d_r = BL_MM(292);            /* the D, 11.5 in */
		break;
	case BL_TABLE_CAROM:
		break;
	default:
		t->head_x = t->w / 4;
		t->foot_x = t->w - t->w / 4;
		break;
	}
	return 1;
}
