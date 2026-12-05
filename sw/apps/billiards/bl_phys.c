/*
 * Zeitlos billiards -- the physics. See bl_phys.h and
 * docs/billiards_physics.md.
 *
 * Masses cancel everywhere: every ball on a table weighs the same, so
 * impulses are written per unit mass (as changes of velocity), and the
 * moment of inertia is the solid sphere's 2/5 m R^2. Spin is kept as
 * the surface speed u = R omega, which makes the 2/5 and 5/2 factors
 * plain ratios and puts spin and velocity in the same units.
 *
 * The contact point with the cloth is at -R z. Its velocity is
 *
 *     v + omega x (-R z) = (vx - uy, vy + ux)
 *
 * and a ball rolls when that is zero.
 */

#include "bl_phys.h"

#define EPS_GAP     64          /* 1 um: closer than this and closing is a contact */
#define EPS_V       3277        /* 0.05 mm/s: slower than this has stopped */
#define DT_FLOOR    16          /* 1 us: the shortest safe step */
#define STEP_LIMIT  400000      /* per bl_advance(): beyond this, a bug; stop the table */

/* -- small vector helpers -- */

static inline int32_t dotu(int32_t ax, int32_t ay, int32_t ux, int32_t uy)
{
	/* a . u, u a Q30 unit vector; the result in a's units */
	return (int32_t)(((int64_t)ax * ux + (int64_t)ay * uy + (1 << 29)) >> 30);
}

static inline int translating(const bl_ball_t *b)
{
	return b->state == BL_SLIDE || b->state == BL_ROLL;
}

static inline int on_table(const bl_ball_t *b)
{
	return b->state != BL_OFF;
}

static void record(bl_sim_t *s, int type, int a, int b, bl_q16 speed)
{
	bl_event_t *e;
	bl_event_t tmp;

	if (s->nev < BL_MAX_EVENTS) {
		e = &s->ev[s->nev++];
	} else {
		s->ev_lost++;
		e = &tmp;
	}
	e->t = s->t;
	e->type = (uint8_t)type;
	e->a = (uint8_t)a;
	e->b = (uint8_t)b;
	e->pad = 0;
	e->speed = speed;
	if (s->hook)
		s->hook(s->hook_user, s, e);
}

/* (x, y) / len as a Q30 unit vector, len = |(x, y)| > 0 already known */
static inline void unit_of(int32_t x, int32_t y, int32_t len, int32_t *ux, int32_t *uy)
{
	*ux = (int32_t)(((int64_t)x << 30) / len);
	*uy = (int32_t)(((int64_t)y << 30) / len);
}

/* -- the states -- */

/*
 * End a slide that has (all but) run out: the little slip left is
 * taken away as the cloth's friction would take it -- the velocity
 * changes by 2/7 of it and the spin by 5/7, so the energy only falls --
 * and the spin is then exactly the rolling spin of the velocity.
 */
static void roll_now(bl_ball_t *b)
{
	int32_t sx = b->vx - b->uy, sy = b->vy + b->ux;

	b->vx -= sx * 2 / 7;
	b->vy -= sy * 2 / 7;
	b->ux = -b->vy;
	b->uy = b->vx;
}

/* time for something changing at rate to cover amount, from now; both > 0 */
static bl_time time_for(bl_sim_t *s, bl_q16 amount, bl_q16 rate)
{
	int64_t t = ((int64_t)amount << 24) / rate;

	if (t > (int64_t)BL_NEVER - s->t - 1)
		return BL_NEVER;
	return s->t + (bl_time)t;
}

/*
 * Work out ball i's state from its velocity and spin, and the constant
 * accelerations of that state.
 */
static void set_motion(bl_sim_t *s, bl_ball_t *b)
{
	int32_t sx, sy, slip, speed, nx, ny;
	bl_q16 sd = s->tab->k.spin_decel;
	int was = b->state;

	if (b->state == BL_OFF)
		return;
	b->ax = b->ay = b->aux = b->auy = b->auz = 0;
	b->t_move = b->t_spin = BL_NEVER;

	sx = b->vx - b->uy;
	sy = b->vy + b->ux;
	slip = bl_hypot(sx, sy);
	speed = bl_hypot(b->vx, b->vy);

	if (slip > EPS_V) {
		/*
		 * Sliding: friction mu_s m g against the slip. On the
		 * spin, the torque of that force about the centre:
		 *   du/dt = 5/2 mu_s g (-sy, sx) / |s|
		 * so the slip shrinks at 7/2 mu_s g and the ball rolls
		 * after |s| / (7/2 mu_s g).
		 */
		b->state = BL_SLIDE;
		unit_of(sx, sy, slip, &nx, &ny);
		b->ax = -bl_mulu(s->musg, nx);
		b->ay = -bl_mulu(s->musg, ny);
		b->aux = -bl_mulu(s->musg * 5 / 2, ny);
		b->auy = bl_mulu(s->musg * 5 / 2, nx);
		b->t_move = time_for(s, slip, s->musg / 2 * 7);
	} else if (speed > EPS_V) {
		b->state = BL_ROLL;
		roll_now(b);    /* moves v by under 2/7 EPS_V: still above EPS_V */
		speed = bl_hypot(b->vx, b->vy);
		unit_of(b->vx, b->vy, speed, &nx, &ny);
		b->ax = -bl_mulu(s->murg, nx);
		b->ay = -bl_mulu(s->murg, ny);
		b->aux = -b->ay;
		b->auy = b->ax;
		b->t_move = time_for(s, speed, s->murg);
	} else {
		b->vx = b->vy = 0;
		b->ux = b->uy = 0;
		b->state = bl_abs(b->uz) > EPS_V ? BL_SPIN : BL_REST;
	}
	if (bl_abs(b->uz) > EPS_V) {
		b->auz = b->uz > 0 ? -sd : sd;
		b->t_spin = time_for(s, bl_abs(b->uz), sd);
	} else {
		b->uz = 0;
		if (b->state == BL_SPIN)
			b->state = BL_REST;
	}

	if ((was == BL_REST) != (b->state == BL_REST)) {
		if (b->state == BL_REST) {
			s->moving--;
			record(s, BL_EV_STOP, (int)(b - s->b), BL_NONE, 0);
		} else {
			s->moving++;
		}
	}
}

