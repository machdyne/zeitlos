/*
 * Zeitlos -- netx: the ESP32's Bluetooth controller, for bt. See
 * netbt.h and docs/bluetooth.md, "The ESP32 as a controller".
 *
 * bt attaches with its ring (Z_BT_LINK_OPEN) and reads ours, exactly as
 * it does usbx's (zusbbt.h); this file is the server side of that, with
 * the ZNIC link where usbx has the USB transport:
 *
 *   bt's tx ring  --Z_BT_LINK_KICK / every loop-->  ZNIC_HCI to the ESP32
 *   ZNIC_HCI from the ESP32  -->  a staging buffer  -->  our event and
 *       ACL rings, in arrival order, as bt makes room; bt woken
 *       (Z_BT_LINK_EVENT) when a ring stops being empty
 *
 * The staging buffer is the one difference from usbx: a USB dongle
 * waits (NAKs) while a ring is full, but the ESP32 sends when it has
 * something, so what does not fit waits here (8 KB) rather than in the
 * controller. Past that it is dropped, and counted.
 *
 * The controller is started when bt first attaches (ZNIC_HCI_CTL 1)
 * and stays started; info.usable says whether it answered. An ESP32
 * that reboots (a second HELLO) is a new generation, as a dongle
 * unplugged and plugged back is, and started again if bt is attached.
 */

#include <string.h>
#include "netbt.h"

#define ZUSBBT_STRUCTS_ONLY
#include "../../common/zusbbt.h"
#include "../../common/zbt.h"
#include "../../common/zsoc.h"		// Z_TICK_HZ
#include "../../common/zfsapp.h"		// fs_size()

#define STAGE       8192
#define CTL_RETRY   (Z_TICK_HZ * 2)
#define SWEEP_EVERY (Z_TICK_HZ)

static z_usbbt_srv_t srv;
static const volatile z_usbbt_cli_t *cli;
static uint32_t client;             // its pid + 1, 0 none
static uint8_t fw, caps;
static uint8_t ctl_sent;
static uint32_t ctl_at, swept_at;

// The staging buffer: records of [len lo][len hi][H4 packet].
static uint8_t stage[STAGE];
static uint32_t st_head, st_tail;   // free-running byte counts

static uint32_t st_used(void) { return st_head - st_tail; }

static void st_put(const uint8_t *p, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++) stage[(st_head + k) % STAGE] = p[k];
    st_head += n;
}

static uint8_t st_at(uint32_t off) { return stage[(st_tail + off) % STAGE]; }

static void wake(void)
{
    z_obj_t o;
    if (!client) return;
    memset(&o, 0, sizeof o);
    o.type = Z_UINT32;
    (void)z_msg_new_send(client - 1, Z_BT_LINK_EVENT, 0, o);
}

static void new_gen(void)
{
    srv.info.gen++;
    wake();
}

// bt started at boot where something is paired (/data/bt/bonds), so a
// paired keyboard works with nothing typed, as usbx does for a dongle.
// Nothing paired: bt is not started, and the ESP32's radio is WiFi's
// alone until someone opens the Bluetooth page or types `bt`.
static void start_bt(void)
{
    static uint8_t tried;
    uint32_t pid;
    if (tried || !srv.info.present) return;
    tried = 1;
    if (z_pid_lookup("bt0", &pid) || !z_exec_exists("bt")) return;
    if (fs_size((char *)"/data/bt/bonds") <= 0) return;
    (void)z_proc_run("bt");
}

void netbt_hello(uint8_t f, uint8_t c)
{
    uint8_t was = srv.info.present;
    fw = f;
    caps = f >= 3 ? c : 0;
    srv.info.present = caps != 0;
    srv.info.vid = 0x303a;          // Espressif's USB vendor ID, for the record
    srv.info.pid = caps;
    // A HELLO after the controller was started: the ESP32 rebooted and
    // the controller with it.
    if (srv.info.usable || was != srv.info.present) {
        srv.info.usable = 0;
        ctl_sent = 0;
        st_head = st_tail = 0;
        new_gen();
    }
    start_bt();
}

void netbt_state(const uint8_t *p, uint16_t n)
{
    uint8_t ok = n >= 1 && p[0] == 0;
    if (n >= 2) caps = p[1];
    if (ok && !srv.info.usable) {
        srv.info.usable = 1;
        new_gen();
    } else if (!ok) {
        srv.info.errs++;
    }
}

void netbt_from_esp(const uint8_t *p, uint16_t n)
{
    uint8_t len[2];
    if (n < 2 || (p[0] != Z_USBBT_EVT && p[0] != Z_USBBT_ACL)) { srv.info.drops++; return; }
    if (!client || !srv.info.usable) return;            // nobody to read it
    if (n - 1 > (p[0] == Z_USBBT_EVT ? Z_USBBT_EVT_PKT : Z_USBBT_ACL_PKT) ||
        STAGE - st_used() < (uint32_t)n + 2) {
        srv.info.drops++;
        return;
    }
    len[0] = (uint8_t)n;
    len[1] = (uint8_t)(n >> 8);
    st_put(len, 2);
    st_put(p, n);
}

