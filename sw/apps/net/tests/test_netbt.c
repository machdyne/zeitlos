/*
 * Zeitlos -- host test for netx's Bluetooth link (../netbt.c): the
 * server side of the zusbbt.h rings over the ESP32's ZNIC_HCI frames.
 * A client here does what bt does (bt.c: send_pkt, drain); the system
 * and esp32link.c are stubs that record what was sent.
 */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "../netbt.c"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// -- the system --

#define BT_PID 7
static uint32_t ticks;
static int bt_alive = 1, bt_running, bt_started, bonds_on_card, bt_on_card = 1;
static int wakes;
static z_msg_t last_reply;
static int replies;

uint32_t z_uptime_ticks(void) { return ticks; }
z_rv z_proc_status(uint32_t pid, uint32_t *state, int32_t *status)
{
	(void)status;
	*state = (pid == BT_PID && bt_alive) ? Z_PROC_STATE_RUNNING : Z_PROC_STATE_EXITED;
	return Z_OK;
}
bool z_pid_lookup(const char *name, uint32_t *pid)
{
	if (!strcmp(name, "bt0") && bt_running) { *pid = BT_PID; return true; }
	return false;
}
uint32_t z_exec_exists(const char *name) { return !strcmp(name, "bt") && bt_on_card; }
uint32_t z_proc_run(const char *name) { (void)name; bt_started++; return 9; }
int fs_size(char *name) { (void)name; return bonds_on_card ? 680 : 0; }
uint32_t z_blob_len(const z_obj_t *o) { return o->type == Z_BLOB ? ((z_blob_t *)o->val.ptr)->len : 0; }
void *z_blob_data(const z_obj_t *o) { return o->type == Z_BLOB ? ((z_blob_t *)o->val.ptr)->data : NULL; }
z_rv z_msg_new_send(uint32_t to, uint32_t subject, uint32_t tag, z_obj_t obj)
{
	z_msg_t m;
	memset(&m, 0, sizeof m);
	m.from = to;                    // (who it went to)
	m.subject = subject;
	m.tag = tag;
	m.obj = obj;
	if (subject == Z_BT_LINK_EVENT) wakes++;
	if (subject == Z_BT_LINK_REPLY) { last_reply = m; replies++; }
	return Z_OK;
}

// -- esp32link.c: what went to the ESP32 --

static uint8_t sent[64][300];
static int sent_len[64], nsent, ctls, last_ctl = -1;

void esp32link_hci_send(const uint8_t *h4, uint16_t n)
{
	if (nsent < 64) { memcpy(sent[nsent], h4, n < 300 ? n : 300); sent_len[nsent] = n; }
	nsent++;
}
void esp32link_hci_ctl(uint8_t on) { ctls++; last_ctl = on; }

// -- bt --

static z_usbbt_cli_t bcli __attribute__((aligned(4)));
static const z_usbbt_srv_t *rsrv;
static uint8_t got[64][1100];
static int got_len[64], got_type[64], ngot;

static void msg(uint32_t subject, const void *data, uint32_t len)
{
	static z_blob_t b;
	z_msg_t m;
	memset(&m, 0, sizeof m);
	m.from = BT_PID;
	m.subject = subject;
	m.tag = 0x77;
	if (data) {
		b.data = (uint8_t *)data;
		b.len = len;
		m.obj.type = Z_BLOB;
		m.obj.val.ptr = &b;
	} else m.obj.type = Z_UINT32;
	replies = 0;
	netbt_msg(&m);
}

static int bt_open(void)
{
	memset(&bcli, 0, sizeof bcli);
	bcli.evt_tail = 100;             // wherever bt's indices are
	bcli.acl_tail = 5;
	bcli.tx_head = 33;
	msg(Z_BT_LINK_OPEN, &bcli, sizeof bcli);
	if (!replies) return -99;
	rsrv = (const z_usbbt_srv_t *)((z_blob_t *)last_reply.obj.val.ptr)->data;
	return ((const z_usbbt_srv_t *)rsrv)->result;
}

