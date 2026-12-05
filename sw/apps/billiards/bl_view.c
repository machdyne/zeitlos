/*
 * Zeitlos billiards -- the picture. See bl_view.h.
 */

#include <stdio.h>
#include <string.h>

#include "bl_view.h"

/* -- colours -- */

/* RGB444: the 16 roles; the 64-colour shades are made from them */
static const uint16_t base_pool[16] = {
	0x000, 0x1a5, 0x073, 0x631, 0xffe, 0xfd1, 0x24d, 0xd22,
	0x72a, 0xf72, 0x062, 0x712, 0xeee, 0xdef, 0x223, 0xdb5,
};
static const uint16_t base_snooker[16] = {
	0x000, 0x1a4, 0x072, 0x521, 0xffe, 0xfd1, 0x24d, 0xd22,
	0xf9b, 0xf72, 0x062, 0x832, 0xeee, 0xdef, 0x223, 0xdb5,
};

static uint16_t pal[2][64];
static bool pal_made;

static uint16_t mix(uint16_t a, uint16_t b, int t)     /* t/8 of the way from a to b */
{
	int r = (((a >> 8) & 15) * (8 - t) + ((b >> 8) & 15) * t) / 8;
	int g = (((a >> 4) & 15) * (8 - t) + ((b >> 4) & 15) * t) / 8;
	int bl = ((a & 15) * (8 - t) + (b & 15) * t) / 8;

	return (uint16_t)(r << 8 | g << 4 | bl);
}

const uint16_t *bl_palette_for(int table)
{
	int k, i;

	if (!pal_made) {
		for (k = 0; k < 2; k++) {
			const uint16_t *b = k ? base_snooker : base_pool;

			for (i = 0; i < 16; i++) {
				pal[k][i] = b[i];
				pal[k][16 + i] = mix(b[i], 0x000, 3);   /* the shadow */
				pal[k][32 + i] = mix(b[i], 0xfff, 4);   /* the highlight */
				pal[k][48 + i] = b[i];
			}
			pal[k][16 + BL_C_WHITE] = 0xbbb;
			pal[k][32 + BL_C_BLACK] = 0x777;
		}
		pal_made = true;
	}
	return pal[table == BL_TABLE_SNOOKER];
}

/*
 * Black and white: each role an 8x8 ink, MSB leftmost, a set bit lit.
 * The cloth is white with a faint weave, so the balls stand out on it;
 * the rails are dark. Solids, the snooker colours and the reds are
 * told apart by their patterns; the stripes by their white band.
 */
const uint8_t bl_inks[16][8] = {
	[BL_C_BLACK]   = { 0, 0, 0, 0, 0, 0, 0, 0 },
	[BL_C_CLOTH]   = { 0xff, 0xff, 0xff, 0xf7, 0xff, 0xff, 0xff, 0x7f },
	[BL_C_CUSHION] = { 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55 },
	[BL_C_WOOD]    = { 0x88, 0x00, 0x22, 0x00, 0x88, 0x00, 0x22, 0x00 },
	[BL_C_WHITE]   = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
	[BL_C_YELLOW]  = { 0xff, 0xdd, 0xff, 0x77, 0xff, 0xdd, 0xff, 0x77 },
	[BL_C_BLUE]    = { 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa, 0x55, 0xaa },
	[BL_C_RED]     = { 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00 },
	[BL_C_PURPLE]  = { 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa },
	[BL_C_ORANGE]  = { 0xee, 0xbb, 0xee, 0xbb, 0xee, 0xbb, 0xee, 0xbb },
	[BL_C_GREEN]   = { 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 },
	[BL_C_MAROON]  = { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01 },
	[BL_C_TEXT]    = { 0, 0, 0, 0, 0, 0, 0, 0 },
	[BL_C_AIM]     = { 0, 0, 0, 0, 0, 0, 0, 0 },
	[BL_C_PANEL]   = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
	[BL_C_GOLD]    = { 0, 0, 0, 0, 0, 0, 0, 0 },
};

/* digits 3x5 for the numbers on the balls, LSB leftmost */
static const uint8_t digit3x5[10][5] = {
	{ 7, 5, 5, 5, 7 }, { 2, 3, 2, 2, 7 }, { 7, 4, 7, 1, 7 }, { 7, 4, 6, 4, 7 }, { 5, 5, 7, 4, 4 },
	{ 7, 1, 7, 4, 7 }, { 7, 1, 7, 5, 7 }, { 7, 4, 4, 2, 2 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 4, 7 },
};

static uint32_t hash(uint32_t h, uint32_t v)
{
	return (h ^ v) * 16777619u;
}

/* -- geometry -- */

void bl_view_to_px(const bl_xf_t *xf, bl_q16 x, bl_q16 y, int32_t *px, int32_t *py)
{
	*px = xf->ox + (int32_t)(((int64_t)x * xf->s) >> 16);
	*py = xf->oy - (int32_t)(((int64_t)y * xf->s) >> 16);
}

static int rnd(int32_t q16)
{
	return (q16 + 32768) >> 16;
}

void bl_view_to_table(const bl_view_t *v, int x, int y, bl_q16 *tx, bl_q16 *ty)
{
	int64_t X = ((int64_t)x << 16) + 32768 - v->xf.ox, Y = v->xf.oy - (((int64_t)y << 16) + 32768);

	*tx = (bl_q16)((X << 16) / v->xf.s);
	*ty = (bl_q16)((Y << 16) / v->xf.s);
}

static bool vis(const bl_canvas_t *cv, int x, int y, int w, int h)
{
	return x < cv->cx1 && y < cv->cy1 && x + w > cv->cx0 && y + h > cv->cy0;
}

/* the clip narrowed to (x, y, w, h) and to the transform's area; restored by unclip() */
typedef struct { int x0, y0, x1, y1; } clip_t;

static clip_t narrow(bl_canvas_t *cv, int x, int y, int w, int h)
{
	clip_t o = { cv->cx0, cv->cy0, cv->cx1, cv->cy1 };

	if (x > cv->cx0) cv->cx0 = x;
	if (y > cv->cy0) cv->cy0 = y;
	if (x + w < cv->cx1) cv->cx1 = x + w;
	if (y + h < cv->cy1) cv->cy1 = y + h;
	if (cv->cx1 < cv->cx0) cv->cx1 = cv->cx0;
	if (cv->cy1 < cv->cy0) cv->cy1 = cv->cy0;
	return o;
}

static void unclip(bl_canvas_t *cv, clip_t o)
{
	cv->cx0 = o.x0;
	cv->cy0 = o.y0;
	cv->cx1 = o.x1;
	cv->cy1 = o.y1;
}

static void rect_mm(bl_canvas_t *cv, const bl_xf_t *xf, bl_q16 x0, bl_q16 y0, bl_q16 x1, bl_q16 y1, int c)
{
	int32_t ax, ay, bx, by;
	int X0, Y0, X1, Y1;

	bl_view_to_px(xf, x0, y1, &ax, &ay);
	bl_view_to_px(xf, x1, y0, &bx, &by);
	X0 = rnd(ax);
	Y0 = rnd(ay);
	X1 = rnd(bx);
	Y1 = rnd(by);
	if (vis(cv, X0, Y0, X1 - X0, Y1 - Y0))
		bl_cv_fill(cv, X0, Y0, X1 - X0, Y1 - Y0, c);
}

/* a disc of diameter d pixels centred on table point (x, y) */
static void disc_px(bl_canvas_t *cv, const bl_xf_t *xf, bl_q16 x, bl_q16 y, int d, int c, bool ring)
{
	int32_t cx, cy;
	int tx, ty;

	bl_view_to_px(xf, x, y, &cx, &cy);
	tx = (cx - d * 32768 + 32768) >> 16;
	ty = (cy - d * 32768 + 32768) >> 16;
	if (!vis(cv, tx, ty, d, d))
		return;
	if (ring)
		bl_cv_ring(cv, tx, ty, d, c);
	else
		bl_cv_disc(cv, tx, ty, d, c);
}

