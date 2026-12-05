/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * USB host stack -- public interface.
 *
 * See docs/usb_host.md. The short version of where the line falls:
 * hardware owns the wire and the cursor, software owns the protocol.
 *
 * -- nothing here blocks --
 *
 * Enumeration spans hundreds of milliseconds: 100 ms attach debounce,
 * 10 ms reset, 10 ms recovery, then several control transfers any of
 * which may NAK. It absolutely must not be busy-waited and must not
 * run inside an ISR.
 *
 * So z_usbh_poll() is a state machine that does AT MOST ONE THING and
 * returns. Since Phase 3 (docs/userspace_drivers.md) the stack is the
 * `usb` process (sw/apps/usb/usb.c), and it calls z_usbh_poll() when
 * IRQ 9 wakes it -- a transaction completed, a port changed -- and on
 * a timeout from z_usbh_wait_ticks(), so that a state waiting on time
 * still advances. No loops, no waits, no sleeping: the same process
 * serves storage, ethernet and serial requests between polls.
 */

#ifndef Z_USBH_H
#define Z_USBH_H

#include <stdint.h>

// The `usb` process prints through its own printf (usb.c, and its
// Makefile says why). Every file of the stack includes this header
// after <stdio.h>, so the calls are renamed here.
#ifdef Z_USBH_OWN_PRINTF
int usb_printf(const char *fmt, ...);
int usb_puts(const char *s);
int usb_putchar(int c);
#define printf  usb_printf
#define puts    usb_puts
#define putchar usb_putchar
#endif

// -- USBH_DEBUG --
//
// Bring-up and debugging tools, off in normal builds for flash space
// (`make USBH_DEBUG=1` in sw/apps/usb to build them in): usbcap / usbcapok /
// usbcapd, usbtune, usbnak, usbidle, usbbuf, lsusb's
// detail (attempt history, descriptor dump, poll and mouse diagnostics,
// wire counters, line states) and the storage driver's verbose messages.
// Co-simulation always has them: its benches use the dump and capture
// paths. docs/usb_host.md, "Debug build".
#if defined(Z_USBH_COSIM) && !defined(USBH_DEBUG)
#define USBH_DEBUG 1
#endif

#define Z_USBH_MAX_PORTS    2

// Devices at once, root ports and hubs included. USB addresses are
// 1..7 from a bitmap and one more device can sit on address 0 while it
// enumerates. See docs/usb_host.md, "Topology model".
#define Z_USBH_MAX_DEVS     8

// Device classes this stack recognises. Anything else enumerates and
// is left alone -- an unrecognised device is not an error, it is a
// device with no driver.
#define Z_USBH_CLASS_NONE   0
#define Z_USBH_CLASS_HID    1
#define Z_USBH_CLASS_MSC    2
#define Z_USBH_CLASS_HUB    3
#define Z_USBH_CLASS_CDC    4
#define Z_USBH_CLASS_ECM    5   // USB ethernet, usbh_ecm.c
#define Z_USBH_CLASS_DIG    6   // a touch screen or a pen tablet, usbh_dig.c
#define Z_USBH_CLASS_BT     7   // a Bluetooth dongle, usbh_bt.c

// Set up the controller: enable ports, start the frame timer, unmask
// interrupts. Safe to call when Z_FEATURE2_USB_HOST is clear -- it
// checks and does nothing.
void z_usbh_init(void);

// One step: on IRQ 9, and when z_usbh_wait_ticks() says.
void z_usbh_poll(void);
// Ticks until the next z_usbh_poll() is due with no interrupt to
// prompt it: 1 while anything is enumerating or a keyboard's LEDs are
// mid-request, 16 while a hub runs, 0 (no timed poll) otherwise.
uint32_t z_usbh_wait_ticks(void);
// The ~732 Hz tick the stack times itself by (usbh.c).
uint32_t usbh_ticks(void);
// A controller was found by z_usbh_init().
int z_usbh_present(void);
// The controller's interrupt sources on or off (usb.c, IRQ 9).
void z_usbh_irq_enable(int on);

// True once at least one device has finished enumerating.
//
// NOT needed by sw/bios/bios.c: the BIOS is reachable only over the
// serial console and never wants a USB keyboard, so software
// enumeration replacing usb_hid_host's microcode costs it nothing.
int z_usbh_ready(void);

// What is plugged in and where each port got stuck, printed to the
// console. The shell's `lsusb`.
void z_usbh_dump(void);

