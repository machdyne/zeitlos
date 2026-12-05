#ifndef BL_PHYS_H
#define BL_PHYS_H

/*
 * Zeitlos billiards -- the physics.
 *
 * Balls on cloth, struck by a cue, meeting each other, the cushions
 * and the pockets. The model, its sources and its numbers are in
 * docs/billiards_physics.md; this is the summary.
 *
 * A ball is in one of four states, and in each its motion is exact:
 *
 *   SLIDE   the contact point slips on the cloth; friction pulls
 *           against the slip, whose direction stays fixed, so the path
 *           is a parabola (swerve, masse, draw coming back)
 *   ROLL    rolling without slipping, slowed by rolling resistance
 *   SPIN    not moving, but spinning about the vertical
 *   REST
 *
 * plus the spin about the vertical, which decays on its own.
 *
 * -- how time moves --
 *
 * In every state the accelerations are constant, so a ball's position
 * at any time is a quadratic. bl_advance() steps the whole table from
 * one event to the next: the next change of state of any ball, or the
 * next contact. Contacts are found by safe steps -- for each pair, a
 * lower bound on the gap that is a quadratic in time, whose first root
 * is a time before which the two cannot touch -- repeated until the
 * gap is under a micrometre and closing; then the contact is resolved.
 * For a straight cushion the bound is exact and one step lands on it.
 * Balls at rest cost nothing; a table at rest costs nothing at all.
 *
 * -- what a shot leaves behind --
 *
 * The events of the shot -- the strike, every contact, every pocket --
 * in order, in sim->ev[]. The rules read only those and where the
 * balls ended up (docs/billiards_physics.md, "The shot report").
 *
 * No I/O, no Zeitlos header, no floating point.
 */

#include "bl_fix.h"
#include "bl_table.h"

#define BL_MAX_BALLS    24
#define BL_MAX_EVENTS   512
#define BL_NEVER        0x7fffffff
#define BL_NONE         0xff

enum { BL_OFF, BL_REST, BL_SPIN, BL_SLIDE, BL_ROLL };

typedef struct {
	bl_q16 x, y;            /* centre, Q16 mm */
	bl_q16 vx, vy;          /* velocity, Q16 mm/s */
	bl_q16 ux, uy, uz;      /* spin as surface speed R * omega, Q16 mm/s */
	uint8_t state;
	uint8_t pocket;         /* which pocket, when OFF; BL_NONE if never potted */
	uint8_t pad[2];
	/* the motion in this state */
	bl_q16 ax, ay;          /* acceleration */
	bl_q16 aux, auy, auz;   /* the spin's rate of change */
	bl_time t_move;         /* when SLIDE or ROLL ends (absolute) */
	bl_time t_spin;         /* when the vertical spin reaches zero */
} bl_ball_t;

enum {
	BL_EV_STRIKE,           /* a: the cue ball; speed: off the tip */
	BL_EV_MISCUE,           /* a: the cue ball */
	BL_EV_BALL,             /* a meets b; speed: closing along the centres */
	BL_EV_CUSHION,          /* a meets rail b; speed: into the cushion */
	BL_EV_POCKET,           /* a drops in pocket b */
	BL_EV_STOP,             /* a comes to rest */
	BL_EV_LOST,             /* a left the table: never, unless something is wrong */
};

typedef struct {
	bl_time t;
	uint8_t type, a, b, pad;
	bl_q16 speed;
} bl_event_t;

/* the cue */
typedef struct {
	bl_q16 speed;           /* the cue stick's speed, mm/s */
	bl_angle aim;           /* direction, 0 = along +x, counter-clockwise */
	bl_q16 side;            /* tip offset to the right, fraction of R (Q16) */
	bl_q16 height;          /* tip offset above the centre, fraction of R */
	bl_angle elev;          /* the cue's elevation above the cloth */
} bl_cue_t;

/* the tip slips (a miscue) further out than 0.55 R from the centre */
#define BL_MISCUE_LIMIT2 19825  /* 0.55^2, Q16 */

typedef struct bl_sim bl_sim_t;

struct bl_sim {
	const bl_table_t *tab;
	int n;                  /* balls in use */
	bl_ball_t b[BL_MAX_BALLS];
	bl_time t;              /* since the strike */
	int moving;             /* balls not at rest */
	int nev;                /* events recorded */
	int ev_lost;            /* events past BL_MAX_EVENTS (counted, not kept) */
	int stuck;              /* the safety stop fired: a bug */
	bl_event_t ev[BL_MAX_EVENTS];
	/* where the time went */
	uint32_t steps, pairs, solves, contacts;
	/* for the tests: called after every event */
	void (*hook)(void *user, bl_sim_t *s, const bl_event_t *e);
	void *hook_user;
	/* derived constants */
	bl_q16 musg, murg;      /* mu_slide * g, mu_roll * g */
	bl_q16 corner_reach;    /* within this of a corner along a rail, pockets are near */
};

void bl_sim_init(bl_sim_t *s, const bl_table_t *t, int nballs);

/* put a ball on the table at rest, or take one off */
void bl_place(bl_sim_t *s, int i, bl_q16 x, bl_q16 y);
void bl_remove(bl_sim_t *s, int i);

/* forget the last shot's events and time; the balls stay where they are */
void bl_new_shot(bl_sim_t *s);

/* strike ball i; returns 1, or 2 for a miscue */
int bl_strike(bl_sim_t *s, int i, const bl_cue_t *cue);

/* move time on by dt; returns the number of balls still moving */
int bl_advance(bl_sim_t *s, bl_time dt);

/* run until everything is at rest, or limit has passed; 1 if at rest */
int bl_run(bl_sim_t *s, bl_time limit);

/* where ball i will be after dt more, in its present state */
void bl_ball_at(const bl_ball_t *b, bl_time dt, bl_q16 *x, bl_q16 *y);

/* twice the kinetic energy, translation and rotation, in (mm/s)^2 / 65536 */
int64_t bl_energy(const bl_sim_t *s);

/* a hash of every ball's state: equal on every machine for the same shot */
uint32_t bl_hash(const bl_sim_t *s);

/* is (x, y) somewhere a ball may be placed: on the cloth and touching nothing */
int bl_free_spot(const bl_sim_t *s, bl_q16 x, bl_q16 y, int except);

#endif
