/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * `bt`: Bluetooth (docs/bluetooth.md). One program, two roles.
 *
 *   bt                 the driver, when none is running: registers as
 *                      `bt0`, takes the dongle from `usb` (zusbbt.h),
 *                      brings its controller up and answers requests.
 *                      Start it with `run bt`, or let a command start it.
 *   bt info            the dongle and its controller
 *   bt scan [SECS]     the devices around: an inquiry (BR/EDR) and an
 *                      LE scan of SECS seconds each (default 5), then
 *                      the names of those that gave none
 *   bt pair [ADDR]     pair with a keyboard or mouse in pairing mode;
 *                      without ADDR, the first one a short scan finds
 *   bt list            paired devices, and which are connected
 *   bt connect ADDR    connect to a paired device
 *   bt disconnect ADDR
 *   bt forget ADDR     unpair
 *   bt stop            the driver lets the dongle go and exits
 *
 * A command is a client: it finds `bt0` (starting it if need be), sends
 * it the line (zbt.h) and prints the answer -- on the posix shell's
 * terminal when run from one, else on the console.
 *
 * The driver: the HCI layer (hci.c), the host layer above it (host.c:
 * connections, pairing, L2CAP, SDP, the HID host), and here what they
 * need from the system -- pairings kept on the card (/data/bt/bonds),
 * keys into the kernel's HID ring (hid_inject), the pointer into the
 * virtual mouse (reg_vmouse).
 */

#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

#include "../../common/zeitlos.h"
#include "../../common/zsoc.h"
#include "../../common/zport.h"
#include "../../common/zwin.h"
#include "../../common/zargs.h"
#include "../../common/zusbproto.h"
#include "../../common/zusbbt.h"
#include "../../common/zbt.h"
#include "../posix/posix.h"

#include "../../common/zfsapp.h"
#include "../../common/zkbd.h"
#include "../../common/zrng.h"
#include "../../common/znetbt.h"

#include "hci.h"
#include "host.h"
#include "rtlfw.h"
#include "bttrace.h"
#include "../../common/zrtc.h"
#include "bttext.h"

// -- the console, for the driver's own few lines --

static void logf_(const char *fmt, ...)
{
    char b[160];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof b - 1) n = (int)sizeof b - 1;
    write(1, b, (size_t)n);
}

// Milliseconds from the tick, in 32 bits (no 64-bit division linked):
// wraps after 49 days, and every comparison here is a difference.
static uint32_t now_ms(void)
{
    uint32_t t = z_uptime_ticks();
    return t / Z_TICK_HZ * 1000u + t % Z_TICK_HZ * 1000u / Z_TICK_HZ;
}

static uint32_t ms_to_ticks(uint32_t ms)
{
    uint32_t t = ms / 1000u * Z_TICK_HZ + ms % 1000u * Z_TICK_HZ / 1000u;
    return t ? t : 1;
}

// ===================================================================
// the driver
// ===================================================================

static z_usbbt_cli_t cli __attribute__((aligned(4)));
static const volatile z_usbbt_srv_t *srv;

// Where the controller is: a USB dongle through usbx, or the ESP32 on
// the network link through netx (docs/bluetooth.md, "The ESP32 as a
// controller"). The same rings either way; these are the calls that
// differ.
typedef struct {
    const char *what;               // for messages
    bool (*info)(z_usbbt_info_t *);
    const volatile z_usbbt_srv_t *(*open)(z_usbbt_cli_t *);
    void (*close)(void);
    void (*kick)(void);
    bool (*alive)(void);
} bt_link_t;

static const bt_link_t links[2] = {
    { "dongle", z_usbbt_info, z_usbbt_open, z_usbbt_close, z_usbbt_kick, z_usbbt_alive },
    { "ESP32", z_netbt_info, z_netbt_open, z_netbt_close, z_netbt_kick, z_netbt_alive },
};
static const bt_link_t *cur_link;       // the one open, NULL none
static hci_t hci;
static host_t host;
static uint32_t gen_seen;
static bool no_bt_in_usb;           // usb answered, but knows no BT_* op

// -- `bt trace`: every HCI packet, to /data/bt/trace.log (bttrace.c) --
//
// While /data/bt/trace.on exists, bt traces from its first packet, so
// a controller's bring-up is in it: `bt trace on` makes the file and
// starts at once; the next start of bt (`bt stop`, then any bt
// command) catches the bring-up too. `bt trace off` stops and deletes
// the marker. The log holds keys and what is typed: docs/bluetooth.md,
// "Tracing".

#define TRACE_FILE  "/data/bt/trace.log"
#define TRACE_MARK  "/data/bt/trace.on"
#define TRACE_MAX   (8u << 20)

static bttrace_t trace;
static int trace_fd = -1;
static uint64_t trace_t0;           // microseconds at now_ms() == 0
static uint32_t trace_flushed;
static uint32_t trace_synced;     // trace.bytes at the last fs_sync

static int trace_write(void *up, const uint8_t *p, int n)
{
    (void)up;
    return trace_fd >= 0 ? fs_write_chunk(trace_fd, p, n) : -1;
}

static void trace_start(void)
{
    if (trace.on) return;
    fs_mkdir("/data");
    fs_mkdir("/data/bt");
    trace_fd = fs_open_write(TRACE_FILE);
    if (trace_fd < 0) return;
    // Real time where the clock is set; else time since boot (the
    // relative times are what matter).
    trace_t0 = z_rtc_available() && z_rtc_valid()
             ? (uint64_t)z_rtc_seconds() * 1000000u - (uint64_t)now_ms() * 1000u : 0;
    trace.write = trace_write;
    trace_synced = 0;
    trace.up = NULL;
    trace.max = TRACE_MAX;
    if (bttrace_start(&trace) != 0) {
        fs_close_handle(trace_fd);
        trace_fd = -1;
    }
}

