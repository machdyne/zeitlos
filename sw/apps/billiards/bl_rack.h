#ifndef BL_RACK_H
#define BL_RACK_H

/*
 * Zeitlos billiards -- where the balls start.
 *
 * Geometry only: the shapes of the racks and the spots, on a given
 * table. Which ball goes where in a shape is the game's business (its
 * rules module, from phase 3 on); here a shape is a list of places,
 * front to back, row by row.
 *
 * Racked balls are not quite touching: real racks never are, and a
 * rack of exactly touching balls breaks the same way every time. The
 * gaps are a few hundredths of a millimetre, from a seed, so a break
 * is still the same on every machine for the same seed.
 */

#include "bl_phys.h"

#define BL_RACK_MAX 15

/* the shapes */
enum {
	BL_RACK_TRIANGLE15,     /* 8-ball, straight pool: 5 rows */
	BL_RACK_TRIANGLE10,     /* 10-ball: 4 rows */
	BL_RACK_DIAMOND9,       /* 9-ball: 1-2-3-2-1 */
	BL_RACK_SNOOKER15,      /* the reds, behind the pink */
	BL_RACK_SNOOKER6,       /* six-red snooker */
};

/* the places of a shape with its apex at (x, y), pointing at -x; returns the count */
int bl_rack_shape(const bl_table_t *t, int shape, bl_q16 x, bl_q16 y,
	uint32_t seed, bl_q16 *px, bl_q16 *py);

/* snooker's spots, in the order yellow, green, brown, blue, pink, black */
void bl_snooker_spots(const bl_table_t *t, bl_q16 *x, bl_q16 *y);

/* a small deterministic generator, for racks and tests */
uint32_t bl_rand(uint32_t *state);

#endif
