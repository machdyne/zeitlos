/*
 * Zeitlos billiards -- the canvas. See bl_canvas.h.
 *
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Copied from mahjong's mj_canvas.c (the stamps and the scrolling left
 * out), with discs and lines added for the balls and the aim.
 *
 * Everything below reduces to one operation: set the pixels under a
 * mask word in one row to an index. In colour that is an OR or an AND-
 * NOT per plane; in mono it is the ink's pattern under the mask.
 */

#include <string.h>

#include "bl_canvas.h"

int bl_cv_words(int w, int h, int planes)
{
	int stride = (w + 31) >> 5;
	return stride * h * (planes ? planes : 1);
}

/* Ink rows as words, LSB leftmost: pixel x of the canvas is lit where
 * the ink's row has bit (0x80 >> (x & 7)). A word starts at a multiple
 * of 32 -- of 8 -- so the byte simply repeats four times. */
static void ink_words(bl_canvas_t *cv)
{
	int i, r, b;
	for (i = 0; i < 16; i++)
		for (r = 0; r < 8; r++) {
			uint32_t v = 0;
			uint8_t row = cv->ink ? cv->ink[i][r] : (i ? 0xff : 0);
			for (b = 0; b < 8; b++)
				if (row & (0x80u >> b)) v |= 1u << b;
			cv->inkw[i][r] = v | (v << 8) | (v << 16) | (v << 24);
		}
}

bool bl_cv_setup(bl_canvas_t *cv, uint32_t *mem, int mem_words,
		 int w, int h, int planes,
		 const uint8_t (*ink)[8], const uint8_t *ink_map)
{
	int k, n;

	if (w <= 0 || h <= 0 || planes < 0 || planes > BL_CV_MAXP) return false;
	if (bl_cv_words(w, h, planes) > mem_words) return false;
	memset(cv, 0, sizeof(*cv));
	cv->w = w;
	cv->h = h;
	cv->stride = (w + 31) >> 5;
	cv->planes = planes;
	n = cv->stride * h;
	for (k = 0; k < (planes ? planes : 1); k++) cv->plane[k] = mem + k * n;
	cv->ink = ink;
	cv->ink_map = ink_map;
	if (!planes) ink_words(cv);     /* only mono draws through inks */
	bl_cv_noclip(cv);
	return true;
}

void bl_cv_noclip(bl_canvas_t *cv)
{
	cv->cx0 = 0;
	cv->cy0 = 0;
	cv->cx1 = cv->w;
	cv->cy1 = cv->h;
}

void bl_cv_clip(bl_canvas_t *cv, int x, int y, int w, int h)
{
	cv->cx0 = x < 0 ? 0 : x;
	cv->cy0 = y < 0 ? 0 : y;
	cv->cx1 = x + w > cv->w ? cv->w : x + w;
	cv->cy1 = y + h > cv->h ? cv->h : y + h;
	if (cv->cx1 < cv->cx0) cv->cx1 = cv->cx0;
	if (cv->cy1 < cv->cy0) cv->cy1 = cv->cy0;
}

/* Pixels under m, in word wi of row y, become index c. */
static void put_word(bl_canvas_t *cv, int y, int wi, uint32_t m, int c)
{
	int off = y * cv->stride + wi, k;

	if (!m) return;
	if (cv->planes) {
		for (k = 0; k < cv->planes; k++) {
			uint32_t *p = cv->plane[k] + off;
			if ((c >> k) & 1) *p |= m;
			else *p &= ~m;
		}
	} else {
		int i = cv->ink_map ? cv->ink_map[c & 0xff] : c;
		uint32_t *p = cv->plane[0] + off;
		*p = (*p & ~m) | (m & cv->inkw[i & 15][y & 7]);
	}
}

/* A span [x0, x1) of row y, already clipped. Plane by plane, the
 * whole words in the middle written outright: the felt behind the table
 * is one of these per row. */
static void span(bl_canvas_t *cv, int y, int x0, int x1, int c)
{
	int w0 = x0 >> 5, w1 = (x1 - 1) >> 5, wi, k, np = cv->planes ? cv->planes : 1;
	int pn = cv->stride * cv->h;
	uint32_t first = ~0u << (x0 & 31);
	uint32_t last = ((x1 & 31) ? (1u << (x1 & 31)) : 0u) - 1u;
	uint32_t *row = cv->plane[0] + y * cv->stride;

	if (w0 == w1) {
		put_word(cv, y, w0, first & last, c);
		return;
	}
	put_word(cv, y, w0, first, c);
	put_word(cv, y, w1, last, c);
	if (w1 - w0 < 2) return;
	for (k = 0; k < np; k++, row += pn) {
		uint32_t v;
		if (cv->planes) v = ((c >> k) & 1) ? ~0u : 0;
		else {
			int i = cv->ink_map ? cv->ink_map[c & 0xff] : c;
			v = cv->inkw[i & 15][y & 7];
		}
		for (wi = w0 + 1; wi < w1; wi++) row[wi] = v;
	}
}

void bl_cv_fill(bl_canvas_t *cv, int x, int y, int w, int h, int c)
{
	int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
	if (x0 < cv->cx0) x0 = cv->cx0;
	if (y0 < cv->cy0) y0 = cv->cy0;
	if (x1 > cv->cx1) x1 = cv->cx1;
	if (y1 > cv->cy1) y1 = cv->cy1;
	if (x1 <= x0 || y1 <= y0) return;
	for (y = y0; y < y1; y++) span(cv, y, x0, x1, c);
}

