/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for bt's HCI layer (../hci.c) and its text (../bttext.c),
 * against a controller model written here from the Core Specification
 * (Vol 4 Part E): it answers each command as a controller does, with
 * Command Complete or Command Status and the events that follow.
 *
 * Controllers modelled:
 *   csr        BT 4.0, Classic and LE, everything accepted
 *   old        BT 2.1, no LE (LE_Read_Buffer_Size: Unknown Command),
 *              refuses inquiry mode 2 and the full event mask
 *   mute       never answers Reset
 *   slow       answers with no credits left, then a NOP that gives one
 *   dropper    loses one command's answer (a timeout must recover)
 *
 * And a scan: an extended inquiry result with a name, a result with
 * RSSI and no name (asked for), one whose name never comes (cancelled),
 * LE advertising with names and appearances, more devices than fit.
 * Throughout: no command the clone CSR8510s mishandle is ever sent.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "../hci.h"
#include "../bttext.h"
#include "../../../common/zusbbt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// -- the controller model --

#define M_CSR   0
#define M_OLD   1
#define M_MUTE  2
#define M_SLOW  3
#define M_DROP  4

static int model;
static uint32_t now;

// events waiting to be delivered, and when
typedef struct { uint32_t at; int len; uint8_t b[260]; } ev_t;
static ev_t evq[256];
static int evn;

static uint16_t sent_ops[128];
static int n_sent;
static int bad_format, forbidden, ring_full_once;
static int slow_done, drop_done;
static int inquiry_on, le_scan_on, le_params, inq_mode = 0;
static int names_asked, names_cancelled;
static int adv_many;            // send more LE devices than HCI_SCAN_MAX

static void ev_push(uint32_t delay, const uint8_t *b, int len)
{
	if (evn >= 256) return;
	evq[evn].at = now + delay;
	evq[evn].len = len;
	memcpy(evq[evn].b, b, (size_t)len);
	evn++;
}

static void cmd_complete(uint16_t op, uint8_t ncmd, const uint8_t *ret, int n)
{
	uint8_t b[260];
	b[0] = HCI_EV_CMD_COMPLETE;
	b[1] = (uint8_t)(3 + n);
	b[2] = ncmd;
	b[3] = (uint8_t)op;
	b[4] = (uint8_t)(op >> 8);
	if (n) memcpy(b + 5, ret, (size_t)n);
	ev_push(1, b, 5 + n);
}

static void cmd_status(uint16_t op, uint8_t st)
{
	uint8_t b[6] = { HCI_EV_CMD_STATUS, 4, st, 1, (uint8_t)op, (uint8_t)(op >> 8) };
	ev_push(1, b, 6);
}

static void st_only(uint16_t op, uint8_t st)
{
	cmd_complete(op, 1, &st, 1);
}

static const uint8_t ADDR_A[6] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 };  // EIR named
static const uint8_t ADDR_B[6] = { 0x11, 0x12, 0x13, 0x14, 0x15, 0x16 };  // RSSI, asked
static const uint8_t ADDR_C[6] = { 0x21, 0x22, 0x23, 0x24, 0x25, 0x26 };  // never answers
static const uint8_t ADDR_L[6] = { 0x31, 0x32, 0x33, 0x34, 0x35, 0xc6 };  // LE mouse

static void inquiry_results(void)
{
	uint8_t b[260];
	// Extended: Rii-like keyboard+touchpad, class 0x0025c0, name in EIR
	memset(b, 0, sizeof b);
	b[0] = HCI_EV_EXT_INQUIRY_RESULT; b[1] = 255;
	b[2] = 1;
	memcpy(b + 3, ADDR_A, 6);
	b[9] = 1;                       // psrm
	b[10] = 0;
	b[11] = 0xc0; b[12] = 0x25; b[13] = 0x00;     // class: peripheral, combo
	b[14] = 0x34; b[15] = 0x12;     // clock offset
	b[16] = (uint8_t)-48;           // RSSI
	// EIR: flags, complete name "Rii i8+"
	b[17] = 2; b[18] = 0x01; b[19] = 0x06;
	b[20] = 8; b[21] = 0x09; memcpy(b + 22, "Rii i8+", 7);
	ev_push(300, b, 257);
	// With RSSI, no name: a phone
	memset(b, 0, sizeof b);
	b[0] = HCI_EV_INQUIRY_RESULT_RSSI; b[1] = 15;
	b[2] = 1;
	memcpy(b + 3, ADDR_B, 6);
	b[9] = 1; b[10] = 0;
	b[11] = 0x0c; b[12] = 0x02; b[13] = 0x5a;     // phone
	b[14] = 0x00; b[15] = 0x10;
	b[16] = (uint8_t)-70;
	ev_push(600, b, 17);
	// Plain (mode 0) result: a device that will never give its name
	memset(b, 0, sizeof b);
	b[0] = HCI_EV_INQUIRY_RESULT; b[1] = 15;
	b[2] = 1;
	memcpy(b + 3, ADDR_C, 6);
	b[9] = 1;
	b[12] = 0x04; b[13] = 0x01; b[14] = 0x00;     // computer
	b[15] = 0x00; b[16] = 0x00;
	ev_push(800, b, 17);
}

