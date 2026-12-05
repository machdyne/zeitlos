/*
 * Zeitlos billiards -- the sounds. See bl_sound.h.
 *
 * Each is a few frames of a waveform sliding in pitch and level
 * (docs/sfx.md): a ball-ball click is high, short and bright; a
 * cushion lower and softer; a pocket a rattle and a falling tone.
 */

#include "bl_sound.h"

static const zsfx_seg_t strike_seg[] = {
	{ ZSFX_NOISE, 1, 3000, 3000, 150, 60 },
	{ ZSFX_SQUARE, 2, 900, 700, 70, 0 },
};

static const zsfx_seg_t click_seg[3][2] = {
	{ { ZSFX_SQUARE, 1, 2400, 2200, 60, 20 }, { ZSFX_SINE, 1, 2200, 2000, 20, 0 } },
	{ { ZSFX_SQUARE, 1, 2600, 2300, 130, 40 }, { ZSFX_SINE, 2, 2300, 2000, 50, 0 } },
	{ { ZSFX_NOISE, 1, 5000, 5000, 120, 80 }, { ZSFX_SQUARE, 2, 2800, 2200, 200, 0 } },
};

static const zsfx_seg_t cushion_seg[3][2] = {
	{ { ZSFX_TRI, 2, 140, 110, 70, 0 }, { ZSFX_TRI, 0, 0, 0, 0, 0 } },
	{ { ZSFX_TRI, 2, 160, 110, 130, 40 }, { ZSFX_TRI, 2, 110, 90, 40, 0 } },
	{ { ZSFX_NOISE, 1, 400, 400, 120, 60 }, { ZSFX_TRI, 3, 170, 90, 180, 0 } },
};

static const zsfx_seg_t pocket_seg[] = {
	{ ZSFX_NOISE, 2, 1200, 900, 120, 80 },
	{ ZSFX_TRI, 3, 330, 220, 140, 90 },
	{ ZSFX_TRI, 5, 220, 90, 90, 0 },
};

static const zsfx_seg_t miscue_seg[] = {
	{ ZSFX_NOISE, 2, 1800, 600, 140, 0 },
};

static const zsfx_fx_t strike_fx = { 3, 2, strike_seg };
static const zsfx_fx_t miscue_fx = { 3, 1, miscue_seg };
static const zsfx_fx_t pocket_fx = { 4, 3, pocket_seg };
static const zsfx_fx_t click_fx[3] = {
	{ 1, 2, click_seg[0] }, { 2, 2, click_seg[1] }, { 3, 2, click_seg[2] },
};
static const zsfx_fx_t cushion_fx[3] = {
	{ 1, 1, cushion_seg[0] }, { 1, 2, cushion_seg[1] }, { 2, 2, cushion_seg[2] },
};

void bl_sound_play(const bl_play_t *p)
{
	int i;

	for (i = 0; i < p->nsnd; i++) {
		const bl_sound_t *s = &p->snd[i];

		switch (s->type) {
		case BL_SND_STRIKE: zsfx_play(&strike_fx, s->pan); break;
		case BL_SND_MISCUE: zsfx_play(&miscue_fx, s->pan); break;
		case BL_SND_BALL: zsfx_play(&click_fx[s->level], s->pan); break;
		case BL_SND_CUSHION: zsfx_play(&cushion_fx[s->level], s->pan); break;
		case BL_SND_POCKET: zsfx_play(&pocket_fx, s->pan); break;
		default: break;
		}
	}
}
