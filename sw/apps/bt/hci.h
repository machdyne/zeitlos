#ifndef BT_HCI_H
#define BT_HCI_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * The HCI layer of `bt` (docs/bluetooth.md): commands to the
 * controller one at a time, with its command credits respected; the
 * events that answer them; bringing a controller up and finding what it
 * is (`bt info`); and finding the devices around it (`bt scan`).
 *
 * Written from the Bluetooth Core Specification, Vol 4 Part E (the
 * Host Controller Interface). No other host's code was read.
 *
 * Pure: no registers, no messages, no clock of its own. The caller
 * gives it a way to send a packet and the time, and hands it every
 * event; so the host tests (tests/test_hci.c) run it as it is, against
 * a controller model.
 */

#include <stdint.h>

// A packet to the controller: Z_USBBT_CMD or Z_USBBT_ACL (zusbbt.h).
// 0 if it was queued; -1 if there is no room now (try again later).
typedef int (*hci_send_fn)(void *ctx, uint8_t type, const uint8_t *p, int len);

// -- opcodes (OGF << 10 | OCF), Core Vol 4 Part E, 7 --
#define HCI_OP(ogf, ocf)            ((uint16_t)(((ogf) << 10) | (ocf)))
#define HCI_INQUIRY                 HCI_OP(0x01, 0x0001)
#define HCI_INQUIRY_CANCEL          HCI_OP(0x01, 0x0002)
#define HCI_REMOTE_NAME_REQ         HCI_OP(0x01, 0x0019)
#define HCI_REMOTE_NAME_CANCEL      HCI_OP(0x01, 0x001a)
#define HCI_SET_EVENT_MASK          HCI_OP(0x03, 0x0001)
#define HCI_RESET                   HCI_OP(0x03, 0x0003)
#define HCI_READ_LOCAL_NAME         HCI_OP(0x03, 0x0014)
#define HCI_WRITE_INQUIRY_MODE      HCI_OP(0x03, 0x0045)
#define HCI_READ_LOCAL_VERSION      HCI_OP(0x04, 0x0001)
#define HCI_READ_LOCAL_COMMANDS     HCI_OP(0x04, 0x0002)
#define HCI_READ_LOCAL_FEATURES     HCI_OP(0x04, 0x0003)
#define HCI_READ_BUFFER_SIZE        HCI_OP(0x04, 0x0005)
#define HCI_READ_BD_ADDR            HCI_OP(0x04, 0x0009)
#define HCI_LE_SET_EVENT_MASK       HCI_OP(0x08, 0x0001)
#define HCI_LE_READ_BUFFER_SIZE     HCI_OP(0x08, 0x0002)
#define HCI_LE_SET_SCAN_PARAMS      HCI_OP(0x08, 0x000b)
#define HCI_LE_SET_SCAN_ENABLE      HCI_OP(0x08, 0x000c)
// connections and pairing (Phase 2)
#define HCI_CREATE_CONN             HCI_OP(0x01, 0x0005)
#define HCI_DISCONNECT              HCI_OP(0x01, 0x0006)
#define HCI_CREATE_CONN_CANCEL      HCI_OP(0x01, 0x0008)
#define HCI_ACCEPT_CONN             HCI_OP(0x01, 0x0009)
#define HCI_REJECT_CONN             HCI_OP(0x01, 0x000a)
#define HCI_LINK_KEY_REPLY          HCI_OP(0x01, 0x000b)
#define HCI_LINK_KEY_NEG_REPLY      HCI_OP(0x01, 0x000c)
#define HCI_PIN_CODE_REPLY          HCI_OP(0x01, 0x000d)
#define HCI_PIN_CODE_NEG_REPLY      HCI_OP(0x01, 0x000e)
#define HCI_AUTH_REQUESTED          HCI_OP(0x01, 0x0011)
#define HCI_SET_CONN_ENCRYPTION     HCI_OP(0x01, 0x0013)
#define HCI_IO_CAP_REPLY            HCI_OP(0x01, 0x002b)
#define HCI_USER_CONFIRM_REPLY      HCI_OP(0x01, 0x002c)
#define HCI_USER_CONFIRM_NEG_REPLY  HCI_OP(0x01, 0x002d)
#define HCI_USER_PASSKEY_NEG_REPLY  HCI_OP(0x01, 0x002f)
#define HCI_IO_CAP_NEG_REPLY        HCI_OP(0x01, 0x0034)
#define HCI_WRITE_LINK_POLICY_DEF   HCI_OP(0x02, 0x000f)
#define HCI_WRITE_LOCAL_NAME        HCI_OP(0x03, 0x0013)
#define HCI_WRITE_PAGE_TIMEOUT      HCI_OP(0x03, 0x0018)
#define HCI_WRITE_SCAN_ENABLE       HCI_OP(0x03, 0x001a)
#define HCI_WRITE_CLASS_OF_DEVICE   HCI_OP(0x03, 0x0024)
#define HCI_WRITE_SSP_MODE          HCI_OP(0x03, 0x0056)
// LE connections, pairing and the P-256 commands (Phase 3)
#define HCI_LE_CREATE_CONN          HCI_OP(0x08, 0x000d)
#define HCI_LE_CREATE_CONN_CANCEL   HCI_OP(0x08, 0x000e)
#define HCI_LE_CONN_UPDATE          HCI_OP(0x08, 0x0013)
#define HCI_LE_START_ENCRYPTION     HCI_OP(0x08, 0x0019)
#define HCI_LE_CONN_PARAM_REPLY     HCI_OP(0x08, 0x0020)
#define HCI_LE_CONN_PARAM_NEG_REPLY HCI_OP(0x08, 0x0021)
#define HCI_LE_READ_P256_KEY        HCI_OP(0x08, 0x0025)
#define HCI_LE_GENERATE_DHKEY       HCI_OP(0x08, 0x0026)

