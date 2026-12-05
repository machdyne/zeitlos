/*
 * Zeitlos billiards -- where the balls start. See bl_rack.h.
 */

#include "bl_rack.h"

uint32_t bl_rand(uint32_t *state)
{
	/* xorshift32; never 0 */
	uint32_t x = *state ? *state : 0x9e3779b9u;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

int bl_rack_shape(const bl_table_t *t, int shape, bl_q16 x, bl_q16 y,
	uint32_t seed, bl_q16 *px, bl_q16 *py)
{
	static const uint8_t tri15[] = { 1, 2, 3, 4, 5 };
	static const uint8_t tri10[] = { 1, 2, 3, 4 };
	static const uint8_t dia9[] = { 1, 2, 3, 2, 1 };
	static const uint8_t six[] = { 1, 2, 3 };
	const uint8_t *rows;
	int nrows, r, k, n = 0;
	bl_q16 R = t->k.r, gap, d, row;

	switch (shape) {
	case BL_RACK_TRIANGLE15:
	case BL_RACK_SNOOKER15:
		rows = tri15;
		nrows = 5;
		break;
	case BL_RACK_TRIANGLE10:
		rows = tri10;
		nrows = 4;
		break;
	case BL_RACK_DIAMOND9:
		rows = dia9;
		nrows = 5;
		break;
	case BL_RACK_SNOOKER6:
		rows = six;
		nrows = 3;
		break;
	default:
		return 0;
	}
	/* centres 2R + 0.04 mm apart; rows sqrt(3) R apart */
	gap = BL_MM10(4) / 10;
	d = 2 * R + gap;
	row = bl_muldiv(d, 56756, 65536);       /* d * sqrt(3) / 2 */
	for (r = 0; r < nrows; r++) {
		for (k = 0; k < rows[r]; k++) {
			bl_q16 jx = (bl_q16)(bl_rand(&seed) % (uint32_t)(gap / 2 + 1));
			bl_q16 jy = (bl_q16)(bl_rand(&seed) % (uint32_t)(gap / 2 + 1)) - gap / 4;

			px[n] = x + r * row + jx;
			py[n] = y + (2 * k - (rows[r] - 1)) * d / 2 + jy;
			n++;
		}
	}
	return n;
}

void bl_snooker_spots(const bl_table_t *t, bl_q16 *x, bl_q16 *y)
{
	bl_q16 baulk = t->head_x, mid = t->h / 2;

	/* yellow, green: the corners of the D; brown: its middle */
	x[0] = baulk;  y[0] = mid - t->d_r;
	x[1] = baulk;  y[1] = mid + t->d_r;
	x[2] = baulk;  y[2] = mid;
	/* blue: the middle of the table */
	x[3] = t->w / 2;  y[3] = mid;
	/* pink: halfway from the blue to the top cushion */
	x[4] = t->w - t->w / 4;  y[4] = mid;
	/* black: 324 mm (12.75 in) from the top cushion */
	x[5] = t->w - BL_MM(324);  y[5] = mid;
}