static void move_ball(bl_ball_t *b, bl_time dt)
{
	int32_t d;

	if (b->state == BL_SLIDE || b->state == BL_ROLL) {
		d = bl_mult(b->ax, dt);
		b->x += bl_mult(b->vx, dt) + bl_mult(d, dt) / 2;
		b->vx += d;
		d = bl_mult(b->ay, dt);
		b->y += bl_mult(b->vy, dt) + bl_mult(d, dt) / 2;
		b->vy += d;
		b->ux += bl_mult(b->aux, dt);
		b->uy += bl_mult(b->auy, dt);
	}
	if (b->auz)
		b->uz += bl_mult(b->auz, dt);
}

void bl_ball_at(const bl_ball_t *b, bl_time dt, bl_q16 *x, bl_q16 *y)
{
	int32_t d;

	*x = b->x;
	*y = b->y;
	if (b->state == BL_SLIDE || b->state == BL_ROLL) {
		d = bl_mult(b->ax, dt);
		*x += bl_mult(b->vx, dt) + bl_mult(d, dt) / 2;
		d = bl_mult(b->ay, dt);
		*y += bl_mult(b->vy, dt) + bl_mult(d, dt) / 2;
	}
}

/* the end of a state, or of the vertical spin, at the present time */
static void transitions(bl_sim_t *s)
{
	int i;
	bl_ball_t *b;

	for (i = 0; i < s->n; i++) {
		b = &s->b[i];
		if (b->state == BL_OFF || b->state == BL_REST)
			continue;
		if (b->t_move <= s->t || b->t_spin <= s->t) {
			if (b->t_spin <= s->t)
				b->uz = 0;
			if (b->t_move <= s->t) {
				if (b->state == BL_SLIDE) {
					roll_now(b);    /* the slip has run out */
				} else if (b->state == BL_ROLL) {
					b->vx = b->vy = 0;
					b->ux = b->uy = 0;
				}
			}
			set_motion(s, b);
		}
	}
}

/* -- finding the next contact -- */

/*
 * The first t in (0, tmax] with g + r t + a t^2 / 2 <= 0, given g > 0;
 * -1 if there is none. g Q16 mm, r Q16 mm/s, a Q16 mm/s^2.
 *
 * Both roots are 2g / (-r -/+ sqrt(r^2 - 2ag)); the smaller positive
 * one is always 2g / (sqrt(disc) - r), which has no cancellation.
 */
static bl_time first_root(int32_t g, int32_t r, int32_t a, bl_time tmax)
{
	int64_t disc = (int64_t)r * r - 2 * (int64_t)a * g;
	int64_t den, t;

	if (disc < 0)
		return -1;
	den = (int64_t)bl_isqrt64((uint64_t)disc) - r;
	if (den <= 0)
		return -1;
	t = ((int64_t)2 * g << 24) / den;
	if (t > tmax)
		return -1;
	return (bl_time)t;
}

enum { HIT_NONE, HIT_NOW, HIT_LATER };

/*
 * When two things are touching (gap g <= EPS_GAP) but not closing, the
 * next contact is when the gap is back where it is now and closing:
 * r t + a t^2 / 2 = 0, t = -2r / a. Measuring from the gap as it is,
 * not from EPS_GAP, so that a ball pressed against a cushion by its
 * spin does not creep into it a little more on every bounce.
 */
static bl_time touching_root(int32_t r, int32_t a, bl_time tmax)
{
	int64_t t;

	if (a >= 0)
		return -1;
	t = ((int64_t)2 * r << 24) / -a;
	if (t < DT_FLOOR)
		t = DT_FLOOR;
	return t > tmax ? -1 : (bl_time)t;
}

/*
 * Ball b against a circle of radius D about (cx, cy) moving with
 * (cvx, cvy) and accelerating with (cax, cay): another ball (D = 2R),
 * a rounded point (D = R + rho) or a fall circle (D = its radius).
 *
 * With n the unit vector from b to the centre now, the gap is at least
 * its projection on n, which is exactly a quadratic in time:
 *
 *     |d(t)| - D  >=  n . d(t) - D  =  g + r t + alpha t^2 / 2
 *
 * so nothing touches before that quadratic's first root.
 */
static int circle_hit(bl_sim_t *s, const bl_ball_t *b, bl_q16 cx, bl_q16 cy,
	bl_q16 cvx, bl_q16 cvy, bl_q16 cax, bl_q16 cay, bl_q16 D, bl_time *dt)
{
	int32_t dx = cx - b->x, dy = cy - b->y, dist, g, r, al;
	int64_t rr, aa;
	bl_time t;

	dist = bl_hypot(dx, dy);
	if (dist == 0)
		return HIT_NONE;
	g = dist - D;
	rr = (int64_t)dx * (cvx - b->vx) + (int64_t)dy * (cvy - b->vy);
	r = (int32_t)(rr / dist);
	if (g <= EPS_GAP && r < 0) {
		*dt = 0;
		return HIT_NOW;
	}
	aa = (int64_t)dx * (cax - b->ax) + (int64_t)dy * (cay - b->ay);
	al = (int32_t)(aa / dist);
	s->solves++;
	t = g > EPS_GAP ? first_root(g, r, al, *dt) : touching_root(r, al, *dt);
	if (t < 0)
		return HIT_NONE;
	if (t < DT_FLOOR)
		t = DT_FLOOR;
	if (t >= *dt)
		return HIT_NONE;
	*dt = t;
	return HIT_LATER;
}

/*
 * Ball b against a straight cushion. The distance to the line is
 * exactly g + r t + a t^2 / 2 with every term along the normal, so the
 * root is the contact -- if the ball is then within the segment's
 * length. Past its ends the rounded points take over.
 */