static void adv(const uint8_t *addr, uint8_t type, const char *name, uint16_t app, int8_t rssi, uint32_t delay)
{
	uint8_t b[60];
	int nl = name ? (int)strlen(name) : 0, dl = 0, n;
	uint8_t d[40];
	if (nl) { d[dl++] = (uint8_t)(nl + 1); d[dl++] = 0x09; memcpy(d + dl, name, (size_t)nl); dl += nl; }
	if (app) { d[dl++] = 3; d[dl++] = 0x19; d[dl++] = (uint8_t)app; d[dl++] = (uint8_t)(app >> 8); }
	b[0] = HCI_EV_LE_META;
	b[2] = HCI_LE_ADV_REPORT;
	b[3] = 1;
	b[4] = 0;                       // ADV_IND
	b[5] = type;
	memcpy(b + 6, addr, 6);
	b[12] = (uint8_t)dl;
	memcpy(b + 13, d, (size_t)dl);
	b[13 + dl] = (uint8_t)rssi;
	n = 14 + dl;
	b[1] = (uint8_t)(n - 2);
	ev_push(delay, b, n);
}

static int controller(void *ctx, uint8_t type, const uint8_t *p, int len)
{
	uint16_t op;
	uint8_t r[80];
	(void)ctx;
	if (type != Z_USBBT_CMD) { bad_format++; return 0; }
	// A full ring, once: the layer must try again later.
	if (!ring_full_once) { ring_full_once = 1; return -1; }
	if (len < 3 || p[2] != len - 3) bad_format++;
	op = (uint16_t)(p[0] | p[1] << 8);
	if (n_sent < 128) sent_ops[n_sent++] = op;
	// What the clones mishandle: Set Event Filter, Read/Write/Delete
	// Stored Link Key, Write Default Erroneous Data Reporting.
	if (op == HCI_OP(3, 0x05) || op == HCI_OP(3, 0x0d) || op == HCI_OP(3, 0x11) ||
	    op == HCI_OP(3, 0x12) || op == HCI_OP(3, 0x5b)) forbidden++;

	if (model == M_MUTE) return 0;
	if (model == M_DROP && op == HCI_READ_BD_ADDR && !drop_done) { drop_done = 1; return 0; }

	memset(r, 0, sizeof r);
	switch (op) {
	case HCI_RESET:
		if (model == M_SLOW && !slow_done) {
			// Complete, but no credits; a NOP 50 ms later gives one.
			uint8_t z = 0;
			slow_done = 1;
			cmd_complete(op, 0, &z, 1);
			now += 50;
			cmd_complete(0, 1, NULL, 0);
			now -= 50;
			evq[evn - 1].at += 50;
			return 0;
		}
		st_only(op, 0);
		break;
	case HCI_READ_LOCAL_VERSION:
		r[0] = 0;
		r[1] = model == M_OLD ? 4 : 6;          // HCI 2.1 / 4.0
		r[2] = 0x20; r[3] = 0x0c;               // revision 0x0c20
		r[4] = model == M_OLD ? 4 : 6;
		r[5] = 0x0a; r[6] = 0x00;               // CSR
		r[7] = 0x20; r[8] = 0x0c;
		cmd_complete(op, 1, r, 9);
		break;
	case HCI_READ_BD_ADDR:
		r[0] = 0;
		r[1] = 0x5e; r[2] = 0x7d; r[3] = 0x02; r[4] = 0x38; r[5] = 0xc1; r[6] = 0xa4;
		cmd_complete(op, 1, r, 7);
		break;
	case HCI_READ_BUFFER_SIZE:
		r[0] = 0; r[1] = 0x36; r[2] = 0x01;     // ACL 310
		r[3] = 64; r[4] = 8; r[5] = 0; r[6] = 8; r[7] = 0;
		cmd_complete(op, 1, r, 8);
		break;
	case HCI_READ_LOCAL_FEATURES:
		r[0] = 0; memset(r + 1, 0xff, 8);
		cmd_complete(op, 1, r, 9);
		break;
	case HCI_READ_LOCAL_COMMANDS:
		{
			uint8_t c[65];
			memset(c, 0xff, sizeof c);
			c[0] = 0;
			cmd_complete(op, 1, c, 65);
		}
		break;
	case HCI_READ_LOCAL_NAME:
		{
			uint8_t nm[249];
			memset(nm, 0, sizeof nm);
			memcpy(nm + 1, "CSR8510 A10", 11);
			cmd_complete(op, 1, nm, 249);
		}
		break;
	case HCI_SET_EVENT_MASK:
		// "old" refuses bits it does not know (LE Meta's, 61)
		st_only(op, (model == M_OLD && (p[3 + 7] & 0x20) && p[3 + 7] != 0x20) ? 0x12 : 0);
		break;
	case HCI_LE_READ_BUFFER_SIZE:
		if (model == M_OLD) { st_only(op, 0x01); break; }
		r[0] = 0; r[1] = 27; r[2] = 0; r[3] = 8;
		cmd_complete(op, 1, r, 4);
		break;
	case HCI_LE_SET_EVENT_MASK:
		st_only(op, 0);
		break;
	case HCI_WRITE_INQUIRY_MODE:
		if (model == M_OLD && p[3] == 2) { st_only(op, 0x12); break; }
		inq_mode = p[3];
		st_only(op, 0);
		break;
	case HCI_INQUIRY:
		if (len != 8 || p[3] != 0x33 || p[4] != 0x8b || p[5] != 0x9e) bad_format++;
		cmd_status(op, 0);
		inquiry_on = 1;
		inquiry_results();
		{
			uint8_t b[3] = { HCI_EV_INQUIRY_COMPLETE, 1, 0 };
			ev_push((uint32_t)p[6] * 1280u, b, 3);
		}
		break;
	case HCI_INQUIRY_CANCEL:
		st_only(op, 0);
		break;
	case HCI_LE_SET_SCAN_PARAMS:
		le_params = 1;
		st_only(op, 0);
		break;
	case HCI_LE_SET_SCAN_ENABLE:
		le_scan_on = p[3];
		st_only(op, 0);
		if (le_scan_on) {
			int k;
			adv(ADDR_L, 1, "MX Anywhere", 0x03c2, -55, 200);
			adv(ADDR_L, 1, NULL, 0x03c2, -50, 400);         // again: one entry
			if (adv_many)
				for (k = 0; k < 30; k++) {
					uint8_t a[6] = { (uint8_t)k, 9, 9, 9, 9, 0x40 };
					adv(a, 0, NULL, 0, -90, 500 + (uint32_t)k);
				}
		}
		break;
	case HCI_REMOTE_NAME_REQ:
		names_asked++;
		cmd_status(op, 0);
		if (!memcmp(p + 3, ADDR_B, 6)) {
			uint8_t b[257];
			// First a stray answer for another device (a late one from
			// a request given up on): it must not be taken as B's.
			memset(b, 0, sizeof b);
			b[0] = HCI_EV_REMOTE_NAME; b[1] = 255;
			memcpy(b + 3, ADDR_C, 6);
			memcpy(b + 9, "Stray", 5);
			ev_push(100, b, 257);
			memset(b, 0, sizeof b);
			b[0] = HCI_EV_REMOTE_NAME; b[1] = 255;
			b[2] = 0;
			memcpy(b + 3, ADDR_B, 6);
			memcpy(b + 9, "Pixel 7", 7);
			ev_push(900, b, 257);
		}
		break;
	case HCI_REMOTE_NAME_CANCEL:
		names_cancelled++;
		r[0] = 0; memcpy(r + 1, p + 3, 6);
		cmd_complete(op, 1, r, 7);
		break;
	default:
		st_only(op, 0x01);              // unknown command
	}
	return 0;
}

