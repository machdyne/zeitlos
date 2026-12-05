#ifndef BL_FIX_H
#define BL_FIX_H

/*
 * Zeitlos billiards -- fixed-point arithmetic for the physics.
 *
 * There is no FPU (rv32im, sw/common/arch.mk), so the whole simulation
 * is integers. That is also what makes it testable: the host and the
 * board compute exactly the same numbers, bit for bit, so a shot run
 * by `make test` on a PC is the shot the board plays.
 *
 * -- the units (docs/billiards_physics.md, "Numbers") --
 *
 *   length          Q16 millimetres    1 = 1/65536 mm (15 nm)
 *   velocity        Q16 mm/s           1 = 0.000015 mm/s
 *   acceleration    Q16 mm/s^2
 *   spin            R*omega, the surface speed, as a velocity
 *   time            bl_time, 1 = 2^-24 s (60 ns); int32 holds 128 s
 *   ratio           Q16                65536 = 1.0
 *   unit vector     Q30                2^30 = 1.0
 *   angle           bl_angle, uint32, 2^32 = one turn
 *
 * Ranges: a 12 ft table is 3,569 mm = 2.3e8 Q16, and speeds are held
 * under 12 m/s = 7.9e8, so lengths and velocities fit int32 and every
 * product of two of them fits int64. The tests check the extremes.
 *
 * No I/O and no Zeitlos header: the host tests link this file as it
 * ships.
 */

#include <stdint.h>

typedef int32_t bl_q16;
typedef int32_t bl_time;
typedef uint32_t bl_angle;

#define BL_ONE          65536           /* 1.0 in Q16 */
#define BL_UNIT         (1 << 30)       /* 1.0 in Q30 */
#define BL_SEC          (1 << 24)       /* one second in bl_time */
#define BL_MM(mm)       ((bl_q16)((mm) * 65536))
#define BL_MM10(t)      ((bl_q16)(((int64_t)(t) * 65536) / 10))  /* tenths of a mm */
#define BL_DEG(d)       ((bl_angle)((int64_t)(d) * 11930465))  /* whole degrees */
#define BL_TURN_HALF    0x80000000u

/* a * b, both Q16 */
static inline int32_t bl_mulq(int32_t a, int32_t b)
{
	return (int32_t)(((int64_t)a * b + 0x8000) >> 16);
}

/* a * u, u a Q30 unit-vector component */
static inline int32_t bl_mulu(int32_t a, int32_t u)
{
	return (int32_t)(((int64_t)a * u + (1 << 29)) >> 30);
}

/* a (per second) * t (bl_time) */
static inline int32_t bl_mult(int32_t a, bl_time t)
{
	return (int32_t)(((int64_t)a * t + (1 << 23)) >> 24);
}

/* a * num / den, with a 64-bit intermediate; den > 0 */
static inline int32_t bl_muldiv(int32_t a, int32_t num, int32_t den)
{
	int64_t p = (int64_t)a * num;
	return (int32_t)(p >= 0 ? (p + den / 2) / den : -((-p + den / 2) / den));
}

static inline int32_t bl_abs(int32_t a) { return a < 0 ? -a : a; }

/* floor(sqrt(x)) */
uint32_t bl_isqrt32(uint32_t x);
uint32_t bl_isqrt64(uint64_t x);

/*
 * |(x, y, z)| to about 4 significant figures (the components are
 * scaled to 15 bits first), for speeds where that is plenty: it costs
 * a 32-bit root instead of a 64-bit one.
 */
int32_t bl_norm3(int32_t x, int32_t y, int32_t z);

/* |(x, y)| for Q16 components, in Q16 */
int32_t bl_hypot(int32_t x, int32_t y);

/* cos and sin of a, Q30 */
void bl_cossin(bl_angle a, int32_t *c, int32_t *s);

/* the angle of (x, y); 0 for (0, 0) */
bl_angle bl_atan2(int32_t y, int32_t x);

/* (x, y) scaled to a Q30 unit vector; false for (0, 0) */
int bl_unit(int32_t x, int32_t y, int32_t *ux, int32_t *uy);

/* e^(-x) for x >= 0 in Q16, Q16 result (piecewise linear, 0.5% max) */
int32_t bl_expneg(int32_t x);

#endif
