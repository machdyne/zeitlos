# Zeitlos documentation

The book is **[Timeless Computing](tc.md)**: an introduction to
computing, FPGAs and the idea of a timeless computer, and the frame for
everything below. [Philosophy](philosophy.md) says what that means for
Zeitlos: the values decisions about the system are weighed against.

The rest of this directory documents the implementation, one file per
subsystem or app, grouped below by subject. To use the system, start
with [welcome](welcome.md); to program it, [kernel](kernel.md) and
[app runtime](app_runtime.md).

## Getting started

| Document | Subject |
|---|---|
| [welcome](welcome.md) | First steps on the desktop, hotkeys |
| [toolchain](toolchain.md) | FPGA tools and the RISC-V compiler |
| [build](build.md) | How apps are built: `sw/common/app.mk` |
| [sim\_parity](sim_parity.md) | Plan: the whole system in the simulator, on a host and in a browser |
| [zsys](zsys.md) | `sim/sys`: the SoC emulated -- the real BIOS, kernel and apps, a card image, keyboard and mouse, in a window or a web page (`zrelease web`) |
| [boards](boards.md) | Utilisation and timing per board |
| [ulx3s](ulx3s.md) | Radiona ULX3S notes |
| [lebkuchen](lebkuchen.md) | Machdyne Lebkuchen (GateMate, RP2040 supervisor): port in progress |
| [releases](releases.md) | Prebuilt images and `release/zrelease` |
| [zconfig](zconfig.md) | `make config`: the system configurator, with LUT and block-RAM estimates |
| [update](update.md) | Bringing a card up to date over the network: sets, signed releases, the ABI check |
| [freeze](freeze.md) | 1.0: freezing the interfaces -- what is frozen, the rules after, what to fix first (a plan) |
| [ci](ci.md) | What GitHub checks: every push, and weekly |
| [distribution](distribution.md) | Publishing releases of your own: name, URL, signing keys |
| [dfu\_upgrade](dfu_upgrade.md) | Upgrading the DFU bootloader |
| [config](config.md) | `/sys/zeitlos.cfg` |

## SOC: CPU, memory and bus

| Document | Subject |
|---|---|
| [hwmap](hwmap.md) | The hardware map, drawn from RTL |
| [csrs](csrs.md) | Capability CSRs |
| [socctl](socctl.md) | SOC control register |
| [zeitlos32](zeitlos32.md) | The in-house RV32IM core |
| [muldiv](muldiv.md) | Hardware multiply and divide |
| [icache](icache.md) | Instruction cache |
| [dcache](dcache.md) | Unified I+D cache, write buffer, SDRAM bursts |
| [dma](dma.md) | The DMA controller: SD card and network transfers without the CPU |
| [mpu](mpu.md) | Memory protection and crash reports |
| [ddr3](ddr3.md) | DDR3 main memory (Mozart ML2, Sergei ML2) |
| [ddr3-design](ddr3-design.md) | DDR3 datapath, second attempt |
| [ddr3-bringup](ddr3-bringup.md) | DDR3 bring-up log |
| [ddr3-status](ddr3-status.md) | DDR3 status log |
| [spiflash](spiflash.md) | The flash controller |
| [zboot](zboot.md) | Multiboot, PROGRAMN and the flash layout |
| [boot](boot.md) | Boot sequence and memory budget |
| [probe](probe.md) | Built-in logic probe |
| [trng](trng.md) | Ring-oscillator TRNG |
| [montmul](montmul.md) | Montgomery multiplier |
| [crypto\_hw\_options](crypto_hw_options.md) | Crypto acceleration options |
| [crypto\_perf](crypto_perf.md) | Where TLS time goes |
| [rtc](rtc.md) | RTC and time sync |

## SOC: video, audio and I/O