static int seg_hit(bl_sim_t *s, const bl_ball_t *b, const bl_seg_t *sg, bl_time *dt)
{
	int32_t px = b->x - sg->x0, py = b->y - sg->y0, g, r, al, along;
	bl_q16 R = s->tab->k.r, x, y;
	bl_time t;

	g = dotu(px, py, sg->nx, sg->ny) - R;
	if (g < -R)
		return HIT_NONE;        /* behind it: a facing seen from the wrong side */
	r = dotu(b->vx, b->vy, sg->nx, sg->ny);
	along = dotu(px, py, sg->tx, sg->ty);
	if (g <= EPS_GAP && r < 0) {
		if (along < 0 || along > sg->len)
			return HIT_NONE;
		*dt = 0;
		return HIT_NOW;
	}
	al = dotu(b->ax, b->ay, sg->nx, sg->ny);
	s->solves++;
	t = g > EPS_GAP ? first_root(g, r, al, *dt) : touching_root(r, al, *dt);
	if (t < 0)
		return HIT_NONE;
	if (t < DT_FLOOR)
		t = DT_FLOOR;
	if (t >= *dt)
		return HIT_NONE;
	bl_ball_at(b, t, &x, &y);
	along = dotu(x - sg->x0, y - sg->y0, sg->tx, sg->ty);
	if (along < 0 || along > sg->len)
		return HIT_NONE;
	*dt = t;
	return HIT_LATER;
}

/* -- resolving a contact -- */

#define MIN_SEP EPS_V   /* after a contact, the two always part at least this fast */
#define V_SOFT  BL_MM(10)   /* slower into a cushion than this: pressed, not bounced */
#define V_JAM   BL_MM(1)    /* slower than this, touching something: at rest */

/* a ball crawling against something has stopped: wedged in the jaws, or between two balls */
static int settle(bl_ball_t *b)
{
	if (bl_abs(b->vx) + bl_abs(b->vy) >= V_JAM)
		return 0;
	b->vx = b->vy = 0;
	b->ux = b->uy = 0;
	return 1;
}

/* make sure (vx, vy) leaves along the unit normal n at MIN_SEP or more */
static void part(bl_q16 *vx, bl_q16 *vy, int32_t nx, int32_t ny, int32_t min)
{
	int32_t vn = dotu(*vx, *vy, nx, ny);

	if (vn < min) {
		*vx += bl_mulu(min - vn, nx);
		*vy += bl_mulu(min - vn, ny);
	}
}

/* ball-ball friction falls with the slip speed (Alciatore): 0.00995 + 0.108 e^(-1.088 v) */
static bl_q16 ball_friction(int32_t slip)
{
	return 652 + bl_mulq(7078, bl_expneg(bl_muldiv(slip, 1088, 1000000)));
}

/* the slip-limited friction of a contact with normal n, impulse f, between a and b */
static void contact_friction(bl_ball_t *a, bl_ball_t *b, int32_t nx, int32_t ny, int32_t f)
{
	int32_t wx, wy, wz, wn, slip, jt, sc, fx, fy, fz, dux, duy, duz;

	wx = (a->vx - b->vx) + bl_mulu(-(a->uz + b->uz), ny);
	wy = (a->vy - b->vy) + bl_mulu(a->uz + b->uz, nx);
	wz = bl_mulu(a->ux + b->ux, ny) - bl_mulu(a->uy + b->uy, nx);
	wn = dotu(wx, wy, nx, ny);
	wx -= bl_mulu(wn, nx);
	wy -= bl_mulu(wn, ny);
	slip = bl_norm3(wx, wy, wz);
	if (slip <= EPS_V)
		return;
	jt = bl_mulq(ball_friction(slip), f);
	if (jt > slip / 7)
		jt = slip / 7;
	sc = (int32_t)(((int64_t)jt << 30) / slip);
	fx = -bl_mulu(wx, sc);
	fy = -bl_mulu(wy, sc);
	fz = -bl_mulu(wz, sc);
	a->vx += fx;
	a->vy += fy;
	b->vx -= fx;
	b->vy -= fy;
	dux = bl_mulu(fz, ny) * 5 / 2;
	duy = -bl_mulu(fz, nx) * 5 / 2;
	duz = (bl_mulu(fy, nx) - bl_mulu(fx, ny)) * 5 / 2;
	a->ux += dux;
	a->uy += duy;
	a->uz += duz;
	b->ux += dux;
	b->uy += duy;
	b->uz += duz;
}

/*
 * Two balls meet. The normal impulse is the restitution's; the
 * tangential one is friction at the contact point, from its full 3D
 * slip -- the cut, side spin and top or back spin of both balls -- and
 * at most what stops the slip, which for two equal spheres is |slip|/7.
 * That is throw (cut- and spin-induced) and the spin one ball passes
 * to the other.
 */
static void collide_balls(bl_sim_t *s, int i, int j)
{
	bl_ball_t *a = &s->b[i], *b = &s->b[j];
	int32_t nx, ny, vn, jn;

	bl_unit(b->x - a->x, b->y - a->y, &nx, &ny);
	vn = dotu(a->vx - b->vx, a->vy - b->vy, nx, ny);
	s->contacts++;
	if (vn <= 0) {
		/* the search found them closing; to this rounding they are parting: no impulse */
		bl_q16 rx = b->vx - a->vx, ry = b->vy - a->vy, ox = rx, oy = ry;

		part(&rx, &ry, nx, ny, MIN_SEP);
		b->vx += (rx - ox) / 2;
		b->vy += (ry - oy) / 2;
		a->vx -= (rx - ox) - (rx - ox) / 2;
		a->vy -= (ry - oy) - (ry - oy) / 2;
		set_motion(s, a);
		set_motion(s, b);
		record(s, BL_EV_BALL, i, j, 0);
		return;
	}

	jn = bl_mulq((BL_ONE + s->tab->k.e_ball) / 2, vn);
	a->vx -= bl_mulu(jn, nx);
	a->vy -= bl_mulu(jn, ny);
	b->vx += bl_mulu(jn, nx);
	b->vy += bl_mulu(jn, ny);
	/* the normal impulse does not change the slip across the contact */
	contact_friction(a, b, nx, ny, jn);
	if (vn < V_JAM && settle(a) + settle(b) == 2) {
		set_motion(s, a);
		set_motion(s, b);
		record(s, BL_EV_BALL, i, j, vn);
		return;
	}

	/* b parts from a along n: in a's frame, b's relative velocity */
	{
		bl_q16 rx = b->vx - a->vx, ry = b->vy - a->vy, ox = rx, oy = ry;

		part(&rx, &ry, nx, ny, MIN_SEP);
		b->vx += (rx - ox) / 2;
		b->vy += (ry - oy) / 2;
		a->vx -= (rx - ox) - (rx - ox) / 2;
		a->vy -= (ry - oy) - (ry - oy) / 2;
	}
	set_motion(s, a);
	set_motion(s, b);
	record(s, BL_EV_BALL, i, j, vn);
}

