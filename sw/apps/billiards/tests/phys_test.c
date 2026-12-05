/*
 * Zeitlos billiards -- the physics against what is known about real
 * balls on real cloth.
 *
 * The numbers to agree with come from measurement and from the
 * textbook results every player knows (docs/billiards_physics.md,
 * "How it is tested"):
 *
 *   - a ball struck in the centre slides, then rolls at 5/7 of its
 *     speed, and the distances are those of the equations of motion
 *   - struck 2/5 R above the centre it rolls at once
 *   - a stun shot, full in the face, stops the cue ball dead
 *   - stun cut: the two balls part at 90 degrees (a little less, as
 *     the balls are not perfectly elastic)
 *   - rolling cut, half-ball: the cue ball ends up about 30 degrees
 *     off its line (the 30-degree rule)
 *   - draw comes back, follow goes on
 *   - throw: a stun cut throws the object ball off the line of centres
 *     by a few degrees, more when slow; side throws it the other way
 *   - squirt: side sends the cue ball off the line of the cue, away
 *     from the side struck, a few degrees at half a tip
 *   - a cushion sends a ball back slower, running side widens the
 *     angle and check side narrows it
 *   - a ball sent straight into a pocket drops; one sent at a point
 *     does not
 *   - energy never rises; balls never overlap; nothing leaves the
 *     table; the same shot gives the same table, bit for bit
 *
 * ./phys_test [shots]  -- shots is the number of random shots (20000)
 */

#include <string.h>
#include <time.h>
#include "bl_test.h"

static bl_table_t pool, snook, carom;

/* -- the state right after the first ball-ball contact -- */

static bl_ball_t after[BL_MAX_BALLS];
static int after_taken;

static void take_after_first_contact(void *user, bl_sim_t *s, const bl_event_t *e)
{
	(void)user;
	if (e->type == BL_EV_BALL && !after_taken) {
		memcpy(after, s->b, sizeof after);
		after_taken = 1;
	}
}

static bl_ball_t at_first_cushion;
static int cushion_taken;

static void take_cushion(void *user, bl_sim_t *s, const bl_event_t *e)
{
	(void)user;
	if (e->type == BL_EV_CUSHION && !cushion_taken) {
		at_first_cushion = s->b[e->a];
		cushion_taken = 1;
	}
}

/* the cue ball's speed the moment it starts rolling */
static void test_roll(void)
{
	bl_sim_t s;
	double v0 = 2000, vr, d, want_d, t_slide;
	double mug = pool.k.mu_slide / 65536.0 * 9810, mur = pool.k.mu_roll / 65536.0 * 9810;

	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, BL_MM(200), BL_MM(635));
	strike(&s, 0, cue_of(cue_for(&pool, v0), 0, 0, 0, 0));
	v0 = mm(bl_hypot(s.b[0].vx, s.b[0].vy));
	t_slide = sec(s.b[0].t_move);
	bl_advance(&s, s.b[0].t_move);
	CHECK(s.b[0].state == BL_ROLL, "rolling after the slide (state %d)", s.b[0].state);
	vr = mm(bl_hypot(s.b[0].vx, s.b[0].vy));
	NEAR(vr / v0, 5.0 / 7.0, 0.001, "rolling speed / initial speed");
	NEAR(t_slide, 2 * v0 / (7 * mug), 0.0005, "time sliding (s)");

	/* where it stops: the slide's distance plus the roll's (slower, to stay off the cushion) */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, BL_MM(200), BL_MM(635));
	strike(&s, 0, cue_of(cue_for(&pool, 600), 0, 0, 0, 0));
	v0 = mm(bl_hypot(s.b[0].vx, s.b[0].vy));
	vr = v0 * 5 / 7;
	bl_run(&s, 60 * BL_SEC);
	d = mm(s.b[0].x) - 200;
	want_d = (v0 * v0 - vr * vr) / (2 * mug) + vr * vr / (2 * mur);
	NEAR(d, want_d, 1.0, "distance to rest (mm)");

	/* 2/5 R above the centre: natural roll, no slide */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, BL_MM(200), BL_MM(635));
	strike(&s, 0, cue_of(1000, 0, 0, 0.4, 0));
	CHECK(s.b[0].state == BL_ROLL, "struck at 2/5 R: rolls at once (state %d)", s.b[0].state);

	/* centre ball: the ball leaves at 2V / (1 + m/M) */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, BL_MM(200), BL_MM(635));
	strike(&s, 0, cue_of(1000, 0, 0, 0, 0));
	NEAR(mm(s.b[0].vx), 2000 / (1 + pool.k.ball_cue_mass / 65536.0), 0.5, "speed off the tip (mm/s)");
}