static void trace_stop(void)
{
    bttrace_flush(&trace);
    trace.on = 0;
    if (trace_fd >= 0) fs_close_handle(trace_fd);
    trace_fd = -1;
}

static void trace_pkt(int in, uint8_t type, const uint8_t *p, int n)
{
    if (!trace.on) return;
    bttrace_packet(&trace, in, type, p, n, trace_t0 + (uint64_t)now_ms() * 1000u);
}

// Written out every half second, so a crash loses little.
static void trace_tick(void)
{
    uint32_t t = now_ms();
    if (!trace.on || t - trace_flushed < 500) return;
    trace_flushed = t;
    if (bttrace_flush(&trace) != 0) {
        logf_("bt: trace: the card would not take more; stopped\n");
        trace_stop();
        return;
    }
    // And the directory entry: FatFs writes the file's size there only
    // on a sync or a close, so without this the file reads as 0 bytes
    // (and a copy of it is empty) for as long as bt runs.
    if (trace.bytes != trace_synced && trace_fd >= 0) {
        trace_synced = trace.bytes;
        fs_sync(trace_fd);
    }
}

// A packet to the dongle: into our ring, and `usb` kicked if it had
// sent everything before it.
static int send_pkt(void *ctx, uint8_t type, const uint8_t *p, int len)
{
    uint32_t h = cli.tx_head, i;
    (void)ctx;
    if (!srv || len > Z_USBBT_TX_PKT) return -1;
    if (h - srv->tx_tail >= Z_USBBT_TX_SLOTS) return -1;
    i = h % Z_USBBT_TX_SLOTS;
    trace_pkt(0, type, p, len);
    memcpy(cli.tx[i], p, (size_t)len);
    cli.tx_type[i] = type;
    cli.tx_len[i] = (uint16_t)len;
    cli.tx_head = h + 1;
    if (srv->tx_tail == h) cur_link->kick();
    return 0;
}

static uint32_t acl_seen;

// Everything the dongle sent: events first (zusbbt.h says why).
static void drain(void)
{
    if (!srv) return;
    while (srv->evt_head != cli.evt_tail) {
        uint32_t k = cli.evt_tail % Z_USBBT_EVT_SLOTS;
        hci.now = now_ms();
        trace_pkt(1, Z_USBBT_EVT, (const uint8_t *)srv->evt[k], srv->evt_len[k]);
        hci_event(&hci, (const uint8_t *)srv->evt[k], srv->evt_len[k]);
        cli.evt_tail++;
    }
    while (srv->acl_head != cli.acl_tail) {
        uint32_t k = cli.acl_tail % Z_USBBT_ACL_SLOTS;
        acl_seen++;
        hci.now = now_ms();
        trace_pkt(1, Z_USBBT_ACL, (const uint8_t *)srv->acl[k], srv->acl_len[k]);
        hci_acl_in(&hci, (const uint8_t *)srv->acl[k], srv->acl_len[k]);
        cli.acl_tail++;
    }
}

// Is there a controller? A USB dongle first (plugged in on purpose),
// then the ESP32. no_bt_in_usb: `usb` answered without Bluetooth (no
// usbx) -- said only if the ESP32 has none either.
static int link_there(const bt_link_t *l, z_usbbt_info_t *in)
{
    if (!l->info(in)) return 0;
    // The ESP32's controller is started when bt attaches: present is
    // enough. A dongle must be usable already (USB host v3).
    return in->present && (l == &links[1] || in->usable);
}

static void dongle_open(void)
{
    z_usbbt_info_t in;
    uint32_t pid;
    int k;
    no_bt_in_usb = false;
    for (k = 0; k < 2; k++) {
        memset(&in, 0, sizeof in);
        if (!link_there(&links[k], &in)) {
            if (k == 0 && !in.present && z_pid_lookup(Z_USB_SERVICE, &pid) && !z_usbbt_info(&in))
                no_bt_in_usb = true;
            continue;
        }
        srv = links[k].open(&cli);
        if (!srv) continue;
        cur_link = &links[k];
        no_bt_in_usb = false;
        gen_seen = srv->info.gen;
        hci.send = send_pkt;
        hci.ctx = NULL;
        if (srv->info.usable) {
            hci.now = now_ms();
            hci_start(&hci);
            logf_("bt: %s %04x:%04x, bringing it up\n", cur_link->what, srv->info.vid, srv->info.pid);
        } else {
            logf_("bt: %s, starting its controller\n", cur_link->what);
        }
        return;
    }
}

static void dongle_lost(const char *why)
{
    if (srv) logf_("bt: %s\n", why);
    srv = NULL;
    cur_link = NULL;
    hci_down(&hci);
    host_down(&host);
}

// The dongle unplugged and plugged back (a new generation), or `usb`
// restarted (its ring gone).
static void dongle_watch(void)
{
    if (!srv) return;
    if (!cur_link->alive()) { dongle_lost(cur_link == &links[0] ? "usb restarted" : "net restarted"); return; }
    if (srv->info.gen != gen_seen) {
        gen_seen = srv->info.gen;
        if (srv->info.present && srv->info.usable) {
            hci.now = now_ms();
            hci_start(&hci);
            logf_("bt: %s ready, bringing it up\n", cur_link->what);
        } else {
            hci_down(&hci);
            host_down(&host);
            logf_("bt: dongle gone\n");
        }
    }
}

// -- bonds: /data/bt/bonds, every paired device's record --
//
// One file of fixed records (host.h, bt_bond_t), read whole and written
// whole: eight at most, about 600 bytes each. The link keys are in it,
// so whoever has the card can pretend to be this machine to those
// devices; docs/bluetooth.md, "Pairings".

#define BOND_DIR    "/data/bt"
#define BOND_FILE   "/data/bt/bonds"

