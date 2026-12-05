# Bluetooth

Bluetooth keyboards and mice -- Classic (BR/EDR) and LE -- through a USB
Bluetooth dongle, or through the ESP32 that is already the network on
the ULX3S and on a [Kabellos](kabellos.md) PMOD. The board it matters
most on is **Konfekt**, whose one USB host port then gives a keyboard
and a mouse with no hub; it works the same on every board with
`USB_HOST`.

A paired keyboard types and a paired mouse or touchpad points, clicks
and scrolls, as wired ones do; Caps Lock's light follows Caps Lock; and
a paired device comes back by itself after a reboot. Pairing is from
the **Bluetooth page of `settings`** or with `bt pair`. Audio is not
supported.

| part | where | what |
|---|---|---|
| `bt` | `sw/apps/bt`, a card app | the Bluetooth host: everything above HCI -- pairing, LE, the HID host, the pairings |
| `usbx` | `sw/apps/usbx`, a card app | the USB driver with the dongle transport; `usb` in flash hands over to it |
| `netx` + the ESP32 firmware | `sw/apps/netx`, `esp32/zeitlos-nic` | the ESP32's controller instead of a dongle |
| the settings page | `settings`, Bluetooth | search, pair, connect, forget ([settings_app.md](settings_app.md#bluetooth)) |

## Hardware status

<!-- Fill in from the first hardware run: pending -> works / does not
     (and what), with the date. -->

| | dongle or board | status |
|---|---|---|
| Classic keyboard + touchpad (Rii i8+ BT) | "CSR4.0" no-brand dongle (CSR8510 A10 clone), Konfekt | pending |
| | TP-Link UB500 (RTL8761BU, firmware from the card) | pending |
| | ULX3S, its ESP32 | pending |
| LE keyboard + touchpad (Rii K06, "K06 BLE Keyboard") | "CSR4.0" clone, Mozart ML2 (2026-12-05) | controller up, LE scan and connect work; pairing failed -- every LE ACL packet went out with PB 10, which the clone drops. Fixed (PB 00 on LE, test_le checks it); to be re-tested |
| | Kabellos (ESP32-C3, LE only) | pending |

Everything is tested on the host and in simulation ([Testing](#testing)).
On hardware so far: the CSR clone on Mozart ML2 (bring-up, LE scan,
LE connect).

## Contents

Using it:
- [What you need](#what-you-need)
- [Pairing](#pairing)
- [Commands](#commands)
- [When something goes wrong](#when-something-goes-wrong)
- [Dongles](#dongles)
- [Realtek dongles](#realtek-dongles)
- [The ESP32 as a controller](#the-esp32-as-a-controller)
- [Pairings on the card](#pairings-on-the-card)
- [Tracing](#tracing)
- [Bring-up checklist](#bring-up-checklist)

How it works:
- [What runs where](#what-runs-where)
- [The USB side](#the-usb-side)
- [The rings](#the-rings)
- [The HCI layer](#the-hci-layer)
- [The host layer](#the-host-layer)
- [Classic pairing in detail](#classic-pairing-in-detail)
- [LE in detail](#le-in-detail)
- [Keys and the pointer](#keys-and-the-pointer)
- [bt state](#bt-state)
- [What it costs](#what-it-costs)
- [Testing](#testing)
- [Clean-room statement](#clean-room-statement)
- [Known limits](#known-limits)

## What you need

**With a USB dongle** (any board with `USB_HOST`):

1. A bitstream with **USB host version 3** -- any target built from
   this tree. Older gateware cannot hold a dongle's receive slots
   ([HOLD](usb_host.md#hold-and-len-a-slot-that-carries-a-stream-version-3)),
   and `usbx` says so (`usb: 2: Bluetooth needs USB host v3`).
2. **`usbx` and `bt` on the card**, in `/apps` -- both are in the card
   image's Base set. `usb` in flash hands over to `usbx` at boot, as
   `net` does to `netx`; nothing to configure. Without `usbx`, `usb`
   goes on as before, without Bluetooth.
3. **For a Realtek dongle** (the TP-Link UB500): its firmware in
   `/data/bt/rtl_bt/` ([Realtek dongles](#realtek-dongles)).

Plug the dongle in (on Konfekt, into its port; anywhere, through a hub
as well). `usbx` starts `bt` when it appears.

**With the ESP32** (ULX3S, Kabellos): the ESP32 firmware from this tree
(fw version 3) flashed, and `netx` and `bt` on the card
([The ESP32 as a controller](#the-esp32-as-a-controller)). The ULX3S's
ESP32 does Classic and LE; the Kabellos ESP32-C3 does LE only.

## Pairing

Put the keyboard or mouse in pairing mode (the Rii i8+ BT: hold its
connect button until the light blinks), then either open **settings,
Bluetooth**, press **Search**, choose it and press **Pair** -- or:

```
> bt pair
looking for a keyboard or mouse in pairing mode...
found dc:2c:26:01:02:03 Rii i8+
pairing with dc:2c:26:01:02:03
type 482913 on the keyboard, then Enter
reading its HID record
paired with Rii i8+
```

The six digits are typed **on the Bluetooth keyboard**, not the
machine's own: that is how the two prove to each other that nobody is
in between (Passkey Entry). A mouse, with nothing to type on, pairs
without a number. A keyboard from before Bluetooth 2.1 asks for a PIN
instead; `bt` makes one up and shows it the same way. An LE keyboard
pairs the same way, with the same kind of passkey.

From then on it types and points. After a reboot, or when it wakes from
sleep, a paired keyboard connects by itself on the first key pressed
(that key is lost: the radio link is not up yet). An LE device comes
back when it advertises, which it does when woken.

## Commands

```
bt info               the controller: who made it, its Bluetooth version,
                      address, name, buffers, LE (and Secure Connections),
                      a Realtek dongle's firmware, the link's counters
bt scan [SECS]        Classic inquiry then an LE scan, 5 s each by default,
                      then the names of what answered without one
bt pair               a short scan, then pairs with the nearest keyboard or
                      mouse in pairing mode, Classic or LE
bt pair ADDR          pairs with that one (an LE device: as a scan found it)
bt list               what is paired, and what is connected
bt connect ADDR       connects to a paired device that does not by itself
bt disconnect ADDR
bt forget ADDR        unpairs (the device is told too, if connected)
bt cancel             ends a scan early, or gives up a pairing
bt trace [on|off]     every HCI packet to the card ([Tracing](#tracing))
bt state              everything, a line a thing, for programs
bt stop               the driver lets the controller go and exits
run bt                the driver on its own, in the background
```

Addresses are written as `bt scan` prints them, `dc:55:44:33:22:11`.
`bt` with a command finds the driver (`bt0`), starting it if need be,
and prints its answer on the shell's terminal or the console.

What `bt scan` prints:

```
address            type   rssi  kind            name
06:05:04:03:02:01  BR      -48  keyboard+mouse  Rii i8+
16:15:14:13:12:11  BR      -70  phone           Pixel 7
c6:35:34:33:32:31  LE-r    -50  mouse           MX Anywhere
inquiry: ran, mode 2, 3 responses; LE scan: ran, 2 reports
```

`BR` was found by inquiry (Classic), `LE` by an LE scan (`LE-r`: a
random address). `kind` is the class of device (BR) or the appearance
(LE). A device answers an inquiry only in pairing mode.

## When something goes wrong

| what is said | what it means |
|---|---|
| `no Bluetooth controller: no USB dongle, and no ESP32 with Bluetooth` | nothing plugged in, or the ESP32's firmware has no Bluetooth (older than fw version 3) |
| `the usb driver has no Bluetooth: usbx must be on the card` | `/apps/usbx` is missing |
| `usb: 2: Bluetooth needs USB host v3` | the bitstream is older than this tree |
| `no keyboard or mouse in pairing mode found` | not in pairing mode, or out of reach; `bt scan` lists what is there |
| `no connection (error 0x04: out of reach, or not in pairing mode)` | a page timeout |
| `authentication failed (error 0x05: wrong passkey?)` | the passkey was typed wrong, or not followed by Enter; the link is taken down |
| `pairing failed: wrong passkey?` | the same, for an LE device |
| `it took too long (was the passkey typed?)` | 60 s for a pairing, 15 s for a connection |
| `bt: ... no longer knows this pairing: pair it again` | the device was reset or paired elsewhere; it is not believed, and types nothing |
| `no HID record; using the boot protocol` | keys and buttons work, without the wheel and volume keys |
| `firmware    not loaded: ...` (`bt info`) | a Realtek dongle without its firmware file; it runs from its ROM, perhaps not well |

## Dongles

| | chip | firmware | |
|---|---|---|---|
| **"CSR4.0" no-brand** (0a12:0001) | sold as a CSR8510 A10; usually another chip using its IDs | none needed | Classic and LE, Bluetooth 4.0 |
| **TP-Link UB500** (2357:0604) | Realtek RTL8761BUV | from the card | Classic and LE, Bluetooth 5.1 |
| ASUS USB-BT500 | Realtek RTL8761BU | from the card | the UB500's chip |

**Clones.** Many dongles sold as CSR8510s are other chips using CSR's
USB IDs, and some lock up or misbehave on a few commands a genuine one
takes: setting an event filter, the stored link key commands, erroneous
data reporting. `bt` sends **none** of those -- it needs none of them,
and keeps link keys itself, on the card -- so it has nothing to detect.
`bt info` shows what the controller says it is (manufacturer, HCI and
LMP versions and revisions); a clone shows itself there.

**LE security depends on the controller.** A Bluetooth 4.0 controller
(the CSR8510) cannot do the elliptic-curve arithmetic LE Secure
Connections needs, and `bt` does not do it either, so with that dongle
LE pairing is legacy pairing ([LE in detail](#le-in-detail)). A 4.2 or
later controller (the UB500, the ULX3S's ESP32, the C3) gives Secure
Connections. `bt info` says which. Classic pairing (Secure Simple
Pairing) is the same with every controller.

## Realtek dongles

A Realtek USB dongle -- the TP-Link UB500 among them -- starts from its
ROM and wants a patch from Realtek's firmware file before it is a full
controller. `bt` loads it from the card when the dongle is brought up.

**Put the firmware on the card** in `/data/bt/rtl_bt/`: the UB500 (and
the ASUS USB-BT500) want `rtl8761bu_fw.bin`, from linux-firmware's
`rtl_bt` directory. The whole directory can be copied there; `bt`
picks the file for the chip it finds. The files are Realtek's, under
their own terms (linux-firmware's `LICENCE` files), and are not in this
tree.

`bt info` says what happened:

```
firmware    loaded from the card (ROM version 1)
firmware    not loaded: the firmware file is not on the card -- running from its ROM
```

Loaded once per plug-in. If the download goes wrong, the controller is
brought up as its ROM is.

| chip | Read Local Version in ROM mode | file |
|---|---|---|
| RTL8761BU (UB500, USB-BT500) | LMP subversion 0x8761, HCI revision 0xb, version 0xa | `rtl8761bu_fw.bin` |
| RTL8761A | 0x8761, 0xa, 0x6 | `rtl8761a_fw.bin` |
| RTL8723B / 8723D | 0x8723, 0xb / 0xd, 0x6 / 0x8 | `rtl8723b_fw.bin`, `rtl8723d_fw.bin` + `_config.bin` |
| RTL8821A / 8821C | 0x8821, 0xa / 0xc, 0x6 / 0x8 | `rtl8821a_fw.bin`, `rtl8821c_fw.bin` |
| RTL8822B / 8822CU | 0x8822, 0xb / 0xc, 0x7 / 0xa | `rtl8822b_fw.bin` + `_config.bin`, `rtl8822cu_fw.bin` |

Files in Realtek's newer "RTBTCore" format (for chips newer than
these) are not read.

**How**, in `sw/apps/bt/rtlfw.c` and a step in `hci.c`'s bring-up:

```
 Reset; Read Local Version        Realtek (0x005d), and a chip in the table above
 0xfc6d                           its ROM version: the patch for it is the one
                                  whose chip ID is the version + 1
 0xfc20, as many as it takes      the patch, its last four bytes the file's
                                  firmware version, then the config file if
                                  there is one; 252 bytes a command, led by an
                                  index (0..0x7f, then 1 on; 0x80 on the last)
 Reset, and on as any controller  Read Local Version now shows the patch's
```

The file is read from the card a piece at a time as it goes, never
whole. It must be for the chip (the project ID at its end) and in the
"Realtech" format.

**Not clean-room**, unlike the rest of `bt`, by agreement (2026-12-03):
there is no specification for this. It is written with FreeBSD's
`rtlbtfw` (`usr.sbin/bluetooth/rtlbtfw`, BSD-2-Clause, by Adrian Chadd,
Vladimir Kondratyev and Future Crew LLC) as its reference -- the vendor
opcodes, the chip table, the file format -- and `rtlbtfw` credits
Linux's btrtl in its turn. No code was copied.

## The ESP32 as a controller

On a board whose network is the ESP32 link -- the ULX3S's own ESP32,
or the ESP32-C3 on a [Kabellos](kabellos.md) PMOD -- the ESP32's
Bluetooth controller does what a USB dongle does, and no dongle is
needed. Only the controller runs on the ESP32; `bt` on Zeitlos is the
host, with everything above HCI exactly as for a dongle: pairing, LE,
the HID host, the pairings, the settings page.

| board | chip | what it does |
|---|---|---|
| ULX3S | ESP32 | Classic and LE: the Rii i8+ and LE devices |
| Kabellos | ESP32-C3 | LE only: LE keyboards and mice; not the Rii |

```
 bt  --rings (zusbbt.h)-->  netx  --ZNIC_HCI over UART1-->  zeitlos-nic  --VHCI-->  controller
     <--Z_BT_LINK_EVENT--         <--ZNIC_HCI (unsolicited)--  main/hcitun.c
```

- **The firmware** (`esp32/zeitlos-nic/main/hcitun.c`): ESP-IDF's
  controller, controller only (`CONFIG_BT_CONTROLLER_ONLY`), through its
  VHCI interface. H4 packets cross the link as `ZNIC_HCI` frames, both
  ways; from the ESP32 they are unsolicited, as browser input is, so a
  keystroke does not wait for a poll. The controller starts when `bt`
  first asks (`ZNIC_HCI_CTL`) and not before. HELLO says the firmware
  can (fw version 3, and a byte of what: Classic, LE). See
  [esp32link.md](esp32link.md#znic-protocol).
- **netx** (`sw/apps/net/netbt.c`, netx only -- flash `net` is
  unchanged): serves `bt` the rings and info a dongle has, over the
  `Z_BT_LINK_*` subjects (`zbt.h`). What the ESP32 sends while a ring is
  full waits in an 8 KB buffer, in order (a dongle would NAK; the ESP32
  just sends). An ESP32 that reboots is a new generation, as a dongle
  unplugged and plugged back is.
- **bt** tries a USB dongle first, then the ESP32 (`bt info`:
  `controller  the ESP32 on the network link (Classic and LE)`).
- **Starting `bt`**: netx starts it at boot if something is paired
  (`/data/bt/bonds`), so a paired keyboard works with nothing typed.
  With nothing paired the controller is never started, and the radio
  stays WiFi's alone, until the settings page or `bt` is opened.

**WiFi and Bluetooth share the radio** (ESP-IDF's coexistence): with
Bluetooth running, WiFi throughput drops while a device is being
scanned for or connected; a connected keyboard costs little.

**Memory.** The ULX3S image needs room for the dual-mode controller:
the larger app partition (as Kabellos already had), the remote
desktop's WebSocket messages in 8 KiB fragments (as on Kabellos), and
FreeRTOS, heap and ring-buffer functions in flash rather than IRAM
(`sdkconfig.defaults.esp32`). Static DRAM left: 17 KB on the ULX3S
(the controller reserves 56 KB), 120 KB on Kabellos. The firmware's
stat line (once a minute, `esp32: ... heap=... min=... hci=in/out/drop`)
is the number to watch.

**Needs:** the firmware from this tree flashed (fw version 3), and
`netx` and `bt` on the card. Older firmware says nothing of Bluetooth,
and `bt` then finds no controller. The firmware's image grew past 1 MB
on the ULX3S and uses the larger app partition there now; both
`esp32/flash.py` and `kabellos_flash.py` write the partition table with
it, so flashing as usual is enough ([esp32link.md](esp32link.md),
[kabellos.md](kabellos.md), "Flashing"). A release ships the Kabellos
image ([releases.md](releases.md#network-module-firmware)); the ULX3S's
is built and flashed with `esp32/flash.py --build`.

**If the ESP32 runs short of memory** with Bluetooth running (the
stat line's `min`), a build without it -- `CONFIG_BT_ENABLED=n` in
`sdkconfig.defaults.esp32` or `sdkconfig.defaults.esp32c3` -- gives the
memory back; the firmware then says it has no Bluetooth.

## Pairings on the card

`/data/bt/bonds`: one record per paired device (`bt_bond_t` in
`sw/apps/bt/host.h`, about 680 bytes), eight at most (a ninth pushes
out the oldest): the address, Classic or LE, the key (a link key, or an
LTK with its EDIV and Rand) and its type or size, an LE device's IRK,
the class of device or appearance, the name, the report descriptor,
whether it reconnects by itself, and an LE device's report handles.
Read whole at start and written whole on every change. The descriptor
and handles are kept so that a device that comes back needs no SDP and
no GATT discovery. Records are marked `ZBT2`.

**The keys are secrets.** Whoever copies this file can make a machine
that the keyboards take for this one, or read what is typed on them
nearby. `backup` copies `/data`, this file with it; keep backups as you
would keep a password.

## Tracing

```
bt trace on       start; and from every start of bt after, until off
bt trace          on or off, how many packets, how many bytes
bt trace off      stop
```

Every HCI packet between `bt` and the controller goes to
`/data/bt/trace.log` in the **btsnoop** format (H4), which Wireshark
opens as it is. `bt trace on` leaves `/data/bt/trace.on` behind, and
while it is there `bt` traces from its very first packet -- so to
catch a controller's bring-up, `bt trace on`, then `bt stop`, then any
`bt` command (or unplug and plug the dongle). Each start of the trace
replaces the file. It stops by itself at 8 MB, and writes to the card
every half second.

Without Wireshark, `tools/btsnoop.py` prints a trace one line a packet
-- the HCI commands and events by name, and on the ACL side the L2CAP
signalling, SMP and ATT PDUs and HID reports:

```
$ python3 tools/btsnoop.py trace.log
    0.000 > command  Reset                          (0x0c03) 0 bytes
    0.004 < event    Command Complete               for Reset, status 0x00
    ...
```

**A trace is private.** It holds the pairing keys as they are made and
used, and every key typed on a Bluetooth keyboard while it runs.
`bt trace on` says so. Turn it off, and delete the file, when done.

## Bring-up checklist

For a first run of a dongle or a board. Each step says what to send
back; the trace is the most useful of all, so start with it.

**Before anything**

1. Card: `/apps/usbx`, `/apps/bt` (and `/apps/netx` for an ESP32);
   `/data/bt/rtl_bt/rtl8761bu_fw.bin` for the UB500.
2. `bt trace on`, then `bt stop`, so the next start of `bt` traces
   its bring-up.

**A USB dongle** (CSR clone first: it needs no firmware)

3. Plug it in. Send: the console lines from `usb`, `usbx` and `bt`.
4. `lsusb`, `bt info`. Send both. `bt info` should show the controller
   and, for the UB500, `firmware    loaded from the card`. (Optional,
   for the UB500: the first 8 bytes of `rtl8761bu_fw.bin` -- they
   should read `Realtech`.)
5. `bt scan` with the keyboard in pairing mode. Send the list.
6. Pair: settings, Bluetooth, Search, Pair -- or `bt pair`. Type the
   passkey on the keyboard. Send what is said, success or not.
7. Type, point, click, scroll; Caps Lock and its light; the volume keys
   if it has them. Say what works and what does not.
8. Leave it to sleep, then press a key: it should come back. Reboot,
   then press a key: the same. Send the console lines.
9. `bt info` again (its `usb` line counts events, errors and drops),
   `bt trace off`. Send `/data/bt/trace.log`.

**The ESP32** (ULX3S: Classic and LE; Kabellos: LE only)

10. Flash the firmware from this tree. At boot the console should say
    `esp32link: HELLO fw=3 ...`.
11. Note the `esp32: ... stat ... heap=... min=...` line before
    Bluetooth starts; then open settings, Bluetooth (which starts it),
    and note the next one. Send both: they are the memory question.
12. Steps 4 to 9 as for a dongle (`bt info` says `controller  the
    ESP32 on the network link`). Also: is WiFi still fine while a
    keyboard is connected (a `tget` from 192.168.4.1 is a quick look)?

**When something fails**, the trace from step 2 and the console lines
around the failure are what is needed; `tools/btsnoop.py` shows where
in the exchange it stopped.

## What runs where

```
 dongle --USB--> usb_host.v --> usbx (card)                bt (card)
                 two RAW slots   usbh_bt.c                  hci.c    commands, events, credits
                 with HOLD:      - slots -> rings, in place host.c   connections, pairing, the HID host
                 events, ACL in  - commands: control xfer   l2cap.c  channels; sdp.c the HID record
                                 - ACL out: bulk xfer       rdesc.c  report descriptors
                                       <--- zusbbt.h rings --->        |
                                                                       +--> hid_inject(): keys
                                                                       +--> reg_vmouse: the pointer
                                                                       +--> /data/bt/bonds
                                                            <--- zbt.h --- `bt CMD`
```

With the ESP32 instead of a dongle, `netx` takes `usbx`'s place and
the ZNIC link the USB transport's ([The ESP32 as a
controller](#the-esp32-as-a-controller)); `bt` is the same.

- **`usbx`** is `usb` with the transport (`sw/apps/usbx` builds
  `sw/apps/usb`'s sources with `USBX=1 USBH_BT=1`, as `netx` builds
  `net`'s). It knows nothing of Bluetooth beyond the USB transport: it
  finds the dongle (interface class 0xE0/0x01/0x01), moves whole HCI
  packets, and starts `bt` when a dongle appears and `bt` is not
  running.
- **`bt`** is everything else. It is a card app (`sw/apps/bt`), not a
  core app: Bluetooth needs the card for its pairings anyway, and
  nothing of it costs flash.
- **One program, two roles.** `bt` with no command is the driver: it
  registers as `bt0`. `bt` with a command is a client: it finds `bt0`
  (starting it with `z_proc_run()` if it is not running), sends the
  line (`sw/common/zbt.h`) and prints the answer -- on the posix
  shell's terminal when run from one (its `stdout` port, as `i2c` and
  `zcc` do), else on the console. A scan's or a pairing's answer comes
  when it is done, lines before it (a passkey) as replies marked
  `Z_BT_REP_MORE`; `bt` serves other requests meanwhile and refuses a
  second.

## The USB side

`sw/apps/usb/usbh_bt.c`; Core Specification Vol 4 Part B (the USB
transport).

| direction | endpoint | how |
|---|---|---|
| HCI commands | control (0) | class request `0x20 0x00`, wIndex the interface, the command as the data stage. Run start to end with the engine held, from 0x000 of the packet buffer, as USB ethernet's frames are |
| HCI events | interrupt IN, 16 | an auto-poll slot, RAW, **HOLD**, every frame |
| ACL in | bulk IN, 64 | a second slot, the same |
| ACL out | bulk OUT, 64 | from 0x000, auto-continued, toggle kept in software |
| voice (SCO) | isochronous, interface 1 | not used: the host does no isochronous transfers, and nothing here needs voice |

**Binding.** `z_usbh_bt_probe()` in `E_SET_CONFIG` (after the serial
and ethernet probes, before the digitizer's): an interface of class
0xE0/0x01/0x01 with an interrupt IN and a bulk pair. Nothing to set up
after SET_CONFIGURATION, so the device goes straight to `E_BIND`, where
`z_usbh_bt_bind()` takes two auto-poll slots and an enumeration scratch
area (512 bytes at 0x400 or 0x600) for their landing places: events at
+0, ACL at +64. Not bound, and said so on the console, if the
controller is older than version 3 or two slots are not free (a
keyboard, a mouse and a hub already take three of the four).

**Reassembly.** An event is a header (code, parameter length) and up
to 255 bytes; an ACL packet a header (handle and flags, data length)
and its data. Each is one USB transfer, ended by a short packet (or a
zero-length one after a packet that ends on the endpoint's size). The
pieces are put together, by the length in the header, directly in the
next slot of the ring `bt` reads; the ring's head moves on when the
packet is whole. A transfer that ends early, a packet longer than a
slot and a header that claims one are dropped and counted (`drops`),
the whole transfer, so that its middle is never taken for the start of
the next.

**A full ring** stops its stream at the slot: `usb` takes nothing from
a slot whose ring has no room, the slot's `changed` stays set, HOLD
keeps it from being polled, and the dongle NAKs and keeps its data.
`usb` looks again on its next wake (every tick while a ring is full,
`z_usbh_wait_ticks()`), and nothing is lost however slowly `bt` reads.

**With no reader** (`bt` not running, or gone), packets are read and
forgotten, so that the dongle never stalls on a ring nobody empties.

**Wakes.** A packet arriving raises IRQ 9 (POLL_CHANGE is one of `usb`'s
interrupt sources while a dongle is bound), so `usb` wakes for it and
not on a timer; `bt` is woken (`Z_USB_EVENT`, `Z_USBEV_BT`) when a
ring of its goes from empty to not, and wakes `usb` (`Z_USB_KICK`)
when its sending ring does.

## The rings

`sw/common/zusbbt.h`, the arrangement of USB ethernet's
([zusbnet.h](../sw/common/zusbnet.h)): `BT_OPEN` carries `bt`'s ring,
its reply *is* `usb`'s, and each side writes only its own memory.

| ring | in | slots x bytes |
|---|---|---|
| events | `usb` | 4 x 260 |
| ACL in | `usb` | 2 x 1028 (a 4-byte header and 1024 bytes: more than any controller sends whole; EDR's largest baseband packet carries 1021) |
| commands and ACL out | `bt` | 2 x 1028, in the order `bt` sends them |

Events and ACL have a ring each because they arrive on different
endpoints, with no order between them on the wire. `bt` takes events
first. A controller sends a connection's Connection Complete before its
first data, and nothing comes on a new connection before `bt` has
authenticated and encrypted it, so ACL for a handle `bt` does not know
is dropped.

**Flow control is `bt`'s.** `usb` sends what `bt` queues, in order,
without reading it; HCI's command credits and the controller's ACL
buffer count are `bt`'s to respect.

## The HCI layer

`sw/apps/bt/hci.c`; Core Specification Vol 4 Part E. Pure -- no
registers, no messages, no clock of its own -- so the host tests run it
against a controller model.

**One command at a time.** Everything it does is a sequence, each step
depending on the last answer; so one command waits to go and one waits
for its answer, and the controller's credits (Num_HCI_Command_Packets,
in every Command Complete and Command Status) are respected: with none,
nothing is sent until an event gives one. A command unanswered for 2 s
is given up on as if it had failed; an unanswered Reset is a dead
controller.

**Bringing a controller up:** Reset; Read Local Version, BD_ADDR,
Buffer Size, Supported Features, Supported Commands, Local Name; Set
Event Mask (every event to LE Meta; refused, the default plus those a
scan and pairing need); LE Read Buffer Size (answered: an LE
controller); LE Set Event Mask; then Write Simple Pairing
Mode (on), Write Class of Device (computer, desktop), Write Local Name
(`Zeitlos`), Write Page Timeout (5.12 s), Write Default Link Policy
(role switch and sniff allowed) and Write Scan Enable (page scan: a
paired device can connect; not discoverable). Only Reset must succeed
-- a controller that will not tell its name is still usable.

**ACL.** Data goes out in pieces no larger than the controller's
buffer (and 256 bytes), only while the controller has a buffer free
(its count from Read Buffer Size, given back by Number of Completed
Packets, per connection so that a connection that goes takes its
outstanding count with it). Eight PDUs wait at most. A PDU's first
piece is marked "start" with packet-boundary flag 10 on BR/EDR and 00
on LE, where 10 is not allowed (Vol 4 Part E 5.4.2); the CSR clone
drops an LE packet marked 10 while counting it as sent.

**Vendor firmware** (a Realtek dongle): after Read Local Version, the
download described in [Realtek dongles](#realtek-dongles), then Reset
and the bring-up again, once.

**The background scan** (for paired LE devices coming back): passive,
every 160 ms for 30 ms, paused while a scan or an LE connection is
being made.

**A scan:** Write Inquiry Mode (2, extended inquiry response; refused,
1, RSSI; then 0); Inquiry, the general inquiry access code, as many
responses as come, its length in 1.28 s units; on Inquiry Complete (or
a timeout and Inquiry Cancel), an active LE scan (every 60 ms for
30 ms, duplicates filtered) as long; then Remote Name Request for the
BR/EDR devices that gave no name, one at a time, at most six, each
cancelled after 7 s. Names come from the extended inquiry response and
the LE advertising data (complete, or shortened) or from the remote
name request; the kind from the class of device or the appearance.
Up to 24 devices are kept; more are counted.

## The host layer

`sw/apps/bt/host.c` (connections, pairing, the HID host), `l2cap.c`,
`sdp.c`, `rdesc.c`. Pure, as `hci.c` is: `bt.c` gives it the bonds,
where keys and the pointer go, and the time.

- **Connections:** three at once. One job at a time (a pairing or a
  connection), with its own timeout; paired devices still to be
  connected at start wait their turn behind it.
- **LE**: `le.c`, on the same connections, jobs and pairings
  ([LE in detail](#le-in-detail)); host.c hands it LE events and LE
  connections' PDUs, and takes its reports.
- **L2CAP** (Core Vol 3 Part A): basic mode only, which is all HID
  uses. Signalling: connection, configuration (an MTU, 672 ours;
  anything else the other side asks is accepted as it is), disconnection,
  echo, information (no extended features; the signalling channel
  only). Eight channels. A request unanswered for 10 s fails.
- **SDP** (Vol 3 Part B): one ServiceSearchAttribute request for the
  HID service class (0x1124), attributes 0x0200-0x020E, continued as
  often as the device needs, 1 KB at most in all. Kept: the report
  descriptor (512 bytes at most), ReconnectInitiate, VirtualCable,
  NormallyConnectable, BootDevice.
- **The report descriptor** (HID 1.11, 6.2.2): the keyboard (modifiers,
  an array of keys, or a bitmap of them; its LED output report), the
  mouse (three buttons, X, Y, the wheel, relative), the consumer page's
  volume up, down and mute, by report ID. Anything else in it is read
  past. A descriptor that cannot be read means the boot protocol, whose
  reports are fixed: ID 1 a keyboard, ID 2 a mouse.
- **HID** (HID Profile 1.1): control channel 0x11, interrupt channel
  0x13. Input reports (`0xA1`) on the interrupt channel; LED output
  reports (`0xA2`) to it; SET_PROTOCOL and a virtual cable unplug
  (`bt forget`) on control. A device that sends a virtual cable unplug
  itself is forgotten.

**Security.** A connection is accepted only from a paired device or
the one being paired; its HID channels only once it is authenticated
with the kept key and encrypted -- a device that merely claims a paired
address types nothing. Pairing is only while `bt pair` runs; at any
other time an IO Capability Request or a PIN Code Request is refused.
`bt` asks for protection against a man in the middle of a keyboard
(Passkey Entry), not of a mouse (it has no way to give it). Our IO
capability is "display only": `bt` never types a passkey, and does not
confirm numbers on anyone's behalf except in Just Works, which the
specification makes that way.

## Classic pairing in detail

```
 bt pair                     the device                          what bt does
 ---------------------------------------------------------------------------------------
 Create Connection    --->   (in pairing mode: answers a page)
 Authentication Req.         Link Key Request              <---  none: pairing anew
                             IO Capability Request         <---  "display only";
                                                                 MITM if a keyboard
                             Passkey Notification          <---  shown: typed on it
                             Link Key Notification         <---  kept
 Set Conn. Encryption --->   Encryption Change             <---
 L2CAP 0x0001 (SDP)   --->   its HID record: the report descriptor, whether it
                             reconnects by itself, boot device or not
 L2CAP 0x0011, 0x0013 --->   HID control, HID interrupt
 SET_PROTOCOL         --->   report protocol (boot, if no descriptor)
 the pairing saved           /data/bt/bonds
```

**Coming back.** `bt` keeps the dongle connectable (page scan) once it
is up. A paired keyboard pages it when a key is pressed; the
connection is accepted because a pairing names it (anything else is
turned away, error 0x0F), authenticated with the kept key, encrypted,
and the keyboard opens its two HID channels. A device that does not
reconnect by itself (its SDP record says so) is connected by `bt`: once
at start for every pairing (`host_reconnect_all`), and on `bt connect`.


## LE in detail

`sw/apps/bt/le.c`, with `smpcrypto.c`. Written from the Core
Specification (Vol 3 Part H, the Security Manager; Part F, ATT; Part
G, GATT; Vol 3 Part A 4.20, the LE signalling channel) and the HID
over GATT Profile.

```
 bt pair (an LE device)          the device                    what bt does
 ---------------------------------------------------------------------------------
 LE Create Connection     --->   (advertising: in pairing mode)
 Pairing Request          --->   display only; bonding, MITM; Secure
                                 Connections if the controller has the
                                 P-256 commands (Bluetooth 4.2 and later)
                          <---   Pairing Response: Passkey Entry with a
                                 keyboard (it types), Just Works otherwise
   legacy:  Confirm, Random both ways; STK = s1(); encrypted with it
   SC:      public keys both ways; DHKey from the controller; Confirm and
            Random (twenty rounds of them with a passkey); DHKey Checks;
            LTK = f5(); encrypted with it
                          <---   its keys: LTK, EDIV, Rand (legacy only);
                                 IRK and identity address
 GATT                     --->   MTU; its name; the HID service (0x1812):
                                 characteristics, each report's CCCD and
                                 Report Reference, the report map (Read
                                 Blob past the MTU); notifications on
 the pairing saved               /data/bt/bonds, with the handles
```

**Which pairing.** A Bluetooth 4.0 controller (the CSR8510) cannot do
the elliptic-curve arithmetic Secure Connections needs, and bt does not
do it either -- so with that dongle, LE pairing is legacy pairing. Its
Passkey Entry protects against someone listening only if they miss the
pairing itself; its Just Works (a mouse) does not. A 4.2 or later
controller (the UB500 is 5.1; the ESP32s are 4.2 and 5) gives Secure
Connections, which does. `bt info` says which (`LE Secure Connections`).

**Coming back.** An LE keyboard does not connect; it advertises and
waits. So while a paired LE device is not connected, `bt` scans
passively in the background (every 160 ms for 30 ms), and when one
advertises -- by its address, or by a private address its IRK
resolves -- connects, encrypts with the kept key, and turns its
notifications on again. Nothing is read: the pairing has the report
map and the handles. A device that no longer has the key (reset, or
paired elsewhere) is said so once, and left alone for a minute.

**Reports** come as notifications, one characteristic per report; the
report ID, which the map expects in front, is the characteristic's
(its Report Reference), put back. The LED report goes out as a Write
Command to the output report. Everything after that is the HID host's,
as for Classic devices ([Keys and the pointer](#keys-and-the-pointer)).

**Connection parameters** the device asks for -- through the controller
(LE Remote Connection Parameter Request) or on the LE signalling
channel -- are accepted. `bt` asks for 7.5-15 ms, a 5 s supervision
timeout.

**The cryptography** (`smpcrypto.c`): AES-128 from FIPS-197, AES-CMAC
from RFC 4493, and the Security Manager's c1, s1, ah, f4, f5, f6 and
g2, all on values in the order SMP sends them. `test_smpcrypto` checks
them against FIPS-197, RFC 4493 and the specification's sample data.
Random numbers and passkeys come from `zrng` (the system's CSPRNG,
seeded from the TRNG where the bitstream has one).

## Keys and the pointer

**Keys** go into the kernel's HID ring with `hid_inject()`, as events
the kernel makes for a USB keyboard (`sw/os/hid.c`): a report is
compared with the last, and turned into modifier edges, then
releases, then presses; each event carries the modifiers and the lock
state after it. Caps, Num and Scroll Lock are `bt`'s, shared by its
keyboards, and shown on their LEDs (a wired keyboard's own are its
own). Volume up, down and mute come as the Keyboard page's own usages
for them (0x80, 0x81, 0x7F). A report with too many keys (the
keyboard's rollover error) changes nothing. When a device goes, every
key it held is released.

The kernel marks injected events (bit 25), so wm and the on-screen
keyboard treat them as a keyboard's, and `automate`'s idle check does
not count them as someone at the machine. That needed no kernel change.

**The pointer** is the virtual mouse (`reg_vmouse`, [touch.md](touch.md)):
the device's movement added to where the pointer is, on the 640x480
the register speaks, its buttons (left, right, middle) and its wheel.
It starts from where the pointer is -- the virtual mouse's, or a USB
mouse's -- and starts there again whenever something else moved it. A
bitstream without the virtual mouse has keys only.

## bt state

For programs -- the settings page reads it every second. Tab-separated,
a line a thing:

```
C  state  address  version  le  sc  name  busy
B  address  le  kind  link  name                     one per pairing
S  address  le  addr-type  rssi  kind  name          one per device the last scan found, not paired
```

`state`: `none` (no controller), `nousb` (the USB driver has no
Bluetooth), `starting`, `ready`, `failed`. `le`: an LE controller, or
an LE device. `sc`: the controller can do LE Secure Connections.
`link`: 0 not connected, 1 connecting, 2 connected. `busy`: `idle`,
`scan`, `pair` or `connect`. `bt state` and `bt cancel` are answered
while a scan or a pairing runs; other requests are refused as busy.

## What it costs

| | |
|---|---|
| gateware | `usb_host.v` alone: **+5 LUT4**, no flip-flops, no block RAM (yosys 0.33, `synth_ecp5 -abc9`: 2,749 -> 2,754). In every bitstream: HOLD costs nothing unless set |
| `usb` in flash | the handover to `usbx`: **+118 bytes** compressed (35,291 -> 35,409 of its 35,840), RAM unchanged within 60K. No other app's budget touched |
| `usbx` | a card app: 38.9 KB compressed, 68 KB in RAM -- about 3.5 KB of code and 8.8 KB of RAM more than `usb` |
| `bt` | a card app: 67 KB compressed, 129 KB in RAM |
| `netx` | the ESP32 link's Bluetooth: about 1 KB compressed, 12 KB of RAM (the rings and the staging buffer); flash `net` unchanged |
| `settings` | its Bluetooth page: about 4 KB (a card app) |
| ESP32 firmware | the controller: about 170 KB of flash; on the ULX3S 56 KB of DRAM reserved, 17 KB of static DRAM left; on Kabellos 120 KB left (was 140) |

**Why `usbx`.** `usb` is a core app, and with the transport it was 2.9
KB over its flash budget, with the core region full. Rather than take
that from other apps, the Bluetooth build is a card app, as `netx` is
for `net`: Bluetooth needs the card for `bt` and its pairings anyway.
`usb` in flash looks for `/apps/usbx` before it registers, starts it,
and exits once `usbx` has registered `usb0` (or goes on itself if
`usbx` does not come up within 10 s). The small build (`Z_SMALL`)
never hands over. If `usbx` crashes, the kernel restarts `usb` from
flash, which hands over again.

## Testing

| | what | checks |
|---|---|---|
| `make test_usb`, case 11 | HOLD and LEN in the gateware: a held slot fetches nothing more until `changed` is cleared, its buffer intact; without HOLD the newest wins as before | 13 of 99. Fails with HOLD disabled (3 checks) |
| `make test_usb_bt` | co-simulation: the real driver built with `usbh_bt.c`, the real gateware, a dongle model (`tb_usb_device.v`, `BT=1`, shaped like a CSR8510 clone) and a low-speed mouse polling on the other port throughout | 59 |
| `sw/apps/usb/tests` (`test_usb`) | the `usb` process: BT_INFO, BT_OPEN, the rings both ways, wakes, a packet too long to send, the dongle gone (what `bt` had queued is dropped, not sent to the next dongle ahead of its Reset), close, a reader that dies, `bt` started when a dongle appears | part of 293 |
| `sw/apps/bt/tests` (`test_hci`) | the HCI layer and its text against a controller model | 73 |
| `sw/apps/bt/tests` (`test_host`) | the host layer with everything under it, against a controller and a remote HID device | 100 |
| `sw/apps/bt/tests` (`test_smpcrypto`) | AES-128, AES-CMAC, and SMP's c1, s1, ah, f4, f5, f6, g2 against published sample data | 15 |
| `sw/apps/net` (`make test`, `test_netbt`) | netx's side of the ESP32 link: the rings over ZNIC_HCI, staging past a full ring (in order), wakes, the controller started and restarted, an ESP32 reboot, bt dying, old firmware | 40 |
| `esp32/zeitlos-nic` | the firmware builds for both boards (ESP-IDF 5.4); no host test of the controller | -- |
| `sw/apps/bt/tests` (`test_rtl`) | the Realtek loader: made-up firmware files, and a controller model in ROM mode checking every download command | 34 |
| `sw/apps/bt/tests` (`test_le`) | the LE host against a controller and an LE keyboard (the responder's side of SMP, a GATT server) | 170 |
| `sw/apps/settings` (`make test`) | the Bluetooth page from a scripted `bt state`, and a pairing's passkey | part of 135 |
| `sw/apps/bt/tests` (`test_bttrace`) | the btsnoop file `bt trace` writes, byte by byte; `tools/btsnoop.py` reads it back | 20 |

`test_usb_bt` covers: enumeration (both slots RAW with HOLD); commands
of 3, 4, 63, 64, 65, 128 and 258 bytes, byte for byte, the data stage
whole; events of 2, 15, 16 (then a zero-length packet), 17, 32, 33 and
257 bytes; ACL in of 4 to 1028 bytes; events and ACL interleaved, each
in order; twelve events and five ACL packets with `bt` not reading --
the dongle held back, then everything delivered in order with nothing
dropped; ACL out of 4 to 1028 bytes; a packet longer than a slot,
dropped whole and counted, the next intact; no reader (all read and
forgotten); unplug in the middle of a packet, its slots freed, and
replug with a new generation. Run against the gateware with HOLD
disabled, it fails (5 of 12 events lost).

`test_hci` models five controllers -- a CSR-like 4.0 with LE; an old
2.1 with no LE that refuses inquiry mode 2 and the full event mask; one
that never answers Reset; one that answers with no credits and gives
one later; one that loses an answer -- and a scan with an extended
inquiry result with a name, a result with RSSI and no name (asked),
one whose name never comes (cancelled), a stray name for another
device (ignored), LE reports with names and appearances, and more
devices than are kept. It checks the text `bt info` and `bt scan`
print, and that no command the clones mishandle is ever sent. Three
injected faults (credits ignored, the RSSI read from the wrong byte, a
name taken from the wrong device) each fail it.

`test_host` models a controller with a device behind it, written from
the specifications: a keyboard with a touchpad shaped like the Rii
(Passkey Entry, a descriptor with a keyboard, a mouse and volume keys,
reconnecting by itself), a mouse (Just Works), a device from before
Secure Simple Pairing (a PIN), one that refuses SDP (boot protocol),
one out of reach. It pairs each and checks the bond (key, descriptor,
flags), the IO capability and MITM asked, the passkey shown; then keys
(shift, Caps Lock with the state and the LED report, too many keys, a
PDU cut off before the next), the touchpad, volume, a disconnection
with keys held (all released); the keyboard coming back by itself; a
stranger turned away; a wrong passkey (the link taken down, nothing
kept); paired again without the old key offered; a device that lost
its key (told, and its channels never come up); a virtual cable unplug
from the device; `forget`; reconnecting at start; addresses parsed.
The SDP answer comes in parts (continuation) and, for the mouse, in
17-byte ACL fragments. Injected faults (a keyboard's MITM not asked,
the rollover report taken, HID up before encryption, lock state not
kept, the old key offered on re-pairing, reassembly not restarted)
each fail it.

`test_le` pairs four ways -- legacy and Secure Connections, Passkey
Entry and Just Works -- through a model whose side of SMP is computed
with `smpcrypto.c`; the controller's P-256 is a stand-in that gives
both sides the same DHKey (bt never does that arithmetic). It checks
the bond (keys, IRK, identity address, flags, report map, handles),
reports with IDs from their Report References, notifications turned on
only for input reports, the LED report, connection parameter requests
both ways, coming back by its address and by a private address the IRK
resolves, a device that lost its key (told once, not hammered), a wrong
passkey, cancelling, forgetting, and a device whose confirm or DHKey
Check does not add up, or that sends our public key back. The model's
answers come in 27-byte LE ACL pieces, and its keys before the
Encryption Change event, as they can when the event and the data take
different USB endpoints. Twelve injected faults (no MITM asked, either
confirm check or the DHKey Check skipped, the reflected key accepted,
no IRK resolution, the stale-key rest removed, report IDs not put back,
notifications turned on for every report, a wrong STK, keys refused
before the event) each fail it.

Not covered: the `bt` process around the layers (rings, requests, the
client, the bond file, the virtual mouse), which is thin; the ESP32's
controller, which only runs on the ESP32; a real dongle; a real radio;
a real keyboard's quirks; real P-256. That is the
[bring-up checklist](#bring-up-checklist)'s.

## Clean-room statement

The Bluetooth host -- everything in `sw/apps/bt` but the Realtek loader
-- and the USB transport are written from the Bluetooth Core
Specification (Vol 4 Part B, the USB transport; Part E, the HCI; Vol 2
Part F, pairing; Vol 3 Part A, L2CAP; Part B, SDP; Part F, ATT; Part G,
GATT; Part H, the Security Manager), the HID Profile 1.1, the HID over
GATT Profile, HID 1.11 and its usage tables, the Assigned Numbers for
class of device, appearance and company identifiers, and USB 2.0 --
all published by the Bluetooth SIG and USB-IF -- and FIPS-197 and RFC
4493 for AES and AES-CMAC. No other Bluetooth host's code was used or
studied (BlueZ, BTstack, NimBLE, Zephyr, Linux's btusb). What is known
about the clones' misbehaviour is from public bug reports, and is used
only to decide which commands not to send.

Two exceptions, both agreed:

- **The Realtek firmware loader** (`rtlfw.c`), written with FreeBSD's
  `rtlbtfw` (BSD-2-Clause) as its reference ([Realtek
  dongles](#realtek-dongles)); and the firmware, Realtek's.
- **The ESP32's controller** is Espressif's, in ESP-IDF; the firmware
  around it (`hcitun.c`) only moves packets.

While looking for a description of the Realtek download, a web search
(2026-12-03) returned excerpts of Linux's `btrtl.c` and a few lines of
Linux's `net/bluetooth/smp.c` (comments and a byte-swapping helper).
Nothing of either is used; the SMP code follows the specification's own
definitions, checked against its sample data.

On 2026-12-05, confirming the packet-boundary rule for LE links (Vol 4
Part E 5.4.2) after the first hardware run, a search returned a FreeBSD
bug report quoting that section, and in passing a few lines of Linux's
`l2cap_core.c`, Android's L2CAP and NimBLE about the same flag. The fix
(`HCI_PB_START_LE` in `hci.c`) is the specification's table; nothing
from those excerpts is used.

## Known limits

- **LE with a 4.0 controller is legacy pairing** ([LE in
  detail](#le-in-detail)).
- **The first key that wakes a sleeping keyboard is lost**: it is what
  makes the keyboard connect.
- **The pointer's speed** is the device's own counts, one to one, with
  no acceleration.
- **The passkey shows on the settings page, and in the shell or on the
  console that ran `bt pair`** -- nowhere else.
- **An LE device that uses a private address** comes back when it
  advertises; `bt connect` reaches only one with a fixed address.
- **One LE device's report map at most 512 bytes**, as for Classic;
  eight reports and two HID services per device. Eight pairings, three
  connections at once.
- **One controller at a time**: a USB dongle if there is one, else the
  ESP32. A second dongle is left without a driver.
- **While a dongle is bound, devices enumerate one at a time**: it keeps
  one of the two enumeration scratch areas.
- **Two poll slots.** With a hub, a wired keyboard and a wired mouse
  already in, a dongle does not bind (four slots in all). On Konfekt a
  dongle alone uses two, with a hub three.
- **No Bluetooth keyboard until `bt` runs**: it is a card app, started
  after `fs` (by `usbx` when a dongle appears, by `netx` when something
  is paired). The console (USB CDC on Konfekt, the UART elsewhere) is
  the way in before that, as without Bluetooth.
- **WiFi shares the ESP32's radio** with Bluetooth; it slows while a
  device is scanned for or connecting.
- **Keys go in through `hid_inject()`**, marked injected, with no kernel
  change (the kernel has 120 bytes free).
- **Gamepads and tablets** are not handled yet: their reports are read
  past.