// bt.c's send_pkt(), then the kick
static int bt_send(uint8_t type, const uint8_t *p, int n)
{
	uint32_t h = bcli.tx_head, i = h % Z_USBBT_TX_SLOTS;
	if (h - rsrv->tx_tail >= Z_USBBT_TX_SLOTS) return -1;
	memcpy(bcli.tx[i], p, (size_t)n);
	bcli.tx_type[i] = type;
	bcli.tx_len[i] = (uint16_t)n;
	bcli.tx_head = h + 1;
	msg(Z_BT_LINK_KICK, NULL, 0);
	return 0;
}

// bt.c's drain(): events first
static void bt_drain(void)
{
	while (rsrv->evt_head != bcli.evt_tail && ngot < 64) {
		uint32_t k = bcli.evt_tail % Z_USBBT_EVT_SLOTS;
		got_type[ngot] = 4;
		got_len[ngot] = rsrv->evt_len[k];
		memcpy(got[ngot++], rsrv->evt[k], rsrv->evt_len[k]);
		bcli.evt_tail++;
	}
	while (rsrv->acl_head != bcli.acl_tail && ngot < 64) {
		uint32_t k = bcli.acl_tail % Z_USBBT_ACL_SLOTS;
		got_type[ngot] = 2;
		got_len[ngot] = rsrv->acl_len[k];
		memcpy(got[ngot++], rsrv->acl[k], rsrv->acl_len[k]);
		bcli.acl_tail++;
	}
}

// the ESP32 sends an H4 packet: type, then n bytes of pattern `seed`
static void esp(uint8_t type, int n, int seed)
{
	static uint8_t p[1100];
	int k;
	p[0] = type;
	for (k = 0; k < n; k++) p[1 + k] = (uint8_t)(seed * 13 + k);
	netbt_from_esp(p, (uint16_t)(n + 1));
}

static int is(int i, int type, int n, int seed)
{
	int k;
	if (i >= ngot || got_type[i] != type || got_len[i] != n) return 0;
	for (k = 0; k < n; k++) if (got[i][k] != (uint8_t)(seed * 13 + k)) return 0;
	return 1;
}