static int px_of(const bl_xf_t *xf, bl_q16 mm)
{
	int d = (int)((((int64_t)mm * xf->s) >> 16) + 32768) >> 16;

	return d < 1 ? 1 : d;
}

/* a convex polygon in table millimetres */
static void poly_mm(bl_canvas_t *cv, const bl_xf_t *xf, const bl_q16 *xs, const bl_q16 *ys, int n, int c)
{
	int32_t X[8], Y[8], miny, maxy, minx, maxx;
	int i, row, r0, r1;

	for (i = 0; i < n; i++)
		bl_view_to_px(xf, xs[i], ys[i], &X[i], &Y[i]);
	miny = maxy = Y[0];
	minx = maxx = X[0];
	for (i = 1; i < n; i++) {
		if (Y[i] < miny) miny = Y[i];
		if (Y[i] > maxy) maxy = Y[i];
		if (X[i] < minx) minx = X[i];
		if (X[i] > maxx) maxx = X[i];
	}
	if (!vis(cv, minx >> 16, miny >> 16, ((maxx - minx) >> 16) + 2, ((maxy - miny) >> 16) + 2))
		return;
	r0 = (miny + 32767) >> 16;      /* rows whose centres are inside */
	r1 = (maxy - 32768) >> 16;
	if (r0 < cv->cy0) r0 = cv->cy0;
	if (r1 >= cv->cy1) r1 = cv->cy1 - 1;
	for (row = r0; row <= r1; row++) {
		int32_t yc = (row << 16) + 32768, xl = 0x7fffffff, xr = -0x7fffffff;
		int a, b;

		for (i = 0; i < n; i++) {
			int j = (i + 1) % n;
			int32_t ya = Y[i], yb = Y[j], xa = X[i], xb = X[j], xx;

			if ((yc < ya) == (yc < yb))
				continue;
			xx = xa + (int32_t)(((int64_t)(yc - ya) * (xb - xa)) / (yb - ya));
			if (xx < xl) xl = xx;
			if (xx > xr) xr = xx;
		}
		if (xl > xr)
			continue;
		a = (xl + 32767) >> 16;
		b = (xr - 32768) >> 16;
		if (b >= a)
			bl_cv_fill(cv, a, row, b - a + 1, 1, c);
	}
}

static void line_mm(bl_canvas_t *cv, const bl_xf_t *xf, const bl_ov_t *o)
{
	int32_t ax, ay, bx, by;
	int x0, y0, x1, y1, t, minx, miny, maxx, maxy;

	bl_view_to_px(xf, o->x0, o->y0, &ax, &ay);
	bl_view_to_px(xf, o->x1, o->y1, &bx, &by);
	x0 = rnd(ax);
	y0 = rnd(ay);
	x1 = rnd(bx);
	y1 = rnd(by);
	minx = x0 < x1 ? x0 : x1;
	maxx = x0 < x1 ? x1 : x0;
	miny = y0 < y1 ? y0 : y1;
	maxy = y0 < y1 ? y1 : y0;
	if (!vis(cv, minx - 2, miny - 2, maxx - minx + 5, maxy - miny + 5))
		return;
	for (t = 0; t < o->thick; t++) {
		/* thicker: the same line again a pixel across its major axis */
		int ox = 0, oy = 0;

		if (t) {
			if ((maxx - minx) >= (maxy - miny))
				oy = (t & 1) ? 1 : -1;
			else
				ox = (t & 1) ? 1 : -1;
			if (t > 2) {
				ox *= 2;
				oy *= 2;
			}
		}
		bl_cv_line(cv, x0 + ox, y0 + oy, x1 + ox, y1 + oy, o->colour, o->on, o->off);
	}
}

/* the pixel rectangle of table rectangle (x0, y0)-(x1, y1), as rect_mm() fills it */
static void px_rect(const bl_xf_t *xf, bl_q16 x0, bl_q16 y0, bl_q16 x1, bl_q16 y1, int *r)
{
	int32_t ax, ay, bx, by;

	bl_view_to_px(xf, x0, y1, &ax, &ay);
	bl_view_to_px(xf, x1, y0, &bx, &by);
	r[0] = rnd(ax);
	r[1] = rnd(ay);
	r[2] = rnd(bx);
	r[3] = rnd(by);
}

static bool inside(const bl_canvas_t *cv, const int *r)
{
	return cv->cx0 >= r[0] && cv->cy0 >= r[1] && cv->cx1 <= r[2] && cv->cy1 <= r[3];
}

static bool meets(const bl_canvas_t *cv, const int *r)
{
	return cv->cx0 < r[2] && cv->cy0 < r[3] && cv->cx1 > r[0] && cv->cy1 > r[1];
}

static void sights(const bl_table_t *t, bl_q16 *xs, bl_q16 *ys, int *n);

/* the fixed parts' pixels, for the table's own transform */
static void cache_fixed(bl_view_t *v)
{
	const bl_table_t *t = v->t;
	bl_q16 rw = t->rail_width, cw = BL_MM(45);
	bl_q16 xs[24], ys[24];
	int k;

	px_rect(&v->xf, -rw, -rw, t->w + rw, t->h + rw, v->wood);
	px_rect(&v->xf, -cw, -cw, t->w + cw, t->h + cw, v->cush);
	px_rect(&v->xf, 0, 0, t->w, t->h, v->cloth);
	for (k = 0; k < t->npockets; k++) {
		const bl_pocket_t *pk = &t->pocket[k];
		bl_q16 m = pk->r + BL_MM(8) + pk->flen + BL_MM(10);

		px_rect(&v->xf, pk->x - m, pk->y - m, pk->x + m, pk->y + m, v->pock[k]);
		v->pock[k][0] -= 2;
		v->pock[k][1] -= 2;
		v->pock[k][2] += 2;
		v->pock[k][3] += 2;
	}
	sights(t, xs, ys, &v->nsight);
	v->sight_d = px_of(&v->xf, BL_MM(12));
	if (v->sight_d < 2)
		v->sight_d = 2;
	for (k = 0; k < v->nsight; k++) {
		int32_t px, py;

		bl_view_to_px(&v->xf, xs[k], ys[k], &px, &py);
		v->sight[k][0] = (int16_t)((px - v->sight_d * 32768 + 32768) >> 16);
		v->sight[k][1] = (int16_t)((py - v->sight_d * 32768 + 32768) >> 16);
	}
}

/* -- layout -- */

static void loupe_place(bl_view_t *v, const bl_play_t *p);