/*
 * A ball meets a cushion whose normal (towards the playing side) is
 * (nx, ny). The nose is above the ball's centre, at angle theta, so
 * the impulse has a vertical part: Han's model (2005), solved for the
 * cases where the contact sticks and where it slides. In the cushion's
 * frame x' points into the cushion and z' is up.
 */
static void collide_cushion(bl_sim_t *s, int i, int32_t nx, int32_t ny, int rail)
{
	bl_ball_t *b = &s->b[i];
	const bl_consts_t *k = &s->tab->k;
	int32_t xx = -nx, xy = -ny, yx = ny, yy = -nx;    /* x' and y' = z x x' */
	int32_t vx, vy, ux, uy, uz, sx, sy, c, pze, slip, f, px, py, pz;
	int32_t sn = k->cush_sin, cs = k->cush_cos;

	s->contacts++;
	vx = dotu(b->vx, b->vy, xx, xy);
	if (vx < V_SOFT) {
		/*
		 * Pressed against the cushion rather than thrown off it: a
		 * ball barely reaching it, or a sliding ball whose spin curls
		 * it into the rail. Left to bounce, the second would do so
		 * ever faster for as long as it slides. Instead it loses its
		 * speed into the cushion, and the cushion's friction takes
		 * away the part of its spin that drives it in, so its slip --
		 * and the ball -- then run along the cushion. (A bounce at
		 * under 10 mm/s would come back a fraction of a millimetre.)
		 * Energy only falls.
		 */
		int32_t tx = -ny, ty = nx, ut = dotu(b->ux, b->uy, tx, ty), vn;

		b->ux -= bl_mulu(ut, tx);
		b->uy -= bl_mulu(ut, ty);
		vn = dotu(b->vx, b->vy, nx, ny);
		if (vn < 0) {
			b->vx -= bl_mulu(vn, nx);
			b->vy -= bl_mulu(vn, ny);
		}
		if (!settle(b))
			part(&b->vx, &b->vy, nx, ny, MIN_SEP);
		set_motion(s, b);
		{
			/* once per stay, however often it is pressed back */
			int e;

			for (e = s->nev - 1; e >= 0 && e >= s->nev - 8; e--) {
				const bl_event_t *ev = &s->ev[e];

				if (ev->a == i && ev->type == BL_EV_CUSHION && ev->b == rail)
					return;
				if (ev->a == i || (ev->type == BL_EV_BALL && ev->b == i))
					break;
			}
		}
		record(s, BL_EV_CUSHION, i, rail, vx > 0 ? vx : 0);
		return;
	}
	vy = dotu(b->vx, b->vy, yx, yy);
	ux = dotu(b->ux, b->uy, xx, xy);
	uy = dotu(b->ux, b->uy, yx, yy);
	uz = b->uz;

	sx = bl_mulu(vx, sn) + uy;
	sy = -vy - bl_mulu(uz, cs) + bl_mulu(ux, sn);
	c = bl_mulu(vx, cs);
	pze = bl_mulq(BL_ONE + k->e_cush, c);
	slip = bl_hypot(sx, sy);
	f = bl_mulq(k->mu_cush, pze);
	if ((int64_t)slip * 2 <= (int64_t)f * 7) {
		/* sticks: friction stops the slip */
		px = -bl_mulu(sx * 2 / 7, sn) - bl_mulu(pze, cs);
		py = sy * 2 / 7;
		pz = bl_mulu(sx * 2 / 7, cs) - bl_mulu(pze, sn);
	} else {
		int32_t fx = bl_muldiv(f, sx, slip), fy = bl_muldiv(f, sy, slip);

		px = -bl_mulu(fx, sn) - bl_mulu(pze, cs);
		py = fy;
		pz = bl_mulu(fx, cs) - bl_mulu(pze, sn);
	}
	vx += px;
	vy += py;
	ux += -bl_mulu(py, sn) * 5 / 2;
	uy += (bl_mulu(px, sn) - bl_mulu(pz, cs)) * 5 / 2;
	uz += bl_mulu(py, cs) * 5 / 2;

	b->vx = bl_mulu(vx, xx) + bl_mulu(vy, yx);
	b->vy = bl_mulu(vx, xy) + bl_mulu(vy, yy);
	b->ux = bl_mulu(ux, xx) + bl_mulu(uy, yx);
	b->uy = bl_mulu(ux, xy) + bl_mulu(uy, yy);
	b->uz = uz;
	part(&b->vx, &b->vy, nx, ny, MIN_SEP);
	set_motion(s, b);
	record(s, BL_EV_CUSHION, i, rail, c);
}

/*
 * -- three or more balls at once --
 *
 * Two balls meeting is the impulse above. But balls compress each
 * other: at break speed by about 0.7 mm, over some 270 us. In a rack
 * the gaps are far smaller than that, so every contact in it overlaps
 * every other in time, and the impulse spreads through the whole rack
 * instead of running down a line of balls as in a Newton's cradle.
 * Taking such contacts one pair at a time sends nearly all the energy
 * to the two back corners and leaves the rack shut.
 *
 * So when the balls meeting have a third within reach -- closer than
 * the compression this speed will cause -- the group is solved
 * together, as elastic spheres: Hertz's contact force, k d^1.5, with
 * Hunt and Crossley's damping for the restitution and the same
 * friction as above, stepped every 1.9 us until no two of them are
 * pressed together or closing within reach. Only the velocities and
 * spins are kept: the balls are put back where they started, so
 * nothing can be pushed into a ball outside the group, and the group's
 * millisecond is taken as an instant.
 */

#define CL_DT       64          /* 3.8 us: some 70 steps through a contact at break speed */
#define CL_MAX      (BL_SEC / 40)
#define CL_PAIRS    96

/* within this, at closing speed v, a third ball takes part: 0.05 mm + 0.1 mm per m/s */
static bl_q16 cluster_reach(int32_t v)
{
	return BL_MM(1) / 20 + v / 10000;
}

