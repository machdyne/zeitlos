# sw/apps/net -- build rules are shared: sw/common/app.mk, docs/build.md.

APP = net

# netx, the full net (docs/netx.md): these sources with -DNETX, built
# in sw/apps/netx (its Makefile runs this one there with NETX=1).
# Several interfaces (netif.c, netx.c), forwarding, and larger tables.
NETX ?= 0
ifeq ($(NETX),1)
APP = netx
NET_SOCK_SLOTS ?= 4
NETX_OBJ = netif.o netx.o nat.o dhcpd.o dnsfwd.o fw.o rmii_eth_b.o xlink_eth.o netbt.o
else
NETX_OBJ =
endif

# A core app in the flash archive: integer-only printf, about 50KB
# smaller. It prints no floating point. docs/build.md, "Integer-only
# printf (ZFMT)".
ZFMT = 1
# ... and stdout without newlib's stdio: about 7KB (sw/common/app.mk).
ZFMT_LITE = 1
APP_MAIN_RULE = 0

# NOTE: every later append to CFLAGS in this file must also say
# `override`. A plain `CFLAGS += ...` after an override assignment is
# SILENTLY IGNORED by make, which is how -DNET_PHY_$(NET_PHY) went
# missing once, back when the driver was a build-time choice: the
# build succeeded through compilation and failed at link with
# undefined enc28j60_* symbols, because the header had selected one
# driver and the makefile linked the other. The quieter half was
# worse -- DHCP, NTP, SSH and the static IP settings had all reverted
# to their defaults with nothing said. That specific trap is gone with
# NET_PHY (see below), but the -D flags that remain are just as
# order-sensitive.

# BOTH NIC drivers are built in and the right one is chosen at
# runtime from the feature CSR -- see net_phy.h for why, and for what
# it costs (1112 bytes, measured).
#
# There is deliberately no NET_PHY variable any more. It was the only
# thing in sw/apps that made a binary board-specific, and removing it
# means one net.bin runs everywhere: the core app archive is now the
# same on every board, the whole software half of a release builds
# once instead of per target, and net can ship on the sdcard image
# again (a card copy shadows the flash copy, so a single card image
# used to be unable to carry it).
PHY_OBJ = enc28j60.o rmii_eth.o esp32link.o usb_ecm.o usbd_eth.o net_phy.o
# The small build (Z_SMALL, Obst) has no USB device: its driver stays out
# (usbd_eth.h), which a 1MB machine's RAM rule needs.
ifeq ($(Z_SMALL),1)
PHY_OBJ := $(filter-out usbd_eth.o,$(PHY_OBJ))
endif

# DHCP (dhcp.c) on by default; set NET_DHCP=0 to disable it entirely
# and always use the static NET_STATIC_* config below -- e.g. for a
# board with no DHCP server on its network, or any setup where a
# fixed address is wanted regardless of what a server might offer.
# With DHCP left on (the default), NET_STATIC_* is still meaningful:
# it's the fallback net.c uses if no DHCP server answers within
# dhcp_acquire()'s retry budget (see dhcp.c/docs/networking.md) --
# same three values, two different roles depending on NET_DHCP.
NET_DHCP ?= 1
override CFLAGS += -DNET_DHCP=$(NET_DHCP)
ifeq ($(NETX),1)
override CFLAGS += -DNETX
endif

# accepted either as a dotted quad ("192.168.1.50") or already as a
# 0x-prefixed hex literal ("0xC0A80132") -- either way, converted here
# to a single hex constant (one byte per octet) since that's what a
# C -D define actually needs to end up as.
NET_STATIC_IP      ?= 192.168.178.230
NET_STATIC_NETMASK ?= 255.255.255.0
NET_STATIC_GATEWAY ?= 192.168.178.1

# nameserver override -- 0.0.0.0 (the default) means "no override,
# just use whatever DHCP provides (option 6), or none at all if DHCP
# is off/doesn't provide one" -- see net.c's own OUR_DNS comment and
# docs/networking.md's "DNS client" section. Unlike NET_STATIC_IP/
# NETMASK/GATEWAY above, this is NOT a DHCP-failure fallback: if set,
# it always wins over whatever DHCP said, even on a successful lease.
NET_STATIC_DNS     ?= 0.0.0.0

