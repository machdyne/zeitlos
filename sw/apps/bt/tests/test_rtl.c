/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for the Realtek firmware loader (../rtlfw.c, and its step in
 * ../hci.c's bring-up), with firmware files made up here in the
 * "Realtech" layout and a Realtek controller modelled in ROM mode: it
 * answers Read Local Version as an RTL8761BU's ROM does until a whole
 * patch has been downloaded, then as patched, and checks every download
 * command -- its index, its bytes -- against what it should be sent.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "../hci.h"
#include "../rtlfw.h"
#include "../../../common/zusbbt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// -- firmware files, in memory --

static uint8_t fwf[70000], cfg[64];
static int fw_len, cfg_len = -1;
static uint8_t want[70000];         // what should be sent
static int want_len;

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (int)(v & 0xffff)); put16(p + 2, (int)(v >> 16)); }

// Three patches for chip IDs 1, 2, 3 (ROM versions 0, 1, 2); patch k
// `lens[k]` bytes of a pattern; the project ID `project`.
static void make_fw(int project, const int lens[3])
{
	int at = 14 + 8 * 3, k, i;
	memcpy(fwf, "Realtech", 8);
	put32(fwf + 8, 0x44332211u);
	put16(fwf + 12, 3);
	for (k = 0; k < 3; k++) {
		put16(fwf + 14 + 2 * k, k + 1);
		put16(fwf + 14 + 6 + 2 * k, lens[k]);
		put32(fwf + 14 + 12 + 4 * k, (uint32_t)at);
		for (i = 0; i < lens[k]; i++) fwf[at + i] = (uint8_t)(k * 50 + i * 7 + (i >> 8));
		at += lens[k];
	}
	// instructions, read backwards from the end: another (op 5, two
	// bytes), nearer the end, then the project ID (op 0, one byte)
	fwf[at++] = (uint8_t)project; fwf[at++] = 1; fwf[at++] = 0x00;
	fwf[at++] = 0xaa; fwf[at++] = 0xbb; fwf[at++] = 2; fwf[at++] = 0x05;
	fwf[at++] = 0x51; fwf[at++] = 0x04; fwf[at++] = 0xfd; fwf[at++] = 0x77;
	fw_len = at;
}

// What patch `k` and the config become, sent.
static void make_want(int k)
{
	int off = 14 + 24, i;
	for (i = 0; i < k; i++) off += (fwf[14 + 6 + 2 * i] | fwf[14 + 6 + 2 * i + 1] << 8);
	{
		int l = fwf[14 + 6 + 2 * k] | fwf[14 + 6 + 2 * k + 1] << 8;
		memcpy(want, fwf + off, (size_t)l);
		memcpy(want + l - 4, fwf + 8, 4);
		want_len = l;
	}
	if (cfg_len > 0) { memcpy(want + want_len, cfg, (size_t)cfg_len); want_len += cfg_len; }
}

static int io_size(void *up, int file)
{
	(void)up;
	return file == 0 ? fw_len : cfg_len;
}

static int io_read(void *up, int file, uint32_t off, uint8_t *buf, int n)
{
	const uint8_t *src = file == 0 ? fwf : cfg;
	int len = file == 0 ? fw_len : cfg_len;
	(void)up;
	if (len < 0 || (int)off > len) return -1;
	if ((int)off + n > len) n = len - (int)off;
	memcpy(buf, src + off, (size_t)n);
	return n;
}

static const rtlfw_io_t io = { NULL, io_size, io_read };

// -- rtlfw alone --