static hci_t h;

// Run for `ms`, 10 ms at a time: events due are delivered, time passes.
static void run(uint32_t ms)
{
	uint32_t end = now + ms;
	while (now < end) {
		int k, j;
		for (k = 0; k < evn; ) {
			if ((int32_t)(now - evq[k].at) >= 0) {
				ev_t e = evq[k];
				for (j = k; j + 1 < evn; j++) evq[j] = evq[j + 1];
				evn--;
				h.now = now;
				hci_event(&h, e.b, e.len);
			} else k++;
		}
		h.now = now;
		hci_step(&h);
		now += 10;
	}
}

static void reset_model(int m)
{
	model = m;
	evn = 0;
	n_sent = 0;
	bad_format = 0; forbidden = 0; ring_full_once = 0;
	slow_done = 0; drop_done = 0;
	inquiry_on = 0; le_scan_on = 0; le_params = 0; inq_mode = 0;
	names_asked = 0; names_cancelled = 0;
	memset(&h, 0, sizeof h);
	h.send = controller;
	h.now = now;
	hci_start(&h);
}

static int sent(uint16_t op)
{
	int k, n = 0;
	for (k = 0; k < n_sent; k++) if (sent_ops[k] == op) n++;
	return n;
}

static int has(const char *text, const char *s)
{
	return strstr(text, s) != NULL;
}

