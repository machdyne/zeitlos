#ifndef BL_TABLE_H
#define BL_TABLE_H

/*
 * Zeitlos billiards -- tables.
 *
 * A table is data: the playing area, the balls, the cloth, the
 * cushions and the pockets, and the constants the physics uses on
 * them. Every game runs on one of these; a snooker table and a 9 ft
 * pool table differ only here (docs/billiards_physics.md, "Tables").
 *
 * Coordinates: Q16 mm, the origin at the bottom-left corner of the
 * cushion noses, x along the table's length (0..w), y across it
 * (0..h). The four rails are numbered by side:
 *
 *   BL_RAIL_BOTTOM (y = 0), BL_RAIL_RIGHT (x = w), BL_RAIL_TOP (y = h),
 *   BL_RAIL_LEFT (x = 0)
 *
 * and a pocket's jaws belong to the rail they end. Pool and snooker
 * pockets are numbered 0 bottom-left, 1 bottom-middle, 2 bottom-right,
 * 3 top-right, 4 top-middle, 5 top-left.
 *
 * The cushion is built from straight segments (the noses and the
 * pockets' facings) and circles (the rounded points of the jaws).
 * Each pocket has a fall circle: a ball whose centre gets into it has
 * gone down.
 */

#include "bl_fix.h"

enum { BL_RAIL_BOTTOM, BL_RAIL_RIGHT, BL_RAIL_TOP, BL_RAIL_LEFT };

enum {
	BL_TABLE_POOL9,         /* 9 ft pool, 100 x 50 in */
	BL_TABLE_POOL8,         /* 8 ft pool, 88 x 44 in */
	BL_TABLE_POOL7,         /* 7 ft "bar box", 78 x 39 in */
	BL_TABLE_SNOOKER,       /* 12 ft snooker */
	BL_TABLE_CAROM,         /* match carom table, no pockets */
	BL_TABLE_COUNT
};

#define BL_MAX_SEGS     32
#define BL_MAX_CIRCS    16
#define BL_MAX_POCKETS  6

typedef struct {
	bl_q16 x0, y0;          /* start */
	int32_t tx, ty;         /* direction along it, Q30 */
	int32_t nx, ny;         /* normal towards the playing side, Q30 */
	bl_q16 len;
	uint8_t rail;
} bl_seg_t;

typedef struct {
	bl_q16 x, y, r;
	uint8_t rail;
} bl_circ_t;

typedef struct {
	bl_q16 x, y, r;         /* the fall circle */
	bl_q16 mx, my;          /* the middle of the mouth, between the points */
	int32_t ax, ay;         /* the pocket's axis, into the pocket, Q30 */
	/* for drawing: the two sharp points, and along each facing (Q30) as far as flen */
	bl_q16 jx[2], jy[2];
	int32_t fx[2], fy[2];
	bl_q16 flen;
} bl_pocket_t;

/* what the physics needs to know about the cloth, balls and cushions */
typedef struct {
	bl_q16 r;               /* ball radius */
	bl_q16 g;               /* gravity, mm/s^2 */
	bl_q16 mu_slide;        /* ball-cloth sliding friction */
	bl_q16 mu_roll;         /* rolling resistance */
	bl_q16 spin_decel;      /* vertical-axis spin: surface speed lost per second */
	bl_q16 e_ball;          /* ball-ball restitution */
	bl_q16 e_cush;          /* ball-cushion restitution */
	bl_q16 mu_cush;         /* ball-cushion friction */
	int32_t cush_sin;       /* sin and cos of the angle above the centre */
	int32_t cush_cos;       /*   where the ball meets the nose, Q30 */
	bl_q16 ball_cue_mass;   /* ball mass / cue mass */
	bl_q16 ball_tip_mass;   /* ball mass / the cue's end mass (squirt) */
	bl_q16 max_speed;       /* the fastest a ball may leave the tip */
	int32_t hertz;          /* ball-ball contact stiffness: mm/s^2 of each
	                           ball's deceleration per mm^1.5 of compression */
} bl_consts_t;

typedef struct {
	const char *name;
	int kind;
	bl_q16 w, h;            /* inside the cushion noses */
	bl_q16 rail_width;      /* nose to the outer edge of the wood, for drawing */
	bl_consts_t k;
	int nsegs, ncircs, npockets;
	bl_seg_t seg[BL_MAX_SEGS];
	bl_circ_t circ[BL_MAX_CIRCS];
	bl_pocket_t pocket[BL_MAX_POCKETS];
	/* markings, Q16 mm; 0 where the table has none */
	bl_q16 head_x;          /* pool: the head string; snooker: the baulk line */
	bl_q16 foot_x;          /* pool: the foot spot's x */
	bl_q16 d_r;             /* snooker: the radius of the D */
} bl_table_t;

/* build a table of a kind; returns 0 for an unknown kind */
int bl_table_build(bl_table_t *t, int kind);

/* a table's name */
const char *bl_table_name(int kind);

#endif