static void test_parse(void)
{
	static const int lens[3] = { 300, 1000, 40 };
	rtlfw_t f;
	const rtlfw_ic_t *ic = rtlfw_ic(0x005d, 0x8761, 0xb, 0xa);
	uint8_t out[RTLFW_FRAG + 1], got[70000];
	int k, n, at = 0;

	CHECK(ic && !strcmp(ic->name, "rtl8761bu"));
	CHECK(!rtlfw_ic(0x000a, 0x8761, 0xb, 0xa));        // not Realtek's
	CHECK(!rtlfw_ic(0x005d, 0x1234, 0xb, 0xa));        // patched already

	make_fw(14, lens);
	cfg_len = -1;
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_OK);
	CHECK(f.project == 14 && f.patch_len == 1000 && f.config_len == 0);
	CHECK(f.total == 1000 && f.frags == 1000 / 252 + 1);
	make_want(1);
	for (k = 0; k < f.frags; k++) {
		n = rtlfw_fragment(&f, k, out);
		CHECK(n >= 1 && out[0] == (k == f.frags - 1 ? (0x80 | k) : k));
		memcpy(got + at, out + 1, (size_t)(n - 1));
		at += n - 1;
	}
	CHECK(at == want_len && !memcmp(got, want, (size_t)at));
	CHECK(!memcmp(got + 996, "\x11\x22\x33\x44", 4));   // the version, last

	// with a config
	memset(cfg, 0x5c, 20);
	cfg_len = 20;
	CHECK(rtlfw_prepare(&f, ic, 0, &io) == RTLFW_OK && f.total == 320);
	make_want(0);
	for (at = 0, k = 0; k < f.frags; k++) {
		n = rtlfw_fragment(&f, k, out);
		memcpy(got + at, out + 1, (size_t)(n - 1));
		at += n - 1;
	}
	CHECK(at == want_len && !memcmp(got, want, (size_t)at));

	// what is wrong with a file
	cfg_len = -1;
	CHECK(rtlfw_prepare(&f, ic, 7, &io) == RTLFW_E_NOPATCH);
	make_fw(8, lens);
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_E_PROJECT);
	make_fw(14, lens);
	fwf[fw_len - 1] = 0;
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_E_FORMAT);
	make_fw(14, lens);
	fwf[0] = 'X';
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_E_FORMAT);
	fw_len = -1;
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_E_NOFILE);
	{
		const rtlfw_ic_t *d = rtlfw_ic(0x005d, 0x8723, 0xd, 0x8);   // wants a config
		make_fw(9, lens);
		CHECK(d && rtlfw_prepare(&f, d, 1, &io) == RTLFW_E_NOCONFIG);
	}
}

// The index past 0x7f: 0..127, then 1, 2, ...; and a length that is a
// multiple of 252 ends with an empty piece.
static void test_long(void)
{
	static const int lens[3] = { 10, 40000, 252 * 4 };
	rtlfw_t f;
	const rtlfw_ic_t *ic = rtlfw_ic(0x005d, 0x8761, 0xb, 0xa);
	uint8_t out[RTLFW_FRAG + 1];
	int k, ok = 1;
	make_fw(14, lens);
	cfg_len = -1;
	CHECK(rtlfw_prepare(&f, ic, 1, &io) == RTLFW_OK && f.frags == 40000 / 252 + 1);
	for (k = 0; k < f.frags; k++) {
		int want_i = k <= 0x7f ? k : (k & 0x7f) + 1;
		rtlfw_fragment(&f, k, out);
		if (k == f.frags - 1) want_i |= 0x80;
		if (out[0] != (uint8_t)want_i) ok = 0;
	}
	CHECK(ok);
	rtlfw_fragment(&f, 128, out);
	CHECK(out[0] == 1);
	CHECK(rtlfw_prepare(&f, ic, 2, &io) == RTLFW_OK && f.frags == 5);
	CHECK(rtlfw_fragment(&f, 4, out) == 1 && out[0] == 0x84);
}

// -- in the bring-up: a Realtek controller in ROM mode --

typedef struct { uint32_t at; int len; uint8_t b[80]; } ev_t;
static ev_t evq[64];
static int evn;
static uint32_t now;
static hci_t h;
static int patched, resets, refuse_at = -1;
static uint8_t rx[70000];
static int rx_len, next_frag, bad_index, done_seen;

static void ev(const uint8_t *p, int n)
{
	evq[evn].at = now + 1;
	evq[evn].len = n;
	memcpy(evq[evn].b, p, (size_t)n);
	evn++;
}

static void complete(uint16_t op, const uint8_t *r, int n)
{
	uint8_t e[80];
	e[0] = HCI_EV_CMD_COMPLETE; e[1] = (uint8_t)(3 + n); e[2] = 1;
	e[3] = (uint8_t)op; e[4] = (uint8_t)(op >> 8);
	memcpy(e + 5, r, (size_t)n);
	ev(e, 5 + n);
}

