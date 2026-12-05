#ifndef BT_L2CAP_H
#define BT_L2CAP_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * L2CAP for bt: connection-oriented channels in basic mode on BR/EDR
 * ACL links, which is all SDP and HID use (Core Vol 3 Part A). Channels
 * opened by this side (SDP, HID control and interrupt to a device being
 * paired) and by the other (a paired keyboard reconnecting).
 *
 * Pure: it is handed whole L2CAP PDUs (the host layer puts ACL pieces
 * together) and sends through a callback.
 */

#include <stdint.h>

#define L2_PSM_SDP      0x0001
#define L2_PSM_HID_CTRL 0x0011
#define L2_PSM_HID_INTR 0x0013

#define L2_CID_SIG      0x0001
#define L2_MTU          672         // what this side takes (the default)
#define L2_MAX_CH       8
#define L2_TIMEOUT_MS   10000       // a request unanswered this long fails

// Results of a connection (Core Vol 3 Part A, 4.3), and ours for a
// channel that went for another reason.
#define L2_OK           0
#define L2_NO_PSM       2
#define L2_SECURITY     3
#define L2_NO_RESOURCES 4
#define L2_TIMEOUT      0x100
#define L2_LINK_GONE    0x101
#define L2_REFUSED_CONF 0x102

enum { L2_FREE, L2_WAIT_CONN, L2_CONFIG, L2_OPEN, L2_WAIT_DISC };

typedef struct {
    uint8_t  state;
    uint8_t  incoming;
    uint16_t handle;
    uint16_t lcid, rcid, psm;
    uint8_t  our_conf_ok;       // our Configuration Request was accepted
    uint8_t  their_conf_ok;     // we accepted theirs
    uint8_t  conf_sent;
    uint8_t  pend_id;           // the identifier of our request awaiting answer
    uint16_t rmtu;
    uint32_t since;
} l2_ch_t;

typedef struct {
    // a PDU to a connection (host.c, then hci_acl_send()); 0 or -1
    int  (*send)(void *up, uint16_t handle, const uint8_t *pdu, int n);
    // a connection request from the other side: L2_OK to accept, or the
    // result to refuse with
    int  (*accept)(void *up, uint16_t handle, uint16_t psm);
    void (*opened)(void *up, int ch);
    void (*closed)(void *up, int ch, int why);
    void (*data)(void *up, int ch, const uint8_t *p, int n);
    void *up;
    uint32_t now;

    l2_ch_t ch[L2_MAX_CH];
    uint8_t next_id;
    uint16_t next_cid;
    uint32_t rejects, bad;
} l2_t;

void l2_init(l2_t *l);

// Opens a channel to `psm` on a connection: its index, or -1.
int  l2_connect(l2_t *l, uint16_t handle, uint16_t psm);

// Data on an open channel (one SDU, at most the other side's MTU).
int  l2_send(l2_t *l, int ch, const uint8_t *p, int n);

// Closes a channel (a Disconnection Request; closed() follows).
void l2_close(l2_t *l, int ch);

// A whole PDU from a connection.
void l2_rx(l2_t *l, uint16_t handle, const uint8_t *pdu, int n);

// The connection is gone: every channel on it closes.
void l2_link_gone(l2_t *l, uint16_t handle);

// Timeouts.
void l2_step(l2_t *l);

#endif
