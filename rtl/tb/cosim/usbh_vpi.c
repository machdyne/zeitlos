/*
 * Zeitlos -- simulation only.
 *
 * Co-simulation bridge: runs the REAL sw/apps/usb driver against the
 * REAL rtl/usb gateware.
 *
 * Up to this point the two halves of the USB work had each been tested
 * and had never met. The RTL was exercised by a behavioural device
 * model driving its Wishbone port from Verilog tasks; the driver was
 * exercised by the compiler. Everything between them -- whether the
 * driver's idea of the register map matches the hardware's, whether
 * the enumeration sequence is one the device model will actually
 * answer, whether "poll until not pending" terminates -- was untested
 * and would have been debugged on a board.
 *
 * -- how it works --
 *
 * The driver runs in a pthread. Its register accessors (z_usbh_rd and
 * friends, see sw/apps/usb/usbh_hw.h) post a request and block. The
 * Verilog side calls $usbh_step once per bus-idle moment, which
 * releases the driver thread and blocks the SIMULATOR until the driver
 * either posts a request or says it has finished this step.
 *
 * Only one of the two ever runs at a time, so there is no race and no
 * need for the simulator to model concurrency it does not have.
 * Simulation time is frozen while the driver computes, which is
 * exactly right: the driver is code the CPU would have run between bus
 * cycles, and the CPU is not modelled here.
 *
 * The driver is compiled with -DZ_USBH_COSIM, which is the only
 * difference from the kernel build. Everything else -- the state
 * machine, the descriptor walk, the register bit layouts -- is the
 * same source the kernel links.
 */

#include <vpi_user.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

#define ST_COMPUTING 0   /* driver thread is running */
#define ST_REQUEST   1   /* driver wants a bus cycle */
#define ST_IDLE      2   /* driver finished a step, sim may advance */

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t to_driver = PTHREAD_COND_INITIALIZER;
static pthread_cond_t to_sim = PTHREAD_COND_INITIALIZER;

static int state = ST_IDLE;
static int go;                  /* sim has released the driver */

static uint32_t req_adr;
static uint32_t req_wdat;
static uint32_t req_rdat;
static int req_we;
static int req_bw;              /* byte-wide access */

static pthread_t thr;
static int started;

/* The kernel tick the driver uses for coarse timeouts. Advanced by the
 * Verilog side so that a driver state waiting on one actually
 * progresses -- without this, enumeration stalls forever in the 2 ms
 * settle after SET_ADDRESS and the failure looks like a dead device. */
volatile uint32_t z_kernel_ticks;

void z_usbh_init(void);
void z_usbh_poll(void);

/* -- mass storage requests --
 *
 * The driver thread normally runs one z_usbh_poll() per step. When the
 * harness arms a request with $usbh_msc_arm, the NEXT step runs that
 * instead: the same blocking call diskio_mux makes from FatFs, start
 * to finish, with every register access it makes serviced as a real
 * bus cycle. $usbh_msc_result then reports what it returned and how
 * the sector compared with the device model's medium. */
int z_usbh_msc_start(void);
int z_usbh_msc_read(uint32_t lba, uint8_t *dst, uint32_t count);
int z_usbh_msc_write(uint32_t lba, const uint8_t *src, uint32_t count);

#define MSC_OP_START 0
#define MSC_OP_READ  1
#define MSC_OP_WRITE 2      /* write a distinct pattern, then read back */
#define MSC_OP_STATE 3      /* rc = present | ready << 1, no bus traffic */
#define MSC_OP_DUMP  4      /* run z_usbh_dump(), lsusb, into the log */
#define MSC_OP_CAP   5      /* z_usbh_cap_start(); rc = its result */
#define MSC_OP_CAPD  6      /* z_usbh_cap_dump() into the log */
#define MSC_OP_READN  7     /* read 4 sectors in ONE call, check them all */
#define MSC_OP_WRITEN 8     /* write 4 in one call, read them back in one */

