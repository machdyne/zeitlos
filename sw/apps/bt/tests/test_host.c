/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Host test for bt's host layer (../host.c) with everything under it
 * (hci.c, l2cap.c, sdp.c, rdesc.c), against a controller and a remote
 * HID device modelled here from the specifications: the Core
 * Specification for the controller (Vol 4 Part E), pairing (Vol 2 Part
 * F) and L2CAP (Vol 3 Part A); SDP (Vol 3 Part B); the HID Profile for
 * the device. Nothing here comes from another host's code.
 *
 * The device, by model:
 *   kbd        a keyboard with a touchpad (as the Rii i8+): Secure
 *              Simple Pairing, keyboard-only IO, so Passkey Entry; a
 *              report descriptor with a keyboard (ID 1), a mouse (ID 2)
 *              and volume keys (ID 3); reconnects by itself
 *   mouse      no IO: Just Works
 *   legacy     from before SSP: a PIN
 *   nosdp      refuses SDP: the boot protocol must do
 *   away       never answers a page
 *
 * And: a wrong passkey, an unknown device knocking, a paired device
 * coming back by itself, its key forgotten on its side, a disconnection
 * with keys held, an SDP answer in several parts and in ACL fragments,
 * a virtual cable unplug from the device, `forget`.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include "../hci.h"
#include "../host.h"
#include "../../../common/zusbbt.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

enum { D_KBD, D_MOUSE, D_LEGACY, D_NOSDP, D_AWAY };

static uint32_t now;
static hci_t h;
static host_t b;

// -- what comes back from the controller, later --

typedef struct { uint32_t at; uint8_t acl; int len; uint8_t b[300]; } ev_t;
static ev_t evq[256];
static int evn;

static void push(uint32_t delay, int acl, const uint8_t *p, int len)
{
	if (evn >= 256 || len > 300) { printf("queue full\n"); exit(2); }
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
	e[0] = 1;
	e[1] = (uint8_t)op;
	e[2] = (uint8_t)(op >> 8);
	if (n) memcpy(e + 3, r, (size_t)n);
	ev(1, HCI_EV_CMD_COMPLETE, e, 3 + n);
}

static void cmd_status(uint16_t op, uint8_t st)
{
	uint8_t e[4] = { st, 1, (uint8_t)op, (uint8_t)(op >> 8) };
	ev(1, HCI_EV_CMD_STATUS, e, 4);
}

// -- the device --

static const uint8_t DEV[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0xdc };
static const uint8_t STRANGER[6] = { 0x99, 0x98, 0x97, 0x96, 0x95, 0x94 };
#define HANDLE  0x002a
#define COD_KBD 0x002540        // peripheral, keyboard
#define COD_MOUSE 0x002580      // peripheral, pointing device

