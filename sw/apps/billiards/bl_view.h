#ifndef BL_VIEW_H
#define BL_VIEW_H

/*
 * Zeitlos billiards -- the picture.
 *
 * The table from above, laid out on a canvas of any size: the desktop
 * face's window (black and white) or the screen face's 320x240 (black
 * and white, 16 or 64 colours). The table, the balls, the aim aids and
 * the cue, the loupe, and the panel under the table with the power and
 * the spin. And the pointer, which only the picture can turn into
 * places on the table.
 *
 * -- what changed --
 *
 * Every frame the view lists what it would draw that can change -- each
 * ball, each piece of the aim's lines, the cue, the loupe, the panel --
 * each with the rectangle it covers and a number that says what is in
 * it. Where the list differs from last frame's, both rectangles are
 * composed again from nothing (the cloth, the pockets, every ball and
 * line in them) and handed to the face. Composing a rectangle draws
 * exactly what composing the whole canvas would draw there: the host
 * tests compare the two after every frame.
 *
 * No I/O, no Zeitlos header beyond the font's struct.
 */

#include "bl_canvas.h"
#include "bl_play.h"

/* colour roles: palette entries, and in black and white their inks */
enum {
	BL_C_BLACK = 0,         /* pockets, the 8, outlines */
	BL_C_CLOTH,
	BL_C_CUSHION,           /* the rubber, and the cloth's spots */
	BL_C_WOOD,
	BL_C_WHITE,             /* the cue ball, stripes, sights */
	BL_C_YELLOW,
	BL_C_BLUE,
	BL_C_RED,
	BL_C_PURPLE,            /* snooker: pink */
	BL_C_ORANGE,
	BL_C_GREEN,
	BL_C_MAROON,            /* snooker: brown */
	BL_C_TEXT,              /* text, and lines drawn on the cloth */
	BL_C_AIM,               /* the aim aids */
	BL_C_PANEL,
	BL_C_GOLD,              /* the cue, the power */
	BL_C_COLOURS
};

/* in 64 colours: a ball colour's shadow and highlight */
#define BL_C_DARK(c)  ((c) + 16)
#define BL_C_LIGHT(c) ((c) + 32)

extern const uint16_t bl_palette[64];           /* pool's */
extern const uint16_t bl_palette_snooker[64];
extern const uint8_t  bl_inks[16][8];

/* the palette for a table */
const uint16_t *bl_palette_for(int table);

#define BL_ITEMS 160
#define BL_OVS   96

typedef struct {
	int16_t x, y, w, h;
	uint32_t key;
} bl_item_t;

/* a transform: table millimetres to canvas pixels */
typedef struct {
	int32_t s;              /* pixels a millimetre, Q16 */
	int32_t ox, oy;         /* where (0, h) of the table lands, Q16 pixels */
	int d;                  /* a ball's diameter, pixels */
	int x0, y0, x1, y1;     /* what it may draw on (x1, y1 exclusive) */
} bl_xf_t;

/* an overlay: a line (dotted or not, `thick` pixels), or a ring, in table millimetres */
typedef struct {
	uint8_t kind, colour, on, off;
	uint8_t thick;
	bl_q16 x0, y0, x1, y1;  /* a ring: centre (x0, y0), diameter x1 in pixels */
} bl_ov_t;

typedef struct {
	int w, h;
	bool screen;
	int planes;             /* 0: black and white */
	const bl_table_t *t;
	const z_font_t *font;

	bl_xf_t xf;             /* the table */
	int tx0, ty0, tx1, ty1; /* the table on the canvas, rails and all */

	/* the panel */
	int py, ph;
	int spin_x, spin_y, spin_d;
	int pow_x, pow_y, pow_w, pow_h;
	int nopt, opt_x[3], opt_w[3], opt_y, opt_h;     /* a choice's options, as drawn */

	/* the table's fixed parts in pixels, under xf: what a rectangle can skip */
	int wood[4], cush[4], cloth[4];         /* x0, y0, x1, y1 (exclusive) */
	int pock[BL_MAX_POCKETS][4];
	int nsight, sight_d;
	int16_t sight[24][2];

	/* where each ball is drawn, this frame, under xf */
	int16_t btx[BL_MAX_BALLS], bty[BL_MAX_BALLS];

	/* the loupe */
	bool loupe_on;
	int lx, ly, lsz;
	bl_xf_t lxf;

	/* what is drawn */
	bl_ov_t ov[BL_OVS];
	int nov;
	bl_item_t lists[2][BL_ITEMS];
	bl_item_t *item, *next;         /* last frame's and this frame's: swapped, not copied */
	int nitem, nnext;
	uint32_t ov_key, ov_key_shown;  /* everything the overlays draw */
	bool all;               /* everything, next time */

	/* the pointer */
	int drag;               /* 0, a stroke, or the spin */
	int px0, py0;           /* where the stroke began */
	bool right;
	uint8_t buttons;
	/* the pointer's last place, and whether there is one yet: the ball in
	 * hand follows the pointer only when it moves, so the place a face
	 * reports on attach (0,0 on entering full screen) does not throw it
	 * into a pocket */
	int16_t mx, my;
	bool mseen;
} bl_view_t;

/* Lays the view out for a canvas of w x h (`screen`: the 320x240 screen
 * face; `planes`: 0 for black and white), and asks for everything to be
 * drawn. */
void bl_view_layout(bl_view_t *v, const bl_play_t *p, int w, int h, bool screen, int planes);

/* Composes the canvas whole. */
void bl_view_render_all(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv);

/* Composes rectangle (x, y, w, h) of the canvas. */
void bl_view_render(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, int x, int y, int w, int h);

/* What changed since the last call (or everything, after a layout):
 * composed, and each rectangle handed to `show`. Returns how many. */
typedef void (*bl_show_fn)(int x, int y, int w, int h);
int bl_view_update(bl_view_t *v, const bl_play_t *p, bl_canvas_t *cv, bl_show_fn show);

/* The pointer at (x, y) of the canvas, with these buttons (bit 0 left,
 * bit 1 right). */
void bl_view_mouse(bl_view_t *v, bl_play_t *p, int x, int y, int buttons);

/* The wheel: the aim, finely (`fine`: finer still). */
void bl_view_wheel(bl_play_t *p, int notches, bool fine);

/* Table millimetres for canvas pixel (x, y), and back (Q16 pixels). */
void bl_view_to_table(const bl_view_t *v, int x, int y, bl_q16 *tx, bl_q16 *ty);
void bl_view_to_px(const bl_xf_t *xf, bl_q16 x, bl_q16 y, int32_t *px, int32_t *py);

#endif
