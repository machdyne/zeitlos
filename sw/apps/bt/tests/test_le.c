/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for bt's LE host (../le.c, with host.c and hci.c), against
 * a controller and an LE keyboard modelled here from the Core
 * Specification (Vol 3 Part H, the Security Manager, as the responder;
 * Part F, ATT, as the server; Vol 4 Part E, the LE commands and events)
 * and the HID over GATT Profile. The keyboard's side of pairing is
 * computed with ../smpcrypto.c, whose functions are checked against the
 * specification's sample data in test_smpcrypto.
 *
 * The controller's P-256 is a stand-in: the host never does the
 * elliptic-curve sums, it passes public keys between the device and the
 * controller and takes the DHKey the controller gives. So here both
 * sides' "DHKey" is the same function of the two public keys.
 *
 * The keyboard, by model:
 *   kbd-legacy   a 4.0 controller (no P-256): LE legacy pairing, Passkey
 *                Entry (keyboard-only IO)
 *   kbd-sc       a 4.2 controller: Secure Connections, Passkey Entry
 *   mouse-sc     Secure Connections, Just Works (no IO)
 *   mouse-legacy legacy Just Works
 *
 * And: a report map longer than the MTU (Read Blob), reports with IDs
 * by Report Reference, notifications on only for input reports, the
 * LED output report, connection parameter requests both ways, a wrong
 * passkey, coming back by advertising (by its address, and by a
 * resolvable private address its IRK resolves), its key lost, forget.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "../hci.h"
#include "../host.h"
#include "../smpcrypto.h"
#include "../../../common/zusbbt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define LE16(p) ((uint16_t)((p)[0] | ((p)[1] << 8)))

static uint32_t now;
static hci_t h;
static host_t b;

// -- what comes back from the controller --

typedef struct { uint32_t at; uint8_t acl; int len; uint8_t b[300]; } ev_t;
static ev_t evq[512];
static int evn;

static void push(uint32_t delay, int acl, const uint8_t *p, int len)
{
	if (evn >= 512 || len > 300) { printf("queue full\n"); exit(2); }
	evq[evn].at = now + delay;
	evq[evn].acl = (uint8_t)acl;
	evq[evn].len = len;
	memcpy(evq[evn].b, p, (size_t)len);
	evn++;
}

static void ev(uint32_t delay, uint8_t code, const uint8_t *p, int n)
{
	uint8_t e[260];
	e[0] = code;
	e[1] = (uint8_t)n;
	memcpy(e + 2, p, (size_t)n);
	push(delay, 0, e, n + 2);
}

static void cmd_complete(uint16_t op, const uint8_t *r, int n)
{
	uint8_t e[80];
	e[0] = 1; e[1] = (uint8_t)op; e[2] = (uint8_t)(op >> 8);
	if (n) memcpy(e + 3, r, (size_t)n);
	ev(1, HCI_EV_CMD_COMPLETE, e, 3 + n);
}

static void cmd_status(uint16_t op, uint8_t st)
{
	uint8_t e[4] = { st, 1, (uint8_t)op, (uint8_t)(op >> 8) };
	ev(1, HCI_EV_CMD_STATUS, e, 4);
}

static void meta(uint32_t delay, const uint8_t *p, int n)
{
	ev(delay, HCI_EV_LE_META, p, n);
}

// -- the keyboard --

enum { K_LEGACY, K_SC, M_SC, M_LEGACY };

static const uint8_t OUR[6] = { 0x5e, 0x01, 0x00, 0x00, 0x00, 0x00 };
static const uint8_t KADDR[6] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0xc6 };   // static random
static const uint8_t IRK[16] = { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };
#define HANDLE 0x0050
#define APP_KBD 0x03c1
#define APP_MOUSE 0x03c2

// The report map: keyboard (ID 1, with LEDs), mouse (ID 2), consumer (ID 3).
static const uint8_t MAP[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01,
	0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
	0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05,
	0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
	0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
	0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
	0xc0,
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xa1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
	0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
	0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7f,
	0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
	0xc0, 0xc0,
	0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x03,
	0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03,
	0x09, 0xe9, 0x09, 0xea, 0x09, 0xe2, 0x81, 0x02,
	0x95, 0x05, 0x81, 0x01,
	0xc0,
};

// Its attributes: handle, type, value.
typedef struct { uint16_t h, type; const uint8_t *v; int n; } attr_t;

static uint8_t ccc[4][2];           // the input reports' CCCDs, as written
static uint8_t leds[8];
static int nleds;
static const char NAME[] = "MX Keys Mini";

// characteristic declarations: props, value handle, uuid
static const uint8_t D_NAME[] = { 0x02, 0x03, 0x00, 0x00, 0x2a };
static const uint8_t D_INFO[] = { 0x02, 0x12, 0x00, 0x4a, 0x2a };
static const uint8_t D_MAP[]  = { 0x02, 0x14, 0x00, 0x4b, 0x2a };
static const uint8_t D_R1[]   = { 0x12, 0x16, 0x00, 0x4d, 0x2a };
static const uint8_t D_R2[]   = { 0x12, 0x1a, 0x00, 0x4d, 0x2a };
static const uint8_t D_RO[]   = { 0x0e, 0x1e, 0x00, 0x4d, 0x2a };
static const uint8_t D_R3[]   = { 0x12, 0x21, 0x00, 0x4d, 0x2a };
static const uint8_t D_PM[]   = { 0x06, 0x25, 0x00, 0x4e, 0x2a };
static const uint8_t U_GAP[] = { 0x00, 0x18 }, U_HID[] = { 0x12, 0x18 }, U_BAT[] = { 0x0f, 0x18 };
static const uint8_t INFO[] = { 0x11, 0x01, 0x00, 0x02 };
static const uint8_t REF1[] = { 1, 1 }, REF2[] = { 2, 1 }, REFO[] = { 1, 2 }, REF3[] = { 3, 1 };
static const uint8_t ZERO[1] = { 0 };