void bl_cv_row(bl_canvas_t *cv, int x, int y, uint32_t bits, int n, int c)
{
	int sh;

	if (y < cv->cy0 || y >= cv->cy1 || n <= 0 || !bits) return;
	if (n < 32) bits &= (1u << n) - 1u;
	if (x < cv->cx0) {
		int d = cv->cx0 - x;
		if (d >= n) return;
		bits >>= d;
		n -= d;
		x = cv->cx0;
	}
	if (x + n > cv->cx1) {
		n = cv->cx1 - x;
		if (n <= 0) return;
		if (n < 32) bits &= (1u << n) - 1u;
	}
	if (!bits) return;
	sh = x & 31;
	put_word(cv, y, x >> 5, bits << sh, c);
	if (sh && (bits >> (32 - sh)))
		put_word(cv, y, (x >> 5) + 1, bits >> (32 - sh), c);
}

void bl_cv_bits(bl_canvas_t *cv, const uint32_t *rows, int w, int h,
		int x, int y, int c)
{
	int r;
	for (r = 0; r < h; r++) bl_cv_row(cv, x, y + r, rows[r], w, c);
}

int bl_cv_get(const bl_canvas_t *cv, int x, int y)
{
	int k, v = 0, off;
	if (x < 0 || y < 0 || x >= cv->w || y >= cv->h) return 0;
	off = y * cv->stride + (x >> 5);
	if (!cv->planes) return (int)((cv->plane[0][off] >> (x & 31)) & 1u);
	for (k = 0; k < cv->planes; k++)
		v |= (int)((cv->plane[k][off] >> (x & 31)) & 1u) << k;
	return v;
}

void bl_cv_shade(bl_canvas_t *cv, int x, int y, int w, int h, int bit)
{
	int x0 = x, y0 = y, x1 = x + w, y1 = y + h, yy, wi, w0, w1;
	uint32_t first, last;

	if (x0 < cv->cx0) x0 = cv->cx0;
	if (y0 < cv->cy0) y0 = cv->cy0;
	if (x1 > cv->cx1) x1 = cv->cx1;
	if (y1 > cv->cy1) y1 = cv->cy1;
	if (x1 <= x0 || y1 <= y0) return;
	if (cv->planes && (bit < 0 || bit >= cv->planes)) return;

	w0 = x0 >> 5;
	w1 = (x1 - 1) >> 5;
	first = ~0u << (x0 & 31);
	last = (x1 & 31) ? (1u << (x1 & 31)) - 1u : ~0u;
	for (yy = y0; yy < y1; yy++) {
		uint32_t *row = cv->plane[cv->planes ? bit : 0] + yy * cv->stride;
		/* mono: put out every other lit pixel */
		uint32_t chk = (yy & 1) ? 0xaaaaaaaau : 0x55555555u;
		for (wi = w0; wi <= w1; wi++) {
			uint32_t m = ~0u;
			if (wi == w0) m &= first;
			if (wi == w1) m &= last;
			if (cv->planes) row[wi] |= m;
			else row[wi] &= ~(m & chk);
		}
	}
}

/* The planes are laid out one after another in the canvas's memory
 * (bl_cv_setup()), so plane k of a word is the plane-0 word plus k
 * planes: one pointer and a stride, not a table look-up per plane.
 * This and the two functions after it are where a whole table's time
 * goes, at seven million instructions a second on the board. */

/* Font rows are MSB leftmost (zfont.h); the canvas is LSB leftmost. */
static uint32_t flip8(uint8_t b, int w)
{
	uint32_t v = 0;
	int i;
	for (i = 0; i < w && i < 8; i++)
		if (b & (0x80u >> i)) v |= 1u << i;
	return v;
}

int bl_cv_text_width(const char *s, const z_font_t *f)
{
	int n = 0;
	while (s && s[n]) n++;
	return n * f->w;
}

int bl_cv_text(bl_canvas_t *cv, int x, int y, const char *s, int c,
	       const z_font_t *f)
{
	int x0 = x, r;
	for (; s && *s; s++, x += f->w) {
		int gi = z_font_index(f, (uint8_t)*s);
		const uint8_t *g;
		if (gi < 0) gi = z_font_index(f, '?');
		if (gi < 0) continue;
		g = f->glyphs + gi * f->h;
		for (r = 0; r < f->h; r++)
			if (g[r]) bl_cv_row(cv, x, y + r, flip8(g[r], f->w), f->w, c);
	}
	return x - x0;
}

/* -- added for billiards -- */

void bl_cv_disc(bl_canvas_t *cv, int x, int y, int d, int c)
{
	int i, j, dy, lim;

	/* in half pixels from the middle: the pixels whose centres are inside */
	for (i = 0; i < d; i++) {
		dy = 2 * i + 1 - d;
		lim = d * d - dy * dy;
		for (j = 0; j < d; j++)
			if ((2 * j + 1 - d) * (2 * j + 1 - d) <= lim)
				break;
		if (j < d)
			bl_cv_fill(cv, x + j, y + i, d - 2 * j, 1, c);    /* clipped */
	}
}

void bl_cv_line(bl_canvas_t *cv, int x0, int y0, int x1, int y1, int c, int on, int off)
{
	int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
	int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
	int err = dx + dy, e2, k = 0, period = on + off;

	for (;;) {
		if (period <= 0 || k % period < on)
			bl_cv_fill(cv, x0, y0, 1, 1, c);
		k++;
		if (x0 == x1 && y0 == y1)
			break;
		e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

void bl_cv_ring(bl_canvas_t *cv, int x, int y, int d, int c)
{
	int r2o = d * d, r2i = (d - 2) * (d - 2), i, j, dy, dx;

	for (i = 0; i < d; i++) {
		dy = 2 * i + 1 - d;
		for (j = 0; j < d; j++) {
			int q;

			dx = 2 * j + 1 - d;
			q = dx * dx + dy * dy;
			if (q <= r2o && q > r2i)
				bl_cv_fill(cv, x + j, y + i, 1, 1, c);
		}
	}
}