/* cue ball and object ball d mm apart along x, cue struck at offsets; returns the sim at rest */
static void two_balls(bl_sim_t *s, double v, double cut_offset, double height, double side, double gap)
{
	bl_q16 R = pool.k.r;

	bl_sim_init(s, &pool, 2);
	bl_place(s, 0, BL_MM(500), BL_MM(635));
	bl_place(s, 1, BL_MM(500) + 2 * R + BL_MM(gap), BL_MM(635) + (bl_q16)llround(cut_offset * mm(2 * R) * 65536));
	after_taken = 0;
	s->hook = take_after_first_contact;
	strike(s, 0, cue_of(cue_for(&pool, v), 0, side, height, 0));
}

static void test_stun_and_cuts(void)
{
	bl_sim_t s;
	double e = pool.k.e_ball / 65536.0, ang, cb, ob;

	/* stun, full: the cue ball keeps (1 - e)/2 of its speed and has no spin to go on with */
	two_balls(&s, 3000, 0, 0, 0, 20);
	bl_run(&s, 60 * BL_SEC);
	CHECK(after_taken, "the balls met");
	cb = mm(after[0].vx);
	ob = mm(after[1].vx);
	NEAR(cb / (cb + ob), (1 - e) / 2, 0.01, "stun: cue ball's share of the speed");
	CHECK(mm(s.b[0].x) - 500 < 120, "stun: cue ball stops near the contact (went %.1f mm)", mm(s.b[0].x) - 500);

	/* stun, half-ball: 90 degrees, a little less */
	two_balls(&s, 3000, 0.5, 0, 0, 20);
	bl_run(&s, 60 * BL_SEC);
	ang = deg_of(after[1].vx, after[1].vy) - deg_of(after[0].vx, after[0].vy);
	if (ang < 0)
		ang = -ang;
	printf("  stun half-ball: the balls part at %.2f degrees\n", ang);
	CHECK(ang > 84 && ang < 90, "stun cut: %.2f degrees apart, want 84..90", ang);

	/* rolling, half-ball: the 30-degree rule, measured once the cue ball rolls again */
	{
		bl_q16 R = pool.k.r;
		double dev;

		bl_sim_init(&s, &pool, 2);
		bl_place(&s, 0, BL_MM(300), BL_MM(635));
		bl_place(&s, 1, BL_MM(1100), BL_MM(635) + R);
		strike(&s, 0, cue_of(cue_for(&pool, 1500), 0, 0, 0.4, 0));
		after_taken = 0;
		s.hook = take_after_first_contact;
		while (!after_taken && s.moving)
			bl_advance(&s, BL_SEC / 240);
		while (s.b[0].state == BL_SLIDE)
			bl_advance(&s, BL_SEC / 240);
		dev = -deg_of(s.b[0].vx, s.b[0].vy);
		printf("  rolling half-ball: the cue ball is deflected %.2f degrees\n", dev);
		CHECK(dev > 27 && dev < 36, "30-degree rule: %.2f degrees, want 27..36", dev);
	}

	/* draw comes back, follow goes on */
	two_balls(&s, 3000, 0, -0.5, 0, 300);
	bl_run(&s, 60 * BL_SEC);
	CHECK(mm(s.b[0].x) < 500 - 50, "draw: the cue ball comes back (x = %.1f)", mm(s.b[0].x));
	two_balls(&s, 3000, 0, 0.5, 0, 300);
	bl_run(&s, 60 * BL_SEC);
	CHECK(mm(s.b[0].x) > 500 + 300 + 100, "follow: the cue ball goes on (x = %.1f)", mm(s.b[0].x));
}