/* -- USB ethernet (usbh_ecm.c), tb_usb_ecm_cosim.v --
 *
 * ECM_INFO   rc = present | mac_ok << 1 | link << 2 | promisc << 4;
 *            bad = MAC bytes differing from 00:e0:4c:36:02:6b;
 *            first_bad = the driver's generation counter
 * ECM_RECV   one z_usbh_ecm_recv() into a 1518-byte buffer: rc = its
 *            return; bad = bytes differing from the model's pattern
 *            (seed = byte 0); first_bad = the seed
 * ECM_SEND   arg = len | seed << 16: one z_usbh_ecm_send() of a frame
 *            in the model's pattern; rc = its return
 * ECM_OPEN   arg 0: z_usbh_ecm_want() the adapter's own MAC; 1: another
 * ECM_STATS  rc = rx_drop, bad = rx_err, first_bad = tx_err
 * ECM_RECVS  as ECM_RECV into a 100-byte buffer (a frame that does not
 *            fit must be dropped, not truncated, and nothing written
 *            past the buffer) */
#define ECM_OP_INFO   9
#define ECM_OP_RECV   10
#define ECM_OP_SEND   11
#define ECM_OP_OPEN   12
#define ECM_OP_STATS  13
#define ECM_OP_RECVS  14

#include "usbh_ecm.h"

/* -- USB serial devices (usbh_cdc.c, usbh_cp210x.c), tb_usb_serial_cosim.v --
 *
 * Both directions carry ser_pat(): byte n of everything ever sent that
 * way is ser_pat(n), and each side keeps its own running count, so a
 * lost, duplicated or reordered byte anywhere shows as a mismatch from
 * that point on.
 *
 * SER_INFO   rc = present | kind << 1
 * SER_READ   arg 0: ONE z_usbh_cdc_read(); rc = its return.
 *            arg n: read until n bytes have arrived or 4000 reads in a
 *            row found nothing; rc = bytes (or -1 if any read failed),
 *            bad = bytes differing from ser_pat, first_bad = reads that
 *            returned data
 * SER_WRITE  arg = len: one z_usbh_cdc_write() of the next len bytes of
 *            ser_pat; rc = its return
 * SER_RESET  the harness's running counts back to 0 (a fresh device) */
#define SER_OP_INFO   15
#define SER_OP_READ   16
#define SER_OP_WRITE  17
#define SER_OP_RESET  18

#include "usbh_cdc.h"

/* -- a Bluetooth dongle (usbh_bt.c), tb_usb_bt_cosim.v; built with
 * -DUSBH_BT --
 *
 * Both directions carry tb_usb_device.v's bt_pat, byte for byte: byte 0
 * of a packet is its seed, the header's length field is the packet's,
 * the rest is bt_pat(seed, position).
 *
 * BT_INFO    rc = present | usable << 1; first_bad = gen; bad = drops;
 *            msc_arg 1: also reset the harness's own counts
 * BT_CMD     arg = len | seed << 16: one z_usbh_bt_cmd() of a vendor
 *            command (opcode seed | 0xfc00) of len bytes; rc its return
 * BT_ACL     arg = len | seed << 16: one z_usbh_bt_acl(); rc its return
 * BT_RX      z_usbh_bt_service(), then every packet in the ring taken:
 *            rc = events | acl << 8 taken; bad = bytes or lengths
 *            wrong; first_bad = the last seed seen. arg = most to take
 *            (0: all)
 * BT_ATTACH  arg 1: read the ring (the harness's tail); 0: no reader
 * BT_WAKE    rc = z_usbh_bt_take_wake() */
#define BT_OP_INFO    19
#define BT_OP_CMD     20
#define BT_OP_ACL     21
#define BT_OP_RX      22
#define BT_OP_ATTACH  23
#define BT_OP_WAKE    24

#ifdef USBH_BT
#include "usbh_bt.h"
static void bt_run(int op);
#endif

/* tb_usb_serial_cosim.v's ser_pat, byte for byte. */
static uint8_t ser_pat(int pos)
{
    return (uint8_t)((pos * 13 + (pos >> 8) * 7 + 0x21) & 0xff);
}

static int ser_rx_pos, ser_tx_pos;
static void ser_run(int op);

/* tb_usb_device.v's ecm_pat, byte for byte. */
static uint8_t ecm_pat(uint8_t seed, int pos)
{
    if (pos == 0) return seed;
    return (uint8_t)((seed * 29 + pos * 7 + (pos >> 8) * 3) & 0xff);
}

static int msc_arg;
static void ecm_run(int op);

void z_usbh_dump(void);
int z_usbh_cap_start(int mode);
void z_usbh_cap_dump(void);

