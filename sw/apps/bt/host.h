#ifndef BT_HOST_H
#define BT_HOST_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bt's host layer (docs/bluetooth.md, "Phase 2"): connections, pairing
 * and bonds, the L2CAP channels on them, and the HID host that turns a
 * keyboard's and a mouse's reports into keys and pointer movement.
 * Classic (BR/EDR) devices here; LE (Phase 3: SMP, ATT, the HID over
 * GATT profile) in le.c, on the same connections, bonds and jobs.
 *
 * Pure, like hci.c: storage, the keys, the pointer and what the user is
 * told go through callbacks (host_ops_t), so the host tests run all of
 * it against a controller and a device model.
 */

#include <stdint.h>
#include "hci.h"
#include "l2cap.h"
#include "rdesc.h"
#include "sdp.h"

// -- a bond: what is kept of a paired device --

#define BT_BOND_MAGIC   0x3254425au         // "ZBT2"
#define BT_BONDS_MAX    8
#define BT_BOND_REPS    8                   // LE: the HID reports kept

// An LE device's HID report: its value's handle, its notification
// switch (CCCD, 0: none), its report ID and type (1 input, 2 output,
// 3 feature), from its Report Reference.
typedef struct {
    uint16_t val, ccc;
    uint8_t  id, type;
} bt_rep_t;

typedef struct {
    uint32_t magic;
    uint8_t  addr[6];               // LE: its identity address
    uint8_t  le;                    // an LE device
    uint8_t  addr_type;             // LE: 0 public, 1 random
    uint8_t  key[16];               // BR/EDR: the link key; LE: the LTK
    uint8_t  key_type;              // BR/EDR: the link key's type; LE: the key's size
    uint8_t  flags;                 // BT_BOND_*
    uint16_t ediv;                  // LE legacy pairing: the LTK's EDIV and Rand
    uint8_t  rand[8];
    uint8_t  irk[16];               // LE: its identity resolving key (BT_BOND_IRK)
    uint32_t cod;                   // BR/EDR: class of device; LE: appearance
    char     name[32];
    uint16_t desc_len;              // 0: use the boot protocol
    uint8_t  desc[SDP_DESC_MAX];
    uint8_t  nrep;                  // LE: its reports
    bt_rep_t rep[BT_BOND_REPS];
} bt_bond_t;

#define BT_BOND_RECONNECTS  0x01    // HIDReconnectInitiate: it pages us
#define BT_BOND_BOOT        0x02    // a boot device
#define BT_BOND_SC          0x04    // LE: paired with Secure Connections
#define BT_BOND_IRK         0x08    // LE: irk[] is its own
#define BT_BOND_MITM        0x10    // the key is authenticated (passkey)

// -- what host.c needs from the program around it --

// What the user is told about a pairing or a connection.
#define HOST_SAY_INFO       0       // progress
#define HOST_SAY_PASSKEY    1       // type this on the keyboard
#define HOST_SAY_DONE       2       // a pairing finished, well
#define HOST_SAY_FAILED     3       // ...or not

typedef struct {
    void *up;
    // bonds, by address; 0 found/done, -1 not
    int  (*bond_load)(void *up, const uint8_t addr[6], bt_bond_t *b);
    int  (*bond_save)(void *up, const bt_bond_t *b);
    int  (*bond_forget)(void *up, const uint8_t addr[6]);
    // the addresses of every bond, at most `max`; how many
    int  (*bond_list)(void *up, uint8_t (*addrs)[6], int max);
    // a key event, as hid_inject() takes it (zkbd.h's packing)
    void (*key)(void *up, uint32_t ev);
    // pointer movement, buttons held, wheel notches
    void (*pointer)(void *up, int dx, int dy, uint8_t buttons, int wheel);
    void (*say)(void *up, int kind, const char *text);
    uint32_t (*random)(void *up);
} host_ops_t;

// -- connections --

#define HOST_MAX_CONN   3
#define HOST_RX_MAX     1024            // an L2CAP PDU, put together

enum {
    C_FREE, C_PAGING, C_UP,             // the link
};

// LE: what an LE connection is doing besides HID (le.c).
#define LE_MAX_CHARS    24

typedef struct {
    // SMP (Vol 3 Part H)
    uint8_t  smp;                       // S_* (le.c)
    uint8_t  sc, passkey_entry;         // Secure Connections; Passkey Entry (else Just Works)
    uint8_t  preq[7], pres[7];
    uint8_t  tk[16];                    // legacy: TK; SC: the passkey as ra/rb
    uint32_t passkey;
    uint8_t  round;                     // SC Passkey Entry: 0..19
    uint8_t  na[16], nb[16], cb[16];    // our random, theirs, their confirm
    uint8_t  pk[64];                    // their public key (SC)
    uint8_t  dhkey[32];
    uint8_t  mackey[16];
    uint8_t  keysize;
    uint8_t  expect;                    // key distribution still to come (le.c, K_*)
    uint8_t  ltk_pending;               // encryption started with a new key
    uint32_t until;                     // the SMP timeout (30 s)
    // ATT and the GATT client (Vol 3 Part F, Part G)
    uint16_t mtu;
    uint8_t  att_wait;                  // the request awaiting its answer, 0 none
    uint8_t  g;                         // G_* (le.c)
    uint16_t at, end;                   // where the current step is in the handles
    uint16_t svc[2][2];                 // HID services: first and last handle
    uint8_t  nsvc, svc_at;
    struct { uint16_t decl, val, uuid; uint8_t props; } ch[LE_MAX_CHARS];
    uint8_t  nch, ch_at;
    uint16_t map_val;                   // the Report Map's value
    uint16_t refh[BT_BOND_REPS];        // each report's Report Reference, 0 none
    uint8_t  rep_at;
    uint32_t att_since;
} le_conn_t;

