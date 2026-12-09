# ![Zeitlos](https://github.com/machdyne/zeitlos/blob/bcca7d8a5dbba752f1f5e41afce82037e9b3b3ec/zeitlos.png)

Zeitlos is a work-in-progress SOC (System-on-a-Chip) and OS (Operating System) developed in tandem and intended to provide a responsive graphical environment for using and developing timeless applications on FPGA computers.

The core applications allow Zeitlos to be used as an extensible multi-window network terminal.

![Zeitlos Screenshot #0](https://github.com/machdyne/zeitlos/blob/a248944a4e42393ce93cabf0eae6cbc2d1255f9b/ss0.png)

Zeitlos is the successor to [Zucker](https://github.com/machdyne/zucker).

## Profiles

Because the hardware is an FPGA, the system can be easily customized and optimized for different purposes. Zeitlos has 3 default [profiles](docs/profiles.md) that affect which hardware is included:

| Profile | What it is for | Graphics |
|---------|----------------|----------|
| Desktop | Everyday work, learning, programming, and games | Monochrome (white, amber, green or paper) from 640x480 up to 1280x800 on some boards, [switched live](docs/screen_modes.md); [desktop colour](docs/color.md#desktop-colour) at 640x480 on the 45F boards, and the 320x240 [game mode](docs/game_mode.md) in a window or full screen |
| Console | Games, demos and 3D | Exclusively the 320x240 game mode in up to [256 colours](docs/color.md) with the [T2](docs/zgl_t2.md) geometry engine; an app [launcher](docs/launcher_app.md) instead of a windowed desktop |
| Headless | Servers, BBSes and controllers | Optional [remote desktop](docs/remote_desktop.md) |

## Features

### SOC

| Component | Features/Notes |
|-----------|----------|
| CPU | 32-bit RISC-V (PicoRV32 or [Zeitlos32](docs/zeitlos32.md)) RV32IM @ 48MHz |
| GPU | [Line rasterizer](docs/gpu_raster.md) and [blitter](docs/gpu_blitter.md); optional [T2](docs/zgl_t2.md) 3D engine |
| MTU | Virtual addressing through Memory Translation Unit |
| MPU | [Memory protection unit](docs/mpu.md) and crash reporting |
| Cache | Optional [instruction cache](docs/icache.md), or unified instruction + [data cache](docs/dcache.md) with write buffer and SDRAM burst fills |
| Bus | 32-bit Wishbone |
| Main Memory | SDRAM, [DDR3](docs/ddr3.md), PSRAM or SRAM (1MB minimum; 512MB maximum) |
| Framebuffer | 1bpp, monochrome in white, amber, green or paper ([socctl](docs/socctl.md)); 640x480, and on most boards [more modes, switched live](docs/screen_modes.md) -- up to 1280x800, or 1920x1080 from a 960x540 desktop, on some boards |
| Desktop Colour | On the 45F boards: the desktop in [four colours](docs/color.md#desktop-colour) (window chrome, the dock, dialogs) with 21 [themes](docs/color.md#themes) or custom colours, and the focused game's [colour window](docs/color.md#the-colour-window) in 32 colours |
| Game Mode | Optional 320x240 pixel-doubled [viewport](docs/game_mode.md) with up to [256 colors](docs/color.md): 16 with 4 bitplanes, 64 with 6, 256 with 8 (a per-board option) |
| Video | VGA (1-bit, or a [3-bit DAC](docs/color.md#per-output) per colour on Obst and Minze), DVI, DVI over HDMI ([HDMI audio](docs/ddmi_audio.md) on some boards, in every screen mode), [composite](docs/composite.md) NTSC and PAL |
| Audio | 8 channel 16-bit [hardware mixer](docs/audio.md) with stereo output |
| Storage | MicroSD |
| Network | Ethernet (SPI/USB), Ethernet MAC (for RMII PHY) or [ESP32](docs/esp32link.md) (ULX3S on-board, or the [Kabellos](docs/kabellos.md) WiFi PMOD) |
| Entropy | Ring-oscillator [TRNG](docs/trng.md) |
| Crypto | Optional [Montgomery multiplier](docs/montmul.md) with register file (ECDSA for TLS, X25519/Ed25519 for SSH and zfed), [SHA-256](docs/sha256_hw.md) and [Keccak](docs/keccak_hw.md) (ML-KEM) blocks |
| USB Host | [Dual-port USB host controller](docs/usb_host.md) (HID, MSC, CDC-ACM, [CDC-ECM](docs/usb_ethernet.md), hubs; [Bluetooth dongles](docs/bluetooth.md)) |
| USB Device | [USB CDC](docs/usb_cdc.md) serial console |
| HID | USB keyboard ([22 layouts](docs/keyboard_layouts.md)) + optional USB mouse/[gamepad](docs/gamepad.md) |
| I/O | Optional [GPIO](docs/gpio.md) on PMOD ports with bit-banged [I2C](docs/i2c.md) and [SPI](docs/spi.md), [stream engines](docs/gpio.md#stream-engines) that put zlink, SPI, UART or raw bits on any GPIO pin, an optional [I2C slave](docs/gpio.md#i2c-slave) that answers a real master from emulated chips, hardware SPI, 16550 UART, optional second [UART](docs/uart1.md) |

![Zeitlos Hardware Map](https://github.com/machdyne/zeitlos/blob/main/hwmap.png)

Build the hardware map from RTL with `make hwmap` (see [docs/hwmap.md](docs/hwmap.md)).

### OS

 - [Microkernel](docs/kernel.md): the kernel schedules, manages memory, passes messages, routes interrupts and enforces memory protection; the filesystem, the USB host stack and the network run as **[driver processes](docs/userspace_drivers.md)**, loaded from flash or the sdcard like any app, and restarted if they crash
 - Pre-emptive multitasking, and apps that [stay responsive](docs/responsive.md): long work in slices with progress and an instant stop
 - Flat memory model with virtual address space for apps
 - Text [configuration file](docs/config.md) (`/sys/zeitlos.cfg`), loaded at boot and reloadable
 - FAT filesystem with long filenames, on MicroSD, USB sticks and a [RAM disk](docs/ramdisk.md), served by the [`fs` driver](docs/fs_driver.md); C's `open()`/`fopen()` for apps that ask for them ([POSIX file I/O](docs/posix_io.md))
 - [Core apps in flash](docs/flash_apps.md) -- boots to a desktop with no sdcard
 - Object-based interprocess [messaging](docs/messaging.md), streaming and [ports](docs/ports.md)
 - International text: UTF-8 throughout, [22 keyboard layouts](docs/keyboard_layouts.md) (US, UK, German, French, Spanish, Italian, Portuguese, Nordic, Swiss, Belgian, Japanese and more) with dead keys and AltGr, switched with Super+Space; accented letters and the euro sign drawn by the hardware fonts ([ISO 8859-15](docs/text_encoding.md)); Japanese drawn from a public-domain 12x12 font and typed with a romaji [input method](docs/keyboard_layouts.md#japanese-input)
 - [Speech](docs/tts.md) for blind and headless use, and system-wide [captions](docs/captions.md)
 - [Touch](docs/touch.md): USB touch screens and pen tablets; a finger read as tap, drag and hold, wm's controls a finger's size, and the on-screen keyboard opening by itself when there is no keyboard
 - [Bluetooth](docs/bluetooth.md) keyboards and mice, Classic and LE, through a USB dongle or the ESP32: paired from settings, back by themselves after a reboot; a host written from the Bluetooth specifications
 - Image decoding and [vector rendering](docs/svg.md) shared by every app (`sw/common`), and a [page rasterizer](docs/zcanvas.md) with [public-domain fonts](docs/fonts.md) (Hershey stroke fonts, misc-fixed) for drawing at any scale, on screen or for print
 - [Printing](docs/print.md) without drivers: to IPP Everywhere printers (as PDF or PWG raster) and PostScript lasers, or to PDF files, from any app through [one page description](docs/zpaper.md)
 - IP/ARP/ICMP/UDP/DHCP/NTP/DNS/TFTP/TCP/telnet/ssh [networking](docs/networking.md), and [servers](docs/netserve.md): SSH (password or keys), sftp and scp, telnet, and a static web server
 - A [password and screen lock](docs/security.md) (Super+L), kept with other machine settings in a power-safe [key/value store in flash](docs/kvstore.md)
 - TLS 1.3 with X.509 certificate verification -- see [tls](docs/tls.md) and [x509](docs/x509.md)
 - [Remote desktop](docs/remote_desktop.md) in a browser, with keyboard and mouse back: served by the [ESP32 link](docs/esp32link.md), or by `zerdesk` over Ethernet

#### Memory Translation Unit

Zeitlos doesn't have an MMU but instead has a single virtual address space that is remapped to a main memory address during context switches.

The Zeitlos kernel is located at `0x4000_0000` which is the beginning of main memory, and apps are loaded immediately after the kernel. However, each app executes at fixed address `0x8000_0000` which is a mirror of their actual address in the main memory. The translation base address register is set during context switches so that each app can access its own memory through `0x8000_0000`.

With the MTU, there is no need for position independent code or complicated address relocation.

### Apps

#### Core Apps

| App | Description |
|-----|-------------|
| kernel | Microkernel + kernel shell (serial console; on the monitor as the [rescue console](docs/rescue_console.md): hold ESC at boot) |
| [wm](docs/window_manager.md) | Window manager + dock, with ten workspaces (Super+1 ... Super+0); the dock is arranged by a file ([dock](docs/dock.md)); [desktop colour](docs/window_manager.md#desktop-colour) on the 45F boards (Super+F10) |
| [term](docs/terminal.md) | Terminal emulator (VT100, UTF-8, [line drawing](docs/terminal.md#line-drawing); start panel, scrollback; connects to shells and services) |
| [console](docs/console.md) | Console service |
| [repl](docs/repl.md) | App service + [Lisp interpreter (subset of R4RS Scheme)](https://github.com/machdyne/ms) |
| [text](docs/text_editor.md) | Text editor (UTF-8 and Latin-9 files, Japanese) |
| [files](docs/file_browser.md) | File browser: copy, move, rename, delete, new folder |
| [cron](docs/cron.md) | Runs programs on a schedule (daily, weekly, hourly, every N, at boot), from `/data/cron/cron.cfg` on the sdcard or from the flash key/value store with no sdcard |
| [welcome](docs/welcome_app.md) | What a new machine shows first, once: where to start, the keys and the guide; with a card, the optional first questions -- keyboard, time zone, display |
| [read](docs/read_app.md) | Markdown reader: the guide and the Scheme page are in flash as pages |
| [keyboard](docs/keyboard_app.md) | On-screen keyboard: opens by itself when a window wants text and there is no keyboard -- a touch screen, or a mouse alone ([touch](docs/touch.md)) |

##### Core drivers

Also core: driver processes, started at boot, preempted like any other program,
and started again by the kernel if they crash
([userspace drivers](docs/userspace_drivers.md)).

| Driver | Description |
|-----|-------------|
| [fs](docs/fs_driver.md) | Filesystem: FatFs, the sdcard, USB sticks at `/usb`, the RAM disk (`/ram`, `/tmp`), NFS at `/nfs` (read-only, through net), the flash underlay, and programs loaded from the card |
| [usb](docs/usb_driver.md) | USB host: hubs, keyboard and mouse setup, mass storage, USB ethernet and USB serial |
| [net](docs/networking.md) | Networking: Ethernet (RMII, SPI, USB or the ESP32 link), IP, TCP, DNS, DHCP, NTP, TFTP, telnet, SSH and a read-only [NFS](docs/nfs.md) client (`/nfs`) |

The drivers and core apps are written to flash with the kernel, so a
board boots to a desktop with no sdcard ([core apps in flash](#core-apps-in-flash)).

#### Shells

`repl` is a core app, in flash; `posix` and `basic` are on the sdcard. A `term` window starts `repl` or `posix` when you press its REPL or POSIX button, and connects to it (or to a remote system).

| App | Description |
|-----|-------------|
| [repl](docs/repl.md) | Scheme (see Core Apps) |
| [posix](docs/posix.md) | POSIX compatibility layer |
| [basic](docs/basic_app.md) | A BASIC computer ([Machdyne BASIC](https://github.com/machdyne/basic)): a 320x240 screen of its own, in a window or full screen, and a port (`basic0`) a `term` can connect to |

#### Windowed Apps

`text`, `files`, `read` and `keyboard` are core apps (above).

| App | Description |
|-----|-------------|
| [sheet](docs/sheet_app.md) | Spreadsheet |
| [slide](docs/slide_app.md) | Cards, slides and pages: shapes, text in public-domain fonts, pictures, full-screen shows, printing; buttons and fields, and [scripts](docs/slide_scripting.md) in Scheme -- decks that are apps |
| [print](docs/print.md) | Printing: driverless IPP (PDF or PWG raster) or PostScript on port 9100, and PDF or PostScript files |
| [web](docs/web_app.md) | Web browser: HTTP/1.1 and TLS 1.3, gzip, in-place images and SVG; [Gopher and Gemini](docs/gopher_gemini.md) |
| [learn](docs/learn.md) | Offline courses |
| [bench](docs/bench.md) | Virtual parts -- I/O expanders, LEDs, buttons, lamps -- on I2C buses, from a netlist, shown live; with [ls99](docs/ls99.md) virtual Zwölf modules |
| [hex](docs/hex_editor.md) | Hex editor for files of unlimited size |
| [draw](docs/draw_app.md) | MacPaint-inspired drawing app |
| [pix](docs/pix_app.md) | Pixel editor: sprite sheets and pictures in up to 256 colours, animation, dock icons, fonts, the mouse pointer; brings in PNG, GIF, BMP and JPEG |
| [convert](docs/convert.md) | Documents (Word, OpenDocument, RTF, HTML; EPUB read) and tables (Excel, OpenDocument, CSV) to and from what text and sheet use, and zip, tar and gz archives unpacked; double-click such a file in files |
| [view](docs/view_app.md) | Image viewer: BMP, PNM, GIF, JPEG, [PNG](docs/png.md) and [SVG](docs/svg.md) |
| [calc](docs/calc_app.md) | Calculator |
| [info](docs/info_app.md) | System info |
| [checkup](docs/checkup.md) | Tests this machine -- memory, the flash store, the TRNG, the clock, the card, the RAM disk, the network, crashes -- and saves the report where you choose |
| [clock](docs/clock_app.md) | Analog and digital clock |
| [cal](docs/cal_app.md) | Month calendar |
| [settings](docs/settings_app.md) | System settings -- display colour, desktop colour themes, time zone, password, Bluetooth; editor for [`/sys/zeitlos.cfg`](docs/config.md) |
| [bt](docs/bluetooth.md) | Bluetooth keyboards and mice, Classic and LE: pairing, reconnecting, the HID host; with a USB dongle (through `usbx`, the USB driver with the dongle transport) or the ESP32 (through `netx`) |
| [automate](docs/automate.md) | Plays scripted, narrated, captioned [demos](docs/demo.md) -- short, long and in-store |
| [ask](docs/ask_app.md) | Local dataset search |
| [play](docs/play_app.md) | WAV/AU/RAW audio file player |
| [track](docs/track_app.md) | MOD audio file player |
| [midi](docs/midi_app.md) | General MIDI file player |
| [mmod](docs/mmod.md) | [MMOD](https://github.com/machdyne/mmod) reader/writer |
| [irc](docs/irc_app.md) | IRC client: channels and private conversations, mentions, timestamps |
| [cryptobench](docs/cryptobench.md) | Times the cryptography the BBS and federation use, on this machine |
| [mesh](docs/mesh_app.md) | Meshtastic LoRa client |
| [logic](docs/logic_app.md) | Logic analyzer (under development) |
| [gpu3d](docs/gpu3d_app.md) | Spinning 3D cube demo + STL viewer |
| [gldemo](docs/gldemo_app.md) | zgl's demo: a lit, shaded sphere and cube, depth-tested, in a window or full screen |

#### Games

| App | Description |
|-----|-------------|
| [chess](docs/chess_app.md) | Chess, with a [built-in engine](docs/chess_engine.md) |
| [mahjong](docs/mahjong_app.md) | Mahjong solitaire: stacked tiles in depth, four layouts and your own, every deal winnable; 64 colours full screen |
| [billiards](docs/billiards_app.md) | Pool, snooker and carom from above, on [realistic physics](docs/billiards_physics.md): spin, swerve, throw, rattling pockets; [WPA](docs/billiards_rules.md) 8-ball and 9-ball against [the computer](docs/billiards_ai.md) or a friend, one rack or a match |
| [chip8](docs/chip8_app.md) | CHIP-8 game emulator |
| [mausrun](docs/mausrun.md) | Maus Run: a side-scrolling platformer for children -- eight levels in four themes, cheese, stars, cats |
| [mausrun3d](docs/mausrun3d.md) | Port of Maus Run to the T2 3D engine |
| [planedemo](docs/planedemo.md) | A one-minute demoscene film about Zeitlos: 256 colours, eight voices, a clock, a storm, a donut, a tunnel, a mouse |
| [space3d](docs/space3d_app.md) | First-person 3D space shooter game |
| [snake](docs/snake_app.md) | The classic snake game: four ways to play, two players, 16 colours full screen |
| [blocks](docs/blocks_app.md) | Falling blocks: endless, 40 lines against the clock, 3 minutes for points |
| [bricks](docs/bricks_app.md) | Break the wall with a paddle and a ball: twelve rounds, capsules, mouse or keys |
| [kidgames](docs/kidgames_app.md) | Educational games for kids |
| [casino](docs/casino.md) | The front desk: bankroll, loans, and it launches the five below |
| [blackjack](docs/blackjack.md) | 6 decks, S17, 3:2, with a basic-strategy hint |
| [craps](docs/craps.md) | The whole felt, including the free odds -- the only bet in a casino with no house edge |
| [poker](docs/poker_app.md) | Hold'em, draw and stud against 1-7 opponents, with a [built-in engine](docs/poker_engine.md) |
| [roulette](docs/roulette.md) | American and European wheels, with an animated spin |
| [slots](docs/slots.md) | Three reels, five paylines, an exactly-computed 94.641% return |

#### Other Apps

| App | Description |
|-----|-------------|
| [netserve](docs/netserve.md) | Network servers: SSH (password or [keys](docs/netserve.md#ssh-keys)), [sftp and scp](docs/netserve.md#copying-files-sftp-and-scp) to copy files to and from any PC, telnet, HTTP (static files), echo; several ports per service, and [`noauth`](docs/netserve.md#noauth) ports for apps with their own logins |
| [zerdesk](docs/remote_desktop.md) | Remote desktop over Ethernet: the same page as the ESP32 path. Started by hand, `run zerdesk`; it does not start by itself |
| [bbs](docs/bbs.md) | Bulletin board system over telnet, SSH and `port bbs0`: forums, private mail, a new-scan, bulletins, sysop tools; also runs on Linux ([bbs_linux](docs/bbs_linux.md)) |
| [fed](docs/fed.md) | Zeitlos Federation Protocol service |
| [serial](docs/uart1.md) | Serial port service |
| [zlink](docs/zlink_app.md) | Two machines over a couple of GPIO wires -- or, experimentally, two Mozarts over their DS ports at up to 100 Mbit/s: copy files both ways, and a shell on the other machine (`port zlink0`) |
| [tts](docs/tts.md) | Text-to-speech service (Super+S to turn speech on) |
| [jfont](docs/text_encoding.md#japanese) | Japanese font service: holds the font once for every app (`system.font.japanese: yes`) |
| [zcc](docs/zcc.md) | C compiler |
| [zfpga](docs/zfpga.md) | FPGA toolchain (synthesis, place-and-route, bitstream packing) |
| vi | Port of the [nextvi](https://github.com/kyx0r/nextvi) terminal text editor |
| [zetta](docs/zetta.md) | Small full-screen terminal editor for prose, in the manner of nano |
| [i2c](docs/i2c_app.md) | I2C from the posix shell, on a PMOD port or a bench bus |
| [backup](docs/backup.md) | Dated backups of your files on a USB stick (or a card in a reader), and any version of any file back: `backup`, `backup history /home/book.txt`, `backup restore ...`, a window, and watch (each save in a folder backed up 10 s after); nothing on the card is written, and a power cut cannot cost a backup |
| [update](docs/update.md) | Brings the card up to date with a newer release over the network, keeping what is yours: `update v0.0.7 -t tftp <server>` |
| [sechs](docs/sechs_app.md) | Sechs modules (Zwölf LS10, LS11) on a PMOD port, from the posix shell |

### Boards

Zeitlos will initially support ECP5, Artix-7, GateMate FPGAs.

The following boards are fully supported:

 - [Machdyne Obst](https://github.com/machdyne/obst) (see [DFU upgrade docs](docs/dfu_upgrade.md))
 - [Machdyne Lakritz](https://github.com/machdyne/lakritz) (see [DFU upgrade docs](docs/dfu_upgrade.md))
 - [Machdyne Mozart](https://github.com/machdyne/mozart) / [ML1](https://github.com/machdyne/sechzig)
 - [Machdyne Mozart](https://github.com/machdyne/mozart) / [ML2](https://github.com/machdyne/sechzig)
 - [Machdyne Sergei](https://github.com/machdyne/sergei) / [ML1](https://github.com/machdyne/sechzig)
 - [Machdyne Sergei](https://github.com/machdyne/sergei) / [ML2](https://github.com/machdyne/sechzig)
 - [Radiona ULX3S](https://radiona.org/ulx3s/) (85F tested, see [docs/ulx3s.md](docs/ulx3s.md))
 - (more soon)

Packed utilisation and routed clocks for every board that builds:
[docs/boards.md](docs/boards.md).

The following boards are currently partially supported or untested:

 - [Machdyne Konfekt](https://github.com/machdyne/konfekt) (builds and meets timing; untested on hardware)
 - [Machdyne Minze](https://github.com/machdyne/minze) (builds and meets timing; untested on hardware)
 - [Machdyne Schoko](https://github.com/machdyne/schoko) (builds and meets timing; untested on hardware)
 - [Machdyne Noir](https://github.com/machdyne/noir) (DDR3; builds and meets timing; untested on hardware)
 - [Machdyne Klinge](https://github.com/machdyne/klinge) (DDR3, headless; first ethernet port and first microSD slot only; untested on hardware)
 - Machdyne Mozart ML0 and Sergei ML0 (the [Sechzig](https://github.com/machdyne/sechzig) ML0 module, 25F; builds and meets timing, tightly; untested on hardware)
 - [Machdyne Kirsch](https://github.com/machdyne/kirsch)
 - [Machdyne Mozart](https://github.com/machdyne/mozart) / [MX1](https://github.com/machdyne/sechzig)
 - [Machdyne Sergei](https://github.com/machdyne/sergei) / [MX1](https://github.com/machdyne/sechzig)
 - [Machdyne Kölsch](https://github.com/machdyne/kolsch)
 - [Machdyne Lebkuchen](https://github.com/machdyne/lebkuchen)

**If you have an unsupported board and want to try Zeitlos, please open an issue.**

#### Minimum Hardware Requirements

 - ECP5 LFE5U-12F (25K LUTs with open-source tools) or above
 - 1MB of main memory (a 1MB board runs the small build of the core
   apps, without touch; 8MB or more gets the rest --
   [flash_apps.md](docs/flash_apps.md), "Two sizes of machine")
 - 2MB of NOR flash

## Usage

**An sdcard is optional.** The core drivers (`fs`, `usb`, `net`) and
core apps (`wm`, `term`, `console`, `repl`, `text`, `files`, `cron`, `welcome`, `read` and `keyboard`)
are programmed into flash alongside the kernel, so a freshly flashed
board boots straight to the graphical desktop with nothing else
attached -- with an editor, a file browser, Scheme, USB sticks and the
network. `posix` comes from the card;
without one, `term` still reaches telnet, ssh and serial through its
Open bar (type on its welcome panel). The function keys mean the same
in every app ([docs/keys.md](docs/keys.md)). See
[Core apps in flash](#core-apps-in-flash) below.

**A new machine introduces itself, once.** The first time a board
boots, [`welcome`](docs/welcome_app.md) shows what the computer is,
where to start and the guide. From a freshly written card it then
offers to set the keyboard layout, the time zone and the display colour
-- each optional, and Skip leaves everything as it is. It does not open
by itself again, and an update never brings it back. What the machine
opens with after that is one line: `system.start: text`
([config.md](docs/config.md)).

### Quick start: prebuilt images

Each [release](https://github.com/machdyne/zeitlos/releases/latest)
ships one image per supported board, containing the gateware,
kernel and core apps. Flash it and the board boots to a desktop
— nothing to build.

Pick the image matching your hardware, for example a Lakritz with a
GPIO PMOD:

```
$ curl -LO https://github.com/machdyne/zeitlos/releases/latest/download/zeitlos-lakritz_gpio.img
$ openFPGALoader -c dirtyJtag -f -o 0 zeitlos-lakritz_gpio.img
or
$ sudo dfu-util -a 0 -D zeitlos-lakritz_gpio-dfu.bin
```

Adjust `-c` to match your programming cable. The release page and the
`README.txt` shipped with it list every available image and its exact
flashing command.

Optionally add an sdcard for the additional apps, the documentation and
storage:

```
$ curl -LO https://github.com/machdyne/zeitlos/releases/latest/download/zeitlos.img.gz
$ gzip -dc zeitlos.img.gz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
```

Replace `/dev/sdX` with your sdcard's device node (check with `lsblk`
first — writing to the wrong device will destroy its contents).

If there's no image for your board, build from source below and please
open an issue.

### Connecting to the console

With a USB-UART PMOD:

```
$ minicom -o -D /dev/ttyUSB0 -b 1000000
```

On Obst and Lakritz (and always on Konfekt, Minze, Schoko, Noir and Klinge) the console can instead be a USB CDC-ACM device on
the board's own USB-C socket, freeing the PMOD connector entirely and
removing the need for a USB-UART adapter at all — see
[docs/usb\_cdc.md](docs/usb_cdc.md). There the baud rate is ignored:

```
$ minicom -o -D /dev/ttyACM0
```

**Use `-o`.** Without it minicom sends a modem init string when it
opens the port, which the BIOS reads as a keypress and which cancels
autoboot. On a USB-CDC console that happens on every single boot,
because the console blocks until a terminal opens the port and opening
the port is exactly when the greeting is sent.

Linux users should also install the udev rule, which stops
ModemManager doing the same thing with AT probes and gives the console
a stable name:

```
$ sudo cp tools/70-zeitlos.rules /etc/udev/rules.d/
$ sudo udevadm control --reload-rules
$ minicom -o -D /dev/zeitlos
```

### Without a board

The emulator in `sim/sys` runs the real BIOS, kernel and apps from a
release's `zeitlos-sim.img` and one of its card images, in a window
with your keyboard and mouse -- or, built for WebAssembly, in a web
page ([docs/zsys.md](docs/zsys.md)):

```
$ make -C sim/sys                    # with SDL2 (libsdl2-dev) for the window
$ sim/sys/zsys --flash zeitlos-sim.img --sd zeitlos.img --window
```

### Building from source

1. Build and flash the system:

Building Zeitlos requires FPGA tools (Yosys, nextpnr, and a bitstream
packer for your FPGA family) and a RISC-V toolchain. Most of these are
available as Debian/Ubuntu packages:

```
$ sudo apt install yosys nextpnr-ecp5 fpga-trellis fpga-trellis-database \
                   openfpgaloader
```

The RISC-V compiler is the one piece not to take from apt: Zeitlos is
built against newlib, and Ubuntu's `gcc-riscv64-unknown-elf` ships no C
library at all. Use the [xPack prebuilt
toolchain](https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases)
(GCC + binutils + newlib, no building required) and set `RISCV_PREFIX`
in `sw/common/arch.mk` to point at it.

See [docs/toolchain.md](docs/toolchain.md) for current upstream
versions, the OSS CAD Suite bundle, GateMate boards, and the trade-offs
between the RISC-V toolchain options.

Note that Zeitlos now builds `rv32im` (hardware multiply and divide) --
see [docs/muldiv.md](docs/muldiv.md). Gateware and software must be
flashed together.

```
$ git clone https://github.com/machdyne/zeitlos
$ cd zeitlos
$ git submodule update --init --recursive
$ make BOARD=lakritz CABLE=dirtyJtag flash
```

The above command builds the SOC, BIOS, OS and apps, then writes the
gateware, kernel and core apps to flash. (A board with more than 2 MB
of flash can also have a [jumploader](docs/zboot.md), with `JUMP=1`;
none does by default.)

The BIOS will automatically boot the kernel if no keys are pressed, and
the kernel starts `fs`, `usb`, `wm`, `net` and `console` automatically
-- you'll land straight in the graphical desktop. See [`docs/welcome.md`](docs/welcome.md)
for how to use it from there.

**The mouse pointer tells you when it's ready.** It is a **Z** while
the system is still starting up and an **X** once it isn't. The dock
won't launch anything while the Z is showing -- `term` connects to
`repl` the moment it starts, and launching it too early gives you a
blank window rather than a terminal. Wait for the X. See
[`docs/socctl.md`](docs/socctl.md).

2. Optionally, add an sdcard:

An sdcard is only needed for storing files that outlive a reboot and
for apps beyond the core ones. To build one from the tree you just compiled:

```
$ release/zrelease sdcard
$ gzip -dc images/zeitlos.img.gz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
```

`tools/mkfatimg.sh` does the same thing and is kept for habit. To write
a prebuilt image instead, see
[Quick start](#quick-start-prebuilt-images) above.

### Core apps in flash

The core drivers and apps are written to flash as part of a normal
`make flash`, immediately after the kernel. `fs` always runs from
flash, since nothing can read the card before it does; for everything
else a copy on the card wins. They are an *underlay*
beneath the filesystem, not a separate namespace: there is still exactly
one name for `term`, and `run term` behaves identically whether it came
from flash or from a card.

The rule is one line:

> if `/apps` on the card has it, use that; otherwise use the flash copy.

A file on the card wins, because the only way it got there was somebody
deliberately putting it there — which is what makes `xf apps/wm` work
as a single-app hot-swap during development, with no version scheme or
timestamps involved. `ls` lists the flash copies in a separate section,
skipping any that `/apps` is shadowing, so what you see is what `run`
would actually launch. What goes where on the card is
[docs/layout.md](docs/layout.md).

For iterating on the OS itself, `make dev-flash` rebuilds and reflashes
the kernel and core apps -- as one image, since they share a flash
erase block -- without touching the gateware:

```
$ make clean && make BOARD=obst dev-flash
```

See [`docs/flash_apps.md`](docs/flash_apps.md) for the archive format
and the design reasoning.

For iterating on one app, nothing needs cleaning or flashing: build that
app alone and fetch it over the network.

```
$ make app-tftp APP=learn                  # builds sw/apps/learn, copies it to the TFTP root
> tget 192.168.1.100 release/dev/learn /apps/learn
> run learn
```

`make app APP=<name>` only builds. Both refuse, and say to use
`dev-flash`, when the interface between flash and the card has
changed (docs/update.md, "ABI"). When the data that goes with an app
changed too (a course pack, docs), `release/zrelease tftp` and then
`update` on the board write only the files that changed.

## Developers

### Documentation

The [Timeless Computing](docs/tc.md) book is in `docs/tc.md`. The rest of the `docs` directory documents the implementation; [docs/readme.md](docs/readme.md) indexes it by subject.

### Hardware map

`make hwmap` draws the SoC from `rtl/sysctl.v` into `output/docs/hwmap.pdf` (plus PNG and SVG), showing every optional feature with the define that includes it, and checks the RTL for define combinations that would not build or would hang the bus. See [docs/hwmap.md](docs/hwmap.md).

### Releases

Prebuilt images are built and published by `release/zrelease`, which
builds one image per board/PMOD combination, assembles it, checks it and
uploads it. See [docs/releases.md](docs/releases.md).

### LLM-generated code

This project makes use of LLMs for code and documentation.

## License

The contents of this repo are released under the [Lone Dynamics Open License](LICENSE.md) with the following exceptions:

- rtl/cpu/picorv32 uses the ISC license.
- rtl/mem/sdram\_kianv uses the Apache 2.0 license.
- rtl/ext/usb\_hid\_host uses the Apache 2.0 license.
- rtl/ext/usb\_cdc uses the MIT license.
- sw/apps/fs/fatfs uses a BSD compatible license.
- sw/common/zkbd\_layouts.c (keyboard layout data generated from [xkeyboard-config](https://gitlab.freedesktop.org/xkeyboard-config/xkeyboard-config)) uses X11/MIT-style licenses; see sw/common/zkbd\_layouts.LICENSE.
- sw/data/font: the BDF fonts (Markus Kuhn's misc-fixed ucs-fonts) and jp12.zfn (converted from the Shinonome fonts) are in the public domain.
- sw/data/ark uses Creative Commons Attribution-ShareAlike 4.0 International License (CC BY-SA) and the GNU Free Documentation License (GFDL).
- sw/ext/nextvi uses an ISC license.
- sw/ext/monocypher is dual-licensed under the 2-clause BSD license and CC0 1.0 (public domain), at your choice; see sw/ext/monocypher/LICENCE.md.
- sw/ext/mlkem (the pq-crystals ML-KEM reference) is public domain (CC0 1.0) or Apache 2.0, at your choice; its Keccak code is public domain.
- sw/ext/mldsa (the pq-crystals ML-DSA/Dilithium reference) is public domain (CC0 1.0) or Apache 2.0, at your choice; its Keccak code is public domain.
- sw/ext/slhdsa (slhdsa-c, SLH-DSA) uses the Apache 2.0, ISC or MIT license, at your choice; see sw/ext/slhdsa/LICENSE.
- sw/ext/xz (XZ Embedded, the .xz decompressor) uses the BSD Zero Clause License (0BSD); see sw/ext/xz/COPYING.
- sw/apps/zfpga/ext/prjtrellis-db (the Project Trellis ECP5 database) uses the CC0 1.0 license.
- sw/apps/zfpga/ext/nextpnr-base (baseline data extracted from nextpnr) uses the ISC license.