| Document | Subject |
|---|---|
| [gpu\_blitter](gpu_blitter.md) | Blitter developer guide |
| [gpu\_raster](gpu_raster.md) | Line rasterizer developer guide |
| [game\_mode](game_mode.md) | 320x240 viewport |
| [color](color.md) | Colour: game-mode bitplanes and a palette (16 colours; 64 or 256 with `GAME_PLANES`), the colour window, desktop colour and its themes |
| [composite](composite.md) | Composite NTSC/PAL output |
| [audio](audio.md) | Hardware mixer and outputs |
| [ddmi_audio](ddmi_audio.md) | Sound and display info over the DDMI connector (in progress) |
| [uart](uart.md) | UART0 |
| [uart1](uart1.md) | Second UART and the `serial` service |
| [usb\_cdc](usb_cdc.md) | USB CDC-ACM console |
| [usb\_dev](usb_dev.md) | The USB-C socket as a USB device: console, network, and the SD card on the PC (`share`) |
| [usb\_host](usb_host.md) | USB host controller |
| [usb\_ethernet](usb_ethernet.md) | USB CDC-ECM ethernet |
| [bluetooth](bluetooth.md) | Bluetooth keyboards and mice, Classic and LE, through a USB dongle or the ULX3S's / Kabellos's ESP32: pairing from the settings page or `bt pair`, reconnecting, Realtek dongle firmware, `bt trace` |
| [netx](netx.md) | The full net, on the card: every interface at once, routing, a gateway, a firewall |
| [netsettings](netsettings.md) | Network settings: netx's ports, gateway and firewall |
| [xlink](xlink.md) | The network and the card on the carrier's USB (Sergei, Mozart) |
| [gamepad](gamepad.md) | Gamepads |
| [gpio](gpio.md) | GPIO on PMOD ports, stream engines (zlink, SPI, UART, raw on any pin), and the optional I2C slave |
| [zlink](zlink.md) | Linking two machines over a couple of wires: tiers, wiring, speeds, and experimental fast zlink over Mozart's DS port |
| [zlink\_app](zlink_app.md) | `zlink`: files and a shell between two machines over that link |
| [i2c](i2c.md) | Bit-banged I2C |
| [sechs\_app](sechs_app.md) | `sechs`: Sechs modules on a PMOD |
| [i2c\_app](i2c_app.md) | `i2c`: I2C from the shell, on a PMOD or a bench bus |
| [bench](bench.md) | `bench`: virtual parts on I2C buses, from netlists |
| [ls99](ls99.md) | `ls99`: virtual Zwölf modules running BASIC, on the bench |
| [spi](spi.md) | SPI |
| [sdcard](sdcard.md) | SD card performance |
| [esp32link](esp32link.md) | ESP32 network link |
| [kabellos](kabellos.md) | Kabellos ESP32-C3 WiFi PMOD: target, firmware, flashing |
| [katze](katze.md) | Katze RMII ethernet PMOD |

## Kernel and OS services