# -- NTP (sw/apps/net/ntp.c) --
#
# NTP_SERVER is a HOSTNAME by default, not an address, because that is
# what pool.ntp.org is for: it hands back a different nearby server
# each time it is resolved, which spreads load and survives any single
# member going away. Hardcoding one member's address would work today
# and quietly stop working whenever that machine is retired, which is
# exactly the failure the pool exists to prevent.
#
# The cost is that time sync needs DNS to be working. On a network
# with no nameserver, set NET_STATIC_NTP below to an address instead
# and ntp.c skips resolution entirely.
#
# Regional pools (de.pool.ntp.org, europe.pool.ntp.org, ...) work the
# same way and are marginally closer; the plain global name is the
# default because it is right everywhere.
NTP_SERVER ?= pool.ntp.org
override CFLAGS += -DNTP_SERVER='"$(NTP_SERVER)"'

# Same dotted-quad-or-hex handling as the addresses above. 0.0.0.0 (the
# default) means "no override -- resolve NTP_SERVER by name". Unlike
# NET_STATIC_IP/NETMASK/GATEWAY this is not a fallback for anything: if
# set, it always wins and no DNS lookup ever happens.
NET_STATIC_NTP     ?= 0.0.0.0

# Set NTP_ENABLE=0 to build net without the time client at all --
# ntp.o is not linked and nothing touches the RTC. For a board with no
# route to the internet, or any setup that would rather set the clock
# by hand. Note that ntp.c ALSO disables itself at runtime on a
# bitstream without rtl/rtc.v, so this switch is about not carrying
# the code, not about avoiding a crash.
NTP_ENABLE ?= 1
override CFLAGS += -DNTP_ENABLE=$(NTP_ENABLE)

# -- raw TCP sockets (sock.c) --
#
# On by default. Set NET_SOCK=0 to build net without the raw socket
# provider: sock.o is not linked, and a Z_PORT_CONNECT carrying a map
# is refused with a message naming this option rather than falling
# through to telnet and failing somewhere confusing.
#
# This is what lets another process open an arbitrary TCP connection
# through net -- specifically sw/apps/web (docs/web_app.md), which
# carries HTTP and TLS itself so that neither has to live in this app.
# It is small (sock.c is about 100 lines and reuses tcp.c entirely),
# but net is a core app in the ZAR archive (sw/os/zar.h) and has to
# stay small enough for a 1MB board, so it is optional on the same
# principle as SSH_ENABLE and NTP_ENABLE.
#
# Turning this off does not save a browser's worth of space -- all of
# that is in `web`. It saves sock.o.
NET_SOCK ?= 1
override CFLAGS += -DNET_SOCK=$(NET_SOCK)

# The NFS client for fs's /nfs volume (nfs.c, docs/nfs.md): read-only
# NFSv3 over TCP. On by default; NET_NFS=0 leaves it out.
NET_NFS ?= 1
override CFLAGS += -DNET_NFS=$(NET_NFS)

# How many raw sockets at once (sock.h): 2, so the browser can fetch
# while irc holds a connection. 1 is the old single socket. A slot past
# the first costs ~2.2KB idle and allocates its 16KB receive queue only
# while open -- docs/networking.md, "More than one socket".
NET_SOCK_SLOTS ?= 2
override CFLAGS += -DNET_SOCK_SLOTS=$(NET_SOCK_SLOTS)

