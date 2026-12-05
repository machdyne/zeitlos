#ifndef Z_USBH_BT_H
#define Z_USBH_BT_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * USB host: a Bluetooth dongle (class 0xE0/0x01/0x01), the transport
 * half. HCI and everything above it is `bt` (sw/apps/bt); this moves
 * HCI packets between the dongle and the ring bt reads, and nothing
 * more. sw/common/zusbbt.h has the arrangement, docs/bluetooth.md the
 * why.
 */

#include <stdint.h>
#define ZUSBBT_STRUCTS_ONLY
#include "../../common/zusbbt.h"

// The configuration of device `dev`, mid-enumeration: its Bluetooth
// interface, or -1 if it has none (or a dongle is already bound: one
// at a time).
int z_usbh_bt_probe(int dev, const uint8_t *cfg, int n);

// Device `dev` has reached E_BIND and z_usbh_bt_probe() took it: two
// auto-poll slots (events, ACL in) with HOLD, and a scratch area for
// them. 1 if bound; 0 if not, which leaves the device without a driver
// (no slots free, or a controller older than version 3).
int z_usbh_bt_bind(int dev);

// From the device's E_RUNNING step, inside a poll: packets from the
// slots, reassembled, into the ring.
void z_usbh_bt_step(int dev);

// The device went away (or was never bound).
void z_usbh_bt_forget(int dev);

// Outside a poll, as often as the process wakes: a slot that found its
// ring full is read now if bt has made room.
void z_usbh_bt_service(void);

// Bound and usable.
int z_usbh_bt_ready(void);

// One HCI command, the whole packet (opcode, length, parameters), as a
// control transfer. 0, or -1 if it failed or nothing is bound. Engine
// held, process context: as z_usbh_ecm_send().
int z_usbh_bt_cmd(const uint8_t *pkt, int len);

// One ACL packet (header and data) on bulk OUT. 0 or -1.
int z_usbh_bt_acl(const uint8_t *pkt, int len);

// The ring packets from the dongle go into (zusbbt.h). Its info is
// kept current here.
z_usbbt_srv_t *z_usbh_bt_srv(void);

// The reader: its two tails, NULL for none. With none, packets from
// the dongle are read and dropped, so that it never stalls on a full
// ring nobody will empty.
void z_usbh_bt_attach(const volatile uint32_t *evt_tail,
                      const volatile uint32_t *acl_tail);

// 1, once, after a packet went into a ring that had been empty: tell
// the reader.
int z_usbh_bt_take_wake(void);

// 1 while a ring is full: its slot is held and raises nothing more,
// so the process looks again on time.
int z_usbh_bt_waiting(void);

// lsusb's line.
void z_usbh_bt_dump(const char *pre);

#endif