int z_usbh_msc_present(void);
int z_usbh_msc_ready(void);

/*
 * -- interrupts, emulated --
 *
 * On hardware z_usbh_poll() runs from IRQ 9 and the ktimer, and both
 * can land in the MIDDLE of an MSC operation: FatFs runs with the
 * scheduler off, not with interrupts off. A harness that only polls
 * between operations cannot see anything that goes wrong when the two
 * interleave -- which is where the shared transaction engine can be
 * fought over.
 *
 * $usbh_irq(every, tick_every) makes every Nth bus access made during
 * an MSC operation run z_usbh_poll() before returning, exactly as an
 * ISR would preempt the driver between two accesses, and every Mth of
 * those also advance the kernel tick, as the ktimer does. Nothing
 * nests: an access made by the emulated ISR does not itself trigger
 * one. $usbh_irq(0, 0) turns it off.
 */
static int irq_every, irq_tick_every;
static unsigned irq_ctr, irq_isrs;
static int in_isr, msc_active;

static void maybe_irq(void)
{
    if (!irq_every || !msc_active || in_isr) return;
    if (++irq_ctr % (unsigned)irq_every) return;
    in_isr = 1;
    irq_isrs++;
    if (irq_tick_every && (irq_isrs % (unsigned)irq_tick_every) == 0)
        z_kernel_ticks++;
    z_usbh_poll();
    in_isr = 0;
}

static int msc_pending, msc_op, msc_lba;
static int msc_rc, msc_bad, msc_first_bad;
static uint8_t msc_written[16];

/* rtl/tb/tb_usb_device.v's medium, byte for byte. */
static uint8_t msc_pattern(int lba, int i)
{
    int g = lba * 512 + i;
    if (msc_written[lba & 15]) return (uint8_t)(i * 5 + lba + 0x5a);
    if (lba == 0) {
        if (i == 0) return 0xeb;
        if (i == 1) return 0x3c;
        if (i == 2) return 0x90;
        if (i == 3) return 0x6d;
        if (i == 510) return 0x55;
        if (i == 511) return 0xaa;
    }
    return (uint8_t)((g * 7 + (g >> 9) * 13) & 0xff);
}

static void msc_run(void)
{
    static uint8_t buf[512];
    int i;

    msc_bad = 0;
    msc_first_bad = -1;

#ifdef USBH_BT
    if (msc_op >= BT_OP_INFO) {
        bt_run(msc_op);
        return;
    }
#endif
    if (msc_op >= SER_OP_INFO) {
        ser_run(msc_op);
        return;
    }
    if (msc_op >= ECM_OP_INFO) {
        ecm_run(msc_op);
        return;
    }

    if (msc_op == MSC_OP_CAP) {
        msc_rc = z_usbh_cap_start(0);
        return;
    }
    if (msc_op == MSC_OP_CAPD) {
        z_usbh_cap_dump();
        msc_rc = 0;
        return;
    }

    if (msc_op == MSC_OP_DUMP) {
        z_usbh_dump();
        msc_rc = 0;
        return;
    }

    if (msc_op == MSC_OP_STATE) {
        msc_rc = (z_usbh_msc_present() ? 1 : 0) |
                 (z_usbh_msc_ready() ? 2 : 0);
        return;
    }

    if (msc_op == MSC_OP_START) {
        msc_rc = z_usbh_msc_start();
        return;
    }

    /* Multi-sector: one z_usbh_msc_read()/_write() of 4 sectors, which
     * the driver issues as ONE READ(10)/WRITE(10) with its data phase
     * chunked through the 512-byte landing area (usbh_msc.c,
     * msc_xfer_dst). Every byte of every sector is checked. */
    if (msc_op == MSC_OP_READN || msc_op == MSC_OP_WRITEN) {
        static uint8_t bufn[4 * 512];
        int s;
        if (msc_op == MSC_OP_WRITEN) {
            for (s = 0; s < 4; s++)
                for (i = 0; i < 512; i++)
                    bufn[s * 512 + i] = (uint8_t)(i * 5 + msc_lba + s + 0x5a);
            msc_rc = z_usbh_msc_write((uint32_t)msc_lba, bufn, 4);
            if (msc_rc != 0) return;
            for (s = 0; s < 4; s++) msc_written[(msc_lba + s) & 15] = 1;
        }
        memset(bufn, 0xa5, sizeof(bufn));
        msc_rc = z_usbh_msc_read((uint32_t)msc_lba, bufn, 4);
        if (msc_rc != 0) return;
        for (s = 0; s < 4; s++)
            for (i = 0; i < 512; i++)
                if (bufn[s * 512 + i] != msc_pattern(msc_lba + s, i)) {
                    if (msc_first_bad < 0) msc_first_bad = s * 512 + i;
                    msc_bad++;
                }
        return;
    }

    if (msc_op == MSC_OP_WRITE) {
        for (i = 0; i < 512; i++)
            buf[i] = (uint8_t)(i * 5 + msc_lba + 0x5a);
        msc_rc = z_usbh_msc_write((uint32_t)msc_lba, buf, 1);
        if (msc_rc != 0) return;
        msc_written[msc_lba & 15] = 1;
    }

    /* Poison first: a driver that returns success without filling
     * the buffer must not pass by leaving the previous sector there. */
    memset(buf, 0xa5, sizeof(buf));
    msc_rc = z_usbh_msc_read((uint32_t)msc_lba, buf, 1);
    if (msc_rc != 0) return;
    for (i = 0; i < 512; i++) {
        if (buf[i] != msc_pattern(msc_lba, i)) {
            if (msc_first_bad < 0) msc_first_bad = i;
            msc_bad++;
        }
    }
}