# -- TCP receive window (tcp.h, TCP_RX_WINDOW) --
#
# DERIVED from the RX ring by default -- see tcp.h. Three full
# segments against a four-slot ring, because without out-of-order
# reassembly anything the ring cannot hold is discarded rather than
# delayed, and everything behind it with it.
#
# Overriding this is a measurement, not a tuning knob: a bigger window
# without reassembly made a real transfer 30% SLOWER and threw away
# 37% of the segments that arrived.
#
#   make TCP_RX_WINDOW=8192
#
# Empty means "use tcp.h's derivation".
# -- advertised MSS (tcp.h, TCP_ADVERTISE_MSS) --
#
# Bounded by the board's ETHERNET RECEIVE BUFFER, not by the MTU:
#
#   SPI_ETH  (Lakritz)  a 2048-byte FIFO   -> 536 fits ~3 frames
#   ETH_RMII (ML1)      4 one-frame slots  -> 1460 fits 4
#
# Default 536, which suits the smaller. Measured on Lakritz, raising
# it to 1460 made a 258KB transfer 30% SLOWER and discarded 37% of
# arriving segments, because this stack does no reassembly and a
# frame that will not fit is dropped along with everything behind it.
#
# Raise BOTH together, and only where the receive buffer allows:
#
#   make TCP_ADVERTISE_MSS=1460 TCP_RX_WINDOW=8192
# -- out-of-order reassembly (tcp.h, TCP_REASSEMBLY) --
#
# OFF. It lost bytes against a real peer; see tcp.h for the numbers.
# `make TCP_REASSEMBLY=1` to pick it up again.
TCP_REASSEMBLY ?= 0
override CFLAGS += -DTCP_REASSEMBLY=$(TCP_REASSEMBLY)

# -- ARP logging: each who-has sent and each reply received (arp.c) --
# Off: it was for chasing a host that never resolved (it had changed
# address). `make NET_ARP_LOG=1` to see it again.
NET_ARP_LOG ?= 0
override CFLAGS += -DNET_ARP_LOG=$(NET_ARP_LOG)

# -- the connection pool (tcp.h, TCP_MAX_CONN, TCP_MIN_OUTBOUND_FREE) --
#
# 8 connections, of which inbound may never take the last 2. About
# 600 bytes each. For a 1 MB board:
#
#   make TCP_MAX_CONN=4 TCP_MIN_OUTBOUND_FREE=1
TCP_MAX_CONN ?=
TCP_MIN_OUTBOUND_FREE ?=
ifneq ($(TCP_MAX_CONN),)
override CFLAGS += -DTCP_MAX_CONN=$(TCP_MAX_CONN)
endif
ifneq ($(TCP_MIN_OUTBOUND_FREE),)
override CFLAGS += -DTCP_MIN_OUTBOUND_FREE=$(TCP_MIN_OUTBOUND_FREE)
endif

TCP_ADVERTISE_MSS ?=

ifneq ($(TCP_ADVERTISE_MSS),)
override CFLAGS += -DTCP_ADVERTISE_MSS=$(TCP_ADVERTISE_MSS)
endif

TCP_RX_WINDOW ?=
ifneq ($(TCP_RX_WINDOW),)
override CFLAGS += -DTCP_RX_WINDOW=$(TCP_RX_WINDOW)
endif

# -- loop profiling (netprof.h) --
#
# OFF. NET_PROFILE=1 links netprof.o and makes net print, every five
# seconds, how many turns its main loop took and what share of the CPU
# each phase of that loop cost. Diagnostic only: the counters are two
# rdcycle reads per phase, but the report itself is a printf down a
# 1 Mbaud console.
NET_PROFILE ?= 0
override CFLAGS += -DNET_PROFILE=$(NET_PROFILE)

ifeq ($(NET_PROFILE), 1)
PROF_OBJ = netprof.o
else
PROF_OBJ =
endif

# -- SSH (sw/apps/net/ssh/) --
#
# On by default. Set SSH_ENABLE=0 to build net without the SSH client
# at all: none of sw/apps/net/ssh/ is compiled, sw/ext/monocypher is
# not compiled, and `ssh` at a repl prompt reports that this build has
# no SSH support. Worth roughly 40KB of flash, which matters because
# net is one of the core apps programmed into the ZAR archive
# (sw/os/zar.h).
#
# Note that SSH also refuses to run at RUNTIME on a bitstream whose
# TRNG is missing or unhealthy (z_rng_secure(), sw/common/zrng.h) --
# this switch is about not carrying the code, not about safety.
SSH_ENABLE ?= 1
override CFLAGS += -DSSH_ENABLE=$(SSH_ENABLE)