static const attr_t ATTRS[] = {
	{ 0x01, 0x2800, U_GAP, 2 },
	{ 0x02, 0x2803, D_NAME, 5 },
	{ 0x03, 0x2a00, (const uint8_t *)NAME, sizeof NAME - 1 },
	{ 0x10, 0x2800, U_HID, 2 },
	{ 0x11, 0x2803, D_INFO, 5 },
	{ 0x12, 0x2a4a, INFO, 4 },
	{ 0x13, 0x2803, D_MAP, 5 },
	{ 0x14, 0x2a4b, MAP, sizeof MAP },
	{ 0x15, 0x2803, D_R1, 5 },
	{ 0x16, 0x2a4d, ZERO, 1 },
	{ 0x17, 0x2902, ccc[0], 2 },
	{ 0x18, 0x2908, REF1, 2 },
	{ 0x19, 0x2803, D_R2, 5 },
	{ 0x1a, 0x2a4d, ZERO, 1 },
	{ 0x1b, 0x2902, ccc[1], 2 },
	{ 0x1c, 0x2908, REF2, 2 },
	{ 0x1d, 0x2803, D_RO, 5 },
	{ 0x1e, 0x2a4d, leds, 1 },
	{ 0x1f, 0x2908, REFO, 2 },
	{ 0x20, 0x2803, D_R3, 5 },
	{ 0x21, 0x2a4d, ZERO, 1 },
	{ 0x22, 0x2902, ccc[2], 2 },
	{ 0x23, 0x2908, REF3, 2 },
	{ 0x24, 0x2803, D_PM, 5 },
	{ 0x25, 0x2a4e, ZERO, 1 },
	{ 0x30, 0x2800, U_BAT, 2 },        // another service after it
};
#define NATTR (int)(sizeof ATTRS / sizeof ATTRS[0])
static uint16_t svc_end(int k)
{
	int j;
	for (j = k + 1; j < NATTR; j++) if (ATTRS[j].type == 0x2800) return (uint16_t)(ATTRS[j].h - 1);
	return 0xffff;
}

static struct {
	int model;
	int connected, encrypted;
	uint16_t mtu;
	// SMP, the responder's side
	uint8_t preq[7], pres[7];
	uint8_t tk[16];
	uint32_t passkey;           // what the "person" typed (-1: not yet)
	int typed;
	uint8_t mconfirm[16], srand[16], mrand[16];
	uint8_t ltk[16], stk[16];
	uint16_t ediv;
	uint8_t rand[8];
	int has_key;
	int sc, pe;                 // Secure Connections, Passkey Entry
	uint8_t pka[64], pkb[64], dh[32];
	int round;
	uint8_t na[16], nb[16], ca[16];
	uint8_t mackey[16];
	int wrong;                  // types a wrong passkey
	int lie;                    // 1: a confirm that does not match; 2: a bad DHKey Check
	int paired;
	int smp_fails;
	uint8_t fail_reason;
	int use_rpa;
	uint8_t adv_addr[6];
	uint8_t adv_type;
	int param_req_answered, conn_updates;
	int got_ca;                 // SC Passkey Entry: the host's first confirm came
	uint32_t shown_at;          // when the passkey was seen on screen
	// ACL from the host, put together
	uint8_t rx[600];
	int rx_have;
} kb;

static uint16_t sent_ops[512];
static int n_sent;
static int sent(uint16_t op)
{
	int k, n = 0;
	for (k = 0; k < n_sent; k++) if (sent_ops[k] == op) n++;
	return n;
}

// Its PDU to us, in LE ACL pieces of 27.
static void kb_pdu(uint32_t delay, uint16_t cid, const uint8_t *p, int n)
{
	uint8_t pdu[300], a[40];
	int at = 0;
	pdu[0] = (uint8_t)n; pdu[1] = (uint8_t)(n >> 8);
	pdu[2] = (uint8_t)cid; pdu[3] = (uint8_t)(cid >> 8);
	memcpy(pdu + 4, p, (size_t)n);
	n += 4;
	while (at < n) {
		int m = n - at < 27 ? n - at : 27;
		uint16_t hf = (uint16_t)(HANDLE | ((at ? 1 : 2) << 12));
		a[0] = (uint8_t)hf; a[1] = (uint8_t)(hf >> 8);
		a[2] = (uint8_t)m; a[3] = 0;
		memcpy(a + 4, pdu + at, (size_t)m);
		push(delay, 1, a, m + 4);
		at += m;
	}
}

static void smp(uint32_t delay, const uint8_t *p, int n) { kb_pdu(delay, 6, p, n); }
static void smp16(uint32_t delay, uint8_t code, const uint8_t v[16])
{
	uint8_t p[17];
	p[0] = code;
	memcpy(p + 1, v, 16);
	// A device in the middle, or a broken one: its values do not add up.
	if ((kb.lie == 1 && code == 0x03) || (kb.lie == 2 && code == 0x0d)) p[5] ^= 0x40;
	smp(delay, p, 17);
}

static void dhkey_of(const uint8_t *x, const uint8_t *y, uint8_t *out)
{
	int k;
	for (k = 0; k < 32; k++) out[k] = (uint8_t)(x[k] ^ y[k] ^ y[32 + k] ^ x[32 + k] ^ 0x5a);
}

static void kb_fail(uint8_t r)
{
	uint8_t f[2] = { 5, r };
	kb.smp_fails++;
	smp(5, f, 2);
}

