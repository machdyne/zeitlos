RTL_PICO = \
	rtl/sysctl.v \
	rtl/clk/pll0.v \
	rtl/clk/pll1.v \
	rtl/clk/pll0_25.v \
	rtl/clk/pll1_25.v \
	rtl/cpu/picorv32/picorv32.v \
	rtl/cpu/zeitlos32/zeitlos32.v \
	rtl/cpu/zeitlos32/zeitlos32_decode.v \
	rtl/cpu/zeitlos32/zeitlos32_alu.v \
	rtl/cpu/zeitlos32/zeitlos32_lsu.v \
	rtl/cpu/zeitlos32/zeitlos32_muldiv.v \
	rtl/cpu/zeitlos32/zeitlos32_muldiv_lean.v \
	rtl/cpu/zeitlos32p/zeitlos32p.v \
	rtl/cpu/zeitlos32ps/zeitlos32ps.v \
	rtl/cpu/zeitlos32ps/zeitlos32ps_alu.v \
	rtl/mtu.v \
	rtl/cache.v \
	rtl/cache_id.v \
	rtl/cache_split.v \
	rtl/cache_one.v \
	rtl/mpu.v \
	rtl/mpu_split.v \
	rtl/mpu_one.v \
	rtl/arbiter_vram.v \
	rtl/arbiter_main.v \
	rtl/arbiter_gfx.v \
	rtl/arbiter_dma.v \
	rtl/dma.v \
	rtl/mem/bram.v \
	rtl/mem/sram.v \
	rtl/mem/sdram_kianv.v \
	rtl/mem/qqspi.v \
	rtl/mem/vram.v \
	rtl/mem/glyph.v \
	rtl/spiflash.v \
	rtl/uart_null.v \
	rtl/ethmac_rmii.v \
	rtl/gpio.v \
	rtl/gpio_stream.v \
	rtl/gpio_i2cs.v \
	rtl/zfast.v \
	rtl/zfast_pad.v \
	rtl/csrs.v \
	rtl/esp32_rxfifo.v \
	rtl/socctl.v \
	rtl/rtc.v \
	rtl/trng.v \
	rtl/montmul.v \
	rtl/sha256.v \
	rtl/keccak.v \
	rtl/audio.v \
	rtl/audio_out.v \
	rtl/audio_mixer.v \
	rtl/audio_spdif.v \
	rtl/spim.v \
	rtl/gpu/gpu_raster.v \
	rtl/gpu/gpu_t2.v \
	rtl/gpu/gpu_ckfetch.v \
	rtl/gpu/zeitlos32g.v \
	rtl/gpu/gpu_vmux.v \
	rtl/gpu/gpu_blit.v \
	rtl/gpu/gpu_video.v \
	rtl/gpu/gpu_ddmi.v \
	rtl/gpu/tmds_encoder.v \
	rtl/gpu/tmds_enc_p.v \
	rtl/gpu/gpu_vchar.v \
	rtl/gpu/ddmi_island.v \
	rtl/uart.v \
	rtl/usb_hid.v \
	rtl/usb/usb_sie.v \
	rtl/usb/usb_port.v \
	rtl/usb/usb_xact.v \
	rtl/usb/usb_hid_compat.v \
	rtl/usb/usb_host.v \
	rtl/probe.v \
	rtl/ext/usb_hid_host/src/usb_hid_host.v \
	rtl/ext/usb_hid_host/src/usb_hid_host_rom.v \
	rtl/usb_cdc_uart.v \
	rtl/usbd_ep.v \
	rtl/xlink.v \
	rtl/ext/usb_cdc/usb_cdc.v \
	rtl/ext/usb_cdc/sie.v \
	rtl/ext/usb_cdc/phy_rx.v \
	rtl/ext/usb_cdc/phy_tx.v \
	rtl/ext/usb_cdc/ctrl_endp.v \
	rtl/ext/usb_cdc/bulk_endp.v \
	rtl/ext/usb_cdc/in_fifo.v \
	rtl/ext/usb_cdc/out_fifo.v

ifndef CABLE
	CABLE = dirtyJtag
endif

# RISC-V prefix forwarded to sw/bios and sw/os. Override for a
# multi-lib gcc, e.g. PREFIX=/opt/riscv/bin/riscv64-unknown-elf-
PREFIX ?= /opt/riscv32i/bin/riscv32-unknown-elf-

# Extra defines handed to the synthesis tool, on top of the
# -DBOARD_<X> and -D<FAMILY> the recipes below always pass.
#
# Empty for every ordinary build. It exists for release/zrelease, which
# passes -DZSPEC to make rtl/boards.vh use a generated define set
# instead of its own per-board `ifdef chain -- see that file's ZSPEC
# note for why a release needs to be able to build a board WITHOUT a
# feature, which a command-line -D cannot express.
EXTRA_DEFINES ?=

# ECP5 LUT mapper. `-abc9` is yosys's timing-driven mapper, which uses
# real ECP5 cell delays rather than counting LUT levels. It is the
# default because the legacy mapper (plain `abc -lut 4:7`) is
# depth-first: it finds the shallowest achievable mapping for the whole
# design and then recovers area under that ceiling, so whenever a
# change removes the deepest path it responds by spending LUT6/LUT7s
# on everything that just became near-critical. On this SoC that
# turned a 40-line blitter change into +1500 LUT4s; abc9 mapped the
# same two netlists to within six LUTs of each other.
#
# Costs a slower yosys step (roughly 1.5-2x). Correctness is not in
# question either way -- both mappers are equivalence-preserving.
#
# Override on the command line to compare:  make BOARD=obst ABC9=
ABC9 ?= -abc9

# openXC7 -- the Xilinx 7-series toolchain, used only by FAMILY=xc7
# boards (sergei_mx1, mozart_mx1). openXC7 1.0 or later: the
# prebuilt release package unpacked at $(OPENXC7) (docs/toolchain.md).
# yosys is the same one every other family uses; the package supplies
# place-and-route (nextpnr-xilinx, the 1.x "himbaechel" engine), the
# chip databases, prjxray-db, fasm2frames and xc7frames2bit. Its bin/
# entries are self-contained wrappers: nothing to source, no Python
# path to set.
OPENXC7 ?= /opt/openxc7
oxc7bin = $(if $(wildcard $(OPENXC7)/bin/$(1)),$(OPENXC7)/bin/$(1),$(1))
NEXTPNR_XILINX ?= $(call oxc7bin,nextpnr-xilinx)
FASM2FRAMES ?= $(call oxc7bin,fasm2frames)
XC7FRAMES2BIT ?= $(call oxc7bin,xc7frames2bit)
XRAY_DB ?= $(OPENXC7)/share/nextpnr/external/prjxray-db
# The package ships one chip database per DIE, not per part. A part
# name is die + package + speed grade (xc7a35tftg256-1), and the
# xc7a35t is the xc7a50t die, so it uses that database.
XC7_DIE = $(shell echo '$(PART)' | sed -E 's/^(xc7[aksz][0-9]+t?).*/\1/; s/^xc7a35t$$/xc7a50t/')

main: check zeitlos

check:
ifndef BOARD
	@echo must set BOARD variable \(make BOARD=obst\)
	@exit 1
endif

BOARD_LC = $(shell echo '$(BOARD)' | tr '[:upper:]' '[:lower:]')
BOARD_UC = $(shell echo '$(BOARD)' | tr '[:lower:]' '[:upper:]')


# Where the bitstream and everything alongside it lands.
#
# Overridable so that a build which is NOT your development build can
# be kept out of the way of one that is. release/zrelease sets
#
#   OUTDIR=output/releases/<board>
#
# and wipes that directory before each target, because two targets on
# one board (lakritz_gpio and lakritz_langkatze) would otherwise share
# a directory and a failed second build would leave the first one's
# soc.bit sitting there looking valid. Without this override that wipe
# would take your working bitstream with it.
#
# Anything using it must not assume the directory exists -- every
# recipe below mkdir -p's it.
OUTDIR ?= output/$(BOARD_LC)

ifeq ($(BOARD_LC), riegel)
	FAMILY = ice40
	DEVICE = hx4k
	PACKAGE = bg121
	PCF = riegel.pcf
	PROG = ldprog -s
	FLASH = ldprog -f
else ifeq ($(BOARD), eis)
	FAMILY = ice40
	DEVICE = hx4k
	PACKAGE = bg121
	PCF = eis.pcf
	PROG = ldprog -is
	FLASH = ldprog -if
else ifeq ($(BOARD), kolibri)
	FAMILY = ice40
	DEVICE = hx4k
	PACKAGE = bg121
	PCF = kolibri.pcf
	PROG = ldprog -Ks
	FLASH = ldprog -Kf
else ifeq ($(BOARD), bonbon)
	FAMILY = ice40
	DEVICE = up5k
	PACKAGE = sg48
	PCF = bonbon.pcf
	PROG = ldprog -bs
	FLASH = ldprog -bf
else ifeq ($(BOARD), keks)
	FAMILY = ice40
	DEVICE = hx8k
	PACKAGE = ct256
	PCF = keks.pcf
	PROG = ldprog -ks
	FLASH = ldprog -kf
else ifeq ($(BOARD), kuchen_v0)
	FAMILY = ice40
	DEVICE = hx8k
	PACKAGE = ct256
	PCF = kuchen_v0.pcf
	PROG = ldprog -s
	FLASH = ldprog -f
else ifeq ($(BOARD), kuchen)
	FAMILY = ice40
	DEVICE = hx8k
	PACKAGE = ct256
	PCF = kuchen_v1.pcf
	PROG = ldprog -s
	FLASH = ldprog -f
else ifeq ($(BOARD), brot)
	FAMILY = ice40
	DEVICE = up5k
	PACKAGE = sg48
	PCF = brot_v4.pcf
	PROG = ldprog -s
	FLASH = ldprog -f
else ifeq ($(BOARD), krote)
	FAMILY = ice40
	DEVICE = hx4k
	PACKAGE = bg121
	PCF = krote.pcf
	PROG = ldprog -s
	FLASH = ldprog -f
else ifeq ($(BOARD), icoboard)
	FAMILY = ice40
	DEVICE = hx8k
	PACKAGE = ct256
	PCF = icoboard.pcf
	PROG = icoprog -p < output/soc.bit
	FLASH = icoprog -f < output/soc.bit
	FLASH_OFFSET = -O
else ifeq ($(BOARD), schoko)
	# Machdyne Schoko V1 (ECP5 45F, 32MB SDRAM). docs/boards.md.
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = schoko_v1.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), konfekt)
	# Machdyne Konfekt V0 (ECP5 12F, 32MB SDRAM). docs/boards.md.
	FAMILY = ecp5
	DEVICE = 12k
	PACKAGE = CABGA256
	LPF = konfekt_v0.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), minze)
	FAMILY = ecp5
	DEVICE = 12k
	PACKAGE = CABGA256
	LPF = minze_v1.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), vanille)
	FAMILY = ecp5
	DEVICE = 12k
	PACKAGE = TQFP144
	LPF = vanille_v2.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), obst)
	FAMILY = ecp5
	DEVICE = 12k
	PACKAGE = CABGA256
	LPF = obst_v0.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
	# 1MB of SRAM (some have 2MB): the small build of the core apps,
	# and the RAM rule at 1MB (docs/flash_apps.md, "Two sizes of
	# machine").
	CORE_TIER = small
else ifeq ($(BOARD), lakritz)
	FAMILY = ecp5
	DEVICE = 25k
	PACKAGE = CABGA256
	LPF = lakritz_v0.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), mozart_ml0)
	# Mozart with the Sechzig ML0 module: the ML1 module on an LFE5U-25F,
	# same balls, so the ML1 pin file. docs/boards.md.
	FAMILY = ecp5
	DEVICE = 25k
	PACKAGE = CABGA256
	LPF = mozart_ml1.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), mozart_ml1)
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = mozart_ml1.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), mozart_ml2)
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = mozart_ml2.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
	# DDR3 main memory: the files are added below, for every DDR3_BOARDS.
else ifeq ($(BOARD), noir)
	# Machdyne Noir V0 (ECP5 45F, 256MB DDR3L). The DDR3 is wired as on
	# the Sechzig ML2, so it builds like mozart_ml2: DDR3 sources and
	# the minimal DDR3 BIOS (DDR3_BOARDS below). docs/boards.md.
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = noir_v0.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), klinge)
	# Machdyne Klinge V1 (ECP5 25F, 512MB DDR3L, 2x RMII, headless).
	# The DDR3 is wired as on the Sechzig ML2, so it is a DDR3_BOARDS
	# board (below). Most Klinges are 25F; DEVICE=12k for a 12F one.
	# docs/boards.md.
	FAMILY = ecp5
	DEVICE ?= 25k
	PACKAGE = CABGA256
	LPF = klinge_v1.lpf
	PROG = openFPGALoader -c $(CABLE)
	FLASH = openFPGALoader -v -c $(CABLE) -f
	FLASH_OFFSET = -o
	# Headless, but it keeps every core app: wm is there for remote
	# desktop, and init does not start it without a display.
else ifeq ($(BOARD), sergei_ml0)
	# Sergei with the Sechzig ML0 module: the ML1 module on an LFE5U-25F,
	# same balls, so the ML1 pin file. docs/boards.md.
	FAMILY = ecp5
	DEVICE = 25k
	PACKAGE = CABGA256
	LPF = sergei_ml1.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), sergei_ml1)
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = sergei_ml1.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
else ifeq ($(BOARD), sergei_mx1)
	# Sechzig MX1 (Artix-7 XC7A35T-FTG256, 32 MB SDRAM, 4 MB flash) in a
	# Sergei carrier. docs/boards.md; the pins are boards/sergei_mx1.xdc.
	FAMILY = xc7
	# -1 on purpose. MX1 modules are usually built with the -2 part
	# (XC7A35T-2FTG256C), but some carry a -1, and a design placed and
	# timed against -1 meets timing on both. A -2-only build would not.
	# The chipdb is per part name (chipdb/<PART>.bin); override with
	# PART=xc7a35tftg256-2 to time against the faster part.
	PART = xc7a35tftg256-1
	FPGA_PART = xc7a35tftg256
	XDC = sergei_mx1.xdc
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -c dirtyJtag -f --fpga-part $(FPGA_PART)
	FLASH_OFFSET = -o
	# The bitstream is a fixed 2.09 MB, so the Zeitlos region starts at
	# 3 MB: the top megabyte of the 4 MB part. KEEP IN SYNC with
	# `FLASH_BASE in rtl/boards.vh (docs/boot.md).
	FLASH_BASE = 0x300000
	# The BIOS's stack shares its 8 KB block RAM with the image. Leave
	# out the xfer receiver to make room, and refuse to build a BIOS with
	# less than 512 bytes of stack.
	BIOS_FLAGS = -DBIOS_NO_XFER
	BIOS_MIN_STACK = 512