typedef struct {
    uint8_t  state;
    uint8_t  addr[6];
    uint8_t  le, addr_type;             // an LE connection; the address's type
    uint8_t  ident[6];                  // LE: the bond's identity address (else addr)
    uint16_t handle;
    uint32_t cod;
    uint8_t  incoming;
    uint8_t  authed, encrypted;
    uint8_t  bonded;                    // a bond for it was found
    uint8_t  auth_asked;
    // L2CAP reassembly
    uint16_t rx_have, rx_need;
    uint8_t  rx[HOST_RX_MAX];
    // HID
    int8_t   ctrl, intr;                // L2CAP channels, -1 none
    uint8_t  hid_up;                    // both open and the reports known
    uint8_t  boot;                      // the boot protocol
    rd_t     rd;
    uint8_t  mods, nkeys, keys[RD_MAX_KEYS];
    uint8_t  buttons, cons;
    uint32_t reports;
    char     name[32];
    // LE: the reports, as in the bond
    uint8_t  nrep;
    bt_rep_t rep[BT_BOND_REPS];
    le_conn_t lc;
} host_conn_t;

// What a job is doing: pairing a device, or connecting to a paired one.
enum {
    J_NONE, J_CONNECT, J_AUTH, J_ENCRYPT, J_SDP, J_CTRL, J_INTR, J_DONE
};

typedef struct {
    uint8_t  kind;                      // 0 none, 1 pair, 2 connect (LE too: `le`)
    uint8_t  le, addr_type;
    uint8_t  step;                      // J_*
    uint8_t  addr[6];
    uint8_t  psrm;
    uint16_t clkoff;
    uint32_t cod;
    uint32_t until;
    int8_t   conn;                      // its connection, -1 until up
    int8_t   sdp;                       // its SDP channel
    uint8_t  have_key;
    uint8_t  pin[16];
    uint8_t  pin_len;
    bt_bond_t bond;                     // being made
    sdp_q_t  q;
} host_job_t;

typedef struct {
    hci_t *hci;
    host_ops_t ops;
    l2_t l2;
    host_conn_t conn[HOST_MAX_CONN];
    host_job_t job;
    uint8_t locks;                      // Num, Caps, Scroll (Z_KBD_LOCK_*)
    // bonded devices still to try at start (host_reconnect_all)
    uint8_t retry[BT_BONDS_MAX][6];
    uint8_t nretry;
    uint32_t keys_sent, ptr_sent;
    // LE
    uint8_t  le_pk[64];                 // our P-256 public key, from the controller
    uint8_t  le_pk_state;               // 0 none, 1 asked, 2 have, 3 refused
    uint8_t  le_bonds;                  // LE bonds not connected: scan for them
    uint32_t le_look;                   // when they were last counted
} host_t;

// h->hci must be set up (and ready, for anything to happen). Hooks
// itself into it.
void host_init(host_t *b, hci_t *h, const host_ops_t *ops);

// The controller came up: try each bonded device once, in turn, in
// case it waits to be connected rather than connecting itself.
void host_reconnect_all(host_t *b);

// Pair with a device found by a scan. 0 if it started; -1 if a pairing
// or a connection is under way.
int host_pair(host_t *b, const uint8_t addr[6], uint8_t psrm, uint16_t clkoff,
              uint32_t cod);

// Pair with an LE device found by a scan: its address type (0 public,
// 1 random) and appearance.
int host_pair_le(host_t *b, const uint8_t addr[6], uint8_t addr_type, uint16_t appearance);

// Cancels a pairing or a connection under way. 0 if there was one.
int host_cancel(host_t *b);

// Connect to a paired device. 0 if it started.
int host_connect(host_t *b, const uint8_t addr[6]);

// Disconnect. 0 if it was connected.
int host_disconnect(host_t *b, const uint8_t addr[6]);

// Forget a paired device: unplugged (the HID "virtual cable") and
// disconnected if connected, its bond deleted. 0 if there was one.
int host_forget(host_t *b, const uint8_t addr[6]);

// Timeouts; call on every wake with b->hci->now current.
void host_step(host_t *b);

// The controller went away: everything is forgotten but the bonds.
void host_down(host_t *b);

// Busy with a job.
int host_busy(const host_t *b);

// The connection to `addr`, or NULL.
const host_conn_t *host_conn_of(const host_t *b, const uint8_t addr[6]);

// "aa:bb:cc:dd:ee:ff" -> addr (little-endian, as HCI has it). 0 or -1.
int host_parse_addr(const char *s, uint8_t addr[6]);

#endif