static bt_bond_t bonds[BT_BONDS_MAX];
static int nbonds = -1;             // -1: not read yet

static void bonds_read(void)
{
    int n = fs_read_file((char *)BOND_FILE, (char *)bonds, (int)sizeof bonds);
    int k, j = 0;
    nbonds = 0;
    if (n <= 0) return;
    for (k = 0; k < n / (int)sizeof(bt_bond_t); k++)
        if (bonds[k].magic == BT_BOND_MAGIC) {
            if (j != k) bonds[j] = bonds[k];
            j++;
        }
    nbonds = j;
}

static int bonds_write(void)
{
    int len = nbonds * (int)sizeof(bt_bond_t);
    fs_mkdir("/data");
    fs_mkdir(BOND_DIR);
    if (!len) { fs_unlink((char *)BOND_FILE); return 0; }
    return fs_write_file((char *)BOND_FILE, (char *)bonds, len) == len ? 0 : -1;
}

static int bond_find(const uint8_t *a)
{
    int k;
    if (nbonds < 0) bonds_read();
    for (k = 0; k < nbonds; k++) if (!memcmp(bonds[k].addr, a, 6)) return k;
    return -1;
}

static int bond_load(void *up, const uint8_t addr[6], bt_bond_t *b)
{
    int k = bond_find(addr);
    (void)up;
    if (k < 0) return -1;
    *b = bonds[k];
    return 0;
}

static int bond_save(void *up, const bt_bond_t *b)
{
    int k = bond_find(b->addr);
    (void)up;
    if (k < 0) {
        if (nbonds >= BT_BONDS_MAX) {
            // Full: the oldest goes.
            memmove(&bonds[0], &bonds[1], sizeof bonds[0] * (BT_BONDS_MAX - 1));
            nbonds--;
        }
        k = nbonds++;
    }
    bonds[k] = *b;
    return bonds_write();
}

static int bond_forget(void *up, const uint8_t addr[6])
{
    int k = bond_find(addr);
    (void)up;
    if (k < 0) return -1;
    memmove(&bonds[k], &bonds[k + 1], sizeof bonds[0] * (size_t)(nbonds - k - 1));
    nbonds--;
    return bonds_write();
}

static int bond_list(void *up, uint8_t (*addrs)[6], int max)
{
    int k;
    (void)up;
    if (nbonds < 0) bonds_read();
    for (k = 0; k < nbonds && k < max; k++) memcpy(addrs[k], bonds[k].addr, 6);
    return k;
}

// -- a Realtek dongle's firmware, from the card (rtlfw.c) --
//
// /data/bt/rtl_bt/NAME_fw.bin and NAME_config.bin, as linux-firmware's
// rtl_bt directory has them: the whole directory can be copied there.
// Read a piece at a time as the download goes, never whole.

#define RTL_DIR "/data/bt/rtl_bt/"

static const rtlfw_ic_t *rtl_ic;
static rtlfw_t rtl;
static int rtl_fd[2] = { -1, -1 };
static char rtl_path[2][48];

static int rtl_size(void *up, int file)
{
    (void)up;
    return fs_size(rtl_path[file]) > 0 ? fs_size(rtl_path[file]) : -1;
}

static int rtl_read(void *up, int file, uint32_t off, uint8_t *buf, int n)
{
    int got = 0;
    (void)up;
    if (rtl_fd[file] < 0) rtl_fd[file] = fs_open_read(rtl_path[file]);
    if (rtl_fd[file] < 0 || !fs_seek(rtl_fd[file], off)) return -1;
    while (got < n) {
        int m = fs_read_chunk(rtl_fd[file], buf + got, n - got);
        if (m <= 0) break;
        got += m;
    }
    return got;
}

static void rtl_close(void)
{
    int k;
    for (k = 0; k < 2; k++) {
        if (rtl_fd[k] >= 0) fs_close_handle(rtl_fd[k]);
        rtl_fd[k] = -1;
    }
}

static int rtl_check(void *up, const hci_info_t *in)
{
    (void)up;
    rtl_ic = rtlfw_ic(in->manuf, in->lmp_sub, in->hci_rev, in->hci_ver);
    return rtl_ic != NULL;
}

static int rtl_begin(void *up, uint8_t rom)
{
    static const rtlfw_io_t io = { NULL, rtl_size, rtl_read };
    int e;
    (void)up;
    snprintf(rtl_path[0], sizeof rtl_path[0], RTL_DIR "%s_fw.bin", rtl_ic->name);
    snprintf(rtl_path[1], sizeof rtl_path[1], RTL_DIR "%s_config.bin", rtl_ic->name);
    rtl_close();
    e = rtlfw_prepare(&rtl, rtl_ic, rom, &io);
    if (e != RTLFW_OK) {
        logf_("bt: Realtek %s in ROM mode: %s (%s)\n", rtl_ic->name, rtlfw_error(e), rtl_path[0]);
        rtl_close();
        return e;
    }
    logf_("bt: Realtek %s in ROM mode (ROM version %u): loading %u bytes from %s%s\n",
          rtl_ic->name, rom, (unsigned)rtl.total, rtl_path[0], rtl.config_len ? " and its config" : "");
    return rtl.frags;
}

static int rtl_frag(void *up, int k, uint8_t *out)
{
    (void)up;
    return rtlfw_fragment(&rtl, k, out);
}

static void rtl_done(void *up, int ok)
{
    (void)up;
    rtl_close();
    logf_("bt: Realtek firmware %s\n", ok ? "loaded; starting the controller again" : "download failed");
}

static const hci_fw_t rtl_fw = {
    RTLFW_OP_READ_ROM, RTLFW_OP_DOWNLOAD, rtl_check, rtl_begin, rtl_frag, rtl_done,
};

// -- keys and the pointer --

static void key_out(void *up, uint32_t ev)
{
    (void)up;
    hid_inject((int32_t)ev);
}

