#ifndef BL_FACE_H
#define BL_FACE_H

/*
 * Zeitlos billiards -- the canvas on a face.
 *
 * The canvas's memory, the view laid out for the face that shows it,
 * and the screen face's paint() for the arcade runtime: what is shared
 * between billiards.c and tests/screen.c, which runs it against the
 * runtime's host build with every frame compared to a full repaint.
 * Mahjong's mj_face.c, for a table of balls.
 */

#include <stdint.h>
#include <stdbool.h>

#include "../../common/games/zarcade.h"
#include "bl_view.h"

/* 320x240 in six planes (64 colours) is the most either face needs:
 * 14,400 words; the desktop's 640x480 in one plane is 9,600. One word
 * spare: the blitter may read a word past the last it uses. */
#define BL_CV_WORDS (14400 + 1)

extern bl_canvas_t bl_cv;
extern uint32_t    bl_cvmem[BL_CV_WORDS];
extern bl_view_t   bl_v;

/* The canvas holds the screen face's picture (from bl_face_check()
 * composing it until bl_face_end()). */
extern bool bl_face_ready;

/* The planes the screen face draws in now: 0 for black and white (and
 * for a colour window of only 8 colours, too few for the balls), 4 for
 * 16 colours, 6 for 64. */
int  bl_face_planes(void);

/* The palette for what is drawn now: the table's, or black and white
 * as indices 0 and 1 where the canvas is black and white on a colour
 * screen. */
void bl_face_palette(const bl_play_t *p);

/* Composing once per mode, as mahjong: bl_face_begin() when the window
 * goes to the runtime, bl_face_end() when it comes back, bl_face_check()
 * once a frame before the frame -- it composes when the canvas is not
 * what the screen shows (waiting a few frames for the colour window
 * rather than composing in black and white first). True when it did. */
#define BL_FACE_WAIT_COLOUR 6
void bl_face_begin(bool full);
void bl_face_end(void);
bool bl_face_check(bl_play_t *p);
extern int bl_face_composes;

/* ar_desc_t.paint: the canvas, plane by plane */
void bl_face_paint(void *user, const ar_rect_t *r);

/* What changed onto the screen face (ar_dirty()) */
void bl_face_update(bl_play_t *p);

#endif
