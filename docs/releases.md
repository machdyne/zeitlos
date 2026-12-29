# Releases

How a Zeitlos release is built and published.

A release is one flashable image per hardware configuration, plus a
shared sdcard images. Someone with a supported board runs one command and
has a working system; they build nothing.

Everything lives in `release/`. The rest of the tree is untouched except
for five small hooks, listed under [Changes outside
`release/`](#changes-outside-release) at the end.

---

## Quick start

```
$ release/zrelease check                 # before anything else
$ release/zrelease build v0.0.7          # into release/dist/0.0.7/
  ... flash one, boot it, look at it ...
$ release/zrelease ship v0.0.7           # create or update on GitHub
```

`make -C release build VERSION=v0.0.7` does the same if that fits the
hand better. `release/zrelease --help` lists everything.

Just the gateware, built exactly as a release builds it but without
the kernel, apps, cards or images (see
[Gateware only](#gateware-only)):

```
$ release/zrelease build --gateware-only --targets lakritz_gpio konfekt
```

Build and ship are separate commands and neither implies the other.
Building is slow, needs the FPGA toolchain, and produces something you
want to program onto a real board before anyone else sees it.
Publishing is a network operation that is awkward to take back. `ship`
never builds: if `dist/<version>/` is missing it says so rather than
helpfully rebuilding something nobody has looked at.

Or push the tag and let GitHub build it, as a draft: next section.

---

## A release from a tag

```
$ git tag v0.1.0 && git push origin v0.1.0     # zversion.h must say 0.1.0
  ... Actions > release; then flash one of the draft's images, try it ...
$ git fetch --tags
$ release/zrelease fetch v0.1.0                # the assets and the update store, checked
$ release/zrelease ship v0.1.0 --server-only   # signs the store, uploads it and the images
$ gh release edit v0.1.0 --draft=false         # published
```

`.github/workflows/release.yml` makes every asset `zrelease build` makes,
with the same code: each target's gateware in a job of its own
(`build --gateware-only`), then one job that compiles the kernel and the
apps once and assembles every image from those bitstreams
(`build VERSION --gateware-from DIR`). It ends in a **draft** release,
which only maintainers see: building and publishing stay two decisions
([below](#what-will-stop-a-build-and-why)), with a board in between.

**A rehearsal**: Actions, release, Run workflow, on any branch. The same
build, no release; the images (without Ark Medium) are the run's
`rehearsal` artifact for three days.

- **Each bitstream has a record** beside it,
  `zeitlos-<target>-gateware.json`: version, commit, defines, SHA-256,
  timing and seeds. `--gateware-from` refuses one of another commit, one
  that is not the file recorded, or one that missed timing, before it
  compiles anything.
- **Timing** has five seeds here, not three: a job has hours and nothing
  waits for it. A target that misses on all five fails its job, and there
  is no release until it is fixed or `--allow-timing-fail` is given in the
  workflow, deliberately. The other targets' jobs carry on, and "Re-run
  failed jobs" keeps what they built.
- **The tools are pinned**, in `.github/actions/toolchain`: a seed that
  closes timing does so with one nextpnr. The OSS CAD Suite is that of
  2026-10-14 because 2026-12-27's nextpnr never finishes routing
  `lakritz_gpio` (5 arcs left, for good), from the same netlist the older
  one routes in seven minutes. `weekly.yml` builds with the newest suite,
  which says what moving the pin would take.
- **The signing key is not on GitHub.** `fetch` checks that the tag here,
  the workflow's run and `MANIFEST.json` name one commit, and the assets
  against `SHA256SUMS`, and puts everything where `build` would have.
  Signing it is then vouching for what GitHub built.
- **The recorded voice** comes from an earlier release's card, by hash
  (`VOICE_FROM` in the workflow), since `tools/speech` needs gigabytes of
  recordings. After changing it, build and `ship` one release from a
  machine that has the new pack, and name that release there.
- **The Ark packs** (Ark Lite, Ark Medium, and the `edu` courses that
  `update -s edu` offers) are built when their recipes or the Ark have
  changed, and kept in the Actions cache otherwise.
- A tag whose release is **published** is refused: nothing replaces a
  public asset from here. `ship` still does.

---

## What comes out

```
release/dist/0.0.7/
  zeitlos-<target>.img              gateware + kernel + core apps, one
                                    per release/targets/*.spec
                                    (`zrelease list`; all of them unless
                                    --targets): zeitlos-lakritz_gpio.img,
                                    zeitlos-mozart_ml1.img, ...
  zeitlos-<target>-dfu.bin          the same for dfu-util, for a board
                                    whose spec sets dfu_base (Klinge,
                                    Konfekt, Lakritz, Minze, Noir, Obst,
                                    Schoko); see dfu_upgrade.md
  zeitlos-<target>-gateware.bit     per target
  zeitlos-kernel.bin                identical for every target
  zeitlos-apps.zar                  every core app (Makefile CORE_APPS);
                                    identical for every target
  zeitlos-<target>-apps.zar         only for a board that sets
                                    CORE_APPS_OMIT (none currently), or
                                    a small one (CORE_TIER small: Obst)
  zeitlos-nic-kabellos.bin          firmware for the Kabellos PMOD's
                                    ESP32-C3, when a Kabellos target
                                    is built (see "Network module
                                    firmware")
  zeitlos.img.gz                    sdcard image: every set, zdocs, Ark Lite, edu-zeitlos
  zeitlos-serious.img.gz            ...every set but games
  zeitlos-base.img.gz               ...the base set alone
  zeitlos-arkmedium.img.gz          every set and Ark Medium (~1.5GB and up)
  README.txt                        what each file is, offline
  MANIFEST.json                     defines, Fmax, utilisation, commit
  SHA256SUMS
  NOTES.md                          the release body (not uploaded as an asset)
```

**Asset names carry the target but not the version.** That makes

```
.../releases/latest/download/zeitlos-lakritz_gpio.img
```

a permanent URL that always resolves to the newest release, which is
what lets the project README print a command that stays correct. The
version is the release tag, and it is in `MANIFEST.json`, in
`README.txt`, and reported by the `info` app from the running system —
a filename is the one place it is least useful and most costly.

`zeitlos.img.gz` keeps its old name for the same reason: `v0.0.1` and
`v0.0.2` shipped it and the README already links to it. It is now the
smallest of three card images; see "The sdcard images".

`README.txt` is where the full list of boards and configurations lives.
The project README carries one example and a pointer, so adding a target
does not mean editing the front page.

---

## Where things are

```
release/
  zrelease              the CLI
  Makefile              thin wrapper, for `make -C release ...`
  hw/boards/*.spec      board definitions
  hw/pmods/*.spec       PMOD deltas + per-board pin fragments
  targets/*.spec        board + PMODs
  lib/layout.py         flash map, scraped from the tree and cross-checked
  lib/spec.py           spec parsing, composition, derived SW config
  lib/gen.py            generated files and their cleanup
  lib/mkflashimg.py     image assembly and region validation
  lib/mkfatimg.py       the card's file list (plan()) and sdcard images, via mtools
  lib/manifest.py       /sys/manifest and update manifests (docs/update.md)
  lib/store.py          update releases: objects, manifest, manifest.sigs (and .sig)
  lib/dist.py           the distribution: dist.cfg, zdist.h, keygen (docs/distribution.md)
  lib/slhdsa.py         release signatures, plain Python (FIPS 205)
  lib/ed25519.py        the Ed25519 one for boards before 0.1.0, plain Python (RFC 8032)
  lib/build.py          drives the top-level Makefile
  lib/ship.py           gh release create/upload
  lib/notes.py          NOTES.md, README.txt, MANIFEST.json
  lib/selftest.py       end-to-end test with the toolchain stubbed
  lib/test_incremental.py  the build-later-publish-again workflow
  lib/test_mkfatimg.py  sdcard images, for real (mtools)
  lib/test_store.py     manifests and update releases
  dist.cfg              the distribution: name, URL, public keys (committed)
  dist/<version>/       artifacts (gitignored)
  dist/update/release/  the update store `build` writes and `ship` uploads

output/releases/<board>/    bitstreams and logs from a release build,
                            kept apart from output/<board>
```

`release/README.md` is a pointer to this file and nothing else. Two
documents describing one system is exactly the drift this system spends
effort preventing everywhere else; put anything worth writing down here.

---

## Targets

A target is a board plus whatever is plugged into it. `lakritz_gpio` and
`lakritz_langkatze` are the same FPGA board with different PMODs, and
they need different gateware *and* different software.

Three kinds of file, composed in this order:

| | |
| --- | --- |
| `hw/boards/*.spec` | the board: FPGA, device, `.lpf`, flash command, base defines |
| `hw/pmods/*.spec` | a delta: what plugging this in adds, removes and constrains |
| `targets/*.spec` | a base board plus a PMOD set, plus any final say |

```
# targets/lakritz_langkatze.spec
description = Lakritz + Langkatze SPI Ethernet PMOD
base  = lakritz
pmods = langkatze
```

```
# hw/pmods/langkatze.spec
defines = +SPI_ETH
lpf_fragment.lakritz = langkatze-lakritz.lpf
```

Define operations are `NAME`, `NAME=VALUE` and `-NAME`.

### Naming a target

`<board>[_<pmod>...]`, with the PMODs **in port order**: the first
named is in port A, the second in port B. `obst_langkatze_gpio` and
`schoko_langkatze_gpio` are a Langkatze in A and GPIO in B. A board
with no PMOD sockets is just its name (`konfekt`, `mozart_ml1`). The
`pmods =` line in the spec is what actually decides the ports; keep the
name agreeing with it.

### Why subtraction exists

Additive defines could have come in on the yosys command line. The
reason for a whole spec layer is `-NAME`: a variant is not always a
superset of its base. A PMOD that occupies the console pins means
building *without* `` `UART0 ``, and there is no command-line way to
remove a define. That case is live and is `lakritz_langkatze` — see
[A board without a UART](#a-board-without-a-uart).

### A spec states a hardware fact once

`langkatze.spec` says `+SPI_ETH`. **Nothing anywhere says
`NET_PHY=ENC28J60`** — `spec.py`'s `derive_sw()` works it out, and the
build passes it to `sw/apps/net`.

That is not tidiness. `sw/apps/net/Makefile`'s own header describes what
happens when the RTL define and the C define are set independently and
disagree: undefined `enc28j60_*` at link if you are lucky, and a silent
reversion of the DHCP, NTP and SSH configuration to defaults if you are
not. A value that cannot be set cannot be set wrong.

The same derivation drops `net` from the core app archive entirely on a
target with no MAC — it would build fine and then sit in flash doing
nothing but confusing whoever ran it.

`sw/common/arch.mk`'s `ARCH` is derived the same way, from
`` `CPU_MUL ``/`` `CPU_DIV `` in the universal section of
`rtl/boards.vh`. That file's header is blunt about the consequence of
getting it backwards: rv32im software on an rv32i bitstream makes every
`mul` an illegal instruction.

### Adding a board

Copy an existing `hw/boards/*.spec`, paste in that board's block from
`rtl/boards.vh`, add a `flash_cmd`, and run `zrelease check`. It diffs
the two and fails on any difference, so the duplication is verified
rather than hoped about.

Add a `pmod.<port>` ball map for each PMOD port it has, and a
`targets/*.spec` naming it as `base`. For a complete system with no
PMOD sockets — Mozart, Sergei — there are no ports to declare and the
target spec is three lines.

### PMODs and PMOD ports

A PMOD spec assigns functions to **PMOD pins**, not to FPGA balls:

```
# hw/pmods/langkatze.spec
pins =
	1=ETH_SS   2=ETH_MOSI  3=ETH_MISO  4=ETH_SCLK
	7=ETH_INT
io_type = LVCMOS33
defines = +SPI_ETH
```

A board spec declares its **ports** and which ball each pin lands on:

```
# hw/boards/lakritz.spec
pmod.a =
	1=B11  2=B12  3=B13  4=B14
	7=A11  8=A12  9=A13  10=A14
```

A target plugs one into the other:

```
pmods = langkatze@a
```

So a PMOD is described once and works on every board that declares a
port, and a board with several ports can take several PMODs. `@port` is
optional only when the board has exactly one. Pins 5, 6, 11 and 12 are
ground and power and are rejected if named.

#### Per-pin settings

`io_type` applies to every pin. Two keys override it for one pin:

```
# hw/pmods/katze.spec
io_type = LVCMOS33
io_type.4 = LVCMOS33 PULLMODE=UP      # pin 4 only
frequency.10 = 50 MHZ                 # a clock comes IN on pin 10
```

`io_type.<pin>` replaces the IOBUF attributes for that pin.
`frequency.<pin>` adds a `FREQUENCY PORT` line, which is what makes
nextpnr time a clock domain entering on that pin. Without it the domain
is unconstrained, and the release's timing gate cannot see it fail.

Katze needed both, and is described in [katze.md](katze.md):

- **Pull-ups on three pins only.** The LAN8720A's mode straps want them;
  the outputs and the reference clock do not.
- **A 50MHz reference clock arriving on pin 10.**

Either key naming a pin the PMOD's `pins` does not use is an error. A
setting on a pin with no signal would otherwise be silently dropped, and
a strap pull-up that lands on nothing is a PHY in the wrong mode. A
frequency must be a number and `MHZ`, `KHZ` or `HZ`.

A `FREQUENCY PORT` line in the base `.lpf` is released along with the
port's `LOCATE` and `IOBUF` when a PMOD takes its ball.

The generator emits constraints for the named pins only, so leaving a
pin out is what guarantees nothing on the FPGA side is ever placed on
it. That is load-bearing rather than tidy: Langkatze's pin 10 is a
50MHz clock output *from* the PMOD, and its pin 8 is the ENC28J60's
active-low reset held up by an external pull-up. Constraining either
would be a fault — two drivers on one net in the first case, a NIC
permanently in reset in the second.

### Taking over a port

**Occupying a port takes every ball in it.** Any base-`.lpf` constraint
landing on one is released before the PMOD's own are added.

That is not a workaround. `boards/lakritz_v0.lpf` puts `UART0_TX` on
B12 and `UART0_RX` on B13, which are PMOD_A2 and PMOD_A3 — so it has
been encoding *"a USB-UART PMOD is in port A"* all along. Plugging a
Langkatze in instead makes that assumption false, and the constraints
carrying it have to go with it.

Which is why a PMOD that restores what the board assumed regenerates
the same pins: `langkatze.spec` puts the five ethernet signals back on
the balls `boards/lakritz_v0.lpf` already had them on. `zrelease check`
asserts it, and prints the delta for every target:

```
lakritz_ddmi_audio   ok -- -7 vs the board .lpf
lakritz_gpio         ok -- +8, -5 vs the board .lpf
                          gpio in port A
lakritz_katze        ok -- +8, -5 vs the board .lpf
                          katze in port A
lakritz_langkatze    ok -- identical vs the board .lpf
                          langkatze in port A
```

`lpf_drop = PORT_NAME ...` in a target spec releases a constraint that
is *not* in an occupied port, for the rarer case of a collision outside
the PMOD system.

### Ports must be constrained

nextpnr-ecp5 runs here without `--lpf-allow-unconstrained`, so a
declared port with no `LOCATE` is a hard failure — and releasing a
constraint is precisely how to create one. So the checker parses
`rtl/sysctl.v`'s port list, tracking `` `ifdef ``, and compares it to
the final constraint set:

```
port 'UART0_TX' is declared (rtl/sysctl.v, inside `ifdef UART0) but
nothing constrains it.
    Either give it pins, or add '-UART0' to the target spec so the
    port is not built.
```

nextpnr names the port. It does not know which define would remove it,
or that a PMOD took its ball.

The reverse — a constraint for a port that no longer exists — is
tolerated and not reported. `lakritz_v0.lpf` already has two
(`SD_DAT1`, `SD_DAT2`), so it is clearly accepted, and this tool is in
no position to start rejecting the tree's existing files.

### A board without a UART

`lakritz_langkatze` is the case all of this was built for. Langkatze
needs B12 and B13, so that build cannot also have a serial console, and
its spec says so:

```
defines = -UART0
```

This did not work before. `rtl/sysctl.v` declared `UART0_TX` and
`UART0_RX` unconditionally — the only optional peripheral in that list
that did — and, worse, without `` `UART0 `` there was no `cs_uart0` in
the ack mux, so the mux fell through to `1'b0` and the read in
`sw/bios/bios.c`'s `putchar()`

```c
while ((reg_uart0_lsr & 0x20) == 0);
```

never completed. The CPU stalled on the first character of the boot
banner, before anything reached a screen.

`rtl/uart_null.v` fixes it. Every other optional block here degrades to
*acks, reads zero*; this makes the UART do the same. It reports a
transmitter always ready and a receiver never holding data (`LSR` reads
`0x60`), so every spin-until-ready loop exits on its first read and the
character written afterwards goes nowhere. Output is discarded, input is
empty, and **no software needed changing** — which was the point. A
`Z_FEATURE_UART0` check in the BIOS, the kernel console, the shell and
`uart.c`'s ISR would have been four branches that are dead on every
board anyone owns.

It is deliberately not a loopback: an echoing phantom would make the
kernel shell look like it was working while nothing was connected, which
is worse than silence. Software that wants to *say* there is no console,
rather than merely survive, should check `Z_FEATURE_UART0`
(`sw/common/zsoc.h`, bit 12) — it is clear on such a build.

`rtl/tb/tb_uart_null.v` asserts this against the actual loops from
`bios.c` and `uart.c`:

```
$ iverilog -g2005 -o /tmp/tb rtl/tb/tb_uart_null.v rtl/uart_null.v && vvp /tmp/tb
```

A Lakritz with a Langkatze therefore has HDMI, USB keyboard and mouse,
microSD and networking — a complete machine, just not one you can talk
to over a UART.

## How the gateware gets its defines

`rtl/boards.vh` gained one guard around its per-board `` `ifdef `` chain:

```verilog
`ifdef ZSPEC
`include "zspec.vh"
`else
   ... the existing chain, untouched ...
`endif
```

Release builds write `rtl/zspec.vh` and pass `EXTRA_DEFINES=-DZSPEC`.
Nothing else defines `ZSPEC`, so `make BOARD=lakritz flash` behaves
exactly as it always has.

The **universal** section of `boards.vh` — `` `RTC ``, `` `TRNG ``,
`` `MPU ``, `` `GAME ``, `` `CPU_MUL ``, `` `DEBUG ``, `` `ARBITER `` — stays
outside the guard and specs cannot touch it. Each of those has a reason
in that file for being universal, and none of those reasons is something
a per-target choice would change.

`zrelease check` runs a real Verilog preprocessor over `boards.vh` both
ways and compares the resulting macro sets, so *the spec path builds the
same thing as the board path* is verified rather than asserted. It needs
`iverilog`; without it the check is skipped rather than silently
passing.

---

## The build, step by step

Everything is a `make` call against the **top-level Makefile**. Nothing
in `release/` knows how to run yosys. A release built by a second,
parallel set of build rules is a release that can differ from what
`make BOARD=x flash` produces on a developer's machine, and that
difference would only ever be found from a bug report.

Per target:

1. **Software, once for the whole release.** Clean, then kernel, apps
   and the core app archive. This used to be per target, because
   `sw/apps/net` was built per board; nothing under `sw/` varies by
   board any more. The clean still matters: `sw/` has no per-board
   object directories, so it is how a release guarantees it is not
   linking something left from a developer's last build.
2. **Wipe `output/releases/<board>`.** `lakritz_gpio` and
   `lakritz_langkatze` share a directory, because the Makefile keys it
   off `BOARD` and not off the target. If the second build fails at
   place-and-route, the first one's `soc.bit` is still there looking
   perfectly valid and would be shipped under the wrong name.

   Under `output/releases/` rather than `output/` so that wipe cannot
   take a development bitstream with it. The Makefile gained an
   `OUTDIR` variable for this; it defaults to `output/<board>` and
   nothing but the release build overrides it. `make clean_soc` still
   removes everything under `output/`, releases included.
3. **Gateware and BIOS** (`zeitlos_pico bios soc`). The slow step.
4. **Timing check** — see below.
5. **The BIOS**, which is the one board-specific binary (`-DBOARD_x`,
   `-DFPGA_x`, spliced into the bitstream's BRAM by `ecpbram`).
6. **Image assembly** and region validation.

Then once per release: the sdcard images, `README.txt`, `NOTES.md`,
`MANIFEST.json`, `SHA256SUMS`.

---

## Gateware only

`release/zrelease build --gateware-only` runs only the per-target part
of the build: steps 2 to 5 above, with the target's `rtl/zspec.vh` and
merged `.lpf`, the drift check, the retry seeds and the timing gate.
The version is optional and is the tree's.

It skips everything a bitstream does not need:
- the software step (kernel, apps, core app archive), since the BIOS
  is the only software in the bitstream and it is built per target
  either way;
- the sim image, the network module firmware, the SD cards and the
  update store;
- the flash images, and the manifest, notes and checksums.

Bitstreams go to `release/dist/gateware/`, as
`zeitlos-<target>-gateware.bit`. They never go to `dist/<version>/`:
`ship` uploads whatever is in that directory, and a bitstream built
without the release's kernel must not reach a release page by being
in the wrong place. The tree may be dirty; that only refuses a real
release.

The usual build flags apply: `--targets`, `--allow-drift`,
`--allow-timing-fail`, `--strict-io-timing`, `--pnr-attempts`,
`--pnr-seeds`, `--keep-generated`, `-j`, `--dry-run`. The release-only
flags (`--resume`, `--rebuild-sdcard`, `--bump`, `--full-image`,
`--allow-mixed-commits`) are refused.

---

## What will stop a build, and why

| Guard | Why | Override |
| --- | --- | --- |
| Version mismatch | `sw/common/zversion.h` says 0.0.6 and you asked for 0.0.7. The version is compiled into the kernel and shown by `info`; shipping these mismatched means the release page and the running system disagree about what it is, discovered from a screenshot months later. | `--bump` (edits the header — commit it) |
| Dirty tree | `MANIFEST.json` would record a commit the artifacts did not come from. The message lists the files; anything `.gitignore` covers is already excluded, so nothing listed is build output. | `--allow-dirty` |
| Spec drift | A board spec no longer matches `rtl/boards.vh`, so a release would build something other than what `make BOARD=x flash` builds. | `--allow-drift` |
| Timing failure | A named clock domain missed its target in the **final** report, on every seed tried (three by default). IO domains are advisory; see below. | `--allow-timing-fail` |
| Unconstrained port | `rtl/sysctl.v` declares a port nothing gives pins to. nextpnr rejects it; this says which define would remove it. | none — pins, or `-NAME` |
| Two ports on one ball | Two PMODs overlapping, or a PMOD pin hitting something constrained outside any port. | none — `lpf_drop`, or relocate |
| Region overrun | An oversized gateware silently eats the start of the kernel; an oversized kernel eats the start of the ZAR. Both present later as *that feature stopped working*. | none — shrink it or move the region |
| Layout disagreement | The flash offsets in `zsoc.h`, `bios.c`, `zar.h` and the Makefile no longer agree. | none — reconcile them |

### Timing

The top-level Makefile already greps `pnr.log` for `FAIL at` and prints
a warning, and its comment explains why: a bitstream that missed timing
still programs and still half-works, which is far harder to debug than
one that refused to build.

A warning is the right response during development. For a release it is
not — nobody reads scrollback from a build they did not run, and an
intermittently-misbehaving image is the worst thing to put behind a
download link. So this fails the build. The achieved Fmax and the
utilisation go into `MANIFEST.json` and the release notes either way.

**The notes mark what is close.** GitHub's markdown strips colours, so
instead of a red or yellow background each cell (and the target's name)
starts with a marker, and a line at the top of the notes counts the red and
yellow ones:

| marker | when |
|---|---|
| 🟢 | met, with room to spare (the Build section says so when every target does) |
| 🔴 | a clock missed its target (`--allow-timing-fail`), or a resource is over 100% |
| 🟡 | a clock met its target by less than 0.5 MHz, or a resource is at 98% or more; or an advisory IO-domain miss (below) |

The Fmax column gives each clock's target in brackets; the utilisation
column shows the logic cells, and any other resource only when it is
marked; the block RAM column always shows the blocks used of what the
part has (`DP16KD 37/56` on ECP5, `RAMB18E1`/`RAMB36E1` on 7-series,
`CC_BRAM_*` on GateMate), from the same place-and-route report.
Single hard blocks a design either uses or does not -- the PLL
(`EHXPLLL`), the configuration clock to the flash (`USRMCLK`) and the
like -- are expected at 100%: shown, and green (`FULL_OK`).
Thresholds: `WARN_MHZ` and `WARN_PCT` in `release/lib/notes.py`.

**Only the final report counts.** nextpnr prints Fmax twice — once from
a placement estimate and again after routing with real delays. Reading
the whole log and keeping every match concatenates the two rounds,
showing each clock twice with different numbers and, worse, failing a
release on an estimate that routing then fixed. The parser splits on
repetition (a clock name appearing twice means a new round started) and
keeps the last, which needs no assumption about nextpnr's wording. The
summary says `[final of 2 reports]` when there was more than one.

**IO domains are advisory.** nextpnr names a timing domain after
whatever drives it, so paths that begin or end at a pin get bucketed
under the IO primitive — `TRELLIS_IO_IN` and friends — rather than
under a clock from the design. A `FAIL` there is usually nextpnr
applying a default target to a path that has no meaningful frequency:
there is no PLL to retune and nothing in the `.lpf` asked for it.

Those are recorded in `MANIFEST.json`, printed in the summary, and
called out by name in the build log, but they do not by themselves
block a release. `--strict-io-timing` gates on them too. They are not
silently dropped — a real problem hiding behind one stays visible.

**A miss is retried with other seeds.** Which placement seed meets
timing is partly luck — the same netlist spreads several MHz across
seeds — so a target that misses on its board's seed is placed and
routed again from the same netlist (`make pnr_again`, no resynthesis)
with the board's seed + 1, + 2, and so on, up to three runs in all. The
first that passes ships; its seed goes in `MANIFEST.json` (`pnr`, with
every attempt's result) and in `soc.bit.prov`, and the failed runs' logs
are kept as `pnr.seedN.log`. A pass on a retry is reported: the target
is close to the edge. `--pnr-attempts N` changes the number of runs
(1 turns retrying off) and `--pnr-seeds` names the seeds to retry with.

**A run that does not finish is a miss too.** On a nearly full part a
seed can leave nextpnr ripping up the same few arcs for ever, without
failing. After 60 minutes (`--pnr-minutes`) a run is stopped and the next
seed tried. If none routes there is no bitstream, and
`--allow-timing-fail` does not help.

**A nearly full part is warned about.** At 95% of the LUTs or more the
build prints a warning: timing gets harder and less repeatable as the
part fills, well before it runs out.

---

## The flash map

Not defined in `release/`. `lib/layout.py` reads it out of
`sw/common/zsoc.h` (the Zeitlos region: [boot.md](../docs/boot.md#the-flash-layout)),
`sw/bios/bios.c`, `sw/os/zar.h` and the top-level `Makefile`,
cross-checks them, and refuses to do anything if they disagree. A
board whose region is not at the default base gets its map from
`layout.regions_at(lay, base)`. Two consequences worth having:

- The release tool cannot disagree with the running system, because it
  has no numbers of its own to disagree with.
- `zrelease layout` becomes a standing check on the `KEEP IN SYNC`
  comments those files already carry. Run it after touching any of them.

```
$ release/zrelease layout

  offset    limit      region
  --------  ---------  ------------------
  0x000000    1048576  gateware
  0x100000     262144  kernel
  0x140000     770048  core apps (ZAR)
  0x1fe000       8192  key/value store (written by the running system)
  0x200000             end of flash
```

Two properties of the assembled image that matter:

**The fill byte is `0xFF`, not zero.** Erased NOR flash reads as `0xFF`
and two pieces of this system test for exactly that: the BIOS refuses
to autoboot a kernel region that reads as erased, and `sw/os/zar.c`
checks for the `ZAR1` magic. Filling gaps with `0x00` would write real
zeros over regions meant to read as erased, turning *nothing
programmed* into *something programmed*.

**Images are trimmed, not padded to 2MB.** The last byte written is the
end of the ZAR, around 1.5MB in practice. The remaining half-megabyte is
erased flash either way, so padding it would cost erase and programming
time over JTAG for no change in the result. `--full-image` if some
flashing tool ever wants a literal 2MB.

---

## Network module firmware

A Kabellos target is half of a network link. The other half is
zeitlos-nic running on the PMOD's ESP32-C3, and the module ships with
Espressif's ESP-AT firmware instead, which Zeitlos does not speak. So
when any target being built has `ESP32_PMOD`, `build` also builds that
firmware and puts it in `dist/` as **`zeitlos-nic-kabellos.bin`**: a
merged image for offset 0x0. Someone with the release writes it with

```
$ python3 esp32/kabellos_flash.py --image zeitlos-nic-kabellos.bin
```

which needs only `pip install esptool`, and checks afterwards that the
chip runs that image ([kabellos.md](kabellos.md), "Flashing").

**This needs ESP-IDF v5.4** -- from an exported IDF shell, `$IDF_PATH`,
`~/esp/esp-idf`, or `--idf PATH`; installing it is in
[esp32link.md](esp32link.md), "Installing ESP-IDF". It is checked **before** any gateware
is built, so a missing IDF costs seconds rather than an hour of
place-and-route. `--no-nic-firmware` builds the release without it and
says which targets that leaves without their firmware.

The firmware includes the ESP32's **Bluetooth controller** (for `bt`,
[bluetooth.md](bluetooth.md#the-esp32-as-a-controller)); it is started
only when someone uses Bluetooth.

It is always a **clean** build, from the tree's defaults.
`esp32/zeitlos-nic/build-kabellos/sdkconfig` is where `idf.py
menuconfig` leaves a developer's local changes -- a raised TX power, say
-- and a release has to be the tree, not somebody's experiment. The
build itself is `esp32/nic_build.py`, the same script a developer runs
(`release/lib/nicfw.py` calls it); the ULX3S's on-board ESP32 is not
built here, because flashing it needs the board in hand
(`esp32/flash.py`) and its release has always covered the FPGA only.

## Flashing the parts separately

The `.img` is the pieces already assembled, written at offset 0.
Writing them one at a time is equivalent, and is the thing to reach for
when the whole-image write misbehaves — it is a shorter transfer per
step, it says which region failed rather than failing somewhere in a
1.5MB stream, and each piece can be re-written on its own.

Using Mozart as the example, with that board's own `flash_cmd` from
`hw/boards/mozart_ml1.spec`:

```
$ openFPGALoader -v -c dirtyJtag -f -o 0x000000 zeitlos-mozart_ml1-gateware.bit
$ openFPGALoader -v -c dirtyJtag -f -o 0x100000 zeitlos-kernel.bin
$ openFPGALoader -v -c dirtyJtag -f -o 0x140000 zeitlos-apps.zar
```

**No jumploader.** Releases are built without the Makefile's `JUMP`,
which is the default on every board (`docs/zboot.md` section 5): the
gateware reloads from 0 when it reboots, and the core apps have the
space up to `0x1FC000` that the jumploader used to share with them. A
jumploader now lives at `0x200000`, past the 2 MB a release image
covers, so the release build refuses a target whose gateware would be
built with `JUMP=1` (`board_jumps()` in `lib/build.py`). Flashing a
0.0.6 image onto a board that had 0.0.5's jumploader at `0x1D0000`
overwrites it with core apps, which is fine: the new gateware never
looks there.

The offsets are the flash map above, and they are not a convention the
release tool invented — `sw/bios/bios.c` reads the kernel from the
start of the Zeitlos region and `sw/os/zar.h` reads the archive from
its one, so a piece written to the wrong offset produces a board that
configures and then hangs with nothing on screen.

**Only the gateware is board-specific.** `zeitlos-kernel.bin`,
and `zeitlos-apps.zar` are byte-identical across
every target in a release, which is why they have no board name. (The
exceptions are a board whose Makefile block sets `CORE_APPS_OMIT`,
and a small board, `CORE_TIER = small` (Obst, 1MB): each gets
`zeitlos-<target>-apps.zar` instead, and README.txt names that file in
its commands. No board omits an app at present; Obst's archive holds
the core apps built small, made once for every small target
(`target_zar()`, and `docs/flash_apps.md`, "Two sizes of machine").) The
`net` app carries every NIC driver and selects one at startup from the
SOC feature register, so there is nothing per-board left in them.

`README.txt` carries this list with the commands filled in for each
target it was built with, so somebody holding only the release assets
does not need this document. `lib/notes.py` generates those from the
same `flash_cmd` and the same `layout.py` regions, rather than from a
copy — the offsets in a release cannot drift from the offsets the
system reads.

**Flashing one piece during development** is the other use -- with
one catch: the kernel and the core apps share a 64KB erase block
(the apps start at +0x28000), and openFPGALoader erases whole blocks
on most chips, so writing either one alone wipes the other's edge.
They go together, as one image: `make flash_sw` for a local build
([flash_apps.md](flash_apps.md)).

---

## The sdcard images

A release ships **four card images**, which differ in the **sets** of
apps on them ([update.md](update.md#sets)) and in the `ask` packs
(`lib/mkfatimg.py`, `VARIANTS`):

| image | key | sets | packs | size | where |
|---|---|---|---|---|---|
| `zeitlos.img.gz` | `full` | all | `zdocs` + `arklite` + `edu-zeitlos` | 64 MB | GitHub, the server |
| `zeitlos-serious.img.gz` | `serious` | all but games | `zdocs` + `arklite` + `edu-zeitlos` | 64 MB | GitHub, the server |
| `zeitlos-base.img.gz` | `base` | base | `zdocs` + `edu-zeitlos` | 64 MB | GitHub, the server |
| `zeitlos-arkmedium.img.gz` | `arkmedium` | all but arklite | `zdocs` + `arkmed` + `edu-zeitlos` | ~1.5 GB today, up to ~4 GB | GitHub only |

`edu-zeitlos` is learn's course pack built from this tree
(`./tools/learn/pack.py build tools/learn/packs/edu-zeitlos.cfg`, a
second): courses only, in `/opt/ark/edu-zeitlos/`, no ask index yet
([learn.md](learn.md#packs)).

`serious` is for a machine without distractions. `arkmed` contains Ark
Lite, so the medium image carries `arkmed` and not the arklite set
beside it; it is only ever written as an image -- not on the
distribution's server, and not something `update` fetches. Each card's
`/sys/manifest` says which sets it has, and `update -s` adds more. The
packs are built by `tools/ask` beforehand; a missing one stops the
build with the command that makes it.

```
$ release/zrelease build v0.0.7                              # all four
$ release/zrelease build v0.0.7 --sdcards full,serious,base  # without arkmed
$ release/zrelease sdcard --variant serious                  # just one, no release
$ release/zrelease sdcard --sets base,dev,embedded           # any choice of sets
$ release/zrelease sdcard --no-first-run                     # a bench card: no welcome at first boot
```

**`zeitlos-sim.img`** is in every release too: the flash image every
target has -- the kernel and the core apps -- with the Lakritz BIOS
where the gateware would be, for the emulator ([zsys.md](zsys.md)) and
a page that runs Zeitlos without sending anyone a bitstream. `zrelease
build` makes it with the shared software (`--no-sim` leaves it out);
`zrelease sim` makes one from the tree as built, at
`images/zeitlos-sim.img`.

`--variant emu` is a card for the emulator's page rather than for a
board -- every set it can use, less the apps it cannot run yet
(`EMU_EXCLUDE` in `lib/mkfatimg.py`; [zsys.md](zsys.md), "In a
browser") -- and not one `zrelease build` makes.

**`zrelease web`** makes the page that runs Zeitlos in a browser
([zsys.md](zsys.md), "In a browser"): the WebAssembly build, the sim
image and a card image (`--card`, or `images/zeitlos.img` from
`zrelease sdcard`; a release's `zeitlos-base.img.gz` as it is), both
gzipped, in `images/web` -- a directory to put on a web server as it
is. It needs Emscripten's `emcc` (`apt install emscripten`, or the
emsdk).

```
$ release/zrelease sdcard --variant emu         images/zeitlos.img: the emulator's card
$ release/zrelease web                          images/web, with images/zeitlos-sim.img and that card
```

Every card image carries `/sys/firstrun`, a new card's mark: at its
first boot `wm` starts [`welcome`](welcome_app.md), which removes the file
before it asks anything. The file is beside `/sys/manifest` and not in
it, so `update` and `zrelease tftp` never deliver it.
`--no-first-run` leaves it off a card made for a bench or a test rig.

`zrelease sdcard` with no `--variant` still makes the development card
it always made, now with every set (`zdocs` + `arklite`, or
`$ZEITLOS_ASK_PACKS`), because `tools/mkfatimg.sh` calls it. An image
built earlier under the same version is kept only if it has the same
sets and packs.

**The update store.** `build` also writes the card's files, every set,
as an update store in `release/dist/update/release/`, one for every
version (as the distribution's server has it). `ship` signs it and
uploads it ([distribution.md](distribution.md#publishing)).

### Sizing, clusters, and what grows with the card

**An image is sized to what it holds**, never below the 64 MB every
release before variants shipped: the content rounded up to whole
clusters per file, plus 5% for the filesystem's own structures, plus
16 MB free for the user, in 64 MB steps. Free space costs nothing to
download -- zeros compress to nothing -- but it sets the smallest card
the image fits. Above 3.6 GB an image needs an 8 GB card, and the build
and the release notes both say so.

**Images over 1 GiB use 8KB clusters**; smaller ones keep 512 bytes.
Two costs of small clusters grow with the card. The FAT itself: 1.5 GB
at 512 bytes is 3M clusters and a 12 MB FAT, written twice. And every
file open: `sw/os/fsapi.c` builds FatFs's fast-seek map on open, which
walks the file's whole cluster chain, and `ask` opens its postings file
on every query -- at `arkmed` scale ~100K chain entries at 512 bytes,
~6K at 8KB. The price is slack, half a cluster per file on average:
around 100 MB of a 1.5 GB card. That is what query speed costs.

**A pack is copied as a tree, one `mcopy -s` each.** The per-file copy
used for everything else is a subprocess per file that re-reads the
FAT; fine for arklite's thousand files, hours for arkmed's tens of
thousands. Every path is checked against FatFs BEFORE anything is
formatted. FatFs here is `FF_USE_LFN 1` with names up to 255 UTF-16
units in UTF-8 (`sw/os/fs/fatfs/ffconf.h`); `mcopy` would store a
component `create_name()` rejects, and the board would not open it.

**A pack is ONE `MANIFEST.json` entry**, `opt/ark/<pack>/`, not a line
per file, which would otherwise list every Wikipedia article's number.
(The card's own `/sys/manifest` lists zdocs and arklite file by file,
for `update`, and only names arkmed.)

**GitHub refuses release assets over 2 GiB.** A card that compresses
past that stops the build, rather than failing half way through `ship`.
Text compresses well; this is a limit for the ~4 GB future, not today.

`lib/test_mkfatimg.py` builds every variant whose packs are present
with the real tools -- `mkfs.fat`, `mcopy`, `fsck.fat` -- and reads the
result back with mtools: every pack file present, contents identical,
a name FatFs cannot open refused before formatting, and the
8KB-cluster path. The other two suites stub the card out, so this is
the only one that formats anything.

### How a card is built

Built by `lib/mkfatimg.py`, which is `tools/mkfatimg.sh` with one
change: `mount` + `cp` becomes `mmd` + `mcopy`. Same `mkfs.fat`
arguments, same `fsck.fat`, same files.

`mkfs.fat` has always been happy to format a plain file. It was only
`mount -o loop` that needed root, and that one line forced the whole
release under `sudo` — which in this tree is actively harmful, because a
build running as root leaves root-owned `.o` files scattered through
`sw/` that break every subsequent non-root build. The Makefile's
`tftp-dist` target carries a comment about exactly this hazard.

`tools/mkfatimg.sh` is a wrapper that calls `zrelease sdcard` now, so
there is one file list and nothing to compare it with.

**Where things go on the card** is not decided in `mkfatimg.py` either.
Every destination comes from `sw/common/zpaths.h`, the registry of fixed
card locations that the C code opens the same files by, read through
`release/lib/zpaths.py` ([layout.md](layout.md)). `zrelease check`
reports any string literal in `sw/os`, `sw/apps` or `sw/common` that
names a card location outside that file, because a literal is a path
the release tool cannot see and the next layout change leaves behind.
Directories on the card are made as the first file that needs one is
copied; there is no separate list of them.

**The demos** go in `/data/automate` and `/media` ([demo.md](demo.md)):
`automate`'s scripts and the media they show off, every file listed in
`DEMO_FILES` (`release/lib/mkfatimg.py`) -- from `sw/data/demo`, plus
`sw/data/audio/lvb11.mid` and `sw/data/images/squirrel.jpg`. A missing
one fails the build rather than shipping a demo that lost a picture or
still carries last week's script. Adding a file to the demo means
adding a line there.

The demos also need the **speech pack** (`/data/tts/speech/en.spk`, built by
`tools/speech/speech`, [tts_data.md](tts_data.md)): the recorded voice
is in it. It is a build product, not in git, so a card built without
one gets a warning naming the demos, and they speak in the synthesised
voice throughout.

Applications go in `/apps` on the card, one file each under its
natural name, and everything else an app ships with in `/data/<app>/`
([layout.md](layout.md)). `fs_exec_resolve()` (`sw/os/fs/fs.c`) looks
for a bare name in `/apps` and then in the flash archive, so bare names
work everywhere and the ZAR entries stay flat. See
`docs/flash_apps.md`.

**`posix` is on the card, and only there; `repl` is in flash.**
`repl` is a core app (`docs/flash_apps.md`, "Why repl is a core app"),
so `release/lib/mkfatimg.py`'s `SHELLS` group is `posix` alone, and the
card build refuses a list with a core app on it.

**The remote desktop's page is data on the card.** `zerdesk` reads
its viewer page from `/data/zerdesk/index.html` and carries no copy, so
`DESK_FILES` in `mkfatimg.py` puts `esp32/zeitlos-nic/web/index.html`
there -- the same file the ESP32 firmware builds in. Edit it on the
card to change what this machine serves; see
[remote_desktop.md](remote_desktop.md), "Served by Zeitlos".

**The core apps are deliberately absent from the card.** `sw/os/zar.h`
gives a card copy precedence over the flash copy, so shipping them here
would shadow the flash build.

That used to be forced rather than chosen: `net` was compiled against
one NIC driver, so a single shared card image could only ever have
carried the wrong one for half the boards. It now links both and picks
at runtime, so `net.bin` is board-independent and *could* ship here.
Keeping it out is now a deliberate choice — it preserves the plain rule
that flash wins unless you deliberately put something on the card, and
putting one at `/apps/<name>` is still how you hot-swap a single app
during development.

One card image per release, not per target: everything on it is
board-independent and detects optional hardware at runtime. It is still
per *release*, because `sw/common/syscalls.def` is compiled into both the
kernel and every app.

The ARK scroll comes from `sw/data/ark` by default; `--ark` points
elsewhere. Its commit goes into `MANIFEST.json`.

**The list and the writer are separate.** `plan()` in `mkfatimg.py`
gathers and checks every file -- inputs present, no destination twice,
every name one FatFs can open -- and writes nothing; `build()` writes an
image from it, and `zrelease tftp` writes an update release from the
same plan ([update.md](update.md)). Each list declares what an update
may do with its files (`REPLACE` or `KEEP`).

**Every card carries `/sys/manifest`**: each file's SHA-256, CRC-32,
size and policy, the snapshot id of the whole, and the ABI id of the
tree it was built from ([update.md](update.md#the-manifest),
[update.md](update.md#abi)).
`/sys/version` gains a second line naming that snapshot. Neither is
listed in the manifest itself.

**Two configuration templates**, every line commented out:
`/sys/zeitlos.cfg` (`sw/data/zeitlos.cfg`) and `/data/net/net.cfg`
(`sw/data/net.cfg`). A net.cfg with nothing set behaves exactly as no
file, so shipping one changes no board's network.

---

## The tool leaves no trace

Running `zrelease` must not make the tree dirty, because the dirty
check is the next thing it does. That sounds obvious and was not true
for one release: importing the `lib/` modules wrote `__pycache__/` into
`release/lib/`, so `zrelease check` dirtied the tree and `zrelease
build` then refused to run — and a check its own tooling trips is one
people learn to pass `--allow-dirty` to, which defeats it.

Fixed at both ends. The entry points set
`sys.dont_write_bytecode = True`, so the files are never created (the
cache saves nothing measurable for a program that runs once per
invocation), and `release/.gitignore` covers `__pycache__/` anyway for
anyone importing the modules by hand.

The same reasoning covers everything else a build produces:
`release/dist/`, `release/build/`, `output/` and `release/.generated`
are all gitignored, so `git status --porcelain` — which is what the
dirty check reads — reports only genuine source changes.

## Generated files, and getting rid of them

A build puts two things into the source tree that do not belong there:

```
rtl/zspec.vh
boards/.zrelease-<target>.lpf     (only for a target with PMOD pins)
```

Both are removed when the build ends, however it ends. Three layers:

1. Normal exit *and* exceptions — the context manager removes them.
2. Hard kill — a manifest at `release/.generated` survives, and the
   **next** `zrelease` command of any kind sweeps before doing anything
   else.
3. `zrelease clean`, on demand.

A tracked file whose contents changed since it was generated is kept
rather than deleted: if you edited it you presumably meant to, and
losing that is worse than leaving a stray file behind. It says so when
it does this.

`--keep-generated` leaves them in place for inspection and prints a
loud reminder to run `zrelease clean` before using the normal build.

The `.zrelease-` prefix on the generated `.lpf` is deliberate: `boards/`
is full of hand-written checked-in constraint files, and a generated one
sitting among them looks exactly like another one of those — which
matters most at the moment it should not be there at all.

---

## Building a release in more than one sitting

Building is **incremental** into `dist/<version>/`. Build two targets
today, publish, add a third next week under the same version:

```
$ release/zrelease build v0.0.7 --targets lakritz_gpio lakritz_langkatze
$ release/zrelease ship  v0.0.7
  ...later...
$ release/zrelease build v0.0.7 --targets sergei_ml1
$ release/zrelease ship  v0.0.7
```

The second `build` adds to the directory rather than replacing it, and
says what it found:

```
already in release/dist/0.0.7:
  lakritz_gpio         keep
  lakritz_langkatze    keep
```

`MANIFEST.json`, `NOTES.md` and `README.txt` are regenerated from the
**merged** set, so they describe all three targets rather than just the
last command's. `SHA256SUMS` covers the whole directory. The second
`ship` then adds one asset and leaves the rest alone.

### A run that stops part way

The same mechanism covers a build that does not finish — a later target
missing timing is the ordinary way.

`MANIFEST.json` is written **after each target**, not once at the end.
So a target that completes is recorded the moment it does, and a run
that stops leaves a manifest describing exactly what is in the
directory. Come back, fix the target that failed, and build only that
one:

```
$ release/zrelease build v0.0.7 --targets lakritz_gpio lakritz_langkatze mozart_ml1
  ...lakritz_gpio builds, lakritz_langkatze misses timing, the run stops...

$ release/zrelease build v0.0.7 --targets lakritz_langkatze mozart_ml1
already in release/dist/0.0.7:
  lakritz_gpio         keep
```

**Nothing that already built needs building again.** A place-and-route
is the expensive part of a release and it is not thrown away by a
failure somewhere after it.

Naming the remaining targets is one way. `--resume` is the other, and
does not need you to work out which they were:

```
$ release/zrelease build v0.0.7 --resume
--resume: skipping 5 already built (lakritz_gpio, lakritz_langkatze, ...)
```

It skips anything already in `dist/<version>/` and builds the rest,
whether or not the run names targets.

Without it, **`build` always rebuilds what you ask for** — including
every target, if you ask for none. That is the right default: the usual
reason to name a target is that something it depends on changed.

### Rebuilding only the sdcards

Noticing a stale file on the card after shipping is normal, and redoing
eight place-and-routes to fix it is not:

```
$ release/zrelease build v0.0.7 --resume --rebuild-sdcard
--resume: skipping 8 already built (lakritz_gpio, ...)

no targets left; rebuilding the sdcard image only.
```

Every requested card is rebuilt, `NOTES.md`, `README.txt`,
`MANIFEST.json` and `SHA256SUMS` are regenerated, and `ship` then
replaces those assets. Add `--sdcards` to rebuild only some of them --
a documentation fix does not need the 1.5 GB medium image re-uploaded
unless `zdocs` is on it, which it is.

**The kernel and the ZAR are deliberately not recompiled** on a run with
no targets. They are already in `dist/` from the run that made the
images, and a fresh compile would publish a `zeitlos-kernel.bin` that is
not the kernel inside any of them.

`--rebuild-sdcard` matters on ordinary incremental runs too. `mkfs.fat`
stamps a fresh volume serial every time, so rebuilding a card produces
different bytes from identical inputs — new assets, up to gigabytes of
them, and new checksums for nothing. Each image is kept or rebuilt on
its own. A build that finds `zeitlos.img.gz` already in
`dist/<version>/` keeps it unless you ask:

```
=== SD card image ===
    keeping zeitlos.img.gz (67108864 bytes) -- pass --rebuild-sdcard to replace it
```

Only the manifest is written per target. `NOTES.md` and `README.txt`
are the whole-release view and are still generated once at the end,
from the merged set — a checkpoint is a record, not a publication.

This used to be the one gap in the incremental path: the finished
targets' images were in `dist/` and would ship, because `ship` uploads
the directory rather than the manifest, but nothing *recorded* them. The
next build merged into an empty manifest and described a three-target
release as a one-target one. `lib/test_incremental.py`'s session 4
builds three targets with the second one failing, and checks both that
the first is recorded and that resuming does not lose it.

Two things this has to be careful about:

**One release, one commit.** The kernel and the sdcard image are
board-independent and built once for the whole release, but every
target's flash image embeds its own copy of that kernel. Adding a target
from a different commit gives a release whose images do not all contain
the same one — and `sw/common/syscalls.def` is compiled into both the
kernel and every app, so a mismatched pair calls the wrong handler for
every syscall past the point they diverge. So a build that would mix
commits stops:

```
release/dist/0.0.7 was built from 0123456789ab; you are now on ef243b7dfd47.
  ...
  Either check out 0123456789ab and build there, or rebuild every target
  from the current commit:
    rm -rf release/dist/0.0.7 && release/zrelease build 0.0.7
```

Coming back later and building the rest **from the same commit** is
completely fine, and is the case this path exists for.
`--allow-mixed-commits` if you have checked that nothing relevant moved.

**The sdcard image is not rebuilt.** `mkfs.fat` stamps a fresh volume
serial into every image, so rebuilding produces different bytes for
identical content — which would churn the checksum and force a needless
re-upload on every incremental build. An existing one is kept;
`--rebuild-sdcard` forces it.

## Update releases: `zrelease tftp`

```
$ release/zrelease tftp                   # /srv/tftp/release, as v<version>
```

The card's files, as an update release a board fetches with
`update -t tftp`: one object per file, named by its hash and stored as
LZ4 blocks, and a
manifest per release name. No gateware, no version check, no
`dist/`; like `sdcard`, it takes the tree as it is and builds nothing.
Everything about it -- the store, snapshots, policies, the TFTP server --
is in [update.md](update.md).

---

## Publishing and updating

```
$ release/zrelease ship v0.0.7
```

Creates the release if the tag is new, updates it if not. `--draft`,
`--prerelease`, `--title` and `--notes-only` do what they sound like.
After a change to how the notes are written (`release/lib/notes.py`),
`release/zrelease notes v0.0.7` rewrites `NOTES.md` and `README.txt`
from `dist/<version>/MANIFEST.json` without building anything, and
`ship v0.0.7 --notes-only` puts the new text on GitHub.
Then it signs the update store and uploads it, with every image but
arkmedium, to the distribution's server (`--no-server` skips that,
`--server-only` does only that). The key and the server are the release
machine's, outside the repository: [distribution.md](distribution.md).
Once, on that machine: `release/zrelease keygen --add`.

Updating is the common case: a release goes out and one target needs a
fix.

```
$ release/zrelease build v0.0.7 --targets lakritz_gpio
$ release/zrelease ship v0.0.7
```

`ship` on an existing tag uploads with `--clobber`, replacing assets by
name and leaving everything else alone. It prints its intent per asset
before doing anything:

```
  replace  zeitlos-lakritz_gpio.img
  add      zeitlos-lakritz_gpio-gateware.bit
  keep     zeitlos.img.gz  (not built by this run)
```

Because asset names are unversioned, a rebuilt target replaces itself
cleanly and `latest/download/` URLs keep working.

---

## Testing without a toolchain

```
$ python3 release/lib/selftest.py
```

Runs the whole pipeline with the `make` calls stubbed out and plausible
artifacts written in their place. Everything from the generated
`zspec.vh` through image assembly, the manifest, the notes and the
checksums is real code on real data, and so are mkzar.py, with every
core app's budget, and `make core-files` (the docs and dock files in
flash). It checks, among other things, that
a timing failure stops a build, that `--allow-timing-fail` overrides it,
that a board built with `JUMP=1` is refused ("No jumploader", above),
that the ZAR magic and the kernel land at the right offsets, that gaps
are left erased, and that `net` is in the archive exactly when the
target has a MAC.

```
$ python3 release/lib/test_incremental.py
```

covers the multi-sitting workflow above: that a second build adds to
`dist/` instead of replacing it, that the notes and manifest describe
every target rather than the last command's, that rebuilding one
target in place leaves the others alone, and that `--resume
--rebuild-sdcard` remakes only the cards and the update store (the
store's own publishing is test_store.py's). It parses its arguments
with `zrelease`'s own parser (`make_parser()`), so a new flag cannot
leave it on a stale path.

```
$ python3 release/lib/test_store.py
$ python3 release/lib/test_mkfatimg.py
$ python3 tools/test_gen_abi.py
```

check the manifest and update releases (no tools needed), and the card
images themselves (needs dosfstools, mtools, the zdocs pack:
`./tools/ask/ask build tools/ask/dist/zdocs.spec`, and the edu-zeitlos
pack: `./tools/learn/pack.py build tools/learn/packs/edu-zeitlos.cfg`), and the ABI id
(`sw/common/zabi.h`; `zrelease check` fails when it is stale, and
`make abi` remakes it -- [update.md](update.md#abi)). The board's side of
updates, `sw/apps/update`, is tested against stores these write:
`make -C sw/apps/update/tests` ([update.md](update.md#testing)).

All of them clean up after themselves. `git status` is unchanged
afterwards, and the stand-in binaries the first two write for every
core app and the kernel do not replace a tree's own builds: those are
moved aside first and put back. `make test` at the top runs them with
every other host test ([build.md](build.md#tests)).

---

## Changes outside `release/`

Ten, all small and all commented in place:

| File | Change |
| --- | --- |
| `rtl/boards.vh` | the `ZSPEC` guard around the per-board chain |
| `rtl/sysctl.v` | `UART0_TX`/`RX` ports guarded by `` `ifdef UART0 ``; `cs_uart0` and its mux entries made unconditional; `wbs_uart0_int` declared as a wire outside the guard (it was a `reg` inside it, but read unconditionally) |
| `rtl/uart_null.v` | new — the phantom UART, plus `rtl/tb/tb_uart_null.v` |
| `Makefile` | `EXTRA_DEFINES` on the three synthesis recipes; `OUTDIR` replacing the hardcoded `output/$(BOARD_LC)`, so release builds can be kept out of the way of development ones |
| `sw/apps/Makefile` | rewritten around one `APPS` list — it named `ping` and `pong`, which no longer exist, so `make apps` failed at the third line |
| `sw/common/zversion.h` | new; `Z_OS_VERSION` moved out of `zeitlos.h`, which now includes it |
| `tools/mkfatimg.sh` | header pointing at the no-root path |
| `esp32/nic_build.py` | new -- builds zeitlos-nic per board; `release/lib/nicfw.py` imports it for the Kabellos firmware asset |
| `sw/common/zpaths.h` | `Z_PATH_SYS_MANIFEST` (`/sys/manifest`, [update.md](update.md)) |
| `sw/data/net.cfg` | new -- the commented `net.cfg` template, shipped to `/data/net/net.cfg` |

`zversion.h` is still hand-maintained and still carries no build date or
git hash, for the reason its own header gives: both would change the
binary on every rebuild, which makes *is the flashed image the one I
just built?* harder to answer, not easier. `--bump` rewrites the line as
an edit you commit; the tool changes it, it does not generate it, so the
value in a checked-out tree is always the value that was built.

---

## Requirements

`yosys`, `nextpnr-ecp5`, `ecppack`, `ecpbram`, a RISC-V toolchain (see
`docs/toolchain.md`), `dosfstools` and `mtools` for the sdcard image,
`gh` for publishing, and optionally `iverilog` for the preprocessor
equivalence check. ESP-IDF v5.4 for a release with a Kabellos target
(or `--no-nic-firmware`); see "Network module firmware", and
[esp32link.md](esp32link.md), "Installing ESP-IDF".

```
$ sudo apt install dosfstools mtools iverilog
```

`zrelease check` reports which are missing. Nothing needs root.
