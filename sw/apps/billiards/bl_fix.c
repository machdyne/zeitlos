/*
 * Zeitlos billiards -- fixed-point arithmetic. See bl_fix.h.
 */

#include "bl_fix.h"

/* floor(sqrt(x)) for 32 bits: one bit of the root a step */
uint32_t bl_isqrt32(uint32_t x)
{
	uint32_t r = 0, bit = 1u << 30;

	while (bit > x)
		bit >>= 2;
	while (bit) {
		if (x >= r + bit) {
			x -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return r;
}

/*
 * floor(sqrt(x)) for 64 bits. This is most of what the physics spends
 * its time on, so it is not the bit-at-a-time loop over 64 bits: x is
 * shifted down by 2k to fit 32 bits, its root found there (error under
 * 2^k), and one Newton step x / r brings that within 1 -- the error
 * after it is about e^2 / 2r, and r is at least 2^(15 + k). A last
 * correction makes it exact.
 */
uint32_t bl_isqrt64(uint64_t x)
{
	uint64_t r;
	int k = 0;

	if (x >> 32 == 0)
		return bl_isqrt32((uint32_t)x);
	while (x >> (2 * k) >> 32)
		k++;
	r = (uint64_t)bl_isqrt32((uint32_t)(x >> (2 * k))) << k;
	r = (r + x / r) >> 1;
	while (r * r > x)
		r--;
	while (r < 0xffffffffu && (r + 1) * (r + 1) <= x)
		r++;
	return (uint32_t)r;
}

int32_t bl_norm3(int32_t x, int32_t y, int32_t z)
{
	uint32_t ax = (uint32_t)bl_abs(x), ay = (uint32_t)bl_abs(y), az = (uint32_t)bl_abs(z);
	uint32_t m = ax | ay | az;
	int k = 0;

	/* the largest under 2^15, so the three squares fit 32 bits */
	while (m >> k >= (1u << 15))
		k++;
	ax >>= k;
	ay >>= k;
	az >>= k;
	return (int32_t)(bl_isqrt32(ax * ax + ay * ay + az * az) << k);
}

int32_t bl_hypot(int32_t x, int32_t y)
{
	return (int32_t)bl_isqrt64((uint64_t)((int64_t)x * x + (int64_t)y * y));
}

/*
 * CORDIC, 30 rotations. The angles are atan(2^-i) in 2^-32 turns, the
 * gain is 1/1.6467602581 in Q30. Accurate to a few parts in 2^30: far
 * finer than anything a cue can be aimed to.
 */
static const uint32_t cordic_atan[30] = {
	536870912, 316933406, 167458907, 85004756, 42667331, 21354465,
	10679838, 5340245, 2670163, 1335087, 667544, 333772, 166886, 83443,
	41722, 20861, 10430, 5215, 2608, 1304, 652, 326, 163, 81, 41, 20,
	10, 5, 3, 1,
};
#define CORDIC_K 652032874

void bl_cossin(bl_angle a, int32_t *c, int32_t *s)
{
	int32_t x, y, t;
	int32_t z;
	int quad, i;

	/* fold into -45..45 degrees and remember the quadrant */
	quad = (int)(((a + 0x20000000u) >> 30) & 3);
	z = (int32_t)(a - (uint32_t)quad * 0x40000000u);

	x = CORDIC_K;
	y = 0;
	for (i = 0; i < 30; i++) {
		if (z >= 0) {
			t = x - (y >> i);
			y = y + (x >> i);
			x = t;
			z -= (int32_t)cordic_atan[i];
		} else {
			t = x + (y >> i);
			y = y - (x >> i);
			x = t;
			z += (int32_t)cordic_atan[i];
		}
	}
	switch (quad) {
	case 0: *c = x;  *s = y;  break;
	case 1: *c = -y; *s = x;  break;
	case 2: *c = -x; *s = -y; break;
	default: *c = y; *s = -x; break;
	}
}

bl_angle bl_atan2(int32_t y, int32_t x)
{
	int64_t xx = x, yy = y;
	uint32_t z = 0;
	int32_t px, py, t;
	int i;

	if (x == 0 && y == 0)
		return 0;
	/* into the right half-plane */
	if (xx < 0) {
		xx = -xx;
		yy = -yy;
		z = BL_TURN_HALF;
	}
	/* scale to below 2^29 so the gain cannot overflow, and up for precision */
	while (xx >= (1 << 29) || yy >= (1 << 29) || yy <= -(1 << 29)) {
		xx >>= 1;
		yy >>= 1;
	}
	while (xx < (1 << 27) && yy < (1 << 27) && yy > -(1 << 27)) {
		xx <<= 1;
		yy <<= 1;
	}
	px = (int32_t)xx;
	py = (int32_t)yy;
	for (i = 0; i < 30; i++) {
		if (py > 0) {
			t = px + (py >> i);
			py = py - (px >> i);
			px = t;
			z += cordic_atan[i];
		} else {
			t = px - (py >> i);
			py = py + (px >> i);
			px = t;
			z -= cordic_atan[i];
		}
	}
	return z;
}

int bl_unit(int32_t x, int32_t y, int32_t *ux, int32_t *uy)
{
	int64_t l2 = (int64_t)x * x + (int64_t)y * y;
	int32_t l;

	if (l2 == 0) {
		*ux = BL_UNIT;
		*uy = 0;
		return 0;
	}
	l = (int32_t)bl_isqrt64((uint64_t)l2);
	if (l == 0) {
		/* below a Q16 unit: scale up and try again */
		return bl_unit(x << 8, y << 8, ux, uy);
	}
	*ux = (int32_t)(((int64_t)x << 30) / l);
	*uy = (int32_t)(((int64_t)y << 30) / l);
	return 1;
}

/* e^-x at x = 0, 0.25, ..., 8 (Q16) */
static const uint16_t expneg_tab[33] = {
	65535, 51039, 39749, 30957, 24109, 18776, 14623, 11388, 8869,
	6907, 5379, 4190, 3263, 2541, 1979, 1541, 1200, 935, 728, 567,
	442, 344, 268, 209, 162, 127, 99, 77, 60, 47, 36, 28, 22,
};

int32_t bl_expneg(int32_t x)
{
	int i, f;

	if (x <= 0)
		return BL_ONE;
	if (x >= 8 * BL_ONE)
		return 0;
	i = x >> 14;                    /* quarter steps */
	f = x & 0x3fff;
	return expneg_tab[i] + (((expneg_tab[i + 1] - expneg_tab[i]) * f) >> 14);
}