// -- events, Core Vol 4 Part E, 7.7 --
#define HCI_EV_INQUIRY_COMPLETE     0x01
#define HCI_EV_INQUIRY_RESULT       0x02
#define HCI_EV_REMOTE_NAME          0x07
#define HCI_EV_CMD_COMPLETE         0x0e
#define HCI_EV_CMD_STATUS           0x0f
#define HCI_EV_HW_ERROR             0x10
#define HCI_EV_INQUIRY_RESULT_RSSI  0x22
#define HCI_EV_EXT_INQUIRY_RESULT   0x2f
#define HCI_EV_LE_META              0x3e
#define HCI_LE_ADV_REPORT           0x02
// LE Meta subevents (Vol 4 Part E, 7.7.65)
#define HCI_LE_CONN_COMPLETE        0x01
#define HCI_LE_CONN_UPDATE_COMPLETE 0x03
#define HCI_LE_CONN_PARAM_REQUEST   0x06
#define HCI_LE_P256_KEY_COMPLETE    0x08
#define HCI_LE_DHKEY_COMPLETE       0x09
#define HCI_EV_CONN_COMPLETE        0x03
#define HCI_EV_CONN_REQUEST         0x04
#define HCI_EV_DISCONN_COMPLETE     0x05
#define HCI_EV_AUTH_COMPLETE        0x06
#define HCI_EV_ENCRYPT_CHANGE       0x08
#define HCI_EV_NUM_COMPLETED        0x13
#define HCI_EV_PIN_CODE_REQUEST     0x16
#define HCI_EV_LINK_KEY_REQUEST     0x17
#define HCI_EV_LINK_KEY_NOTIFY      0x18
#define HCI_EV_IO_CAP_REQUEST       0x31
#define HCI_EV_IO_CAP_RESPONSE      0x32
#define HCI_EV_USER_CONFIRM_REQUEST 0x33
#define HCI_EV_USER_PASSKEY_REQUEST 0x34
#define HCI_EV_SSP_COMPLETE         0x36
#define HCI_EV_USER_PASSKEY_NOTIFY  0x3b

// What this host says it is: a desktop computer (Assigned Numbers,
// class of device: major 1, minor 1), and its name.
#define HCI_OUR_COD                 0x000104
#define HCI_OUR_NAME                "Zeitlos"

// ACL from the host: the packet boundary flag of a first piece and of
// a continuation (Core Vol 4 Part E, 5.4.2). A first piece is sent as
// "automatically flushable", which every controller takes.
#define HCI_PB_START                0x2     // BR/EDR: first, automatically flushable
#define HCI_PB_START_LE             0x0     // LE-U: first, not flushable (Vol 4 Part E 5.4.2)
#define HCI_PB_CONT                 0x1
// The largest ACL piece this sends, whatever the controller takes.
#define HCI_ACL_OUT_MAX             256
#define HCI_ACLQ                    8
#define HCI_CMDQ                    8
#define HCI_MAX_HANDLES             4

struct hci_info_s;

// Vendor firmware (hci_info_t.fw).
#define HCI_FW_NONE     0       // none needed
#define HCI_FW_LOADED   1
#define HCI_FW_FAILED   2       // the download went wrong: the controller is as its ROM is

