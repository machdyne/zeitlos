#ifndef ZUSBBT_H
#define ZUSBBT_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A Bluetooth USB dongle, for `bt`. The USB side is in the `usb`
 * process (sw/apps/usb/usbh_bt.c); the Bluetooth host -- HCI and
 * everything above it -- is `bt` (sw/apps/bt). docs/bluetooth.md.
 *
 * A dongle is a "Bluetooth Programming Interface" device, class
 * 0xE0/0x01/0x01 (Bluetooth Core Specification, Vol 4 Part B, USB
 * transport). Its one interface carries the four kinds of HCI packet
 * this needs:
 *
 *   HCI commands    host -> dongle   control endpoint, class request
 *   HCI events      dongle -> host   interrupt IN
 *   ACL data        both ways        bulk IN and bulk OUT
 *
 * (Voice, SCO, uses isochronous endpoints on a second interface. The
 * USB host does not do isochronous transfers, and nothing here needs
 * voice.)
 *
 * -- One owner --
 *
 * `bt` is the only client: whoever opened the dongle last has it.
 *
 * -- Packets move through rings, as ethernet frames do --
 *
 * BT_OPEN (zusbproto.h) carries bt's ring as its data blob, and its
 * reply IS `usb`'s rings, which stay valid while `usb` runs: the
 * arrangement zusbnet.h describes, the same rules. Each side writes
 * only its own memory; indices only grow; a slot is index % slots.
 *
 *   z_usbbt_srv_t, in `usb`:  events from the dongle, and ACL data, in
 *                             a ring each; and how far `usb` has got
 *                             with bt's
 *   z_usbbt_cli_t, in `bt`:   commands and ACL to the dongle, in one
 *                             ring; and how far bt has got with usb's
 *
 * Events and ACL come in on different endpoints, as separate streams
 * with no order between them on the wire, so they have a ring each:
 * each is put together in its own ring's next slot, in place. bt takes
 * events before ACL. (The controller sends a connection's Connection
 * Complete before its first data, but the two can still reach bt in the
 * other order; bt keeps ACL for a handle it does not know for a moment
 * before dropping it.)
 *
 * Wakes, only when a ring goes from empty to not:
 *
 *   a packet came into a ring of usb's that bt had emptied
 *       -> Z_USB_EVENT (Z_USBEV_BT) to bt
 *   bt queued a packet and `usb` had sent every earlier one
 *       -> Z_USB_KICK to `usb`
 *
 * A full ring loses nothing: `usb` stops taking from that endpoint, and
 * the dongle holds its packets (it NAKs) until there is room.
 *
 * -- Whole packets --
 *
 * Each slot holds one whole HCI packet, without the UART transport's
 * indicator byte: an event put together from the 16-byte interrupt
 * packets it arrives in, an ACL packet from 64-byte bulk packets, both
 * by the length in the HCI header. bt sees neither split. A packet
 * longer than its slot is dropped and counted.
 *
 * -- Flow control is bt's --
 *
 * `usb` sends what bt queues, in order, without reading it: HCI's
 * command credits (Num_HCI_Command_Packets) and the controller's ACL
 * buffer count are bt's to respect.
 */

#include <stdint.h>
#include <stdbool.h>

// Packet types: HCI's UART indicators (Core Vol 4 Part A, 2).
#define Z_USBBT_CMD		1
#define Z_USBBT_ACL		2
#define Z_USBBT_EVT		4

// An event is at most 2 + 255 bytes; a command 3 + 255.
#define Z_USBBT_EVT_PKT		260
#define Z_USBBT_EVT_SLOTS	4
// An ACL packet: its 4-byte header and up to 1024 bytes of data -- more
// than any controller sends whole (an EDR baseband packet carries 1021
// at most). HID reports are tens of bytes.
#define Z_USBBT_ACL_MAX		1024
#define Z_USBBT_ACL_PKT		(4 + Z_USBBT_ACL_MAX)
#define Z_USBBT_ACL_SLOTS	2
// bt's sending ring: commands and ACL, in the order bt sends them.
#define Z_USBBT_TX_PKT		Z_USBBT_ACL_PKT
#define Z_USBBT_TX_SLOTS	2

typedef struct {
	uint8_t present;	// a dongle is bound
	uint8_t usable;		// ...on a controller that can run it (HOLD, v3)
	uint8_t iface;		// its interface
	uint8_t pad;
	uint16_t vid, pid;	// its USB ids
	uint32_t gen;		// bumped by every bind and unbind
	uint32_t evts, acl_in;	// packets from the dongle, since `usb` started
	uint32_t cmds, acl_out;	// packets to it
	uint32_t errs;		// transfers that failed
	uint32_t drops;		// packets lost: too long, or malformed
	uint32_t held;		// times the ring was full and the dongle waited
} z_usbbt_info_t;

// In `usb`, written by `usb` only. Starts with a z_usbrep_t's two
// words (zusbproto.h), because it is BT_OPEN's reply.
typedef struct {
	int32_t result;
	uint32_t len;
	volatile uint32_t evt_head;		// events put in evt[]
	volatile uint32_t acl_head;		// ACL packets put in acl[]
	volatile uint32_t tx_tail;		// packets taken from bt's tx[]
	z_usbbt_info_t info;			// kept current by `usb`
	uint16_t evt_len[Z_USBBT_EVT_SLOTS];
	uint16_t acl_len[Z_USBBT_ACL_SLOTS];
	uint8_t evt[Z_USBBT_EVT_SLOTS][Z_USBBT_EVT_PKT];
	uint8_t acl[Z_USBBT_ACL_SLOTS][Z_USBBT_ACL_PKT];
} z_usbbt_srv_t;

// In `bt`, written by `bt` only.
typedef struct {
	volatile uint32_t evt_tail;		// events taken from evt[]
	volatile uint32_t acl_tail;		// ACL packets taken from acl[]
	volatile uint32_t tx_head;		// packets put in tx[]
	uint8_t tx_type[Z_USBBT_TX_SLOTS];	// Z_USBBT_CMD or Z_USBBT_ACL
	uint16_t tx_len[Z_USBBT_TX_SLOTS];
	uint8_t tx[Z_USBBT_TX_SLOTS][Z_USBBT_TX_PKT];
} z_usbbt_cli_t;

#ifndef ZUSBBT_STRUCTS_ONLY

// sw/common/zusbc.c.

// Fills *info. False with no `usb` (no controller, or not started).
bool z_usbbt_info(z_usbbt_info_t *info);

// Takes the dongle, with bt's ring, which must stay where it is.
// Returns `usb`'s ring, or NULL.
const volatile z_usbbt_srv_t *z_usbbt_open(z_usbbt_cli_t *cli);

// Gives it back: `usb` stops reading bt's ring.
void z_usbbt_close(void);

// Tell `usb` a packet waits in a send ring it had emptied.
void z_usbbt_kick(void);

// Is the `usb` the last open was made with still running? False after
// it exits or restarts: its ring is gone, and the dongle must be opened
// again.
bool z_usbbt_alive(void);

#endif

#endif