// The Rii-like descriptor: keyboard (1), mouse (2), consumer (3).
static const uint8_t DESC[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01,
	0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01,
	0x75, 0x01, 0x95, 0x08, 0x81, 0x02,             // modifiers
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01,             // reserved
	0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05,
	0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01, // LEDs
	0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
	0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, // keys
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

static struct {
	int model;
	uint8_t key[16];            // the link key it keeps (0: none)
	int has_key;
	int connected;
	int encrypted;
	int ssp_on;                 // pairing in progress
	uint8_t auth_req;           // from our IO capability reply
	char pin[17];
	int wrong_passkey;
	int pages;
	// L2CAP: its channels (index: its own CID - 0x40)
	struct { int used, open, psm; uint16_t our, their; } ch[8];
	uint8_t sig_id;
	int sdp_reqs, sdp_conts;
	int proto;                  // last SET_PROTOCOL: -1 none
	int handshakes;
	uint8_t leds[4];
	int nleds;
	int unplugged;              // we sent a virtual cable unplug
	int acl_frag;               // send answers to us in pieces of this
	uint8_t rx[2048];
	int rx_have;
} dev;

static uint16_t sent_ops[256];
static int n_sent;

static int sent(uint16_t op)
{
	int k, n = 0;
	for (k = 0; k < n_sent; k++) if (sent_ops[k] == op) n++;
	return n;
}

// An L2CAP PDU from the device to us, in ACL pieces.
static void dev_pdu(uint32_t delay, uint16_t cid, const uint8_t *p, int n)
{
	uint8_t pdu[1100], a[300];
	int at = 0, piece = dev.acl_frag ? dev.acl_frag : 64;
	pdu[0] = (uint8_t)n; pdu[1] = (uint8_t)(n >> 8);
	pdu[2] = (uint8_t)cid; pdu[3] = (uint8_t)(cid >> 8);
	memcpy(pdu + 4, p, (size_t)n);
	n += 4;
	while (at < n) {
		int m = n - at < piece ? n - at : piece;
		uint16_t hf = (uint16_t)(HANDLE | ((at ? 1 : 2) << 12));
		a[0] = (uint8_t)hf; a[1] = (uint8_t)(hf >> 8);
		a[2] = (uint8_t)m; a[3] = (uint8_t)(m >> 8);
		memcpy(a + 4, pdu + at, (size_t)m);
		push(delay, 1, a, m + 4);
		at += m;
	}
}

static void dev_sig(uint32_t delay, uint8_t code, uint8_t id, const uint8_t *p, int n)
{
	uint8_t s[64];
	s[0] = code; s[1] = id; s[2] = (uint8_t)n; s[3] = (uint8_t)(n >> 8);
	memcpy(s + 4, p, (size_t)n);
	dev_pdu(delay, 1, s, n + 4);
}

static int dev_ch_new(int psm, uint16_t ours)
{
	int k;
	for (k = 0; k < 8; k++)
		if (!dev.ch[k].used) {
			memset(&dev.ch[k], 0, sizeof dev.ch[k]);
			dev.ch[k].used = 1;
			dev.ch[k].psm = psm;
			dev.ch[k].our = ours;
			dev.ch[k].their = (uint16_t)(0x40 + k);
			return k;
		}
	return -1;
}

static int dev_ch_by_psm(int psm)
{
	int k;
	for (k = 0; k < 8; k++) if (dev.ch[k].used && dev.ch[k].open && dev.ch[k].psm == psm) return k;
	return -1;
}

// The device opens a channel itself (as a keyboard reconnecting does).
static void dev_open(uint32_t delay, int psm)
{
	int k = dev_ch_new(psm, 0);
	uint8_t p[4] = { (uint8_t)psm, 0, (uint8_t)dev.ch[k].their, 0 };
	dev_sig(delay, 0x02, ++dev.sig_id, p, 4);
}

static void dev_conf_req(uint32_t delay, int k)
{
	uint8_t p[8] = { (uint8_t)dev.ch[k].our, (uint8_t)(dev.ch[k].our >> 8), 0, 0,
	                 0x01, 2, 0xa0, 0x02 };          // MTU 672
	dev_sig(delay, 0x04, ++dev.sig_id, p, 8);
}

// The SDP record: attribute list of the HID service, as a server sends it.
static int sdp_record(uint8_t *o)
{
	int n = 0, dl = (int)sizeof DESC;
	uint8_t *start;
	o[n++] = 0x35; start = &o[n++];                 // DES, length later
	o[n++] = 0x09; o[n++] = 0x02; o[n++] = 0x01; o[n++] = 0x09; o[n++] = 0x01; o[n++] = 0x11;
	o[n++] = 0x09; o[n++] = 0x02; o[n++] = 0x04; o[n++] = 0x28; o[n++] = 1;   // virtual cable
	o[n++] = 0x09; o[n++] = 0x02; o[n++] = 0x05; o[n++] = 0x28; o[n++] = 1;   // reconnects
	o[n++] = 0x09; o[n++] = 0x02; o[n++] = 0x06;                              // descriptor list
	o[n++] = 0x35; o[n++] = (uint8_t)(dl + 6);
	o[n++] = 0x35; o[n++] = (uint8_t)(dl + 4);
	o[n++] = 0x08; o[n++] = 0x22;
	o[n++] = 0x25; o[n++] = (uint8_t)dl;
	memcpy(o + n, DESC, (size_t)dl); n += dl;
	o[n++] = 0x09; o[n++] = 0x02; o[n++] = 0x0e; o[n++] = 0x28; o[n++] = 1;   // boot device
	*start = (uint8_t)(n - 2);
	{   // the whole as a list of one service's attributes
		memmove(o + 2, o, (size_t)n);
		o[0] = 0x35; o[1] = (uint8_t)n;
		n += 2;
	}
	return n;
}

static void dev_sdp(int k, const uint8_t *p, int n)
{
	static uint8_t rec[400];
	int rn = sdp_record(rec), off = 0, take, cl;
	uint8_t r[200];
	dev.sdp_reqs++;
	if (n < 5 || p[0] != 0x06) return;
	// The request ends with its continuation state: 0, or ours (2
	// bytes: the offset; never a multiple of 256 here).
	if (p[n - 1] != 0 && p[n - 3] == 2) { off = (p[n - 2] << 8) | p[n - 1]; dev.sdp_conts++; }
	if (off > rn) { printf("bad continuation\n"); fails++; return; }
	take = rn - off < 48 ? rn - off : 48;           // small parts: continuation used
	r[0] = 0x07; r[1] = p[1]; r[2] = p[2];
	r[5] = (uint8_t)(take >> 8); r[6] = (uint8_t)take;
	memcpy(r + 7, rec + off, (size_t)take);
	if (off + take < rn) {
		r[7 + take] = 2;
		r[8 + take] = (uint8_t)((off + take) >> 8);
		r[9 + take] = (uint8_t)(off + take);
		cl = 3;
	} else {
		r[7 + take] = 0;
		cl = 1;
	}
	r[3] = 0; r[4] = (uint8_t)(2 + take + cl);
	dev_pdu(5, dev.ch[k].our, r, 7 + take + cl);
}

// A whole L2CAP PDU from us to the device.
static void dev_rx_pdu(const uint8_t *p, int n)
{
	uint16_t len = (uint16_t)(p[0] | p[1] << 8), cid = (uint16_t)(p[2] | p[3] << 8);
	int k;
	if (len != n - 4) { printf("bad L2CAP length\n"); fails++; return; }
	p += 4; n -= 4;
	if (cid == 1) {
		uint8_t code = p[0], id = p[1];
		const uint8_t *q = p + 4;
		uint8_t r[16];
		switch (code) {
		case 0x02: {    // connection request: psm, source cid
			int psm = q[0] | q[1] << 8;
			uint16_t scid = (uint16_t)(q[2] | q[3] << 8);
			if (psm == 1 && dev.model == D_NOSDP) {
				r[0] = 0; r[1] = 0; r[2] = (uint8_t)scid; r[3] = (uint8_t)(scid >> 8);
				r[4] = 2; r[5] = 0; r[6] = 0; r[7] = 0;   // PSM not supported
				dev_sig(5, 0x03, id, r, 8);
				break;
			}
			k = dev_ch_new(psm, scid);
			r[0] = (uint8_t)dev.ch[k].their; r[1] = 0;
			r[2] = (uint8_t)scid; r[3] = (uint8_t)(scid >> 8);
			r[4] = r[5] = r[6] = r[7] = 0;
			dev_sig(5, 0x03, id, r, 8);
			dev_conf_req(10, k);
			break;
		}
		case 0x03: {    // connection response to the device's request
			uint16_t dcid = (uint16_t)(q[0] | q[1] << 8), scid = (uint16_t)(q[2] | q[3] << 8);
			int res = q[4] | q[5] << 8;
			k = scid - 0x40;
			if (k < 0 || k >= 8) break;
			if (res) { dev.ch[k].used = 0; break; }
			dev.ch[k].our = dcid;
			dev_conf_req(5, k);
			break;
		}
		case 0x04: {    // configuration request: ours is the dcid
			uint16_t dcid = (uint16_t)(q[0] | q[1] << 8);
			k = dcid - 0x40;
			r[0] = (uint8_t)dev.ch[k].our; r[1] = (uint8_t)(dev.ch[k].our >> 8);
			r[2] = r[3] = 0; r[4] = r[5] = 0;
			dev_sig(5, 0x05, id, r, 6);
			dev.ch[k].open |= 2;
			if (dev.ch[k].open == 3) dev.ch[k].open = 1;
			break;
		}
		case 0x05: {    // configuration response: its scid is ours
			uint16_t scid = (uint16_t)(q[0] | q[1] << 8);
			for (k = 0; k < 8; k++)
				if (dev.ch[k].used && dev.ch[k].their == scid) {}
			k = scid - 0x40;
			if (k >= 0 && k < 8) {
				dev.ch[k].open |= 4;
				if (dev.ch[k].open == 6) dev.ch[k].open = 1;
			}
			break;
		}
		case 0x06: {    // disconnection request
			uint16_t dcid = (uint16_t)(q[0] | q[1] << 8), scid = (uint16_t)(q[2] | q[3] << 8);
			k = dcid - 0x40;
			if (k >= 0 && k < 8) dev.ch[k].used = 0;
			r[0] = (uint8_t)dcid; r[1] = (uint8_t)(dcid >> 8);
			r[2] = (uint8_t)scid; r[3] = (uint8_t)(scid >> 8);
			dev_sig(5, 0x07, id, r, 4);
			break;
		}
		case 0x07:      // disconnection response
			break;
		case 0x0a: {    // information request
			r[0] = q[0]; r[1] = q[1]; r[2] = 1; r[3] = 0;     // not supported
			dev_sig(5, 0x0b, id, r, 4);
			break;
		}
		}
		return;
	}
	for (k = 0; k < 8; k++)
		if (dev.ch[k].used && dev.ch[k].their == cid) break;
	if (k == 8) { printf("data on no channel 0x%x\n", cid); fails++; return; }
	if (dev.ch[k].psm == 1) { dev_sdp(k, p, n); return; }
	if (dev.ch[k].psm == 0x11) {
		if ((p[0] & 0xf0) == 0x70) {
			uint8_t hs = 0x00;
			dev.proto = p[0] & 1;
			dev.handshakes++;
			dev_pdu(5, dev.ch[k].our, &hs, 1);
		}
		if (p[0] == 0x15) dev.unplugged++;
		return;
	}
	if (dev.ch[k].psm == 0x13 && p[0] == 0xa2 && n <= 5) {
		memcpy(dev.leds, p + 1, (size_t)(n - 1));
		dev.nleds++;
	}
}

static void nocp(void)
{
	uint8_t e[5] = { 1, (uint8_t)HANDLE, 0, 1, 0 };
	ev(2, HCI_EV_NUM_COMPLETED, e, 5);
}

static void conn_complete(uint32_t delay, uint8_t st, const uint8_t *a)
{
	uint8_t e[11];
	e[0] = st; e[1] = (uint8_t)HANDLE; e[2] = 0;
	memcpy(e + 3, a, 6);
	e[9] = 1; e[10] = 0;
	ev(delay, HCI_EV_CONN_COMPLETE, e, 11);
	if (!st) { dev.connected = 1; dev.encrypted = 0; memset(dev.ch, 0, sizeof dev.ch); }
}

static void auth_complete(uint32_t delay, uint8_t st)
{
	uint8_t e[3] = { st, (uint8_t)HANDLE, 0 };
	ev(delay, HCI_EV_AUTH_COMPLETE, e, 3);
}

static void pairing_done(uint32_t delay, int type)
{
	uint8_t e[23];
	int k;
	if (dev.wrong_passkey) {
		uint8_t s[7] = { 0x05 };
		memcpy(s + 1, DEV, 6);
		ev(delay, HCI_EV_SSP_COMPLETE, s, 7);
		auth_complete(delay + 1, 0x05);
		return;
	}
	if (type >= 4) {
		uint8_t s[7] = { 0 };
		memcpy(s + 1, DEV, 6);
		ev(delay, HCI_EV_SSP_COMPLETE, s, 7);
	}
	for (k = 0; k < 16; k++) dev.key[k] = (uint8_t)(0xa0 + k + type);
	dev.has_key = 1;
	memcpy(e, DEV, 6);
	memcpy(e + 6, dev.key, 16);
	e[22] = (uint8_t)type;
	ev(delay + 1, HCI_EV_LINK_KEY_NOTIFY, e, 23);
	auth_complete(delay + 2, 0);
}

static int controller(void *ctx, uint8_t type, const uint8_t *p, int len)
{
	uint16_t op;
	uint8_t r[80], e[20];
	(void)ctx;
	if (type == Z_USBBT_ACL) {
		int hd = (p[0] | p[1] << 8) & 0xfff, pb = (p[1] >> 4) & 3, n = p[2] | p[3] << 8;
		if (hd != HANDLE || n != len - 4) { printf("bad ACL\n"); fails++; return 0; }
		nocp();
		if (pb == 0) dev.rx_have = 0;
		memcpy(dev.rx + dev.rx_have, p + 4, (size_t)n);
		dev.rx_have += n;
		if (dev.rx_have >= 4 && dev.rx_have == 4 + (dev.rx[0] | dev.rx[1] << 8)) {
			dev_rx_pdu(dev.rx, dev.rx_have);
			dev.rx_have = 0;
		}
		return 0;
	}
	op = (uint16_t)(p[0] | p[1] << 8);
	if (n_sent < 256) sent_ops[n_sent++] = op;
	p += 3;
	memset(r, 0, sizeof r);
	switch (op) {
	case HCI_READ_BD_ADDR:
		r[1] = 0x01; r[6] = 0x5e;
		cmd_complete(op, r, 7);
		break;
	case HCI_READ_BUFFER_SIZE:
		r[1] = 0x36; r[2] = 0x01; r[3] = 64; r[4] = 8; r[6] = 8;
		cmd_complete(op, r, 8);
		break;
	case HCI_READ_LOCAL_VERSION:
		r[1] = 6; r[4] = 6; r[5] = 0x0a;
		cmd_complete(op, r, 9);
		break;
	case HCI_READ_LOCAL_FEATURES:
		memset(r + 1, 0xff, 8);
		cmd_complete(op, r, 9);
		break;
	case HCI_LE_READ_BUFFER_SIZE:
		r[1] = 27; r[3] = 8;
		cmd_complete(op, r, 4);
		break;
	case HCI_CREATE_CONN:
		cmd_status(op, 0);
		dev.pages++;
		if (dev.model == D_AWAY) conn_complete(5000, 0x04, p);
		else conn_complete(300, 0, p);
		break;
	case HCI_CREATE_CONN_CANCEL:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		break;
	case HCI_ACCEPT_CONN:
		cmd_status(op, 0);
		conn_complete(50, 0, p);
		break;
	case HCI_REJECT_CONN:
		cmd_status(op, 0);
		conn_complete(50, p[6], p);
		break;
	case HCI_DISCONNECT:
		cmd_status(op, 0);
		e[0] = 0; e[1] = (uint8_t)HANDLE; e[2] = 0; e[3] = 0x16;
		ev(20, HCI_EV_DISCONN_COMPLETE, e, 4);
		dev.connected = 0;
		break;
	case HCI_AUTH_REQUESTED:
		cmd_status(op, 0);
		ev(10, HCI_EV_LINK_KEY_REQUEST, DEV, 6);
		break;
	case HCI_LINK_KEY_REPLY:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		auth_complete(20, dev.has_key && !memcmp(p + 6, dev.key, 16) ? 0 : 0x06);
		break;
	case HCI_LINK_KEY_NEG_REPLY:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		if (dev.model == D_LEGACY) ev(10, HCI_EV_PIN_CODE_REQUEST, DEV, 6);
		else ev(10, HCI_EV_IO_CAP_REQUEST, DEV, 6);
		break;
	case HCI_IO_CAP_REPLY:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		dev.auth_req = p[8];
		memcpy(e, DEV, 6);
		e[6] = dev.model == D_MOUSE ? 3 : 2;    // NoInputNoOutput / KeyboardOnly
		e[7] = 0; e[8] = dev.model == D_MOUSE ? 0x04 : 0x05;
		ev(10, HCI_EV_IO_CAP_RESPONSE, e, 9);
		if (dev.model == D_MOUSE) {
			memcpy(e, DEV, 6); e[6] = 0x40; e[7] = 0xe2; e[8] = 1; e[9] = 0;
			ev(20, HCI_EV_USER_CONFIRM_REQUEST, e, 10);
		} else {
			memcpy(e, DEV, 6); e[6] = 0x40; e[7] = 0xe2; e[8] = 0x01; e[9] = 0; // 123456
			ev(20, HCI_EV_USER_PASSKEY_NOTIFY, e, 10);
			pairing_done(3000, 5);          // the person types it
		}
		break;
	case HCI_USER_CONFIRM_REPLY:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		pairing_done(30, 4);
		break;
	case HCI_PIN_CODE_REPLY:
		r[0] = 0; memcpy(r + 1, p, 6);
		cmd_complete(op, r, 7);
		memset(dev.pin, 0, sizeof dev.pin);
		memcpy(dev.pin, p + 7, p[6]);
		pairing_done(2000, 0);
		break;
	case HCI_SET_CONN_ENCRYPTION:
		cmd_status(op, 0);
		e[0] = 0; e[1] = (uint8_t)HANDLE; e[2] = 0; e[3] = 1;
		ev(15, HCI_EV_ENCRYPT_CHANGE, e, 4);
		dev.encrypted = 1;
		break;
	default:
		r[0] = 0;
		cmd_complete(op, r, 1);
	}
	return 0;
}

// -- the system around the host layer --

static bt_bond_t store[BT_BONDS_MAX];
static int nstore, saves;
static uint32_t keys[256];
static int nkeys;
static int pdx, pdy, pbtn, pwheel, nptr;
static char said[16][96];
static int nsaid, saidk[16];

static int find(const uint8_t *a)
{
	int k;
	for (k = 0; k < nstore; k++) if (!memcmp(store[k].addr, a, 6)) return k;
	return -1;
}
static int o_load(void *up, const uint8_t a[6], bt_bond_t *o)
{
	int k = find(a);
	if (k < 0) return -1;
	*o = store[k];
	return 0;
}
static int o_save(void *up, const bt_bond_t *o)
{
	int k = find(o->addr);
	if (k < 0) k = nstore++;
	store[k] = *o;
	saves++;
	return 0;
}
static int o_forget(void *up, const uint8_t a[6])
{
	int k = find(a);
	if (k < 0) return -1;
	store[k] = store[--nstore];
	return 0;
}
static int o_list(void *up, uint8_t (*a)[6], int max)
{
	int k;
	for (k = 0; k < nstore && k < max; k++) memcpy(a[k], store[k].addr, 6);
	return k;
}
static void o_key(void *up, uint32_t e) { if (nkeys < 256) keys[nkeys++] = e; }
static void o_ptr(void *up, int dx, int dy, uint8_t btn, int wheel)
{
	pdx += dx; pdy += dy; pbtn = btn; pwheel += wheel; nptr++;
}
static void o_say(void *up, int kind, const char *s)
{
	if (nsaid < 16) { saidk[nsaid] = kind; snprintf(said[nsaid++], 96, "%s", s); }
}
static uint32_t o_rand(void *up) { return 4242424u; }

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
		h.now = now;
		hci_step(&h);
		host_step(&b);
		now += 5;
	}
}

