/*
 * Zeitlos billiards -- the canvas on a face. See bl_face.h.
 */

#include <stddef.h>

#include "bl_face.h"

bl_canvas_t bl_cv;
uint32_t    bl_cvmem[BL_CV_WORDS] __attribute__((aligned(8)));
bl_view_t   bl_v;
bool        bl_face_ready;
int         bl_face_composes;

static int composed = -1;       /* the planes the canvas holds; -1 none */
static int wait_colour;

int bl_face_planes(void)
{
	int n;

	if (!ar_color())
		return 0;
	n = ar_colours();
	return n >= 64 ? 6 : n >= 16 ? 4 : 0;
}

void bl_face_palette(const bl_play_t *p)
{
	if (ar_color() && bl_face_planes() == 0) {
		/* the black-and-white picture, index 1 over index 0 */
		static const uint16_t bw[2] = { 0x000, 0xfff };

		ar_pal_load(bw, 2);
		return;
	}
	ar_pal_load(bl_palette_for(p->tab.kind), ar_colours() >= 64 ? 64 : 16);
}

static void dirty(int x, int y, int w, int h)
{
	ar_dirty(x, y, w, h);
}

static void compose(bl_play_t *p)
{
	int planes = bl_face_planes();

	bl_cv_setup(&bl_cv, bl_cvmem, BL_CV_WORDS, AR_W, AR_H, planes, bl_inks, NULL);
	p->desk = false;
	bl_view_layout(&bl_v, p, AR_W, AR_H, true, planes);
	/* a layout draws everything at the next update: this one */
	bl_view_update(&bl_v, p, &bl_cv, dirty);
	bl_face_palette(p);
	bl_face_ready = true;
	bl_face_composes++;
}

void bl_face_begin(bool full)
{
	composed = -1;
	wait_colour = full ? 0 : BL_FACE_WAIT_COLOUR;
	bl_face_ready = false;
}

void bl_face_end(void)
{
	composed = -1;
	bl_face_ready = false;
}

bool bl_face_check(bl_play_t *p)
{
	int want = bl_face_planes();

	if (want == composed && !p->relayout)
		return false;
	if (wait_colour > 0 && want == 0 && !ar_fullscreen() && ar_color_available() && !p->relayout) {
		wait_colour--;
		return false;
	}
	wait_colour = 0;
	p->relayout = false;
	compose(p);
	composed = bl_cv.planes;
	return true;
}

void bl_face_paint(void *user, const ar_rect_t *r)
{
	int k;

	(void)user;
	if (!bl_face_ready) {
		ar_fill(r->x, r->y, r->w, r->h, BL_C_BLACK);
		return;
	}
	if (bl_cv.planes) {
		for (k = 0; k < bl_cv.planes; k++)
			ar_plane(k, bl_cv.plane[k], bl_cv.stride * 4, r->x, r->y, r->x, r->y, r->w, r->h);
	} else {
		ar_bitmap_opaque(bl_cv.plane[0], bl_cv.stride * 4, r->x, r->y, r->x, r->y, r->w, r->h);
	}
}

void bl_face_update(bl_play_t *p)
{
	if (!bl_face_ready)
		return;
	bl_view_update(&bl_v, p, &bl_cv, dirty);
}
