#ifndef BL_REPORT_H
#define BL_REPORT_H

/*
 * Zeitlos billiards -- the shot report: what a shot did, as the rules
 * need to know it.
 *
 * Built while the shot runs, from the physics' events (the hook) and
 * from looks at the table between them (bl_report_sample, which the
 * hook does too). The rules (bl_rules.c) judge a shot from its report
 * alone, so the casebook tests can write reports by hand.
 *
 *   bl_report_begin(&r, sim);       before the strike, the table at rest
 *   sim->hook = bl_report_hook;     ... every event and a look
 *   sim->hook_user = &r;
 *   bl_strike(sim, 0, &cue); ...    (bl_report_sample each frame: optional)
 *   bl_report_end(&r, sim);         at rest
 *
 * or bl_report_shot(), which does all of that for a whole shot.
 *
 * WPA terms: "above the head string" is the head rail's side of it
 * (x < head_x here); a ball "on" the head string is in front of it.
 *
 * No I/O, no Zeitlos header.
 */

#include <stdbool.h>

#include "bl_phys.h"

#define BL_REP_FIRST 4          /* balls the cue ball meets at (nearly) the same instant */
#define BL_REP_SAME  (BL_SEC / 1000)   /* "nearly the same instant": 1 ms (WPA 3.2, 3.3) */

typedef struct {
	/* the table at the start */
	uint32_t on_start;      /* bit i: ball i on the table */
	bl_q16 sx[BL_MAX_BALLS], sy[BL_MAX_BALLS];
	uint8_t on_rail[BL_MAX_BALLS];  /* sides (bit 0 head, 1 foot, 2 y=0, 3 y=h)
	                                   ball i touched at the start and has not left */
	bl_q16 head_x;

	/* the first contact (WPA 3.2): every ball the cue ball met within
	 * BL_REP_SAME of the first */
	int nfirst;
	uint8_t first[BL_REP_FIRST];
	bl_q16 first_x[BL_REP_FIRST];   /* where each was, its centre's x */
	bl_time first_t;
	bool cue_crossed;       /* the cue ball's centre reached the head string
	                           (x >= head_x) before the first contact (3.11) */

	/* rails (3.3, 2.7) */
	bool rail_after;        /* a ball reached a rail after the first contact */
	uint32_t railed;        /* bit i: object ball i reached a rail (the break's four) */
	bl_time cue_rail_t;     /* the cue ball's last rail before any contact, or -1 */

	/* where balls went */
	int npot;
	uint8_t pot_ball[BL_MAX_BALLS], pot_pocket[BL_MAX_BALLS];   /* in order */
	uint32_t potted;        /* bit i: ball i went into a pocket */
	uint32_t off;           /* bit i: ball i left the table (BL_EV_LOST) */
	uint32_t crossed;       /* bit i: object ball i's centre went above the
	                           head string, during the shot or at rest, from
	                           in front of it (regulation 16, the three-ball
	                           break) */
	bool scratch;           /* the cue ball potted or off the table */
	bool miscue;
	bool hit_any;           /* the cue ball met some ball */
} bl_report_t;

void bl_report_begin(bl_report_t *r, const bl_sim_t *s);
void bl_report_event(bl_report_t *r, const bl_sim_t *s, const bl_event_t *e);
void bl_report_sample(bl_report_t *r, const bl_sim_t *s);
void bl_report_end(bl_report_t *r, const bl_sim_t *s);

/* for sim->hook: bl_report_event, then a look */
void bl_report_hook(void *user, bl_sim_t *s, const bl_event_t *e);

/* a whole shot: strike ball 0 with `cue` and run it to rest, reporting.
 * Returns bl_run's result (1: at rest). The sim's hook is restored. */
int bl_report_shot(bl_report_t *r, bl_sim_t *s, const bl_cue_t *cue);

/* is ball i's centre above the head string (the kitchen)? */
static inline bool bl_report_above(const bl_report_t *r, bl_q16 x)
{
	return x < r->head_x;
}

#endif