| Document | Subject |
|---|---|
| [kernel](kernel.md) | Processes, scheduler, memory, syscalls |
| [userspace\_drivers](userspace_drivers.md) | Drivers as processes: status, how they start and restart, open issues, then the design and the log |
| [fs\_driver](fs_driver.md) | The filesystem as a driver: `fs`, its protocol and client |
| [usb\_driver](usb_driver.md) | USB as a driver: `usb`, its protocol, the ethernet rings, drivers past the flash |
| [posix\_io](posix_io.md) | libc `open()`/`fopen()` over `fs`, for apps built with `POSIX_IO = 1` |
| [net\_throughput](net_throughput.md) | Network throughput: where the time goes, and the plan past 50KB/s |
| [app\_runtime](app_runtime.md) | The app side of the syscall boundary |
| [executables](executables.md) | The ZEXE format and loading |
| [flash\_apps](flash_apps.md) | Core apps in flash |
| [messaging](messaging.md) | Objects and mailboxes |
| [ports](ports.md) | Connections built on messaging |
| [connections](connections.md) | Connecting apps to services |
| [layout](layout.md) | What goes where on the card: `/apps`, `/data`, `/home` ... |
| [filesystem](filesystem.md) | FatFs, the syscall API and concurrency |
| [ramdisk](ramdisk.md) | The RAM disk (`/ram`) |
| [kvstore](kvstore.md) | Flash key/value store |
| [security](security.md) | Password and screen lock |
| [console](console.md) | The console service |
| [rescue\_console](rescue_console.md) | The kernel shell on the monitor and USB keyboard, when the desktop is gone |
| [cron](cron.md) | Scheduled programs |
| [backup](backup.md) | Dated backups of your files on a second drive, and getting any version back: a command, a window, and watch (each save backed up on its own while the window is open) |
| [screen](screen.md) | The screen's size: ask for it, never assume 640x480 |
| [screen\_modes](screen_modes.md) | Resolutions: 640x480 to 1280x720, Ctrl+Super+Esc and Settings, kept only if you say so |
| [user\_input](user_input.md) | Keyboard and mouse |
| [keyboard\_layouts](keyboard_layouts.md) | 22 layouts and Japanese input |
| [line\_editing](line_editing.md) | Shared line editor |
| [text\_encoding](text_encoding.md) | UTF-8, Latin-9 and the fonts |
| [i18n](i18n.md) | Languages: translating programs, catalogs, `system.language` |
| [fonts](fonts.md) | Public-domain fonts for pages: Hershey stroke fonts, misc-fixed |
| [tts](tts.md) | Speech |
| [tts\_data](tts_data.md) | Speech data: `tools/speech` |
| [captions](captions.md) | System-wide captions |

## Graphics and the desktop

| Document | Subject |
|---|---|
| [window\_manager](window_manager.md) | `wm` developer guide |
| [dock](dock.md) | the dock's files: `wm.cfg` (what it shows) and `dock.zic` (its icons) |
| [cursor](cursor.md) | the hardware pointer: its four shapes, the large pair, Super+M, a cursor file of your own |
| [responsive](responsive.md) | Staying responsive: long work in slices, progress, instant stop; `zco` coroutines, `zimgjob` |
| [widgets](widgets.md) | Widgets and dialogs |
| [libz](libz.md) | Runtime for zcc-compiled programs |
| [png](png.md) | PNG decoding |
| [svg](svg.md) | SVG rendering |
| [zv](zv.md) | ZV, the Zeitlos Video Format: the codec, `zvenc`, the Linux player, `zvbench` |
| [zcanvas](zcanvas.md) | Drawing pages: fills, strokes, patterns, images, bands; page shapes |
| [zpaper](zpaper.md) | Pages for printing: described by an app, played back by the print service |
| [remote\_desktop](remote_desktop.md) | Remote desktop in a browser: the ESP32 link, or `zerdesk` over Ethernet |

## Networking

| Document | Subject |
|---|---|
| [networking](networking.md) | The `net` service: IP, TCP, drivers |
| [nfs](nfs.md) | A PC directory, read-only, at `/nfs` |
| [netserve](netserve.md) | SSH, telnet and HTTP servers |
| [bbs](bbs.md) | The BBS and `fed` federation: plan, progress, running it |
| [fed](fed.md) | zfed, federation between BBS nodes: the protocol spec |
| [keccak\_hw](keccak_hw.md) | The Keccak-f[1600] block (optional) |
| [mlkem](mlkem.md) | ML-KEM-768 (FIPS 203): post-quantum key encapsulation |
| [zjson](zjson.md) | A strict JSON parser: zfed's subset |
| [z25519](z25519.md) | X25519 and Ed25519 checks on the montmul block |
| [sha256\_hw](sha256_hw.md) | The SHA-256 block, and how software shares it |
| [chacha](chacha.md) | ChaCha20, and the CPU's rotate instructions (`CPU_ROT`) |
| [cryptobench](cryptobench.md) | What the cryptography costs on this machine |
| [bbs\_linux](bbs_linux.md) | The BBS as a Linux server: telnet, SSH via OpenSSH, systemd |
| [bbs\_deploy](bbs_deploy.md) | A BBS and its fed node on a Linux cloud server |
| [ssh](ssh.md) | SSH client and server |
| [tls](tls.md) | TLS 1.3 |
| [tls\_resumption](tls_resumption.md) | Keep-alive and session resumption |
| [x509](x509.md) | Certificate parsing |
| [http](http.md) | HTTP and the fetch service |
| [html\_layout](html_layout.md) | HTML parsing and layout |
| [gopher\_gemini](gopher_gemini.md) | Gopher and Gemini in `web` |

