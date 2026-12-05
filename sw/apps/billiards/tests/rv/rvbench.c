/*
 * Zeitlos billiards -- what the physics costs on the board's CPU.
 *
 * Built for rv32im with no library and run on the simulator's RV32IM
 * interpreter (sim/cpu.c) under its cycle model (sim/cost.c), by
 * tests/rv/rvhost.c: `make rvbench`. It prints, through the UART at
 * 0xf0000000, the cycles each kind of work takes:
 *
 *   frame     the worst 1/60 s of a shot shown as it happens
 *   shot      a whole shot run to rest, as the AI runs its candidates
 *   break     the 8-ball break
 *
 * With ZSIM_COST unset the counts are instructions. It also prints a
 * hash of the table after every shot; built for the host with -DHOST
 * (where the counts are 0) it must print the same hashes: the board
 * and the build machine compute the same shots, bit for bit.
 */

#include "../../bl_phys.h"
#include "../../bl_rack.h"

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

static void puthex(uint32_t v)
{
	int k;

	for (k = 28; k >= 0; k -= 4)
		PUT("0123456789abcdef"[(v >> k) & 15]);
}

#ifdef HOST
static uint64_t cycles(void)
{
	return 0;
}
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
#endif

static bl_table_t tab;
static bl_sim_t sim;

static void line(const char *what, uint64_t v)
{
	puts_(what);
	putu(v);
	puts_("\n");
}

/* place n balls at random, strike the first */
static void random_table(int n, uint32_t *seed)
{
	int i, tries;
	bl_cue_t cue;

	bl_sim_init(&sim, &tab, n);
	for (i = 0; i < n; i++) {
		for (tries = 0; tries < 100; tries++) {
			bl_q16 x = tab.k.r + (bl_q16)(bl_rand(seed) % (uint32_t)(tab.w - 2 * tab.k.r));
			bl_q16 y = tab.k.r + (bl_q16)(bl_rand(seed) % (uint32_t)(tab.h - 2 * tab.k.r));

			if (bl_free_spot(&sim, x, y, -1)) {
				bl_place(&sim, i, x, y);
				break;
			}
		}
	}
	cue.speed = BL_MM(500) + (bl_q16)(bl_rand(seed) % (uint32_t)BL_MM(3500));
	cue.aim = bl_rand(seed);
	cue.side = (bl_q16)(bl_rand(seed) % 60000) - 30000;
	cue.height = (bl_q16)(bl_rand(seed) % 60000) - 30000;
	cue.elev = 0;
	bl_strike(&sim, 0, &cue);
}

int main(void)
{
	uint32_t seed = 12345;
	uint64_t c0, c1, worst = 0, total = 0, shots_total = 0, sim_time = 0;
	uint32_t shots_hash = 0;
	int k, frames = 0, n, i;
	const int NSHOTS = 20;
	bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX];

	bl_table_build(&tab, BL_TABLE_POOL9);
#ifdef ONLY_BREAK
	goto the_break;
#endif

	/* shown as it happens: the worst frame, and the average */
	for (k = 0; k < NSHOTS; k++) {
		random_table(16, &seed);
		while (sim.moving) {
			c0 = cycles();
			bl_advance(&sim, BL_SEC / 60);
			c1 = cycles();
			if (c1 - c0 > worst)
				worst = c1 - c0;
			total += c1 - c0;
			frames++;
		}
	}
	line("frame_worst ", worst);
	line("frame_mean ", total / (uint64_t)frames);

	/* run to rest at once, as the AI does */
	seed = 12345;
	for (k = 0; k < NSHOTS; k++) {
		random_table(16, &seed);
		c0 = cycles();
		bl_run(&sim, 60 * BL_SEC);
		c1 = cycles();
		shots_total += c1 - c0;
		sim_time += (uint64_t)sim.t;
		shots_hash = shots_hash * 31 + bl_hash(&sim);
	}
	line("shot_mean ", shots_total / NSHOTS);
	puts_("hash_shots ");
	puthex(shots_hash);
	puts_("\n");
	line("shot_seconds_x100 ", sim_time * 100 / NSHOTS / BL_SEC);

	/* the break, at 9 m/s: the contact with the rack, then the rest */
#ifdef ONLY_BREAK
the_break:
#endif
	n = bl_rack_shape(&tab, BL_RACK_TRIANGLE15, tab.foot_x, tab.h / 2, 1, px, py);
	bl_sim_init(&sim, &tab, n + 1);
	bl_place(&sim, 0, tab.head_x, tab.h / 2);
	for (i = 0; i < n; i++)
		bl_place(&sim, i + 1, px[i], py[i]);
	{
		bl_cue_t cue = { BL_MM(5945), 0, 0, -BL_ONE / 10, 0 };

		bl_strike(&sim, 0, &cue);
	}
	worst = 0;
	c0 = cycles();
	while (sim.moving) {
		uint64_t a = cycles();

		bl_advance(&sim, BL_SEC / 60);
		if (cycles() - a > worst)
			worst = cycles() - a;
	}
	c1 = cycles();
	line("break_total ", c1 - c0);
	line("break_worst_frame ", worst);
	line("break_events ", (uint64_t)sim.nev);
	puts_("hash_break ");
	puthex(bl_hash(&sim));
	puts_("\n");
	puts_("done\n");
	return 0;
}