# Largest SSH binary packet we will accept. OpenSSH's own KEXINIT runs
# to roughly 1.2KB and a long USERAUTH_BANNER can be larger, so this is
# not a number to trim without testing against a real server. Packets
# larger than this are not fatal -- ssh.c streams and discards them,
# since Poly1305 is incremental and ChaCha20 takes an explicit block
# counter -- but their contents are lost, which is only safe for
# message types we would have ignored anyway.
SSH_MAX_PACKET ?= 4096
override CFLAGS += -DSSH_MAX_PACKET=$(SSH_MAX_PACKET)

dottedquad_to_hex = $(shell printf '%s' "$(1)" | grep -qE '^0[xX]' && \
	printf '%s' "$(1)" || \
	printf '0x%02X%02X%02X%02X' $$(printf '%s' "$(1)" | tr '.' ' '))

override CFLAGS += -DNET_STATIC_IP=$(call dottedquad_to_hex,$(NET_STATIC_IP))
override CFLAGS += -DNET_STATIC_NETMASK=$(call dottedquad_to_hex,$(NET_STATIC_NETMASK))
override CFLAGS += -DNET_STATIC_GATEWAY=$(call dottedquad_to_hex,$(NET_STATIC_GATEWAY))
override CFLAGS += -DNET_STATIC_DNS=$(call dottedquad_to_hex,$(NET_STATIC_DNS))
override CFLAGS += -DNET_STATIC_NTP=$(call dottedquad_to_hex,$(NET_STATIC_NTP))

ifeq ($(NET_DHCP), 1)
DHCP_OBJ = dhcp.o
else
DHCP_OBJ =
endif

ifeq ($(NTP_ENABLE), 1)
NTP_OBJ = ntp.o zrtc.o
else
NTP_OBJ =
endif

# monocypher.o is large before section GC (63KB) and small after it
# (23KB linked) -- see sw/ext/monocypher/README.md. GC_SECTIONS above
# is what makes that true, so do not build this app with GC_SECTIONS=0
# and then be surprised by the size.
ifeq ($(NET_SOCK), 1)
SOCK_OBJ = sock.o
else
SOCK_OBJ =
endif

ifeq ($(NET_NFS), 1)
NFS_OBJ = nfs.o
else
NFS_OBJ =
endif

ifeq ($(SSH_ENABLE), 1)
SSH_OBJ = monocypher.o monocypher-ed25519.o z25519.o \
	zsha256.o ssh_wire.o ssh_crypto.o ssh_proto.o ssh.o
# netx's client offers mlkem768x25519-sha256 (RFC 10042) first: ML-KEM-768
# beside X25519 (docs/ssh.md). Flash net stays classical: it is the
# fallback for boards without a card, and stays small (docs/freeze.md,
# rule 7).
ifeq ($(NETX),1)
override CFLAGS += -DSSH_PQ
MLKEM = ../../ext/mlkem
MLKEM_SRCS = kem indcpa polyvec poly ntt cbd reduce verify symmetric-shake
SSH_OBJ += zmlkem.o zfips202.o zkeccak.o $(patsubst %,mlkem_%.o,$(MLKEM_SRCS))
endif
else
SSH_OBJ =
endif

# dns.c (sw/apps/net/dns.c) is always built in, independent of
# NET_DHCP -- it only needs SOME nameserver configured (DHCP-provided
# or NET_STATIC_DNS), not DHCP itself, so unlike dhcp.o there's no
# "off" switch for it tied to NET_DHCP.
# zrtc.o rides with ntp.o rather than being listed separately: it is
# the calendar arithmetic ntp.c uses to print the time it just set, and
# nothing else in this app has any use for a date.
SCREEN_OBJ = screen.o zscreen.o
# (the small build: no screen streaming, screen.h)
ifeq ($(Z_SMALL),1)
SCREEN_OBJ =
endif
OBJS = $(NETX_OBJ) zeitlos.o zobj.o zstream.o zport.o zrng.o zfsapp.o zusbc.o netcfg.o $(SCREEN_OBJ) zinput.o $(PHY_OBJ) eth.o arp.o ip.o udp.o $(DHCP_OBJ) dns.o mdns.o $(NTP_OBJ) tcp.o relay.o telnet.o $(SOCK_OBJ) $(NFS_OBJ) $(SSH_OBJ) tftp.o $(PROF_OBJ) net.o