// The pointer: where it is, on the 640x480 the virtual mouse speaks.
// It starts where the pointer is now -- the virtual mouse's, or the USB
// mouse's -- and starts there again whenever something else took it
// (wm clears the virtual mouse when a USB mouse moves).
static bool have_vmouse;
static int px = 320, py = 240;
static uint8_t pwheel;
static uint32_t vm_last;

static void ptr_seed(void)
{
    uint32_t c = reg_vmouse;
    if (!(c & Z_VMOUSE_PRESENT)) {
        uint8_t typ1 = (reg_usb1_info >> 24) & 3;
        c = (typ1 == 2) ? reg_usb1_cursor : reg_usb0_cursor;
    }
    px = (int)Z_VMOUSE_X(c);
    py = (int)Z_VMOUSE_Y(c);
}

static void ptr_out(void *up, int dx, int dy, uint8_t buttons, int wheel)
{
    uint32_t v;
    (void)up;
    if (!have_vmouse) return;
    if (reg_vmouse != vm_last) ptr_seed();
    px += dx;
    py += dy;
    if (px < 0) px = 0;
    if (px > 639) px = 639;
    if (py < 0) py = 0;
    if (py > 479) py = 479;
    pwheel = (uint8_t)(pwheel + wheel);
    // HID buttons 1, 2, 3 are left, right, middle: the same bits.
    v = Z_VMOUSE_MAKE(px, py, buttons & 7, 0, pwheel);
    reg_vmouse = v;
    vm_last = v;
    z_wm_wake();
}

// Pairing's random numbers and passkeys: the system's CSPRNG (zrng.h),
// seeded from the TRNG where the bitstream has one.
static uint32_t rnd(void *up)
{
    (void)up;
    return z_rng_u32();
}

static void say(void *up, int kind, const char *text);

static const host_ops_t ops = {
    .bond_load = bond_load, .bond_save = bond_save, .bond_forget = bond_forget,
    .bond_list = bond_list, .key = key_out, .pointer = ptr_out, .say = say,
    .random = rnd,
};

// -- requests (zbt.h) --

static struct {
    z_bt_rep_t h;
    char text[Z_BT_TEXT_MAX];
} rep;
static z_blob_t rep_blob;

// The one request that waits: a scan, a pairing, a connection, or
// info while the controller is still coming up. Its asker, its tag,
// what it was, and until when.
static struct {
    bool on;
    uint32_t from, tag, until;
    char cmd[12];
    int result;                         // a pairing's, once known
    bool ended;
    char last[96];
} wait_req;

// Lines for the asker before the answer (a passkey): each in its own
// buffer, four in turn, so one is not overwritten before it is read.
static struct {
    z_bt_rep_t h;
    char text[120];
} more[4];
static z_blob_t more_blob[4];
static uint8_t more_at;

static void reply_more(uint32_t to, uint32_t tag, const char *s)
{
    int i = more_at++ & 3;
    z_obj_t o;
    size_t n = strlen(s);
    if (n > sizeof more[i].text - 2) n = sizeof more[i].text - 2;
    memcpy(more[i].text, s, n);
    more[i].text[n++] = '\n';
    more[i].h.result = 0;
    more[i].h.len = (uint32_t)n;
    more[i].h.flags = Z_BT_REP_MORE;
    more_blob[i].data = (uint8_t *)&more[i];
    more_blob[i].len = (uint32_t)(sizeof more[i].h + n);
    o.type = Z_BLOB;
    o.val.ptr = &more_blob[i];
    z_msg_new_send(to, Z_BT_REPLY, tag, o);
}

// What the host layer tells: on the console always; to the person who
// asked for a pairing or a connection, as they wait.
static void say(void *up, int kind, const char *text)
{
    (void)up;
    logf_("bt: %s\n", text);
    if (!wait_req.on || (strcmp(wait_req.cmd, "pair") && strcmp(wait_req.cmd, "connect")))
        return;
    if (kind == HOST_SAY_DONE || kind == HOST_SAY_FAILED) {
        wait_req.ended = true;
        wait_req.result = kind == HOST_SAY_DONE ? 0 : -Z_EIO;
        strncpy(wait_req.last, text, sizeof wait_req.last - 1);
        return;
    }
    reply_more(wait_req.from, wait_req.tag, text);
}

static void reply(uint32_t to, uint32_t tag, int32_t result, const bt_text_t *t)
{
    z_obj_t o;
    rep.h.result = result;
    rep.h.len = t ? t->len : 0;
    rep.h.flags = 0;
    rep_blob.data = (uint8_t *)&rep;
    rep_blob.len = (uint32_t)sizeof rep.h + rep.h.len;
    o.type = Z_BLOB;
    o.val.ptr = &rep_blob;
    z_msg_new_send(to, Z_BT_REPLY, tag, o);
}

static void reply_text(uint32_t to, uint32_t tag, int32_t result, const char *s)
{
    bt_text_t t;
    bt_text_init(&t, rep.text, sizeof rep.text);
    bt_text_add(&t, "%s", s);
    reply(to, tag, result, &t);
}

static bool no_dongle_reply(uint32_t to, uint32_t tag)
{
    if (srv && hci.state != HCI_DOWN) return false;
    if (no_bt_in_usb)
        reply_text(to, tag, -Z_ENODEV,
            "the usb driver has no Bluetooth: usbx must be on the card\n"
            "(/apps/usbx; docs/bluetooth.md)\n");
    else
        reply_text(to, tag, -Z_ENODEV,
                   "no Bluetooth controller: no USB dongle, and no ESP32 with Bluetooth\n");
    return true;
}