void bl_view_layout(bl_view_t *v, const bl_play_t *p, int w, int h, bool screen, int planes)
{
	const bl_table_t *t = &p->tab;
	int64_t ow = t->w + 2 * t->rail_width, oh = t->h + 2 * t->rail_width;
	int32_t s1, s2, s;
	int lines, fh, tw, th;

	memset(v, 0, sizeof(*v));
	v->item = v->lists[0];
	v->next = v->lists[1];
	v->w = w;
	v->h = h;
	v->screen = screen;
	v->planes = planes;
	v->t = t;
	v->font = screen || w < 480 ? &z_font_5x8 : &z_font_6x12;
	fh = v->font->h;

	/* the panel: three lines of text, and room for the spin's ball */
	lines = 3;
	v->ph = lines * (fh + 2) + 6;
	if (v->ph < 30)
		v->ph = 30;
	s1 = (int32_t)(((int64_t)w << 32) / ow);
	s2 = (int32_t)(((int64_t)(h - v->ph) << 32) / oh);
	s = s1 < s2 ? s1 : s2;
	if (s < 1)
		s = 1;
	v->xf.s = s;
	tw = (int)((ow * s) >> 32);
	th = (int)((oh * s) >> 32);
	v->tx0 = (w - tw) / 2;
	v->ty0 = 0;
	v->tx1 = v->tx0 + tw;
	v->ty1 = th;
	v->xf.ox = (v->tx0 << 16) + (int32_t)(((int64_t)t->rail_width * s) >> 16);
	v->xf.oy = (int32_t)(((int64_t)(t->h + t->rail_width) * s) >> 16);
	v->xf.d = px_of(&v->xf, 2 * t->k.r);
	if (v->xf.d < 4)
		v->xf.d = 4;
	v->xf.x0 = v->tx0;
	v->xf.y0 = v->ty0;
	v->xf.x1 = v->tx1;
	v->xf.y1 = v->ty1;
	/* the panel takes what the table leaves */
	v->py = th;
	v->ph = h - th;
	v->spin_d = v->ph - 8;
	if (v->spin_d > 48)
		v->spin_d = 48;
	if (v->spin_d < 12)
		v->spin_d = 12;
	v->spin_x = w - v->spin_d - 6;
	v->spin_y = v->py + (v->ph - v->spin_d) / 2;
	v->pow_w = screen ? 60 : w / 6;
	v->pow_h = 5;
	v->pow_x = v->spin_x - v->pow_w - 10;
	v->pow_y = v->py + 4 + fh + 4;
	v->lsz = screen ? 76 : (th / 2 > 150 ? 150 : th / 2);
	v->all = true;
	cache_fixed(v);
	loupe_place(v, p);
}

/* -- the overlays: aim, ghost, the cue, the ball in hand -- */

static void ov_add(bl_view_t *v, int kind, int colour, int on, int off, int thick,
	bl_q16 x0, bl_q16 y0, bl_q16 x1, bl_q16 y1)
{
	bl_ov_t *o;

	if (v->nov >= BL_OVS)
		return;
	o = &v->ov[v->nov++];
	o->kind = (uint8_t)kind;
	o->colour = (uint8_t)colour;
	o->on = (uint8_t)on;
	o->off = (uint8_t)off;
	o->thick = (uint8_t)thick;
	o->x0 = x0;
	o->y0 = y0;
	o->x1 = x1;
	o->y1 = y1;
}

enum { OV_LINE, OV_RING };

/* a line in pieces of about 24 pixels, each its own rectangle to redraw */
static void ov_line(bl_view_t *v, int colour, int on, int off, int thick,
	bl_q16 x0, bl_q16 y0, bl_q16 x1, bl_q16 y1)
{
	bl_q16 len = bl_hypot(x1 - x0, y1 - y0), piece;
	int n, k;

	piece = (bl_q16)(((int64_t)24 << 32) / v->xf.s);   /* 24 px in mm (Q16) */
	if (piece < BL_MM(1))
		piece = BL_MM(1);
	n = (int)(len / piece) + 1;
	if (n > 24)
		n = 24;
	for (k = 0; k < n; k++)
		ov_add(v, OV_LINE, colour, on, off, thick,
			x0 + (bl_q16)((int64_t)(x1 - x0) * k / n), y0 + (bl_q16)((int64_t)(y1 - y0) * k / n),
			x0 + (bl_q16)((int64_t)(x1 - x0) * (k + 1) / n), y0 + (bl_q16)((int64_t)(y1 - y0) * (k + 1) / n));
}

static void overlays(bl_view_t *v, const bl_play_t *p)
{
	const bl_table_t *t = &p->tab;
	const bl_aim_t *a = &p->ac;
	bl_q16 R = t->k.r, cx = p->dx[0], cy = p->dy[0];
	int32_t ux, uy;
	int thin = 1, dot = v->screen ? 1 : 2, gap = v->screen ? 2 : 3;

	v->nov = 0;
	/* nothing to aim at: a rack over, a choice to make, the cue ball down */
	if (p->doff & 1u || ((p->g.over || p->g.choice) && p->state != BL_ST_RUN))
		return;
	bl_cossin(p->aim, &ux, &uy);

	if (p->state == BL_ST_PLACE) {
		/* the ball in hand, ringed; the line it must stay behind */
		ov_add(v, OV_RING, BL_C_AIM, 0, 0, 1, cx, cy, v->xf.d + 4, 0);
		if (p->g.in_kitchen && p->g.table != BL_TABLE_SNOOKER)
			ov_line(v, BL_C_AIM, 1, 3, 1, t->head_x, 0, t->head_x, t->h);
		return;
	}
	if (p->state == BL_ST_AIM && !p->g.choice && !p->g.safety && p->call_pocket >= 0 && p->call_ball >= 0 &&
	    bl_game_needs_call(&p->g, &p->live)) {
		/* the called pocket (8-ball): a white ring, two pixels thick, in a
		 * dark one -- to show over the pocket, the wood and the cloth, in
		 * colour or not */
		const bl_pocket_t *pk = &t->pocket[p->call_pocket];
		int d = px_of(&v->xf, 2 * pk->r) + 2;

		d |= 1;
		ov_add(v, OV_RING, BL_C_WHITE, 0, 0, 1, pk->x, pk->y, d, 0);
		ov_add(v, OV_RING, BL_C_WHITE, 0, 0, 1, pk->x, pk->y, d + 2, 0);
		ov_add(v, OV_RING, BL_C_BLACK, 0, 0, 1, pk->x, pk->y, d + 4, 0);
	}
	if (p->state == BL_ST_AIM && a->hit != BL_AIM_NONE && !p->g.choice) {
		bl_q16 sx = cx + bl_mulu(R, ux), sy = cy + bl_mulu(R, uy);

		ov_line(v, BL_C_AIM, dot, gap, thin, sx, sy, a->gx, a->gy);
		if (a->hit == BL_AIM_BALL && p->aids != BL_AIDS_PRO) {
			bl_q16 lim = p->aids == BL_AIDS_FULL ? BL_MM(5000) : BL_MM(150);
			bl_q16 ex = a->oex, ey = a->oey, l = bl_hypot(ex - a->ox, ey - a->oy);

			ov_add(v, OV_RING, BL_C_AIM, 0, 0, 1, a->gx, a->gy, v->xf.d, 0);
			if (l > lim) {
				ex = a->ox + bl_muldiv(ex - a->ox, lim, l);
				ey = a->oy + bl_muldiv(ey - a->oy, lim, l);
			}
			ov_line(v, BL_C_AIM, dot, gap, thin, a->ox, a->oy, ex, ey);
			if (p->aids == BL_AIDS_FULL && (a->tx || a->ty)) {
				bl_q16 tex = a->tex, tey = a->tey;

				l = bl_hypot(tex - a->gx, tey - a->gy);
				lim = BL_MM(300);
				if (l > lim) {
					tex = a->gx + bl_muldiv(tex - a->gx, lim, l);
					tey = a->gy + bl_muldiv(tey - a->gy, lim, l);
				}
				ov_line(v, BL_C_AIM, 1, 4, thin, a->gx, a->gy, tex, tey);
			}
		}
	}
	if (p->state == BL_ST_AIM || (p->state == BL_ST_RUN && p->stroke > 0)) {
		/* the cue: back from the ball by the stroke's draw, or coming through */
		int pull = p->state == BL_ST_AIM ? (p->pull ? p->pull : 120) : p->stroke * 1000 / BL_STROKE;
		bl_q16 back = R + BL_MM(3) + (bl_q16)((int64_t)BL_MM(160) * pull / BL_POWER_MAX);
		bl_q16 len = BL_MM(700);

		if (p->state == BL_ST_RUN && p->replaying)
			return;
		ov_line(v, BL_C_GOLD, 0, 0, v->screen ? 2 : 3,
			cx - bl_mulu(back, ux), cy - bl_mulu(back, uy),
			cx - bl_mulu(back + len, ux), cy - bl_mulu(back + len, uy));
	}
}