static int ctl(void *ctx, uint8_t type, const uint8_t *p, int len)
{
	uint16_t op = (uint16_t)(p[0] | p[1] << 8);
	uint8_t r[16];
	(void)ctx; (void)len;
	memset(r, 0, sizeof r);
	if (type != Z_USBBT_CMD) return 0;
	switch (op) {
	case HCI_RESET:
		resets++;
		complete(op, r, 1);
		break;
	case HCI_READ_LOCAL_VERSION:
		r[1] = 0xa; put16(r + 2, 0xb); r[4] = 0xa; put16(r + 5, 0x005d);
		put16(r + 7, patched ? 0x9c3e : 0x8761);
		complete(op, r, 9);
		break;
	case RTLFW_OP_READ_ROM:
		r[1] = 1;                                   // ROM version 1
		complete(op, r, 2);
		break;
	case RTLFW_OP_DOWNLOAD: {
		int idx = p[3], n = p[2] - 1;
		int want_i = next_frag <= 0x7f ? next_frag : (next_frag & 0x7f) + 1;
		if (next_frag == refuse_at) { r[0] = 0x0c; complete(op, r, 2); break; }
		if ((idx & 0x7f) != (want_i & 0x7f)) bad_index++;
		memcpy(rx + rx_len, p + 4, (size_t)n);
		rx_len += n;
		next_frag++;
		if (idx & 0x80) { done_seen = 1; patched = 1; }
		r[1] = (uint8_t)idx;
		complete(op, r, 2);
		break;
	}
	default:
		complete(op, r, 1);
	}
	return 0;
}

static int fw_check(void *up, const hci_info_t *in)
{
	(void)up;
	return rtlfw_ic(in->manuf, in->lmp_sub, in->hci_rev, in->hci_ver) != NULL;
}

static rtlfw_t rf;
static int fw_begin(void *up, uint8_t rom)
{
	int e = rtlfw_prepare(&rf, rtlfw_ic(0x005d, 0x8761, 0xb, 0xa), rom, &io);
	(void)up;
	return e ? e : rf.frags;
}
static int fw_frag(void *up, int k, uint8_t *out) { (void)up; return rtlfw_fragment(&rf, k, out); }
static int fw_done_ok = -1;
static void fw_done(void *up, int ok) { (void)up; fw_done_ok = ok; }
static const hci_fw_t fwops = { RTLFW_OP_READ_ROM, RTLFW_OP_DOWNLOAD, fw_check, fw_begin, fw_frag, fw_done };

static void bringup(void)
{
	int steps;
	memset(&h, 0, sizeof h);
	h.send = ctl;
	h.fw = &fwops;
	evn = 0; patched = 0; resets = 0; rx_len = 0; next_frag = 0; bad_index = 0; done_seen = 0;
	fw_done_ok = -1;
	hci_start(&h);
	for (steps = 0; steps < 20000 && h.state == HCI_INIT; steps++) {
		while (evn) {
			ev_t e = evq[0];
			memmove(evq, evq + 1, sizeof evq[0] * (size_t)(evn - 1));
			evn--;
			h.now = now;
			hci_event(&h, e.b, e.len);
		}
		h.now = now;
		hci_step(&h);
		now += 5;
	}
}

static void test_bringup(void)
{
	static const int lens[3] = { 300, 30000, 40 };
	make_fw(14, lens);
	cfg_len = -1;
	make_want(1);
	bringup();
	CHECK(h.state == HCI_READY);
	CHECK(h.info.fw == HCI_FW_LOADED && h.info.fw_rom == 1);
	CHECK(done_seen && !bad_index && fw_done_ok == 1);
	CHECK(rx_len == want_len && !memcmp(rx, want, (size_t)rx_len));
	CHECK(resets == 2);                             // and again, patched
	CHECK(h.info.lmp_sub == 0x9c3e);

	// no file: up from its ROM, and said why
	fw_len = -1;
	bringup();
	CHECK(h.state == HCI_READY && h.info.fw == RTLFW_E_NOFILE && resets == 1);

	// the controller refuses a piece: up from its ROM, once, no loop
	make_fw(14, lens);
	refuse_at = 5;
	bringup();
	CHECK(h.state == HCI_READY && h.info.fw == HCI_FW_FAILED && fw_done_ok == 0);
	CHECK(resets == 2);
	refuse_at = -1;

	// not a Realtek in ROM mode: nothing asked
	h.fw = NULL;
}

int main(void)
{
	test_parse();
	test_long();
	test_bringup();
	printf("test_rtl: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