else ifeq ($(BOARD), mozart_mx1)
	# The same module in a Mozart carrier.
	FAMILY = xc7
	PART = xc7a35tftg256-1
	FPGA_PART = xc7a35tftg256
	XDC = mozart_mx1.xdc
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -c dirtyJtag -f --fpga-part $(FPGA_PART)
	FLASH_OFFSET = -o
	FLASH_BASE = 0x300000
	# The BIOS's stack shares its 8 KB block RAM with the image. Leave
	# out the xfer receiver to make room, and refuse to build a BIOS with
	# less than 512 bytes of stack.
	BIOS_FLAGS = -DBIOS_NO_XFER
	BIOS_MIN_STACK = 512
else ifeq ($(BOARD), sergei_ml2)
	FAMILY = ecp5
	DEVICE = 45k
	PACKAGE = CABGA256
	LPF = sergei_ml2.lpf
	PROG = openFPGALoader -c dirtyJtag
	FLASH = openFPGALoader -v -c dirtyJtag -f
	FLASH_OFFSET = -o
	# DDR3 main memory: the files are added below, for every DDR3_BOARDS.
else ifeq ($(BOARD), ulx3s)
	FAMILY = ecp5
	# Same 12/25/45/85K PCB and LPF; DEVICE picks the fitted chip.
	# Default matches upstream (25k) -- pass DEVICE=85k on an 85F board.
	DEVICE ?= 25k
	PACKAGE = CABGA381
	LPF = ulx3s.lpf
	PROG = openFPGALoader -b ulx3s
	FLASH = openFPGALoader -v -b ulx3s -f
		# Placement seed. This design sits close to 48MHz on the 85F, and
	# which seed meets it is luck: the spread across seeds is roughly
	# 45-50MHz, and nextpnr's default is among the ones that miss. A
	# bitstream that misses timing programs fine and then misbehaves
	# intermittently, so a seed known to meet it is pinned here.
	# Re-check after any RTL or pin change (`make ... timing`), and
	# override with PNR_SEED= on the command line.
	PNR_SEED ?= 10
FLASH_OFFSET = -o
else ifeq ($(BOARD), lebkuchen)
	FAMILY = gatemate
	DEVICE = ccgma1
	CABLE = dirtyJtag
	CCF = boards/lebkuchen_v0.ccf
	SYNTH = ~/work/fpga/gatemate/oss-cad-suite/bin/yosys
	PR = ~/work/fpga/gatemate/oss-cad-suite/bin/nextpnr-himbaechel
	PACK = ~/work/fpga/gatemate/oss-cad-suite/bin/gmpack
	PROG = openFPGALoader -c $(CABLE)
else ifeq ($(BOARD), kolsch)
	FAMILY = gatemate
	DEVICE = ccgma1
	CABLE = dirtyJtag
	CCF = boards/kolsch_v2.ccf
	SYNTH = ~/work/fpga/gatemate/oss-cad-suite/bin/yosys
	PR = ~/work/fpga/gatemate/oss-cad-suite/bin/nextpnr-himbaechel
	PACK = ~/work/fpga/gatemate/oss-cad-suite/bin/gmpack
	PROG = openFPGALoader -c $(CABLE)
endif

# An unknown BOARD matches no block above and leaves every board variable
# empty -- FAMILY, FLASH, LPF. Nothing then failed until a recipe needed
# one, and the error named the wrong thing: `make BOARD=sechzig_ml2
# dev-flash` built all the software, then tried to run
# "1048576 sw/os/kernel.bin" as a command (FLASH empty). Every block
# sets FAMILY, so an empty FAMILY means no block matched: stop now, and
# say so. No BOARD at all is left to `check` -- clean, apps and
# tftp-dist need none. The list is read from this file, so it cannot
# go stale.
ifdef BOARD
ifeq ($(FAMILY),)
KNOWN_BOARDS := $(shell sed -n 's/^\(else \)*ifeq (\$$(BOARD), *\([a-z0-9_]*\)).*/\2/p' $(firstword $(MAKEFILE_LIST)))
$(error Unknown BOARD '$(BOARD)'. Boards: $(KNOWN_BOARDS))
endif
endif

# DDR3 main memory (docs/ddr3.md), for every board with the Sechzig ML2
# module. ONE list, so the boards cannot drift apart. Only these boards
# build the files: they instantiate ECP5 DDR primitives, which other
# families' synthesis has no business seeing. sw/bios/Makefile and
# sw/bios/bios.c keep the same list, to build these boards' minimal
# DDR3 BIOS.
DDR3_BOARDS = mozart_ml2 sergei_ml2 noir klinge
ifneq ($(filter $(BOARD),$(DDR3_BOARDS)),)
RTL_PICO += \
		rtl/clk/pll2.v \
		rtl/mem/ddr3.v \
		rtl/mem/ddr3_ctrl.v \
		rtl/mem/ddr3_phy_ecp5.v \
		rtl/mem/ddr3_rdasm.v \
		rtl/mem/ddr3_clk.v \
		rtl/mem/ddr3_phy_init.v
endif

# DDR3 boards elaborate first and round-trip the design through RTLIL,
# so synth_ecp5 starts from netlists that carry no Verilog AST.
#
# Yosys 0.69 (oss-cad-suite 2026-10-01) re-elaborates sysctl from its
# AST in synth_ecp5's last `hierarchy -check`, when the DDR3 PHY's
# parameterised DQSBUFM blackboxes are derived there -- long after
# everything was flattened and the submodules purged -- and fails:
#   Reprocessing module sysctl because instantiated module
#     $paramod$...\DQSBUFM has become available.
#   ERROR: Module `\gpu_cursor' referenced in module `\sysctl' ...
# Yosys 0.63 did not, and no non-DDR3 board instantiates a
# parameterised blackbox that late. A module read back from RTLIL has
# no AST to re-elaborate from, so the final pass derives the blackbox
# and leaves sysctl alone. The netlist is otherwise the same flow.
ifneq ($(filter $(BOARD),$(DDR3_BOARDS)),)
YOSYS_PRE = hierarchy -top sysctl; write_rtlil $(OUTDIR)/elab.il; design -reset; read_rtlil $(OUTDIR)/elab.il; 
endif

# Artix-7: the MMCM wrappers. Only these boards read them -- they
# instantiate Xilinx primitives no other family's synthesis knows.
ifeq ($(FAMILY), xc7)
RTL_PICO += \
		rtl/clk/pll0_xc7.v \
		rtl/clk/pll1_xc7.v
endif

FAMILY_UC = $(shell echo '$(FAMILY)' | tr '[:lower:]' '[:upper:]')

zeitlos: check zeitlos_pico bios soc os apps

ifeq ($(FAMILY), ice40)
zeitlos_pico: zeitlos_ice40_pico
else ifeq ($(FAMILY), ecp5)
zeitlos_pico: zeitlos_ecp5_pico
else ifeq ($(FAMILY), gatemate)
zeitlos_pico: zeitlos_gatemate_pico
else ifeq ($(FAMILY), xc7)
zeitlos_pico: zeitlos_xc7_pico
endif

# Build logs. Both tools keep printing to the terminal; -l/--log
# additionally writes the FULL log to a file, which is what -q on the
# yosys line would otherwise throw away.
#
# Worth having because the things you need after a build are the things
# that scroll past during one: the post-pack utilisation table, and
# nextpnr's critical path report when a clock fails timing. Neither is
# in --report, which carries totals rather than the path.
#
#   $(OUTDIR)/synth.log   yosys: cell counts, inferred RAM/DSP,
#                         every "Warning:" the run produced
#   $(OUTDIR)/pnr.log     nextpnr: device utilisation, Max frequency
#                         per clock, and the critical path breakdown
#                         for each
#
# OUTDIR is output/<board> for an ordinary build; see its definition
# above. To find why a clock missed:
#   grep -A40 "Critical path report for clock" output/obst/pnr.log
#
# The logs are truncated per run, so what is in them always belongs to
# the bitstream sitting next to them.
SYNTH_LOG = $(OUTDIR)/synth.log
PNR_LOG = $(OUTDIR)/pnr.log

# ---------------------------------------------------------------------
# Synthesis as a real file, and a bitstream that says where it came from.
#
# zeitlos_ecp5_pico / bios / soc used to be command targets with no
# file prerequisites: naming one always ran its recipe, not naming it
# never did. That made `make soc` the packing step by design -- it
# consumed whatever soc.config sat in output/, and output/ is not in
# git. Two things then go wrong:
#
#   1. A change to RTL, boards.vh, the pin constraint, DEVICE, or
#      PNR_SEED is invisible to `make soc`. The common case is a
#      branch switch: git checkout of an older boards.vh does not
#      make that file newer, so make packs a netlist that no longer
#      matches the tree.
#   2. The resulting soc.bit carries no record of the commit, the
#      BIOS, or the seed that produced it. Two bitstreams of the
#      same name cannot be told apart.
#
# `make zeitlos` is still the full path (check, synth, bios, pack,
# os, apps). `make soc` is still the fast path when nothing changed.
# What is new is that packing without knowing is no longer possible.
#
# The stamp is the same pattern as sw/apps/net/Makefile's
# .net_config_selected: FORCE so the recipe always runs, but the
# file is only rewritten when BOARD/DEVICE/PACKAGE/EXTRA_DEFINES/
# ABC9/PNR_SEED actually changed, so repeating the same command
# does not look like a config change.
#
# The content hash is the other half. make compares mtimes; a hash
# of the synthesis inputs (RTL, boards.vh, csrs.vh, the constraint
# file, the stamp) does not. Written at the end of synthesis, and
# recomputed by `soc` before packing -- a mismatch resynthesizes
# even if every timestamp says not to.
#
# boards.vh and csrs.vh are `include'd from sysctl.v and are NOT
# in RTL_PICO, which is why they are listed separately. openssl
# rather than sha256sum/shasum so the same command works on macOS
# and Linux.
# ---------------------------------------------------------------------
SOC_CONFIG_STAMP = $(OUTDIR)/.soc_config
SOC_INPUTS_HASH  = $(OUTDIR)/soc.inputs.sha256
# The same, of the netlist: written after synthesis, and what soc.config
# takes its hash from once it is placed and routed -- by pnr_again too,
# when the first seed never finished (PNR_LIMIT) and left none.
SOC_JSON_HASH    = $(OUTDIR)/soc.json.inputs.sha256

# File-level dependencies are wired for ecp5, which is what this
# Makefile can actually rebuild here. ice40 and gatemate keep their
# original command targets: the ice40 .pcf files are not in this
# tree, so listing them as prerequisites would make `make BOARD=keks`
# fail before nextpnr ever ran, and gatemate already packs inside
# zeitlos_gatemate_pico (`soc` is a no-op).
ifeq ($(FAMILY), ecp5)
SOC_CONSTRAINT = boards/$(LPF)
SOC_SYNTH_INPUTS = $(RTL_PICO) rtl/boards.vh rtl/csrs.vh $(SOC_CONSTRAINT) sw/t2fw/t2fw.hex \
	sw/t2fw/t2fw_tex.hex rtl/gpu/t2_recip.hex tools/ddmi/pin_serialiser.py
endif
# xc7: the same, plus the BIOS, which is part of the netlist on this
# family (rtl/mem/bram.v reads it at synthesis).
ifeq ($(FAMILY), xc7)
SOC_SYNTH_INPUTS = $(RTL_PICO) rtl/boards.vh rtl/csrs.vh boards/$(XDC) sw/bios/bios.hex
endif

FORCE:

$(SOC_CONFIG_STAMP): FORCE
	@mkdir -p $(OUTDIR)
	@cur="BOARD=$(BOARD) DEVICE=$(DEVICE) PACKAGE=$(PACKAGE) EXTRA_DEFINES=$(EXTRA_DEFINES) JUMP=$(JUMP) ABC9=$(ABC9) PNR_SEED=$(PNR_SEED) PART=$(PART) XC7_DSP=$(XC7_DSP) XC7_LUTRAM=$(XC7_LUTRAM)"; \
	if [ ! -f $@ ] || [ "$$(cat $@)" != "$$cur" ]; then \
		echo "$$cur" > $@; \
	fi

# The 45F and 85F chips: the screen modes' 800x600, 1024x768 and native
# 1280x720 (rtl/boards.vh's VIDEO_WIDE, docs/screen_modes.md), which
# need 32K words of VRAM. DEVICE is in the config stamp, so changing it
# resynthesises.
ifneq ($(filter 45k 85k,$(DEVICE)),)
DEVICE_DEFINES = -DECP5_BIG
endif

# Default `bios` target also builds bios_seed.hex, which ecpbram/icebram
# need. Recursing without a target is what the old `bios:` recipe did.
# The BIOS block RAM, in 32-bit words: 2048 (8 KB) unless the board's
# block says otherwise. ONE number, given to both sides -- the BIOS build
# (hex image size, and the stack, which starts at the top of this RAM)
# and, on families that build the BIOS in at synthesis, the RTL (the
# RAM's size and its address decode). Four places used to assume 8 KB
# independently; making only some of them bigger put the stack at an
# address nothing answered.
BRAM_WORDS ?= 2048
BIOS_FLAGS ?=
BIOS_MIN_STACK ?= 0