static uint8_t pk_bit_of(uint32_t pk, int i) { return (uint8_t)(0x80 | ((pk >> i) & 1)); }

static void kb_addr7(uint8_t a[7]) { memcpy(a, KADDR, 6); a[6] = 1; }
static void our_addr7(uint8_t a[7]) { memcpy(a, OUR, 6); a[6] = 0; }

// The responder's side of SMP.
static void kb_smp(const uint8_t *p, int n)
{
	uint8_t cf[16];
	switch (p[0]) {
	case 0x01: {                    // Pairing Request
		int mitm, io = kb.model == K_LEGACY || kb.model == K_SC ? 2 : 3;
		memcpy(kb.preq, p, 7);
		kb.pres[0] = 0x02;
		kb.pres[1] = (uint8_t)io;
		kb.pres[2] = 0;
		// The legacy keyboard does not ask for MITM itself: it is ours
		// that makes it Passkey Entry.
		kb.pres[3] = (uint8_t)(0x01 | (kb.model == K_SC ? 0x04 : 0) | (kb.model == K_SC || kb.model == M_SC ? 0x08 : 0));
		kb.pres[4] = 16;
		kb.pres[5] = 0;
		kb.pres[6] = 0x03;
		kb.sc = (kb.preq[3] & 8) && (kb.pres[3] & 8);
		mitm = (kb.preq[3] & 4) || (kb.pres[3] & 4);
		kb.pe = mitm && io == 2;
		kb.typed = 0;
		smp(5, kb.pres, 7);
		break;
	}
	case 0x0c:                      // Public Key
		memcpy(kb.pka, p + 1, 64);
		{
			uint8_t k[65];
			int i;
			for (i = 0; i < 64; i++) kb.pkb[i] = (uint8_t)(0x30 + i);
			if (kb.lie == 3) memcpy(kb.pkb, kb.pka, 64);   // ours, sent back
			k[0] = 0x0c;
			memcpy(k + 1, kb.pkb, 64);
			smp(5, k, 65);
			dhkey_of(kb.pka, kb.pkb, kb.dh);
			kb.round = 0;
			if (!kb.pe) {               // Just Works: its confirm first
				for (i = 0; i < 16; i++) kb.nb[i] = (uint8_t)(0x70 + i);
				smp_f4(kb.pkb, kb.pka, kb.nb, 0, cf);
				smp16(10, 0x03, cf);
			}
		}
		break;
	case 0x03:                      // Pairing Confirm
		if (!kb.sc) {
			memcpy(kb.mconfirm, p + 1, 16);
			// Passkey Entry: the person types; then its confirm.
			if (kb.pe && !kb.typed) return;
			{
				int i;
				for (i = 0; i < 16; i++) kb.srand[i] = (uint8_t)(0x40 + i);
				smp_c1(kb.tk, kb.srand, kb.preq, kb.pres, 0, OUR, 1, KADDR, cf);
				smp16(5, 0x03, cf);
			}
		} else {
			// Passkey Entry round: theirs, then ours.
			int i;
			memcpy(kb.ca, p + 1, 16);
			kb.got_ca = 1;
			if (!kb.typed) return;
			for (i = 0; i < 16; i++) kb.nb[i] = (uint8_t)(0x90 + i + kb.round);
			smp_f4(kb.pkb, kb.pka, kb.nb, pk_bit_of(kb.passkey, kb.round), cf);
			smp16(5, 0x03, cf);
		}
		break;
	case 0x04:                      // Pairing Random
		if (!kb.sc) {
			memcpy(kb.mrand, p + 1, 16);
			smp_c1(kb.tk, kb.mrand, kb.preq, kb.pres, 0, OUR, 1, KADDR, cf);
			if (memcmp(cf, kb.mconfirm, 16)) { kb_fail(0x04); return; }
			smp16(5, 0x04, kb.srand);
			smp_s1(kb.tk, kb.srand, kb.mrand, kb.stk);
		} else {
			memcpy(kb.na, p + 1, 16);
			if (kb.pe) {
				smp_f4(kb.pka, kb.pkb, kb.na, pk_bit_of(kb.passkey, kb.round), cf);
				if (memcmp(cf, kb.ca, 16)) { kb_fail(0x04); return; }
				kb.round++;
			}
			smp16(5, 0x04, kb.nb);
		}
		break;
	case 0x0d: {                    // DHKey Check
		uint8_t a[7], bb[7], io[3], e[16], ltk[16], r[16];
		our_addr7(a);
		kb_addr7(bb);
		memset(r, 0, 16);
		if (kb.pe) { r[0] = (uint8_t)kb.passkey; r[1] = (uint8_t)(kb.passkey >> 8); r[2] = (uint8_t)(kb.passkey >> 16); }
		smp_f5(kb.dh, kb.na, kb.nb, a, bb, kb.mackey, ltk);
		io[0] = kb.preq[1]; io[1] = kb.preq[2]; io[2] = kb.preq[3];
		smp_f6(kb.mackey, kb.na, kb.nb, r, io, a, bb, e);
		if (memcmp(e, p + 1, 16)) { kb_fail(0x0b); return; }
		memcpy(kb.ltk, ltk, 16);
		io[0] = kb.pres[1]; io[1] = kb.pres[2]; io[2] = kb.pres[3];
		smp_f6(kb.mackey, kb.nb, kb.na, r, io, bb, a, e);
		smp16(5, 0x0d, e);
		break;
	}
	case 0x05:
		kb.fail_reason = n > 1 ? p[1] : 0;
		break;
	}
}