static void draw_ov(bl_canvas_t *cv, const bl_xf_t *xf, const bl_ov_t *o, int dscale)
{
	if (o->kind == OV_RING) {
		int d = (int)o->x1 * dscale;

		disc_px(cv, xf, o->x0, o->y0, d, o->colour, true);
	} else {
		line_mm(cv, xf, o);
	}
}

/* the rectangle an overlay covers, under the table's transform */
static void ov_rect(const bl_view_t *v, const bl_ov_t *o, bl_item_t *it)
{
	int32_t ax, ay, bx, by;
	int x0, y0, x1, y1, m;

	if (o->kind == OV_RING) {
		int d = (int)o->x1;

		bl_view_to_px(&v->xf, o->x0, o->y0, &ax, &ay);
		it->x = (int16_t)(((ax - d * 32768 + 32768) >> 16) - 1);
		it->y = (int16_t)(((ay - d * 32768 + 32768) >> 16) - 1);
		it->w = it->h = (int16_t)(d + 2);
		return;
	}
	bl_view_to_px(&v->xf, o->x0, o->y0, &ax, &ay);
	bl_view_to_px(&v->xf, o->x1, o->y1, &bx, &by);
	x0 = rnd(ax);
	y0 = rnd(ay);
	x1 = rnd(bx);
	y1 = rnd(by);
	m = 3;
	it->x = (int16_t)((x0 < x1 ? x0 : x1) - m);
	it->y = (int16_t)((y0 < y1 ? y0 : y1) - m);
	it->w = (int16_t)((x0 < x1 ? x1 - x0 : x0 - x1) + 2 * m + 1);
	it->h = (int16_t)((y0 < y1 ? y1 - y0 : y0 - y1) + 2 * m + 1);
}

/* -- the loupe -- */

/* the loupe's place: the corner of the cloth furthest from what it shows */
static void loupe_place(bl_view_t *v, const bl_play_t *p)
{
	bl_q16 fx, fy;
	int32_t px, py, cx, cy, m;
	int x0, y0, x1, y1;
	int mag = v->screen ? 3 : 2;

	v->loupe_on = false;
	if (p->state == BL_ST_RUN || p->doff & 1u || ((p->g.over || p->g.choice) && !p->loupe_at))
		return;
	if (!(v->screen ? p->loupe : p->loupe_desk) && !p->loupe_at)
		return;
	if (p->loupe_at) {
		fx = p->lx;
		fy = p->ly;
	} else if (p->state == BL_ST_PLACE || p->ac.hit == BL_AIM_NONE) {
		fx = p->dx[0];
		fy = p->dy[0];
	} else {
		fx = p->ac.gx;
		fy = p->ac.gy;
	}
	if (v->lsz < 40)
		return;
	bl_view_to_px(&v->xf, fx, fy, &px, &py);
	bl_view_to_px(&v->xf, 0, p->tab.h, &cx, &cy);
	x0 = rnd(cx) + 3;
	y0 = rnd(cy) + 3;
	bl_view_to_px(&v->xf, p->tab.w, 0, &cx, &cy);
	x1 = rnd(cx) - 3 - v->lsz;
	y1 = rnd(cy) - 3 - v->lsz;
	{
		/*
		 * The place that hides least -- a corner, or the middle of
		 * the top or bottom cushion: never what it shows or the cue
		 * ball, then as few balls as it can, then the one furthest
		 * from what it shows.
		 */
		int k, best = -1, bxs[6], bys[6];
		int64_t best_score = 0;

		bxs[0] = x0; bys[0] = y0;
		bxs[1] = x1; bys[1] = y0;
		bxs[2] = x0; bys[2] = y1;
		bxs[3] = x1; bys[3] = y1;
		bxs[4] = (x0 + x1) / 2; bys[4] = y0;
		bxs[5] = (x0 + x1) / 2; bys[5] = y1;
		for (k = 0; k < 6; k++) {
			int bx = bxs[k], by = bys[k], i;
			int64_t score = 0, dx, dy;

			for (i = 0; i < p->g.n && i < BL_MAX_BALLS; i++) {
				int32_t qx, qy;

				if (p->doff & (1u << i))
					continue;
				bl_view_to_px(&v->xf, p->dx[i], p->dy[i], &qx, &qy);
				qx >>= 16;
				qy >>= 16;
				if (qx >= bx - 4 && qx < bx + v->lsz + 4 && qy >= by - 4 && qy < by + v->lsz + 4)
					score += i == 0 ? 100000 : 1000;
			}
			if ((px >> 16) >= bx - 8 && (px >> 16) < bx + v->lsz + 8 &&
			    (py >> 16) >= by - 8 && (py >> 16) < by + v->lsz + 8)
				score += 100000;
			dx = (px >> 16) - (bx + v->lsz / 2);
			dy = (py >> 16) - (by + v->lsz / 2);
			score -= (dx * dx + dy * dy) >> 8;
			if (best < 0 || score < best_score) {
				best = k;
				best_score = score;
			}
		}
		v->lx = bxs[best];
		v->ly = bys[best];
	}
	v->loupe_on = true;

	/* mag times the table's scale, the point in the middle */
	v->lxf.s = v->xf.s * mag;
	m = v->lsz / 2;
	v->lxf.ox = ((v->lx + m) << 16) - (int32_t)(((int64_t)fx * v->lxf.s) >> 16);
	v->lxf.oy = ((v->ly + m) << 16) + (int32_t)(((int64_t)fy * v->lxf.s) >> 16);
	v->lxf.d = px_of(&v->lxf, 2 * p->tab.k.r);
	v->lxf.x0 = v->lx + 1;
	v->lxf.y0 = v->ly + 1;
	v->lxf.x1 = v->lx + v->lsz - 1;
	v->lxf.y1 = v->ly + v->lsz - 1;
}

/* -- drawing -- */

/* the sights on the rails: eighths of the length, quarters of the width (not snooker's) */
static void sights(const bl_table_t *t, bl_q16 *xs, bl_q16 *ys, int *n)
{
	bl_q16 m = (t->rail_width + BL_MM(45)) / 2;
	int k;

	*n = 0;
	if (t->kind == BL_TABLE_SNOOKER)
		return;
	for (k = 1; k < 8; k++) {
		if (k == 4 && t->npockets)
			continue;
		xs[*n] = t->w * k / 8;
		ys[(*n)++] = -m;
		xs[*n] = t->w * k / 8;
		ys[(*n)++] = t->h + m;
	}
	for (k = 1; k < 4; k++) {
		xs[*n] = -m;
		ys[(*n)++] = t->h * k / 4;
		xs[*n] = t->w + m;
		ys[(*n)++] = t->h * k / 4;
	}
}

static void draw_pocket(bl_canvas_t *cv, const bl_xf_t *xf, const bl_pocket_t *pk)
{
	bl_q16 xs[4], ys[4];

	disc_px(cv, xf, pk->x, pk->y, px_of(xf, pk->r * 2 + BL_MM(8)), BL_C_BLACK, false);
	xs[0] = pk->jx[0];
	ys[0] = pk->jy[0];
	xs[1] = pk->jx[0] + bl_mulu(pk->flen, pk->fx[0]);
	ys[1] = pk->jy[0] + bl_mulu(pk->flen, pk->fy[0]);
	xs[2] = pk->jx[1] + bl_mulu(pk->flen, pk->fx[1]);
	ys[2] = pk->jy[1] + bl_mulu(pk->flen, pk->fy[1]);
	xs[3] = pk->jx[1];
	ys[3] = pk->jy[1];
	poly_mm(cv, xf, xs, ys, 4, BL_C_BLACK);
}

/*
 * The table under a transform. Under the table's own (`fixed` is the
 * view, whose pixel rectangles were worked out at layout), a rectangle
 * on the cloth is one fill: the wood, the rubber and the sights round
 * it are not drawn only to be covered, and a pocket is drawn only near
 * one. The loupe's transform draws everything.
 */
