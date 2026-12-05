#ifndef BL_SOUND_H
#define BL_SOUND_H

/*
 * Zeitlos billiards -- the sounds (sw/common/games/zsfx.h).
 *
 * The click of the tip, balls meeting -- three loudnesses, by how hard
 * -- the thud of a cushion, a ball dropping into a pocket. No music:
 * a billiard room's sound is the balls.
 */

#include "../../common/games/zsfx.h"
#include "bl_play.h"

/* the sounds the session asked for in this frame */
void bl_sound_play(const bl_play_t *p);

#endif