static void answer_info(uint32_t to, uint32_t tag)
{
    bt_text_t t;
    bt_text_init(&t, rep.text, sizeof rep.text);
    bt_text_info(&t, &hci, srv ? srv->info.vid : 0, srv ? srv->info.pid : 0);
    if (srv) {
        bt_text_add(&t, "usb         events %lu, acl %lu/%lu, commands %lu, errors %lu, dropped %lu\n",
                    (unsigned long)srv->info.evts, (unsigned long)srv->info.acl_in,
                    (unsigned long)srv->info.acl_out, (unsigned long)srv->info.cmds,
                    (unsigned long)srv->info.errs, (unsigned long)srv->info.drops);
    }
    reply(to, tag, hci.state == HCI_READY ? 0 : -Z_EIO, &t);
}

static void answer_scan(uint32_t to, uint32_t tag)
{
    bt_text_t t;
    bt_text_init(&t, rep.text, sizeof rep.text);
    bt_text_scan(&t, &hci);
    reply(to, tag, 0, &t);
}

// `bt state`: everything the settings page shows, a line a thing,
// tab-separated, for a program to read (docs/bluetooth.md, "bt state").
//
//   C  state  address  version  le  sc  name  busy
//   B  address  le  kind  link  name                   a pairing
//   S  address  le  addr-type  rssi  kind  name        a device the last scan found
//
// state: none (no dongle), nousb (usb without Bluetooth), starting,
// ready, failed. link: 0 not connected, 1 connecting, 2 connected.
// busy: idle, scan, pair, connect.
static void answer_state(uint32_t to, uint32_t tag)
{
    bt_text_t t;
    char a[18];
    int k, j;
    const char *st = no_bt_in_usb ? "nousb" : !srv || hci.state == HCI_DOWN ? "none" :
                     hci.state == HCI_INIT ? "starting" : hci.state == HCI_READY ? "ready" : "failed";
    const char *busy = wait_req.on && (!strcmp(wait_req.cmd, "scan") || !strcmp(wait_req.cmd, "pairscan"))
                       ? "scan" : !host_busy(&host) ? "idle" : host.job.kind == 1 ? "pair" : "connect";
    const char *maker = hci_manufacturer(hci.info.manuf);
    if (nbonds < 0) bonds_read();
    bt_text_init(&t, rep.text, sizeof rep.text);
    bt_text_addr(a, hci.info.bdaddr);
    bt_text_add(&t, "C\t%s\t%s\t%s\t%d\t%d\t%s%s%s\t%s\n", st, a,
                hci_version_name(hci.info.lmp_ver), hci.info.le, hci.info.le_p256,
                maker ? maker : "", maker && hci.info.name[0] ? ", " : "", hci.info.name, busy);
    for (k = 0; k < nbonds; k++) {
        const host_conn_t *c = host_conn_of(&host, bonds[k].addr);
        const char *kind = bonds[k].le ? bt_text_appearance((uint16_t)bonds[k].cod)
                                       : bt_text_cod(bonds[k].cod);
        bt_text_addr(a, bonds[k].addr);
        bt_text_add(&t, "B\t%s\t%d\t%s\t%d\t%s\n", a, bonds[k].le, kind ? kind : "",
                    c && c->hid_up ? 2 : c ? 1 : 0, bonds[k].name);
    }
    for (k = 0; k < hci.scan.n && hci.state == HCI_READY; k++) {
        const hci_dev_t *d = &hci.scan.dev[k];
        const char *kind = d->le ? bt_text_appearance(d->appearance) : bt_text_cod(d->cod);
        for (j = 0; j < nbonds && memcmp(bonds[j].addr, d->addr, 6); j++) ;
        if (j < nbonds) continue;           // paired: listed above
        bt_text_addr(a, d->addr);
        bt_text_add(&t, "S\t%s\t%d\t%d\t%d\t%s\t%s\n", a, d->le, d->addr_type,
                    d->rssi, kind ? kind : "", d->name);
    }
    reply(to, tag, 0, &t);
}

static bool stopping;