static void fresh(int model, int keep_bonds)
{
	memset(&dev, 0, sizeof dev);
	dev.model = model;
	dev.proto = -1;
	evn = 0;
	n_sent = 0;
	nkeys = 0; nptr = 0; pdx = pdy = pbtn = pwheel = 0;
	nsaid = 0;
	if (!keep_bonds) { nstore = 0; saves = 0; }
	memset(&h, 0, sizeof h);
	h.send = controller;
	h.now = now;
	host_init(&b, &h, &ops);
	hci_start(&h);
	run(300);
}

// A report from the device on its interrupt channel.
static void dev_report(const uint8_t *r, int n)
{
	uint8_t p[16];
	int k = dev_ch_by_psm(0x13);
	if (k < 0) { printf("no interrupt channel\n"); fails++; return; }
	p[0] = 0xa1;
	memcpy(p + 1, r, (size_t)n);
	dev_pdu(1, dev.ch[k].our, p, n + 1);
	run(30);
}

#define EV_PRESSED(e)   ((e) & 1)
#define EV_USAGE(e)     (((e) >> 1) & 0xff)
#define EV_MODS(e)      (((e) >> 9) & 0xff)
#define EV_LOCKS(e)     (((e) >> 17) & 7)

static void test_pair_keyboard(void)
{
	const host_conn_t *c;
	fresh(D_KBD, 0);
	CHECK(h.state == HCI_READY);
	CHECK(host_pair(&b, DEV, 1, 0, COD_KBD) == 0);
	CHECK(host_busy(&b));
	CHECK(host_pair(&b, DEV, 1, 0, COD_KBD) != 0);      // one at a time
	run(1000);
	CHECK(sent(HCI_CREATE_CONN) == 1);
	CHECK(sent(HCI_AUTH_REQUESTED) == 1);
	CHECK(sent(HCI_LINK_KEY_NEG_REPLY) == 1);           // fresh pairing: no key
	CHECK(dev.auth_req == 0x05);                        // a keyboard: MITM
	CHECK(said_has(HOST_SAY_PASSKEY, "123456"));
	run(4000);
	CHECK(sent(HCI_SET_CONN_ENCRYPTION) == 1);
	CHECK(dev.sdp_reqs >= 2 && dev.sdp_conts >= 1);    // in parts
	CHECK(!host_busy(&b));
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	CHECK(nstore == 1 && store[0].magic == BT_BOND_MAGIC);
	CHECK(!memcmp(store[0].key, dev.key, 16) && store[0].key_type == 5);
	CHECK(store[0].desc_len == (int)sizeof DESC && !memcmp(store[0].desc, DESC, sizeof DESC));
	CHECK(store[0].flags & BT_BOND_RECONNECTS);
	CHECK(store[0].cod == COD_KBD);
	CHECK(dev.proto == 1);                              // report protocol
	c = host_conn_of(&b, DEV);
	CHECK(c && c->hid_up && !c->boot);
	CHECK(dev_ch_by_psm(1) < 0);                        // SDP closed
	CHECK(dev_ch_by_psm(0x11) >= 0 && dev_ch_by_psm(0x13) >= 0);
}