// The person types the passkey shown (or a wrong one).
static void kb_type(uint32_t pk)
{
	uint8_t cf[16];
	int i;
	kb.passkey = kb.wrong ? (pk + 1) % 1000000 : pk;
	kb.typed = 1;
	memset(kb.tk, 0, 16);
	kb.tk[0] = (uint8_t)kb.passkey; kb.tk[1] = (uint8_t)(kb.passkey >> 8); kb.tk[2] = (uint8_t)(kb.passkey >> 16);
	if (!kb.sc) {
		for (i = 0; i < 16; i++) kb.srand[i] = (uint8_t)(0x40 + i);
		smp_c1(kb.tk, kb.srand, kb.preq, kb.pres, 0, OUR, 1, KADDR, cf);
		smp16(5, 0x03, cf);
	} else {
		for (i = 0; i < 16; i++) kb.nb[i] = (uint8_t)(0x90 + i + kb.round);
		smp_f4(kb.pkb, kb.pka, kb.nb, pk_bit_of(kb.passkey, kb.round), cf);
		smp16(5, 0x03, cf);
	}
}

// After encryption: its keys.
static void kb_keys(void)
{
	uint8_t p[17];
	if (!kb.sc) {
		int i;
		for (i = 0; i < 16; i++) kb.ltk[i] = (uint8_t)(0xc0 + i);
		kb.ediv = 0x1234;
		for (i = 0; i < 8; i++) kb.rand[i] = (uint8_t)(0xe0 + i);
		smp16(5, 0x06, kb.ltk);
		p[0] = 0x07; p[1] = 0x34; p[2] = 0x12;
		memcpy(p + 3, kb.rand, 8);
		smp(6, p, 11);
	}
	smp16(7, 0x08, IRK);
	p[0] = 0x09; p[1] = 1;
	memcpy(p + 2, KADDR, 6);
	smp(8, p, 8);
	kb.has_key = 1;
	kb.paired = 1;
}

// -- its ATT server --

static void att(uint32_t delay, const uint8_t *p, int n) { kb_pdu(delay, 4, p, n); }
static void att_err(uint8_t op, uint16_t hd, uint8_t e)
{
	uint8_t r[5] = { 0x01, op, (uint8_t)hd, (uint8_t)(hd >> 8), e };
	att(3, r, 5);
}

static const attr_t *find(uint16_t hd)
{
	int k;
	for (k = 0; k < NATTR; k++) if (ATTRS[k].h == hd) return &ATTRS[k];
	return NULL;
}

static void kb_att(const uint8_t *p, int n)
{
	uint8_t r[200];
	int k, at;
	uint16_t s, e, t;
	if (!kb.encrypted && p[0] != 0x02) { att_err(p[0], 0, 0x0f); return; }    // insufficient encryption
	switch (p[0]) {
	case 0x02:
		r[0] = 0x03; r[1] = 64; r[2] = 0;
		kb.mtu = LE16(p + 1) < 64 ? LE16(p + 1) : 64;
		att(3, r, 3);
		break;
	case 0x06:                      // Find By Type Value: primary services by UUID
		s = LE16(p + 1); e = LE16(p + 3);
		r[0] = 0x07; at = 1;
		for (k = 0; k < NATTR; k++)
			if (ATTRS[k].h >= s && ATTRS[k].h <= e && ATTRS[k].type == 0x2800 &&
			    !memcmp(ATTRS[k].v, p + 7, 2)) {
				r[at++] = (uint8_t)ATTRS[k].h; r[at++] = (uint8_t)(ATTRS[k].h >> 8);
				r[at++] = (uint8_t)svc_end(k); r[at++] = (uint8_t)(svc_end(k) >> 8);
			}
		if (at == 1) att_err(0x06, s, 0x0a); else att(3, r, at);
		break;
	case 0x08:                      // Read By Type: two entries at most, to page
		s = LE16(p + 1); e = LE16(p + 3); t = LE16(p + 5);
		r[0] = 0x09; at = 2; r[1] = 0;
		for (k = 0; k < NATTR && at < 2 + 2 * 7; k++)
			if (ATTRS[k].h >= s && ATTRS[k].h <= e && ATTRS[k].type == t) {
				int l = ATTRS[k].n > 20 ? 20 : ATTRS[k].n;
				if (r[1] && r[1] != 2 + l) break;
				r[1] = (uint8_t)(2 + l);
				r[at++] = (uint8_t)ATTRS[k].h; r[at++] = (uint8_t)(ATTRS[k].h >> 8);
				memcpy(r + at, ATTRS[k].v, (size_t)l);
				at += l;
			}
		if (at == 2) att_err(0x08, s, 0x0a); else att(3, r, at);
		break;
	case 0x04:                      // Find Information: one at a time, to page
		s = LE16(p + 1); e = LE16(p + 3);
		for (k = 0; k < NATTR; k++)
			if (ATTRS[k].h >= s && ATTRS[k].h <= e) {
				r[0] = 0x05; r[1] = 1;
				r[2] = (uint8_t)ATTRS[k].h; r[3] = (uint8_t)(ATTRS[k].h >> 8);
				r[4] = (uint8_t)ATTRS[k].type; r[5] = (uint8_t)(ATTRS[k].type >> 8);
				att(3, r, 6);
				return;
			}
		att_err(0x04, s, 0x0a);
		break;
	case 0x0a:
	case 0x0c: {
		const attr_t *a = find(LE16(p + 1));
		int off = p[0] == 0x0c ? LE16(p + 3) : 0, l;
		if (!a) { att_err(p[0], LE16(p + 1), 0x01); return; }
		if (off > a->n) { att_err(p[0], a->h, 0x07); return; }
		l = a->n - off;
		if (l > kb.mtu - 1) l = kb.mtu - 1;
		r[0] = (uint8_t)(p[0] + 1);
		memcpy(r + 1, a->v + off, (size_t)l);
		att(3, r, 1 + l);
		break;
	}
	case 0x12: {                    // Write Request: the CCCDs
		uint16_t hd = LE16(p + 1);
		int i = hd == 0x17 ? 0 : hd == 0x1b ? 1 : hd == 0x22 ? 2 : -1;
		if (i < 0) { att_err(0x12, hd, 0x03); return; }
		memcpy(ccc[i], p + 3, 2);
		r[0] = 0x13;
		att(3, r, 1);
		break;
	}
	case 0x52:                      // Write Command: the LEDs
		if (LE16(p + 1) == 0x1e && n >= 4) { memcpy(leds, p + 3, (size_t)(n - 3)); nleds++; }
		break;
	}
}