// Staged packets into the rings, in order, while they fit.
static void flush_in(void)
{
    int woke = 0;
    while (cli && st_used() >= 2) {
        uint32_t n = (uint32_t)st_at(0) | ((uint32_t)st_at(1) << 8), k;
        uint8_t type = st_at(2);
        uint8_t *dst;
        if (type == Z_USBBT_EVT) {
            uint32_t h = srv.evt_head;
            if (h - cli->evt_tail >= Z_USBBT_EVT_SLOTS) { srv.info.held++; break; }
            dst = srv.evt[h % Z_USBBT_EVT_SLOTS];
            for (k = 1; k < n; k++) dst[k - 1] = st_at(2 + k);
            srv.evt_len[h % Z_USBBT_EVT_SLOTS] = (uint16_t)(n - 1);
            if (h == cli->evt_tail) woke = 1;
            srv.evt_head = h + 1;
            srv.info.evts++;
        } else {
            uint32_t h = srv.acl_head;
            if (h - cli->acl_tail >= Z_USBBT_ACL_SLOTS) { srv.info.held++; break; }
            dst = srv.acl[h % Z_USBBT_ACL_SLOTS];
            for (k = 1; k < n; k++) dst[k - 1] = st_at(2 + k);
            srv.acl_len[h % Z_USBBT_ACL_SLOTS] = (uint16_t)(n - 1);
            if (h == cli->acl_tail) woke = 1;
            srv.acl_head = h + 1;
            srv.info.acl_in++;
        }
        st_tail += 2 + n;
    }
    if (woke) wake();
}

// bt's packets to the ESP32, in order. While the controller is not
// running they are dropped: bt starts over at the next generation.
static void flush_out(void)
{
    static uint8_t h4[1 + Z_USBBT_TX_PKT];
    while (cli && srv.tx_tail != cli->tx_head) {
        uint32_t i = srv.tx_tail % Z_USBBT_TX_SLOTS;
        uint16_t n = cli->tx_len[i];
        if (srv.info.usable && n && n <= Z_USBBT_TX_PKT) {
            h4[0] = cli->tx_type[i];
            memcpy(h4 + 1, (const void *)cli->tx[i], n);
            esp32link_hci_send(h4, (uint16_t)(n + 1));
            if (h4[0] == Z_USBBT_CMD) srv.info.cmds++; else srv.info.acl_out++;
        }
        srv.tx_tail++;
    }
}

static void detach(void)
{
    if (client && srv.info.usable) esp32link_hci_ctl(0);
    cli = NULL;
    client = 0;
    st_head = st_tail = 0;
}

static void reply(const z_msg_t *m, int32_t result)
{
    static z_blob_t b;
    z_obj_t o;
    srv.result = result;
    srv.len = result ? 0 : (uint32_t)(sizeof srv - 2 * sizeof(uint32_t));
    b.data = (uint8_t *)&srv;
    b.len = sizeof srv;
    memset(&o, 0, sizeof o);
    o.type = Z_BLOB;
    o.val.ptr = &b;
    (void)z_msg_new_send(m->from, Z_BT_LINK_REPLY, m->tag, o);
}

int netbt_is_msg(uint32_t subject)
{
    return subject == Z_BT_LINK_INFO || subject == Z_BT_LINK_OPEN ||
           subject == Z_BT_LINK_CLOSE || subject == Z_BT_LINK_KICK;
}

void netbt_msg(const z_msg_t *m)
{
    switch (m->subject) {
    case Z_BT_LINK_INFO:
        reply(m, 0);
        return;
    case Z_BT_LINK_OPEN: {
        const z_usbbt_cli_t *c = (const z_usbbt_cli_t *)z_blob_data(&m->obj);
        if (!srv.info.present) { reply(m, -19); return; }      // -ENODEV
        if (!c || z_blob_len(&m->obj) < sizeof *c || ((uintptr_t)c & 3u)) { reply(m, -22); return; }
        cli = (const volatile z_usbbt_cli_t *)c;
        client = m->from + 1;
        srv.evt_head = cli->evt_tail;
        srv.acl_head = cli->acl_tail;
        srv.tx_tail = cli->tx_head;
        st_head = st_tail = 0;
        // Start the controller (again: forwarding was stopped at the
        // last close); the answer, HCI_STATE, makes it usable.
        esp32link_hci_ctl(1);
        ctl_sent = 1;
        ctl_at = z_uptime_ticks();
        if (srv.info.usable) {
            srv.info.usable = 0;            // until it says so again
        }
        reply(m, 0);
        return;
    }
    case Z_BT_LINK_CLOSE:
        if (client == m->from + 1) detach();
        reply(m, 0);
        return;
    case Z_BT_LINK_KICK:
        if (client == m->from + 1) flush_out();
        return;
    }
}

void netbt_poll(void)
{
    uint32_t now = z_uptime_ticks();
    if (!client) return;
    flush_out();
    flush_in();
    // A start that was not answered (a lost frame): ask again.
    if (srv.info.present && !srv.info.usable && (!ctl_sent || now - ctl_at >= CTL_RETRY)) {
        esp32link_hci_ctl(1);
        ctl_sent = 1;
        ctl_at = now;
    }
    if (now - swept_at >= SWEEP_EVERY) {
        uint32_t st = Z_PROC_STATE_UNKNOWN;
        swept_at = now;
        z_proc_status(client - 1, &st, NULL);
        if (st != Z_PROC_STATE_RUNNING) detach();
    }
}

uint32_t netbt_idle_ticks(void)
{
    if (!client) return 0;
    if (st_used() || srv.tx_tail != cli->tx_head) return 1;
    if (srv.info.present && !srv.info.usable) return CTL_RETRY;
    return 0;
}
