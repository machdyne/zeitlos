/*
 * Zeitlos billiards -- runs rvbench.bin on the simulator's CPU.
 *
 * sim/cpu.c is the RV32IM interpreter and sim/cost.c its cycle model
 * (ZSIM_COST=ddr3, sdram, lakritz, lakritz_dc; unset: instructions).
 * This supplies the bus: 4 MB of RAM from 0x80000000 (where apps run,
 * and what the cycle model caches), and the UART at
 * 0xf0000000 going to stdout. Nothing else of the machine is needed.
 *
 *   rvhost rvbench.bin
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "cost.h"

#define BASE 0x80000000u
#define RAM (4u << 20)

static uint8_t ram[RAM];

uint8_t bus_read8(machine_t *m, uint32_t a)
{
	(void)m;
	return a - BASE < RAM ? ram[a - BASE] : 0;
}

uint16_t bus_read16(machine_t *m, uint32_t a)
{
	return (uint16_t)(bus_read8(m, a) | bus_read8(m, a + 1) << 8);
}

uint32_t bus_read32(machine_t *m, uint32_t a)
{
	return (uint32_t)bus_read16(m, a) | (uint32_t)bus_read16(m, a + 2) << 16;
}

void bus_write8(machine_t *m, uint32_t a, uint8_t v)
{
	(void)m;
	if (a == 0xf0000000u) {
		putchar(v);
		fflush(stdout);
	} else if (a - BASE < RAM) {
		ram[a - BASE] = v;
	}
}

void bus_write16(machine_t *m, uint32_t a, uint16_t v)
{
	bus_write8(m, a, (uint8_t)v);
	bus_write8(m, a + 1, (uint8_t)(v >> 8));
}

void bus_write32(machine_t *m, uint32_t a, uint32_t v)
{
	bus_write16(m, a, (uint16_t)v);
	bus_write16(m, a + 2, (uint16_t)(v >> 16));
}

/* the simulator's optional rotate instructions: not used here */
int zs_rot(void)
{
	return 0;
}

static uint32_t hist[RAM / 4];

int main(int argc, char **argv)
{
	static machine_t m;
	cpu_t cpu;
	FILE *f;
	size_t n;
	const char *prof = getenv("RVPROF");

	if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
		fprintf(stderr, "usage: rvhost rvbench.bin\n");
		return 2;
	}
	n = fread(ram, 1, RAM, f);
	fclose(f);
	fprintf(stderr, "rvhost: %zu bytes, cycle model %s\n", n,
		getenv("ZSIM_COST") ? getenv("ZSIM_COST") : "off (instructions)");
	cpu_reset(&cpu, BASE, BASE + RAM);
	for (;;) {
		if (prof && cpu.pc - BASE < RAM)
			hist[(cpu.pc - BASE) / 4]++;
		if (cpu_step(&cpu, &m) < 0) {
			if (cpu.trapped == 2)
				break;
			fprintf(stderr, "rvhost: illegal instruction at %08x\n", cpu.trap_pc);
			return 1;
		}
	}
	fprintf(stderr, "rvhost: %llu instructions\n", (unsigned long long)cpu.insn_count);
	/* RVPROF=file: instructions executed at each address, for tests/rv/rvprof.py */
	if (prof && (f = fopen(prof, "w"))) {
		uint32_t i;

		for (i = 0; i < RAM / 4; i++)
			if (hist[i])
				fprintf(f, "%08x %u\n", BASE + i * 4, hist[i]);
		fclose(f);
	}
	return 0;
}