/* the object ball's direction after a stun cut, off the line of centres, in degrees */
static double throw_of(double v, double cut, double side)
{
	bl_sim_t s;
	double nx, ny, ob, line;

	two_balls(&s, v, cut, 0, side, 5);
	bl_run(&s, 60 * BL_SEC);
	nx = mm(s.b[1].x) - mm(s.b[0].x);
	(void)nx;
	ob = deg_of(after[1].vx, after[1].vy);
	/* the line of centres at contact: from where the cue ball was to the object ball */
	nx = mm(after[1].x - after[0].x);
	ny = mm(after[1].y - after[0].y);
	line = deg_of(nx, ny);
	return ob - line;
}

static void test_throw(void)
{
	double slow, fast, sp, cut_l;

	slow = throw_of(500, 0.5, 0);
	fast = throw_of(4000, 0.5, 0);
	printf("  cut-induced throw, half-ball stun: %.2f degrees slow, %.2f fast\n", slow, fast);
	/*
	 * The object ball is above the cue ball's line (a cut to the left)
	 * and is dragged towards the cue ball's direction: off the line of
	 * centres to the right, so negative. Alciatore measures up to
	 * about 5 degrees at slow speed for a half-ball stun shot.
	 */
	CHECK(slow < -1.5 && slow > -6.5, "slow half-ball throw %.2f, want -6.5..-1.5", slow);
	CHECK(fast < -0.3 && fast > slow, "fast throw %.2f, want less than slow", fast);

	/* spin-induced: full ball, right side throws the object ball left */
	sp = throw_of(1000, 0, 0.5);
	cut_l = throw_of(1000, 0, -0.5);
	printf("  spin-induced throw, full ball, half a tip: %.2f right side, %.2f left\n", sp, cut_l);
	CHECK(sp > 0.5 && sp < 6, "right side throws left: %.2f", sp);
	CHECK(cut_l < -0.5 && cut_l > -6, "left side throws right: %.2f", cut_l);
}

static void test_squirt(void)
{
	bl_sim_t s;
	double a;

	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, BL_MM(200), BL_MM(635));
	strike(&s, 0, cue_of(2000, 0, 0.5, 0, 0));
	a = deg_of(mm(s.b[0].vx), mm(s.b[0].vy));
	printf("  squirt, half a tip of right side: %.2f degrees left\n", a);
	CHECK(a > 1.5 && a < 4.5, "squirt %.2f degrees, want 1.5..4.5 (left)", a);
}

/* into the right cushion at angle (degrees from the normal), with side; returns the angle out */
static double cushion_out(double speed, double angle, double side, double *ratio)
{
	bl_sim_t s;
	double vin, vout, out;
	bl_q16 R = pool.k.r;

	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, pool.w - R - BL_MM(500), BL_MM(400));
	cushion_taken = 0;
	s.hook = take_cushion;
	/* rolling (or nearly, with side), so it arrives as a played ball does */
	strike(&s, 0, cue_of(cue_for(&pool, speed), angle, side, side ? 0.2 : 0.4, 0));
	while (!cushion_taken && s.moving)
		bl_advance(&s, BL_SEC / 480);
	vin = speed;
	vout = mm(bl_hypot(at_first_cushion.vx, at_first_cushion.vy));
	out = deg_of(-mm(at_first_cushion.vx), mm(at_first_cushion.vy));
	if (ratio)
		*ratio = mm(-at_first_cushion.vx) / vin;
	(void)vout;
	return out;
}

static void test_cushion(void)
{
	double r, straight, a0, run, check;

	straight = cushion_out(1500, 0, 0, &r);
	printf("  cushion, straight in at 1.5 m/s: out at %.2f degrees, normal speed ratio %.3f\n", straight, r);
	NEAR(straight, 0, 0.5, "straight in, straight out (degrees)");
	CHECK(r > 0.45 && r < 0.95, "rebound ratio %.3f, want 0.45..0.95", r);

	a0 = cushion_out(1500, 30, 0, NULL);
	/* heading up and right into the right cushion: left side runs, right side checks */
	run = cushion_out(1500, 30, -0.45, NULL);
	check = cushion_out(1500, 30, 0.45, NULL);
	printf("  cushion at 30 degrees: out at %.2f plain, %.2f running side, %.2f check side\n",
		a0, run, check);
	CHECK(a0 > 15 && a0 < 45, "30 degrees in, %.2f out", a0);
	CHECK(run > a0 + 2, "running side widens: %.2f vs %.2f", run, a0);
	CHECK(check < a0 - 2, "check side narrows: %.2f vs %.2f", check, a0);
}