static int cluster_of(bl_sim_t *s, int i, int j, bl_q16 reach, uint8_t *mem)
{
	bl_q16 D = 2 * s->tab->k.r;
	int64_t lim = (int64_t)(D + reach) * (D + reach);
	int n = 2, m, k, q, in;

	mem[0] = (uint8_t)i;
	mem[1] = (uint8_t)j;
	for (m = 0; m < n; m++) {
		const bl_ball_t *a = &s->b[mem[m]];

		for (k = 0; k < s->n; k++) {
			const bl_ball_t *b = &s->b[k];
			int32_t dx = b->x - a->x, dy = b->y - a->y;

			if (!on_table(b) || bl_abs(dx) > D + reach || bl_abs(dy) > D + reach)
				continue;
			if ((int64_t)dx * dx + (int64_t)dy * dy > lim)
				continue;
			for (in = 0, q = 0; q < n; q++)
				in |= mem[q] == k;
			if (!in)
				mem[n++] = (uint8_t)k;
		}
	}
	return n;
}

/*
 * The compression of two balls whose centres are d apart, d^2 = d2
 * below D^2, without a square root: D - d = (D^2 - d^2) / (D + d),
 * and d = D - delta, so one step from delta0 = (D^2 - d^2) / 2D is
 * exact to (delta / 2D)^2 -- a few parts in 10^5 at break speed.
 * inv2d is 2^40 / 2D.
 */
static int32_t compression(int64_t D2, int64_t d2, int32_t inv2d)
{
	int64_t num = (D2 - d2) >> 16;
	int32_t d0 = (int32_t)((num * inv2d) >> 24);

	return d0 + (int32_t)((((int64_t)d0 * d0 >> 16) * inv2d) >> 24);
}

static void collide_cluster(bl_sim_t *s, const uint8_t *mem, int n, bl_q16 reach)
{
	const bl_consts_t *k = &s->tab->k;
	bl_q16 D = 2 * k->r;
	int64_t D2 = (int64_t)D * D, R2 = (int64_t)(D + reach) * (D + reach);
	int32_t inv2d = (int32_t)(((int64_t)1 << 40) / (2 * D));
	int32_t invd = (int32_t)(((int64_t)1 << 46) / D);
	bl_q16 px[BL_MAX_BALLS], py[BL_MAX_BALLS];
	uint8_t pa[CL_PAIRS], pb[CL_PAIRS];
	int32_t vmax[CL_PAIRS];
	bl_time first[CL_PAIRS];
	int np = 0, m, q, p, active;
	bl_time t;
	int32_t kstep = (int32_t)(((int64_t)k->hertz * CL_DT) >> 8);   /* Q16 mm/s per mm^1.5 */
	int32_t damp = 3 * (BL_ONE - k->e_ball) / 2;
	int64_t far = (int64_t)(D + 2 * reach + BL_MM(1)) * (D + 2 * reach + BL_MM(1));

	for (m = 0; m < n; m++) {
		px[m] = s->b[mem[m]].x;
		py[m] = s->b[mem[m]].y;
	}
	/* the pairs that can touch: within reach, and a little more for what moves */
	for (m = 0; m < n && np < CL_PAIRS; m++) {
		for (q = m + 1; q < n && np < CL_PAIRS; q++) {
			int32_t dx = px[q] - px[m], dy = py[q] - py[m];

			if ((int64_t)dx * dx + (int64_t)dy * dy > far)
				continue;
			pa[np] = (uint8_t)m;
			pb[np] = (uint8_t)q;
			vmax[np] = 0;
			first[np] = -1;
			np++;
		}
	}

	for (t = 0; t < CL_MAX; t += CL_DT) {
		active = 0;
		for (p = 0; p < np; p++) {
			bl_ball_t *a = &s->b[mem[pa[p]]], *b = &s->b[mem[pb[p]]];
			int32_t dx = px[pb[p]] - px[pa[p]], dy = py[pb[p]] - py[pa[p]];
			int32_t del, nx, ny, vn, root, d15, f, dod;
			int64_t d2;

			if (bl_abs(dx) > D + reach || bl_abs(dy) > D + reach)
				continue;
			d2 = (int64_t)dx * dx + (int64_t)dy * dy;
			if (d2 >= D2) {
				/* apart: still part of it while closing within reach */
				if (d2 < R2 && (int64_t)dx * (b->vx - a->vx) + (int64_t)dy * (b->vy - a->vy) < 0)
					active = 1;
				continue;
			}
			active = 1;
			del = compression(D2, d2, inv2d);
			/* n = d / (D - del) = d / D * (1 + del / D) */
			dod = (int32_t)(((int64_t)del * invd) >> 30);
			nx = (int32_t)(((int64_t)dx * invd) >> 16);
			ny = (int32_t)(((int64_t)dy * invd) >> 16);
			nx += bl_mulq(nx, dod);
			ny += bl_mulq(ny, dod);
			vn = dotu(a->vx - b->vx, a->vy - b->vy, nx, ny);
			if (first[p] < 0)
				first[p] = t;
			if (vn > vmax[p])
				vmax[p] = vn;
			/* sqrt(del) in Q15, in 32 bits: del is under 4 mm */
			root = (int32_t)bl_isqrt32((uint32_t)del << 14);
			d15 = (int32_t)(((int64_t)del * root) >> 15);
			f = (int32_t)(((int64_t)kstep * d15) >> 16);
			if (vmax[p] > EPS_V)
				f += bl_mulq(f, bl_muldiv(damp, vn, vmax[p]));
			if (f <= 0)
				continue;
			a->vx -= bl_mulu(f, nx);
			a->vy -= bl_mulu(f, ny);
			b->vx += bl_mulu(f, nx);
			b->vy += bl_mulu(f, ny);
			contact_friction(a, b, nx, ny, f);
		}
		if (!active)
			break;
		for (m = 0; m < n; m++) {
			px[m] += bl_mult(s->b[mem[m]].vx, CL_DT);
			py[m] += bl_mult(s->b[mem[m]].vy, CL_DT);
		}
	}
	s->contacts++;

	/* whatever still presses or closes, at the end, parts */
	for (p = 0; p < np; p++) {
		bl_ball_t *a = &s->b[mem[pa[p]]], *b = &s->b[mem[pb[p]]];
		int32_t nx, ny, dx = b->x - a->x, dy = b->y - a->y;

		if ((int64_t)dx * dx + (int64_t)dy * dy > (int64_t)(D + EPS_GAP * 4) * (D + EPS_GAP * 4))
			continue;
		bl_unit(dx, dy, &nx, &ny);
		{
			bl_q16 rx = b->vx - a->vx, ry = b->vy - a->vy, ox = rx, oy = ry;

			part(&rx, &ry, nx, ny, MIN_SEP);
			b->vx += (rx - ox) / 2;
			b->vy += (ry - oy) / 2;
			a->vx -= (rx - ox) - (rx - ox) / 2;
			a->vy -= (ry - oy) - (ry - oy) / 2;
		}
	}
	for (m = 0; m < n; m++) {
		settle(&s->b[mem[m]]);
		set_motion(s, &s->b[mem[m]]);
	}
	/* the contacts, in the order they began */
	for (;;) {
		int best = -1;

		for (p = 0; p < np; p++)
			if (first[p] >= 0 && (best < 0 || first[p] < first[best]))
				best = p;
		if (best < 0)
			break;
		record(s, BL_EV_BALL, mem[pa[best]], mem[pb[best]], vmax[best]);
		first[best] = -1;
	}
}