sw/bios/bios.hex: FORCE
	$(MAKE) -C sw/bios BOARD=$(BOARD_UC) FAMILY=$(FAMILY_UC) PREFIX=$(PREFIX) BRAM_WORDS=$(BRAM_WORDS) BIOS_FLAGS="$(BIOS_FLAGS)" BIOS_MIN_STACK=$(BIOS_MIN_STACK)

bios: sw/bios/bios.hex

# T2's geometry firmware (docs/zgl_t2.md): rtl/gpu/gpu_t2.v reads it at
# synthesis, so it is one of every ECP5 board's SOC_SYNTH_INPUTS. It is
# not checked in; built here, a fresh clone could not synthesize. Like
# the BIOS, the recursion leaves t2fw.hex untouched when nothing changed.
# Two of them: t2fw.hex, and t2fw_tex.hex for T2 with textures
# (`T2_TEX_LOG2); one recursion makes both.
sw/t2fw/t2fw.hex: FORCE
	$(MAKE) -C sw/t2fw CROSS=$(PREFIX)
sw/t2fw/t2fw_tex.hex: sw/t2fw/t2fw.hex

# T2's reciprocal table for textures (rtl/gpu/gpu_t2.v RECIP_HEX), made
# by its script like the firmware is made (hex files are not checked in)
rtl/gpu/t2_recip.hex: rtl/gpu/gen_t2_recip.py
	python3 rtl/gpu/gen_t2_recip.py > $@

ifeq ($(FAMILY), ice40)
zeitlos_ice40_pico:
	mkdir -p $(OUTDIR)
	yosys $(EXTRA_DEFINES) -DBOARD_$(BOARD_UC) -DICE40 -q -l $(SYNTH_LOG) -p \
		"synth_ice40 -top sysctl -json $(OUTDIR)/soc.json" $(RTL_PICO)
	nextpnr-ice40 --$(DEVICE) --package $(PACKAGE) --pcf boards/$(PCF) \
		--asc $(OUTDIR)/soc.txt --json $(OUTDIR)/soc.json \
		-l $(PNR_LOG) \
		--pcf-allow-unconstrained --opt-timing --ignore-loops
else ifeq ($(FAMILY), ecp5)
# Place and route, from the netlist in $(OUTDIR)/soc.json. The seed
# that was used goes in $(OUTDIR)/pnr.seed, for soc.bit.prov.
#
# PNR_LIMIT goes in front of nextpnr: a release build's `timeout`, since
# on a nearly full part some seeds never finish routing (release/lib/
# build.py, "a seed that does not route").
PNR_LIMIT ?=
ECP5_PNR = $(PNR_LIMIT) nextpnr-ecp5 --$(DEVICE) --package $(PACKAGE) --lpf boards/$(LPF) \
		--json $(OUTDIR)/soc.json \
		--report $(OUTDIR)/report.txt \
		--textcfg $(OUTDIR)/soc.config \
		-l $(PNR_LOG) \
		$(if $(PNR_SEED),--seed $(PNR_SEED),) \
		--timing-allow-fail --ignore-loops

# The screen modes' 378 MHz serialiser, where it runs in the fabric (an
# HDMI bank without ODDRX2F), pinned beside the HDMI pins on the boards
# whose pin columns tools/ddmi/pin_serialiser.py knows; elsewhere, and
# in builds without it, the netlist is left as it is.
ECP5_PIN = python3 tools/ddmi/pin_serialiser.py $(OUTDIR)/soc.json boards/$(LPF) $(DEVICE) $(PACKAGE)

$(OUTDIR)/soc.config: $(SOC_SYNTH_INPUTS) $(SOC_CONFIG_STAMP)
	mkdir -p $(OUTDIR)
	yosys $(EXTRA_DEFINES) $(JUMP_DEFINES) $(DEVICE_DEFINES) -DBOARD_$(BOARD_UC) -DECP5 -q -l $(SYNTH_LOG) -p \
		"$(YOSYS_PRE)synth_ecp5 $(ABC9) -top sysctl -json $(OUTDIR)/soc.json" $(RTL_PICO)
	@{ cat $(SOC_CONFIG_STAMP); cat $(SOC_SYNTH_INPUTS); } | openssl dgst -sha256 | awk '{print $$NF}' > $(SOC_JSON_HASH)
	$(ECP5_PIN)
	$(ECP5_PNR)
	@echo "$(or $(PNR_SEED),default)" > $(OUTDIR)/pnr.seed
	@cp $(SOC_JSON_HASH) $(SOC_INPUTS_HASH)
	@echo
	@tools/pnr_timing.sh $(PNR_LOG) $(BOARD_LC)

# Place and route AGAIN, with another seed, from the netlist already in
# $(OUTDIR) -- no synthesis:
#
#   make pnr_again BOARD=... OUTDIR=... PNR_SEED=3 && make soc BOARD=... OUTDIR=...
#
# This is release/zrelease's retry when a seed misses timing (docs/
# releases.md). Give PNR_SEED to this target only: on `soc` it would
# change the config stamp and resynthesise. soc.bit.prov reports the
# seed from pnr.seed, so it names the one that produced the bitstream.
pnr_again:
	@test -f $(OUTDIR)/soc.json || { echo "pnr_again: no $(OUTDIR)/soc.json -- build first"; exit 1; }
	$(ECP5_PIN)
	$(ECP5_PNR)
	@if [ -f $(SOC_JSON_HASH) ]; then cp $(SOC_JSON_HASH) $(SOC_INPUTS_HASH); fi
	@echo "$(or $(PNR_SEED),default)" > $(OUTDIR)/pnr.seed
	@echo
	@tools/pnr_timing.sh $(PNR_LOG) $(BOARD_LC)

# The screen modes' serialiser alone, at this board's HDMI pins, placed
# and routed: about ten seconds, for what a full build takes minutes to
# show (rtl/gpu/bench/ser_pin_top.v) -- the 378 MHz one pinned beside
# the pins, or the ODDRX2F one and its edge clock, as rtl/boards.vh has
# the board. SER_SEEDS="1 2 3" tries more seeds; every one should pass,
# and by much the same margin.
SER_DIR = $(OUTDIR)/serialiser
SER_SEEDS ?= 1
.PHONY: serialiser_timing
serialiser_timing:
	@mkdir -p $(SER_DIR)
	@{ echo 'FREQUENCY PORT "CLK_48" 48 MHZ;'; grep -E '"DDMI_(CK|D0|D1|D2)_P"' boards/$(LPF); } > $(SER_DIR)/ser.lpf
	@yosys -q -DBOARD_$(BOARD_UC) -DECP5 -DOSC48 -DVIDEO_MODES -l $(SER_DIR)/synth.log -p \
		"read_verilog -I rtl rtl/gpu/bench/ser_pin_top.v rtl/gpu/gpu_vchar.v rtl/gpu/tmds_enc_p.v rtl/gpu/ddmi_island.v rtl/clk/pll1.v; synth_ecp5 -top sysctl -json $(SER_DIR)/ser.json" > /dev/null
	@python3 tools/ddmi/pin_serialiser.py $(SER_DIR)/ser.json $(SER_DIR)/ser.lpf $(DEVICE) $(PACKAGE)
	@for s in $(SER_SEEDS); do \
		nextpnr-ecp5 --$(DEVICE) --package $(PACKAGE) --lpf $(SER_DIR)/ser.lpf --json $(SER_DIR)/ser.json \
			--textcfg $(SER_DIR)/ser.config -l $(SER_DIR)/pnr.log --seed $$s \
			--lpf-allow-unconstrained --timing-allow-fail --ignore-loops > /dev/null 2>&1; \
		grep -E "^ERROR" $(SER_DIR)/pnr.log; \
		grep -E "Promoted .* ECLK" $(SER_DIR)/pnr.log | sed 's/Info: //'; \
		echo "seed $$s: $$(grep -E 'Max frequency for clock.*(bclk|sclk)' $(SER_DIR)/pnr.log | tail -1 | sed "s/.*gpu_video_i\.//; s/'//")"; \
	done

zeitlos_ecp5_pico: $(OUTDIR)/soc.config

# Content-hash gate. Separate from `soc` so the packing recipe does
# not contain $(MAKE): GNU make -n still executes any recipe line
# that invokes a sub-make, and packing from `make -n` would be a
# nasty surprise. This target always runs (FORCE); if the recorded
# hash does not match the tree, it rebuilds soc.config even when
# every mtime says the netlist is current.
$(OUTDIR)/.soc_inputs_ok: FORCE $(SOC_CONFIG_STAMP)
	@cur=`{ cat $(SOC_CONFIG_STAMP); cat $(SOC_SYNTH_INPUTS); } | openssl dgst -sha256 | awk '{print $$NF}'`; \
	reg=`cat $(SOC_INPUTS_HASH) 2>/dev/null`; \
	if [ -z "$$reg" ] || [ "$$cur" != "$$reg" ]; then \
		echo "soc: input hash $$cur does not match recorded $${reg:-<none>} -- resynthesizing"; \
		$(MAKE) --no-print-directory -B BOARD=$(BOARD) DEVICE=$(DEVICE) PACKAGE=$(PACKAGE) \
			EXTRA_DEFINES="$(EXTRA_DEFINES)" ABC9="$(ABC9)" PNR_SEED="$(PNR_SEED)" \
			PREFIX="$(PREFIX)" OUTDIR="$(OUTDIR)" $(OUTDIR)/soc.config; \
	fi
else ifeq ($(FAMILY), gatemate)
# Gatemate packs inside this target already (gmpack writes soc.bit);
# `soc` below stays a no-op. Left as a command target, same as before.
zeitlos_gatemate_pico:
	mkdir -p $(OUTDIR)
	$(SYNTH) $(EXTRA_DEFINES) -DBOARD_$(BOARD_UC) -DGATEMATE -q -l $(SYNTH_LOG) -p \
		"read -sv $(RTL_PICO); synth_gatemate -top sysctl -luttree -nomult \
			-nomx8 -json $(OUTDIR)/soc.json"
	$(PR) --device CCGM1A1 --json $(OUTDIR)/soc.json --vopt ccf=$(CCF) --vopt out=$(OUTDIR)/soc.txt --router router2 -l $(PNR_LOG)
	$(PACK) $(OUTDIR)/soc.txt $(OUTDIR)/soc.bit
else ifeq ($(FAMILY), xc7)
CHIPDB ?= $(OPENXC7)/chipdb/chipdb-$(XC7_DIE).bin

# Multipliers in LUTs rather than DSP48E1s, for now. On Kirsch a
# DSP48E1 behind the CPU's fast multiplier hung it; the CPU's is off
# (`NO_CPU_MUL_FAST), and this keeps the others -- audio, the mixer,
# the blitter -- from being the next unexplained fault during bring-up.
# Measured on sergei_mx1: ~1,100 LUTs (55% -> 60%). `make XC7_DSP=`
# lets DSPs back in, which is the test to run once the board boots.
XC7_DSP ?= -nodsp

# No distributed (LUT) RAM. openXC7's support for it is incomplete --
# nextpnr-xilinx issue #20, "Limited support for Distributed Memory /
# LUTRAM"; its 0.9.0 release fixes RAM32M/RAM64M INIT interleaving and
# turns some unsupported LUT RAM from a silent mis-build into an error.
# With LUT RAM allowed, yosys puts the CPU's register file (22 RAM64M)
# and the console UART's TX/RX FIFOs (RAM32M) there, among others; on
# sergei_mx1 that gave a CPU that ran a few instructions and a console
# printing wrong bytes, differently on every build. Without it those
# memories become flip-flops, or block RAM where large. `make
# XC7_LUTRAM=` lets LUT RAM back in, to test a newer openXC7.
XC7_LUTRAM ?= -nolutram

# The chip database comes with the openXC7 package; say so plainly if it
# is not where we look, rather than letting nextpnr fail on a path.
$(CHIPDB):
	@echo "*** no openXC7 chip database at $(CHIPDB)."
	@echo "*** Install the openXC7 1.x release package at $(OPENXC7) (docs/toolchain.md),"
	@echo "*** or point OPENXC7= (or CHIPDB=) at it."
	@exit 1

# The BIOS is built FIRST on this family: there is no ecpbram for the
# Xilinx bitstream, so rtl/mem/bram.v reads sw/bios/bios.hex at
# synthesis and the BIOS is part of the gateware from then on. A BIOS
# change therefore needs a resynthesis to reach the board.
#
# `delete t:$$print t:$$scopeinfo` drops cells that are not hardware --
# what yosys keeps for $$display, and hierarchy metadata. nextpnr-ecp5
# ignores them; nextpnr-xilinx tries to place them and fails. The `\$$`
# is load-bearing: the -p argument is a double-quoted SHELL string, and
# a bare $$print would be expanded by the shell to nothing.
# A FILE target, soc.fasm, so that `make flash` after `make` does not
# synthesize and route again: it reruns only when an input (the RTL,
# the board's defines, the XDC, the BIOS, the chipdb) is newer, or a
# build setting recorded in $(SOC_CONFIG_STAMP) changed. The BIOS's own
# rule always recurses into sw/bios but leaves bios.hex untouched when
# nothing there changed, so it only triggers this when it should.
zeitlos_xc7_pico: $(OUTDIR)/soc.fasm

$(OUTDIR)/soc.fasm: $(SOC_SYNTH_INPUTS) $(CHIPDB) $(SOC_CONFIG_STAMP)
	mkdir -p $(OUTDIR)
	yosys $(EXTRA_DEFINES) -DBOARD_$(BOARD_UC) -DXC7 -DBRAM_WORDS=$(BRAM_WORDS) $(if $(XC7_LUTRAM),-DXC7_NOLUTRAM,) -q -l $(SYNTH_LOG) -p \
		"synth_xilinx -family xc7 $(ABC9) $(XC7_DSP) $(XC7_LUTRAM) -flatten -top sysctl; \
			delete t:\$$print t:\$$scopeinfo; \
			write_json $(OUTDIR)/soc.json" $(RTL_PICO)
	@# openXC7 1.x: the part by name, constraints and FASM as engine
	@# options (-o), not the 0.9 line's --xdc/--fasm.
	$(NEXTPNR_XILINX) --device $(PART) --chipdb $(CHIPDB) \
		--json $(OUTDIR)/soc.json \
		-o xdc=boards/$(XDC) \
		-o fasm=$(OUTDIR)/soc.fasm \
		-l $(PNR_LOG) \
		$(if $(PNR_SEED),--seed $(PNR_SEED),) \
		--ignore-loops
	@echo
	@tools/pnr_timing.sh $(PNR_LOG) $(BOARD_LC)