static void draw_table(bl_canvas_t *cv, const bl_xf_t *xf, const bl_play_t *p, const bl_view_t *fixed)
{
	const bl_table_t *t = &p->tab;
	bl_q16 rw = t->rail_width, cw = BL_MM(45), W = t->w, H = t->h;
	int k;

	if (fixed) {
		if (!inside(cv, fixed->cush))
			bl_cv_fill(cv, fixed->wood[0], fixed->wood[1], fixed->wood[2] - fixed->wood[0],
				fixed->wood[3] - fixed->wood[1], BL_C_WOOD);
		if (!inside(cv, fixed->cloth) && meets(cv, fixed->cush))
			bl_cv_fill(cv, fixed->cush[0], fixed->cush[1], fixed->cush[2] - fixed->cush[0],
				fixed->cush[3] - fixed->cush[1], BL_C_CUSHION);
		if (meets(cv, fixed->cloth))
			bl_cv_fill(cv, fixed->cloth[0], fixed->cloth[1], fixed->cloth[2] - fixed->cloth[0],
				fixed->cloth[3] - fixed->cloth[1], BL_C_CLOTH);
		for (k = 0; k < t->npockets; k++)
			if (meets(cv, fixed->pock[k]))
				draw_pocket(cv, xf, &t->pocket[k]);
		if (!inside(cv, fixed->cloth))
			for (k = 0; k < fixed->nsight; k++)
				if (vis(cv, fixed->sight[k][0], fixed->sight[k][1], fixed->sight_d, fixed->sight_d))
					bl_cv_disc(cv, fixed->sight[k][0], fixed->sight[k][1], fixed->sight_d, BL_C_WHITE);
	} else {
		bl_q16 xs[24], ys[24];
		int n, d = px_of(xf, BL_MM(12));

		rect_mm(cv, xf, -rw, -rw, W + rw, H + rw, BL_C_WOOD);
		rect_mm(cv, xf, -cw, -cw, W + cw, H + cw, BL_C_CUSHION);
		rect_mm(cv, xf, 0, 0, W, H, BL_C_CLOTH);
		for (k = 0; k < t->npockets; k++)
			draw_pocket(cv, xf, &t->pocket[k]);
		sights(t, xs, ys, &n);
		if (d < 2)
			d = 2;
		for (k = 0; k < n; k++)
			disc_px(cv, xf, xs[k], ys[k], d, BL_C_WHITE, false);
	}

	/* the markings on the cloth */
	if (t->kind == BL_TABLE_SNOOKER) {
		bl_q16 sx[6], sy[6];
		bl_ov_t o;
		int i, steps = 24;

		memset(&o, 0, sizeof(o));
		o.kind = OV_LINE;
		o.colour = BL_C_TEXT;
		o.thick = 1;
		o.x0 = o.x1 = t->head_x;
		o.y0 = 0;
		o.y1 = H;
		line_mm(cv, xf, &o);
		/* the D: a half circle behind the baulk line */
		for (i = 0; i < steps; i++) {
			int32_t c0, s0, c1, s1;

			bl_cossin((bl_angle)(0x40000000u + (uint32_t)i * (0x80000000u / steps)), &c0, &s0);
			bl_cossin((bl_angle)(0x40000000u + (uint32_t)(i + 1) * (0x80000000u / steps)), &c1, &s1);
			o.x0 = t->head_x + bl_mulu(t->d_r, c0);
			o.y0 = H / 2 + bl_mulu(t->d_r, s0);
			o.x1 = t->head_x + bl_mulu(t->d_r, c1);
			o.y1 = H / 2 + bl_mulu(t->d_r, s1);
			line_mm(cv, xf, &o);
		}
		bl_snooker_spots(t, sx, sy);
		for (i = 0; i < 6; i++)
			disc_px(cv, xf, sx[i], sy[i], 2, BL_C_TEXT, false);
	} else if (t->foot_x) {
		disc_px(cv, xf, t->foot_x, H / 2, 2, BL_C_CUSHION, false);
		disc_px(cv, xf, t->head_x, H / 2, 2, BL_C_CUSHION, false);
	}
}

static void draw_ball(bl_canvas_t *cv, const bl_xf_t *xf, const bl_play_t *p, int i, bool colour, bool rich,
	const bl_view_t *fixed)
{
	const bl_ballid_t *id = &p->g.id[i];
	int32_t cx, cy;
	int d = xf->d, tx, ty, c = id->colour, body = id->stripe ? BL_C_WHITE : c;

	if (fixed) {
		/* where list_items() put it this frame */
		tx = fixed->btx[i];
		ty = fixed->bty[i];
	} else {
		bl_view_to_px(xf, p->dx[i], p->dy[i], &cx, &cy);
		tx = (cx - d * 32768 + 32768) >> 16;
		ty = (cy - d * 32768 + 32768) >> 16;
	}
	if (!vis(cv, tx, ty, d, d))
		return;
	if (d < 5) {
		bl_cv_disc(cv, tx, ty, d, body == BL_C_WHITE && !colour ? BL_C_WHITE : c);
		if (!colour && body == BL_C_WHITE)
			bl_cv_ring(cv, tx, ty, d, BL_C_BLACK);
		return;
	}
	bl_cv_disc(cv, tx, ty, d, BL_C_BLACK);
	if (rich) {
		/* the shadow's crescent low on the right, then the body */
		bl_cv_disc(cv, tx + 1, ty + 1, d - 2, BL_C_DARK(body));
		bl_cv_disc(cv, tx + 1, ty + 1, d - 3, body);
	} else {
		bl_cv_disc(cv, tx + 1, ty + 1, d - 2, body);
	}
	if (id->stripe) {
		/* the colour's band across the middle */
		int band = (d - 2) / 4;
		clip_t o = narrow(cv, tx, ty + 1 + band, d, d - 2 - 2 * band);

		bl_cv_disc(cv, tx + 1, ty + 1, d - 2, c);
		unclip(cv, o);
	}
	if (d >= 11 && id->kind != BL_K_CUE && id->kind != BL_K_RED && id->kind != BL_K_COLOUR &&
	    id->kind != BL_K_OBJECT) {
		/* the number, on a white spot */
		int sd = d / 2 + 1, n = id->num, nw = n > 9 ? 7 : 3, r, x0;

		bl_cv_disc(cv, tx + (d - sd) / 2, ty + (d - sd) / 2, sd, BL_C_WHITE);
		x0 = tx + (d - nw) / 2;
		for (r = 0; r < 5; r++) {
			uint32_t bits = n > 9 ? (uint32_t)(digit3x5[n / 10][r] | digit3x5[n % 10][r] << 4) : digit3x5[n][r];

			bl_cv_row(cv, x0, ty + (d - 5) / 2 + r, bits, nw, BL_C_BLACK);
		}
	} else if (colour && d >= 6) {
		/* a glint */
		int g = d >= 10 ? 2 : 1;

		bl_cv_fill(cv, tx + d / 3 - (g - 1), ty + d / 3 - (g - 1), g, g,
			rich ? BL_C_LIGHT(body) : (body == BL_C_WHITE ? BL_C_AIM : BL_C_WHITE));
	}
}

/* the scene under a transform: the table, the balls, the overlays */
static void draw_scene(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, const bl_xf_t *xf, int dscale)
{
	clip_t o = narrow(cv, xf->x0, xf->y0, xf->x1 - xf->x0, xf->y1 - xf->y0);
	bool colour = cv->planes > 0, rich = cv->planes >= 6;
	int i;

	if (cv->cx1 > cv->cx0 && cv->cy1 > cv->cy0) {
		const bl_view_t *fixed = xf == &v->xf ? v : NULL;

		draw_table(cv, xf, p, fixed);
		for (i = 0; i < p->g.n && i < BL_MAX_BALLS; i++)
			if (!(p->doff & (1u << i)))
				draw_ball(cv, xf, p, i, colour, rich, fixed);
		for (i = 0; i < v->nov; i++)
			draw_ov(cv, xf, &v->ov[i], dscale);
	}
	unclip(cv, o);
}