## Shells and languages

| Document | Subject |
|---|---|
| [terminal](terminal.md) | `term` |
| [posix](posix.md) | POSIX userland |
| [repl](repl.md) | Programming in Scheme: `repl`, its apps and examples |
| [scheme](scheme.md) | Scheme in `repl` |
| [scheme\_api](scheme_api.md) | The Scheme API: adding procedures |
| [zapi](zapi.md) | Every Scheme procedure in `repl` (generated) |
| [basic\_app](basic_app.md) | `basic`: the BASIC computer |
| [editor](editor.md) | `te` in `repl` |
| [zetta](zetta.md) | `zetta`: full-screen editor for prose in a terminal |
| [zcc](zcc.md) | The C compiler |
| [zcc\_bringup](zcc_bringup.md) | Testing zcc on hardware |
| [zfpga](zfpga.md) | FPGA toolchain on the machine itself |
| [zfpga-formats](zfpga-formats.md) | zfpga file formats |
| [zfpga-test](zfpga-test.md) | zfpga's first board test |

## Apps

| Document | Subject |
|---|---|
| [file\_browser](file_browser.md) | `files`: browse, find, copy, move, delete |
| [zwalk](zwalk.md) | find, copy and delete a folder tree a step at a time, stoppable at once |
| [text\_editor](text_editor.md) | `text` |
| [sheet\_app](sheet_app.md) | `sheet` |
| [slide\_app](slide_app.md) | `slide`: cards, slides and pages |
| [slide\_scripting](slide_scripting.md) | `slide`'s controls run Scheme: scripts, timers, the message box, example decks |
| [print](print.md) | `print`: printing over IPP or to port 9100, PDF and PostScript files |
| [convert](convert.md) | `convert`: documents, tables, archives; folders into zip or tar |
| [app\_kinds](app_kinds.md) | desktop, screen and full-screen apps: what each kind is and which apps are which |
| [app\_help](app_help.md) | F1: a help box in every app, with a button to these docs |
| [keys](keys.md) | Function keys: the same meaning in every app (F1 help ... F11 full screen, F12 app home) |
| [web\_app](web_app.md) | `web` |
| [read\_app](read_app.md) | `read` |
| [hex\_editor](hex_editor.md) | `hex` |
| [view\_app](view_app.md) | `view` |
| [calc\_app](calc_app.md) | `calc` |
| [info\_app](info_app.md) | `info` |
| [checkup](checkup.md) | `checkup`: tests this machine, and saves the report |
| [report](report.md) | `report`, at the kernel shell: the last crash and the log, to the RAM disk |
| [clock\_app](clock_app.md) | `clock` |
| [cal\_app](cal_app.md) | `cal` |
| [settings\_app](settings_app.md) | `settings` |
| [welcome\_app](welcome_app.md) | `welcome`: what a new machine shows first, and its first questions |
| [keyboard\_app](keyboard_app.md) | `keyboard` |
| [touch](touch.md) | Touch screens, pen tablets, and a machine with no keyboard |
| [ask\_app](ask_app.md) | `ask` |
| [learn](learn.md) | `learn`: a school on the machine (design) |
| [learn\_ui](learn_ui.md) | learn's screens: the design, and what changed as built |
| [learn\_format](learn_format.md) | The course format: course.cfg, lessons, data blocks, formulas, learncheck |
| [learn\_figures](learn_figures.md) | learn's figures: Scheme in a sandbox, controls, time, colour roles, the figure library, how figures are checked |
| [learn\_bringup](learn_bringup.md) | learn on the board: what went wrong in its first course, and the rules that came out of it |
| [learn\_authoring](learn_authoring.md) | Writing courses: method, words, accuracy, review, prompts |
| [irc\_app](irc_app.md) | `irc` |
| [automate](automate.md) | `automate` |
| [demo](demo.md) | The scripted demos |
| [play\_app](play_app.md) | `play` |
| [cinema\_app](cinema_app.md) | `cinema`: films (ZV) in a window and full screen |
| [track\_app](track_app.md) | `track` |
| [midi\_app](midi_app.md) | `midi` |
| [mmod](mmod.md) | `mmod` |
| [mesh\_app](mesh_app.md) | `mesh` |
| [logic\_app](logic_app.md) | `logic` |
| [gpu3d\_app](gpu3d_app.md) | `gpu3d` |
| [gldemo\_app](gldemo_app.md) | `gldemo`: zgl's filled, lit, depth-tested demo scene (ZGL_FRAMES) |
| [pix\_app](pix_app.md) | `pix`: pixel editor for sprite sheets and pictures in up to 256 colours, animation, dock icons, fonts, the pointer; image import |
| [draw\_app](draw_app.md) | `draw`: painting in black and white |
| [zsp](zsp.md) | Sprite sheets (`.zsp`): text, up to 256 colours, each with what stands in for it on boards with fewer |