static void serve(const z_msg_t *m)
{
    char line[Z_BT_LINE_MAX], *argv[4], buf[Z_BT_LINE_MAX * 2];
    uint32_t n = z_blob_len(&m->obj);
    const char *d = (const char *)z_blob_data(&m->obj);
    int argc;

    if (!d || !n) { reply_text(m->from, m->tag, -Z_EINVAL, "empty request\n"); return; }
    if (n > sizeof line - 1) n = sizeof line - 1;
    memcpy(line, d, n);
    line[n] = 0;
    argc = z_args_split(line, buf, sizeof buf, argv, NULL, 4);
    if (!argc) { reply_text(m->from, m->tag, -Z_EINVAL, "empty request\n"); return; }

    if (!strcmp(argv[0], "stop")) {
        reply_text(m->from, m->tag, 0, "bt: stopping\n");
        stopping = true;
        return;
    }
    if (!strcmp(argv[0], "state")) { answer_state(m->from, m->tag); return; }
    if (!strcmp(argv[0], "trace")) {
        bt_text_t t;
        bt_text_init(&t, rep.text, sizeof rep.text);
        if (argc >= 2 && !strcmp(argv[1], "on")) {
            fs_mkdir("/data");
            fs_mkdir("/data/bt");
            fs_write_file((char *)TRACE_MARK, (char *)"on\n", 3);
            trace_start();
            if (!trace.on) {
                reply_text(m->from, m->tag, -Z_EIO, "cannot write " TRACE_FILE "\n");
                return;
            }
            bt_text_add(&t, "tracing to " TRACE_FILE ", from every start of bt until `bt trace off`.\n"
                        "It holds the pairing keys and everything typed on a Bluetooth keyboard:\n"
                        "send it to whom you trust, and delete it when done.\n");
        } else if (argc >= 2 && !strcmp(argv[1], "off")) {
            uint32_t pk = trace.packets;
            trace_stop();
            fs_unlink((char *)TRACE_MARK);
            bt_text_add(&t, "trace off: %lu packets in " TRACE_FILE "\n", (unsigned long)pk);
        } else {
            bt_text_add(&t, "trace %s%s: %lu packets, %lu bytes%s\n",
                        trace.on ? "on" : "off", trace.full ? " (full, 8 MB)" : "",
                        (unsigned long)trace.packets, (unsigned long)trace.bytes,
                        trace.on ? "" : " (bt trace on | off)");
        }
        reply(m->from, m->tag, 0, &t);
        return;
    }
    if (!strcmp(argv[0], "cancel")) {
        // A scan ends early (its answer comes, with what it found); a
        // pairing or a connection is given up.
        hci.now = now_ms();
        if (wait_req.on && (!strcmp(wait_req.cmd, "scan") || !strcmp(wait_req.cmd, "pairscan")))
            hci_scan_stop(&hci);
        if (host_busy(&host)) host_cancel(&host);
        reply_text(m->from, m->tag, 0, "cancelling\n");
        return;
    }
    if (wait_req.on) {
        reply_text(m->from, m->tag, -Z_EBUSY, "busy: a scan or a pairing is running\n");
        return;
    }
    if (no_dongle_reply(m->from, m->tag)) return;

    if (!strcmp(argv[0], "info")) {
        if (hci.state == HCI_INIT) {        // answered once it is up
            wait_req.on = true;
            wait_req.from = m->from;
            wait_req.tag = m->tag;
            wait_req.until = now_ms() + 8000;
            strcpy(wait_req.cmd, "info");
            return;
        }
        answer_info(m->from, m->tag);
        return;
    }
    if (!strcmp(argv[0], "list")) {
        bt_text_t t;
        int k;
        if (nbonds < 0) bonds_read();
        bt_text_init(&t, rep.text, sizeof rep.text);
        if (!nbonds) bt_text_add(&t, "nothing paired (bt pair)\n");
        for (k = 0; k < nbonds; k++) {
            char a[18];
            const host_conn_t *c = host_conn_of(&host, bonds[k].addr);
            const char *kind = bonds[k].le ? bt_text_appearance((uint16_t)bonds[k].cod)
                                           : bt_text_cod(bonds[k].cod);
            bt_text_addr(a, bonds[k].addr);
            bt_text_add(&t, "%s  %-2s  %-14s  %-10s  %s\n", a, bonds[k].le ? "LE" : "BR",
                        kind ? kind : "-",
                        c && c->hid_up ? "connected" : c ? "connecting" : "",
                        bonds[k].name);
        }
        reply(m->from, m->tag, 0, &t);
        return;
    }
    if (!strcmp(argv[0], "pair") || !strcmp(argv[0], "connect") ||
        !strcmp(argv[0], "disconnect") || !strcmp(argv[0], "forget")) {
        uint8_t a[6];
        int r;
        if (hci.state != HCI_READY) {
            reply_text(m->from, m->tag, -Z_EIO, "the controller is not ready (bt info)\n");
            return;
        }
        if (argc < 2 && !strcmp(argv[0], "pair")) {
            // No address: a short scan, then the first keyboard or
            // mouse it finds (scan_pair_check()).
            hci.now = now_ms();
            if (host_busy(&host) || hci_scan_start(&hci, 5) != 0) {
                reply_text(m->from, m->tag, -Z_EBUSY, "busy\n");
                return;
            }
            wait_req.on = true;
            wait_req.ended = false;
            wait_req.from = m->from;
            wait_req.tag = m->tag;
            wait_req.until = now_ms() + 5u * 2000u + 60000u;
            strcpy(wait_req.cmd, "pairscan");
            reply_more(m->from, m->tag, "looking for a keyboard or mouse in pairing mode...");
            return;
        }
        if (argc < 2 || host_parse_addr(argv[1], a) != 0) {
            reply_text(m->from, m->tag, -Z_EINVAL, "an address, as aa:bb:cc:dd:ee:ff\n");
            return;
        }
        hci.now = now_ms();
        if (!strcmp(argv[0], "disconnect")) {
            r = host_disconnect(&host, a);
            reply_text(m->from, m->tag, r ? -Z_ENOENT : 0, r ? "not connected\n" : "disconnecting\n");
            return;
        }
        if (!strcmp(argv[0], "forget")) {
            r = host_forget(&host, a);
            reply_text(m->from, m->tag, r ? -Z_ENOENT : 0, r ? "not paired\n" : "forgotten\n");
            return;
        }
        if (!strcmp(argv[0], "pair")) {
            // From the last scan if it was there: its page scan mode
            // and clock offset make paging quicker.
            // An LE device is known as one only from a scan.
            uint8_t psrm = 1;
            uint16_t clk = 0;
            uint32_t cod = 0;
            int k, le = -1;
            for (k = 0; k < hci.scan.n; k++)
                if (!memcmp(hci.scan.dev[k].addr, a, 6)) {
                    if (hci.scan.dev[k].le) { le = k; continue; }
                    psrm = hci.scan.dev[k].psrm;
                    clk = hci.scan.dev[k].clkoff;
                    cod = hci.scan.dev[k].cod;
                    le = -2;
                }
            if (le >= 0)
                r = host_pair_le(&host, a, hci.scan.dev[le].addr_type, hci.scan.dev[le].appearance);
            else
                r = host_pair(&host, a, psrm, clk, cod);
        } else {
            r = host_connect(&host, a);
        }
        if (r) {
            reply_text(m->from, m->tag, -Z_EBUSY,
                       !strcmp(argv[0], "connect") ? "not paired, connected already, or busy\n"
                                                   : "busy\n");
            return;
        }
        wait_req.on = true;
        wait_req.ended = false;
        wait_req.from = m->from;
        wait_req.tag = m->tag;
        wait_req.until = now_ms() + 70000u;
        strcpy(wait_req.cmd, argv[0]);
        return;
    }
    if (!strcmp(argv[0], "scan")) {
        int secs = argc > 1 ? atoi(argv[1]) : 5;
        if (hci.state != HCI_READY) {
            reply_text(m->from, m->tag, -Z_EIO, "the controller is not ready (bt info)\n");
            return;
        }
        hci.now = now_ms();
        if (hci_scan_start(&hci, secs) != 0) {
            reply_text(m->from, m->tag, -Z_EBUSY, "cannot scan now\n");
            return;
        }
        wait_req.on = true;
        wait_req.from = m->from;
        wait_req.tag = m->tag;
        // two halves of SECS, then up to six names of about 6 s each
        wait_req.until = now_ms() + (uint32_t)secs * 2000u + 60000u;
        strcpy(wait_req.cmd, "scan");
        wait_req.ended = false;
        return;
    }
    reply_text(m->from, m->tag, -Z_EINVAL,
               "unknown: try bt info, scan [SECS], pair [ADDR], list, connect ADDR,\n"
               "disconnect ADDR, forget ADDR, cancel, trace [on|off], stop\n");
}