endif

ifeq ($(FAMILY), ice40)
soc:
	icebram sw/bios/bios_seed.hex sw/bios/bios.hex < \
		$(OUTDIR)/soc.txt | icepack > $(OUTDIR)/soc.bit

else ifeq ($(FAMILY), gatemate)
soc:
	echo
else ifeq ($(FAMILY), xc7)
soc: check $(OUTDIR)/soc.bit

$(OUTDIR)/soc.bit: $(OUTDIR)/soc.fasm
	@command -v $(FASM2FRAMES) >/dev/null 2>&1 || test -x "$(FASM2FRAMES)" || { echo "*** cannot run fasm2frames ($(FASM2FRAMES)). Under sudo, PATH is reset: build unprivileged, or sudo -E env PATH=\"\$$PATH\" make ..."; exit 1; }
	$(FASM2FRAMES) --part $(PART) --db-root $(XRAY_DB)/artix7 \
		$(OUTDIR)/soc.fasm > $(OUTDIR)/soc.frames
	$(XC7FRAMES2BIT) --part_file $(XRAY_DB)/artix7/$(PART)/part.yaml \
		--part_name $(PART) \
		--frm_file $(OUTDIR)/soc.frames \
		--output_file $(OUTDIR)/soc.bit
else ifeq ($(FAMILY), ecp5)
soc: check $(OUTDIR)/soc.config $(OUTDIR)/.soc_inputs_ok sw/bios/bios.hex
	ecpbram -i $(OUTDIR)/soc.config \
		-o $(OUTDIR)/soc_final.config \
		-f sw/bios/bios_seed.hex \
		-t sw/bios/bios.hex
	ecppack -v --compress --freq 2.4 $(BOOTADDR_FLAG) $(OUTDIR)/soc_final.config \
		--bit $(OUTDIR)/soc.bit
	@desc=`git describe --always --dirty 2>/dev/null || echo unknown`; \
	inhash=`cat $(SOC_INPUTS_HASH)`; \
	biosmd5=`openssl dgst -md5 sw/bios/bios.hex | awk '{print $$NF}'`; \
	bitmd5=`openssl dgst -md5 $(OUTDIR)/soc.bit | awk '{print $$NF}'`; \
	clk=`grep -E "Max frequency for clock" $(PNR_LOG) | grep -v ro_clk | grep clk48mhz | tail -1 | sed 's/^Info: //'`; \
	if [ -z "$$clk" ]; then clk=`grep -E "Max frequency for clock" $(PNR_LOG) | grep -v ro_clk | tail -1 | sed 's/^Info: //'`; fi; \
	printf '%s\n' \
		"git: $$desc" \
		"inputs: $$inhash" \
		"bios.md5: $$biosmd5" \
		"soc.bit.md5: $$bitmd5" \
		"BOARD=$(BOARD) DEVICE=$(DEVICE) PNR_SEED=`cat $(OUTDIR)/pnr.seed 2>/dev/null || echo '$(PNR_SEED)'`" \
		"clk: $$clk" \
		> $(OUTDIR)/soc.bit.prov; \
	if echo "$$desc" | grep -q dirty; then \
		echo; \
		echo "*** DIRTY TREE -- $(OUTDIR)/soc.bit is not the bitstream of any commit."; \
		echo "*** git describe: $$desc"; \
		echo "*** Commit or stash before treating this file as a release artifact."; \
		echo; \
	fi; \
	echo "soc: $$desc  md5=$$bitmd5"
endif

ifeq ($(FAMILY), ice40)
flash_soc: check soc
	$(FLASH) $(OUTDIR)/soc.bit
else
flash_soc: check soc
	$(FLASH) $(OUTDIR)/soc.bit
endif

# The Zeitlos flash region (docs/boot.md, "The flash layout"): 1 MB at
# FLASH_BASE on every board, holding the kernel at +0, the core apps at
# +0x028000, the flashtest sector and the key/value store. Everything
# outside it -- the gateware below, anything above -- is not Zeitlos's.
#
# 0x100000 is where the region has always been on the ECP5 boards. A
# board whose gateware does not fit below that (every Artix-7: the
# bitstream is a fixed 2.09 MB) sets FLASH_BASE in its block above AND
# `FLASH_BASE in rtl/boards.vh, which is how the running system learns
# it (rtl/csrs.v word 63). The two must agree; `release/zrelease check`
# compares them. The offsets inside the region are sw/common/zsoc.h's
# Z_FLASH_*_OFF -- KEEP IN SYNC (release/lib/layout.py checks).
FLASH_BASE ?= 0x100000
FLASH_KERNEL_DEC = $(shell printf '%d' $$(( $(FLASH_BASE) + 0x000000 )))
FLASH_KERNEL_HEX = $(shell printf '%x' $$(( $(FLASH_BASE) + 0x000000 )))
FLASH_APPS_DEC = $(shell printf '%d' $$(( $(FLASH_BASE) + 0x028000 )))
FLASH_APPS_HEX = $(shell printf '%x' $$(( $(FLASH_BASE) + 0x028000 )))

# The kernel and the core apps are written as ONE image, the kernel
# padded with 0xFF to +0x028000 and the archive after it, by one run of
# the flasher. They used to be written separately, and that broke when
# the kernel region shrank to 160KB: openFPGALoader erases in 64KB
# blocks (4KB sectors only for a flash it knows supports them), and
# +0x028000 is not on a 64KB boundary. So writing the archive erased
# the block 0x020000-0x02FFFF of the region first -- the end of a kernel
# over 128KB -- and writing the kernel erased the start of the archive.
# Whichever went second won. (Before, the kernel's end there was its
# .bss padding, zeros nobody missed.)
#
# flash_os and flash_apps are kept as names for it: each writes both,
# so neither can wipe the other. They are coupled anyway (syscalls.def,
# below at dev-flash).
$(OUTDIR)/zeitlos_sw.bin: os $(OUTDIR)/apps.zar
	python3 -c 'import sys; k=open("sw/os/kernel.bin","rb").read(); z=open("$(OUTDIR)/apps.zar","rb").read(); n=0x028000; assert len(k)<=n, "kernel.bin over 160KB"; open("$@","wb").write(k+b"\xff"*(n-len(k))+z)'
	@echo "$@: kernel + core apps, one image at $(FLASH_BASE)"

ifeq ($(FAMILY), ice40)
flash_sw: check $(OUTDIR)/zeitlos_sw.bin
	$(FLASH) $(FLASH_OFFSET) $(OUTDIR)/zeitlos_sw.bin $(FLASH_KERNEL_HEX)
else ifeq ($(firstword $(FLASH)), openFPGALoader)
flash_sw: check $(OUTDIR)/zeitlos_sw.bin
	python3 tools/flash_sw.py --base $(FLASH_BASE) --flash-cmd "$(FLASH)" $(OUTDIR)/zeitlos_sw.bin
else
flash_sw: check $(OUTDIR)/zeitlos_sw.bin
	$(FLASH) $(FLASH_OFFSET) $(FLASH_KERNEL_DEC) $(OUTDIR)/zeitlos_sw.bin
endif

flash_os: flash_sw

# Core apps -- programmed immediately ABOVE the kernel's 160KB, at
# FLASH_BASE + 0x028000 (Z_ZAR_FLASH_OFFSET in sw/os/zar.h, which
# release/lib/layout.py checks against this). A mismatch looks like "no
# core apps in flash" rather than an error.
#
# Depends on `apps` so the .bin files exist; mkzar.py stores them
# compressed (docs/executables.md, "Compressed executables"), but for
# CORE_STORE.
#
# THE ONE LIST OF CORE APPS. The release reads it from here (`make
# core-apps`), so `make flash` and a release image carry the same apps.
# A board can drop one by setting CORE_APPS_OMIT in its block above; no
# board does, headless ones included (wm is wanted there for remote
# desktop). A name in CORE_APPS_OMIT that is not in CORE_APPS is an
# error in the release tools, not a silent no-op.
#
# November 2026: read and keyboard joined, so a machine with no card
# reads its documents as pages (the Markdown itself is in flash now, not
# a plain-text copy) and a machine with no keyboard can type
# (docs/touch.md). read is built with the small printf for it (its
# Makefile): 67K compressed, not 105K.
CORE_APPS = fs usb usbd wm net term console cron text files repl welcome read keyboard

# TWO SIZES OF MACHINE (docs/flash_apps.md, "Two sizes of machine").
# Every board sold has 32MB or more; Obst has 1MB of SRAM, and used to
# hold every core app to what fits beside the boot set in 1MB. Now a
# board's block says CORE_TIER = small for that, and gets:
#   - the core apps built with Z_SMALL (sw/common/app.mk): what costs RAM
#     and a 1MB machine does without -- touch, for one -- is left out;
#   - CORE_BUDGETS_SMALL's RAM budgets, the ones every board had before,
#     and the RAM rule at 1MB.
# Every other board is `normal`: room to grow, and the rule at 2MB (the
# smallest normal board, Lebkuchen, has 8MB). The flash is the same
# 848K region for both: what goes in it is the same list.
CORE_TIER ?= normal
ifeq ($(CORE_TIER),small)
CORE_SMALL_FLAG = Z_SMALL=1
else ifneq ($(CORE_TIER),normal)
$(error CORE_TIER is "$(CORE_TIER)": normal or small)
endif
ZAR_APPS = $(filter-out $(CORE_APPS_OMIT),$(CORE_APPS))

