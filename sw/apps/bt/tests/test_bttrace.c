/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for `bt trace` (../bttrace.c): the btsnoop file it writes,
 * byte by byte -- the header, each record's fields, the flags for each
 * direction and kind, a known timestamp, buffering across the 2 KB
 * buffer, the size cap, a write that fails.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../bttrace.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static uint8_t file[1 << 20];
static int flen, writes, fail_writes;

static int wr(void *up, const uint8_t *p, int n)
{
	(void)up;
	writes++;
	if (fail_writes) return -1;
	memcpy(file + flen, p, (size_t)n);
	flen += n;
	return n;
}

static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int main(void)
{
	static bttrace_t t;
	static const uint8_t reset[3] = { 0x03, 0x0c, 0x00 };
	static const uint8_t cc[6] = { 0x0e, 0x04, 0x01, 0x03, 0x0c, 0x00 };
	static uint8_t acl[300];
	const uint8_t *r;
	int k;

	t.write = wr;
	t.max = 1 << 20;
	CHECK(bttrace_start(&t) == 0 && t.on);
	CHECK(flen == 16 && !memcmp(file, "btsnoop\0", 8));
	CHECK(be32(file + 8) == 1 && be32(file + 12) == 1002);

	// a command out, at 1970-01-01 00:00:01.5
	bttrace_packet(&t, 0, 1, reset, 3, 1500000);
	// an event in, ACL in and out
	bttrace_packet(&t, 1, 4, cc, 6, 1500100);
	memset(acl, 0x5a, sizeof acl);
	bttrace_packet(&t, 1, 2, acl, 12, 1500200);
	bttrace_packet(&t, 0, 2, acl, 300, 1500300);
	CHECK(flen == 16);                      // buffered
	CHECK(bttrace_flush(&t) == 0);
	CHECK(flen == 16 + (24 + 4) + (24 + 7) + (24 + 13) + (24 + 301));

	r = file + 16;
	CHECK(be32(r) == 4 && be32(r + 4) == 4);        // lengths, type byte included
	CHECK(be32(r + 8) == 2);                        // out, a command
	CHECK(be32(r + 12) == 0);
	{
		// 1.5 s after 1970, in microseconds since the format's 0 AD
		uint64_t ts = (uint64_t)be32(r + 16) << 32 | be32(r + 20);
		CHECK(ts == 0x00dcddb30f2f8000ull + 1500000);
	}
	CHECK(r[24] == 1 && !memcmp(r + 25, reset, 3));
	r += 28;
	CHECK(be32(r + 8) == 3 && r[24] == 4 && !memcmp(r + 25, cc, 6));  // in, an event
	r += 31;
	CHECK(be32(r + 8) == 1 && r[24] == 2 && be32(r) == 13);           // in, data
	r += 37;
	CHECK(be32(r + 8) == 0 && r[24] == 2 && be32(r) == 301 && r[25 + 299] == 0x5a);   // out, data
	CHECK(t.packets == 4 && t.bytes == (uint32_t)flen);

	// many: the buffer fills and goes out by itself
	writes = 0;
	for (k = 0; k < 100; k++) bttrace_packet(&t, 1, 4, cc, 6, 2000000 + (uint64_t)k);
	CHECK(writes >= 1);
	bttrace_flush(&t);
	CHECK(t.bytes == (uint32_t)flen);

	// the cap: past it, packets are counted as dropped, the file stays whole
	t.max = t.bytes + 3 * 31;
	for (k = 0; k < 5; k++) bttrace_packet(&t, 1, 4, cc, 6, 3000000);
	bttrace_flush(&t);
	CHECK(t.full && t.dropped == 2 && t.bytes <= t.max && t.bytes == (uint32_t)flen);

	// a write that fails: off, nothing more taken
	fail_writes = 1;
	t.max = 1 << 20;
	t.full = 0;
	bttrace_packet(&t, 1, 4, cc, 6, 4000000);
	CHECK(bttrace_flush(&t) != 0 && !t.on);
	bttrace_packet(&t, 1, 4, cc, 6, 4000001);
	CHECK(t.n == 0);

	// The first records as a file, for tools/btsnoop.py (the Makefile
	// runs it on this).
	{
		FILE *f = fopen("/tmp/test_bttrace.log", "wb");
		if (f) { fwrite(file, 1, (size_t)(16 + 28 + 31 + 37 + 325), f); fclose(f); }
	}

	printf("test_bttrace: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