static void test_keys(void)
{
	static const uint8_t shift_a[]  = { 1, 0x02, 0, 0x04, 0, 0, 0, 0, 0 };
	static const uint8_t shift[]    = { 1, 0x02, 0, 0, 0, 0, 0, 0, 0 };
	static const uint8_t none[]     = { 1, 0, 0, 0, 0, 0, 0, 0, 0 };
	static const uint8_t caps[]     = { 1, 0, 0, 0x39, 0, 0, 0, 0, 0 };
	static const uint8_t ab[]       = { 1, 0, 0, 0x04, 0x05, 0, 0, 0, 0 };
	static const uint8_t rollover[] = { 1, 0, 0, 1, 1, 1, 1, 1, 1 };
	static const uint8_t mouse[]    = { 2, 0x01, 5, (uint8_t)-3, 1 };
	static const uint8_t mouse0[]   = { 2, 0x00, 0, 0, 0 };
	static const uint8_t volup[]    = { 3, 0x01 };
	static const uint8_t vol0[]     = { 3, 0x00 };
	int leds0;

	nkeys = 0;
	dev_report(shift_a, sizeof shift_a);
	CHECK(nkeys == 2);
	CHECK(EV_USAGE(keys[0]) == 0xe1 && EV_PRESSED(keys[0]) && EV_MODS(keys[0]) == 0x02);
	CHECK(EV_USAGE(keys[1]) == 0x04 && EV_PRESSED(keys[1]) && EV_MODS(keys[1]) == 0x02);
	dev_report(shift, sizeof shift);
	CHECK(nkeys == 3 && EV_USAGE(keys[2]) == 0x04 && !EV_PRESSED(keys[2]));
	dev_report(none, sizeof none);
	CHECK(nkeys == 4 && EV_USAGE(keys[3]) == 0xe1 && !EV_PRESSED(keys[3]) && EV_MODS(keys[3]) == 0);

	// Caps Lock: the state after the press, and the LED on the keyboard.
	leds0 = dev.nleds;
	dev_report(caps, sizeof caps);
	CHECK(nkeys == 5 && EV_USAGE(keys[4]) == 0x39 && EV_LOCKS(keys[4]) == 2);
	CHECK(dev.nleds == leds0 + 1 && dev.leds[0] == 1 && dev.leds[1] == 0x02);
	dev_report(none, sizeof none);
	CHECK(nkeys == 6 && EV_LOCKS(keys[5]) == 2);

	// Too many keys: nothing changes.
	dev_report(ab, sizeof ab);
	CHECK(nkeys == 8);
	dev_report(rollover, sizeof rollover);
	CHECK(nkeys == 8);
	dev_report(none, sizeof none);
	CHECK(nkeys == 10 && !EV_PRESSED(keys[8]) && !EV_PRESSED(keys[9]));

	// The touchpad.
	dev_report(mouse, sizeof mouse);
	CHECK(nptr == 1 && pdx == 5 && pdy == -3 && pbtn == 1 && pwheel == 1);
	dev_report(mouse0, sizeof mouse0);
	CHECK(nptr == 2 && pbtn == 0);

	// Volume.
	dev_report(volup, sizeof volup);
	CHECK(nkeys == 11 && EV_USAGE(keys[10]) == 0x80 && EV_PRESSED(keys[10]));
	dev_report(vol0, sizeof vol0);
	CHECK(nkeys == 12 && EV_USAGE(keys[11]) == 0x80 && !EV_PRESSED(keys[11]));

	// A PDU cut off (its continuation lost), then a whole one: the
	// whole one is read, the piece forgotten.
	{
		uint8_t a[12] = { (uint8_t)HANDLE, 0x20, 6, 0, 30, 0, 0x41, 0, 0xa1, 1, 0, 0 };
		push(1, 1, a, 10);
		run(10);
		dev_report(volup, sizeof volup);
		CHECK(nkeys == 13 && EV_USAGE(keys[12]) == 0x80);
		dev_report(vol0, sizeof vol0);
		nkeys = 12;
	}

	// A key held when the link goes: let go.
	dev_report(shift_a, sizeof shift_a);
	CHECK(nkeys == 14);
	{
		uint8_t e[4] = { 0, (uint8_t)HANDLE, 0, 0x08 };     // supervision timeout
		ev(1, HCI_EV_DISCONN_COMPLETE, e, 4);
		dev.connected = 0;
		run(50);
	}
	CHECK(nkeys == 16);
	CHECK(!EV_PRESSED(keys[14]) && !EV_PRESSED(keys[15]));
	CHECK(host_conn_of(&b, DEV) == NULL);
}

