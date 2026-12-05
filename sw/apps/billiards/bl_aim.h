#ifndef BL_AIM_H
#define BL_AIM_H

/*
 * Zeitlos billiards -- what the aim aids show.
 *
 * Straight lines, as a player sees them: from the cue ball along the
 * aim to the first ball it would touch (the ghost ball: where the cue
 * ball's centre is then) or the cushion. From there the object ball
 * leaves along the line of the centres, and a cue ball with no spin at
 * contact (stun) along the tangent: the 90-degree rule. The real shot
 * differs by throw, squirt, swerve and spin -- which is the game. No
 * physics here, and no floating point.
 */

#include "bl_phys.h"

enum { BL_AIM_NONE, BL_AIM_BALL, BL_AIM_CUSHION };

typedef struct {
	int hit;                /* BL_AIM_* */
	int ball;               /* the object ball, for BL_AIM_BALL */
	bl_q16 gx, gy;          /* the ghost: the cue ball's centre at contact */
	int32_t nx, ny;         /* the object ball's direction (Q30) */
	int32_t tx, ty;         /* the stunned cue ball's direction (Q30; 0, 0 for a full hit) */
	bl_q16 ox, oy;          /* the object ball's centre */
	bl_q16 oex, oey;        /* where its line meets the cushion */
	bl_q16 tex, tey;        /* where the cue ball's tangent line does */
} bl_aim_t;

/* along the ray (px, py) + t (ux, uy), how far to the box the ball's centre may reach */
bl_q16 bl_aim_to_cushion(const bl_table_t *t, bl_q16 px, bl_q16 py, int32_t ux, int32_t uy);

/* The aim from ball `cue` in direction `aim`. */
void bl_aim_cast(const bl_sim_t *s, int cue, bl_angle aim, bl_aim_t *a);

/* The power scale (0..BL_POWER_MAX): the ball speed a power gives, mm/s
 * (Q16) -- 0.25 m/s up to the table's fastest, finer at the gentle end
 * -- and the power for a ball speed */
#define BL_POWER_MAX 1000
bl_q16 bl_power_speed(const bl_table_t *t, int power);
int bl_speed_power(const bl_table_t *t, bl_q16 v);

/* The cue for a shot as the session plays it: aim, power, the tip's
 * place (fraction of R, Q16) and the elevation in degrees */
void bl_cue_for(const bl_table_t *t, bl_angle aim, int power, bl_q16 side, bl_q16 height,
	int elev, bl_cue_t *cue);

#endif