static void pot(bl_sim_t *s, int i, int pocket, int type)
{
	bl_ball_t *b = &s->b[i];

	if (b->state != BL_REST)
		s->moving--;
	b->state = BL_OFF;
	b->pocket = (uint8_t)pocket;
	b->vx = b->vy = b->ux = b->uy = b->uz = 0;
	b->ax = b->ay = b->aux = b->auy = b->auz = 0;
	b->t_move = b->t_spin = BL_NEVER;
	record(s, type, i, pocket, 0);
}

/* -- the step -- */

enum { EV_NONE, EV_BALL, EV_SEG, EV_CIRC, EV_POCKET };

/* how far b can go in dt, at most, by the L1 norm */
static int32_t reach(const bl_ball_t *b, bl_time dt)
{
	int64_t v = (int64_t)bl_abs(b->vx) + bl_abs(b->vy);
	int64_t a = (int64_t)bl_abs(b->ax) + bl_abs(b->ay);
	int64_t d = ((v * dt) >> 24) + ((((a * dt) >> 24) * dt) >> 25) + 2;

	return d > 0x3fffffff ? 0x3fffffff : (int32_t)d;
}

/* could b reach any part of the cushion or the pockets within d? */
static int near_cushion(const bl_sim_t *s, const bl_ball_t *b, int32_t d)
{
	const bl_table_t *t = s->tab;
	bl_q16 m = t->k.r + d, c = s->corner_reach + d;

	if (b->x - m <= 0 || b->x + m >= t->w || b->y - m <= 0 || b->y + m >= t->h)
		return 1;
	if (t->npockets == 0)
		return 0;
	/* near a corner: the pocket's mouth cuts across it */
	return (b->x - c <= 0 || b->x + c >= t->w) && (b->y - c <= 0 || b->y + c >= t->h);
}

int bl_advance(bl_sim_t *s, bl_time dt_total)
{
	const bl_table_t *tab = s->tab;
	bl_q16 R = tab->k.r, D = 2 * R;
	bl_time t_end, dt, tn;
	int32_t rch[BL_MAX_BALLS];
	int i, j, k, kind, ei, ej, hit, guard = 0;
	bl_ball_t *a, *b;

	if (dt_total <= 0)
		return s->moving;
	if ((int64_t)s->t + dt_total > BL_NEVER - 1)
		dt_total = BL_NEVER - 1 - s->t;
	t_end = s->t + dt_total;

	while (s->moving > 0 && s->t < t_end) {
		if (++guard > STEP_LIMIT) {
			/* never seen; if it is, stop everything rather than hang */
			s->stuck = 1;
			for (i = 0; i < s->n; i++) {
				if (on_table(&s->b[i])) {
					s->b[i].vx = s->b[i].vy = 0;
					s->b[i].ux = s->b[i].uy = s->b[i].uz = 0;
					set_motion(s, &s->b[i]);
				}
			}
			break;
		}
		s->steps++;
		dt = t_end - s->t;
		kind = EV_NONE;
		ei = ej = -1;

		/* the next change of state */
		for (i = 0; i < s->n; i++) {
			a = &s->b[i];
			if (a->state == BL_OFF || a->state == BL_REST)
				continue;
			tn = (a->t_move < a->t_spin ? a->t_move : a->t_spin) - s->t;
			if (tn < dt)
				dt = tn < 0 ? 0 : tn;
		}
		for (i = 0; i < s->n; i++)
			rch[i] = translating(&s->b[i]) ? reach(&s->b[i], dt) : 0;

		/* the next contact */
		for (i = 0; i < s->n; i++) {
			a = &s->b[i];
			if (!translating(a))
				continue;
			for (j = 0; j < s->n; j++) {
				b = &s->b[j];
				if (j == i || !on_table(b))
					continue;
				if (translating(b) && j < i)
					continue;       /* this pair was seen from b */
				/* both inside a box: cheap, and most pairs end here */
				if (bl_abs(b->x - a->x) - D > rch[i] + rch[j] ||
				    bl_abs(b->y - a->y) - D > rch[i] + rch[j])
					continue;
				s->pairs++;
				hit = circle_hit(s, a, b->x, b->y, b->vx, b->vy,
					translating(b) ? b->ax : 0, translating(b) ? b->ay : 0, D, &dt);
				if (hit != HIT_NONE) {
					kind = EV_BALL;
					ei = i;
					ej = j;
					if (hit == HIT_NOW)
						goto found;
				}
			}
			if (!near_cushion(s, a, rch[i]))
				continue;
			for (k = 0; k < tab->nsegs; k++) {
				hit = seg_hit(s, a, &tab->seg[k], &dt);
				if (hit != HIT_NONE) {
					kind = EV_SEG;
					ei = i;
					ej = k;
					if (hit == HIT_NOW)
						goto found;
				}
			}
			for (k = 0; k < tab->ncircs; k++) {
				const bl_circ_t *c = &tab->circ[k];

				if (bl_abs(c->x - a->x) > R + c->r + rch[i] || bl_abs(c->y - a->y) > R + c->r + rch[i])
					continue;
				hit = circle_hit(s, a, c->x, c->y, 0, 0, 0, 0, R + c->r, &dt);
				if (hit != HIT_NONE) {
					kind = EV_CIRC;
					ei = i;
					ej = k;
					if (hit == HIT_NOW)
						goto found;
				}
			}
			for (k = 0; k < tab->npockets; k++) {
				const bl_pocket_t *p = &tab->pocket[k];
				int32_t dx = a->x - p->x, dy = a->y - p->y;

				if (bl_abs(dx) > p->r + rch[i] || bl_abs(dy) > p->r + rch[i])
					continue;
				if ((int64_t)dx * dx + (int64_t)dy * dy <= (int64_t)p->r * p->r) {
					dt = 0;
					kind = EV_POCKET;
					ei = i;
					ej = k;
					goto found;
				}
				hit = circle_hit(s, a, p->x, p->y, 0, 0, 0, 0, p->r, &dt);
				if (hit == HIT_NOW) {
					kind = EV_POCKET;
					ei = i;
					ej = k;
					goto found;
				}
				if (hit == HIT_LATER) {
					kind = EV_POCKET;
					ei = i;
					ej = k;
				}
			}
		}
		/* nothing happens now: move everything to the next event */
		for (i = 0; i < s->n; i++)
			move_ball(&s->b[i], dt);
		s->t += dt;
		transitions(s);
		/* safety: a ball that has left the wood altogether */
		for (i = 0; i < s->n; i++) {
			a = &s->b[i];
			if (on_table(a) && (a->x < -tab->rail_width || a->x > tab->w + tab->rail_width ||
			    a->y < -tab->rail_width || a->y > tab->h + tab->rail_width))
				pot(s, i, BL_NONE, BL_EV_LOST);
		}
		continue;
found:
		/* a contact now: resolve it, time does not move */
		switch (kind) {
		case EV_BALL: {
			uint8_t mem[BL_MAX_BALLS];
			int32_t v = bl_hypot(s->b[ei].vx - s->b[ej].vx, s->b[ei].vy - s->b[ej].vy);
			bl_q16 rc = cluster_reach(v);
			int n = cluster_of(s, ei, ej, rc, mem);

			if (n > 2)
				collide_cluster(s, mem, n, rc);
			else
				collide_balls(s, ei, ej);
			break;
		}
		case EV_SEG:
			collide_cushion(s, ei, tab->seg[ej].nx, tab->seg[ej].ny, tab->seg[ej].rail);
			break;
		case EV_CIRC: {
			int32_t nx, ny;

			bl_unit(s->b[ei].x - tab->circ[ej].x, s->b[ei].y - tab->circ[ej].y, &nx, &ny);
			collide_cushion(s, ei, nx, ny, tab->circ[ej].rail);
			break;
		}
		case EV_POCKET:
			pot(s, ei, ej, BL_EV_POCKET);
			break;
		}
	}
	return s->moving;
}