# each rule below lists its own .c file as a prerequisite -- without
# this, `make` has no way to know a source file changed (it was only
# checking whether the .o file existed at all), so it would happily
# keep linking a stale .o built from an older version of that file
# after any edit. bit us for real with sw/os/fs/fs.c during this
# session's zstream/TFTP work -- see docs/networking.md.
#
# There used to be a second stamp file here, .net_phy_selected,
# guarding the same class of bug for NET_PHY: switching it changed
# CFLAGS and which driver .o was linked without changing any .c file,
# so make could not see it and would link a stale eth.o compiled for
# the other driver. Both the variable and the stamp are gone -- both
# drivers are always built now, so there is nothing to switch and
# nothing to go stale. See net_phy.h.
#
# NET_DHCP/NET_STATIC_*/NTP_* are the same class of bug, and this one
# is real:
# they only affect net.c's CFLAGS (and, for NET_DHCP=0, which objects
# get linked at all), not net.c's own file content, so switching e.g.
# `make NET_DHCP=0` after a previous `make NET_DHCP=1` build wouldn't
# otherwise trigger a rebuild of the stale net.o. .net_config_selected
# follows the pattern the removed .net_phy_selected used, tracking
# this set of values (including NET_STATIC_DNS).

FORCE:

.net_config_selected: FORCE
	@cur="$(NET_DHCP) $(NET_STATIC_IP) $(NET_STATIC_NETMASK) $(NET_STATIC_GATEWAY) $(NET_STATIC_DNS) $(NET_STATIC_NTP) $(NTP_SERVER) $(NTP_ENABLE) $(SSH_ENABLE) $(SSH_MAX_PACKET) $(NET_SOCK) $(NET_NFS) $(NET_SOCK_SLOTS) $(TCP_RX_WINDOW) $(TCP_ADVERTISE_MSS) $(TCP_REASSEMBLY) $(NET_PROFILE)"; \
	if [ ! -f $@ ] || [ "$$(cat $@ 2>/dev/null)" != "$$cur" ]; then \
		echo "$$cur" > $@; \
	fi

enc28j60.o: enc28j60.c enc28j60.h
	$(CC) $(CFLAGS) -c enc28j60.c -o enc28j60.o

rmii_eth.o: rmii_eth.c rmii_eth.h
	$(CC) $(CFLAGS) -c rmii_eth.c -o rmii_eth.o

esp32link.o: esp32link.c esp32link.h znic.h netcfg.h ../../common/zinput.h
	$(CC) $(CFLAGS) -c esp32link.c -o esp32link.o

zinput.o: ../../common/zinput.c ../../common/zinput.h
	$(CC) $(CFLAGS) -c ../../common/zinput.c -o zinput.o

screen.o: screen.c screen.h udp.h esp32link.h ../../common/zscreen.h netprof.h
	$(CC) $(CFLAGS) -c screen.c -o screen.o

zscreen.o: ../../common/zscreen.c ../../common/zscreen.h packbits.h
	$(CC) $(CFLAGS) -c ../../common/zscreen.c -o zscreen.o

netcfg.o: netcfg.c netcfg.h ../../common/zfsapp.h
	$(CC) $(CFLAGS) -c netcfg.c -o netcfg.o

usb_ecm.o: usb_ecm.c usb_ecm.h ../../common/zusbnet.h ../../common/zusbc.h ../../common/zsoc.h
	$(CC) $(CFLAGS) -c usb_ecm.c -o usb_ecm.o

net_phy.o: net_phy.c net_phy.h enc28j60.h rmii_eth.h esp32link.h usb_ecm.h ../../common/zsoc.h
	$(CC) $(CFLAGS) -c net_phy.c -o net_phy.o

eth.o: eth.c eth.h net_phy.h
	$(CC) $(CFLAGS) -c eth.c -o eth.o

arp.o: arp.c arp.h
	$(CC) $(CFLAGS) -c arp.c -o arp.o