static int pocket_of(bl_sim_t *s, int i)
{
	return s->b[i].state == BL_OFF ? s->b[i].pocket : -1;
}

static void test_pockets(void)
{
	bl_sim_t s;
	double c;
	int hits = 0, k;

	/* straight down the diagonal into the top-right corner */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, pool.w - BL_MM(600), pool.h - BL_MM(600));
	strike(&s, 0, cue_of(cue_for(&pool, 1500), 45, 0, 0.4, 0));
	bl_run(&s, 60 * BL_SEC);
	CHECK(pocket_of(&s, 0) == 3, "down the diagonal: in pocket 3 (got %d)", pocket_of(&s, 0));

	/* straight into the top side pocket */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, pool.w / 2, BL_MM(300));
	strike(&s, 0, cue_of(cue_for(&pool, 1500), 90, 0, 0.4, 0));
	bl_run(&s, 60 * BL_SEC);
	CHECK(pocket_of(&s, 0) == 4, "straight into the side: in pocket 4 (got %d)", pocket_of(&s, 0));

	/* gently along the rail into the corner: in */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, pool.w - BL_MM(800), pool.k.r + BL_MM(1));
	strike(&s, 0, cue_of(cue_for(&pool, 900), 0, 0, 0.4, 0));
	bl_run(&s, 60 * BL_SEC);
	CHECK(pocket_of(&s, 0) == 2, "along the rail: in pocket 2 (got %d)", pocket_of(&s, 0));

	/* at the side pocket's point, steeply: it must not go */
	bl_sim_init(&s, &pool, 1);
	bl_place(&s, 0, pool.w / 2 - BL_MM(400), BL_MM(400));
	c = deg_of(400 + 64.25, -400);         /* straight at the right-hand point */
	strike(&s, 0, cue_of(cue_for(&pool, 2000), c, 0, 0.4, 0));
	bl_run(&s, 60 * BL_SEC);
	/* (it may well go in somewhere else afterwards) */
	CHECK(pocket_of(&s, 0) != 1, "at the point: stays out of the side pocket (got pocket %d)", pocket_of(&s, 0));
	CHECK(s.nev >= 2 && s.ev[1].type == BL_EV_CUSHION, "at the point: bounces off it");

	/* a fan of shots across the corner pocket: some go, some rattle out */
	for (k = -12; k <= 12; k++) {
		bl_sim_init(&s, &pool, 1);
		bl_place(&s, 0, pool.w - BL_MM(700), pool.h - BL_MM(700));
		strike(&s, 0, cue_of(cue_for(&pool, 1500), 45 + k * 0.6, 0, 0.4, 0));
		bl_run(&s, 60 * BL_SEC);
		hits += pocket_of(&s, 0) == 3;
	}
	printf("  corner pocket from 0.99 m at 45 +- 7.2 degrees: %d of 25 go in\n", hits);
	CHECK(hits >= 5 && hits <= 22, "corner pocket accepts some and refuses some: %d of 25", hits);
}

/* -- invariants over random shots -- */

static double last_energy;
static int energy_bad;
static double energy_worst;

/* twice the kinetic energy per unit mass, (mm/s)^2, exactly from the Q16 state */
static double energy_of(const bl_sim_t *s)
{
	double e = 0;
	int i;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];

		if (b->state == BL_OFF)
			continue;
		e += mm(b->vx) * mm(b->vx) + mm(b->vy) * mm(b->vy)
			+ 0.4 * (mm(b->ux) * mm(b->ux) + mm(b->uy) * mm(b->uy) + mm(b->uz) * mm(b->uz));
	}
	return e;
}

