# One list, two rules.
#
# This used to be two hand-maintained lists of `cd <dir> && make` lines
# that had to agree with each other and with what is actually on disk.
# They had stopped agreeing: both named `ping` and `pong`, neither of
# which exists any more, so plain `make` in this directory failed at the
# third line and `make apps` from the top level failed with it. That is
# survivable when you build one app at a time by hand; it stops any
# automated build dead, which is how it was found.
#
# APPS is now the single list. Adding an app means adding one word.
APPS = casino poker roulette blackjack slots craps \
	gpudemo \
	gpu3d \
	wm \
	hello_win \
	colwin \
	draw \
	pix \
	view \
	cinema \
	text \
	sheet \
	slide \
	print \
	convert \
	hex \
	files \
	info \
	settings \
	checkup \
	welcome \
	calc \
	clock \
	cal \
	read \
	learn \
	web \
	irc \
	net \
	netx \
	usbx \
	netsettings \
	net/netserve \
	bbs \
	fed \
	cryptobench \
	term \
	logic \
	mmod \
	sechs \
	bench \
	ls99 \
	i2c \
	zlink \
	update \
	backup \
	portdemo \
	ipcbench \
	fs \
	usb \
	usbd \
	share \
	bt \
	console \
	cron \
	serial \
	mesh \
	repl \
	posix \
	zcc \
	zfpga \
	ttytest \
	tts \
	ttstest \
	vi \
	zetta \
	space3d \
	gldemo \
	mausrun3d \
	mauskart3d \
	launcher \
	snake \
	blocks \
	bricks \
	audiotest \
	play \
	track \
	midi \
	mausrun \
	planedemo \
	chip8 \
	basic \
	chess \
	mahjong \
	billiards \
	kidgames \
	ask \
	jfont \
	keyboard \
	automate \
	zerdesk

# zcc is in this list and builds its own runtime as a side effect:
# sw/apps/zcc/Makefile has $(LIBZOBJS) depend on a recursive make into
# libz/, so a clean `make -C sw/apps` produces libz.bin and libz.sym
# before it links the compiler. Nothing here has to know the order.
#
# Both zcc and libz.bin/libz.sym have to reach the card for on-device
# compiling to work, and they are NOT the same copy of the runtime --
# see docs/zcc.md, "Where libz comes from". tools/tftp-dist.sh
# publishes all three.

# Every message subject must come from a block in sw/common/zsubjects.h
# (docs/messaging.md, "Subjects and tags"): checked first, in a second,
# so a protocol that skipped the registry fails the build rather than
# colliding with another at run time.
all: check-subjects check-fkeys check-abi
	@for a in $(APPS); do \
		echo "==> $$a"; \
		$(MAKE) -C $$a || exit 1; \
	done

check-subjects:
	@python3 ../../tools/check_subjects.py ..

# The function keys mean the same thing in every app (docs/keys.md): F1
# help, F2 rename/edit, F3 find, F4 the prompt, F11 full screen, F12
# home (term, web, files); F9 and F10 reserved. Apps say which by name
# (zkbd.h), and this holds them to it.
check-fkeys:
	@python3 ../../tools/check_fkeys.py ..

# The ABI id (sw/common/zabi.h, tools/gen_abi.py): an app built against
# interfaces the committed id does not describe would be shipped in a
# release that claims the wrong id (docs/update.md, "ABI").
check-abi:
	@python3 ../../tools/gen_abi.py --check >/dev/null

.PHONY: check-subjects check-fkeys check-abi

clean:
	@for a in $(APPS); do \
		$(MAKE) -C $$a clean || exit 1; \
	done

# `|| exit 1` on both loops, deliberately. A bare `for ... done` in a
# recipe returns the status of the LAST iteration, so without it a
# failure in any app but the final one is swallowed and make reports
# success -- which for a release build means shipping an archive built
# around a stale or missing .bin.

.PHONY: all clean