# THE BUDGETS: the most each core app may take, as FLASH/RAM -- its
# .bin as stored in the archive, COMPRESSED (mkzar.py, docs/executables.md),
# and its image in memory, unpacked (code, data and .bss; not the stack,
# which is fixed by APP_STACK). The archive build fails
# when an app is over either, naming it, so growth past a budget is a
# decision rather than something found out when the archive no longer
# fits. `zrelease check` holds the budgets themselves to two rules
# (docs/flash_apps.md, "Budgets"):
#
#   - the flash budgets, plus CORE_RESERVE for what is not an app yet,
#     fit the archive's region;
#   - the RAM budgets of CORE_AT_BOOT -- what init() starts -- plus
#     those of CORE_RAM_WITH fit in CORE_RAM_MAX: the apps that must be
#     able to run beside the boot set on the smallest board (a terminal
#     and its REPL). The other core apps' RAM budgets are only their
#     own: they say when an app grew, not what fits beside what.
#
# A budget is raised by taking from another, from the reserve, or by
# making something smaller. Every core app must have one.
# November 2026, finding printers (docs/networking.md, "Finding
# services"): net 148K/284K -> 148K/287K -- mdns.c, about 4.5KB of code
# and 3KB of state. The relay's 1KB staging buffers went to pay for it
# (6KB: segments are gathered from the listener's messages now,
# relay.c), which left 2.5KB (293,388 bytes with xPack GCC 15.2). From
# the RAM rule's slack: 1,023.25 of 1,024 KB.
# November 2026, the profiles (docs/profiles.md): wm 114K/147K ->
# 116K/149K -- the console's mode (no dock, the launcher kept running)
# and zgfx's lines in software for a bitstream without the rasterizer
# (117,200 and 151,232 with the user's toolchain). From the slack under
# CORE_ZAR_MAX; the RAM rule goes to 1,020.25 of 1,024 KB.
# wm 108K/138K -> 114K/147K (desktop colour and its themes) and text 156K -> 157K RAM for desktop colour
# (docs/color.md), usb 54K -> 52K RAM towards it.
# October 2026, text 64K/165K -> 70K/180K: big print, misc-fixed 10x20
# compiled in (8.7K) and drawn a line at a time from memory (zbigline.c).
# October 2026, the rule: CORE_RAM_WITH (term repl) in place of "the two
# largest of the rest"; term 152K -> 140K RAM (it is 137,504) and repl
# 304K -> 307K (313,296 with xPack GCC 15.2 -- over 304K, which failed
# the archive build), so the rule holds: 1,018.25 of 1,024 KB.
# October 2026 (docs/responsive.md): fs 75K -> 77056 and usb 52K -> 53504
# RAM (fs's drive states for backup, usb's drive bring-up without
# repeated resets), both from console 13K -> 12544, so the boot total
# goes down 256 bytes. files 57K/120K -> 60K/125K (drawing in place
# instead of flashing, type-to-find, copy progress) and text 60K/157K ->
# 61K/159K (the file list it links draws in place too) -- files is not
# one of the two largest of the rest, text is: its +2K adds to the RAM
# rule, which was already over CORE_RAM_MAX before this change.
# October 2026, printing (docs/print.md, "The print dialog"): text
# 70K/180K -> 80K/200K -- the print dialog (zdialog.c), zprint and the
# job writer, and a 2KB job buffer; the pages are laid out by print, so
# not the page renderer. files 60K/125K -> 61K/126K: the dialog's text
# is in zdialog.c's string section, which every app with a dialog
# carries whole (260 bytes). Both from the slack under CORE_ZAR_MAX;
# neither is in the RAM rule.
# October 2026, folders of any size (docs/file_browser.md): files
# 61K/126K -> 64K/134K -- the filesystem client (zfsc.c), to read a
# folder a page at a time straight from fs, its 2KB page, and the list
# reading in pages (zflist.c). The list's store is in the arena, not
# here.
# October 2026, big folders in the Open and Save dialogs and the encoding
# check and Replace All in pieces (docs/widgets.md, docs/responsive.md):
# text 80K/200K -> 86K/212K -- the filesystem client (zfsc.c) every app
# with the dialogs now links, the dialogs' paged store, and the pieces
# themselves. files 64K/134K -> 64K/138K: zwalk reads a folder a page at
# a time, its 1KB page in zwalk_t. Neither is in the RAM rule; both from
# the slack under CORE_ZAR_MAX.
# November 2026, wm 116K/149K -> 116K/150K: starting the welcome once
# and system.start when boot has finished (first_run_check(),
# start_app(); docs/welcome_app.md, docs/config.md), about 1.1KB:
# 118,356 in flash and 153,100 in RAM with xPack GCC 14.2. From the RAM
# rule's slack: 1,022.75 -> 1,023.75 of 1,024 KB.
# November 2026, welcome (docs/welcome_app.md): a new core app, 44K/76K --
# the welcome a card-less machine shows once, and with a card the
# keyboard, time zone and display questions. 40,745 bytes compressed
# and 72,816 in RAM with xPack GCC 14.2: no dialogs, ZFMT_LITE, the
# layouts' names generated instead of zkbd's key tables. From the slack
# under CORE_ZAR_MAX (budgets and reserve: 775K -> 819K of 848K). Not in
# the RAM rule: wm starts it after boot, at most once a card.
# November 2026, two sizes of machine (above) and read and keyboard in
# flash. wm and net are compressed now (CORE_STORE below), which paid
# for read (70K) and keyboard (36K) and left room: the flash budgets
# are each app's compressed size with xPack GCC 15.2 plus room to grow
# (wm +8K and usb +5K for touch, docs/touch.md; keyboard +4K for its
# touch size). The RAM budgets are a normal board's: the rule is 2MB.
# The small build's RAM budgets are what every board had before,
# CORE_BUDGETS_SMALL, and its rule is still 1MB -- but for term, 4K of
# slack given to repl (308K: 315,008 bytes with GCC 15.2 and today's
# ms, 640 over 307K; found when CI first built both tiers).
# November 2026, languages (docs/i18n.md): the byte text functions draw
# UTF-8, and jfont's glyphs for other scripts, in every app. repl +2K
# RAM and welcome +2K flash on a normal board. The small build speaks
# English and leaves both out, but finding jfont's directory still costs
# wm 420 and term 196 bytes of RAM: 1K each, from the 3.3K the small
# RAM rule had spare -- and term 1K more for its start panel's columns.
# November 2026, languages, the apps (docs/i18n.md): the lookup and the
# drawing of other scripts are about 1.8K in each translated app, and
# each translated string's call site a little more: term +1.9K, text
# +1K, files +1.5K and welcome +0.5K of flash over their budgets. The
# region (CORE_ZAR_MAX) had no budget left to give, so it came from the
# room the others had to grow: usb, console, fs, cron, net and repl
# each down to about a kilobyte or two over what they are; read and
# keyboard keep theirs, for when they are translated. Core flash is
# now full: the next core app to grow needs something else to give.
# November 2026, a folder only in flash (/data/wm, with wm.cfg) made on
# the card when something is created in it (fs.c, card_parents(): the
# Languages set's /data/wm/lang could not be made): fs +224 bytes of
# RAM on the small build, 256 from the small RAM rule's spare.
# November 2026, choosing a language at first run (welcome's Language
# step, docs/i18n.md): welcome +1.3K flash and +1.4K RAM. Paid from
# keyboard's room (36,481 bytes of 38K) and usb's (35,270 of 36K): 1K each.
# November 2026, screen modes (docs/screen_modes.md): every app that
# draws reads the framebuffer's geometry at run time instead of 640x480
# (about 400 bytes each), and wm switches modes, asks whether to keep
# one and lays the desktop out again (about 6K, 2.8K compressed): wm
# +3K, text and files +256 bytes of flash, the last of the slack under
# CORE_ZAR_MAX (847.5K of 848K); term +1K and repl +1K of RAM. Then
# wm and text +512 bytes each, for another toolchain's build (wm 89,232,
# text 92,621 bytes), paid from net: 103K -> 102K (103,267 bytes here).
# files +512 (the accent plane kept to 640x480, 70,418 bytes), paid
# from repl: 123K -> 125,440 (124,306 bytes here).
# November 2026, the USB device (docs/usb_dev.md): usbd joined the core
# apps, 5,036 bytes compressed (5,376 budget), so that a board with no
# card still has its console and USB ethernet on the USB-C socket. The
# region had 184 bytes to give; the rest came from what each app had
# spare over its size here (xPack GCC 14.2) and with GCC 15.2 where the
# notes above give it: keyboard -1K (36,370), console -512 (8,055),
# term -512 (65,903 with 15.2), repl -512 (124,306), files -256
# (70,418), wm -256 (89,232), cron -256 (17,347), and CORE_RESERVE 60K
# -> 58K (58,559 bytes of files). PROVISIONAL: a maintainer's call.
# Then the card reader's handover (Z_USBD_PAUSE): usbd 5,564 bytes,
# 5,376 -> 5,632, paid from CORE_RESERVE 58K -> 59,136 (58,718 bytes
# of files).
# Then netx's handover in flash net and the USB device phases (2026-11-22,
# GCC 15.2: usbd 5,689 / 8,296 RAM, wm 89,495, net 104,677): usbd
# 5,632 -> 5,696 and 8K -> 8,448 RAM, wm 89,344 -> 89,536, net 104,448 ->
# 104,704, and console 8,704 -> 8,320 (8,055 with 15.2) to pay for it:
# `zrelease check`'s sum of the budgets and CORE_RESERVE is then 32
# bytes inside CORE_ZAR_MAX (848K). The next raise has to come from
# another app's budget or a bigger region.
CORE_BUDGETS_NORMAL = fs=35K/80K usb=35K/60K usbd=5696/8448 wm=89536/168K net=104704/296K term=66048/145K \
	console=8320/13K cron=17664/48K text=92928/220K files=70656/146K repl=124928/315K \
	welcome=47K/82K read=70K/214K keyboard=36K/66K
# The small tier, 2026-11-22 (GCC 15.2, CI's compiler). Upstream's own
# Obst archive had grown past these budgets in RAM -- fs 78,392, wm
# 155,712, net 294,156 -- and the boot set past the 1MB rule. net's small
# build now leaves out what Obst has no hardware for: screen streaming
# (the ESP32 link's; its shadow alone is 38K), the USB device's
# ethernet, and the netx handover. net is then 251,421 bytes, and net
# 287K -> 264K pays for fs 77,312 -> 79,360 and wm 151K -> 156,672.
# usbd 5,632 -> 5,696 in flash (5,659, the USB device phases).
# December 2026: repl 308K -> 310K of RAM. ms's GC safety fix (9b6e4e3)
# took it to 315,440 bytes, 48 over 308K. From the small RAM rule's
# spare, which net's smaller build left: 1,005 -> 1,007 of 1,024 KB.
CORE_BUDGETS_SMALL = fs=36K/79360 usb=35K/53504 usbd=5696/8K wm=84K/156672 net=104K/264K term=62K/138K \
	console=10K/12544 cron=18K/48K text=88K/212K files=66K/138K repl=124K/310K \
	welcome=42K/76K read=70K/210K keyboard=38K/64K
CORE_RESERVE = 59136
# Core apps stored as they are, not compressed: their budget is then
# their .bin. None, since read and keyboard came into flash: wm and net
# took 41K and 49K more stored than compressed, and unpacking costs
# about 0.4s each at boot on hardware (508ms and 933ms, against a plain
# copy; docs/flash_apps.md, "Load times").
CORE_STORE =
# The archive's region (Z_FLASH_ZAR_END - Z_FLASH_ZAR_OFF): mkzar.py
# refuses an archive bigger than this, whatever the budgets say, so it
# can never spill into the flashtest sector after it.
CORE_ZAR_MAX = 848K
CORE_AT_BOOT = fs usb usbd wm net console
CORE_RAM_WITH = term repl
ifeq ($(CORE_TIER),small)
CORE_BUDGETS = $(CORE_BUDGETS_SMALL)
CORE_RAM_MAX = 1M
# The small tier is Obst, whose USB-C socket is not a USB device
# (`USB_DEV): usbd starts, finds none and exits, holding no RAM while
# the rest of the boot set runs. So the 1MB rule leaves it out.
CORE_AT_BOOT = fs usb wm net console
else
CORE_BUDGETS = $(CORE_BUDGETS_NORMAL)
CORE_RAM_MAX = 2M
endif

# FILES IN FLASH: read-only files under the card at /<path>, for a
# machine with no card (docs/flash_apps.md, "Files in flash"): the
# guide and the Scheme page as Markdown, for `read` (in flash too), and
# what repl and wm read. They come out of CORE_RESERVE, all together,
# and mkzar.py refuses an archive where they do not.
CORE_FILES = docs/welcome.md docs/repl.md docs/zapi.txt data/repl/examples/todo.scm \
	data/wm/wm.cfg data/wm/dock.zic
CORE_FILES_OUT = $(OUTDIR)/files

# docs/zapi.txt is not from a .md: it is the Scheme API reference, every
# procedure repl has, made by tools/gen_zapi.py from the entries in
# repl's sources -- what (help) and (apropos) read. The build fails if
# a procedure has no entry (docs/scheme_api.md).
ZAPI_SRCS = tools/gen_zapi.py sw/common/zapi/zapi.c sw/common/zapi/zapi_scheme.txt \
	sw/ext/ms/ms.c sw/ext/ms/ms_stdlib.l sw/common/zversion.h

$(CORE_FILES_OUT)/docs/zapi.txt: $(ZAPI_SRCS)
	python3 tools/gen_zapi.py --txt $@

# docs/zapi.md, the same reference as a page, committed: run after
# changing a procedure or its entry. `zrelease check` says when it is
# stale.
zapi:
	python3 tools/gen_zapi.py --md docs/zapi.md

# sw/common/zabi.h, the ABI id, committed: run after changing an
# interface between flash and the card (tools/gen_abi.py says which
# files those are; docs/update.md, "ABI"). The kernel and apps builds
# and `zrelease check` fail while it is stale.
abi:
	python3 tools/gen_abi.py

# Every host test in the tree, one line a suite, logs in output/tests/
# (docs/build.md, "Tests"). Needs no BOARD and no FPGA toolchain.
# `make test-rtl` adds the RTL simulations (iverilog).
test:
	python3 tools/run_tests.py

test-rtl:
	python3 tools/run_tests.py --rtl

.PHONY: test test-rtl

$(CORE_FILES_OUT)/docs/%.txt: docs/%.md tools/md2txt.py
	python3 tools/md2txt.py $< $@

# A page as it is, for read (a core app since November 2026)
$(CORE_FILES_OUT)/docs/%.md: docs/%.md
	mkdir -p $(dir $@)
	cp $< $@

# repl's examples, as they are, in repl's data directory (docs/repl.md)
$(CORE_FILES_OUT)/data/repl/examples/%.scm: sw/apps/repl/examples/%.scm
	mkdir -p $(dir $@)
	cp $< $@

# wm's dock (docs/dock.md): its arrangement and its icons. dock.zic is
# made by sw/data/icons/gen_dock_icon_data.py and checked in, like the
# icon data before it, so a build needs no Pillow.
$(CORE_FILES_OUT)/data/wm/wm.cfg: sw/data/wm.cfg
	mkdir -p $(dir $@)
	cp $< $@

$(CORE_FILES_OUT)/data/wm/dock.zic: sw/data/icons/dock.zic
	mkdir -p $(dir $@)
	cp $< $@

core-files: $(addprefix $(CORE_FILES_OUT)/,$(CORE_FILES))

# Builds only the apps that go into the archive (incrementally), not
# every app as `apps` does: flash_sw after a small change rebuilds what
# changed and reflashes, without the clean of dev-flash.
core-bins:
	$(MAKE) -C sw/apps check-subjects
	$(foreach a,$(ZAR_APPS),$(MAKE) -C sw/apps/$(a) PREFIX=$(PREFIX) $(CORE_SMALL_FLAG) &&) true

$(OUTDIR)/apps.zar: core-bins core-files
	mkdir -p $(OUTDIR)
	python3 tools/mkzar.py --budgets "$(CORE_BUDGETS)" --store "$(CORE_STORE)" \
		--files-max $(CORE_RESERVE) --max $(CORE_ZAR_MAX) \
		$(OUTDIR)/apps.zar \
		$(foreach a,$(ZAR_APPS),$(a)=sw/apps/$(a)/$(a).bin) \
		$(foreach f,$(CORE_FILES),$(f)=$(CORE_FILES_OUT)/$(f))

# For release/: the list, what this board omits, what it gets, and the
# budgets.
core-apps:
	@echo "all: $(CORE_APPS)"
	@echo "omit: $(CORE_APPS_OMIT)"
	@echo "board: $(ZAR_APPS)"
	@echo "budgets: $(CORE_BUDGETS)"
	@echo "reserve: $(CORE_RESERVE)"
	@echo "at-boot: $(CORE_AT_BOOT)"
	@echo "ram-with: $(CORE_RAM_WITH)"
	@echo "ram-max: $(CORE_RAM_MAX)"
	@echo "store: $(CORE_STORE)"
	@echo "files: $(CORE_FILES)"
	@echo "tier: $(CORE_TIER)"

# One image with the kernel: see flash_sw above.
flash_apps: flash_sw

# There is no boot logo (docs/boot.md): the hardware's busy cursor,
# centred at reset, is the sign of life, and the BIOS clears VRAM.

prog: 
	$(PROG) $(OUTDIR)/soc.bit

dev: check clean_os clean_bios clean_apps os bios apps
dev-prog: dev soc prog
# Software-only reflash: kernel + core apps, leaving the gateware
# alone. The common development cycle, since RTL changes far less often
# than software does.
#
# flash_apps is included deliberately. kernel.bin and the core apps are
# coupled -- sw/common/syscalls.def is compiled into both, and an app
# built against a different one calls the wrong kernel handler for
# every syscall past the point they diverge (see that file's own
# warning). `dev` rebuilds both from clean, so flashing both together
# is what keeps them matched.
#
# NOTE this does not touch the bitstream. If you have changed anything
# under rtl/, use `make flash` instead -- software that expects
# hardware the running bitstream doesn't have fails in confusing ways
# (the one case that says so clearly is a CPU/ISA mismatch, which
# k_soc_report() catches at boot; everything else is on you).
dev-flash: dev flash_sw