static void watch_energy(void *user, bl_sim_t *s, const bl_event_t *e)
{
	double now = energy_of(s);

	(void)user;
	if (e->type == BL_EV_STRIKE || e->type == BL_EV_MISCUE) {
		last_energy = now;
		return;
	}
	/*
	 * Rounding: every value is an integer of 2^-16 mm/s, and a few are
	 * rounded at each step and contact; a few units of that per ball
	 * is all the slack allowed (2 * 22 balls * 5 * 1e-4 (mm/s)^2).
	 */
	if (now > last_energy * (1 + 1e-9) + 0.02) {
		energy_bad++;
		if (getenv("BL_VERBOSE"))
			printf("    energy rose by %.6f (mm/s)^2 of %.1f at event type %d (balls %d, %d), speed %.1f\n",
				now - last_energy, last_energy, e->type, e->a, e->b, mm(e->speed));
		if ((now - last_energy) / (last_energy + 1) > energy_worst)
			energy_worst = (now - last_energy) / (last_energy + 1);
	}
	last_energy = now;
}

static int overlaps(const bl_sim_t *s, double *worst)
{
	int i, j, n = 0;
	double D = mm(2 * s->tab->k.r);

	for (i = 0; i < s->n; i++) {
		for (j = i + 1; j < s->n; j++) {
			double dx, dy, d;

			if (s->b[i].state == BL_OFF || s->b[j].state == BL_OFF)
				continue;
			dx = mm(s->b[i].x - s->b[j].x);
			dy = mm(s->b[i].y - s->b[j].y);
			d = sqrt(dx * dx + dy * dy);
			if (D - d > *worst)
				*worst = D - d;
			if (d < D - 0.05)
				n++;
		}
	}
	return n;
}

static int outside(const bl_sim_t *s)
{
	const bl_table_t *t = s->tab;
	double R = mm(t->k.r);
	int i, n = 0;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];
		double x = mm(b->x), y = mm(b->y);

		if (b->state == BL_OFF)
			continue;
		/* inside the noses, or within a pocket's mouth */
		if (x >= R - 0.05 && x <= mm(t->w) - R + 0.05 && y >= R - 0.05 && y <= mm(t->h) - R + 0.05)
			continue;
		if (t->npockets) {
			int k, ok = 0;

			for (k = 0; k < t->npockets; k++) {
				double dx = x - mm(t->pocket[k].mx), dy = y - mm(t->pocket[k].my);

				if (sqrt(dx * dx + dy * dy) < mm(t->pocket[k].r) + 3 * R)
					ok = 1;
			}
			if (ok)
				continue;
		}
		if (getenv("BL_VERBOSE"))
			printf("    outside: ball %d at (%.3f, %.3f) v (%.1f, %.1f) state %d, t %.4f\n",
				i, x, y, mm(b->vx), mm(b->vy), b->state, sec(s->t));
		n++;
	}
	return n;
}

/* the next random shot from seed: balls placed at random, the first struck at random */
static void random_setup(bl_sim_t *s, const bl_table_t *t, int nballs, uint32_t *seed, bl_cue_t *cue)
{
	int i, tries;

	bl_sim_init(s, t, nballs);
	for (i = 0; i < nballs; i++) {
		for (tries = 0; tries < 100; tries++) {
			bl_q16 x = t->k.r + (bl_q16)(bl_rand(seed) % (uint32_t)(t->w - 2 * t->k.r));
			bl_q16 y = t->k.r + (bl_q16)(bl_rand(seed) % (uint32_t)(t->h - 2 * t->k.r));

			if (bl_free_spot(s, x, y, -1)) {
				bl_place(s, i, x, y);
				break;
			}
		}
	}
	cue->speed = (bl_q16)(BL_MM(300) + bl_rand(seed) % (uint32_t)BL_MM(6000));
	cue->aim = bl_rand(seed);
	cue->side = (bl_q16)(bl_rand(seed) % 72000) - 36000;
	cue->height = (bl_q16)(bl_rand(seed) % 72000) - 36000;
	cue->elev = (bl_angle)(bl_rand(seed) % (uint32_t)ang_deg(bl_rand(seed) % 8 == 0 ? 70 : 15));
}

#define STEPS_LIMIT 60000       /* a shot needing more steps than this is chattering */