int main(void)
{
	static const uint8_t reset[3] = { 0x03, 0x0c, 0x00 };
	uint8_t ok[2] = { 0, 3 }, bad[2] = { 0x07, 3 };
	uint32_t gen;
	int k;

	// fw 2 (no Bluetooth): nothing offered, nothing started
	netbt_hello(2, 3);
	msg(Z_BT_LINK_INFO, NULL, 0);
	CHECK(replies == 1);
	CHECK(!((const z_usbbt_srv_t *)((z_blob_t *)last_reply.obj.val.ptr)->data)->info.present);
	CHECK(bt_open() == -19 && ctls == 0);

	// fw 3, Classic and LE; bt not started (nothing paired)
	netbt_hello(3, 3);
	CHECK(srv.info.present && !srv.info.usable && srv.info.vid == 0x303a && srv.info.pid == 3);
	CHECK(bt_started == 0);

	// bt attaches: the controller is started, and comes up
	CHECK(bt_open() == 0);
	CHECK(ctls == 1 && last_ctl == 1);
	CHECK(rsrv->evt_head == 100 && rsrv->acl_head == 5 && rsrv->tx_tail == 33);
	CHECK(!rsrv->info.usable);
	gen = rsrv->info.gen;
	wakes = 0;
	netbt_state(ok, 2);
	CHECK(rsrv->info.usable && rsrv->info.gen == gen + 1 && wakes == 1);

	// bt -> ESP32: H4, in order
	CHECK(bt_send(1, reset, 3) == 0);
	CHECK(nsent == 1 && sent_len[0] == 4 && sent[0][0] == 1 && !memcmp(sent[0] + 1, reset, 3));
	{
		uint8_t acl[300];
		memset(acl, 0x5a, sizeof acl);
		acl[0] = 0x40;
		CHECK(bt_send(2, acl, 260) == 0);
		CHECK(nsent == 2 && sent_len[1] == 261 && sent[1][0] == 2 && sent[1][1] == 0x40);
	}
	CHECK(rsrv->info.cmds == 1 && rsrv->info.acl_out == 1);

	// ESP32 -> bt: staged, then into the rings at the next poll;
	// woken once, when a ring stops being empty
	wakes = 0;
	esp(4, 6, 1);
	CHECK(rsrv->evt_head == 100);           // nothing until the loop runs
	netbt_poll();
	CHECK(wakes == 1);                      // the event ring stopped being empty
	esp(4, 255, 3);
	netbt_poll();
	CHECK(wakes == 1);                      // not empty before: no second wake
	esp(2, 30, 2);
	netbt_poll();
	CHECK(wakes == 2);                      // the ACL ring stopped being empty
	bt_drain();
	CHECK(ngot == 3 && is(0, 4, 6, 1) && is(1, 4, 255, 3) && is(2, 2, 30, 2));

	// more than the rings hold, with bt not reading: kept, in order
	ngot = 0;
	for (k = 0; k < 10; k++) esp(4, 20, 10 + k);
	esp(2, 1021, 30);
	for (k = 0; k < 3; k++) esp(2, 8, 40 + k);
	netbt_poll();
	CHECK(rsrv->evt_head - bcli.evt_tail == Z_USBBT_EVT_SLOTS);
	CHECK(netbt_idle_ticks() == 1);         // more waiting: come back at once
	for (k = 0; k < 20 && ngot < 14; k++) { bt_drain(); netbt_poll(); }
	bt_drain();
	CHECK(ngot == 14);
	{
		int e = 0, a = 0, okk = 1;
		for (k = 0; k < ngot; k++) {
			if (got_type[k] == 4) { if (!is(k, 4, 20, 10 + e)) okk = 0; e++; }
			else { if (!is(k, 2, a ? 8 : 1021, a ? 39 + a : 30)) okk = 0; a++; }
		}
		CHECK(okk && e == 10 && a == 4);
	}
	CHECK(rsrv->info.drops == 0 && netbt_idle_ticks() == 0);

	// a flood past the staging buffer: dropped and counted, the rest intact
	ngot = 0;
	for (k = 0; k < 40; k++) esp(4, 255, k);
	CHECK(rsrv->info.drops > 0);
	for (k = 0; k < 40; k++) { bt_drain(); netbt_poll(); }
	bt_drain();
	CHECK(ngot == 40 - (int)rsrv->info.drops && is(0, 4, 255, 0));

	// malformed: no H4 type we take
	{
		uint8_t junk[3] = { 3, 1, 2 };
		uint32_t d = rsrv->info.drops;
		netbt_from_esp(junk, 3);
		CHECK(rsrv->info.drops == d + 1);
	}

	// the ESP32 reboots: a new generation, not usable; started again
	gen = rsrv->info.gen;
	ctls = 0;
	netbt_hello(3, 3);
	CHECK(!rsrv->info.usable && rsrv->info.gen == gen + 1);
	esp(4, 6, 1);                           // a stale one, before it is up again
	CHECK(st_used() == 0);
	netbt_poll();
	CHECK(ctls == 1 && last_ctl == 1);
	// what bt sends meanwhile goes nowhere (it starts over at the
	// next generation)
	nsent = 0;
	bt_send(1, reset, 3);
	CHECK(nsent == 0);
	// a start not answered is asked again two seconds on
	ticks += Z_TICK_HZ * 2 + 1;
	netbt_poll();
	CHECK(ctls == 2);
	netbt_state(bad, 2);
	CHECK(!rsrv->info.usable && rsrv->info.errs == 1);
	netbt_state(ok, 2);
	CHECK(rsrv->info.usable);

	// bt dies: forgotten, forwarding stopped
	bt_alive = 0;
	ticks += Z_TICK_HZ + 1;
	netbt_poll();
	CHECK(client == 0 && last_ctl == 0);
	ngot = 0;
	esp(4, 6, 1);
	CHECK(st_used() == 0);                  // nobody to read it: not kept
	bt_alive = 1;

	// close
	CHECK(bt_open() == 0);
	netbt_state(ok, 2);
	msg(Z_BT_LINK_CLOSE, NULL, 0);
	CHECK(replies == 1 && client == 0 && last_ctl == 0);

	// bt started at boot only where something is paired
	{
		bonds_on_card = 1;
		netbt_hello(3, 3);              // `tried` is per netx start: once
		CHECK(bt_started == 0);         // ... and it was tried at the first HELLO
	}

	printf("test_netbt: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