int bl_run(bl_sim_t *s, bl_time limit)
{
	while (s->moving > 0 && s->t < limit)
		bl_advance(s, BL_SEC < limit - s->t ? BL_SEC : limit - s->t);
	return s->moving == 0;
}

/* -- the cue -- */

/*
 * The tip strikes the ball at (a, -c, b) R in the cue's frame (right,
 * forward, up), c = sqrt(1 - a^2 - b^2), along a cue raised by theta.
 * For a cue of mass M and a ball of mass m, the impulse is
 *
 *   F = 2 m V / (1 + m/M + 5/2 (a^2 + b^2 cos^2 + c^2 sin^2 - 2 b c cos sin))
 *
 * (Leckie and Greenspan), the ball leaves at F cos(theta), and its
 * spin is r x F / I, which as a surface speed is
 *
 *   u = 5/2 F (c sin - b cos, a sin, a cos)
 *
 * The tip's own mass pushes the ball off the line of the cue away from
 * the side struck: squirt, Alciatore's
 *
 *   tan(squirt) = 5/2 a sqrt(1 - a^2) / (1 + m/m_e + 5/2 (1 - a^2))
 */
int bl_strike(bl_sim_t *s, int i, const bl_cue_t *cue)
{
	bl_ball_t *bb = &s->b[i];
	const bl_consts_t *k = &s->tab->k;
	int32_t a = cue->side, b = cue->height, c, a2, b2, c2, cth, sth, ca, sa;
	int32_t den, F, vh, squ, rx, ry, fx, fy, ucx, ucy, ucz, num, sq_den;
	bl_angle dir;
	int miscue = 0;

	if (bb->state == BL_OFF)
		return 0;
	a2 = bl_mulq(a, a);
	b2 = bl_mulq(b, b);
	if (a2 + b2 > BL_MISCUE_LIMIT2) {
		miscue = 1;
		/* the tip glances off: a weak push and no spin to speak of */
		a = b = a2 = b2 = 0;
	}
	c2 = BL_ONE - a2 - b2;
	c = (int32_t)bl_isqrt64((uint64_t)c2 << 16);
	bl_cossin(cue->elev, &cth, &sth);
	cth >>= 14;                     /* Q16 */
	sth >>= 14;
	den = BL_ONE + k->ball_cue_mass + bl_mulq(5 * BL_ONE / 2,
		a2 + bl_mulq(b2, bl_mulq(cth, cth)) + bl_mulq(c2, bl_mulq(sth, sth))
		- 2 * bl_mulq(bl_mulq(b, c), bl_mulq(cth, sth)));
	F = bl_muldiv(cue->speed, 2 * BL_ONE, den);
	if (miscue)
		F /= 4;
	vh = bl_mulq(F, cth);
	if (vh > k->max_speed) {
		F = bl_muldiv(F, k->max_speed, vh);
		vh = k->max_speed;
	}

	/* spin, in the cue's frame */
	ucx = bl_mulq(F * 5 / 2, bl_mulq(c, sth) - bl_mulq(b, cth));
	ucy = bl_mulq(F * 5 / 2, bl_mulq(a, sth));
	ucz = bl_mulq(F * 5 / 2, bl_mulq(a, cth));

	/* squirt: off the cue's line, away from the side struck */
	num = bl_mulq(5 * BL_ONE / 2, bl_mulq(bl_abs(a), (int32_t)bl_isqrt64((uint64_t)(BL_ONE - a2) << 16)));
	sq_den = BL_ONE + k->ball_tip_mass + bl_mulq(5 * BL_ONE / 2, BL_ONE - a2);
	squ = (int32_t)bl_atan2(num, sq_den);
	dir = cue->aim + (bl_angle)(a > 0 ? squ : -squ);

	bl_cossin(dir, &ca, &sa);
	bb->vx = bl_mulu(vh, ca);
	bb->vy = bl_mulu(vh, sa);
	bl_cossin(cue->aim, &fx, &fy);
	rx = fy;                        /* right of the cue: f x z */
	ry = -fx;
	bb->ux = bl_mulu(ucx, rx) + bl_mulu(ucy, fx);
	bb->uy = bl_mulu(ucx, ry) + bl_mulu(ucy, fy);
	bb->uz = ucz;
	set_motion(s, bb);
	record(s, miscue ? BL_EV_MISCUE : BL_EV_STRIKE, i, BL_NONE, vh);
	return miscue ? 2 : 1;
}