// The keyboard comes back by itself: a key pressed after sleep.
static void test_comes_back(void)
{
	uint8_t e[10];
	static const uint8_t a[] = { 1, 0, 0, 0x04, 0, 0, 0, 0, 0 };
	const host_conn_t *c;
	nsaid = 0; nkeys = 0;
	memcpy(e, DEV, 6); e[6] = 0x40; e[7] = 0x25; e[8] = 0; e[9] = 1;
	ev(1, HCI_EV_CONN_REQUEST, e, 10);
	n_sent = 0;
	run(200);
	CHECK(sent(HCI_ACCEPT_CONN) == 1);
	CHECK(sent(HCI_LINK_KEY_REPLY) == 1);               // the bond's key
	CHECK(sent(HCI_SET_CONN_ENCRYPTION) == 1);
	CHECK(dev.encrypted);
	dev_open(10, 0x11);
	run(100);
	dev_open(10, 0x13);
	run(200);
	c = host_conn_of(&b, DEV);
	CHECK(c && c->hid_up);
	CHECK(said_has(HOST_SAY_INFO, "connected"));
	dev_report(a, sizeof a);
	CHECK(nkeys == 1 && EV_USAGE(keys[0]) == 4);
	CHECK(EV_LOCKS(keys[0]) == 2);                      // Caps Lock still on
}