ip.o: ip.c ip.h
	$(CC) $(CFLAGS) -c ip.c -o ip.o

udp.o: udp.c udp.h
	$(CC) $(CFLAGS) -c udp.c -o udp.o

dhcp.o: dhcp.c dhcp.h udp.h ip.h eth.h
	$(CC) $(CFLAGS) -c dhcp.c -o dhcp.o

dns.o: dns.c dns.h udp.h ../../common/znet.h
	$(CC) $(CFLAGS) -c dns.c -o dns.o

mdns.o: mdns.c mdns.h udp.h ip.h ../../common/znet.h
	$(CC) $(CFLAGS) -c mdns.c -o mdns.o

ntp.o: ntp.c ntp.h udp.h dns.h ../../common/zrtc.h ../../common/znet.h .net_config_selected
	$(CC) $(CFLAGS) -c ntp.c -o ntp.o

tcp.o: tcp.c tcp.h ../../common/zrng.h
	$(CC) $(CFLAGS) -c tcp.c -o tcp.o

nfs.o: nfs.c nfs.h tcp.h netcfg.h ../../common/znfsproto.h ../fs/fsvol.h
	$(CC) $(CFLAGS) -c nfs.c -o nfs.o

relay.o: relay.c relay.h tcp.h ip.h ../../common/znet.h ../../common/zport.h
	$(CC) $(CFLAGS) -c relay.c -o relay.o

# -- SSH --
#
# The vendored Monocypher files are compiled from sw/ext/monocypher
# without being copied or patched -- see that directory's README.md on
# why it stays byte-for-byte identical to upstream. -Wno-sign-compare
# is not applied and is not needed; it builds clean.
MONO = ../../ext/monocypher

monocypher.o: $(MONO)/monocypher.c $(MONO)/monocypher.h
	$(CC) $(CFLAGS) -DZ_CHACHA_ROUNDS=z_chacha20_rounds -c $(MONO)/monocypher.c -o monocypher.o

# ML-KEM-768 (netx): sw/common/zmlkem.c over sw/ext/mlkem (docs/mlkem.md)
zmlkem.o: ../../common/zmlkem.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@
zfips202.o: ../../common/zfips202.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@
zkeccak.o: ../../common/zkeccak.c
	$(CC) $(CFLAGS) -c $< -o $@
mlkem_%.o: $(MLKEM)/%.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@

# X25519 and Ed25519 checks on montmul's register file (docs/z25519.md)
z25519.o: ../../common/z25519.c ../../common/z25519.h
	$(CC) $(CFLAGS) -c ../../common/z25519.c -o z25519.o

monocypher-ed25519.o: $(MONO)/monocypher-ed25519.c $(MONO)/monocypher-ed25519.h $(MONO)/monocypher.h
	$(CC) $(CFLAGS) -I$(MONO) -c $(MONO)/monocypher-ed25519.c -o monocypher-ed25519.o

# SHA-256 now comes from sw/common, not from ssh/. It moved when
# sw/apps/web needed it too (docs/tls.md); ssh/ssh_sha256.h is a shim
# over the z_ names so the rest of the SSH client did not change, and
# ssh/ssh_sha256.c is empty and can be deleted.

ssh_wire.o: ssh/ssh_wire.c ssh/ssh_wire.h
	$(CC) $(CFLAGS) -c ssh/ssh_wire.c -o ssh_wire.o

ssh_crypto.o: ssh/ssh_crypto.c ssh/ssh_crypto.h ssh/ssh_sha256.h ../../common/zsha256.h $(MONO)/monocypher.h
	$(CC) $(CFLAGS) -I$(MONO) -c ssh/ssh_crypto.c -o ssh_crypto.o

ssh_proto.o: ssh/ssh_proto.c ssh/ssh_proto.h ssh/ssh_wire.h ssh/ssh_crypto.h \
		$(MONO)/monocypher.h $(MONO)/monocypher-ed25519.h
	$(CC) $(CFLAGS) -I$(MONO) -c ssh/ssh_proto.c -o ssh_proto.o