static void text_at(bl_canvas_t *cv, const bl_view_t *v, int x, int y, const char *s, int c)
{
	bl_cv_text(cv, x, y, s, c, v->font);
}

/* the first line: who is at the table, their groups or the ball on, the score */
/* a seat's name: P1, P2, or the computer with its level */
static const char *seat(const bl_play_t *p, int k, char *buf)
{
	if (!p->who[k]) {
		buf[0] = 'P';
		buf[1] = (char)('1' + k);
		buf[2] = 0;
	} else if (p->who[k ^ 1]) {
		/* both the computer: C1, C2 */
		buf[0] = 'C';
		buf[1] = (char)('1' + k);
		buf[2] = 0;
	} else {
		buf[0] = 'C';
		buf[1] = 'P';
		buf[2] = 'U';
		buf[3] = (char)('0' + p->who[k]);
		buf[4] = 0;
	}
	return buf;
}

static void panel_players(const bl_play_t *p, char *l1, int n)
{
	const bl_game_t *g = &p->g;
	char sc[2][8], to[16], nm[2][8];
	int k;

	if (g->game == BL_GAME_PRACTICE) {
		snprintf(l1, (size_t)n, "%s  shots %d  down %d", p->tab.name, g->shots, g->potted);
		return;
	}
	for (k = 0; k < 2; k++)
		snprintf(sc[k], sizeof(sc[k]), g->o.race > 1 ? " %d" : "", g->score[k]);
	snprintf(to, sizeof(to), g->o.race > 1 ? "  to %d" : "", g->o.race);
	if (g->game == BL_GAME_8BALL) {
		snprintf(l1, (size_t)n, "%s%s %s%s  %s%s %s%s%s", g->turn == 0 && !g->over ? ">" : " ", seat(p, 0, nm[0]),
			bl_group_name(g->group[0]), sc[0], g->turn == 1 && !g->over ? ">" : " ", seat(p, 1, nm[1]),
			bl_group_name(g->group[1]), sc[1], to);
	} else {
		int low = bl_game_lowest(g, &p->live);

		snprintf(l1, (size_t)n, "%s%s%s  %s%s%s%s   on the %d", g->turn == 0 && !g->over ? ">" : " ",
			seat(p, 0, nm[0]), sc[0], g->turn == 1 && !g->over ? ">" : " ", seat(p, 1, nm[1]), sc[1], to,
			low > 0 ? g->id[low].num : 9);
	}
}

/* the third line, aiming: what the shooter has declared, and how to change it */
static const char *panel_hint(const bl_view_t *v, const bl_play_t *p, char *buf, int n)
{
	const bl_game_t *g = &p->g;

	if (p->state == BL_ST_RUN)
		return "Space: to the end";
	if (bl_play_ai_turn(p)) {
		if (g->over)
			return "Next rack ...";
		if (p->ai_phase == BL_AIP_THINK || p->ai_phase == BL_AIP_IDLE)
			return v->screen ? "Computer thinking  Space" : "The computer is thinking -- Space hurries it";
		return v->screen ? "Computer to shoot  Space" : "The computer to shoot -- Space";
	}
	if (g->over)
		return g->match_over || g->game == BL_GAME_PRACTICE ? "N: new match" : "Space: next rack";
	if (p->state == BL_ST_AIM && g->game == BL_GAME_8BALL && !g->breaking) {
		if (g->safety)
			return v->screen ? "Safety  (P: no)" : "Safety -- P: no safety";
		if (bl_game_needs_call(g, &p->live) && p->call_ball > 0 && p->call_pocket >= 0) {
			snprintf(buf, (size_t)n, v->screen ? "Call: the %d, ringed  K P" : "Call: the %d, ringed -- K another, P safety",
				g->id[p->call_ball].num);
			return buf;
		}
	}
	if (p->state == BL_ST_AIM && g->game == BL_GAME_9BALL && g->may_push)
		return g->push ? (v->screen ? "Push out  (P: no)" : "Push out -- P: no push") :
			(v->screen ? "P: push out  Space shoots" : "P: push out   Space shoots   F1 help");
	return v->screen ? "Space shoots  F1 help" : "Space shoots   R replay   F1 help";
}

static void draw_panel(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv)
{
	const bl_game_t *g = &p->g;
	char l1[80], hb[80];
	const char *l2;
	int fh = v->font->h, fw = v->font->w, x = 4, y = v->py + 3, k;
	clip_t o = narrow(cv, 0, v->py, v->w, v->ph);

	v->nopt = 0;
	if (cv->cx1 <= cv->cx0 || cv->cy1 <= cv->cy0) {
		unclip(cv, o);
		return;
	}
	bl_cv_fill(cv, 0, v->py, v->w, v->ph, BL_C_PANEL);
	bl_cv_fill(cv, 0, v->py, v->w, 1, BL_C_TEXT);

	panel_players(p, l1, sizeof(l1));
	if (p->state == BL_ST_PLACE && !g->choice && !g->over)
		l2 = g->in_kitchen ? (g->breaking ? (v->screen ? "The break: behind the line" :
			"The break: the cue ball behind the line") : "Ball in hand, behind the line") :
			(v->screen ? "Ball in hand: click or Enter" : "Ball in hand: move it, click or Enter");
	else if (p->state == BL_ST_RUN)
		l2 = p->replaying ? "Replay" : "";
	else
		l2 = strcmp(g->msg, "Practice") ? g->msg : "Practice: R replays, U undoes";
	text_at(cv, v, x, y, l1, BL_C_TEXT);
	text_at(cv, v, x, y + fh + 2, l2, BL_C_TEXT);

	if (g->choice && p->state != BL_ST_RUN) {
		/* the options, numbered; the one picked drawn inverted */
		int ox = x, oy = y + 2 * (fh + 2);

		v->opt_y = oy - 1;
		v->opt_h = fh + 2;
		for (k = 0; k < g->nopts && k < 3; k++) {
			char s[32];
			int w;

			snprintf(s, sizeof(s), "%d %s", k + 1, bl_option_name(g->opt[k]));
			w = (int)strlen(s) * fw + 4;
			v->opt_x[k] = ox;
			v->opt_w[k] = w;
			if (k == p->opt_sel) {
				bl_cv_fill(cv, ox, oy - 1, w, fh + 2, BL_C_TEXT);
				text_at(cv, v, ox + 2, oy, s, BL_C_PANEL);
			} else {
				text_at(cv, v, ox + 2, oy, s, BL_C_TEXT);
			}
			ox += w + fw;
		}
		v->nopt = k;
	} else {
		text_at(cv, v, x, y + 2 * (fh + 2), panel_hint(v, p, hb, sizeof(hb)), BL_C_TEXT);
	}

	/* the power: a bar; and the cue's elevation under it */
	{
		int pw = p->pull ? p->pull : p->power, fill = (v->pow_w - 2) * pw / BL_POWER_MAX;
		char e[16];

		text_at(cv, v, v->pow_x, v->py + 3, "Power", BL_C_TEXT);
		bl_cv_fill(cv, v->pow_x, v->pow_y, v->pow_w, v->pow_h, BL_C_TEXT);
		bl_cv_fill(cv, v->pow_x + 1, v->pow_y + 1, v->pow_w - 2, v->pow_h - 2, BL_C_PANEL);
		if (fill > 0)
			bl_cv_fill(cv, v->pow_x + 1, v->pow_y + 1, fill, v->pow_h - 2, BL_C_GOLD);
		snprintf(e, sizeof(e), "Elev %d", p->elev);
		text_at(cv, v, v->pow_x, v->pow_y + v->pow_h + 3, e, BL_C_TEXT);
	}

	/* the spin: the cue ball, and where the tip meets it */
	{
		int d = v->spin_d, cx = v->spin_x + d / 2, cy = v->spin_y + d / 2, md = d / 5;
		int32_t r2 = (int32_t)(((int64_t)p->side * p->side + (int64_t)p->height * p->height) >> 16);
		int mx = cx + (int)(((int64_t)p->side * (d / 2)) >> 16) - md / 2;
		int my = cy - (int)(((int64_t)p->height * (d / 2)) >> 16) - md / 2;

		bl_cv_disc(cv, v->spin_x, v->spin_y, d, BL_C_TEXT);
		bl_cv_disc(cv, v->spin_x + 1, v->spin_y + 1, d - 2, BL_C_WHITE);
		/* the edge past which the tip slips */
		k = d * 55 / 100;
		if (!(k & 1) != !(d & 1))
			k++;
		bl_cv_ring(cv, v->spin_x + (d - k) / 2, v->spin_y + (d - k) / 2, k, BL_C_CUSHION);
		if (md < 3)
			md = 3;
		bl_cv_disc(cv, mx, my, md, r2 > BL_MISCUE_LIMIT2 ? BL_C_RED : BL_C_BLACK);
	}
	unclip(cv, o);
}