static void ecm_run(int op)
{
    static const uint8_t want_mac[6] = { 0x00, 0xe0, 0x4c, 0x36, 0x02, 0x6b };
    static const uint8_t other_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
    static uint8_t buf[1600];
    z_usbnet_info_t in;
    int i, len;

    switch (op) {
    case ECM_OP_INFO:
        z_usbh_ecm_info(&in);
        msc_rc = in.present | in.mac_ok << 1 | in.link << 2 | in.promisc << 4;
        for (i = 0; i < 6; i++) if (in.mac[i] != want_mac[i]) msc_bad++;
        msc_first_bad = (int)in.gen;
        break;
    case ECM_OP_RECV:
    case ECM_OP_RECVS:
        memset(buf, 0xa5, sizeof(buf));
        len = op == ECM_OP_RECVS ? 100 : 1518;
        msc_rc = z_usbh_ecm_recv(buf, len);
        msc_first_bad = buf[0];
        for (i = 1; i < msc_rc; i++)
            if (buf[i] != ecm_pat(buf[0], i)) msc_bad++;
        /* Nothing past the caller's buffer. A dropped frame may leave
         * bytes inside it; the return value says there is no frame. */
        for (i = len; i < (int)sizeof(buf); i++)
            if (buf[i] != 0xa5) msc_bad++;
        break;
    case ECM_OP_SEND:
        len = msc_arg & 0xffff;
        for (i = 0; i < len; i++) buf[i] = ecm_pat((uint8_t)(msc_arg >> 16), i);
        msc_rc = z_usbh_ecm_send(buf, len);
        break;
    case ECM_OP_OPEN:
        z_usbh_ecm_want(msc_arg ? other_mac : want_mac);
        msc_rc = 0;
        break;
    case ECM_OP_STATS:
        z_usbh_ecm_info(&in);
        msc_rc = (int)in.rx_drop;
        msc_bad = (int)in.rx_err;
        msc_first_bad = (int)in.tx_err;
        break;
    }
}

static void ser_run(int op)
{
    static uint8_t buf[64];
    int i, n, got, idle, fail;

    switch (op) {
    case SER_OP_INFO:
        msc_rc = z_usbh_cdc_present() | z_usbh_cdc_kind() << 1;
        break;
    case SER_OP_READ:
        if (msc_arg == 0) {
            msc_rc = z_usbh_cdc_read(buf, sizeof(buf));
            for (i = 0; i < msc_rc; i++)
                if (buf[i] != ser_pat(ser_rx_pos++)) msc_bad++;
            break;
        }
        got = 0; idle = 0; fail = 0;
        msc_first_bad = 0;
        while (got < msc_arg && idle < 4000) {
            n = z_usbh_cdc_read(buf, sizeof(buf));
            if (n < 0) { fail = 1; break; }
            if (n == 0) { idle++; continue; }
            idle = 0;
            msc_first_bad++;
            for (i = 0; i < n; i++)
                if (buf[i] != ser_pat(ser_rx_pos++)) msc_bad++;
            got += n;
        }
        msc_rc = fail ? -1 : got;
        break;
    case SER_OP_WRITE:
        {
            static uint8_t out[4096];
            n = msc_arg > (int)sizeof(out) ? (int)sizeof(out) : msc_arg;
            for (i = 0; i < n; i++) out[i] = ser_pat(ser_tx_pos + i);
            msc_rc = z_usbh_cdc_write(out, n);
            if (msc_rc > 0) ser_tx_pos += msc_rc;
        }
        break;
    case SER_OP_RESET:
        ser_rx_pos = 0;
        ser_tx_pos = 0;
        msc_rc = 0;
        break;
    }
}