ssh.o: ssh/ssh.c ssh/ssh.h ssh/ssh_proto.h tcp.h ../../common/zrng.h
	$(CC) $(CFLAGS) -I$(MONO) -c ssh/ssh.c -o ssh.o

telnet.o: telnet.c telnet.h tcp.h
	$(CC) $(CFLAGS) -c telnet.c -o telnet.o

netprof.o: netprof.c netprof.h
	$(CC) $(CFLAGS) -c netprof.c -o netprof.o

sock.o: sock.c sock.h tcp.h .net_config_selected
	$(CC) $(CFLAGS) -c sock.c -o sock.o

tftp.o: tftp.c tftp.h
	$(CC) $(CFLAGS) -c tftp.c -o tftp.o

netif.o: netif.c netif.h net_phy.h eth.h
	$(CC) $(CFLAGS) -c netif.c -o netif.o

netx.o: netx.c netx.h netif.h net_phy.h netcfg.h dhcp.h nat.h dhcpd.h dnsfwd.h
	$(CC) $(CFLAGS) -c netx.c -o netx.o

nat.o: nat.c nat.h
	$(CC) $(CFLAGS) -c nat.c -o nat.o

fw.o: fw.c fw.h netif.h netcfg.h
	$(CC) $(CFLAGS) -c fw.c -o fw.o

rmii_eth_b.o: rmii_eth_b.c rmii_eth.c rmii_eth.h
	$(CC) $(CFLAGS) -c rmii_eth_b.c -o rmii_eth_b.o

xlink_eth.o: xlink_eth.c xlink_eth.h
	$(CC) $(CFLAGS) -c xlink_eth.c -o xlink_eth.o

dhcpd.o: dhcpd.c dhcpd.h netif.h udp.h
	$(CC) $(CFLAGS) -c dhcpd.c -o dhcpd.o

dnsfwd.o: dnsfwd.c dnsfwd.h netif.h udp.h
	$(CC) $(CFLAGS) -c dnsfwd.c -o dnsfwd.o

net.o: net.c net_phy.h netcfg.h ssh/ssh.h sock.h ../../common/znet.h .net_config_selected ../../common/zsoc.h ../../common/zntp.h dhcp.h dns.h ntp.h
	$(CC) $(CFLAGS) -c net.c -S -MF /dev/null -o net.asm
	$(CC) $(CFLAGS) -c net.c -o net.o

# ZEXE, same as every other app (sw/common/zexec.h). This was the last
# Makefile still emitting a raw --pad-to binary: .bss shipped as
# literal zeros in the file rather than as a number for the loader to
# memset. That still loads -- z_exec_parse() treats a missing header as
# a legacy image -- but it makes net.bin far larger than it needs to
# be, which now costs flash as well as SD card space and load time,
# since net is one of the core apps programmed into the ZAR archive
# (sw/os/zar.h). tools/mkzar.py warns about exactly this.
#
# The --pad-to trick it replaces was working around objcopy truncating
# .bss (docs/networking.md, "objcopy truncation bug"); mkexec.py solves
# the same problem by recording _end - _edata in the header instead.

.PHONY: FORCE