static void kb_rx(const uint8_t *pdu, int n)
{
	uint16_t len = LE16(pdu), cid = LE16(pdu + 2);
	if (len != n - 4) { printf("bad L2CAP length\n"); fails++; return; }
	if (cid == 6) kb_smp(pdu + 4, n - 4);
	else if (cid == 4) kb_att(pdu + 4, n - 4);
	else if (cid == 5) {
		if (pdu[4] == 0x13) kb.param_req_answered++;
	}
}

static void nocp(void)
{
	uint8_t e[5] = { 1, (uint8_t)HANDLE, 0, 1, 0 };
	ev(2, HCI_EV_NUM_COMPLETED, e, 5);
}

static void le_conn_complete(uint32_t delay, uint8_t st, const uint8_t *a, uint8_t type)
{
	uint8_t e[19];
	memset(e, 0, sizeof e);
	e[0] = HCI_LE_CONN_COMPLETE;
	e[1] = st;
	e[2] = (uint8_t)HANDLE; e[3] = 0;
	e[4] = 0;
	e[5] = type;
	memcpy(e + 6, a, 6);
	e[12] = 12; e[16] = 0xf4; e[17] = 0x01;
	meta(delay, e, 19);
}

static int model_ctrl_sc;
static int bad_pb;                 // LE ACL packets sent with PB 10 or 11
static int adv_from_kb_on;
static int bg_scan_on;
static int ls_enable_count;

static int controller(void *ctx, uint8_t type, const uint8_t *p, int len)
{
	uint16_t op;
	uint8_t r[80], e[70];
	(void)ctx;
	if (type == Z_USBBT_ACL) {
		int hd = LE16(p) & 0xfff, pb = (p[1] >> 4) & 3, n = LE16(p + 2);
		if (hd != HANDLE || n != len - 4 || n > 27) { printf("bad ACL (len %d)\n", n); fails++; return 0; }
		// Core Vol 4 Part E 5.4.2: on an LE-U link a packet from the host
		// starts with PB 00; 10 (automatically flushable) is not allowed.
		// The CSR8510 clone counts such a packet as sent and drops it,
		// so does this model: the 2026-12-05 hardware run, where the
		// Pairing Request never reached the K06.
		if (pb == 2 || pb == 3) { bad_pb++; nocp(); return 0; }
		nocp();
		if (pb != 1) kb.rx_have = 0;
		memcpy(kb.rx + kb.rx_have, p + 4, (size_t)n);
		kb.rx_have += n;
		if (kb.rx_have >= 4 && kb.rx_have == 4 + LE16(kb.rx)) { kb_rx(kb.rx, kb.rx_have); kb.rx_have = 0; }
		return 0;
	}
	op = LE16(p);
	if (n_sent < 512) sent_ops[n_sent++] = op;
	p += 3;
	memset(r, 0, sizeof r);
	switch (op) {
	case HCI_READ_BD_ADDR:
		memcpy(r + 1, OUR, 6);
		cmd_complete(op, r, 7);
		break;
	case HCI_READ_BUFFER_SIZE:
		r[1] = 0x36; r[2] = 0x01; r[3] = 64; r[4] = 8; r[6] = 8;
		cmd_complete(op, r, 8);
		break;
	case HCI_READ_LOCAL_VERSION:
		r[1] = model_ctrl_sc ? 8 : 6; r[4] = r[1]; r[5] = 0x0a;
		cmd_complete(op, r, 9);
		break;
	case HCI_READ_LOCAL_COMMANDS:
		{
			uint8_t c[65];
			memset(c, 0, sizeof c);
			if (model_ctrl_sc) c[1 + 34] = 0x06;
			cmd_complete(op, c, 65);
		}
		break;
	case HCI_LE_READ_BUFFER_SIZE:
		r[1] = 27; r[3] = 4;
		cmd_complete(op, r, 4);
		break;
	case HCI_LE_SET_EVENT_MASK:
		// a 4.0 controller refuses the bits it does not know
		r[0] = (!model_ctrl_sc && (p[1] & 0x01)) ? 0x12 : 0;
		cmd_complete(op, r, 1);
		break;
	case HCI_LE_SET_SCAN_ENABLE:
		bg_scan_on = p[0];
		if (p[0]) ls_enable_count++;
		cmd_complete(op, r, 1);
		break;
	case HCI_LE_CREATE_CONN:
		if (bg_scan_on) { cmd_status(op, 0x0c); break; }    // not while scanning
		cmd_status(op, 0);
		kb.connected = 1;
		kb.encrypted = 0;
		le_conn_complete(100, 0, p + 6, p[5]);
		break;
	case HCI_LE_CREATE_CONN_CANCEL:
		cmd_complete(op, r, 1);
		break;
	case HCI_LE_READ_P256_KEY:
		cmd_status(op, 0);
		e[0] = HCI_LE_P256_KEY_COMPLETE; e[1] = 0;
		{ int i; for (i = 0; i < 64; i++) e[2 + i] = (uint8_t)(0xa0 + i); }
		meta(20, e, 66);
		break;
	case HCI_LE_GENERATE_DHKEY:
		cmd_status(op, 0);
		{
			uint8_t pa[64];
			int i;
			for (i = 0; i < 64; i++) pa[i] = (uint8_t)(0xa0 + i);
			e[0] = HCI_LE_DHKEY_COMPLETE; e[1] = 0;
			dhkey_of(pa, p, e + 2);
			meta(30, e, 34);
		}
		break;
	case HCI_LE_START_ENCRYPTION: {
		const uint8_t *ltk = p + 12;
		uint16_t ediv = LE16(p + 10);
		int ok;
		cmd_status(op, 0);
		if (!kb.paired) ok = !kb.sc ? !memcmp(ltk, kb.stk, 16) : !memcmp(ltk, kb.ltk, 16);
		else ok = kb.has_key && !memcmp(ltk, kb.ltk, 16) && (kb.sc || (ediv == kb.ediv && !memcmp(p + 2, kb.rand, 8)));
		e[0] = ok ? 0 : 0x06; e[1] = (uint8_t)HANDLE; e[2] = 0; e[3] = (uint8_t)ok;
		ev(15, HCI_EV_ENCRYPT_CHANGE, e, 4);
		if (ok) {
			kb.encrypted = 1;
			if (!kb.paired) kb_keys();
		}
		break;
	}
	case HCI_LE_CONN_UPDATE:
		kb.conn_updates++;
		cmd_status(op, 0);
		break;
	case HCI_LE_CONN_PARAM_REPLY:
		kb.param_req_answered++;
		r[0] = 0; r[1] = (uint8_t)HANDLE;
		cmd_complete(op, r, 3);
		break;
	case HCI_DISCONNECT:
		cmd_status(op, 0);
		e[0] = 0; e[1] = (uint8_t)HANDLE; e[2] = 0; e[3] = 0x16;
		ev(20, HCI_EV_DISCONN_COMPLETE, e, 4);
		kb.connected = 0;
		break;
	default:
		cmd_complete(op, r, 1);
	}
	return 0;
}

