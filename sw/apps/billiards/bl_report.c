/*
 * Zeitlos billiards -- the shot report. See bl_report.h.
 */

#include <string.h>

#include "bl_report.h"

#define TOUCH   (BL_ONE / 16)   /* within 1/16 mm of a rail: touching it */
#define LEFT    BL_MM(1)        /* further than 1 mm: it has left that rail */

/* the sides ball b is within d of: bit 0 x = 0 (head), 1 x = w (foot), 2 y = 0, 3 y = h */
static int sides(const bl_table_t *t, const bl_ball_t *b, bl_q16 d)
{
	bl_q16 r = t->k.r;
	int m = 0;

	if (b->x - r <= d)
		m |= 1;
	if (t->w - r - b->x <= d)
		m |= 2;
	if (b->y - r <= d)
		m |= 4;
	if (t->h - r - b->y <= d)
		m |= 8;
	return m;
}

void bl_report_begin(bl_report_t *r, const bl_sim_t *s)
{
	int i;

	memset(r, 0, sizeof(*r));
	r->head_x = s->tab->head_x;
	r->first_t = -1;
	r->cue_rail_t = -1;
	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];

		if (b->state == BL_OFF)
			continue;
		r->on_start |= 1u << i;
		r->sx[i] = b->x;
		r->sy[i] = b->y;
		r->on_rail[i] = (uint8_t)sides(s->tab, b, TOUCH);
	}
}

/* a look at the table: rails left, the head string crossed */
void bl_report_sample(bl_report_t *r, const bl_sim_t *s)
{
	int i;

	for (i = 0; i < s->n; i++) {
		const bl_ball_t *b = &s->b[i];

		if (!(r->on_start & (1u << i)) || b->state == BL_OFF)
			continue;
		if (r->on_rail[i])
			r->on_rail[i] &= (uint8_t)sides(s->tab, b, LEFT);
		if (i == 0) {
			if (r->nfirst == 0 && !bl_report_above(r, b->x))
				r->cue_crossed = true;
		} else if (bl_report_above(r, b->x) && !bl_report_above(r, r->sx[i])) {
			r->crossed |= 1u << i;
		}
	}
}

static void first_contact(bl_report_t *r, const bl_sim_t *s, int obj)
{
	int i;

	if (r->nfirst && s->t - r->first_t > BL_REP_SAME)
		return;
	for (i = 0; i < r->nfirst; i++)
		if (r->first[i] == obj)
			return;
	if (r->nfirst == BL_REP_FIRST)
		return;
	if (r->nfirst == 0) {
		r->first_t = s->t;
		/* the cue ball met a cushion at nearly the same instant: the
		 * ball is taken to have been first (3.3), so the rail counts */
		if (r->cue_rail_t >= 0 && s->t - r->cue_rail_t <= BL_REP_SAME)
			r->rail_after = true;
	}
	r->first[r->nfirst] = (uint8_t)obj;
	r->first_x[r->nfirst] = s->b[obj].x;
	r->nfirst++;
	r->hit_any = true;
}

void bl_report_event(bl_report_t *r, const bl_sim_t *s, const bl_event_t *e)
{
	int a = e->a, b = e->b;

	switch (e->type) {
	case BL_EV_MISCUE:
		r->miscue = true;
		break;
	case BL_EV_BALL:
		if (a == 0)
			first_contact(r, s, b);
		else if (b == 0)
			first_contact(r, s, a);
		break;
	case BL_EV_CUSHION: {
		int now = sides(s->tab, &s->b[a], LEFT);

		/* a ball touching a rail at the start reaches it again only
		 * after leaving it (2.7); against a rail it never left, a
		 * contact with that rail does not count */
		if (now && (now & ~r->on_rail[a]) == 0)
			break;
		if (a)
			r->railed |= 1u << a;
		if (r->nfirst)
			r->rail_after = true;
		else if (a == 0)
			r->cue_rail_t = s->t;
		break;
	}
	case BL_EV_POCKET:
	case BL_EV_LOST:
		if (r->npot < BL_MAX_BALLS) {
			r->pot_ball[r->npot] = (uint8_t)a;
			r->pot_pocket[r->npot] = (uint8_t)b;
			r->npot++;
		}
		if (e->type == BL_EV_POCKET)
			r->potted |= 1u << a;
		else
			r->off |= 1u << a;
		if (a == 0)
			r->scratch = true;
		break;
	default:
		break;
	}
}

void bl_report_hook(void *user, bl_sim_t *s, const bl_event_t *e)
{
	bl_report_t *r = (bl_report_t *)user;

	/* the look first: where the balls were as this happened */
	bl_report_sample(r, s);
	bl_report_event(r, s, e);
}

void bl_report_end(bl_report_t *r, const bl_sim_t *s)
{
	bl_report_sample(r, s);
}

int bl_report_shot(bl_report_t *r, bl_sim_t *s, const bl_cue_t *cue)
{
	void (*hook)(void *, bl_sim_t *, const bl_event_t *) = s->hook;
	void *user = s->hook_user;
	int rest;

	bl_report_begin(r, s);
	s->hook = bl_report_hook;
	s->hook_user = r;
	bl_new_shot(s);
	bl_strike(s, 0, cue);
	rest = bl_run(s, 120 * BL_SEC);
	bl_report_end(r, s);
	s->hook = hook;
	s->hook_user = user;
	return rest;
}