static void test_stranger(void)
{
	uint8_t e[10];
	memcpy(e, STRANGER, 6); e[6] = 0x40; e[7] = 0x25; e[8] = 0; e[9] = 1;
	n_sent = 0;
	ev(1, HCI_EV_CONN_REQUEST, e, 10);
	run(100);
	CHECK(sent(HCI_REJECT_CONN) == 1 && sent(HCI_ACCEPT_CONN) == 0);
	CHECK(host_conn_of(&b, STRANGER) == NULL);
}

static void test_forget(void)
{
	n_sent = 0;
	CHECK(host_forget(&b, DEV) == 0);
	run(100);
	CHECK(dev.unplugged == 1);
	CHECK(sent(HCI_DISCONNECT) == 1);
	CHECK(nstore == 0);
	CHECK(host_conn_of(&b, DEV) == NULL);
	CHECK(host_forget(&b, DEV) != 0);
}

static void test_wrong_passkey(void)
{
	fresh(D_KBD, 0);
	dev.wrong_passkey = 1;
	host_pair(&b, DEV, 1, 0, COD_KBD);
	run(5000);
	CHECK(!host_busy(&b));
	CHECK(said_has(HOST_SAY_FAILED, "pairing"));
	CHECK(nstore == 0);
	CHECK(sent(HCI_DISCONNECT) == 1);
}

