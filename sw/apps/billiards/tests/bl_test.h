#ifndef BL_TEST_H
#define BL_TEST_H

/*
 * Zeitlos billiards -- what the host tests share.
 *
 * The tests link the shipped physics, tables and racks, built with the
 * host's compiler. They may use floating point and libm to measure the
 * results (angles, ratios); the code under test does not.
 */

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../bl_phys.h"
#include "../bl_rack.h"

static int bt_fails, bt_checks;

#define CHECK(cond, ...) do { \
	bt_checks++; \
	if (!(cond)) { \
		bt_fails++; \
		printf("FAIL %s:%d: ", __FILE__, __LINE__); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

#define NEAR(v, want, tol, what) \
	CHECK(fabs((double)(v) - (double)(want)) <= (tol), \
		"%s = %.4f, want %.4f +- %.4f", what, (double)(v), (double)(want), (double)(tol))

static inline double mm(bl_q16 v) { return v / 65536.0; }
static inline double sec(bl_time t) { return t / (double)BL_SEC; }
static inline bl_angle ang_deg(double d) { return (bl_angle)(int64_t)llround(d / 360.0 * 4294967296.0); }
static inline double deg_of(double x, double y) { return atan2(y, x) * 180.0 / M_PI; }

/* a cue at speed mm/s, aimed at degrees, with tip offsets as fractions of R */
static inline bl_cue_t cue_of(double speed, double aim, double side, double height, double elev)
{
	bl_cue_t c;

	c.speed = (bl_q16)llround(speed * 65536.0);
	c.aim = ang_deg(aim);
	c.side = (bl_q16)llround(side * 65536.0);
	c.height = (bl_q16)llround(height * 65536.0);
	c.elev = ang_deg(elev);
	return c;
}

static inline int strike(bl_sim_t *s, int i, bl_cue_t c)
{
	return bl_strike(s, i, &c);
}

/* the cue speed that sends a ball off at v mm/s (centre ball, level cue) */
static inline double cue_for(const bl_table_t *t, double v)
{
	return v * (1.0 + t->k.ball_cue_mass / 65536.0) / 2.0;
}

static inline int bt_done(const char *name)
{
	printf("%s: %d checks, %d failed\n", name, bt_checks, bt_fails);
	return bt_fails ? 1 : 0;
}

#endif
