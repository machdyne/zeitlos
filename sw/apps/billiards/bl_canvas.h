#ifndef BL_CANVAS_H
#define BL_CANVAS_H

/*
 * Zeitlos billiards -- the canvas: a picture composed in memory, then
 * put on the screen in one go.
 *
 * Copied from mahjong (mj_canvas.h, which says more), with discs and
 * lines added. No I/O and no Zeitlos header beyond the font's struct,
 * so the host tests draw with exactly the code the board runs.
 *
 * -- why compose in memory --
 *
 * There is no back buffer in a window ("Single-buffered, on purpose",
 * docs/arcade.md). A ball moving over the cloth, a diamond and the aim
 * line drawn straight to the screen would flicker as they were built;
 * composed here first, a moved ball's rectangle reaches the screen as
 * one copy per plane (ar_plane() on the screen face,
 * z_fb_hw_blit_mem() on the desktop face), never half drawn.
 *
 * -- two kinds of canvas --
 *
 * COLOUR: `planes` bitplanes (4 or 6: 16 or 64 colours), pixel index c
 * having bit k in plane k. The screen face in colour.
 *
 * MONO: one plane, and an index c is drawn through its INK -- an 8x8
 * pattern (ar_ink_t's layout: a byte a row, the MOST significant bit
 * leftmost) -- anchored to the canvas. The desktop face, and the screen
 * face in black and white. The same indices, so the drawing does not
 * know which it is drawing.
 *
 * Planes are LEAST significant bit leftmost, one row `stride` words:
 * the layout z_fb_hw_blit_mem() and ar_plane() read directly.
 */

#include <stdint.h>
#include <stdbool.h>

#include "../../common/zfont.h"

#define BL_CV_MAXP  6

typedef struct {
	int       w, h;
	int       stride;           /* words a row */
	int       planes;           /* 0 = mono */
	uint32_t *plane[BL_CV_MAXP];/* plane[0] is the mono plane when mono */

	/* Mono: index -> ink (16 of them), `ink_map` folding larger indices
	 * onto those 16 (NULL: index & 15). */
	const uint8_t (*ink)[8];
	const uint8_t *ink_map;
	uint32_t  inkw[16][8];      /* each ink row as a 32-bit word */

	int       cx0, cy0, cx1, cy1;  /* the clip; x1 and y1 exclusive */
} bl_canvas_t;

/* Words the canvas needs for w x h with `planes` planes (0 = mono). */
int  bl_cv_words(int w, int h, int planes);

/* Lays the canvas out in `mem` (mem_words long). False when it does
 * not fit. Clip is the whole canvas. Contents are left as they were. */
bool bl_cv_setup(bl_canvas_t *cv, uint32_t *mem, int mem_words,
		 int w, int h, int planes,
		 const uint8_t (*ink)[8], const uint8_t *ink_map);

void bl_cv_clip(bl_canvas_t *cv, int x, int y, int w, int h);
void bl_cv_noclip(bl_canvas_t *cv);

void bl_cv_fill(bl_canvas_t *cv, int x, int y, int w, int h, int c);

/* One row of up to 32 pixels: bits LSB leftmost, bit i set -> pixel
 * (x + i, y) becomes c. */
void bl_cv_row(bl_canvas_t *cv, int x, int y, uint32_t bits, int n, int c);

/* A 1bpp mask (one uint32 a row, LSB leftmost, w <= 32) in colour c. */
void bl_cv_bits(bl_canvas_t *cv, const uint32_t *rows, int w, int h,
		int x, int y, int c);

/* Darkens a rectangle: in colour sets bit `bit` of every index (-1:
 * nothing); in mono turns half the lit pixels dark (a checkerboard). */
void bl_cv_shade(bl_canvas_t *cv, int x, int y, int w, int h, int bit);

/* A filled disc of diameter d whose bounding box's top-left is (x, y);
 * its outline, one pixel wide. */
void bl_cv_disc(bl_canvas_t *cv, int x, int y, int d, int c);
void bl_cv_ring(bl_canvas_t *cv, int x, int y, int d, int c);

/* A line, one pixel wide, both ends included; dotted `on` pixels then
 * `off` (off 0: solid). */
void bl_cv_line(bl_canvas_t *cv, int x0, int y0, int x1, int y1, int c, int on, int off);

/* Text in colour c, transparent behind. Returns the width drawn. */
int  bl_cv_text(bl_canvas_t *cv, int x, int y, const char *s, int c,
		const z_font_t *f);
int  bl_cv_text_width(const char *s, const z_font_t *f);

/* Reading back, for the tests: the index at (x, y) (colour), or
 * whether the pixel is lit (mono). */
int  bl_cv_get(const bl_canvas_t *cv, int x, int y);

#endif
