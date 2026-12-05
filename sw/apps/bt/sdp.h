#ifndef BT_SDP_H
#define BT_SDP_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * SDP for bt: one question, asked of a device being paired -- its HID
 * service record (Core Vol 3 Part B; the HID Profile's SDP attributes).
 * The answer that matters is the report descriptor; a few flags come
 * with it.
 *
 * Pure: requests are built into a buffer, answers parsed from one.
 */

#include <stdint.h>

#define SDP_BUF         1024        // the record, put together
#define SDP_DESC_MAX    512         // the report descriptor kept

typedef struct {
    uint16_t tid;
    uint8_t  cont[17];              // continuation state, length first
    uint16_t have;
    uint8_t  buf[SDP_BUF];
    uint8_t  done, failed;
} sdp_q_t;

typedef struct {
    uint16_t desc_len;
    uint8_t  desc[SDP_DESC_MAX];
    uint8_t  reconnect_initiate;    // HIDReconnectInitiate: the device reconnects
    uint8_t  normally_connectable;
    uint8_t  boot_device;
    uint8_t  virtual_cable;
    uint8_t  found;                 // the record was there, with a descriptor
} sdp_hid_t;

// The request for the HID record (ServiceSearchAttribute, UUID 0x1124,
// attributes 0x0200-0x020E), with the continuation state so far. Its
// length.
int sdp_request(sdp_q_t *q, uint8_t *out, int cap);

// A response PDU: its part of the record is added. 1 if the record is
// whole, 0 if another request is needed (sdp_request again), -1 if it
// failed.
int sdp_response(sdp_q_t *q, const uint8_t *p, int n);

// The record, read.
int sdp_parse_hid(const uint8_t *p, int n, sdp_hid_t *out);

#endif