// A controller that wants firmware before it is a full controller (a
// Realtek in ROM mode): after Read Local Version, check() is asked; if
// it says so, the ROM's version is read (rom_op), begin() given it and
// says how many download commands there are (or < 0: none; the error
// goes to info.fw), frag() makes each one's parameters, and after the
// last the controller is Reset and brought up again. Once per start.
typedef struct {
    uint16_t rom_op, dl_op;
    int  (*check)(void *up, const struct hci_info_s *in);
    int  (*begin)(void *up, uint8_t rom);
    int  (*frag)(void *up, int k, uint8_t *out);
    void (*done)(void *up, int ok);
} hci_fw_t;

// The controller's state, as far as bt has brought it.
#define HCI_DOWN        0       // nothing to talk to
#define HCI_INIT        1       // being brought up
#define HCI_READY       2
#define HCI_FAILED      3       // did not answer, or refused Reset

// How long a command may go unanswered before it is given up on.
#define HCI_CMD_TIMEOUT_MS  2000

typedef struct hci_info_s {
    uint8_t  hci_ver, lmp_ver;
    uint16_t hci_rev, lmp_sub, manuf;
    uint8_t  bdaddr[6];
    uint16_t acl_len, acl_num;
    uint8_t  sco_len;
    uint16_t sco_num;
    uint8_t  features[8];
    uint8_t  commands[64];
    uint8_t  le;                // answered LE_Read_Buffer_Size
    uint16_t le_acl_len;
    uint8_t  le_acl_num;
    uint8_t  inq_mode;          // what Write_Inquiry_Mode was accepted: 0, 1, 2
    uint8_t  event_mask_full;   // the full event mask was accepted
    uint8_t  ssp;               // Secure Simple Pairing turned on
    uint8_t  page_scan;         // connectable
    uint8_t  le_evmask_full;    // LE meta events incl. P-256 and parameter requests
    uint8_t  le_p256;           // LE Read Local P-256 Public Key, LE Generate DHKey
    int8_t   fw;                // vendor firmware: HCI_FW_* or, failed to start, the loader's error
    uint8_t  fw_rom;            // ...the ROM version it was loaded for
    char     name[64];          // its local name, as much as fits
    uint8_t  got;               // bit per HCI_GOT_* answered
} hci_info_t;

#define HCI_GOT_VERSION   0x01
#define HCI_GOT_BDADDR    0x02
#define HCI_GOT_BUFSIZE   0x04
#define HCI_GOT_FEATURES  0x08
#define HCI_GOT_COMMANDS  0x10
#define HCI_GOT_NAME      0x20

// A device found by a scan.
#define HCI_SCAN_MAX    24
#define HCI_NAME_MAX    32

typedef struct {
    uint8_t  addr[6];
    uint8_t  le;                // found by an LE scan (else BR/EDR inquiry)
    uint8_t  addr_type;         // LE: 0 public, 1 random
    int8_t   rssi;              // dBm; 127 if not reported
    uint8_t  psrm;              // BR/EDR: page scan repetition mode
    uint16_t clkoff;            // BR/EDR: clock offset, bit 15 valid
    uint32_t cod;               // BR/EDR: class of device
    uint16_t appearance;        // LE: GAP appearance, 0 none
    uint8_t  flags;             // LE: the advertising flags, 0 none
    uint8_t  name_src;          // 0 none, 1 shortened, 2 complete, 3 asked
    char     name[HCI_NAME_MAX];
} hci_dev_t;

// What a scan is doing.
#define SCAN_IDLE       0
#define SCAN_INQ_MODE   1       // Write_Inquiry_Mode, best first
#define SCAN_INQ        2       // Inquiry running
#define SCAN_LE_PARAMS  3
#define SCAN_LE_ON      4
#define SCAN_LE_RUN     5
#define SCAN_LE_OFF     6
#define SCAN_NAMES      7       // Remote_Name_Request, one at a time
#define SCAN_DONE       8

typedef struct {
    uint8_t  state;
    uint8_t  secs;              // how long each half runs, seconds
    uint8_t  try_mode;          // the inquiry mode being tried
    uint8_t  name_at;           // the device a name is being asked of
    uint8_t  inq_status;        // Inquiry's Command Status (0 ok)
    uint8_t  le_ok;             // the LE scan ran
    uint32_t until;             // ms: when the current phase ends
    uint32_t started;           // ms
    uint16_t n;
    uint16_t lost;              // devices past HCI_SCAN_MAX
    uint32_t inq_results, adv_reports;
    uint8_t  stopping;          // hci_scan_stop(): end each phase at once
    hci_dev_t dev[HCI_SCAN_MAX];
} hci_scan_t;

