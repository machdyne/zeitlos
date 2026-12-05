#ifndef ZBT_H
#define ZBT_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * `bt`, the Bluetooth driver (sw/apps/bt, docs/bluetooth.md): what a
 * client asks it, and what comes back. The client is `bt` itself, run
 * with a command (`bt info`, `bt scan`): it finds the running driver by
 * name, starting it if it is not running, and prints the answer.
 *
 * -- A request --
 *
 *   subject  Z_BT_REQ
 *   tag      the client's; the reply carries the same
 *   obj      a Z_BLOB in the client's memory: the command line, with
 *            its NUL ("info", "scan 5")
 *
 * -- A reply --
 *
 *   subject  Z_BT_REPLY
 *   tag      the request's
 *   obj      a Z_BLOB in bt's memory: a z_bt_rep_t, then that many
 *            bytes of text to print. Borrowed: the client copies or
 *            prints it before it sends anything else.
 *
 * A request that takes time (a scan, a pairing: seconds) is answered
 * when it is done; bt serves others meanwhile, and refuses a second.
 * Before the answer, it may send lines to show at once -- a passkey to
 * type -- as replies with Z_BT_REP_MORE set: the client prints them and
 * waits on.
 */

#include <stdint.h>
#include "zsubjects.h"

#define Z_BT_REQ		(Z_SUBJ_BT + 0)
#define Z_BT_REPLY		(Z_SUBJ_BT + 1)

// -- an ESP32 as the controller: bt <-> netx (docs/bluetooth.md, "The
// ESP32 as a controller") --
//
// netx, on a board whose network is the ESP32 link, offers the ESP32's
// Bluetooth controller to bt with the same rings and the same info as
// usbx offers a USB dongle (zusbbt.h): bt runs the one as the other.
// The requests are these subjects to net0, each answered with
// Z_BT_LINK_REPLY (same tag) carrying netx's z_usbbt_srv_t as a blob:
//
//   Z_BT_LINK_INFO   no data           the reply's info says what there is
//   Z_BT_LINK_OPEN   blob: bt's ring   result 0: attached; the reply's
//                                      blob is netx's ring, to read
//   Z_BT_LINK_CLOSE  -                 detached (reply: result 0)
//   Z_BT_LINK_KICK   -                 bt's tx ring has packets (no reply)
//   Z_BT_LINK_EVENT  netx -> bt        a ring of bt's has packets, or the
//                                      controller came or went: look
#define Z_BT_LINK_INFO		(Z_SUBJ_BT + 2)
#define Z_BT_LINK_OPEN		(Z_SUBJ_BT + 3)
#define Z_BT_LINK_CLOSE		(Z_SUBJ_BT + 4)
#define Z_BT_LINK_KICK		(Z_SUBJ_BT + 5)
#define Z_BT_LINK_REPLY		(Z_SUBJ_BT + 6)
#define Z_BT_LINK_EVENT		(Z_SUBJ_BT + 7)
Z_SUBJECTS_IN(Z_SUBJ_BT, Z_BT_LINK_EVENT);

// The name the driver registers under, as z_pid_register() completes it.
#define Z_BT_SERVICE	"bt0"

// The longest command line, and the most text a reply carries.
#define Z_BT_LINE_MAX	128
#define Z_BT_TEXT_MAX	4096

typedef struct {
	int32_t		result;		// 0, or -Z_E* (zfsproto.h)
	uint32_t	len;		// bytes of text after this
	uint32_t	flags;		// Z_BT_REP_*
} z_bt_rep_t;

#define Z_BT_REP_MORE	1	// not the answer yet: more follows

#endif