#ifdef USBH_BT
static uint8_t bt_pat(uint8_t seed, int pos)
{
    return (uint8_t)((seed * 31 + pos * 11 + (pos >> 8) * 5) & 0xff);
}

static volatile uint32_t bt_etail, bt_atail;

static void bt_check(int type, const uint8_t *p, int n)
{
    int i, seed = p[0];
    msc_first_bad = seed;
    if (type == Z_USBBT_EVT) {
        if (n < 2 || p[1] != n - 2) msc_bad++;
        for (i = 2; i < n; i++) if (p[i] != bt_pat((uint8_t)seed, i)) msc_bad++;
    } else {
        if (n < 4 || p[1] != 0x20 || (p[2] | p[3] << 8) != n - 4) msc_bad++;
        for (i = 4; i < n; i++) if (p[i] != bt_pat((uint8_t)seed, i)) msc_bad++;
    }
}

static void bt_run(int op)
{
    static uint8_t buf[1100];
    z_usbbt_srv_t *sv = z_usbh_bt_srv();
    int i, len, seed, evts = 0, acls = 0, most;

    switch (op) {
    case BT_OP_INFO:
        msc_rc = sv->info.present | sv->info.usable << 1;
        msc_first_bad = (int)sv->info.gen;
        msc_bad = (int)sv->info.drops;
        break;
    case BT_OP_CMD:
        len = msc_arg & 0xffff;
        seed = (msc_arg >> 16) & 0xff;
        buf[0] = (uint8_t)seed;
        buf[1] = 0xfc;
        buf[2] = (uint8_t)(len - 3);
        for (i = 3; i < len; i++) buf[i] = bt_pat((uint8_t)seed, i);
        msc_rc = z_usbh_bt_cmd(buf, len);
        break;
    case BT_OP_ACL:
        len = msc_arg & 0xffff;
        seed = (msc_arg >> 16) & 0xff;
        buf[0] = (uint8_t)seed;
        buf[1] = 0x20;
        buf[2] = (uint8_t)(len - 4);
        buf[3] = (uint8_t)((len - 4) >> 8);
        for (i = 4; i < len; i++) buf[i] = bt_pat((uint8_t)seed, i);
        msc_rc = z_usbh_bt_acl(buf, len);
        break;
    case BT_OP_RX:
        /* What bt does on a wake: every event, then every ACL packet,
         * and usb_service() making room as they go. */
        most = msc_arg ? msc_arg : 1000;
        z_usbh_bt_service();
        while (evts + acls < most &&
               (sv->evt_head != bt_etail || sv->acl_head != bt_atail)) {
            if (sv->evt_head != bt_etail) {
                uint32_t k = bt_etail % Z_USBBT_EVT_SLOTS;
                bt_check(Z_USBBT_EVT, sv->evt[k], sv->evt_len[k]);
                bt_etail++;
                evts++;
            } else {
                uint32_t k = bt_atail % Z_USBBT_ACL_SLOTS;
                bt_check(Z_USBBT_ACL, sv->acl[k], sv->acl_len[k]);
                bt_atail++;
                acls++;
            }
            z_usbh_bt_service();
        }
        msc_rc = evts | acls << 8;
        break;
    case BT_OP_ATTACH:
        if (msc_arg) z_usbh_bt_attach(&bt_etail, &bt_atail);
        else z_usbh_bt_attach(NULL, NULL);
        msc_rc = 0;
        break;
    case BT_OP_WAKE:
        msc_rc = z_usbh_bt_take_wake();
        break;
    }
}
#endif

/* -- the driver side of the handshake -- */

