/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * learn -- a picture as learn draws it (docs/learn_format.md, "Pictures"):
 * one bit a pixel, dithered from the original when the course is made
 * (tools/learn/pics.py), each row run-length coded, so nothing a board
 * does is slower than copying bits. The same file on Zeitlos, Linux
 * and the web. Header-only.
 *
 *   "LPI1"  magic
 *   u16     width, height (little-endian)
 *   rows    each (width+7)/8 bytes, PackBits: a byte n, then n+1 bytes
 *           as they are (n 0..127), or one byte 257-n times (n 129..255);
 *           pixel x at bit 7 - (x & 7) of byte x >> 3; 1 = dark
 */

#ifndef LPIC_H
#define LPIC_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// The size, from the header; false if it is not one.
static inline bool lpic_size(const uint8_t *f, long n, int *w, int *h) {
	if (n < 8 || memcmp(f, "LPI1", 4)) return false;
	*w = f[4] | f[5] << 8;
	*h = f[6] | f[7] << 8;
	return *w > 0 && *h > 0 && *w <= 4096 && *h <= 4096;
}

// Into bits (rows of wpl words, pixel x at bit x & 31 of word x >> 5,
// as ldraw's bitmaps): 1 where the picture is dark. False if it is cut short.
static inline bool lpic_decode(const uint8_t *f, long n, uint32_t *bits, int wpl) {
	int w, h;
	if (!lpic_size(f, n, &w, &h) || wpl < (w + 31) / 32) return false;
	const uint8_t *p = f + 8, *end = f + n;
	int rb = (w + 7) / 8;
	uint8_t row[512];
	if (rb > (int)sizeof row) return false;
	for (int y = 0; y < h; y++) {
		int o = 0;
		while (o < rb) {
			if (p >= end) return false;
			int c = *p++;
			if (c < 128) {
				int k = c + 1;
				if (p + k > end || o + k > rb) return false;
				memcpy(row + o, p, (size_t)k);
				p += k;
				o += k;
			} else if (c > 128) {
				int k = 257 - c;
				if (p >= end || o + k > rb) return false;
				memset(row + o, *p++, (size_t)k);
				o += k;
			}
		}
		uint32_t *r = bits + (long)y * wpl;
		memset(r, 0, (size_t)wpl * 4);
		for (int x = 0; x < w; x++)
			if (row[x >> 3] & (0x80 >> (x & 7))) r[x >> 5] |= 1u << (x & 31);
	}
	return true;
}

#endif