static void test_mouse(void)
{
	const host_conn_t *c;
	fresh(D_MOUSE, 0);
	dev.acl_frag = 17;                                  // answers in small pieces
	host_pair(&b, DEV, 1, 0, COD_MOUSE);
	run(3000);
	CHECK(dev.auth_req == 0x04);                        // no MITM asked of a mouse
	CHECK(sent(HCI_USER_CONFIRM_REPLY) == 1);
	CHECK(!said_has(HOST_SAY_PASSKEY, ""));
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	CHECK(nstore == 1 && store[0].key_type == 4);
	c = host_conn_of(&b, DEV);
	CHECK(c && c->hid_up);

	// Paired again (reset on its side, say): no old key offered.
	host_disconnect(&b, DEV);
	run(100);
	n_sent = 0;
	nsaid = 0;
	CHECK(host_pair(&b, DEV, 1, 0, COD_MOUSE) == 0);
	run(3000);
	CHECK(sent(HCI_LINK_KEY_NEG_REPLY) == 1 && sent(HCI_LINK_KEY_REPLY) == 0);
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	CHECK(nstore == 1);
}

static void test_legacy(void)
{
	fresh(D_LEGACY, 0);
	host_pair(&b, DEV, 1, 0, COD_KBD);
	run(4000);
	CHECK(said_has(HOST_SAY_PASSKEY, "242424"));
	CHECK(!strcmp(dev.pin, "242424"));
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	fresh(D_LEGACY, 0);
	host_pair(&b, DEV, 1, 0, COD_MOUSE);
	run(4000);
	CHECK(!strcmp(dev.pin, "0000"));
	CHECK(said_has(HOST_SAY_DONE, "paired"));
}