// -- the system around --

static bt_bond_t store[BT_BONDS_MAX];
static int nstore;
static uint32_t keys[256];
static int nkeys;
static int pdx, pdy, pbtn, nptr;
static char said[24][96];
static int nsaid, saidk[24];
static uint32_t rnd_state = 12345;

static int find_b(const uint8_t *a)
{
	int k;
	for (k = 0; k < nstore; k++) if (!memcmp(store[k].addr, a, 6)) return k;
	return -1;
}
static int o_load(void *up, const uint8_t a[6], bt_bond_t *o) { int k = find_b(a); if (k < 0) return -1; *o = store[k]; return 0; }
static int o_save(void *up, const bt_bond_t *o) { int k = find_b(o->addr); if (k < 0) k = nstore++; store[k] = *o; return 0; }
static int o_forget(void *up, const uint8_t a[6]) { int k = find_b(a); if (k < 0) return -1; store[k] = store[--nstore]; return 0; }
static int o_list(void *up, uint8_t (*a)[6], int max) { int k; for (k = 0; k < nstore && k < max; k++) memcpy(a[k], store[k].addr, 6); return k; }
static void o_key(void *up, uint32_t e) { if (nkeys < 256) keys[nkeys++] = e; }
static void o_ptr(void *up, int dx, int dy, uint8_t btn, int w) { pdx += dx; pdy += dy; pbtn = btn; nptr++; }
static void o_say(void *up, int kind, const char *s) { if (nsaid < 24) { saidk[nsaid] = kind; snprintf(said[nsaid++], 96, "%s", s); } }
static uint32_t o_rand(void *up) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state ^ (rnd_state >> 15); }

static const host_ops_t ops = {
	.bond_load = o_load, .bond_save = o_save, .bond_forget = o_forget,
	.bond_list = o_list, .key = o_key, .pointer = o_ptr, .say = o_say, .random = o_rand,
};

static int said_has(int kind, const char *s)
{
	int k;
	for (k = 0; k < nsaid; k++) if ((kind < 0 || saidk[k] == kind) && strstr(said[k], s)) return 1;
	return 0;
}

static int typed_once;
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
				if (e.acl) hci_acl_in(&h, e.b, e.len);
				else hci_event(&h, e.b, e.len);
			} else k++;
		}
		// The person reads the passkey and types it, a second later.
		if (!typed_once && kb.connected && kb.pe && !kb.typed) {
			for (k = 0; k < nsaid; k++)
				if (saidk[k] == HOST_SAY_PASSKEY) {
					unsigned long pk;
					if (!kb.shown_at) kb.shown_at = now;
					if (now - kb.shown_at >= 1000 && (!kb.sc || kb.got_ca) &&
					    sscanf(said[k], "type %lu", &pk) == 1) { typed_once = 1; kb_type((uint32_t)pk); }
				}
		}
		// It advertises, every 100 ms, while asked to; seen if scanned for.
		if (adv_from_kb_on && bg_scan_on && now % 100 == 0) {
			uint8_t a[12];
			a[0] = HCI_LE_ADV_REPORT; a[1] = 1;
			a[2] = 0x00;                            // ADV_IND
			a[3] = kb.adv_type;
			memcpy(a + 4, kb.adv_addr, 6);
			a[10] = 0; a[11] = (uint8_t)-50;
			meta(1, a, 12);
		}
		h.now = now;
		hci_step(&h);
		host_step(&b);
		now += 5;
	}
}