static void bus_xfer(void)
{
    pthread_mutex_lock(&mtx);
    state = ST_REQUEST;
    pthread_cond_signal(&to_sim);
    while (state == ST_REQUEST)
        pthread_cond_wait(&to_driver, &mtx);
    pthread_mutex_unlock(&mtx);
}

/* Each accessor takes its result BEFORE maybe_irq(): the emulated ISR
 * makes bus cycles of its own, which reuse req_rdat. */
uint32_t z_usbh_rd(uint32_t a)
{
    uint32_t v;
    req_adr = a; req_we = 0; req_bw = 0;
    bus_xfer();
    v = req_rdat;
    maybe_irq();
    return v;
}

void z_usbh_wr(uint32_t a, uint32_t v)
{
    req_adr = a; req_we = 1; req_bw = 0; req_wdat = v;
    bus_xfer();
    maybe_irq();
}

uint8_t z_usbh_rb(uint32_t a)
{
    uint8_t v;
    req_adr = a; req_we = 0; req_bw = 1;
    bus_xfer();
    v = (uint8_t)req_rdat;
    maybe_irq();
    return v;
}

void z_usbh_wb(uint32_t a, uint8_t v)
{
    req_adr = a; req_we = 1; req_bw = 1; req_wdat = v;
    bus_xfer();
    maybe_irq();
}

/* Stub for sw/common/zsoc.h's feature check. The bitstream under test
 * has the block by construction, so this is not where a missing
 * feature would be caught. */
int z_soc_has_feature2(uint32_t bit)
{
    (void)bit;
    return 1;
}

static void *driver_main(void *arg)
{
    (void)arg;

    pthread_mutex_lock(&mtx);
    while (!go) pthread_cond_wait(&to_driver, &mtx);
    pthread_mutex_unlock(&mtx);

    z_usbh_init();

    for (;;) {
        pthread_mutex_lock(&mtx);
        state = ST_IDLE;
        go = 0;
        pthread_cond_signal(&to_sim);
        while (!go) pthread_cond_wait(&to_driver, &mtx);
        state = ST_COMPUTING;
        pthread_mutex_unlock(&mtx);

        if (msc_pending) {
            msc_active = 1;
            msc_run();
            msc_active = 0;
            msc_pending = 0;
        } else {
            z_usbh_poll();
        }
    }

    return NULL;
}

/* -- the simulator side -- */

static void put_int(vpiHandle arg, int v)
{
    s_vpi_value val;
    val.format = vpiIntVal;
    val.value.integer = v;
    vpi_put_value(arg, &val, NULL, vpiNoDelay);
}

static int get_int(vpiHandle arg)
{
    s_vpi_value val;
    val.format = vpiIntVal;
    vpi_get_value(arg, &val);
    return val.value.integer;
}

/*
 * $usbh_step(valid, we, adr, wdat, bw)
 *
 * Releases the driver and blocks until it either wants a bus cycle
 * (valid=1, the request in the other arguments) or has finished this
 * step (valid=0). The simulator must not advance time between the two.
 */
static PLI_INT32 usbh_step_calltf(PLI_BYTE8 *ud)
{
    vpiHandle sys, argv, a[5];
    int i;
    (void)ud;

    sys = vpi_handle(vpiSysTfCall, NULL);
    argv = vpi_iterate(vpiArgument, sys);
    for (i = 0; i < 5; i++) a[i] = vpi_scan(argv);

    if (!started) {
        started = 1;
        pthread_create(&thr, NULL, driver_main, NULL);
    }

    pthread_mutex_lock(&mtx);
    go = 1;
    state = ST_COMPUTING;
    pthread_cond_signal(&to_driver);
    while (state == ST_COMPUTING)
        pthread_cond_wait(&to_sim, &mtx);

    if (state == ST_REQUEST) {
        put_int(a[0], 1);
        put_int(a[1], req_we);
        put_int(a[2], (int)req_adr);
        put_int(a[3], (int)req_wdat);
        put_int(a[4], req_bw);
    } else {
        put_int(a[0], 0);
        put_int(a[1], 0);
        put_int(a[2], 0);
        put_int(a[3], 0);
        put_int(a[4], 0);
    }
    pthread_mutex_unlock(&mtx);

    return 0;
}

