# sw/apps/billiards -- docs/billiards_app.md, docs/billiards_physics.md.
#
#   make               billiards.bin (the tree's RISC-V toolchain, as every app)
#   make test          the physics, the session and the picture, on this machine
#   make render        pictures of every face to look at: tests/out/*.png
#   make fuzz N=...    the physics on N random shots (200,000 by default)
#   make trace         shots drawn from above, as SVG: tests/out/*.svg
#   make rvbench       what the physics and the drawing cost on the board's
#                      CPU, and proof that the board computes the same shots
#
# Which file does what is in billiards.c's header. The physics, the
# tables, the game, the session and the picture (bl_*.c but bl_face.c
# and bl_sound.c) include nothing from Zeitlos but the font's struct:
# the host tests link the shipped sources, never a copy.

APP = billiards
APP_LISTING = 0

# The screen face: the arcade runtime and the screen toolkit (its help
# on the screen), as the other dual apps.
SRC_DIRS = $(COMMON_DIR)/games $(COMMON_DIR)/games/ui
CORE = bl_fix.c bl_table.c bl_phys.c bl_rack.c
RULES = bl_report.c bl_game.c bl_rules.c
GAMESRC = $(CORE) $(RULES) bl_aim.c bl_ai.c bl_play.c
VIEWSRC = $(GAMESRC) bl_canvas.c bl_view.c
OBJS = zeitlos.o zobj.o zgfx.o zwidget.o zspeak.o zdialog.o zfont_data.o zwin.o zfsapp.o \
	zcolor.o zflist.o zedit.o zarcade.o zarcade_sys.o zsfx.o zcfg.o sui.o \
	$(VIEWSRC:.c=.o) bl_face.o bl_sound.o billiards.o

HOSTCC ?= cc
HOSTFLAGS = -std=gnu99 -Wall -Wextra -O2
COMMON = ../../common
GAMES = $(COMMON)/games
N ?= 200000

# Every target source with no -I, as the target build resolves headers
TARGETSRC = $(VIEWSRC) bl_face.c bl_sound.c billiards.c

includecheck:
	@for f in $(TARGETSRC); do \
		$(HOSTCC) -std=gnu99 -DZ_APP_NAME='"billiards"' -fsyntax-only $$f 2>&1 | \
			grep -v "int-to-pointer-cast\|zeitlos.h\|In function\|note:\|^ " ; \
	done; true
	@echo "includecheck: every target source resolves its headers with no -I"

# No floating point in what runs on the board (the tests may use it)
nofloat:
	@for f in $(TARGETSRC) *.h; do \
		if $(HOSTCC) -fpreprocessed -dD -E $$f 2>/dev/null | sed 's/"[^"]*"//g' | \
			grep -nE '(^|[^_[:alnum:]])(float|double)([^_[:alnum:]]|$$)'; then \
			echo "nofloat: FAILED -- floating point in $$f"; exit 1; \
		fi; \
	done
	@echo "nofloat: the app is integer-only"

# The screen face through the runtime's host build, every frame checked
# against a full repaint by the runtime (AR_HOST_VERIFY)
SCREENSRC = $(VIEWSRC) bl_face.c $(COMMON)/zfont_data.c $(COMMON)/zwin.c $(COMMON)/zwidget.c \
	$(COMMON)/tests/zspeak_stub.c $(COMMON)/zobj.c $(COMMON)/zeitlos.c \
	$(GAMES)/zarcade.c $(GAMES)/zsfx.c $(GAMES)/tests/ar_host.c
SCREENFLAGS = $(HOSTFLAGS) -no-pie -I $(COMMON) -DAR_HOST_TESTS -DZSFX_HOSTED \
	-Wno-unused-parameter -Wno-unused-function -Wno-sign-compare

test: includecheck nofloat
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_phys_test tests/phys_test.c $(CORE) -lm
	/tmp/bl_phys_test 20000
	$(MAKE) --no-print-directory rules
	$(MAKE) --no-print-directory ai
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_render tests/render.c $(VIEWSRC) $(COMMON)/zfont_data.c
	mkdir -p tests/out
	/tmp/bl_render tests/out
	$(MAKE) --no-print-directory screen

# The rules' casebook: rulings for hand-made shot reports, reports of
# real shots, and RACKS whole racks of each game played through
RACKS ?= 300
rules:
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_casebook tests/casebook.c $(GAMESRC)
	/tmp/bl_casebook $(RACKS)

# The computer player: sense checks, and AIRACKS racks a pairing of
# levels in 9-ball and 8-ball -- each level must beat those below it
AIRACKS ?= 20
ai:
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_ai_test tests/ai_test.c $(CORE) $(RULES) bl_aim.c bl_ai.c
	/tmp/bl_ai_test $(AIRACKS)

screen:
	mkdir -p tests/out
	$(HOSTCC) $(SCREENFLAGS) -o /tmp/bl_screen tests/screen.c $(SCREENSRC) 2>/dev/null || \
		$(HOSTCC) $(SCREENFLAGS) -o /tmp/bl_screen tests/screen.c $(SCREENSRC)
	AR_HOST_VERIFY=1 /tmp/bl_screen tests/out | grep -v "^ar_host:"

# LOOK at these before changing the drawing: every face, every table
render: test
	-python3 ../pix/tests/ppm2png.py tests/out

fuzz:
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_phys_test tests/phys_test.c $(CORE) -lm
	/tmp/bl_phys_test $(N)