static void test_bringup(void)
{
	static char buf[4096];
	bt_text_t t;

	reset_model(M_CSR);
	run(500);
	CHECK(h.state == HCI_READY);
	CHECK(sent_ops[0] == HCI_RESET);
	CHECK(h.info.manuf == 0x000a && h.info.hci_ver == 6);
	CHECK(h.info.bdaddr[5] == 0xa4 && h.info.bdaddr[0] == 0x5e);
	CHECK(h.info.acl_len == 310 && h.info.acl_num == 8);
	CHECK(h.info.le && h.info.le_acl_len == 27 && h.info.le_acl_num == 8);
	CHECK(!strcmp(h.info.name, "CSR8510 A10"));
	CHECK(h.info.event_mask_full);
	CHECK(sent(HCI_LE_SET_EVENT_MASK) == 1);
	CHECK(!bad_format && !forbidden);
	CHECK(h.timeouts == 0);

	bt_text_init(&t, buf, sizeof buf);
	bt_text_info(&t, &h, 0x0a12, 0x0001);
	CHECK(has(buf, "0a12:0001"));
	CHECK(has(buf, "Qualcomm (CSR)"));
	CHECK(has(buf, "HCI         4.0, revision 3104"));
	CHECK(has(buf, "a4:c1:38:02:7d:5e"));
	CHECK(has(buf, "BR/EDR and LE"));
	CHECK(has(buf, "8 x 310 bytes"));
	CHECK(has(buf, "CSR8510 A10"));

	// An old controller: no LE, a smaller event mask.
	reset_model(M_OLD);
	run(500);
	CHECK(h.state == HCI_READY);
	CHECK(!h.info.le);
	CHECK(!h.info.event_mask_full);
	CHECK(sent(HCI_SET_EVENT_MASK) == 2);
	CHECK(sent(HCI_LE_SET_EVENT_MASK) == 0);
	bt_text_init(&t, buf, sizeof buf);
	bt_text_info(&t, &h, 1, 2);
	CHECK(has(buf, "modes       BR/EDR\n"));
	CHECK(has(buf, "event mask  reduced"));

	// Silence: Reset unanswered is a dead controller, said so.
	reset_model(M_MUTE);
	run(3000);
	CHECK(h.state == HCI_FAILED);
	CHECK(n_sent == 1);
	bt_text_init(&t, buf, sizeof buf);
	bt_text_info(&t, &h, 1, 2);
	CHECK(has(buf, "does not answer"));

	// No credits after Reset: nothing is sent until the NOP gives one.
	reset_model(M_SLOW);
	run(30);
	CHECK(n_sent == 1 && h.credits == 0);
	run(500);
	CHECK(h.state == HCI_READY && n_sent > 2);

	// A lost answer: the layer gives the command up and goes on.
	reset_model(M_DROP);
	run(5000);
	CHECK(h.state == HCI_READY);
	CHECK(h.timeouts == 1);
	CHECK(!(h.info.got & HCI_GOT_BDADDR));
	CHECK(h.info.got & HCI_GOT_BUFSIZE);
}