static void wait_check(void)
{
    if (!wait_req.on) return;
    if (!strcmp(wait_req.cmd, "info")) {
        if (hci.state == HCI_INIT && (int32_t)(now_ms() - wait_req.until) < 0) return;
        wait_req.on = false;
        if (!srv || hci.state == HCI_DOWN) no_dongle_reply(wait_req.from, wait_req.tag);
        else answer_info(wait_req.from, wait_req.tag);
        return;
    }
    if (!strcmp(wait_req.cmd, "pair") || !strcmp(wait_req.cmd, "connect")) {
        bt_text_t t;
        if (hci.state != HCI_READY && !wait_req.ended) {
            wait_req.on = false;
            reply_text(wait_req.from, wait_req.tag, -Z_EIO, "the dongle went away\n");
            return;
        }
        if (!wait_req.ended && (int32_t)(now_ms() - wait_req.until) < 0) return;
        wait_req.on = false;
        bt_text_init(&t, rep.text, sizeof rep.text);
        bt_text_add(&t, "%s\n", wait_req.ended ? wait_req.last : "no answer");
        reply(wait_req.from, wait_req.tag, wait_req.ended ? wait_req.result : -Z_ETIMEDOUT, &t);
        return;
    }
    if (!strcmp(wait_req.cmd, "pairscan")) {
        int k, pick = -1;
        if (hci.state != HCI_READY) {
            wait_req.on = false;
            reply_text(wait_req.from, wait_req.tag, -Z_EIO, "the dongle went away\n");
            return;
        }
        if (!hci_scan_done(&hci)) return;
        // The nearest keyboard or pointing device: by its class (BR/EDR)
        // or its appearance (LE: the HID category, 0x03C0-0x03FF).
        for (k = 0; k < hci.scan.n; k++) {
            const hci_dev_t *d = &hci.scan.dev[k];
            if (d->le ? (d->appearance >> 6) != 0x0f
                      : (((d->cod >> 8) & 0x1f) != 5 || !(d->cod & 0xc0))) continue;
            if (pick < 0 || (d->rssi != 127 && d->rssi > hci.scan.dev[pick].rssi)) pick = k;
        }
        if (pick < 0) {
            wait_req.on = false;
            reply_text(wait_req.from, wait_req.tag, -Z_ENOENT,
                       "no keyboard or mouse in pairing mode found (bt scan lists what is there)\n");
            return;
        }
        {
            const hci_dev_t *d = &hci.scan.dev[pick];
            char line[96], a[18];
            bt_text_addr(a, d->addr);
            snprintf(line, sizeof line, "found %s %s", a, d->name[0] ? d->name : "");
            reply_more(wait_req.from, wait_req.tag, line);
            hci.now = now_ms();
            if ((d->le ? host_pair_le(&host, d->addr, d->addr_type, d->appearance)
                       : host_pair(&host, d->addr, d->psrm, d->clkoff, d->cod)) != 0) {
                wait_req.on = false;
                reply_text(wait_req.from, wait_req.tag, -Z_EBUSY, "busy\n");
                return;
            }
            strcpy(wait_req.cmd, "pair");
            wait_req.ended = false;
            wait_req.until = now_ms() + 70000u;
        }
        return;
    }
    // a scan
    if (hci.state != HCI_READY) {
        wait_req.on = false;
        reply_text(wait_req.from, wait_req.tag, -Z_EIO, "the dongle went away\n");
        return;
    }
    if (hci_scan_done(&hci) || (int32_t)(now_ms() - wait_req.until) >= 0) {
        wait_req.on = false;
        answer_scan(wait_req.from, wait_req.tag);
    }
}

static int driver(void)
{
    char name[16];
    uint32_t last_look = 0, last_state = HCI_DOWN;

    if (!z_pid_register("bt", name, sizeof name)) {
        logf_("bt: cannot register\n");
        return 1;
    }
    logf_("bt: %s ready\n", name);
    memset(&hci, 0, sizeof hci);
    hci.fw = &rtl_fw;
    host_init(&host, &hci, &ops);
    if (fs_size((char *)TRACE_MARK) > 0) {
        trace_start();
        if (trace.on) logf_("bt: tracing to " TRACE_FILE " (bt trace off to stop)\n");
    }
    have_vmouse = z_soc_has_feature2(Z_FEATURE2_VMOUSE);
    bonds_read();

    while (!stopping) {
        z_msg_t m;
        uint32_t t, w, now = now_ms();

        if (!srv && now - last_look >= 1000) {
            last_look = now;
            dongle_open();
        }
        dongle_watch();
        drain();
        hci.now = now_ms();
        w = srv ? hci_step(&hci) : 0;
        if (srv) host_step(&host);
        if (hci.state != last_state) {
            if (hci.state == HCI_READY) {
                char a[18];
                bt_text_addr(a, hci.info.bdaddr);
                logf_("bt: controller up, %s, Bluetooth %s; %d paired\n", a,
                      hci_version_name(hci.info.lmp_ver), nbonds < 0 ? 0 : nbonds);
                host_reconnect_all(&host);
            } else if (hci.state == HCI_FAILED) {
                logf_("bt: the controller does not answer\n");
            }
            last_state = hci.state;
        }
        wait_check();
        trace_tick();

        t = w ? ms_to_ticks(w) : Z_TICK_HZ;
        if ((wait_req.on || host_busy(&host)) && t > Z_TICK_HZ / 10) t = Z_TICK_HZ / 10;
        if (z_msg_recv(&m, t) == Z_OK) {
            if (m.subject == Z_BT_REQ && m.obj.type == Z_BLOB) serve(&m);
            // Z_USB_EVENT: only a wake; drain() reads the rings.
        }
    }
    trace_stop();
    if (srv) cur_link->close();
    return 0;
}