static void random_shots(const bl_table_t *t, int nshots, int nballs, uint32_t seed)
{
	static bl_sim_t s;
	int shot, i, bad_overlap = 0, bad_out = 0, lost = 0, stuck = 0, notrest = 0, slow = 0;
	double worst = 0;
	uint64_t steps = 0, events = 0;
	uint32_t most = 0;
	clock_t c0 = clock();

	energy_bad = 0;
	energy_worst = 0;
	for (shot = 0; shot < nshots; shot++) {
		bl_cue_t cue;

		random_setup(&s, t, nballs, &seed, &cue);
		s.hook = watch_energy;
		bl_strike(&s, 0, &cue);
		while (s.moving && s.t < 90 * BL_SEC) {
			bl_advance(&s, BL_SEC / 60);
			bad_overlap += overlaps(&s, &worst);
			bad_out += outside(&s);
		}
		notrest += s.moving != 0;
		stuck += s.stuck;
		slow += s.steps > STEPS_LIMIT;
		if (s.steps > most)
			most = s.steps;
		for (i = 0; i < s.n; i++)
			lost += s.b[i].state == BL_OFF && s.b[i].pocket == BL_NONE && i < nballs;
		steps += s.steps;
		events += s.nev;
	}
	printf("  %s, %d balls, %d random shots: %.1f steps (at most %u) and %.1f events a shot, %.0f us a shot here\n",
		t->name, nballs, nshots, (double)steps / nshots, most, (double)events / nshots,
		(double)(clock() - c0) / CLOCKS_PER_SEC * 1e6 / nshots);
	CHECK(slow == 0, "%s: %d shots took more than %d steps", t->name, slow, STEPS_LIMIT);
	CHECK(bad_overlap == 0, "%s: %d frames with balls overlapping (worst %.4f mm)", t->name, bad_overlap, worst);
	CHECK(bad_out == 0, "%s: %d frames with a ball outside the cushions", t->name, bad_out);
	CHECK(lost == 0, "%s: %d balls left the table", t->name, lost);
	CHECK(stuck == 0, "%s: the safety stop fired %d times", t->name, stuck);
	CHECK(notrest == 0, "%s: %d shots still moving after 90 s", t->name, notrest);
	CHECK(energy_bad == 0, "%s: energy rose at %d events (worst by %.6f)", t->name, energy_bad, energy_worst);
}

/*
 * Shot 129,842 of the pool run from seed 1 wedged two balls in the
 * bottom-right corner's jaws, where they chattered against each other
 * and the facings at under 1 mm/s for 390 million steps. Its balls and
 * cue come from the same generator, replayed without the physics.
 */
static void test_jam(void)
{
	static bl_sim_t s;
	uint32_t seed = 1;
	bl_cue_t cue;
	int k;

	for (k = 0; k < 129842; k++)
		random_setup(&s, &pool, 16, &seed, &cue);
	random_setup(&s, &pool, 16, &seed, &cue);
	bl_strike(&s, 0, &cue);
	bl_run(&s, 90 * BL_SEC);
	printf("  the jammed shot: at rest after %.2f s, %u steps\n", sec(s.t), s.steps);
	CHECK(!s.moving && s.steps < STEPS_LIMIT, "the jammed shot: moving %d, %u steps", s.moving, s.steps);
}

/* -- breaks and determinism -- */

static uint32_t break_hash(const bl_table_t *t, uint32_t seed, double speed, int *potted, int *events)
{
	static bl_sim_t s;
	bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX];
	int n, i;

	n = bl_rack_shape(t, BL_RACK_TRIANGLE15, t->foot_x, t->h / 2, seed, px, py);
	bl_sim_init(&s, t, n + 1);
	bl_place(&s, 0, t->head_x, t->h / 2 + BL_MM((int)(seed % 7) * 10 - 30));
	for (i = 0; i < n; i++)
		bl_place(&s, i + 1, px[i], py[i]);
	strike(&s, 0, cue_of(cue_for(t, speed),
		deg_of(mm(px[0] - s.b[0].x), mm(py[0] - s.b[0].y)), 0, -0.1, 0));
	bl_run(&s, 90 * BL_SEC);
	*potted = 0;
	for (i = 0; i < s.n; i++)
		*potted += s.b[i].state == BL_OFF;
	*events = s.nev;
	CHECK(!s.stuck && !s.moving, "break: comes to rest");
	{
		double worst = 0;

		CHECK(overlaps(&s, &worst) == 0, "break: no overlaps at rest");
	}
	return bl_hash(&s);
}