static void fresh(int model, int keep)
{
	memset(&kb, 0, sizeof kb);
	kb.model = model;
	kb.mtu = 23;
	memset(ccc, 0, sizeof ccc);
	nleds = 0;
	model_ctrl_sc = model == K_SC || model == M_SC;
	evn = 0; n_sent = 0; nkeys = 0; nptr = 0; pdx = pdy = pbtn = 0; nsaid = 0;
	typed_once = 0; adv_from_kb_on = 0; bg_scan_on = 0; ls_enable_count = 0;
	if (!keep) nstore = 0;
	memset(&h, 0, sizeof h);
	h.send = controller;
	h.now = now;
	host_init(&b, &h, &ops);
	hci_start(&h);
	run(300);
}

// A notification from it.
static void kb_notify(uint16_t hd, const uint8_t *v, int n)
{
	uint8_t p[32];
	int i = hd == 0x16 ? 0 : hd == 0x1a ? 1 : 2;
	if (!(ccc[i][0] & 1)) return;   // notifications off: nothing sent
	p[0] = 0x1b; p[1] = (uint8_t)hd; p[2] = (uint8_t)(hd >> 8);
	memcpy(p + 3, v, (size_t)n);
	att(1, p, 3 + n);
	run(30);
}

#define EV_PRESSED(e) ((e) & 1)
#define EV_USAGE(e)   (((e) >> 1) & 0xff)
#define EV_LOCKS(e)   (((e) >> 17) & 7)

static void pair_and_check(int model, const char *what)
{
	const host_conn_t *c;
	printf("-- %s\n", what);
	fresh(model, 0);
	CHECK(h.state == HCI_READY);
	CHECK(h.info.le_p256 == (model == K_SC || model == M_SC));
	CHECK(host_pair_le(&b, KADDR, 1, model <= K_SC ? APP_KBD : APP_MOUSE) == 0);
	run(6000);
	CHECK(kb.sc == (model == K_SC || model == M_SC));
	CHECK(kb.pe == (model == K_LEGACY || model == K_SC));
	CHECK(said_has(HOST_SAY_PASSKEY, "") == kb.pe);
	CHECK(!kb.smp_fails);
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	CHECK(!host_busy(&b));
	CHECK(nstore == 1);
	CHECK(store[0].le && store[0].addr_type == 1 && !memcmp(store[0].addr, KADDR, 6));
	CHECK(!memcmp(store[0].key, kb.ltk, 16));
	CHECK(store[0].key_type == 16);
	CHECK((store[0].flags & BT_BOND_IRK) && !memcmp(store[0].irk, IRK, 16));
	CHECK(!!(store[0].flags & BT_BOND_SC) == kb.sc);
	CHECK(!!(store[0].flags & BT_BOND_MITM) == kb.pe);
	if (!kb.sc) CHECK(store[0].ediv == 0x1234 && store[0].rand[0] == 0xe0);
	CHECK(store[0].desc_len == (int)sizeof MAP && !memcmp(store[0].desc, MAP, sizeof MAP));
	CHECK(!strcmp(store[0].name, NAME));
	CHECK(store[0].nrep == 4);
	CHECK(store[0].rep[0].val == 0x16 && store[0].rep[0].ccc == 0x17 && store[0].rep[0].id == 1 && store[0].rep[0].type == 1);
	CHECK(store[0].rep[2].val == 0x1e && store[0].rep[2].ccc == 0 && store[0].rep[2].type == 2);
	CHECK(store[0].rep[3].id == 3);
	CHECK(ccc[0][0] == 1 && ccc[1][0] == 1 && ccc[2][0] == 1);
	c = host_conn_of(&b, KADDR);
	CHECK(c && c->hid_up && c->encrypted);
	CHECK(sent(HCI_LE_READ_P256_KEY) == (model == K_SC || model == M_SC));
}

static void test_keys(void)
{
	static const uint8_t shift_a[] = { 0x02, 0, 0x04, 0, 0, 0, 0, 0 };
	static const uint8_t none[] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	static const uint8_t caps[] = { 0, 0, 0x39, 0, 0, 0, 0, 0 };
	static const uint8_t mouse[] = { 0x01, 7, (uint8_t)-2, 0 };
	static const uint8_t vol[] = { 0x02 };
	nkeys = 0;
	kb_notify(0x16, shift_a, sizeof shift_a);
	CHECK(nkeys == 2 && EV_USAGE(keys[0]) == 0xe1 && EV_USAGE(keys[1]) == 0x04 && EV_PRESSED(keys[1]));
	kb_notify(0x16, none, sizeof none);
	CHECK(nkeys == 4);
	kb_notify(0x16, caps, sizeof caps);
	CHECK(nkeys == 5 && EV_LOCKS(keys[4]) == 2);
	CHECK(nleds >= 1 && leds[0] == 0x02);           // Caps Lock's LED, no ID byte
	kb_notify(0x16, none, sizeof none);
	kb_notify(0x1a, mouse, sizeof mouse);
	CHECK(nptr == 1 && pdx == 7 && pdy == -2 && pbtn == 1);
	kb_notify(0x21, vol, sizeof vol);
	CHECK(EV_USAGE(keys[nkeys - 1]) == 0x81 && EV_PRESSED(keys[nkeys - 1]));
}