// The host layer above (host.c): what is not this file's own goes
// there -- connection and pairing events, the answers to its commands,
// ACL data.
typedef void (*hci_ev_fn)(void *up, uint8_t code, const uint8_t *p, int n);
typedef void (*hci_done_fn)(void *up, uint16_t op, uint8_t st, const uint8_t *r, int n);
typedef void (*hci_acl_fn)(void *up, uint16_t handle, uint8_t pb, const uint8_t *p, int n);

typedef struct {
    hci_send_fn send;
    void *ctx;
    uint32_t now;               // ms, set by the caller before each call

    void *up;
    hci_ev_fn on_event;
    hci_done_fn on_done;
    hci_acl_fn on_acl;

    const hci_fw_t *fw;         // vendor firmware, NULL none
    void *fw_up;
    uint8_t  fw_tried;
    uint16_t fw_k, fw_n;

    uint8_t  state;             // HCI_*
    uint8_t  credits;           // Num_HCI_Command_Packets
    uint16_t wait_op;           // the command awaiting its answer, 0 none
    uint32_t wait_since;
    uint8_t  init_step;
    uint8_t  hw_error;          // the last Hardware Error event's code
    uint32_t events, timeouts, unknown;

    // commands waiting to go, in order; one is sent at a time
    uint8_t  cq[HCI_CMDQ][3 + 255];
    uint16_t cq_len[HCI_CMDQ];
    uint8_t  cq_head, cq_n;
    uint32_t cq_lost;

    // ACL waiting for the controller's buffers
    uint8_t  aq[HCI_ACLQ][4 + HCI_ACL_OUT_MAX];
    uint16_t aq_len[HCI_ACLQ];
    uint8_t  aq_head, aq_n;
    uint32_t aq_lost;
    uint16_t acl_free;          // controller buffers not in use
    uint16_t le_free;           // ...its LE buffers (shared: 0, acl_free used)
    uint16_t acl_handle[HCI_MAX_HANDLES];   // 0xffff unused
    uint16_t acl_out[HCI_MAX_HANDLES];      // ...and how many each holds
    uint8_t  acl_le[HCI_MAX_HANDLES];       // ...an LE connection's

    // The background LE scan (host.c's, for paired LE devices coming
    // back): wanted, on in the controller, a command of it outstanding.
    uint8_t  bg_want, bg_on, bg_busy;

    hci_info_t info;
    hci_scan_t scan;
} hci_t;

// Starts bringing a controller up: Reset, then the reads that say what
// it is. h->send and h->ctx must be set.
void hci_start(hci_t *h);

// Forget the controller (unplugged).
void hci_down(hci_t *h);

// A command of the host layer's: queued, sent in turn, its answer to
// on_done. 0, or -1 if the queue is full.
int hci_cmd(hci_t *h, uint16_t op, const uint8_t *params, int n);

// An L2CAP PDU on a connection: cut into pieces the controller takes,
// sent as its buffers free. 0, or -1 if there is no room.
int hci_acl_send(hci_t *h, uint16_t handle, const uint8_t *pdu, int len);

// An ACL packet from the controller, header included.
void hci_acl_in(hci_t *h, const uint8_t *p, int len);

// A connection is gone: its buffers in the controller are free again.
void hci_acl_forget(hci_t *h, uint16_t handle);

// A new connection, and whether it is LE: its ACL counts against the
// controller's LE buffers, in pieces no larger than they are.
void hci_acl_link(hci_t *h, uint16_t handle, int le);

// The background LE scan: passive, duplicates filtered, its reports to
// on_event as LE Meta events. Paused while a scan runs.
void hci_bg_scan(hci_t *h, int on);

// Ends a running scan early (what it found is kept): SCAN_DONE soon.
void hci_scan_stop(hci_t *h);

// An event from the controller: the whole packet, header included.
void hci_event(hci_t *h, const uint8_t *p, int len);

// Time passing, and a command that could not be sent before: call on
// every wake. Returns how many ms until it wants to be called again
// (0: no particular time).
uint32_t hci_step(hci_t *h);

// Starts a scan: an inquiry of `secs` seconds (BR/EDR), an LE scan as
// long, then the names of what answered without one. 0, or -1 if the
// controller is not ready or a scan is running.
int hci_scan_start(hci_t *h, int secs);

// A scan has finished (SCAN_DONE): its results are in h->scan until
// the next one starts.
int hci_scan_done(const hci_t *h);

// The company that made the controller, by its Bluetooth company
// identifier, for the few that make dongles; NULL for others.
const char *hci_manufacturer(uint16_t id);

// "4.0" for an HCI/LMP version number, "?" past what is known.
const char *hci_version_name(uint8_t v);

#endif