/* -- the rest -- */

void bl_sim_init(bl_sim_t *s, const bl_table_t *t, int nballs)
{
	int i;
	const bl_consts_t *k = &t->k;
	bl_q16 reach = 0;

	*s = (bl_sim_t){ 0 };
	s->tab = t;
	s->n = nballs > BL_MAX_BALLS ? BL_MAX_BALLS : nballs;
	for (i = 0; i < BL_MAX_BALLS; i++) {
		s->b[i].state = BL_OFF;
		s->b[i].pocket = BL_NONE;
		s->b[i].t_move = s->b[i].t_spin = BL_NEVER;
	}
	s->musg = bl_mulq(k->mu_slide, k->g);
	s->murg = bl_mulq(k->mu_roll, k->g);
	/*
	 * How far from a corner, along either rail, a corner pocket's
	 * points and facings reach: nearer the corner than this, the
	 * pocket's parts may be within reach of a ball.
	 */
	for (i = 0; i < t->ncircs; i++) {
		const bl_circ_t *c = &t->circ[i];
		bl_q16 dx = c->x < t->w / 2 ? c->x : t->w - c->x;
		bl_q16 dy = c->y < t->h / 2 ? c->y : t->h - c->y;

		if (dx > t->w / 4 || dy > t->h / 4)
			continue;               /* a side pocket's */
		if (dx + c->r > reach)
			reach = dx + c->r;
		if (dy + c->r > reach)
			reach = dy + c->r;
	}
	for (i = 0; i < t->nsegs; i++) {
		const bl_seg_t *sg = &t->seg[i];
		bl_q16 px[2] = { sg->x0, sg->x0 + bl_mulu(sg->len, sg->tx) };
		bl_q16 py[2] = { sg->y0, sg->y0 + bl_mulu(sg->len, sg->ty) };
		int q;

		if (sg->len > t->h / 4)
			continue;               /* a nose */
		for (q = 0; q < 2; q++) {
			bl_q16 dx = px[q] < t->w / 2 ? px[q] : t->w - px[q];
			bl_q16 dy = py[q] < t->h / 2 ? py[q] : t->h - py[q];

			if (dx > t->w / 4 || dy > t->h / 4)
				continue;
			if (dx > reach)
				reach = dx;
			if (dy > reach)
				reach = dy;
		}
	}
	s->corner_reach = reach + k->r + BL_MM(1);
}

void bl_place(bl_sim_t *s, int i, bl_q16 x, bl_q16 y)
{
	bl_ball_t *b = &s->b[i];

	if (b->state != BL_OFF && b->state != BL_REST)
		s->moving--;
	*b = (bl_ball_t){ 0 };
	b->x = x;
	b->y = y;
	b->state = BL_REST;
	b->pocket = BL_NONE;
	b->t_move = b->t_spin = BL_NEVER;
}

void bl_remove(bl_sim_t *s, int i)
{
	bl_ball_t *b = &s->b[i];

	if (b->state != BL_OFF && b->state != BL_REST)
		s->moving--;
	b->state = BL_OFF;
	b->vx = b->vy = b->ux = b->uy = b->uz = 0;
}

void bl_new_shot(bl_sim_t *s)
{
	int i;

	s->t = 0;
	s->nev = 0;
	s->ev_lost = 0;
	s->stuck = 0;
	for (i = 0; i < s->n; i++) {
		bl_ball_t *b = &s->b[i];

		if (b->state != BL_OFF)
			set_motion(s, b);       /* times are relative to the shot */
	}
}

int64_t bl_energy(const bl_sim_t *s)
{
	int64_t e = 0;
	int i;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		int64_t vx = b->vx >> 8, vy = b->vy >> 8;
		int64_t ux = b->ux >> 8, uy = b->uy >> 8, uz = b->uz >> 8;

		if (b->state == BL_OFF)
			continue;
		e += vx * vx + vy * vy + (ux * ux + uy * uy + uz * uz) * 2 / 5;
	}
	return e;
}

uint32_t bl_hash(const bl_sim_t *s)
{
	uint32_t h = 2166136261u;
	const uint8_t *p;
	int i, k;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		int32_t v[8] = { b->x, b->y, b->vx, b->vy, b->ux, b->uy, b->uz,
			(int32_t)b->state | (int32_t)b->pocket << 8 };

		p = (const uint8_t *)v;
		for (k = 0; k < (int)sizeof v; k++) {
			h ^= p[k];
			h *= 16777619u;
		}
	}
	return h;
}

int bl_free_spot(const bl_sim_t *s, bl_q16 x, bl_q16 y, int except)
{
	const bl_table_t *t = s->tab;
	bl_q16 R = t->k.r;
	int i;

	if (x < R || x > t->w - R || y < R || y > t->h - R)
		return 0;
	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		int32_t dx = b->x - x, dy = b->y - y;

		if (i == except || b->state == BL_OFF)
			continue;
		if ((int64_t)dx * dx + (int64_t)dy * dy < (int64_t)(2 * R) * (2 * R))
			return 0;
	}
	return 1;
}