static void test_scan(void)
{
	static char buf[4096];
	bt_text_t t;
	int k;

	reset_model(M_CSR);
	CHECK(hci_scan_start(&h, 2) == -1);     // not ready yet
	run(500);
	CHECK(hci_scan_start(&h, 2) == 0);
	CHECK(hci_scan_start(&h, 2) == -1);     // one at a time
	run(30000);
	CHECK(hci_scan_done(&h));
	CHECK(inq_mode == 2 && h.info.inq_mode == 2);
	CHECK(le_params && !le_scan_on);        // the LE scan was switched off again
	CHECK(h.scan.n == 4);
	CHECK(names_asked == 2);                // B and C; A had one
	CHECK(names_cancelled == 1);            // C never answered
	CHECK(!bad_format && !forbidden);
	for (k = 0; k < h.scan.n; k++) {
		const hci_dev_t *d = &h.scan.dev[k];
		if (!memcmp(d->addr, ADDR_A, 6)) {
			CHECK(!strcmp(d->name, "Rii i8+") && d->rssi == -48 && d->cod == 0x25c0);
			CHECK((d->clkoff & 0x7fff) == 0x1234 && (d->clkoff & 0x8000));
		}
		if (!memcmp(d->addr, ADDR_B, 6)) CHECK(!strcmp(d->name, "Pixel 7") && d->rssi == -70);
		if (!memcmp(d->addr, ADDR_C, 6)) CHECK(d->name[0] == 0 && d->rssi == 127 && d->cod == 0x104);
		if (!memcmp(d->addr, ADDR_L, 6)) {
			CHECK(d->le && d->addr_type == 1);
			CHECK(!strcmp(d->name, "MX Anywhere") && d->appearance == 0x03c2);
			CHECK(d->rssi == -50);          // the later report's
		}
	}
	bt_text_init(&t, buf, sizeof buf);
	bt_text_scan(&t, &h);
	CHECK(has(buf, "06:05:04:03:02:01  BR      -48  keyboard+mouse  Rii i8+"));
	CHECK(has(buf, "16:15:14:13:12:11  BR      -70  phone           Pixel 7"));
	CHECK(has(buf, "26:25:24:23:22:21  BR        -  computer"));
	CHECK(has(buf, "c6:35:34:33:32:31  LE-r    -50  mouse           MX Anywhere"));
	CHECK(has(buf, "inquiry: ran, mode 2"));

	// Again, on a controller without LE and without inquiry mode 2:
	// mode 1 is used, the LE half is skipped.
	reset_model(M_OLD);
	run(500);
	CHECK(hci_scan_start(&h, 2) == 0);
	run(30000);
	CHECK(hci_scan_done(&h));
	CHECK(inq_mode == 1 && h.info.inq_mode == 1);
	CHECK(!le_params);
	CHECK(h.scan.n == 3);
	bt_text_init(&t, buf, sizeof buf);
	bt_text_scan(&t, &h);
	CHECK(has(buf, "LE scan: no LE"));

	// More than fit: the first HCI_SCAN_MAX kept, the rest counted.
	reset_model(M_CSR);
	adv_many = 1;
	run(500);
	CHECK(hci_scan_start(&h, 2) == 0);
	run(30000);
	adv_many = 0;
	CHECK(hci_scan_done(&h));
	CHECK(h.scan.n == HCI_SCAN_MAX);
	CHECK(h.scan.lost == 4 + 30 - HCI_SCAN_MAX);
	bt_text_init(&t, buf, sizeof buf);
	bt_text_scan(&t, &h);
	CHECK(has(buf, "more not kept"));
	CHECK(t.len < sizeof buf - 1);          // fits the reply
}

static void test_odd_events(void)
{
	// Short and malformed events must not be read past their end.
	static const uint8_t e1[] = { HCI_EV_CMD_COMPLETE, 1, 1 };
	static const uint8_t e2[] = { HCI_EV_CMD_STATUS, 2, 0, 1 };
	static const uint8_t e3[] = { HCI_EV_LE_META, 3, HCI_LE_ADV_REPORT, 1, 0 };
	static const uint8_t e4[] = { HCI_EV_EXT_INQUIRY_RESULT, 200, 1 };     // claims more than it has
	static const uint8_t e5[] = { HCI_EV_HW_ERROR, 1, 0x42 };
	static const uint8_t e6[] = { 0x99, 0 };
	reset_model(M_CSR);
	run(500);
	hci_event(&h, e1, sizeof e1);
	hci_event(&h, e2, sizeof e2);
	hci_event(&h, e3, sizeof e3);
	hci_event(&h, e4, sizeof e4);
	hci_event(&h, e5, sizeof e5);
	hci_event(&h, e6, sizeof e6);
	hci_event(&h, e6, 1);
	CHECK(h.state == HCI_READY);
	CHECK(h.hw_error == 0x42);
	CHECK(h.unknown >= 1);
	hci_down(&h);
	CHECK(h.state == HCI_DOWN);
	CHECK(hci_scan_start(&h, 1) == -1);
}

int main(void)
{
	test_bringup();
	test_scan();
	test_odd_events();
	printf("test_hci: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