# The same for the kernel and the core apps alone: those two are cleaned
# and rebuilt, nothing else in sw/apps is, and the result is flashed.
# Enough when only the kernel or core apps changed. A change to
# sw/common/syscalls.def or another interface between flash and card
# (`make check-abi` says which: sw/common/zabi.h) needs the card's apps
# rebuilt too -- `dev-flash`, then `tftp-dist` or a new card.
dev-flash-core: check clean_os clean_core os core-bins flash_sw

clean_core:
	$(foreach a,$(ZAR_APPS),$(MAKE) -C sw/apps/$(a) clean &&) true

# flash_apps is part of the default `flash` deliberately: the point of
# putting the core apps in flash is that a freshly flashed board boots
# to a working desktop with no SD card at all. Leaving it as a separate
# opt-in target would defeat that -- a new user would flash the board,
# get a bare shell, and have no reason to suspect there was a second
# command to run. See sw/os/zar.h.
# Boards that reboot, and boot other gateware, through a jumploader
# (docs/zboot.md sec. 5; built with JUMP=1): Zeitlos is
# packed to reload from JUMP_ADDR when it pulls PROGRAMN, and the
# jumploader there -- made by the host zfpga, `make jumploader` --
# decides where the machine goes next. The same switch tells the
# gateware (-DJUMPLOADER -> FEATURES2 bit 7), so the kernel never pulls
# PROGRAMN into an empty jumploader region. Needs `PROGRAMN_PIN` in
# rtl/boards.vh, which synthesis checks. KEEP JUMP_ADDR IN SYNC with
# Z_JUMP_FLASH_OFFSET in sw/common/zsoc.h (release/lib/layout.py checks).
#
# OFF BY DEFAULT, on every board: `make BOARD=x JUMP=1` opts in. The
# jumploader lives at JUMP_ADDR, just past the first 2 MB, so only a
# board with a larger flash can have one; the space it used to take
# inside the Zeitlos region is the core apps' now. Without it, `reboot`
# still works -- the gateware reloads from 0, the DFU bootloader or the
# gateware itself -- and only `jump` and `zfpga run` go (they say so).
JUMP ?= 0
JUMP_ADDR = 0x200000
ifeq ($(JUMP), 1)
	JUMP_DEFINES = -DJUMPLOADER
	BOOTADDR_FLAG = --bootaddr $(JUMP_ADDR)
endif

# The jumploader: a bitstream that pulls PROGRAMN and reloads from its
# own boot address -- 0, the default, is a reboot. Built by the host
# zfpga (sw/apps/zfpga, docs/zfpga.md) for the board's die; the kernel
# re-points it in place (`jump`, docs/zboot.md sec. 5). Written at
# JUMP_ADDR, in its own region just past the first 2 MB.
ifeq ($(JUMP), 1)
$(OUTDIR)/jump.bit: sw/apps/zfpga/build.c sw/apps/zfpga/pack.c boards/$(LPF)
	mkdir -p $(OUTDIR)
	$(MAKE) -C sw/apps/zfpga -f Makefile.host all card
	sw/apps/zfpga/zfpga jump 0 -b $(BOARD) -D sw/apps/zfpga/db -o $(OUTDIR)/jump.bit

# What flash_jump writes: the same bytes, as a .bin. openFPGALoader
# parses a .bit and writes only what follows its header -- and the
# header carries the ZJUMP1 line the kernel re-points the jumploader by
# (docs/zboot.md sec. 5). Any other extension is written verbatim.
$(OUTDIR)/jump.bin: $(OUTDIR)/jump.bit
	cp $< $@

jumploader: $(OUTDIR)/jump.bit $(OUTDIR)/jump.bin

flash_jump: check $(OUTDIR)/jump.bin
	$(FLASH) $(FLASH_OFFSET) $(shell printf '%d' $(JUMP_ADDR)) $(OUTDIR)/jump.bin
else
jumploader flash_jump:
	@echo "$(BOARD) has no jumploader (JUMP is not set: docs/zboot.md sec. 5)"
endif

ifeq ($(JUMP), 1)
flash: zeitlos flash_soc flash_sw flash_jump
else
flash: zeitlos flash_soc flash_sw
endif

os:
	cd sw/os && make PREFIX=$(PREFIX)

apps:
	cd sw/apps && make PREFIX=$(PREFIX)

# Publish every built app to a TFTP root, so a running machine can pull
# the latest builds with `tget` instead of `xf` over the serial link.
# Each app lands under its bare name -- sw/apps/text/text.bin becomes
# $(TFTP_DIR)/text, which is what `tget` asks for; saved on the card as
# /apps/text, it is what `run text` finds (docs/layout.md).
#
#   $ make clean && sudo make BOARD=obst dev-flash && sudo make tftp-dist
#
# Deliberately does NOT depend on `apps`. This target is normally run
# under sudo (a TFTP root is usually root-owned), and a build running
# as root leaves root-owned .o files scattered through sw/, which then
# break every subsequent non-root build in the tree. Build first, copy
# second -- the script says so plainly if it finds nothing built.
TFTP_DIR ?= /srv/tftp

tftp-dist:
	@tools/tftp-dist.sh $(TFTP_DIR)

# One app, for trying a change on a running machine: nothing cleaned,
# nothing flashed, no other app built. The kernel and the other apps are
# whatever the board has; the ABI check below says when that is not
# good enough (an interface between flash and the card changed: then
# `make dev-flash` as before).
#
#   $ make app APP=learn                built, as `make apps` builds it
#   $ make app-tftp APP=learn           and put in the TFTP root
#   > tget <host> release/dev/learn /apps/learn
#   > run learn
#
# The copy goes under release/, which `zrelease tftp` already needs to
# own (docs/update.md), so this needs no sudo. Data that changed with
# the app (a course pack, docs) goes with `zrelease tftp` and `update`,
# which write only the files that changed.
APP ?=
APP_TFTP_DIR ?= $(TFTP_DIR)/release/dev

app:
	@test -n "$(APP)" -a -d sw/apps/$(APP) || { echo "usage: make app APP=<name> (an app in sw/apps)"; exit 1; }
	@python3 tools/gen_abi.py --check >/dev/null || { echo "app: the flash/card ABI changed: make dev-flash"; exit 1; }
	@python3 tools/check_fkeys.py sw
	$(MAKE) -C sw/apps/$(APP) PREFIX=$(PREFIX)

app-tftp: app
	@n=$(notdir $(APP)); install -d $(APP_TFTP_DIR) && \
		cp sw/apps/$(APP)/$$n.bin $(APP_TFTP_DIR)/.$$n.part && mv $(APP_TFTP_DIR)/.$$n.part $(APP_TFTP_DIR)/$$n && \
		echo "on the board:  tget $$(hostname -I 2>/dev/null | cut -d' ' -f1) release/dev/$$n /apps/$$n"

.PHONY: app app-tftp

# The same into an NFS export, as $(NFS_DIR)/apps/<name>: a machine with
# the export mounted at /nfs runs the latest build of an app by its bare
# name (docs/nfs.md). Each file is renamed into place, so a machine
# reading one meanwhile never sees half of it. Like tftp-dist, it builds
# nothing.
#
#   $ make apps && make nfs-dist NFS_DIR=/srv/nfs/zeitlos
NFS_DIR ?= /srv/nfs/zeitlos

nfs-dist:
	@tools/nfs-dist.sh $(NFS_DIR)

# Summarise the last place-and-route: one line per clock, and the
# critical path for any that failed.
#
# Runs automatically at the end of an ecp5 build, because a FAIL line
# is easy to miss in several thousand lines of nextpnr output and a
# bitstream that missed timing still programs and still half-works --
# which is a far more confusing thing to debug than one that refuses to
# build.
#
# nextpnr logs every clock twice. The first pass is an estimate made
# right after placement; the second is the routed result. On a design
# that closes, the estimate can still say FAIL. The result is the last
# line of each clock, which is what tools/pnr_timing.sh prints. A FAIL
# that survives to that line is real, and the path under the warning
# is that clock's routed path -- not the first clock in the file.
#
#   make timing BOARD=obst        after a build
#   make path BOARD=obst          full critical path for every clock
# ro_clk[*] are the TRNG's ring oscillators, each clocking one
# divide-by-two flop (see rtl/trng.v). nextpnr reports them as clock
# domains; they always pass and mean nothing here, so they are filtered.
timing:
	@test -f $(PNR_LOG) || { echo "no $(PNR_LOG) -- build first"; exit 1; }
	@echo
	@tools/pnr_timing.sh $(PNR_LOG) $(BOARD_LC)

# Differential test of the blitter: reference vs a candidate, same
# stimulus, framebuffers compared word for word. A clip-path change
# once hung the blitter on hardware (blank screen after wm, "blitter
# wait timed out" from zgfx) and nothing in the tree caught it, because
# nothing tested this module at all.
#
#   make test_blit                    reference against itself
#   make test_blit CAND=/tmp/new.v    reference against a candidate
# rtl/uart.v against itself: loopback at several line settings, FIFO
# depth, overrun, the divisor latch and both interrupt sources.
#
# Worth running before every flash that touches it, because this block
# answers the window sw/bios/bios.c writes its FIRST character into.
# A fault here does not degrade the console, it produces a board that
# prints nothing at all -- and the same fault in rtl/ext/uart16550
# would have been somebody else's bug, whereas this one is ours.
test_uart:
	@mkdir -p output
	iverilog -g2005 -o output/tb_uart rtl/tb/tb_uart.v rtl/uart.v
	@vvp output/tb_uart

# rtl/gpio.v: the port registers, LEDs, aliasing (docs/gpio.md).
test_gpio:
	@mkdir -p output
	iverilog -g2005 -o output/tb_gpio rtl/tb/tb_gpio.v rtl/gpio.v rtl/gpio_stream.v rtl/gpio_i2cs.v
	@vvp -n output/tb_gpio

# The GPIO stream engines (rtl/gpio_stream.v): two GPIO blocks on
# clocks PPM apart with JIT ns of wire jitter -- raw, UART, SPI against
# a device model, zlink both ways, recovery from a fault (docs/zlink.md).
# A few minutes. `make test_gpio_stream PPM=-2000 JIT=5` for a corner.
PPM ?= 300
JIT ?= 3
test_gpio_stream:
	@mkdir -p output
	iverilog -g2005 -DPPM=$(PPM) -DJIT=$(JIT) -o output/tb_gpio_stream \
		rtl/tb/tb_gpio_stream.v rtl/gpio.v rtl/gpio_stream.v rtl/gpio_i2cs.v
	@vvp -n output/tb_gpio_stream

# Fast zlink (rtl/zfast.v): two blocks on clocks FPPM apart, joined by
# a modelled SATA cable with FJIT ns of jitter per edge -- straight and
# crossed, 100/50/25 Mbit/s both ways, an inverted pair, noise, overflow
# (docs/zlink.md, "Fast"). A few minutes.
# `make test_zfast FPPM=-2000 FJIT=1.0` for a corner.
FPPM ?= 300
FJIT ?= 0.5
test_zfast:
	@mkdir -p output
	iverilog -g2005 -DPPM=$(FPPM) -DJIT=$(FJIT) -o output/tb_zfast \
		rtl/tb/tb_zfast.v rtl/zfast.v rtl/zfast_pad.v
	@vvp -n output/tb_zfast

# The GPIO I2C slave (rtl/gpio_i2cs.v): a gpio_wb with the slave on two
# pins, against an LS10-style bit-banged master -- probe, write, write
# then read with a repeated start, the persistent pointer, pair toggle,
# writes to read-only registers, the log, pin ownership, glitches
# (docs/gpio.md, "I2C slave"). Under a minute.
test_gpio_i2cs:
	@mkdir -p output
	iverilog -g2005 -o output/tb_gpio_i2cs rtl/tb/tb_gpio_i2cs.v rtl/gpio.v \
		rtl/gpio_stream.v rtl/gpio_i2cs.v
	@vvp -n output/tb_gpio_i2cs

# USB host controller: SIE, port front end, transaction engine and the
# Wishbone top, against a behavioural device model. Covers full speed,
# low speed wired directly (inverted polarity) and low speed behind a
# hub (normal polarity at the low-speed bit rate, every host packet
# preceded by a PRE) -- see docs/usb_host.md.
#
# The last two differing is the point of running both. A host that
# treats "low speed" as a single thing passes the direct case and fails
# the hub case, and the failure presents as a dead hub rather than as a
# polarity bug.
#
#   make test_usb                 run the suite
#   make test_usb TRACE=1         plus a packet-by-packet trace
TRACE ?= 0
test_usb:
	@mkdir -p output
	iverilog -g2005 $(if $(filter-out 0,$(TRACE)),-DUSB_TRACE,) \
		-o output/tb_usb_host rtl/tb/tb_usb_host.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@vvp output/tb_usb_host

# rtl/usb_hid.v's pointer speed register and arithmetic (the boards
# without the USB host controller), with the HID engine's report forced.
test_usb_hid:
	@mkdir -p output
	iverilog -g2005-sv -DUSB_HID -o output/tb_usb_hid rtl/tb/tb_usb_hid.v \
		rtl/usb_hid.v rtl/ext/usb_hid_host/src/usb_hid_host.v \
		rtl/ext/usb_hid_host/src/usb_hid_host_rom.v
	@vvp output/tb_usb_hid | grep -v readmem

# CO-SIMULATION: the real sw/apps/usb driver against the real rtl/usb
# gateware, joined by a VPI bridge (rtl/tb/cosim/usbh_vpi.c).
#
# This is the only test that exercises the two halves TOGETHER. The
# driver runs in a thread; its register accessors post a bus request
# and block, and the Verilog side runs a real Wishbone cycle against
# the DUT for each one. Simulation time is frozen while the driver
# computes, which is right -- that is code the CPU would have run
# between bus cycles, and the CPU is not modelled here.
#
# The driver is compiled with -DZ_USBH_COSIM and is otherwise the same
# source the kernel links.
#
#   make test_usb_cosim
#   make test_usb_cosim TRACE=1    plus every bus cycle
test_usb_cosim:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c
	iverilog -g2005 $(if $(filter-out 0,$(TRACE)),-DCOSIM_TRACE,) \
		-o output/tb_usb_cosim rtl/tb/tb_usb_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim tb_usb_cosim