trace:
	$(HOSTCC) $(HOSTFLAGS) -o /tmp/bl_trace tests/bltrace.c $(CORE) -lm
	mkdir -p tests/out
	/tmp/bl_trace tests/out
	-@if command -v rsvg-convert >/dev/null; then \
		for f in tests/out/*.svg; do rsvg-convert -w 900 $$f -o $${f%.svg}.png; done; \
		echo "and tests/out/*.png"; fi

# -- the board's CPU --
#
# rvbench.c is built for rv32im with no library and run on the
# simulator's RV32IM interpreter (sim/cpu.c) under its cycle model
# (sim/cost.c) by tests/rv/rvhost.c, once per board model. The same
# source built for the host must print the same hashes of the table
# after every shot: the board and the build machine compute the same
# physics, bit for bit.
#
# The compiler is the tree's (RISCV_PREFIX, sw/common/arch.mk). Without
# it, zig's will do: make rvbench RVCC="zig cc -target riscv32-freestanding-none -mcpu=generic_rv32+m"
# (pip's ziglang works too: RVCC="python3 -m ziglang cc ...", RVOBJCOPY="python3 -m ziglang objcopy").
RVCC ?= $(RISCV_PREFIX)gcc -march=$(ARCH) -mabi=$(ABI) -nostdlib
RVOBJCOPY ?= $(if $(findstring zig,$(RVCC)),$(word 1,$(RVCC)) $(if $(findstring python3,$(RVCC)),-m ziglang) objcopy,$(RISCV_PREFIX)objcopy)
SIM = ../../../sim
RVMODELS ?= lakritz lakritz_dc ddr3 sdram
RVAIMODELS ?= lakritz ddr3

rvbench:
	$(RVCC) -Os -g -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
		-Wl,--gc-sections -T tests/rv/link.ld tests/rv/start.S tests/rv/rvbench.c \
		$(CORE) -o /tmp/bl_rvbench.elf $(if $(findstring zig,$(RVCC)),,-lgcc)
	$(RVOBJCOPY) -O binary /tmp/bl_rvbench.elf /tmp/bl_rvbench.bin
	$(HOSTCC) -std=gnu99 -O2 -I $(SIM) -o /tmp/bl_rvhost tests/rv/rvhost.c $(SIM)/cpu.c $(SIM)/cost.c
	$(HOSTCC) $(HOSTFLAGS) -DHOST -o /tmp/bl_rvbench_host tests/rv/rvbench.c $(CORE)
	@/tmp/bl_rvbench_host | grep hash > /tmp/bl_hash_host
	@for m in $(RVMODELS); do \
		echo "== cycles, $$m"; \
		ZSIM_COST=$$m /tmp/bl_rvhost /tmp/bl_rvbench.bin 2>/dev/null | tee /tmp/bl_rv_out | grep -v hash; \
	done
	@grep hash /tmp/bl_rv_out > /tmp/bl_hash_rv
	@# the session and the picture as well: a shot shown frame by frame (rvview.c)
	@$(RVCC) -Os -g -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
		-Wl,--gc-sections -T tests/rv/link.ld tests/rv/start.S tests/rv/rvview.c \
		$(VIEWSRC) $(COMMON)/zfont_data.c -o /tmp/bl_rvview.elf $(if $(findstring zig,$(RVCC)),,-lgcc) && \
	$(RVOBJCOPY) -O binary /tmp/bl_rvview.elf /tmp/bl_rvview.bin && \
	for m in $(RVMODELS); do \
		echo "== drawing, cycles, $$m"; \
		ZSIM_COST=$$m /tmp/bl_rvhost /tmp/bl_rvview.bin 2>/dev/null; \
	done || echo "rvbench: the drawing benchmark needs the tree's compiler (its libc headers)"
	@# and the computer player's thinking (rvai.c)
	@$(RVCC) -Os -g -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
		-Wl,--gc-sections -T tests/rv/link.ld tests/rv/start.S tests/rv/rvai.c \
		$(VIEWSRC) $(COMMON)/zfont_data.c -o /tmp/bl_rvai.elf $(if $(findstring zig,$(RVCC)),,-lgcc) && \
	$(RVOBJCOPY) -O binary /tmp/bl_rvai.elf /tmp/bl_rvai.bin && \
	for m in $(RVAIMODELS); do \
		echo "== thinking, cycles, $$m"; \
		ZSIM_COST=$$m /tmp/bl_rvhost /tmp/bl_rvai.bin 2>/dev/null; \
	done || echo "rvbench: the thinking benchmark needs the tree's compiler"
	@if cmp -s /tmp/bl_hash_host /tmp/bl_hash_rv; then \
		echo "rvbench: the board and this machine agree, bit for bit:"; cat /tmp/bl_hash_rv; \
	else echo "rvbench: the board and this machine DISAGREE"; \
		diff /tmp/bl_hash_host /tmp/bl_hash_rv; exit 1; fi

# Instructions per function, for finding what to make faster:
#   make rvprof    (then read /tmp/bl_rvprof.txt)
rvprof: rvbench
	RVPROF=/tmp/bl_rvpc.txt /tmp/bl_rvhost /tmp/bl_rvbench.bin >/dev/null 2>&1
	python3 tests/rv/rvprof.py /tmp/bl_rvbench.elf /tmp/bl_rvpc.txt | tee /tmp/bl_rvprof.txt

.PHONY: test includecheck nofloat screen render fuzz trace rvbench rvprof

include ../../common/app.mk

# arch.mk (included by app.mk) gives the tree's compiler for rvbench too