# Not netserve/: it is a separate app whose .d files name paths relative
# to its own directory, and including them here broke net's next build.
-include $(filter-out netserve/%,$(wildcard */*.d))

# -- host tests --
#
# Only the parts of this app that can run off-target: tcp.c -- its
# reassembly, and its connection pool and listening side against a
# scripted peer --
# and the stripe encoder, whose output a browser running an older
# viewer page still has to be able to decode.
HOSTCC ?= cc

.PHONY: test
test:
	$(HOSTCC) --std=gnu99 -w -I. -I../../common -o /tmp/test_tcp_ooo \
		tests/test_tcp_ooo.c
	/tmp/test_tcp_ooo
	$(HOSTCC) --std=gnu99 -Wall -I. -I../../common -o /tmp/test_tcp_pool \
		tests/test_tcp_pool.c
	/tmp/test_tcp_pool
	$(HOSTCC) --std=gnu99 -Wall -I. -I../../common -o /tmp/test_tcp_window \
		tests/test_tcp_window.c
	/tmp/test_tcp_window
	$(HOSTCC) --std=gnu99 -Wall -DTCP_REASSEMBLY=1 -I. -I../../common \
		-o /tmp/test_tcp_pool_ooo tests/test_tcp_pool.c
	/tmp/test_tcp_pool_ooo
	$(HOSTCC) --std=gnu99 -Wall -I. -I../../common -o /tmp/test_arp tests/test_arp.c
	/tmp/test_arp
	$(HOSTCC) --std=gnu99 -Wall -Wno-int-to-pointer-cast -DNETX -I. -I../../common \
		-o /tmp/test_netx_fwd tests/test_netx_fwd.c
	/tmp/test_netx_fwd
	$(HOSTCC) --std=gnu99 -Wall -Wno-int-to-pointer-cast -DNETX -I. -I../../common \
		-o /tmp/test_netx_gw tests/test_netx_gw.c
	/tmp/test_netx_gw
	$(HOSTCC) --std=gnu99 -Wall -Wno-int-to-pointer-cast -Wno-unused-function \
		-Wno-unused-const-variable -DNETX -I. -I../../common \
		-o /tmp/test_netx_fw tests/test_netx_fw.c
	/tmp/test_netx_fw
	$(HOSTCC) --std=gnu99 -Wall -Wno-unused-function -Wno-int-to-pointer-cast -DNETX -I. \
		-I../../common -o /tmp/test_netbt tests/test_netbt.c
	/tmp/test_netbt
	$(HOSTCC) --std=gnu99 -Wall -DNETX -I. -I../../common -o /tmp/test_netx_cfg \
		tests/test_netx_cfg.c netcfg.c
	/tmp/test_netx_cfg
	$(HOSTCC) --std=gnu99 -Wall -DNETX -DXLINK_ETH_HOST -I. -o /tmp/test_xlink_eth \
		tests/test_xlink_eth.c xlink_eth.c
	/tmp/test_xlink_eth
	$(HOSTCC) --std=gnu99 -w -no-pie -I. -I../../common -o /tmp/test_relay \
		tests/test_relay.c ../../common/zobj.c ../../common/zport.c ../../common/zeitlos.c
	/tmp/test_relay || [ $$? -eq 77 ]
	$(HOSTCC) --std=gnu99 -w -I. -I../../common -o /tmp/test_packbits \
		tests/test_packbits.c
	/tmp/test_packbits
	$(HOSTCC) --std=gnu99 -Wall -I. -I../../common -o /tmp/test_sock_slots \
		tests/test_sock_slots.c sock.c
	/tmp/test_sock_slots
	$(HOSTCC) --std=gnu99 -Wall -I. -I../../common -o /tmp/test_netcfg \
		tests/test_netcfg.c netcfg.c
	/tmp/test_netcfg
	$(HOSTCC) --std=gnu99 -Wall -DTFTP_HOST_TEST -I. -I../../common -o /tmp/test_tftp_get \
		tests/test_tftp_get.c
	/tmp/test_tftp_get
	$(HOSTCC) --std=gnu99 -Wall -Wno-int-to-pointer-cast -I. -I../../common -o /tmp/test_mdns tests/test_mdns.c
	/tmp/test_mdns
	$(HOSTCC) -O2 -o /tmp/test_rxfifo_status tests/test_rxfifo_status.c
	/tmp/test_rxfifo_status

CLEAN_EXTRA = .net_phy_selected .net_config_selected

# 32KB. A few relays, eight port sends in flight each way, each a
# heap copy until acked. Stays off LARGE: net is a core app and
# stays small. The old per-message leak is fixed. netx (on the card)
# 64KB: its SSH client's ML-KEM-768 goes ~15KB deep (docs/mlkem.md).
ifeq ($(NETX),1)
APP_STACK = 64K
else
APP_STACK = 32K
endif
# A driver (ZEXE flags bit 15, docs/userspace_drivers.md "Drivers"): it
# drives the Ethernet MACs, takes Z_IRQ_ETH with z_irq_bind(), and is
# preferred by the scheduler when woken.
APP_DRIVER = 1

include ../../common/app.mk