# MASS STORAGE co-simulation: the real driver including usbh_msc.c,
# the real gateware, and a bulk-only SCSI device model, with a
# low-speed mouse polling on the other port as on hardware. Every
# sector read is compared byte for byte. See rtl/tb/tb_usb_msc_cosim.v.
#
#   make test_usb_msc
test_usb_msc:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c
	iverilog -g2005 -o output/tb_usb_msc_cosim rtl/tb/tb_usb_msc_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim tb_usb_msc_cosim

# USB ETHERNET co-simulation: the real driver including usbh_ecm.c,
# the real gateware, and a CDC-ECM adapter model shaped like the
# RTL8152 (vendor configuration first, ECM second), with a low-speed
# mouse polling on the other port. Frames of every length that matters
# both ways, faults mid-frame, link notifications, unplug and replug.
# See rtl/tb/tb_usb_ecm_cosim.v and docs/usb_ethernet.md.
#
#   make test_usb_ecm
test_usb_ecm:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c
	iverilog -g2005 -o output/tb_usb_ecm_cosim rtl/tb/tb_usb_ecm_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim tb_usb_ecm_cosim

# USB DEVICE co-simulation (docs/usb_dev.md): rtl/usbd_ep.v run by the
# real sw/apps/usbd and net's usbd_eth.c (rtl/tb/cosim/usbd_vpi.c), on
# the wire against the real rtl/usb host run by the real sw/apps/usb
# driver. The host binds the console (CDC-ACM); then -- built with
# Z_USBH_COSIM_NO_SER -- the network (CDC-ECM), with two receive slots
# and with one; then, against `share`'s device (-DUSBD_MSC) and built
# with NO_SER and NO_ECM too, the card reader (MSC). See
# rtl/tb/tb_usbd_cosim.v; the card reader's commands one by one are
# sw/apps/usbd/tests (test_usbd_msc, run first).
#
#   make test_usbd
USBH_COSIM_SRCS = ../rtl/tb/cosim/usbh_vpi.c ../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
	../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c \
	../sw/apps/usb/usbh_cp210x.c ../sw/apps/usb/usbh_ecm.c
USBD_TB_RTL = rtl/tb/tb_usbd_cosim.v rtl/usbd_ep.v rtl/ext/usb_cdc/sie.v \
	rtl/ext/usb_cdc/phy_rx.v rtl/ext/usb_cdc/phy_tx.v rtl/usb/usb_host.v \
	rtl/usb/usb_sie.v rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
test_usbd: test_usbd_msc
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM -I../sw/apps/usb $(USBH_COSIM_SRCS)
	cd output && iverilog-vpi --name=usbh_cosim_noser -DZ_USBH_COSIM -DZ_USBH_COSIM_NO_SER \
		-I../sw/apps/usb $(USBH_COSIM_SRCS)
	cd output && iverilog-vpi --name=usbh_cosim_msc -DZ_USBH_COSIM -DZ_USBH_COSIM_NO_SER \
		-DZ_USBH_COSIM_NO_ECM -I../sw/apps/usb $(USBH_COSIM_SRCS)
	cd output && iverilog-vpi --name=usbd_cosim -DZU_COSIM -DUSBD_COSIM -DUSBD_NO_MAIN \
		-I../sw/common ../rtl/tb/cosim/usbd_vpi.c ../sw/apps/usbd/usbd.c ../sw/apps/net/usbd_eth.c
	cd output && iverilog-vpi --name=usbd_cosim_msc -DZU_COSIM -DUSBD_COSIM -DUSBD_NO_MAIN -DUSBD_MSC \
		-I../sw/common ../rtl/tb/cosim/usbd_vpi.c ../sw/apps/usbd/usbd.c ../sw/apps/net/usbd_eth.c
	iverilog -g2005 -o output/tb_usbd_cosim $(USBD_TB_RTL)
	iverilog -g2005 -DCOSIM_ECM -o output/tb_usbd_cosim_ecm $(USBD_TB_RTL)
	iverilog -g2005 -DCOSIM_ECM -DDEV_RX_SLOTS=1 -o output/tb_usbd_cosim_ecm1 $(USBD_TB_RTL)
	iverilog -g2005 -DCOSIM_MSC -o output/tb_usbd_cosim_msc $(USBD_TB_RTL)
	@cd output && vvp -M. -musbh_cosim -musbd_cosim tb_usbd_cosim | tee tb_usbd_cosim.log | grep -v "^usbh\|^\[" ; grep -q "^PASS" tb_usbd_cosim.log
	@cd output && vvp -M. -musbh_cosim_noser -musbd_cosim tb_usbd_cosim_ecm | tee tb_usbd_cosim_ecm.log | grep -v "^usbh\|^\[" ; grep -q "^PASS" tb_usbd_cosim_ecm.log
	@echo "== again, with one receive slot (USB_DEV_RX_SLOTS 1) =="
	@cd output && vvp -M. -musbh_cosim_noser -musbd_cosim tb_usbd_cosim_ecm1 | tee tb_usbd_cosim_ecm1.log | grep -v "^usbh\|^\[" ; grep -q "^PASS" tb_usbd_cosim_ecm1.log
	@echo "== share's device: the card reader =="
	@cd output && vvp -M. -musbh_cosim_msc -musbd_cosim_msc tb_usbd_cosim_msc | tee tb_usbd_cosim_msc.log | grep -v "^usbh\|^\[" ; grep -q "^PASS" tb_usbd_cosim_msc.log

# The card reader's commands one by one (usbd.c built with -DUSBD_MSC,
# as `share` builds it), on the build machine against a model of the
# device's endpoint registers: many sectors a command, a read past the
# end, a failing card, a reset mid-command, the eject.
# sw/apps/usbd/tests/msc_test.c.
#
#   make test_usbd_msc
test_usbd_msc:
	@mkdir -p output
	$${HOSTCC:-cc} -std=gnu99 -Wall -Wno-int-to-pointer-cast -DZU_COSIM -DUSBD_COSIM -DUSBD_NO_MAIN \
		-DUSBD_MSC -Isw/common -o output/usbd_msc_test sw/apps/usbd/tests/msc_test.c sw/apps/usbd/usbd.c
	output/usbd_msc_test

# USB SERIAL co-simulation: the real driver including the USB serial
# dispatch (usbh_cdc.c) and the CP210x driver (usbh_cp210x.c), the real
# gateware, a CP2102 model on port 0 and a CDC-ACM model on port 1.
# Setup order and DTR/RTS atomicity (an ESP32's auto-reset circuit),
# both directions byte for byte, refused requests, unplug and replug,
# one device at a time. See rtl/tb/tb_usb_serial_cosim.v and
# docs/usb_host.md, "USB serial devices".
#
#   make test_usb_serial
test_usb_serial:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c
	iverilog -g2005 -o output/tb_usb_serial_cosim rtl/tb/tb_usb_serial_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim tb_usb_serial_cosim

# BLUETOOTH co-simulation: the real driver built with the Bluetooth
# dongle's transport (usbh_bt.c, -DUSBH_BT), the real gateware -- its
# RAW slots holding (HOLD, controller version 3) -- and a dongle model
# (tb_usb_device.v, BT=1). HCI commands, events and ACL both ways, byte
# for byte; a full ring holding the dongle back without loss; unplug.
# See rtl/tb/tb_usb_bt_cosim.v and docs/bluetooth.md.
test_usb_bt:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim_bt -DZ_USBH_COSIM -DUSBH_BT \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c ../sw/apps/usb/usbh_bt.c
	iverilog -g2005 -o output/tb_usb_bt_cosim rtl/tb/tb_usb_bt_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim_bt tb_usb_bt_cosim

# HUB co-simulation: the real driver including the hub class driver
# (usbh_hub.c) and mass storage, the real gateware, a four-port hub
# model with a full-speed stick and a low-speed (PRE) mouse behind it.
# Plugs, unplugs, storage through the hub, the hub itself unplugged.
# See rtl/tb/tb_usb_hub_cosim.v.
#
#   make test_usb_hub
test_usb_hub:
	@mkdir -p output
	cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c \
		../sw/apps/usb/usbh_ecm.c
	iverilog -g2005 -o output/tb_usb_hub_cosim rtl/tb/tb_usb_hub_cosim.v \
		rtl/tb/tb_usb_device.v rtl/usb/usb_host.v rtl/usb/usb_sie.v \
		rtl/usb/usb_port.v rtl/usb/usb_xact.v rtl/usb/usb_hid_compat.v
	@cd output && vvp -M. -musbh_cosim tb_usb_hub_cosim

# Utilisation of the USB host controller on its own, which is how the
# numbers in docs/usb_host.md were produced. CHECK THE DP16KD COUNT: if
# it is not 1, the packet buffer has fallen out of block RAM and into
# LUTs, which costs about 56000 of them and is reported by nothing. yosys only; nextpnr is not
# needed to count LUT4 and DP16KD, and pre-pack LUT4 is what
# docs/audio.md's table reports anyway.
#
#   make usb_area                 two-port build
#   make usb_area USB_PORTS=1     one-port build
USB_PORTS ?= 2
usb_area:
	@yosys -p "read_verilog rtl/usb/*.v; \
		chparam -set PORTS $(USB_PORTS) usb_host; \
		synth_ecp5 -abc9 -top usb_host; stat" 2>&1 \
		| sed -n '/=== usb_host ===/,$$p'

# Receive margin: how far a device's clock can be off before the host
# stops decoding it.
#
# USB allows +-2500 ppm at full speed and +-15000 ppm at low speed, and
# cheap devices sit near the edge. This runs the co-simulation harness
# against device models whose TRANSMIT clock is deliberately wrong, in
# both directions and at both speeds.
#
# It exists because the receiver was failing the full-speed spec limit
# and nothing could see it: tb_usb_device.v ran at exactly the nominal
# rate, so a receiver biased toward one side of the bit measured
# perfect. With CLK_PPM it showed +10000 ppm tolerance one way and
# -2500 the other -- all the margin on one side, failing at the spec
# limit on the other. See usb_sie.v's `mid`.
#
# A device model's own receiver is fixed-rate with no resync, far less
# tolerant than the host's DPLL, so CLK_PPM skews only its transmit
# path. Skewing both measures the testbench, not the design.
test_usb_margin:
	@mkdir -p output
	@cd output && iverilog-vpi --name=usbh_cosim -DZ_USBH_COSIM \
		-I../sw/apps/usb ../rtl/tb/cosim/usbh_vpi.c \
		../sw/apps/usb/usbh.c ../sw/apps/usb/usbh_hid.c \
		../sw/apps/usb/usbh_msc.c ../sw/apps/usb/usbh_hub.c ../sw/apps/usb/usbh_cdc.c ../sw/apps/usb/usbh_cp210x.c ../sw/apps/usb/usbh_ecm.c >/dev/null
	@for c in "10000 0" "-10000 0" "0 20000" "0 -20000"; do \
		set -- $$c; \
		iverilog -g2005 -DDEV_SKEW=20 -DDEV_PPM_FS=$$1 \
			-DDEV_PPM_LS=$$2 -o output/tb_usb_margin \
			rtl/tb/tb_usb_cosim.v rtl/tb/tb_usb_device.v \
			rtl/usb/*.v; \
		n=`cd output && vvp -M. -musbh_cosim tb_usb_margin 2>&1 \
			| grep -c '^  FAIL'`; \
		if [ "$$n" = "0" ]; then r="ok"; else r="FAIL ($$n)"; fi; \
		echo "  fs $$1 ppm, ls $$2 ppm: $$r"; \
	done

# Whole-SoC Fmax for a board, which is the number that actually decides
# whether a build is reliable.
#
# `usb_area` above reports LUT4 and DP16KD, and those were the only
# figures tracked while this controller was developed. Fmax was not,
# and it drifted from 52.5 MHz with `USB_HID to 45.3 MHz with
# `USB_HOST -- below the 48 MHz the design runs at -- without anything
# noticing. The symptom on hardware was intermittent receive CRC
# errors that moved between builds, which cost several days of
# chasing the USB receive path for a fault that was not there.
#
# Margin matters as much as passing: placement varies run to run, so a
# design that just scrapes 48 MHz will fail on some rebuilds and not
# others.
#
#   make usb_fmax BOARD=mozart_ml1
usb_fmax:
	@mkdir -p output
	@yosys $(EXTRA_DEFINES) $(DEVICE_DEFINES) -DBOARD_$(BOARD_UC) -DECP5 -q \
		-p "synth_ecp5 $(ABC9) -top sysctl -json output/fmax.json" \
		$(RTL_PICO)
	@nextpnr-ecp5 --$(DEVICE) --package $(PACKAGE) \
		--lpf boards/$(LPF) --json output/fmax.json \
		--textcfg /dev/null --lpf-allow-unconstrained 2>&1 \
		| grep -E "Max frequency|FAIL|Info: Device utilisation" \
		| head -20

# Fmax over several placement seeds. ONE seed is not a measurement.
#
# The same RTL was measured at 51.86, 51.37 and 48.10 MHz on seeds 1-3
# -- a 4 MHz spread from placement alone -- so a single usb_fmax run
# cannot tell a two-LUT change from noise, and a lucky run recorded as
# "the" figure (55.07 in docs/usb_host.md) overstates the margin. Judge
# a change by the MINIMUM across seeds: that is what an unlucky
# rebuild ships. Compare two versions by running this on each.
#
# Synthesises once, then places and routes each seed. Prints each
# seed's CLK_48 Fmax and critical-path source, then min/median/max.
# Slow: a full place-and-route per seed.
#
#   make usb_fmax_sweep BOARD=mozart_ml1
#   make usb_fmax_sweep BOARD=mozart_ml1 SEEDS="1 2 3 4 5 6"
#   make usb_fmax_sweep BOARD=mozart_ml1 NEXTPNR_FLAGS=--ignore-loops
#
# NEXTPNR_FLAGS: newer nextpnr refuses the design outright over
# "combinational loops" -- the TRNG ring oscillators, which are loops
# by design. --ignore-loops is the right answer there.
SEEDS ?= 1 2 3 4 5
NEXTPNR_FLAGS ?=
usb_fmax_sweep:
	@mkdir -p output
	@yosys $(EXTRA_DEFINES) $(DEVICE_DEFINES) -DBOARD_$(BOARD_UC) -DECP5 -q \
		-p "synth_ecp5 $(ABC9) -top sysctl -json output/fmax.json" \
		$(RTL_PICO)
	@rm -f output/fmax_sweep.txt
	@for s in $(SEEDS); do \
		nextpnr-ecp5 --$(DEVICE) --package $(PACKAGE) \
			--lpf boards/$(LPF) --json output/fmax.json \
			--textcfg /dev/null --lpf-allow-unconstrained \
			$(NEXTPNR_FLAGS) --seed $$s > output/fmax_seed$$s.log 2>&1; \
		f=`grep "Max frequency.*CLK_48" output/fmax_seed$$s.log \
			| tail -n 1 | sed 's/.*: *\([0-9.]*\) MHz.*/\1/'`; \
		src=`sed -n "/Critical path report for clock .*CLK_48.*posedge -> posedge/,/ns routing/p" \
			output/fmax_seed$$s.log | grep -m1 "Source" \
			| sed 's/.*Source *//'`; \
		echo "  seed $$s: $${f:-FAILED} MHz  from $$src"; \
		if [ -n "$$f" ]; then echo $$f >> output/fmax_sweep.txt; fi; \
	done
	@sort -n output/fmax_sweep.txt | awk '{v[NR]=$$1} END { \
		if (NR == 0) { print "  no seed completed"; exit 1 } \
		m = (NR % 2) ? v[(NR+1)/2] : (v[NR/2] + v[NR/2+1]) / 2; \
		printf "  CLK_48 over %d seeds: min %.2f  median %.2f  max %.2f MHz%s\n", \
			NR, v[1], m, v[NR], (v[1] < 48) ? "  ** MIN FAILS 48 **" : "" }'