## Games

| Document | Subject |
|---|---|
| [space3d\_app](space3d_app.md) | `space3d`: space game, wireframe (16-colour dual playfield) or solid (lit, depth-tested; V) |
| [snake\_app](snake_app.md) | `snake`: the classic, one or two players, window or full screen, 16 colours |
| [blocks\_app](blocks_app.md) | `blocks`: falling blocks; endless, 40 lines, 3 minutes; the stack drops by VRAM copies |
| [bricks\_app](bricks_app.md) | `bricks`: paddle, ball and a wall of bricks; twelve rounds, capsules, mouse or keys |
| [arcade](arcade.md) | The arcade runtime: one 320x240 game screen in a window or full screen, colour or mono |
| [zgl](zgl.md) | A GL 1.0-style 3D API on the arcade runtime: wireframe on every board (Phase 0) |
| [screen\_ui](screen_ui.md) | The screen toolkit: boxes (messages, questions, a line to type into) on a screen app's own 320x240 screen |
| [sfx](sfx.md) | Game sound: effects and music on the hardware mixer |
| [chess\_app](chess_app.md) | `chess` |
| [chess\_engine](chess_engine.md) | The chess engine |
| [mahjong\_app](mahjong_app.md) | `mahjong`: mahjong solitaire, a dual app; stacked tiles in depth, layouts of your own |
| [billiards\_app](billiards_app.md) | `billiards`: pool, snooker and carom from above, a dual app; 8-ball and 9-ball against the computer or a friend, matches, practice, replay |
| [billiards\_ai](billiards_ai.md) | The computer player in `billiards`: shots found by geometry, corrected for throw, played out and valued; eight levels; what thinking costs on the board |
| [billiards\_physics](billiards_physics.md) | The physics under `billiards` (in progress): balls, cloth, cushions and pockets in fixed point; the board and the build machine compute the same shots |
| [billiards\_rules](billiards_rules.md) | The rules under `billiards`: WPA 8-ball and 9-ball judged from a shot report; calls, push outs, the choices the rules give, matches; the casebook |
| [chip8\_app](chip8_app.md) | `chip8` |
| [mausrun](mausrun.md) | `mausrun` |
| [planedemo](planedemo.md) | `planedemo`: a one-minute demo in 256 colours and eight voices; planes as layers |
| [kidgames\_app](kidgames_app.md) | `kidgames` |
| [casino](casino.md) | The casino apps, overview |
| [casino\_app](casino_app.md) | `casino`, the front desk |
| [casino\_bank](casino_bank.md) | Shared casino code |
| [blackjack](blackjack.md) | `blackjack` |
| [craps](craps.md) | `craps` |
| [poker\_app](poker_app.md) | `poker`, the table |
| [poker\_engine](poker_engine.md) | `poker`, the engine |
| [roulette](roulette.md) | `roulette` |
| [slots](slots.md) | `slots` |