// Release both ports and report the raw line state: what the BOARD
// does when the controller is provably not driving. The shell's
// `usbidle`.
void z_usbh_probe_idle(void);

// Packet buffer round-trip check plus a dump of the SETUP packet we
// would transmit. The shell's `usbbuf`.
void z_usbh_buftest(void);

// Put every port back to square one so enumeration runs again. The
// driver stops after four failed attempts, so without this there is no
// traffic for the probe to trigger on.
void z_usbh_rescan(void);

// -- the transaction engine has one owner at a time --
//
// There is ONE engine and two kinds of user: the enumeration state
// machine, which runs from the ISR, and the mass storage driver, which
// runs in process context and blocks. The ISR can preempt the MSC
// driver between any two register accesses, so without an owner it
// could launch a control transaction between bulk transactions --
// taking the bulk result as its own -- or even between the two
// register writes that start one, sending the bulk transfer to the
// wrong device.
//
// z_usbh_bus_reserve() stops the enumeration side STARTING any new
// control transfer and waits until none is on the bus; the caller then
// owns the engine until z_usbh_bus_release(). A control transfer
// already under way is allowed to finish, because stopping one halfway
// leaves its device mid-request. Enumeration simply pauses while the
// bus is held; nothing it does is time-critical at that point.
//
// In the `usb` process there is no ISR: enumeration and storage are
// one thread, and this steps a control transfer already under way to
// its end itself (usbh.c). The owner rule still holds, and
// co-simulation still preempts storage with an emulated ISR.
//
// Returns 0 if a control transfer did not finish within the bound, in
// which case the bus is NOT held.
int z_usbh_bus_reserve(void);
void z_usbh_bus_release(void);

// -- wire capture of a failing transaction (rtl/probe.v) --
//
// z_usbh_cap_start() makes the driver arm the built-in logic probe
// before every transaction on root port 0 and freeze it on the first
// that ends in a timeout, CRC error or babble, so the capture begins
// with the failing transaction. While it runs, the hardware's NAK
// retries are off -- each attempt is one transaction, and one capture
// -- because a retried transaction outlasts the 170 us window.
// z_usbh_cap_dump() prints it for tools/usbcap.py. Needs a bitstream
// built with `PROBE; returns 0 without one. The shell's `usbcap` and
// `usbcapd`.
// Hardware NAK retries for control transfers to a hub and to every
// device behind one, 0-15; 0 (the default) retries every NAK from
// software a tick later. The shell's `usbnak N`.
void z_usbh_set_ls_hub_nak(int n);

// mode 0: freeze on the first failing transaction; 1: on the first
// successful IN with data from a low-speed device behind a hub.
int z_usbh_cap_start(int mode);

// Keyboard LEDs, for every attached keyboard: bit 0 Num Lock, bit 1 Caps
// Lock, bit 2 Scroll Lock -- the HID LED output report. Sent with
// SET_REPORT from the enumeration state machine; safe from any context.
// A keyboard that has just bound shows a rolling Num-Caps-Scroll cycle
// first, then this. sw/os/hid.c owns the state.
void z_usbh_kbd_leds(uint8_t leds);

// Low-speed timings (bring-up; usbh_hw.h, Z_USBH_TUNE). show prints
// them; set takes microseconds for the first three and full-speed bit
// times for the last. The shell's `usbtune`.
void z_usbh_tune_show(void);
int z_usbh_tune_set(int tmo_us, int turn_us, int gap_us, int pre_bits);
void z_usbh_cap_dump(void);

// -- a class driver's device came or went --
//
// Bound, unbound, removed: the drivers call this from inside a poll,
// and usb.c tells whoever uses that kind of device (`fs`, `net`,
// `serial`) so it can look. It only records the change; nothing is sent
// from inside the step. Co-simulation has nobody to tell.
#define Z_USBH_NOTE_MSC     1
#define Z_USBH_NOTE_NET     2
#define Z_USBH_NOTE_CDC     4
#define Z_USBH_NOTE_BT      8
#ifdef Z_USBH_COSIM
#define usbh_notify(what)   ((void)0)
#else
void usbh_notify(int what);
#endif

// Diagnostics for sh.c: how many devices are attached and what they
// are. Returns the count; fills typ[] with Z_USBH_TYP_* values.
int z_usbh_status(uint8_t *typ, int max);

#endif