CAND ?= rtl/gpu/gpu_blit.v
# The audio block: FIFO, PT8211, sigma-delta, volume and exact rates
# (rtl/tb/tb_audio.v, about ten minutes with the exhaustive PT8211
# check; QUICK=1 skips it), the S/PDIF transmitter at the old divider
# and at exact 48000 / 44100 Hz across a spread of frame phases
# (rtl/tb/tb_audio_spdif.v), and zaudio.h's rate arithmetic on the
# host. docs/audio.md, "Exact sample rates".
test_audio:
	@mkdir -p output
	iverilog -g2005 -I rtl -o output/tb_audio rtl/tb/tb_audio.v \
		rtl/audio.v rtl/audio_out.v rtl/audio_mixer.v rtl/audio_spdif.v
	@vvp -n output/tb_audio $(if $(QUICK),+quick,) | tee output/tb_audio.log | grep -E "FAIL|===|ok  (CONFIG HAS_EXACT|48000|44100)"
	@grep -q "tb_audio: PASS" output/tb_audio.log
	iverilog -g2005 -o output/tb_audio_spdif rtl/tb/tb_audio_spdif.v rtl/audio_spdif.v
	@set -e; for a in "" "+step=16 +mod=125" "+step=147 +mod=1250" \
		"+step=128 +mod=1088" "+step=16 +mod=125 +offset=37" \
		"+step=147 +mod=1250 +offset=90" "+step=16 +mod=125 +offset=127"; do \
		vvp -n output/tb_audio_spdif $$a > output/tb_audio_spdif.log; \
		grep -E "^tb_audio_spdif:|FAIL|TIMEOUT|PASS" output/tb_audio_spdif.log; \
		grep -q "tb_audio_spdif: PASS" output/tb_audio_spdif.log; \
	done
	$(MAKE) -s -C sw/common/tests -f Makefile.zaudio

# DDMI: tools/ddmi/ddmi.py's model against its references, then the
# DDMI output captured from RTL (rtl/gpu/bench/tb_ddmi_capture.v) and
# checked by the model's receiver: gpu_ddmi.v alone with every 8-bit
# value against the model's own encoder, the whole of gpu_video.v
# against the DVI golden -- built without the data-island scheduler and
# with it switched off -- and with it on: AVI/SPD/GCP present, every
# character as the model sends it, a switch mid-frame taking effect at
# the next frame, and sound: a known sample sequence through the FIFO
# and out bit-exact, at 48 kHz and at 22.05 kHz sent twice, with N/CTS
# and channel status checked. About half an hour. docs/ddmi_audio.md.
# The screen modes (docs/screen_modes.md): each mode off the wire, on
# the 25F build (640x480; 1280x720 from 640x360, with data islands) and
# the 45F one (800x600, 1024x768 with islands, 1280x720), checked by
# tools/ddmi/test_vmodes.py -- timing, every pixel of a frame, islands.
# -DFAST takes the characters from the encoders (about ten minutes a
# mode); VMODES_SLOW=1 rebuilds them from the pins instead, the
# serialiser and its bit repetition too (several times that), with
# ODDRX1F, or with VMODES_X2=1 the ODDRX2F serialiser (DDMI_ODDRX2).
VMODES_RUNS ?= 0:0:1 0:3:1 0:4:1 0:6:1 1:1:0 1:2:1 1:3:0 1:4:1 1:5:1 1:6:1
test_vmodes:
	@mkdir -p output
	@sed 's/^\tinput \[31:0\] gb_dat_i,$$/\tinput [31:0] gb_dat_i/' \
		rtl/gpu/gpu_video.v > output/gpu_video_tb.v
	@for w in 0 1; do \
		iverilog -g2005 -s tb_vmodes $(if $(VMODES_SLOW),,-DFAST) $(if $(VMODES_X2),-DDDMI_ODDRX2) -DECP5 -DGPU_DDMI -DGPU_DDMI_AUDIO -DWIDE=$$w \
			-o output/tb_vmodes_w$$w rtl/gpu/bench/tb_vmodes.v output/gpu_video_tb.v $(DDMI_TB_RTL) || exit 1; \
	done
	@fail=0; for r in $(VMODES_RUNS); do \
		w=$${r%%:*}; m=$${r#*:}; m=$${m%%:*}; e=$${r##*:}; \
		f=output/vmodes_w$${w}_m$${m}.txt; \
		vvp -n output/tb_vmodes_w$$w +mode=$$m +en=$$e +out=$$f > /dev/null; \
		a=""; [ $$w = 1 ] && a="--wide"; [ $$e = 1 ] && a="$$a --islands"; \
		python3 tools/ddmi/test_vmodes.py $$f --mode $$m $$a || fail=1; \
		rm -f $$f; \
	done; exit $$fail

DDMI_TB_RTL = rtl/gpu/gpu_ddmi.v rtl/gpu/tmds_encoder.v rtl/gpu/ddmi_island.v \
	rtl/gpu/gpu_vchar.v rtl/gpu/tmds_enc_p.v rtl/tb/ecp5_io_cells.v
test_ddmi:
	@mkdir -p output
	python3 tools/ddmi/test_ddmi.py
	@sed 's/^\tinput \[31:0\] gb_dat_i,$$/\tinput [31:0] gb_dat_i/' \
		rtl/gpu/gpu_video.v > output/gpu_video_tb.v
	iverilog -g2005 -DGPU_DDMI -DDIRECT -o output/tb_ddmi_direct \
		rtl/gpu/bench/tb_ddmi_capture.v $(DDMI_TB_RTL)
	iverilog -g2005 -DGPU_DDMI -DGPU_DDMI_AUDIO -DDIRECT -o output/tb_ddmi_direct_i \
		rtl/gpu/bench/tb_ddmi_capture.v $(DDMI_TB_RTL)
	iverilog -g2005 -DGPU_DDMI -o output/tb_ddmi_video \
		rtl/gpu/bench/tb_ddmi_capture.v output/gpu_video_tb.v $(DDMI_TB_RTL)
	iverilog -g2005 -DGPU_DDMI -DGPU_DDMI_AUDIO -o output/tb_ddmi_video_i \
		rtl/gpu/bench/tb_ddmi_capture.v output/gpu_video_tb.v $(DDMI_TB_RTL)
	@echo "-- gpu_ddmi alone, DVI"
	@vvp -n output/tb_ddmi_direct +out=output/ddmi_direct.txt +frames=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_direct.txt --expect dvi --pattern xor --model
	@echo "-- gpu_ddmi alone, islands on"
	@vvp -n output/tb_ddmi_direct_i +out=output/ddmi_direct_i.txt +frames=1 +en=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_direct_i.txt --expect hdmi --pattern xor --model --schedule round2
	@echo "-- gpu_video, no islands built: the golden"
	@vvp -n output/tb_ddmi_video +out=output/ddmi_video.txt +frames=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_video.txt --expect dvi \
		--sha256 rtl/gpu/bench/ddmi_dvi_golden.sha256
	@echo "-- gpu_video, islands built and off: still the golden"
	@vvp -n output/tb_ddmi_video_i +out=output/ddmi_video_off.txt +frames=1 +en=0 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_video_off.txt --expect dvi \
		--sha256 rtl/gpu/bench/ddmi_dvi_golden.sha256
	@echo "-- gpu_video, islands on"
	@vvp -n output/tb_ddmi_video_i +out=output/ddmi_video_on.txt +frames=1 +en=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_video_on.txt --expect hdmi --model --schedule round2
	@echo "-- gpu_video, switched on mid-frame"
	@vvp -n output/tb_ddmi_video_i +out=output/ddmi_video_sw.txt +frames=2 +en=2 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_video_sw.txt --expect hdmi --frame-islands 0,525
	@echo "-- gpu_ddmi alone, sound at 48 kHz"
	@vvp -n output/tb_ddmi_direct_i +out=output/ddmi_snd48.txt +frames=1 +en=1 +snd=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_snd48.txt --expect hdmi --pattern xor --audio-seq --audio-hz 48000
	@echo "-- gpu_ddmi alone, 22.05 kHz sent twice: 44.1 kHz"
	@vvp -n output/tb_ddmi_direct_i +out=output/ddmi_snd22.txt +frames=1 +en=1 +snd=1 \
		+period=2177 +rep=2 +n=6272 +cts=28000 +fs=0 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_snd22.txt --expect hdmi --audio-seq --audio-rep 2 --audio-hz 44100
	@echo "-- gpu_video, sound running, islands off: still the golden"
	@vvp -n output/tb_ddmi_video_i +out=output/ddmi_snd_off.txt +frames=1 +en=0 +snd=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_snd_off.txt --expect dvi \
		--sha256 rtl/gpu/bench/ddmi_dvi_golden.sha256
	@echo "-- gpu_video, islands and sound on"
	@vvp -n output/tb_ddmi_video_i +out=output/ddmi_snd_on.txt +frames=1 +en=1 +snd=1 | grep -E "ok|FAIL|RESULT"
	python3 tools/ddmi/ddmi.py output/ddmi_snd_on.txt --expect hdmi --audio-seq --audio-hz 48000

test_blit:
	@mkdir -p output
	@sed 's/^module gpu_blit_wb/module gpu_blit_cand/' $(CAND) \
		> output/gpu_blit_cand.v
	iverilog -g2005 -o output/tb_gpu_blit rtl/tb/tb_gpu_blit.v \
		rtl/gpu/gpu_blit.v output/gpu_blit_cand.v
	@vvp output/tb_gpu_blit

# Hardware map: every optional feature of rtl/sysctl.v on one A4 page,
# with reference tables and a check of define combinations that would
# not build or would hang the bus. No BOARD needed -- the map is not of
# any one board; each optional block is labelled with its define.
#
#   make hwmap                    output/docs/hwmap.{pdf,png,svg}
#   tools/hwmap/hwmap --check     just the checks
#
# See docs/hwmap.md.
hwmap:
	@tools/hwmap/hwmap

path:
	@test -f $(PNR_LOG) || { echo "no $(PNR_LOG) -- build first"; exit 1; }
	@awk '/Critical path report/{f=1} f' $(PNR_LOG)

# Utilisation, from the last build. The percentages are what decide
# whether the placer has room to do a good job -- above about 75%
# TRELLIS_COMB on this device it starts to struggle, and timing gets
# seed-sensitive.
#
# The packed counts are one block in the log (nextpnr prints them
# once, after packing, before placement). TRELLIS_COMB is the last
# line of that block; a fixed head -20 stopped short of it.
util:
	@test -f $(PNR_LOG) || { echo "no $(PNR_LOG) -- build first"; exit 1; }
	@awk '/Device utilisation/{blk=""; cap=1} cap{blk=blk $$0 "\n"} cap && NF==0{cap=0; last=blk} END{if (cap) last=blk; printf "%s", last}' $(PNR_LOG)

clean: clean_os clean_bios clean_apps

# Removes EVERYTHING under output/, including output/releases/ if
# release/zrelease has built there. That is deliberate -- "clean the
# build output" should not leave some of it behind -- but it does mean
# a `make clean_soc` discards release bitstreams too. They rebuild.
clean_soc:
	rm -rf output/*

clean_os:
	cd sw/os && make clean

clean_bios:
	cd sw/bios && make clean

clean_apps:
	cd sw/apps && make clean

# The system configurator (docs/zconfig.md): menus to choose a board, a
# profile, the components and the card, with LUT and block-RAM
# estimates; saves a target spec (release/targets/) and can build it.
#   make config [TARGET=name]     the menus, from a target if given
#   make config-report TARGET=name   the estimate, block by block
config menu-config menuconfig:
	@python3 tools/zconfig/zconfig.py $(TARGET)

config-report:
	@test -n "$(TARGET)" || { echo "make config-report TARGET=<name>"; exit 1; }
	@python3 tools/zconfig/zconfig.py --report $(TARGET)

.PHONY: config menu-config menuconfig config-report
.PHONY: clean_bios bios apps core-bins core-apps core-files zapi abi pnr_again tftp-dist nfs-dist timing path util test_audio test_ddmi test_vmodes test_blit test_uart hwmap FORCE soc