static void test_break(void)
{
	int potted, events, k, total = 0;
	uint32_t h1, h2;

	h1 = break_hash(&pool, 1, 9000, &potted, &events);
	h2 = break_hash(&pool, 1, 9000, &potted, &events);
	CHECK(h1 == h2, "the same break twice: %08x vs %08x", h1, h2);
	printf("  8-ball break at 9 m/s, seed 1: %d balls down, %d events, hash %08x\n", potted, events, h1);
	for (k = 2; k < 42; k++) {
		break_hash(&pool, (uint32_t)k, 11000, &potted, &events);
		total += potted;
	}
	printf("  40 more breaks at 11 m/s: %.2f balls down on average\n", total / 40.0);
	CHECK(total >= 8 && total < 200, "breaks pot something, not everything: %d in 40", total);
}

/* -- the fixed-point helpers -- */

static void test_fix(void)
{
	uint32_t seed = 7;
	int i, bad = 0;
	double worst_cs = 0, worst_at = 0;

	for (i = 0; i < 200000; i++) {
		uint64_t x = ((uint64_t)bl_rand(&seed) << 32 | bl_rand(&seed)) >> (bl_rand(&seed) % 64);
		uint64_t r = bl_isqrt64(x);

		if (r * r > x || (r + 1) * (r + 1) <= x)
			bad++;
	}
	CHECK(bad == 0, "isqrt64: %d wrong", bad);
	for (i = 0; i < 100000; i++) {
		bl_angle a = bl_rand(&seed);
		int32_t c, s;
		double ad = a / 4294967296.0 * 2 * M_PI, back;

		bl_cossin(a, &c, &s);
		if (fabs(c / 1073741824.0 - cos(ad)) > worst_cs)
			worst_cs = fabs(c / 1073741824.0 - cos(ad));
		if (fabs(s / 1073741824.0 - sin(ad)) > worst_cs)
			worst_cs = fabs(s / 1073741824.0 - sin(ad));
		back = (int32_t)(bl_atan2(s, c) - a) / 4294967296.0 * 360.0;
		if (fabs(back) > worst_at)
			worst_at = fabs(back);
	}
	CHECK(worst_cs < 2e-8, "cos/sin worst error %.3g", worst_cs);
	CHECK(worst_at < 1e-6, "atan2 round trip worst %.3g degrees", worst_at);
	for (i = 0; i <= 8 * 64; i++) {
		double x = i / 64.0;
		double got = bl_expneg((int32_t)(x * 65536)) / 65536.0;

		/* linear between quarter steps: at most h^2/8 = 0.008 off, near 0 */
		if (fabs(got - exp(-x)) > 0.008)
			bad++;
	}
	CHECK(bad == 0, "expneg: %d points off by more than 0.008", bad);
}

static void test_tables(void)
{
	int k;

	for (k = 0; k < BL_TABLE_COUNT; k++) {
		bl_table_t t;
		double sn;

		CHECK(bl_table_build(&t, k), "table %d builds", k);
		sn = t.k.cush_sin / 1073741824.0;
		CHECK(sn > 0.2 && sn < 0.35, "%s: cushion nose angle sin %.3f", t.name, sn);
		if (k != BL_TABLE_CAROM) {
			CHECK(t.npockets == 6 && t.nsegs == 18 && t.ncircs == 12,
				"%s: 6 pockets, 18 segments, 12 points (%d %d %d)", t.name, t.npockets, t.nsegs, t.ncircs);
		} else {
			CHECK(t.npockets == 0 && t.nsegs == 4, "carom: 4 cushions, no pockets");
		}
	}
}

int main(int argc, char **argv)
{
	int shots = argc > 1 ? atoi(argv[1]) : 20000;

	bl_table_build(&pool, BL_TABLE_POOL9);
	bl_table_build(&snook, BL_TABLE_SNOOKER);
	bl_table_build(&carom, BL_TABLE_CAROM);

	test_fix();
	test_tables();
	test_roll();
	test_stun_and_cuts();
	test_throw();
	test_squirt();
	test_cushion();
	test_pockets();
	test_break();
	test_jam();
	random_shots(&pool, shots, 16, 1);
	random_shots(&snook, shots / 4, 22, 2);
	random_shots(&carom, shots / 4, 3, 3);
	return bt_done("phys_test");
}