/*
 * $usbh_done(rdat, valid, we, adr, wdat, bw)
 *
 * Completes the bus cycle and reports the NEXT request in the same
 * call. Reporting it separately would mean the Verilog side had to
 * advance time to ask, and a driver routine that does several accesses
 * in a row -- which every one of them does -- would get a clock edge
 * inserted in the middle of what the CPU would have executed with no
 * bus activity at all.
 */
static PLI_INT32 usbh_done_calltf(PLI_BYTE8 *ud)
{
    vpiHandle sys, argv, a[6];
    int i;
    (void)ud;

    sys = vpi_handle(vpiSysTfCall, NULL);
    argv = vpi_iterate(vpiArgument, sys);
    for (i = 0; i < 6; i++) a[i] = vpi_scan(argv);

    pthread_mutex_lock(&mtx);
    req_rdat = (uint32_t)get_int(a[0]);
    state = ST_COMPUTING;
    pthread_cond_signal(&to_driver);
    while (state == ST_COMPUTING)
        pthread_cond_wait(&to_sim, &mtx);

    if (state == ST_REQUEST) {
        put_int(a[1], 1);
        put_int(a[2], req_we);
        put_int(a[3], (int)req_adr);
        put_int(a[4], (int)req_wdat);
        put_int(a[5], req_bw);
    } else {
        put_int(a[1], 0);
        put_int(a[2], 0);
        put_int(a[3], 0);
        put_int(a[4], 0);
        put_int(a[5], 0);
    }
    pthread_mutex_unlock(&mtx);

    return 0;
}

/* $usbh_tick -- advance the driver's notion of kernel time. */
static PLI_INT32 usbh_tick_calltf(PLI_BYTE8 *ud)
{
    (void)ud;
    z_kernel_ticks++;
    return 0;
}

/* $usbh_msc_arm(op, lba) -- the next driver step runs this request. */
static PLI_INT32 usbh_msc_arm_calltf(PLI_BYTE8 *ud)
{
    vpiHandle sys, argv;
    (void)ud;

    sys = vpi_handle(vpiSysTfCall, NULL);
    argv = vpi_iterate(vpiArgument, sys);
    msc_op = get_int(vpi_scan(argv));
    msc_lba = get_int(vpi_scan(argv));
    msc_arg = msc_lba;
    vpi_free_object(argv);
    msc_pending = 1;
    return 0;
}

/* $usbh_msc_result(rc, bad, first_bad) -- what the last request did.
 * rc is the driver's return code; bad counts sector bytes that differ
 * from the model's medium, first_bad is the offset of the first. */
static PLI_INT32 usbh_msc_result_calltf(PLI_BYTE8 *ud)
{
    vpiHandle sys, argv;
    (void)ud;

    sys = vpi_handle(vpiSysTfCall, NULL);
    argv = vpi_iterate(vpiArgument, sys);
    put_int(vpi_scan(argv), msc_rc);
    put_int(vpi_scan(argv), msc_bad);
    put_int(vpi_scan(argv), msc_first_bad);
    vpi_free_object(argv);
    return 0;
}

/* $usbh_irq(every, tick_every) -- emulate interrupts during MSC
 * operations; see maybe_irq(). (0, 0) disables. */
static PLI_INT32 usbh_irq_calltf(PLI_BYTE8 *ud)
{
    vpiHandle sys, argv;
    (void)ud;

    sys = vpi_handle(vpiSysTfCall, NULL);
    argv = vpi_iterate(vpiArgument, sys);
    irq_every = get_int(vpi_scan(argv));
    irq_tick_every = get_int(vpi_scan(argv));
    vpi_free_object(argv);
    irq_ctr = 0;
    return 0;
}

static PLI_INT32 compiletf_any(PLI_BYTE8 *ud) { (void)ud; return 0; }

void usbh_register(void)
{
    s_vpi_systf_data t;

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_step";
    t.calltf = usbh_step_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_done";
    t.calltf = usbh_done_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_tick";
    t.calltf = usbh_tick_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_irq";
    t.calltf = usbh_irq_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_msc_arm";
    t.calltf = usbh_msc_arm_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);

    memset(&t, 0, sizeof(t));
    t.type = vpiSysTask;
    t.tfname = "$usbh_msc_result";
    t.calltf = usbh_msc_result_calltf;
    t.compiletf = compiletf_any;
    vpi_register_systf(&t);
}

void (*vlog_startup_routines[])(void) = { usbh_register, 0 };