void bl_view_render(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, int x, int y, int w, int h)
{
	clip_t o = narrow(cv, x, y, w, h);

	if (cv->cx1 > cv->cx0 && cv->cy1 > cv->cy0) {
		/* round the table, where the canvas is wider than it */
		if (!inside(cv, v->wood))
			bl_cv_fill(cv, 0, 0, v->w, v->py, BL_C_PANEL);
		draw_scene(v, p, cv, &v->xf, 1);
		if (v->loupe_on && vis(cv, v->lx, v->ly, v->lsz, v->lsz)) {
			bl_cv_fill(cv, v->lx, v->ly, v->lsz, v->lsz, BL_C_BLACK);
			draw_scene(v, p, cv, &v->lxf, v->screen ? 3 : 2);
		}
		if (y + h > v->py)
			draw_panel(v, p, cv);
	}
	unclip(cv, o);
}

static void prepare(bl_view_t *v, const bl_play_t *p);

void bl_view_render_all(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv)
{
	/* drawn whole, perhaps with no update before it (wm's REDRAW): as the state is now */
	prepare(v, p);
	bl_view_render(v, p, cv, 0, 0, v->w, v->h);
}

/* -- what changed -- */

static void item(bl_view_t *v, int x, int y, int w, int h, uint32_t key)
{
	bl_item_t *it;

	if (v->nnext >= BL_ITEMS)
		return;
	it = &v->next[v->nnext++];
	it->x = (int16_t)x;
	it->y = (int16_t)y;
	it->w = (int16_t)w;
	it->h = (int16_t)h;
	it->key = key;
}

static uint32_t panel_key(const bl_view_t *v, const bl_play_t *p)
{
	uint32_t h = 2166136261u;
	const char *s;

	(void)v;
	h = hash(h, (uint32_t)p->power);
	h = hash(h, (uint32_t)p->pull);
	h = hash(h, (uint32_t)p->side);
	h = hash(h, (uint32_t)p->height);
	h = hash(h, (uint32_t)p->elev);
	h = hash(h, (uint32_t)p->state | (uint32_t)p->replaying << 4 | (uint32_t)p->g.turn << 8 |
		(uint32_t)p->g.over << 9 | (uint32_t)p->g.group[0] << 12 | (uint32_t)p->g.group[1] << 16);
	h = hash(h, (uint32_t)p->g.shots << 16 | (uint32_t)p->g.potted);
	h = hash(h, (uint32_t)p->g.choice | (uint32_t)p->opt_sel << 4 | (uint32_t)p->g.safety << 8 |
		(uint32_t)p->g.push << 9 | (uint32_t)p->g.may_push << 10 | (uint32_t)p->g.breaking << 11 |
		(uint32_t)p->g.in_kitchen << 12 | (uint32_t)p->g.match_over << 13 | (uint32_t)p->g.score[0] << 16 |
		(uint32_t)p->g.score[1] << 24);
	h = hash(h, (uint32_t)(p->call_ball + 1) | (uint32_t)(p->call_pocket + 1) << 8 | (uint32_t)p->g.o.race << 16);
	h = hash(h, (uint32_t)p->who[0] | (uint32_t)p->who[1] << 4 | (uint32_t)(p->ai_phase == BL_AIP_THINK) << 8 |
		(uint32_t)bl_play_ai_turn(p) << 9);
	for (s = p->g.msg; *s; s++)
		h = hash(h, (uint8_t)*s);
	return h;
}

/*
 * The list: one item a ball (an empty one for a ball that is down),
 * then the loupe and the panel, then the overlays. Balls, loupe and
 * panel are compared one by one; the overlays as a whole -- the aim
 * moves all of them at once anyway -- so when any differs, all of last
 * frame's and all of this frame's are redrawn.
 */
/* what is drawn this frame: the overlays, the loupe's place, every ball's pixels */
static void prepare(bl_view_t *v, const bl_play_t *p)
{
	int i, d = v->xf.d;

	overlays(v, p);
	loupe_place(v, p);
	for (i = 0; i < BL_MAX_BALLS && i < p->g.n; i++) {
		int32_t cx, cy;

		bl_view_to_px(&v->xf, p->dx[i], p->dy[i], &cx, &cy);
		v->btx[i] = (int16_t)((cx - d * 32768 + 32768) >> 16);
		v->bty[i] = (int16_t)((cy - d * 32768 + 32768) >> 16);
	}
}

static void list_items(bl_view_t *v, const bl_play_t *p)
{
	uint32_t all = 2166136261u;
	int i;

	v->nnext = 0;
	prepare(v, p);
	for (i = 0; i < BL_MAX_BALLS; i++) {
		int32_t cx, cy;
		int d = v->xf.d, tx, ty;

		if (i >= p->g.n || (p->doff & (1u << i))) {
			item(v, 0, 0, 0, 0, 0);
			continue;
		}
		(void)cx;
		(void)cy;
		tx = v->btx[i];
		ty = v->bty[i];
		{
			const bl_ballid_t *id = &p->g.id[i];
			uint32_t k = 1u | (uint32_t)id->num << 8 | (uint32_t)id->colour << 16 | (uint32_t)id->stripe << 24;

			item(v, tx, ty, d, d, k);
			/* the loupe shows them larger: any movement at all */
			all = hash(hash(hash(all, k), (uint32_t)p->dx[i]), (uint32_t)p->dy[i]);
		}
	}
	for (i = 0; i < v->nov; i++) {
		const bl_ov_t *o = &v->ov[i];

		all = hash(hash(hash(hash(hash(all, o->kind | o->colour << 8 | o->thick << 16 | o->on << 24),
			(uint32_t)o->x0), (uint32_t)o->y0), (uint32_t)o->x1), (uint32_t)o->y1);
	}
	all = hash(hash(all, p->doff), (uint32_t)p->g.table);
	v->ov_key = all;
	if (v->loupe_on)
		item(v, v->lx, v->ly, v->lsz, v->lsz,
			hash(hash(hash(all, (uint32_t)v->lxf.ox), (uint32_t)v->lxf.oy), (uint32_t)v->lxf.s));
	else
		item(v, 0, 0, 0, 0, 0);
	item(v, 0, v->py, v->w, v->ph, panel_key(v, p));
	for (i = 0; i < v->nov; i++) {
		bl_item_t it;
		const bl_ov_t *o = &v->ov[i];

		ov_rect(v, o, &it);
		item(v, it.x, it.y, it.w, it.h, (uint32_t)i);
	}
}

static int redraw(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, bl_show_fn show, const bl_item_t *it)
{
	int x = it->x, y = it->y, w = it->w, h = it->h;

	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > v->w) w = v->w - x;
	if (y + h > v->h) h = v->h - y;
	if (w <= 0 || h <= 0)
		return 0;
	bl_view_render(v, p, cv, x, y, w, h);
	show(x, y, w, h);
	return 1;
}