static void test_params(void)
{
	// It asks for other connection parameters: on the LE signalling
	// channel, and through the controller.
	uint8_t q[12] = { 0x12, 7, 8, 0, 0x18, 0, 0x28, 0, 0x1e, 0, 0xc8, 0 };
	uint8_t m[11] = { HCI_LE_CONN_PARAM_REQUEST, (uint8_t)HANDLE, 0, 6, 0, 12, 0, 0, 0, 0xf4, 1 };
	kb.param_req_answered = 0;
	kb_pdu(1, 5, q, 12);
	meta(5, m, 11);
	run(100);
	CHECK(kb.param_req_answered == 2);
	CHECK(kb.conn_updates == 1);
}

static void test_comes_back(int rpa)
{
	const host_conn_t *c;
	static const uint8_t a[] = { 0, 0, 0x04, 0, 0, 0, 0, 0 };
	uint8_t e[4] = { 0, (uint8_t)HANDLE, 0, 0x13 };
	// It goes away (switched off).
	ev(1, HCI_EV_DISCONN_COMPLETE, e, 4);
	kb.connected = 0;
	kb.encrypted = 0;
	memset(ccc, 0, sizeof ccc);
	run(3000);
	CHECK(host_conn_of(&b, KADDR) == NULL);
	CHECK(bg_scan_on);                              // watching for it
	// It advertises: by its own address, or a private one.
	if (rpa) {
		uint8_t pr[3] = { 0x11, 0x22, 0x40 | 0x13 }, hh[3];
		smp_ah(IRK, pr, hh);
		memcpy(kb.adv_addr, hh, 3);
		memcpy(kb.adv_addr + 3, pr, 3);
	} else memcpy(kb.adv_addr, KADDR, 6);
	kb.adv_type = 1;
	adv_from_kb_on = 1;
	n_sent = 0;
	nsaid = 0;
	run(3000);
	adv_from_kb_on = 0;
	CHECK(sent(HCI_LE_CREATE_CONN) >= 1);
	CHECK(sent(HCI_LE_START_ENCRYPTION) == 1);
	c = host_conn_of(&b, KADDR);
	CHECK(c && c->hid_up);
	CHECK(said_has(HOST_SAY_INFO, "connected"));
	CHECK(ccc[0][0] == 1);                          // notifications on again
	CHECK(!bg_scan_on);                             // nothing left to watch for
	nkeys = 0;
	kb_notify(0x16, a, sizeof a);
	CHECK(nkeys == 1 && EV_USAGE(keys[0]) == 4);
}

static void test_wrong_passkey(int model)
{
	fresh(model, 0);
	kb.wrong = 1;
	host_pair_le(&b, KADDR, 1, APP_KBD);
	run(6000);
	CHECK(said_has(HOST_SAY_FAILED, "pairing failed"));
	CHECK(nstore == 0);
	CHECK(!host_busy(&b));
	CHECK(sent(HCI_DISCONNECT) == 1);
}

static void test_key_lost(void)
{
	// Paired, then reset on its side: encryption fails, the person is told.
	adv_from_kb_on = 0;
	kb.has_key = 0;
	{
		uint8_t e[4] = { 0, (uint8_t)HANDLE, 0, 0x13 };
		ev(1, HCI_EV_DISCONN_COMPLETE, e, 4);
		kb.connected = 0;
	}
	run(500);
	memcpy(kb.adv_addr, KADDR, 6);
	kb.adv_type = 1;
	adv_from_kb_on = 1;
	nsaid = 0;
	n_sent = 0;
	run(5000);
	adv_from_kb_on = 0;
	CHECK(said_has(HOST_SAY_FAILED, "pair it again"));
	CHECK(sent(HCI_LE_START_ENCRYPTION) == 1);      // tried once, not again and again
	{
		const host_conn_t *c = host_conn_of(&b, KADDR);
		CHECK(!c || !c->hid_up);
	}
}

static void test_forget(void)
{
	CHECK(host_forget(&b, KADDR) == 0);
	run(200);
	CHECK(nstore == 0);
	CHECK(host_conn_of(&b, KADDR) == NULL);
	run(3000);
	CHECK(!bg_scan_on);
}

static void test_lie(int model, int how)
{
	fresh(model, 0);
	kb.lie = how;
	host_pair_le(&b, KADDR, 1, model <= K_SC ? APP_KBD : APP_MOUSE);
	run(6000);
	CHECK(said_has(HOST_SAY_FAILED, how == 1 ? "confirm" : how == 2 ? "key check" : "bad key"));
	CHECK(kb.fail_reason == (how == 1 ? 0x04 : how == 2 ? 0x0b : 0x08));   // told why
	CHECK(nstore == 0);
	CHECK(!kb.encrypted);
}

static void test_cancel(void)
{
	fresh(K_LEGACY, 0);
	host_pair_le(&b, KADDR, 1, APP_KBD);
	run(400);                                       // waiting for the passkey
	CHECK(host_busy(&b));
	CHECK(host_cancel(&b) == 0);
	run(200);
	CHECK(!host_busy(&b));
	CHECK(said_has(HOST_SAY_FAILED, "cancelled"));
	CHECK(nstore == 0);
}

int main(void)
{
	pair_and_check(K_LEGACY, "legacy, Passkey Entry");
	test_keys();
	test_params();
	test_comes_back(0);
	test_key_lost();

	pair_and_check(K_SC, "Secure Connections, Passkey Entry");
	test_keys();
	test_comes_back(1);
	test_forget();

	pair_and_check(M_SC, "Secure Connections, Just Works");
	pair_and_check(M_LEGACY, "legacy, Just Works");

	test_wrong_passkey(K_LEGACY);
	test_wrong_passkey(K_SC);
	test_cancel();
	test_lie(M_LEGACY, 1);
	test_lie(M_SC, 1);
	test_lie(M_SC, 2);
	test_lie(M_SC, 3);

	CHECK(bad_pb == 0);                 // every LE ACL packet started with PB 00
	printf("test_le: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