static void test_nosdp(void)
{
	const host_conn_t *c;
	static const uint8_t boot[] = { 1, 0, 0, 0x05, 0, 0, 0, 0, 0 };
	fresh(D_NOSDP, 0);
	host_pair(&b, DEV, 1, 0, COD_KBD);
	run(5000);
	CHECK(said_has(HOST_SAY_DONE, "paired"));
	CHECK(dev.proto == 0);                              // boot protocol
	CHECK(nstore == 1 && store[0].desc_len == 0);
	c = host_conn_of(&b, DEV);
	CHECK(c && c->hid_up && c->boot);
	nkeys = 0;
	dev_report(boot, sizeof boot);
	CHECK(nkeys == 1 && EV_USAGE(keys[0]) == 5);
}

static void test_away(void)
{
	// Paired, but out of reach: connecting fails; pairing times out.
	fresh(D_AWAY, 1);
	CHECK(nstore == 1);
	CHECK(host_connect(&b, DEV) == 0);
	run(6000);
	CHECK(said_has(HOST_SAY_FAILED, "0x04"));
	CHECK(!host_busy(&b));
	CHECK(host_connect(&b, STRANGER) != 0);             // not paired
	// reconnect_all at start: one page per bond.
	dev.pages = 0;
	host_reconnect_all(&b);
	run(6000);
	CHECK(dev.pages == 1);
}

static void test_its_key_gone(void)
{
	// The device was reset and no longer has our key: its next
	// connection fails authentication, and the person is told.
	uint8_t e[10];
	fresh(D_KBD, 1);
	CHECK(nstore == 1);
	dev.has_key = 0;
	memcpy(e, DEV, 6); e[6] = 0x40; e[7] = 0x25; e[8] = 0; e[9] = 1;
	ev(1, HCI_EV_CONN_REQUEST, e, 10);
	run(300);
	CHECK(said_has(HOST_SAY_FAILED, "pair it again"));
	CHECK(!dev.encrypted);
	// Its HID channels are refused while unauthenticated? They are
	// accepted only once encrypted (hid_check): nothing comes up.
	dev_open(10, 0x11);
	dev_open(20, 0x13);
	run(300);
	{
		const host_conn_t *c = host_conn_of(&b, DEV);
		CHECK(c && !c->hid_up);
	}
}

static void test_unplug_from_device(void)
{
	uint8_t u = 0x15;
	int k;
	fresh(D_KBD, 0);
	host_pair(&b, DEV, 1, 0, COD_KBD);
	run(5000);
	CHECK(nstore == 1);
	k = dev_ch_by_psm(0x11);
	CHECK(k >= 0);
	if (k >= 0) dev_pdu(1, dev.ch[k].our, &u, 1);
	run(50);
	CHECK(nstore == 0);
}

static void test_parse_addr(void)
{
	uint8_t a[6];
	CHECK(host_parse_addr("dc:55:44:33:22:11", a) == 0 && !memcmp(a, DEV, 6));
	CHECK(host_parse_addr("DC:55:44:33:22:11", a) == 0);
	CHECK(host_parse_addr("dc:55:44:33:22", a) != 0);
	CHECK(host_parse_addr("dc:55:44:33:22:11:00", a) != 0);
	CHECK(host_parse_addr("dc-55-44-33-22-11", a) != 0);
}

int main(void)
{
	test_parse_addr();
	test_pair_keyboard();
	test_keys();
	test_comes_back();
	test_stranger();
	test_forget();
	test_wrong_passkey();
	test_mouse();
	test_legacy();
	test_nosdp();
	test_away();
	test_its_key_gone();
	test_unplug_from_device();
	printf("test_host: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
