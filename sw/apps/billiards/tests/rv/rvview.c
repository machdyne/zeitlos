/*
 * Zeitlos billiards -- what showing a shot costs on the board's CPU.
 *
 * As rvbench.c, for the session and the picture: a break and the shots
 * after it, shown frame by frame, on the screen face's 320x240 canvas
 * in 16 colours and in black and white, and on a 600x380 desktop
 * canvas. Each frame's cycles are split into the physics (bl_play_frame,
 * which runs the shot a few frames ahead) and composing what changed
 * (bl_view_update). The copy to the screen is the blitter's, not
 * counted here. `make rvbench` runs it too.
 */

#include "../../bl_view.h"

#ifdef HOST
#include <stdio.h>
#define PUT(c) putchar(c)
#else
#define PUT(c) (*(volatile unsigned char *)0xf0000000 = (unsigned char)(c))
#endif

static void puts_(const char *s)
{
	while (*s)
		PUT(*s++);
}

static void putu(uint64_t v)
{
	char b[24];
	int n = 0;

	do {
		b[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v);
	while (n)
		PUT(b[--n]);
}

#ifdef HOST
static uint64_t cycles(void) { return 0; }
#else
static uint64_t cycles(void)
{
	uint32_t lo, hi, hi2;

	do {
		__asm__ volatile ("rdcycleh %0" : "=r"(hi));
		__asm__ volatile ("rdcycle %0" : "=r"(lo));
		__asm__ volatile ("rdcycleh %0" : "=r"(hi2));
	} while (hi != hi2);
	return (uint64_t)hi << 32 | lo;
}

void *memset(void *d, int c, unsigned long n)
{
	unsigned char *p = d;

	while (n--)
		*p++ = (unsigned char)c;
	return d;
}

void *memcpy(void *d, const void *s, unsigned long n)
{
	unsigned char *p = d;
	const unsigned char *q = s;

	while (n--)
		*p++ = *q++;
	return d;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return (unsigned char)*a - (unsigned char)*b;
}

char *strcpy(char *d, const char *s)
{
	char *r = d;

	while ((*d++ = *s++))
		;
	return r;
}

unsigned long strlen(const char *s)
{
	unsigned long n = 0;

	while (s[n])
		n++;
	return n;
}

char *strncpy(char *d, const char *s, unsigned long n)
{
	unsigned long i = 0;

	for (; i < n && s[i]; i++)
		d[i] = s[i];
	for (; i < n; i++)
		d[i] = 0;
	return d;
}

/* the view's panel prints with snprintf: a small one, enough for it */
#include <stdarg.h>
int snprintf(char *out, unsigned long cap, const char *fmt, ...)
{
	va_list ap;
	unsigned long n = 0;

	va_start(ap, fmt);
	for (; *fmt; fmt++) {
		char tmp[16];
		const char *s = tmp;
		int k = 0;

		if (*fmt != '%') {
			if (n + 1 < cap)
				out[n] = *fmt;
			n++;
			continue;
		}
		fmt++;
		if (*fmt == 's') {
			s = va_arg(ap, const char *);
		} else if (*fmt == 'd') {
			int v = va_arg(ap, int);
			unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
			char r[12];
			int m = 0;

			do {
				r[m++] = (char)('0' + u % 10);
				u /= 10;
			} while (u);
			if (v < 0)
				tmp[k++] = '-';
			while (m)
				tmp[k++] = r[--m];
			tmp[k] = 0;
		} else {
			tmp[0] = *fmt;
			tmp[1] = 0;
		}
		for (; *s; s++) {
			if (n + 1 < cap)
				out[n] = *s;
			n++;
		}
	}
	va_end(ap);
	if (cap)
		out[n < cap ? n : cap - 1] = 0;
	return (int)n;
}
#endif

#ifndef RVVIEW_LIB
#define WORDS (14400 + 1)
static uint32_t mem[WORDS];
static bl_canvas_t cv;
static bl_view_t V;
static bl_play_t P;
static uint32_t shown_px;

static void show(int x, int y, int w, int h)
{
	(void)x;
	(void)y;
	shown_px += (uint32_t)(w * h);
}

static void face(const char *name, int w, int h, int planes, int screen)
{
	uint64_t phys = 0, draw = 0, worst = 0, c0, c1, c2;
	uint32_t frames = 0, k;

	bl_play_init(&P, 7);
	bl_cv_setup(&cv, mem, WORDS, w, h, planes, bl_inks, 0);
	P.desk = !screen;
	bl_view_layout(&V, &P, w, h, screen != 0, planes);
	bl_view_update(&V, &P, &cv, show);
	bl_play_hand_place(&P);
	bl_play_set_power(&P, 1000);
	shown_px = 0;
	for (k = 0; k < 5; k++) {
		bl_play_shoot(&P);
		while (P.state == BL_ST_RUN && frames < 5000) {
			c0 = cycles();
			bl_play_frame(&P);
			c1 = cycles();
			bl_view_update(&V, &P, &cv, show);
			c2 = cycles();
			phys += c1 - c0;
			draw += c2 - c1;
			if (c2 - c0 > worst)
				worst = c2 - c0;
			frames++;
		}
		if (P.state == BL_ST_PLACE)
			bl_play_hand_place(&P);
		bl_play_set_power(&P, 400);
		bl_play_turn(&P, 0x30000000);
	}
	puts_(name);
	puts_(": frames ");
	putu(frames);
	puts_(" physics_mean ");
	putu(phys / frames);
	puts_(" draw_mean ");
	putu(draw / frames);
	puts_(" worst ");
	putu(worst);
	puts_(" px_a_frame ");
	putu(shown_px / frames);
	puts_("\n");
}

int main(void)
{
	face("screen16", 320, 240, 4, 1);
	face("screen_mono", 320, 240, 0, 1);
	face("desk_mono", 600, 380, 0, 0);
	puts_("done\n");
	return 0;
}
#endif /* RVVIEW_LIB */