// ===================================================================
// the client
// ===================================================================

static z_port_t out;
static bool out_on;

void uart_putc(char c);

static void put(const char *s, uint32_t len)
{
    char buf[256];
    uint32_t n = 0, k;
    for (k = 0; k < len; k++) {
        if (n > sizeof buf - 3) {
            if (out_on) {
                int i;
                for (i = 0; i < 32 && z_port_send(&out, buf, n) != Z_OK; i++) {
                    z_msg_t m;
                    while (z_msg_read(&m) == Z_OK)
                        if (m.subject == Z_PORT_DATA_ACK) z_port_handle_ack(&out, &m);
                    z_proc_wait(1);
                }
            } else {
                write(1, buf, n);
            }
            n = 0;
        }
        if (s[k] == '\n' && out_on) buf[n++] = '\r';
        buf[n++] = s[k];
    }
    if (!n) return;
    if (out_on) {
        int i;
        for (i = 0; i < 32 && z_port_send(&out, buf, n) != Z_OK; i++) {
            z_msg_t m;
            while (z_msg_read(&m) == Z_OK)
                if (m.subject == Z_PORT_DATA_ACK) z_port_handle_ack(&out, &m);
            z_proc_wait(1);
        }
    } else {
        write(1, buf, n);
    }
}

static void puts_(const char *s) { put(s, (uint32_t)strlen(s)); }

static int client(const char *line, const char *verb, int secs)
{
    uint32_t pid = 0, timeout, tag = 0x6274;
    z_blob_t b;
    z_obj_t o;
    z_msg_t m;
    int k;

    if (!z_pid_lookup(Z_BT_SERVICE, &pid)) {
        // Not running: start it, and give it a moment to register.
        if (!z_proc_run("bt")) {
            puts_("bt: cannot start the driver\n");
            return 2;
        }
        for (k = 0; k < 3 * 100 && !z_pid_lookup(Z_BT_SERVICE, &pid); k++)
            z_proc_wait(Z_TICK_HZ / 100 + 1);
        if (!pid) {
            puts_("bt: the driver did not start\n");
            return 2;
        }
    }
    b.data = (uint8_t *)line;
    b.len = (uint32_t)strlen(line) + 1;
    o.type = Z_BLOB;
    o.val.ptr = &b;
    if (z_msg_new_send(pid, Z_BT_REQ, tag, o) != Z_OK) {
        puts_("bt: the driver is not answering\n");
        return 2;
    }
    timeout = !strcmp(verb, "scan") ? (uint32_t)(secs * 2 + 70) :
              !strcmp(verb, "pair") || !strcmp(verb, "connect") ? 90 : 12;
    for (;;) {
        const z_bt_rep_t *r;
        uint32_t n;
        if (z_msg_recv_match(&m, Z_BT_REPLY, tag, timeout * Z_TICK_HZ) != Z_OK) {
            puts_("bt: no answer\n");
            return 2;
        }
        r = (const z_bt_rep_t *)z_blob_data(&m.obj);
        n = z_blob_len(&m.obj);
        if (!r || n < sizeof *r || r->len > n - sizeof *r) { puts_("bt: a bad answer\n"); return 2; }
        put((const char *)(r + 1), r->len);
        if (!(r->flags & Z_BT_REP_MORE)) return r->result == 0 ? 0 : 1;
    }
}

int main(void)
{
    static char line[Z_BT_LINE_MAX], buf[Z_BT_LINE_MAX * 2];
    char *argv[8];
    int argc = 0, r;
    uint32_t pid = 0;

    if (z_launch_arg_take(line, sizeof line) && line[0])
        argc = z_args_split(line, buf, sizeof buf, argv, NULL, 8);

    // No command: the driver -- unless one runs already, when this is
    // `bt info`.
    if (!argc) {
        if (!z_pid_lookup(Z_BT_SERVICE, &pid)) return driver();
        strcpy(line, "info");
        argv[0] = line;
        argc = 1;
    }

    if (z_pid_lookup("posix0", &pid) && pid &&
        z_port_connect_arg(&out, pid, z_obj_str(PX_STDOUT_TAG)) == Z_OK)
        out_on = true;

    if (!strcmp(argv[0], "help") || !strcmp(argv[0], "-h")) {
        puts_("usage: bt [info | scan [SECS] | pair [ADDR] | list | connect ADDR |\n"
              "          disconnect ADDR | forget ADDR | cancel | trace [on|off] | stop]\n"
              "  bt with nothing is the driver (start it with: run bt)\n");
        r = 0;
    } else {
        r = client(line, argv[0], argc > 1 ? atoi(argv[1]) : 5);
    }

    if (out_on) {
        z_port_drain(&out, Z_TICK_HZ * 2);
        z_port_close(&out);
    }
    return r;
}
