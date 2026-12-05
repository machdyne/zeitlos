/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * USB host: a Bluetooth dongle, the transport half. See usbh_bt.h,
 * sw/common/zusbbt.h and docs/bluetooth.md.
 *
 * Written from the Bluetooth Core Specification (Vol 4, Part B: the
 * USB transport layer) and USB 2.0. No other host's code was read.
 *
 * -- The three directions --
 *
 *   commands   a class request to the interface (bmRequestType 0x20,
 *              bRequest 0, wIndex the interface), the command as its
 *              data stage. Run here, start to end, with the engine
 *              held: a few hundred microseconds.
 *   events     the interrupt IN endpoint, 16 bytes a packet. An
 *              auto-poll slot reads it every frame, by itself.
 *   ACL in     the bulk IN endpoint, 64 bytes a packet: a second slot.
 *   ACL out    the bulk OUT endpoint, from here like a command.
 *
 * -- Why the slots hold (HOLD, controller version 3) --
 *
 * An event longer than 16 bytes comes as several packets, an ACL
 * packet longer than 64 likewise, and each USB packet is a piece of a
 * stream: none may be lost. A RAW slot without HOLD overwrites its
 * buffer with the next packet whether or not software has read the
 * last, which is right for a mouse and wrong here. With HOLD, the slot
 * is not polled while its CHANGED bit is set; the dongle NAKs and keeps
 * its data until this has copied the packet out and cleared the bit.
 * LEN says how long the packet was. docs/usb_host.md, "Auto-poll".
 *
 * -- Reassembly --
 *
 * An HCI packet's length is in its header: an event's parameter length
 * (byte 1), an ACL packet's data length (bytes 2-3). Pieces are
 * collected until that many have come. Each HCI packet is its own USB
 * transfer, so a short packet before the end means something was lost:
 * the piece is dropped, counted, and the next packet starts afresh. A
 * zero-length packet (after a packet that ended on a multiple of the
 * endpoint's size) says nothing and is skipped.
 *
 * Each stream puts its packet together in place, in the next slot of
 * its own ring in bt's view (zusbbt.h), and moves the ring's head on
 * when it is whole.
 *
 * -- A full ring --
 *
 * A stream whose ring is full takes nothing from its auto-poll slot:
 * the slot's CHANGED bit stays set, HOLD stops the polling, and the
 * dongle waits. Nothing is lost however slowly bt reads.
 */

#include <stdio.h>
#include <string.h>

#include "usbh.h"
#include "usbh_hw.h"
#include "usbh_int.h"
#include "usbh_bt.h"

// Each stream lands in its own part of the scratch area the dongle
// enumerated with: events at +0 (16 bytes), ACL at +64 (64).
#define BT_OFF_EVT      0u
#define BT_OFF_ACL      64u
// Commands and ACL out go through the 512-byte area mass storage and
// USB ethernet use (0x000), for the reason usbh_ecm.c gives: all three
// run in the `usb` process, one at a time, start to end.
#define BT_OFF_TX       0x000u
#define BT_TX_MAX       512

#define BT_EVT_MPS      16
#define BT_ACL_MPS      64

#define BT_NAKS         2000        // NAKs before a transfer is abandoned
#define BT_HW_NAKS      3

typedef struct {
    uint8_t type;                   // Z_USBBT_EVT or Z_USBBT_ACL
    uint8_t slot;                   // auto-poll slot, 0xff none
    uint8_t ep, mps;
    uint16_t off;                   // landing offset in the packet buffer
    uint16_t have, need;            // need: 0 until the header is in
    uint8_t skip;                   // dropping the rest of a bad transfer
    // its ring, in srv
    uint8_t nslots;
    uint16_t max;                   // bytes a slot holds
    uint8_t *ring;
    uint16_t *lens;
    volatile uint32_t *head;
    const volatile uint32_t *tail;  // the reader's, NULL for none
} bt_stream_t;

static struct {
    // from the probe
    uint8_t ep_evt, ep_in, ep_out;
    uint8_t mps_evt, mps_in, mps_out;
    // the device
    uint8_t addr, xa, port, mps0;
    uint16_t scr;
    uint8_t tgl_out;
    uint8_t ready;
    uint8_t wake;
    uint8_t reader;
    bt_stream_t evt, acl;
} bt;
// Not in the struct above: an initialised struct goes in .data.
static int8_t bt_iface = -1;        // from the probe
static int8_t bt_dev = -1;          // index in usbh_devs, -1 none

static int8_t pend = -1;            // the device the probe found, mid-enumeration
static int8_t unusable = -1;        // a dongle left alone (too old a controller)
static z_usbbt_srv_t srv;

// ---------------------------------------------------------------
// descriptors
// ---------------------------------------------------------------

// The interface of class 0xE0/0x01/0x01 that has an interrupt IN and a
// bulk pair: interface 0 on every dongle seen, but taken from the
// descriptors rather than assumed. Its alternate setting 0 is the one
// that has them; interface 1 (voice) is left alone.
int z_usbh_bt_probe(int dev, const uint8_t *c, int n)
{
    int i, cur = -1;
    uint8_t ei = 0, bi = 0, bo = 0, mi = 0, mbi = 0, mbo = 0;

    if (bt.ready || (pend >= 0 && pend != dev)) return -1;
    for (i = 0; i + 2 <= n && c[i] >= 2 && i + c[i] <= n; i += c[i]) {
        const uint8_t *p = c + i;
        if (p[1] == 0x04 && p[0] >= 9) {           // interface
            if (cur >= 0) break;                    // the one before was it
            if (p[3] == 0 && p[5] == 0xe0 && p[6] == 0x01 && p[7] == 0x01)
                cur = p[2];
        } else if (p[1] == 0x05 && p[0] >= 7 && cur >= 0) {    // endpoint
            uint8_t a = p[2], at = p[3] & 3, m = p[4];
            if (at == 3 && (a & 0x80) && !ei) { ei = a & 0x0f; mi = m; }
            else if (at == 2 && (a & 0x80) && !bi) { bi = a & 0x0f; mbi = m; }
            else if (at == 2 && !(a & 0x80) && !bo) { bo = a & 0x0f; mbo = m; }
        }
    }
    if (cur < 0 || !ei || !bi || !bo) return -1;
    bt_iface = (int8_t)cur;
    bt.ep_evt = ei; bt.ep_in = bi; bt.ep_out = bo;
    // Full speed: interrupt and bulk at most 64. An event endpoint
    // larger than 16 would still work; its landing area is not.
    bt.mps_evt = (mi == 0 || mi > BT_EVT_MPS) ? BT_EVT_MPS : mi;
    bt.mps_in = (mbi == 0 || mbi > BT_ACL_MPS) ? BT_ACL_MPS : mbi;
    bt.mps_out = (mbo == 0 || mbo > BT_ACL_MPS) ? BT_ACL_MPS : mbo;
    pend = (int8_t)dev;
    return cur;
}

// ---------------------------------------------------------------
// binding
// ---------------------------------------------------------------

static void stream_init(bt_stream_t *s, int slot, uint8_t ep, uint8_t mps,
                        uint16_t off)
{
    s->slot = (uint8_t)slot;
    s->ep = ep;
    s->mps = mps;
    s->off = off;
    s->have = s->need = 0;
    s->skip = 0;
}

static void slot_start(const bt_stream_t *s)
{
    // RAW, with HOLD, into its landing area; every frame (interval 0:
    // the slot is due at each frame tick).
    z_usbh_wr(Z_USBH_POLL_B(s->slot), Z_USBH_PB_OFF(s->off) |
                                      Z_USBH_PB_MODE(Z_USBH_MODE_RAW) |
                                      Z_USBH_PB_HOLD);
    z_usbh_wr(Z_USBH_POLL_A(s->slot), Z_USBH_PA_ADDR(bt.addr) |
                                      Z_USBH_PA_ENDP(s->ep) |
                                      ((uint32_t)bt.xa << 11) |
                                      Z_USBH_PA_PORT(bt.port) |
                                      Z_USBH_PA_MPS(s->mps) |
                                      Z_USBH_PA_INTERVAL(0) |
                                      Z_USBH_PA_ENABLE);
}

static void slot_stop(bt_stream_t *s)
{
    if (s->slot == 0xff) return;
    z_usbh_wr(Z_USBH_POLL_A(s->slot), 0);
    z_usbh_wr(Z_USBH_POLL_B(s->slot), 0);
    usbh_slot_free(s->slot);
    s->slot = 0xff;
}

static void info_ids(const z_usbh_dev_t *dv)
{
    srv.info.vid = (uint16_t)(dv->d_vid_lo | (dv->d_vid_hi << 8));
    srv.info.pid = (uint16_t)(dv->d_pid_lo | (dv->d_pid_hi << 8));
    srv.info.iface = (uint8_t)bt_iface;
}

int z_usbh_bt_bind(int dev)
{
    z_usbh_dev_t *dv = &usbh_devs[dev];
    int s0, s1;
    uint16_t scr;

    if (pend != dev) return 0;
    pend = -1;

    // A controller without HOLD would lose pieces of events: say so
    // and leave the dongle alone rather than run it badly.
    if (Z_USBH_CFG_VERSION(z_usbh_rd(Z_USBH_CONFIG)) < Z_USBH_VERSION_HOLD) {
        printf("usb: %d: Bluetooth needs USB host v%d\n", dv->addr,
               Z_USBH_VERSION_HOLD);
        info_ids(dv);
        srv.info.present = 1;
        srv.info.usable = 0;
        unusable = (int8_t)dev;
        return 0;
    }

    scr = usbh_scr_take_big();
    s0 = usbh_slot_take();
    s1 = usbh_slot_take();
    if (!scr || s0 < 0 || s1 < 0) {
        if (scr) usbh_scr_free(scr);
        if (s0 >= 0) usbh_slot_free(s0);
        if (s1 >= 0) usbh_slot_free(s1);
        printf("usb: %d: Bluetooth: no 2 poll slots free\n", dv->addr);
        return 0;
    }

    bt_dev = (int8_t)dev;
    bt.addr = dv->addr;
    bt.xa = dv->xa_flags;
    bt.port = dv->port;
    bt.mps0 = dv->mps0 ? dv->mps0 : 8;
    bt.scr = scr;
    // SET_CONFIGURATION reset every endpoint to DATA0; the slots keep
    // their own toggles from 0 (a fresh POLL_A).
    bt.tgl_out = 0;
    stream_init(&bt.evt, s0, bt.ep_evt, bt.mps_evt, (uint16_t)(scr + BT_OFF_EVT));
    stream_init(&bt.acl, s1, bt.ep_in, bt.mps_in, (uint16_t)(scr + BT_OFF_ACL));
    slot_start(&bt.evt);
    slot_start(&bt.acl);
    z_usbh_wr(Z_USBH_CTRL, z_usbh_rd(Z_USBH_CTRL) | Z_USBH_CTRL_FRAME_EN);

    info_ids(dv);
    srv.info.present = 1;
    srv.info.usable = 1;
    srv.info.gen++;
    if (!bt.evt.head) z_usbh_bt_attach(NULL, NULL);
    bt.ready = 1;
    printf("usb: %d: Bluetooth dongle %04x:%04x\n", dv->addr,
           srv.info.vid, srv.info.pid);
    usbh_notify(Z_USBH_NOTE_BT);
    return 1;
}

void z_usbh_bt_forget(int dev)
{
    if (pend == dev) pend = -1;
    if (unusable == dev) {
        // The dongle that bound nothing (too old a controller) is gone.
        unusable = -1;
        srv.info.present = 0;
    }
    if (bt_dev != dev) return;
    slot_stop(&bt.evt);
    slot_stop(&bt.acl);
    if (bt.scr) usbh_scr_free(bt.scr);
    bt.scr = 0;
    bt_dev = -1;
    bt.ready = 0;
    srv.info.present = 0;
    srv.info.usable = 0;
    srv.info.gen++;
    printf("usb: Bluetooth dongle gone\n");
    usbh_notify(Z_USBH_NOTE_BT);
}

int z_usbh_bt_ready(void)
{
    return bt.ready;
}

z_usbbt_srv_t *z_usbh_bt_srv(void)
{
    return &srv;
}

static void ring_init(bt_stream_t *s, uint8_t type, uint8_t n, uint16_t max,
                      uint8_t *ring, uint16_t *lens, volatile uint32_t *head,
                      const volatile uint32_t *tail)
{
    s->type = type;
    s->nslots = n;
    s->max = max;
    s->ring = ring;
    s->lens = lens;
    s->head = head;
    s->tail = tail;
    if (tail) *head = *tail;        // both start empty
}

void z_usbh_bt_attach(const volatile uint32_t *evt_tail,
                      const volatile uint32_t *acl_tail)
{
    ring_init(&bt.evt, Z_USBBT_EVT, Z_USBBT_EVT_SLOTS, Z_USBBT_EVT_PKT,
              &srv.evt[0][0], srv.evt_len, &srv.evt_head, evt_tail);
    ring_init(&bt.acl, Z_USBBT_ACL, Z_USBBT_ACL_SLOTS, Z_USBBT_ACL_PKT,
              &srv.acl[0][0], srv.acl_len, &srv.acl_head, acl_tail);
    bt.reader = evt_tail != NULL;
}

int z_usbh_bt_take_wake(void)
{
    int w = bt.wake;
    bt.wake = 0;
    return w;
}

int z_usbh_bt_waiting(void)
{
    return bt.ready && bt.reader &&
           (*bt.evt.head - *bt.evt.tail >= bt.evt.nslots ||
            *bt.acl.head - *bt.acl.tail >= bt.acl.nslots);
}

// ---------------------------------------------------------------
// receive: slots -> packets, in place in the rings
// ---------------------------------------------------------------

// Room for the packet being put together: always without a reader,
// whose packets go nowhere.
static int room(const bt_stream_t *s)
{
    return !s->tail || *s->head - *s->tail < s->nslots;
}

static uint8_t *slot_mem(const bt_stream_t *s)
{
    return s->ring + (*s->head % s->nslots) * s->max;
}

// The length a header says, once enough of it is in. 0 until then.
static uint16_t need_of(const bt_stream_t *s, const uint8_t *b)
{
    if (s->type == Z_USBBT_EVT)
        return s->have >= 2 ? (uint16_t)(2 + b[1]) : 0;
    return s->have >= 4 ? (uint16_t)(4 + (b[2] | (b[3] << 8))) : 0;
}

// A whole packet: its ring's head moves on, and bt is told if that
// ring had been empty. Without a reader it is simply forgotten.
static void commit(bt_stream_t *s)
{
    uint32_t h = *s->head;
    if (s->type == Z_USBBT_EVT) srv.info.evts++;
    else srv.info.acl_in++;
    if (s->tail) {
        s->lens[h % s->nslots] = s->have;
        if (h == *s->tail) bt.wake = 1;
        *s->head = h + 1;
    }
    s->have = s->need = 0;
}

// A packet that cannot be taken -- longer than a slot, or a header
// that says so -- is dropped whole: the rest of its USB transfer, up
// to the short packet that ends it, is read and thrown away, so that
// its middle is not taken for the start of the next one.
static void drop(bt_stream_t *s, int short_pkt)
{
    srv.info.drops++;
    s->have = s->need = 0;
    s->skip = !short_pkt;
}

// One packet from a slot's landing area into its stream's next slot.
static void take(bt_stream_t *s, uint32_t pb)
{
    uint8_t *b = slot_mem(s);
    int n = (int)Z_USBH_PB_LEN(pb), k, short_pkt;
    uint32_t a = Z_USBH_BUF + s->off;

    if (n > s->mps) n = s->mps;
    short_pkt = n < s->mps;
    for (k = 0; k < n; k++) {
        uint8_t c = z_usbh_rb(a + (uint32_t)k);
        if (s->skip) continue;              // the tail of a dropped one
        if (s->have >= s->max) {            // longer than a slot holds
            drop(s, short_pkt);
            break;
        }
        b[s->have++] = c;
        if (!s->need) {
            s->need = need_of(s, b);
            if (s->need > s->max) {
                drop(s, short_pkt);
                break;
            }
        }
        if (s->need && s->have == s->need) {
            // Bytes after the end of a packet, in the same USB packet,
            // would be a dongle that does not end each HCI packet with
            // a transfer. Not seen; dropped and counted.
            if (k + 1 < n) srv.info.drops++;
            commit(s);
            break;
        }
    }
    // Taken: the slot may fetch the next one.
    z_usbh_wr(Z_USBH_POLL_B(s->slot), pb & ~Z_USBH_PB_CHANGED);
    if (s->skip) {
        if (short_pkt) s->skip = 0;
        return;
    }
    // The transfer ended short of the length its header gave (a
    // zero-length packet after a whole one has nothing in progress).
    if (short_pkt && s->have) {
        srv.info.drops++;
        s->have = s->need = 0;
    }
}

static void stream_step(bt_stream_t *s)
{
    uint32_t pb;
    int guard;
    for (guard = 0; guard < 4; guard++) {
        if (!room(s)) {                     // the ring full: the slot waits
            srv.info.held++;
            return;
        }
        pb = z_usbh_rd(Z_USBH_POLL_B(s->slot));
        if (!(pb & Z_USBH_PB_CHANGED)) return;
        take(s, pb);
    }
}

void z_usbh_bt_step(int dev)
{
    if (!bt.ready || bt_dev != dev) return;
    stream_step(&bt.evt);
    stream_step(&bt.acl);
}

void z_usbh_bt_service(void)
{
    if (bt.ready && bt.reader) {
        stream_step(&bt.evt);
        stream_step(&bt.acl);
    }
}

// ---------------------------------------------------------------
// send: commands and ACL out, engine held
// ---------------------------------------------------------------

static void pace(void)
{
    volatile uint32_t g;
    for (g = 0; g < 2000u; g++) { }
}

// One request on the engine, as usbh_ecm.c's: XACT_S, or ~0 if it
// never finished. The toggle comes back advanced by what was ACKed.
static uint32_t run(int pid, uint8_t ep, uint8_t mps, uint8_t *tgl,
                    uint32_t off, uint32_t len, int ac)
{
    uint32_t s = Z_USBH_XS_PENDING, g;

    z_usbh_wr(Z_USBH_XACT_A,
              Z_USBH_XA_ADDR(bt.addr) | Z_USBH_XA_ENDP(ep) |
              Z_USBH_XA_PID(pid) | Z_USBH_XA_PORT(bt.port) |
              Z_USBH_XA_MPS(mps) | ((uint32_t)bt.xa << 13) |
              (*tgl ? Z_USBH_XA_TOGGLE : 0) |
              (ac ? Z_USBH_XA_AUTOCONT : 0));
    z_usbh_wr(Z_USBH_XACT_B, Z_USBH_XB_OFF(off) | Z_USBH_XB_LEN(len) |
                             Z_USBH_XB_NAK(BT_HW_NAKS) | Z_USBH_XB_START);
    for (g = 0; g < 2000000u; g++) {
        s = z_usbh_rd(Z_USBH_XACT_S);
        if (!(s & Z_USBH_XS_PENDING)) break;
    }
    if (s & Z_USBH_XS_PENDING) return ~0u;
    *tgl = (uint8_t)Z_USBH_XS_TOGGLE(s);
    return s;
}

static void copy_in(uint32_t off, const uint8_t *src, int n)
{
    int i;
    uint32_t w;
    for (i = 0; i < n; i += 4) {
        w = src[i];
        if (i + 1 < n) w |= (uint32_t)src[i + 1] << 8;
        if (i + 2 < n) w |= (uint32_t)src[i + 2] << 16;
        if (i + 3 < n) w |= (uint32_t)src[i + 3] << 24;
        z_usbh_wr(Z_USBH_BUF + off + (uint32_t)i, w);
    }
}

// Every byte of [off, off+len) out in one auto-continued request,
// retried from where it stopped while the device NAKs. 0 or -1.
static int out_all(uint8_t ep, uint8_t mps, uint8_t *tgl, uint32_t off, int len)
{
    int sent = 0, naks = 0;
    uint32_t s;
    uint8_t st;
    for (;;) {
        s = run(Z_USBH_PID_OUT, ep, mps, tgl, off + (uint32_t)sent,
                (uint32_t)(len - sent), 1);
        if (s == ~0u) return -1;
        st = (uint8_t)Z_USBH_XS_STATUS(s);
        if (Z_USBH_XS_LEN(s)) naks = 0;
        sent += (int)Z_USBH_XS_LEN(s);
        if (st == Z_USBH_ST_OK && sent >= len) return 0;
        if (st == Z_USBH_ST_OK) continue;
        if (st == Z_USBH_ST_NAK && ++naks <= BT_NAKS) { pace(); continue; }
        return -1;
    }
}

int z_usbh_bt_cmd(const uint8_t *pkt, int len)
{
    uint8_t setup[8], tgl;
    uint32_t s;
    int naks = 0, r = -1;
    uint8_t st;

    if (!bt.ready || len < 3 || len > 3 + 255 || 8 + len > BT_TX_MAX) return -1;
    if (!z_usbh_bus_reserve()) { srv.info.errs++; return -1; }

    // SETUP: class, interface; bRequest 0; wIndex the interface
    // (Core Vol 4 Part B, 2.2.1: 0x20 0x00 0x0000 0x0000 len).
    setup[0] = 0x20; setup[1] = 0x00;
    setup[2] = 0; setup[3] = 0;
    setup[4] = (uint8_t)bt_iface; setup[5] = 0;
    setup[6] = (uint8_t)len; setup[7] = (uint8_t)(len >> 8);
    copy_in(BT_OFF_TX, setup, 8);
    copy_in(BT_OFF_TX + 8, pkt, len);

    for (;;) {
        tgl = 0;
        s = run(Z_USBH_PID_SETUP, 0, bt.mps0, &tgl, BT_OFF_TX, 8, 0);
        if (s == ~0u) goto out;
        st = (uint8_t)Z_USBH_XS_STATUS(s);
        if (st == Z_USBH_ST_OK) break;
        if ((st == Z_USBH_ST_NAK || st == Z_USBH_ST_TIMEOUT ||
             st == Z_USBH_ST_CRCERR) && ++naks <= 8) { pace(); continue; }
        goto out;
    }
    // Data: DATA1 first.
    tgl = 1;
    if (out_all(0, bt.mps0, &tgl, BT_OFF_TX + 8, len) != 0) goto out;
    // Status: an IN of length 0, DATA1.
    naks = 0;
    for (;;) {
        tgl = 1;
        s = run(Z_USBH_PID_IN, 0, bt.mps0, &tgl, BT_OFF_TX + 8 + (uint32_t)len, 0, 0);
        if (s == ~0u) goto out;
        st = (uint8_t)Z_USBH_XS_STATUS(s);
        if (st == Z_USBH_ST_OK || st == Z_USBH_ST_SHORT) { r = 0; break; }
        if (st == Z_USBH_ST_NAK && ++naks <= BT_NAKS) { pace(); continue; }
        goto out;
    }
out:
    z_usbh_bus_release();
    if (r) srv.info.errs++;
    else srv.info.cmds++;
    return r;
}

int z_usbh_bt_acl(const uint8_t *pkt, int len)
{
    int done = 0, chunk, r = 0;

    if (!bt.ready || len < 4 || len > Z_USBBT_ACL_PKT) return -1;
    if (!z_usbh_bus_reserve()) { srv.info.errs++; return -1; }
    // In chunks of the landing area; each an auto-continued request.
    // No zero-length packet after one that ends on 64: the dongle
    // reads the length from the header.
    while (done < len) {
        chunk = len - done;
        if (chunk > BT_TX_MAX) chunk = BT_TX_MAX;
        copy_in(BT_OFF_TX, pkt + done, chunk);
        if (out_all(bt.ep_out, bt.mps_out, &bt.tgl_out, BT_OFF_TX, chunk) != 0) {
            r = -1;
            break;
        }
        done += chunk;
    }
    z_usbh_bus_release();
    if (r) srv.info.errs++;
    else srv.info.acl_out++;
    return r;
}

void z_usbh_bt_dump(const char *pre)
{
    if (!srv.info.present) return;
    printf("%sbt: evt %lu acl %lu/%lu cmd %lu err %lu drop %lu full %lu%s\n", pre,
           (unsigned long)srv.info.evts, (unsigned long)srv.info.acl_in,
           (unsigned long)srv.info.acl_out, (unsigned long)srv.info.cmds,
           (unsigned long)srv.info.errs, (unsigned long)srv.info.drops,
           (unsigned long)srv.info.held, bt.reader ? "" : ", no reader");
}