static bool same(const bl_item_t *a, const bl_item_t *b)
{
	return a->key == b->key && a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h;
}

#define FIXED (BL_MAX_BALLS + 2)        /* balls, the loupe, the panel */

int bl_view_update(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, bl_show_fn show)
{
	int i, n = 0;
	uint32_t old_key = v->ov_key_shown;

	list_items(v, p);
	if (v->all || v->nitem < FIXED) {
		bl_view_render_all(v, p, cv);
		show(0, 0, v->w, v->h);
		v->all = false;
		n = 1;
	} else {
		for (i = 0; i < FIXED; i++) {
			const bl_item_t *a = &v->item[i], *b = &v->next[i];

			if (same(a, b))
				continue;
			if (a->w > 0 && b->w > 0 && a->x < b->x + b->w && b->x < a->x + a->w &&
			    a->y < b->y + b->h && b->y < a->y + a->h) {
				/* a ball moved a little: the two places as one */
				bl_item_t u;
				int x1 = a->x + a->w > b->x + b->w ? a->x + a->w : b->x + b->w;
				int y1 = a->y + a->h > b->y + b->h ? a->y + a->h : b->y + b->h;

				u.x = a->x < b->x ? a->x : b->x;
				u.y = a->y < b->y ? a->y : b->y;
				u.w = (int16_t)(x1 - u.x);
				u.h = (int16_t)(y1 - u.y);
				n += redraw(v, p, cv, show, &u);
				continue;
			}
			n += redraw(v, p, cv, show, a);
			if (a->x != b->x || a->y != b->y || a->w != b->w || a->h != b->h)
				n += redraw(v, p, cv, show, b);
		}
		if (old_key != v->ov_key || v->nitem != v->nnext) {
			for (i = FIXED; i < v->nitem; i++)
				n += redraw(v, p, cv, show, &v->item[i]);
			for (i = FIXED; i < v->nnext; i++)
				n += redraw(v, p, cv, show, &v->next[i]);
		}
	}
	v->ov_key_shown = v->ov_key;
	{
		bl_item_t *t = v->item;

		v->item = v->next;
		v->next = t;
	}
	v->nitem = v->nnext;
	return n;
}

/* -- the pointer -- */

enum { DRAG_NONE, DRAG_STROKE, DRAG_SPIN, DRAG_POWER };

static bool in_spin(const bl_view_t *v, int x, int y)
{
	return x >= v->spin_x && x < v->spin_x + v->spin_d && y >= v->spin_y && y < v->spin_y + v->spin_d;
}

static bool in_power(const bl_view_t *v, int x, int y)
{
	return x >= v->pow_x - 2 && x < v->pow_x + v->pow_w + 2 && y >= v->pow_y - 3 && y < v->pow_y + v->pow_h + 3;
}

static void spin_at(const bl_view_t *v, bl_play_t *p, int x, int y)
{
	int r = v->spin_d / 2;

	if (r < 1)
		return;
	bl_play_set_tip(p, (bl_q16)(((x - (v->spin_x + r)) << 16) / r), (bl_q16)((((v->spin_y + r) - y) << 16) / r));
}

/* the pocket at a point of the table (within its fall circle and a ball more), or -1 */
static int pocket_at(const bl_view_t *v, const bl_play_t *p, bl_q16 x, bl_q16 y)
{
	int k;

	(void)v;
	for (k = 0; k < p->tab.npockets; k++) {
		const bl_pocket_t *pk = &p->tab.pocket[k];
		int64_t dx = x - pk->x, dy = y - pk->y, r = pk->r + p->tab.k.r;

		if (dx * dx + dy * dy <= r * r)
			return k;
	}
	return -1;
}

void bl_view_mouse(bl_view_t *v, bl_play_t *p, int x, int y, int buttons)
{
	bool left = buttons & 1, was_left = v->buttons & 1, right = (buttons & 2) != 0;
	bl_q16 tx, ty;
	bool moved = v->mseen && (x != v->mx || y != v->my);

	v->mx = (int16_t)x;
	v->my = (int16_t)y;
	v->mseen = true;
	bl_view_to_table(v, x, y, &tx, &ty);

	/* the right button: the loupe at the pointer, while it is held */
	if (right && y < v->py) {
		p->loupe_at = true;
		p->lx = tx;
		p->ly = ty;
	} else if (p->loupe_at && !right) {
		p->loupe_at = false;
	}

	if (p->state == BL_ST_RUN) {
		if (left && !was_left)
			bl_play_skip(p);
		v->drag = DRAG_NONE;
	} else if (bl_play_ai_turn(p)) {
		/* the computer's turn: a click hurries it, like Space */
		v->drag = DRAG_NONE;
		if (left && !was_left)
			bl_play_key(p, ' ', 0);
	} else if (p->g.choice) {
		/* a click on an option takes it */
		int k;

		v->drag = DRAG_NONE;
		if (left && !was_left && y >= v->opt_y && y < v->opt_y + v->opt_h)
			for (k = 0; k < v->nopt; k++)
				if (x >= v->opt_x[k] && x < v->opt_x[k] + v->opt_w[k]) {
					bl_play_choose(p, k);
					break;
				}
	} else if (p->g.over) {
		v->drag = DRAG_NONE;
		if (left && !was_left && y < v->py)
			bl_play_next_rack(p);
	} else if (p->state == BL_ST_PLACE) {
		if (y < v->py && moved)
			bl_play_hand_to(p, tx, ty);
		if (left && !was_left && y < v->py) {
			bl_play_hand_to(p, tx, ty);
			bl_play_hand_place(p);
		}
	} else if (left && !was_left) {
		if (in_spin(v, x, y)) {
			v->drag = DRAG_SPIN;
			spin_at(v, p, x, y);
		} else if (in_power(v, x, y)) {
			v->drag = DRAG_POWER;
		} else if (y < v->py && pocket_at(v, p, tx, ty) >= 0 && bl_game_needs_call(&p->g, &p->live)) {
			/* a click on a pocket calls it */
			bl_play_call_pocket(p, pocket_at(v, p, tx, ty));
		} else if (y < v->py) {
			v->drag = DRAG_STROKE;
			v->px0 = x;
			v->py0 = y;
			p->pull = 0;
		}
	} else if (left) {
		if (v->drag == DRAG_SPIN) {
			spin_at(v, p, x, y);
		} else if (v->drag == DRAG_STROKE) {
			/* drawn back: the distance moved against the aim, as power */
			int32_t ux, uy, along, full = v->screen ? 70 : 140;

			bl_cossin(p->aim, &ux, &uy);
			along = (int32_t)(((int64_t)(x - v->px0) * ux - (int64_t)(y - v->py0) * uy) >> 30);
			along = -along;
			p->pull = along <= 0 ? 0 : along >= full ? BL_POWER_MAX : along * BL_POWER_MAX / full;
			if (p->pull == 0)
				p->pull = 1;    /* stroke begun: the cue drawn back a hair */
		}
	} else if (was_left) {
		if (v->drag == DRAG_STROKE) {
			if (p->pull > BL_POWER_MAX / 40) {
				bl_play_set_power(p, p->pull);
				p->pull = 0;
				bl_play_shoot(p);
			} else {
				p->pull = 0;
			}
		}
		v->drag = DRAG_NONE;
	} else if (y < v->py && !right) {
		bl_play_aim_at(p, tx, ty);
	}
	if (v->drag == DRAG_POWER && left) {
		int pw = (x - v->pow_x) * BL_POWER_MAX / (v->pow_w > 0 ? v->pow_w : 1);

		bl_play_set_power(p, pw);
	}
	v->buttons = (uint8_t)buttons;
}

void bl_view_wheel(bl_play_t *p, int notches, bool fine)
{
	/* a notch: a tenth of a degree, or a hundredth */
	bl_play_turn(p, notches * (fine ? 119305 : 1193046));
}
