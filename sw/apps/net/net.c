/*
 * net -- ARP + ICMP echo (ping) + TFTP client + TCP/telnet client + DNS + NTP
 *
 * Phases 1-4 of the staged plan in docs/networking.md: SPI/chip
 * bring-up, ARP, IP + ICMP echo reply, UDP + TFTP -- all confirmed
 * working on real hardware. TFTP streams both directions through
 * sw/common/zstream.h -- see tftp.h/docs/networking.md for the design
 * and the bug (an objcopy build truncation corrupting this process's
 * own stack) that motivated moving off a fixed-size whole-file buffer.
 *
 * TFTP is exposed to other processes (including the shell's tget/tput
 * commands) via messaging -- see sw/common/znet.h for the protocol.
 *
 * TCP (tcp.c/h) + a minimal telnet client (telnet.c/h) sit alongside
 * TFTP -- net acts as a zport provider (sw/common/zport.h,
 * docs/ports.md) for a single telnet session, reached by `repl`'s
 * `telnet <ip-or-hostname>` command via `term`'s Z_TERM_SET_PORT
 * (sw/common/zterm.h). See this file's own "telnet:" section below
 * for the message flow, and tcp.h/telnet.h for what's simplified
 * relative to a general-purpose TCP/telnet implementation (one
 * connection at a time, stop-and-wait sending, no out-of-order
 * reassembly).
 *
 * DNS (dns.c/h) resolves hostnames to the IPs everything else in this
 * file actually needs -- A records only, one resolution at a time,
 * exposed to other processes via Z_NET_DNS_RESOLVE/_REPLY (znet.h).
 * Most callers don't send those directly: sw/common/zdns.h's
 * z_resolve_host() (used by repl's `telnet` command, the primary
 * caller this was built for) wraps parsing a plain dotted-quad IP
 * and falling back to an actual DNS query into one call. See dns.c's
 * own header comment for scope cuts (no CNAME following, no caching)
 * and docs/networking.md's "DNS client" section for where the
 * nameserver itself comes from (DHCP by default, or the
 * NET_STATIC_DNS build-time override).
 *
 * NTP (ntp.c/h) sets the hardware RTC (rtl/rtc.v, sw/common/zrtc.h)
 * from a public time server -- once a few seconds after the network is
 * up, then hourly. Nothing waits for it and nothing depends on it: a
 * machine that never manages a sync is one that doesn't know the date,
 * not a broken one. It resolves its server's hostname by calling
 * dns.c directly with net's OWN pid as the requester, rather than
 * through zdns.h's blocking wrapper, which would deadlock here -- see
 * ntp.c's header comment for why, and for what an SNTP client
 * deliberately leaves out. Other processes can prod it with
 * Z_NET_NTP_SYNC (sw/common/zntp.h); nothing needs it to READ the
 * time, which is a plain load from a memory-mapped register.
 *
 * IP config: DHCP by default (sw/apps/net/dhcp.c -- DISCOVER/OFFER/
 * REQUEST/ACK, run once at startup, no renewal -- see that file's own
 * header comment for the full design and why it's scoped that way),
 * falling back to the static config below (OUR_IP/OUR_NETMASK/
 * OUR_GATEWAY, themselves just this file's names for the Makefile's
 * NET_STATIC_IP/NETMASK/GATEWAY) if no DHCP server answers within
 * dhcp_acquire()'s retry budget. Build with `make NET_DHCP=0` to skip
 * DHCP entirely and always use the static config instead -- e.g. for
 * a network with no DHCP server, or any setup that wants a fixed
 * address regardless of what a server might offer. Either way, set
 * NET_STATIC_IP/NET_STATIC_NETMASK/NET_STATIC_GATEWAY (dotted-quad or
 * hex, see the Makefile) to override the static values themselves --
 * they default to the ASSUMED-typical config this file always used
 * before DHCP existed (a home-router /24 with gateway at .1; only the
 * IP address, 192.168.178.230, was ever actually specified for it --
 * see docs/networking.md's "Config" section). For same-subnet traffic
 * the gateway's exact value won't matter either way, since it's only
 * consulted for destinations outside the local subnet.
 *
 * On startup, checks rtl/csrs.v's capability CSR (sw/common/zsoc.h,
 * docs/csrs.md) to confirm THIS board's build actually has the
 * ethernet backend (SPI_ETH or ETH_RMII) this binary was compiled
 * for, exiting cleanly (not hanging) if it's confirmed absent -- e.g.
 * Lakritz, which has neither. This is what lets sw/os/sh.c's `init`
 * always attempt starting net now, on every board, instead of the
 * old pid-reservation-only workaround -- see net_phy.h's own header
 * comment for the full story.
 *
 * Run with:
 *   > run net
 *
 * Then, from another machine on the same network:
 *   $ ping 192.168.178.230
 *
 * And from the Zeitlos shell, once a TFTP server is running on some
 * host on the network:
 *   > tget <server-ip> <remote-file> [local-file]
 *   > tput <server-ip> <local-file> [remote-file]
 */

// Set by sw/apps/net/Makefile (NTP_ENABLE ?= 1). Defined here first
// because the #include below is itself guarded on it -- a fallback
// further down, alongside the NET_STATIC_* ones, would be too late and
// would silently build without the header on a standalone compile.
#ifndef NTP_ENABLE
#define NTP_ENABLE 1
#endif

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>		// malloc(): higher socket slots' queues

#include "../../common/zeitlos.h"
#include "../../common/znet.h"
#include "../../common/zstream.h"
#include "../../common/zport.h"
#include "../../common/zsoc.h"
#include "../../common/zntp.h"
#include "../../common/zusbproto.h"	// Z_USB_EVENT
#include "net_phy.h"
#ifdef NETX
#include "netif.h"
#include "netx.h"
#include "xlink_eth.h"
#include "../../common/zusbd.h"	// Z_USBD_LINK_*: share0 and the link
#include "netbt.h"		// bt and the ESP32's Bluetooth controller
#endif
#include "usb_ecm.h"		// usb_ecm_rx_pending()
#include "eth.h"
#include "arp.h"
#include "ip.h"
#include "dhcp.h"
#include "dns.h"
#include "mdns.h"		// DNS-SD browsing: Z_NET_BROWSE
#if NTP_ENABLE
#include "ntp.h"
#endif
#include "tftp.h"
#include "tcp.h"
#if NET_NFS
#include "nfs.h"
#endif
#include "../../common/znfsproto.h"	// its subject numbers, for the check below
#include "../../common/zrng.h"
#include "telnet.h"
#if NET_SOCK
#include "sock.h"
#include "tcp.h"		// tcp_set_rx_window(), tcp_ack_now()
#include "relay.h"		// accepted connections: Z_NET_LISTEN, docs/netserve.md
#endif
#include "netcfg.h"
#include "screen.h"
#include "netprof.h"
#if SSH_ENABLE
#include "ssh/ssh.h"
#endif

// no factory MAC on this chip -- locally-administered address (the
// 0x02 first-octet bit pattern marks it as such, avoiding any clash
// with real vendor-assigned addresses)
// Not const since USB ethernet: an adapter has an address of its own,
// and its receive filter only ever passes frames for THAT one, so net
// adopts it (net_phy_t's get_mac, sw/apps/net/usb_ecm.c). Every other
// backend leaves this as it is.
static uint8_t our_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };

// NET_DHCP and NET_STATIC_IP/NETMASK/GATEWAY/DNS are set by
// sw/apps/net/Makefile (NET_DHCP ?= 1, NET_STATIC_* default to
// 192.168.178.230/24 gw .1 dns none) -- see that Makefile's own
// comment. #ifndef fallbacks here are just so this file still
// compiles standalone (e.g. a syntax-check invocation of gcc without
// the Makefile's -D flags); the Makefile always defines all five for
// a real build, so these defaults normally never matter in practice.
#ifndef NET_DHCP
#define NET_DHCP 1
#endif

// How long an ESP32 link that bitstream detection chose gets to say
// HELLO before a USB adapter is used instead (phy=auto, see main()):
// at least ESP32_PROBE_MIN, then as soon as an adapter is there, and
// never past ESP32_PROBE_MAX. A module that is plugged in boots and
// answers well inside the minimum.
#define ESP32_PROBE_MIN		(Z_TICK_HZ * 3)
#define ESP32_PROBE_MAX		(Z_TICK_HZ * 10)
#ifndef NET_STATIC_IP
#define NET_STATIC_IP       0xC0A8B2E6u	// 192.168.178.230
#endif
#ifndef NET_STATIC_NETMASK
#define NET_STATIC_NETMASK  0xFFFFFF00u	// 255.255.255.0
#endif
#ifndef NET_STATIC_GATEWAY
#define NET_STATIC_GATEWAY  0xC0A8B201u	// 192.168.178.1
#endif
#ifndef NET_STATIC_DNS
#define NET_STATIC_DNS      0x00000000u	// none -- see "Config" below
#endif
#ifndef NET_STATIC_NTP
#define NET_STATIC_NTP      0x00000000u	// none -- resolve NTP_SERVER by name
#endif

// kept as the OUR_* names below since every existing comment/message
// in this file already refers to them that way -- NET_STATIC_* is
// just the Makefile-facing spelling of the exact same three values.
// With NET_DHCP=1 (the default) these are only the FALLBACK, used if
// no DHCP server answers dhcp_acquire()'s retries -- ASSUMED-typical
// values (a home-router /24, gateway at .1), not necessarily right
// for your network; see docs/networking.md's "Config" section. With
// NET_DHCP=0 these are used unconditionally instead -- set them via
// `make NET_STATIC_IP=... NET_STATIC_NETMASK=... NET_STATIC_GATEWAY=...`
// (dotted-quad or hex, either works -- see the Makefile).
#define OUR_IP       NET_STATIC_IP
#define OUR_NETMASK  NET_STATIC_NETMASK
#define OUR_GATEWAY  NET_STATIC_GATEWAY

// unlike OUR_IP/NETMASK/GATEWAY above, NET_STATIC_DNS is NOT a
// DHCP-failure fallback -- it's a standing manual override, checked
// AFTER dhcp_acquire() regardless of whether DHCP itself succeeded or
// even ran at all (NET_DHCP=0). Left as 0 (the default), whatever
// nameserver DHCP handed back (option 6) is used as-is, including
// "none" if DHCP didn't offer one or wasn't run. Set explicitly, it
// always wins over whatever DHCP said -- see this file's main() and
// docs/networking.md's "Config"/"DNS client" sections for the full
// reasoning on why DNS gets this different-from-IP/gateway treatment.
#define OUR_DNS      NET_STATIC_DNS

// Same standing-override shape as OUR_DNS above, one step further: set
// it and ntp.c talks to exactly that address and never asks DNS at
// all; leave it 0 (the default) and ntp.c resolves the Makefile's
// NTP_SERVER hostname instead. There is no DHCP option involved either
// way -- option 42 exists, but no home router this has been tried
// against offers it, and a public pool is a better default than
// whatever a consumer router thinks a time server is.
#define OUR_NTP      NET_STATIC_NTP

static bool transfer_active = false;

// Whether ntp_init() found something to do -- false on a build with
// NTP_ENABLE=0 or a bitstream without rtl/rtc.v. Kept here rather than
// asked of ntp.c because it is answered once, at startup, and only
// Z_NET_NTP_STATUS ever wants it.
static bool ntp_enabled = false;

// only PUT needs a final reply sent from here -- for GET, the stream
// itself (opened directly by the receiver, see handle_stream_open())
// already carries completion/failure via Z_STREAM_EOF/Z_STREAM_ERROR,
// so there's nothing left for net.c itself to notify once tftp_poll()
// reports done.
static bool pending_is_put = false;
static uint32_t pending_to = 0;
static uint32_t pending_tag = 0;

// -- telnet: net acts as a zport provider (sw/common/zport.h,
// docs/ports.md) for a single telnet session at a time, matching
// tcp.c's own single-TCB constraint (there can only ever be one TCP
// connection open, so there can only ever be one telnet session
// either). See docs/networking.md's "TCP + telnet" notes and
// sw/common/zterm.h's Z_TERM_SET_PORT for how a `term` instance ends
// up connecting here in the first place (repl's `telnet <ip>`
// command).
//
// TN_IDLE: no session. TN_CONNECTING: a Z_PORT_CONNECT was accepted
// enough to start the TCP handshake, but CONNECTED/REFUSED hasn't
// been sent back to the waiting client yet -- see
// handle_telnet_port_connect() for why that has to be deferred.
// TN_ACTIVE: telnet_port is a real, accepted zport connection,
// relaying both directions.
typedef enum { TN_IDLE, TN_CONNECTING, TN_ACTIVE } telnet_session_state_t;

static telnet_session_state_t telnet_state = TN_IDLE;
static z_port_t telnet_port;
static uint32_t telnet_client_pid;	// valid once state != TN_IDLE
#define TELNET_CONN_ID 1			// only one connection ever -- no
									// need to hand out distinct ids

#if NET_SOCK

// -- sock: a raw TCP session type, one connection from tcp.c's pool --
//
// The third and last consumer of tcp.c's one connection. Same shape
// as telnet's state machine above and for the same reasons -- the
// CONNECTED/REFUSED reply has to wait for the TCP handshake, so there
// is a SO_CONNECTING state in between.
//
// This exists so that `web` (sw/apps/web, docs/web_app.md) can carry
// HTTP and TLS itself rather than putting either into this app. See
// sock.h on why it cannot simply be telnet with a port number.
//
// SO_DRAIN and SO_ACKWAIT are the tail of an orderly close. tcp.c has
// already reported CLOSED (and, without half-close, already sent our
// FIN) while bytes it delivered are still in rxq or still waiting for
// the client's ack. Releasing the slot there drops those bytes, and
// closing the port first makes z_port_handle_ack() ignore the acks, so
// the next session reuses a z_port_t whose pending count is stuck.
// DRAIN keeps the port open until rxq is empty. ACKWAIT keeps the slot
// until pending_count hits zero, and those acks go through
// z_port_handle_ack_closed().
typedef enum {
	SO_IDLE, SO_CONNECTING, SO_ACTIVE, SO_DRAIN, SO_ACKWAIT
} sock_session_state_t;

// A FRESH connection id per socket session, not a fixed one.
//
// Telnet and SSH can use constants because a stale DATA from one is
// distinguishable from the other. That is not enough here: a client
// that closes a socket and immediately opens another -- which is
// exactly what following a redirect does -- would find data queued
// from the OLD session arriving on the new one, since this app does
// not learn about the close until it reads the message, and by then
// it has already relayed whatever TCP handed it.
//
// The peer then feeds those bytes into a fresh TLS context as if they
// were its ServerHello, and the first thing it sees is a record
// length made of the middle of somebody's certificate.
//
// Starts at 3 so it never collides with TELNET_CONN_ID or
// SSH_CONN_ID, and steps by 1 per session -- across every slot, so an
// id names one session of one slot, and a DATA or CLOSE finds its slot
// by id alone.
static uint32_t sock_conn_seq = 3;

// One socket session per sock.c slot (NET_SOCK_SLOTS, sock.h), so the
// browser can fetch while an IRC client holds a connection open.
// docs/networking.md, "More than one socket".
//
// Slot 0's receive queue is the static one it always was: the browser
// is the heaviest user, and its path is unchanged by the others
// existing. A higher slot allocates its queue when it opens and frees
// it when it closes, so a slot that is not in use costs its few dozen
// bytes here and nothing more -- net is a core app and has to fit a
// 1MB board. If that allocation fails, the connect is refused with a
// reason rather than squeezed.
typedef struct {
	sock_session_state_t	state;
	z_port_t				port;
	uint32_t				client_pid;
	uint32_t				conn_id;
	uint8_t					*rxq;
	uint32_t				rx_len;
	uint32_t				rx_total;
	uint32_t				rx_relayed;
	uint32_t				rx_high;		// deepest the queue has been
	uint16_t				win_last;
	bool					win_reopened;
} sock_sess_t;

static sock_sess_t socks[NET_SOCK_SLOTS];

#endif

#if SSH_ENABLE

// -- ssh: a second zport session type, one connection from the pool --
//
// tcp.c has one connection, so SSH and telnet are mutually exclusive
// and both states are checked before either starts. That is not a
// limitation worth engineering around here: one `term` window is
// having one remote session either way.
//
// The pending-token record is the other half of the Z_NET_SSH_PREPARE
// handshake described in sw/common/znet.h -- `repl` registers the
// username here in a single hop (where its strings resolve correctly)
// and gets back a token that `term` can carry as a plain scalar.
typedef enum { SSH_IDLE, SSH_ACTIVE } ssh_session_state_t;

static ssh_session_state_t ssh_state = SSH_IDLE;
static z_port_t ssh_port;
static uint32_t ssh_client_pid;
#define SSH_CONN_ID 2				// distinct from TELNET_CONN_ID so a
									// stale DATA from a previous telnet
									// session cannot be mistaken for ours

static struct {
	bool valid;
	uint32_t token;
	uint32_t ip;
	uint16_t port;
	char user[64];
	uint32_t expires;			// z_uptime_ticks() deadline
} ssh_pending;

// ~30 seconds at the kernel tick rate. Long enough for a user to
// finish whatever `repl` was doing between PREPARE and the actual
// connect, short enough that an abandoned token does not sit in memory
// holding a username for the rest of the boot.
#define SSH_TOKEN_TTL_TICKS (732 * 30)

#endif

// tftp_handle_stream_msg() returns void, so there is no way to ask it
// whether it recognised a message. This wrapper answers that question
// for the dispatch chain's catch-all without changing tftp.h's own
// contract: the stream subjects are exactly the ones it handles.
static bool tftp_handle_stream_msg_checked(const z_msg_t *msg) {
	if (msg->subject == Z_STREAM_OPEN_REPLY ||
		msg->subject == Z_STREAM_PULL || msg->subject == Z_STREAM_CHUNK ||
		msg->subject == Z_STREAM_EOF || msg->subject == Z_STREAM_ERROR ||
		msg->subject == Z_STREAM_ABORT) {
		tftp_handle_stream_msg((z_msg_t *)msg);
		return true;
	}
	return false;
}

// -- SUBJECT COLLISION CHECK --
//
// net's subject numbers come from three headers (znet.h, zntp.h,
// zstream.h) that continue one shared sequence, and nothing but
// convention keeps them apart. Reusing a number does not fail to
// compile and does not look wrong at runtime: the dispatch chain below
// is a series of `else if`, so the FIRST matching branch wins and the
// message is handled -- by the wrong handler, silently.
//
// That is not hypothetical. Z_NET_SSH_PREPARE was added at 306, which
// zntp.h already used for Z_NET_NTP_SYNC, and every `ssh` command was
// quietly delivered to the NTP sync handler.
//
// So every subject this file dispatches is listed here and checked
// against every other. A negative array size rather than
// _Static_assert(): this tree builds --std=gnu99.
#define Z_SUBJ_DISTINCT2(a, b) ((a) != (b))
typedef char net_subject_numbers_are_distinct[
	(Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_NTP_SYNC) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_NTP_STATUS) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_DNS_RESOLVE) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_DNS_RESOLVE_REPLY) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_TFTP_PUT) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_NET_DEBUG_DUMP) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE, Z_STREAM_OPEN) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE_REPLY, Z_NET_NTP_SYNC) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE_REPLY, Z_NET_NTP_STATUS) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE_REPLY, Z_NET_DNS_RESOLVE_REPLY) &&
	 Z_SUBJ_DISTINCT2(Z_NET_SSH_PREPARE_REPLY, Z_NET_TFTP_PUT_REPLY) &&
	 Z_SUBJ_DISTINCT2(Z_NET_NTP_SYNC, Z_NET_DNS_RESOLVE) &&
	 Z_SUBJ_DISTINCT2(Z_NET_NTP_STATUS, Z_NET_DNS_RESOLVE_REPLY) &&
	 Z_SUBJ_DISTINCT2(Z_NET_TFTP_PUT, Z_NET_DNS_RESOLVE) &&
	 Z_SUBJ_DISTINCT2(Z_NET_DEBUG_DUMP, Z_NET_NTP_SYNC) &&
	 Z_SUBJ_DISTINCT2(Z_NET_DEBUG_DUMP, Z_NET_NTP_STATUS) &&
	 Z_SUBJ_DISTINCT2(Z_NET_DEBUG_DUMP, Z_NET_DNS_RESOLVE) &&
	 Z_SUBJ_DISTINCT2(Z_NET_DEBUG_DUMP, Z_NET_TFTP_PUT) &&
	 Z_SUBJ_DISTINCT2(Z_NET_DEBUG_DUMP, Z_STREAM_OPEN) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE, Z_NET_NTP_SYNC) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE, Z_NET_NTP_STATUS) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE, Z_NET_NFS_REQ) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE, Z_NET_NFS_EVENT) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE, Z_STREAM_OPEN) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE_REPLY, Z_NET_NFS_REPLY) &&
	 Z_SUBJ_DISTINCT2(Z_NET_BROWSE_REPLY, Z_NET_NTP_STATUS)) ? 1 : -1];

static void print_ip(uint32_t ip) {
	printf("%ld.%ld.%ld.%ld",
		(long)((ip >> 24) & 0xFF), (long)((ip >> 16) & 0xFF),
		(long)((ip >> 8) & 0xFF), (long)(ip & 0xFF));
}

/*
 * Replies are built in static storage, never malloc()ed.
 *
 * A reply payload is borrowed: the kernel hands the receiver a pointer
 * into this process, so it cannot be freed at the point of sending
 * (docs/messaging.md, "Payload lifetime, and the leak it used to
 * cause"). The same rule as dns_reply() in dns.c. These replies used
 * to be z_obj_map()/z_map_set() and were left allocated, on the
 * argument that each one was one-shot and the cost bounded. It is not.
 * Every one of them answers something a person can repeat: a tput, an
 * ssh prepare, a refused connection. z_map_set() copies what it is
 * given, so the temporary z_obj_str() was lost on the spot as well.
 *
 * One ring serves every map this file builds. Four slots: a requester
 * reads its reply before it asks again, and the replies that go
 * somewhere else (a second connection failing, the busy path) only
 * need the previous slot to stay intact until that read. Keys and the
 * fixed texts are string literals. The one text that is not -- tput's
 * error, which arrives in a stack buffer -- is copied into the slot.
 * A bare Z_PORT_REFUSED string is a literal already, so it needs no
 * slot: the object is just a pointer to it.
 */
#define NET_REPLY_SLOTS 4
#define NET_REPLY_TEXT  64

typedef struct {
	z_obj_table_t t;
	z_obj_t k[3], v[3];
	char text[NET_REPLY_TEXT];
} net_reply_slot_t;

static net_reply_slot_t net_reply_ring[NET_REPLY_SLOTS];
static uint32_t net_reply_next;

static net_reply_slot_t *net_reply_take(void) {
	net_reply_slot_t *r = &net_reply_ring[net_reply_next % NET_REPLY_SLOTS];
	net_reply_next++;
	memset(r, 0, sizeof(*r));
	return r;
}

static z_obj_t net_reply_map(net_reply_slot_t *r, uint32_t n) {
	r->t.len = n;
	r->t.a = r->k;
	r->t.b = r->v;
	z_obj_t o;
	o.type = Z_MAP;
	o.val.ptr = &r->t;
	return o;
}

static void net_kv_u32(net_reply_slot_t *r, int i, const char *key, uint32_t v) {
	r->k[i].type = Z_STR;
	r->k[i].val.str = (char *)key;
	r->v[i].type = Z_UINT32;
	r->v[i].val.uint32 = v;
}

static void net_kv_lit(net_reply_slot_t *r, int i, const char *key, const char *s) {
	r->k[i].type = Z_STR;
	r->k[i].val.str = (char *)key;
	r->v[i].type = Z_STR;
	r->v[i].val.str = (char *)s;
}

/* `msg` is a string literal. It has to outlive the receiver's read. */
static void reply_error(uint32_t to, uint32_t subject, uint32_t tag, const char *msg) {
	net_reply_slot_t *r = net_reply_take();
	net_kv_u32(r, 0, "ok", 0);
	net_kv_lit(r, 1, "error", msg);
	z_msg_new_send(to, subject, tag, net_reply_map(r, 2));
}

static z_obj_t net_lit_str(const char *s) {
	z_obj_t o;
	o.type = Z_STR;
	o.val.str = (char *)s;
	return o;
}

// a Z_STREAM_OPEN arriving at net always means "start a TFTP GET" --
// there's currently only one thing an open can mean here (see
// znet.h's comment). payload: Z_MAP{"ip":Z_UINT32, "filename":Z_STR}.
static void handle_stream_open(z_msg_t *msg) {

	if (transfer_active) {
		zstream_reject(msg->from, msg->tag, "net is busy with another transfer");
		return;
	}

	z_obj_t *ip_obj = z_map_find(&msg->obj, "ip");
	z_obj_t *fn_obj = z_map_find(&msg->obj, "filename");

	if (!ip_obj || ip_obj->type != Z_UINT32 || !fn_obj || fn_obj->type != Z_STR) {
		zstream_reject(msg->from, msg->tag, "bad request");
		return;
	}

	char filename[64];
	strncpy(filename, fn_obj->val.str, sizeof(filename) - 1);
	filename[sizeof(filename) - 1] = 0;

	printf("net: tftp get '%s' from ", filename);
	print_ip(ip_obj->val.uint32);
	printf(" for pid %ld\n", (long)msg->from);

	tftp_get_start(ip_obj->val.uint32, filename, msg->from, msg->tag);

	pending_is_put = false;
	transfer_active = true;

}

static void handle_tftp_put_request(z_msg_t *msg) {

	if (transfer_active) {
		reply_error(msg->from, Z_NET_TFTP_PUT_REPLY, msg->tag, "net is busy with another transfer");
		return;
	}

	z_obj_t *ip_obj = z_map_find(&msg->obj, "ip");
	z_obj_t *fn_obj = z_map_find(&msg->obj, "filename");

	if (!ip_obj || ip_obj->type != Z_UINT32 || !fn_obj || fn_obj->type != Z_STR) {
		reply_error(msg->from, Z_NET_TFTP_PUT_REPLY, msg->tag, "bad request");
		return;
	}

	char filename[64];
	strncpy(filename, fn_obj->val.str, sizeof(filename) - 1);
	filename[sizeof(filename) - 1] = 0;

	printf("net: tftp put '%s' to ", filename);
	print_ip(ip_obj->val.uint32);
	printf(" for pid %ld\n", (long)msg->from);

	// net becomes the zstream *consumer* here -- tftp_put_start()
	// opens a stream back to msg->from to pull the file's bytes (see
	// tftp.h). the requester needs to be ready to act as a producer
	// (respond to our Z_STREAM_OPEN) essentially immediately after
	// sending this.
	tftp_put_start(ip_obj->val.uint32, filename, msg->from);

	pending_to = msg->from;
	pending_tag = msg->tag;
	pending_is_put = true;
	transfer_active = true;

}

// -- telnet: tcp.c/telnet.c event callbacks --

// the TCP handshake (started from handle_telnet_port_connect() below)
// completed -- only now do we tell the waiting `term` it's connected,
// mirroring what z_port_accept() does internally (zport.c). Can't
// call z_port_accept() itself here since it needs the original
// z_msg_t, which is long gone by the time an async TCP handshake
// resolves -- telnet_client_pid (captured at CONNECT time) is all it
// would have given us anyway.
static void telnet_on_established(void) {
	telnet_port.peer_pid = telnet_client_pid;
	telnet_port.conn_id = TELNET_CONN_ID;
	telnet_port.connected = true;
	telnet_state = TN_ACTIVE;
	z_msg_new_send(telnet_client_pid, Z_PORT_CONNECTED, 0, z_obj_uint32(TELNET_CONN_ID));
	printf("net: telnet connected, relaying to pid %ld\n", (long)telnet_client_pid);
}

static void telnet_on_data(const uint8_t *data, uint16_t len) {
	if (telnet_state != TN_ACTIVE) return;
	z_port_send(&telnet_port, data, len);
}

// covers both "the handshake itself never completed" (state was
// still TN_CONNECTING) and "an established session ended" (state was
// TN_ACTIVE) -- tcp.h's TCP_EVENT_CLOSED documents the same two-in-one
// shape, telnet.c just passes it straight through.
static void telnet_on_closed(void) {

	if (telnet_state == TN_CONNECTING) {
		// term's own connect_port() (term.c) uses
		// TERM_TELNET_CONNECT_TIMEOUT_TICKS for this specific
		// connection (~45s -- long enough to cover this file's own
		// tcp.c worst-case retry budget, ~31.5s, with margin), not
		// zport.h's ~2s default -- found via a real bug where the 2s
		// default was shorter than tcp.c's own retry budget, so term
		// always gave up locally before this could ever fire. If this
		// message still arrives after term's (now much longer)
		// timeout has already fired, it's harmlessly ignored on
		// term's end (same accepted limitation z_port_connect()
		// already documents).
		z_msg_new_send(telnet_client_pid, Z_PORT_REFUSED, 0,
			net_lit_str("net: telnet connection failed"));
		printf("net: telnet connect to pid %ld failed\n", (long)telnet_client_pid);
	} else if (telnet_state == TN_ACTIVE) {
		z_port_close(&telnet_port);	// notifies the peer -- term
										// falls back to local echo on
										// receiving this (term.c)
		printf("net: telnet session ended\n");
	}

	telnet_state = TN_IDLE;

}

#if NET_SOCK

// -- sock: sock.c callbacks --

// The TCP handshake completed. Same deferral telnet uses, and for the
// same reason: z_port_accept() needs the original z_msg_t, which is
// long gone by the time an async handshake resolves.
static void sock_on_established(int k) {
	sock_sess_t *x = &socks[k];
	x->port.peer_pid = x->client_pid;
	x->port.conn_id = x->conn_id;
	x->port.connected = true;
	x->state = SO_ACTIVE;
	z_msg_new_send(x->client_pid, Z_PORT_CONNECTED, 0,
		z_obj_uint32(x->conn_id));
	printf("net: socket %d connected, relaying to pid %ld\n",
		k, (long)x->client_pid);
}

#define SOCK_RX_QUEUE_LEN 16384

// Bytes per relayed message. See sock_rx_flush().
#define SOCK_CHUNK 4096

// Chunks a socket may have out with its client at once. Each is a heap
// copy in net until the client acks it, and a client may hold its acks
// until it has used the bytes (update does, as its flow control) -- so
// the port's own limit, Z_PORT_MAX_PENDING_SENDS (8, 32KB), is more
// than net's whole stack and heap (APP_STACK, Makefile), and a higher
// slot's queue is on that heap too. Past what fits, every z_port_send()
// failed to allocate and said so, on every pass of the main loop: the
// bytes waited in the queue and nothing was lost, but the console
// filled. Two keep the client busy; the rest waits in the queue, which
// is what the queue is for (docs/networking.md, "Backpressure").
#define SOCK_INFLIGHT 2

static uint8_t sock_rx_queue0[SOCK_RX_QUEUE_LEN];	// slot 0's; see sock_sess_t

// The window each socket advertises follows the room left in ITS
// queue, less a segment of headroom (docs/networking.md,
// "Backpressure").
static void sock_update_window(int k) {

	sock_sess_t *x = &socks[k];
	uint32_t space = SOCK_RX_QUEUE_LEN - x->rx_len;
	uint32_t w;

	if (space > tcp_rx_mss()) space -= tcp_rx_mss();
	else space = 0;

	if (space > TCP_RX_WINDOW) space = TCP_RX_WINDOW;

	w = (space < tcp_rx_mss()) ? 0 : space;

	if ((uint16_t)w == x->win_last) return;

	if (sock_tcp(k)) tcp_set_rx_window(sock_tcp(k), (uint16_t)w);

	if (x->win_last == 0 && w != 0) x->win_reopened = true;

	x->win_last = (uint16_t)w;

}

// Relays what is queued to the client in SOCK_CHUNK pieces, as far as
// the port's outstanding-send limit allows; the rest waits for an ack.
static void sock_release(int k);

static void sock_rx_flush(int k) {

	sock_sess_t *x = &socks[k];

	while (x->rx_len && x->port.connected &&
		(x->state == SO_ACTIVE || x->state == SO_DRAIN)) {

		uint32_t n = x->rx_len > SOCK_CHUNK ? SOCK_CHUNK : x->rx_len;

		// The next ack lets more go (the Z_PORT_DATA_ACK handler).
		if (x->port.pending_count >= SOCK_INFLIGHT) break;

		if (z_port_send(&x->port, x->rxq, n) != Z_OK) return;

		memmove(x->rxq, x->rxq + n, x->rx_len - n);
		x->rx_len -= n;
		x->rx_relayed += n;

	}

	sock_update_window(k);

	// The FIN already went out. What remains is local delivery: once
	// the queue is empty the client can be told, and the slot stays
	// only for the acks still outstanding.
	if (x->state == SO_DRAIN && x->rx_len == 0) {
		z_port_close(&x->port);
		if (x->port.pending_count) x->state = SO_ACKWAIT;
		else sock_release(k);
	}

}

// Gives back a higher slot's queue once its session is over.
static void sock_ack(uint32_t to, uint32_t tag) {
	z_msg_t m;
	m.from = to;
	m.tag = tag;
	m.obj.type = Z_BLOB;
	z_port_send_ack(&m);
}

static void sock_release(int k) {
	sock_sess_t *x = &socks[k];
	sock_drop_held(k, sock_ack);			// anything still held: acked, so the client can free it
	if (k > 0 && x->rxq) { free(x->rxq); x->rxq = NULL; }
	x->rx_len = 0;
	x->state = SO_IDLE;
}

static void sock_on_data(int k, const uint8_t *data, uint16_t len) {

	sock_sess_t *x = &socks[k];

	if (x->state != SO_ACTIVE) return;

	x->rx_total += len;

	if (x->rx_len + len > SOCK_RX_QUEUE_LEN) {
		printf("net: socket %d rx queue full at %lu bytes "
			"(relayed %lu) -- dropping connection\n", k,
			(unsigned long)x->rx_total, (unsigned long)x->rx_relayed);
		sock_abort(k);
		z_port_close(&x->port);
		sock_release(k);
		return;
	}

	memcpy(x->rxq + x->rx_len, data, len);
	x->rx_len += len;
	if (x->rx_len > x->rx_high) x->rx_high = x->rx_len;

	sock_rx_flush(k);
	sock_update_window(k);

}

static void sock_on_closed(int k) {

	sock_sess_t *x = &socks[k];

	if (x->state == SO_CONNECTING) {
		z_msg_new_send(x->client_pid, Z_PORT_REFUSED, 0,
			net_lit_str("net: tcp connection failed"));
		printf("net: socket %d connect for pid %ld failed\n",
			k, (long)x->client_pid);
	} else if (x->state == SO_ACTIVE) {
		{
			uint32_t io = 0, dup = 0, gap = 0;
			tcp_stats(&io, &dup, &gap);
			printf("net: socket %d session ended, %lu bytes, queue peak %lu\n",
				k, (unsigned long)x->rx_total, (unsigned long)x->rx_high);
			printf("net: segments: %lu in order, %lu dup, %lu gap\n",
				(unsigned long)io, (unsigned long)dup, (unsigned long)gap);
		}
		// Bytes TCP already accepted are still in rxq. Hand them to
		// the client before closing the port; closing now would drop
		// them and strand the pending-send count.
		if (x->rx_len) {
			x->state = SO_DRAIN;
			sock_rx_flush(k);
			return;
		}
		z_port_close(&x->port);
		if (x->port.pending_count) {
			x->state = SO_ACKWAIT;
			return;
		}
	}

	sock_release(k);

}

#endif

#if SSH_ENABLE

// -- ssh: ssh.c callbacks --

// Everything the SSH layer wants the user to see: progress lines,
// the host key fingerprint, prompts, and channel data once the shell
// is up. All of it is just bytes to the port, which is the whole
// reason prompting in band works (see ssh.h).
static void ssh_on_out(const uint8_t *data, uint16_t len) {
	if (ssh_state != SSH_ACTIVE) return;
	z_port_send(&ssh_port, data, len);
}

static void ssh_on_ready(void) {
	printf("net: ssh shell open, relaying to pid %ld\n", (long)ssh_client_pid);
}

static void ssh_on_closed(const char *reason) {
	if (ssh_state == SSH_ACTIVE) {
		// The reason text has already gone to the port as part of the
		// session output (ssh.c does that), so this only has to tear
		// the port down -- term falls back to local echo on receiving
		// it, same as telnet.
		z_port_close(&ssh_port);
		printf("net: ssh session ended: %s\n", reason ? reason : "?");
	}
	ssh_state = SSH_IDLE;
}

// -- ssh: Z_NET_SSH_PREPARE --

static void handle_ssh_prepare(const z_msg_t *msg) {

	z_obj_t *user_obj, *ip_obj, *port_obj;

	// Unconditional, before any validation: this one line distinguishes
	// "net never got the message" from "net got it and refused", which
	// from repl's end look identical.
	printf("net: Z_NET_SSH_PREPARE from pid %ld\n", (long)msg->from);
	z_obj_t reply;
	uint32_t token;

	if (msg->obj.type != Z_MAP) {
		reply_error(msg->from, Z_NET_SSH_PREPARE_REPLY, msg->tag,
			"ssh: bad prepare request");
		return;
	}

	// The cast drops const because z_map_find() takes a non-const map
	// (zobj.h) despite only reading it. Same thing handle_dns_resolve()
	// and the rest of this file already do with msg->obj; changing the
	// signature is the right fix and a wider change than this belongs to.
	user_obj = z_map_find((z_obj_t *)&msg->obj, "user");
	ip_obj   = z_map_find((z_obj_t *)&msg->obj, "ip");
	port_obj = z_map_find((z_obj_t *)&msg->obj, "port");

	if (!ip_obj || ip_obj->type != Z_UINT32) {
		reply_error(msg->from, Z_NET_SSH_PREPARE_REPLY, msg->tag,
			"ssh: prepare requires a target IP");
		return;
	}

	// One ssh session at a time (ssh.c keeps one). Telnet and socket
	// sessions no longer exclude it: tcp.c has a pool.
	if (ssh_state != SSH_IDLE) {
		reply_error(msg->from, Z_NET_SSH_PREPARE_REPLY, msg->tag,
			"net: an ssh session is already open");
		return;
	}

	// Refuse here, at the earliest point, rather than at connect time.
	// ssh_connect() checks this too and would refuse anyway, but by
	// then `repl` has already told the user it is connecting and `term`
	// has left its repl connection -- so the failure would arrive in a
	// window that had just been disconnected from everything.
	if (!z_rng_secure()) {
		reply_error(msg->from, Z_NET_SSH_PREPARE_REPLY, msg->tag,
			"ssh: no trustworthy entropy source -- refusing (see docs/trng.md)");
		return;
	}

	// A random token, not a counter. It is the only thing standing
	// between a CONNECT and the credentials it picks up, and a
	// predictable one would let any process on the system claim a
	// pending session by guessing.
	z_rng_bytes(&token, sizeof(token));
	if (!token) token = 1;		// 0 is the "no pending token" sentinel

	ssh_pending.valid = true;
	ssh_pending.token = token;
	ssh_pending.ip = ip_obj->val.uint32;
	ssh_pending.port = (port_obj && port_obj->type == Z_UINT32 &&
		port_obj->val.uint32) ? (uint16_t)port_obj->val.uint32 : 22;
	ssh_pending.expires = z_uptime_ticks() + SSH_TOKEN_TTL_TICKS;

	ssh_pending.user[0] = 0;
	if (user_obj && user_obj->type == Z_STR && user_obj->val.str) {
		strncpy(ssh_pending.user, user_obj->val.str,
			sizeof(ssh_pending.user) - 1);
		ssh_pending.user[sizeof(ssh_pending.user) - 1] = 0;
	}

	{
		net_reply_slot_t *r = net_reply_take();
		net_kv_u32(r, 0, "ok", 1);
		net_kv_u32(r, 1, "token", token);
		reply = net_reply_map(r, 2);
	}
	z_msg_new_send(msg->from, Z_NET_SSH_PREPARE_REPLY, msg->tag, reply);

	printf("net: ssh prepared for ");
	print_ip(ssh_pending.ip);
	printf(":%d user '%s'\n", (int)ssh_pending.port, ssh_pending.user);

}

// Returns true if this CONNECT is redeeming a valid SSH token. The
// token is consumed either way -- a single use is the point of it.
static bool ssh_claim_token(uint32_t token) {

	if (!ssh_pending.valid || !token || token != ssh_pending.token)
		return false;

	ssh_pending.valid = false;

	if ((int32_t)(z_uptime_ticks() - ssh_pending.expires) > 0) {
		printf("net: ssh token expired\n");
		return false;
	}

	return true;

}

static bool handle_ssh_port_connect(const z_msg_t *msg) {

	if (msg->obj.type != Z_UINT32) {
		printf("net: PORT_CONNECT with no scalar arg -- not ssh\n");
		return false;
	}
	if (!ssh_claim_token(msg->obj.val.uint32)) {
		// Not an error by itself: a telnet connect carries a target IP
		// here and is supposed to fall through. Logged because if an
		// SSH connect ends up in telnet's hands, THIS is the line that
		// says so.
		printf("net: PORT_CONNECT arg %08lx did not match an ssh token "
			"(pending=%d) -- treating as telnet\n",
			(unsigned long)msg->obj.val.uint32, (int)ssh_pending.valid);
		return false;
	}

	if (ssh_state != SSH_IDLE) {
		z_port_refuse(msg, "net: an ssh session is already open");
		return true;
	}

	ssh_client_pid = msg->from;

	// Accepted IMMEDIATELY, unlike telnet, which defers until its TCP
	// handshake resolves. SSH needs the port open first: the whole
	// handshake is several seconds of work with a host key confirmation
	// and a password prompt in the middle, and all of that is rendered
	// through this port. Deferring would mean a frozen window followed
	// by a prompt nobody could answer.
	ssh_port.peer_pid = ssh_client_pid;
	ssh_port.conn_id = SSH_CONN_ID;
	ssh_port.connected = true;
	ssh_state = SSH_ACTIVE;
	z_msg_new_send(ssh_client_pid, Z_PORT_CONNECTED, 0,
		z_obj_uint32(SSH_CONN_ID));

	if (!ssh_connect(ssh_pending.ip, ssh_pending.port,
			ssh_pending.user[0] ? ssh_pending.user : NULL,
			ssh_on_out, ssh_on_ready, ssh_on_closed)) {
		z_port_send(&ssh_port,
			(const uint8_t *)"ssh: could not start session\r\n", 30);
		z_port_close(&ssh_port);
		ssh_state = SSH_IDLE;
		return true;
	}

	// Clear the username out of the pending record now it has been
	// handed over -- it is copied inside ssh.c and there is no reason
	// for a second copy to sit here until the next connect overwrites
	// it.
	memset(ssh_pending.user, 0, sizeof(ssh_pending.user));

	printf("net: ssh connecting for pid %ld\n", (long)ssh_client_pid);
	return true;

}

static bool handle_ssh_port_data(const z_msg_t *msg) {

	uint32_t len;
	void *data;

	if (ssh_state != SSH_ACTIVE || !ssh_port.connected ||
		msg->tag != ssh_port.conn_id) return false;

	len = z_blob_len(&msg->obj);
	data = z_blob_data(&msg->obj);
	if (data && len) ssh_input((const uint8_t *)data, (uint16_t)len);

	z_port_send_ack(msg);
	return true;

}

static bool handle_ssh_port_close(const z_msg_t *msg) {

	if (ssh_state != SSH_ACTIVE || !ssh_port.connected ||
		msg->tag != ssh_port.conn_id) return false;

	ssh_port.connected = false;
	ssh_abort();
	ssh_state = SSH_IDLE;
	printf("net: ssh port closed by peer\n");
	return true;

}

#endif // SSH_ENABLE

// -- telnet: zport provider side (Z_PORT_CONNECT/DATA/CLOSE from a
// `term` instance) --

// a Z_PORT_CONNECT here always means "start a telnet session" --
// there's currently only one thing a CONNECT to net can mean, same
// reasoning Z_STREAM_OPEN's own comment gives for TFTP GET. Requires
// obj=Z_UINT32 (the target IP) -- see zport.h's
// z_port_connect_arg()/zterm.h's Z_TERM_SET_PORT Z_MAP form for how a
// `term` ends up sending that instead of the default Z_NONE.
#if NET_SOCK

// A Z_PORT_CONNECT carrying a Z_MAP means "open a raw TCP socket".
//
// Three provider types now share this one subject, and they are told
// apart by the SHAPE of the argument rather than by a discriminator
// field:
//
//   Z_MAP {ip, port}  -> raw socket (here)
//   Z_UINT32 token    -> ssh, if it matches a live token it issued
//   Z_UINT32 ip       -> telnet
//
// A map is checked FIRST because it is a type test that cannot be
// wrong, where ssh's is a value test that has to guess. Doing it the
// other way round would also make ssh log a "did not match a token"
// line for every socket connect, which is noise on the one path that
// is going to be busiest.
//
// The map may carry pointers, unlike telnet's and ssh's bare scalars,
// and that is safe HERE for a reason worth stating: the
// double-translation bug that forced ssh's token handshake (see
// znet.h) happens when a message object is read by one process and
// re-sent by another. `web` builds this map and sends it straight to
// `net` in one hop, so it is translated exactly once. Nothing
// forwards it.
static bool handle_sock_port_connect(const z_msg_t *msg) {

	z_obj_t *ip_obj, *port_obj;
	uint32_t ip;
	uint32_t port;
	int k;
	sock_sess_t *x;

	if (msg->obj.type != Z_MAP) return false;

	ip_obj = z_map_find((z_obj_t *)&msg->obj, "ip");
	port_obj = z_map_find((z_obj_t *)&msg->obj, "port");

	if (!ip_obj || !port_obj ||
		ip_obj->type != Z_UINT32 || port_obj->type != Z_UINT32) {
		z_port_refuse(msg, "net: socket connect needs {ip, port}");
		return true;
	}

	ip = ip_obj->val.uint32;
	port = port_obj->val.uint32;

	if (port == 0 || port > 65535) {
		z_port_refuse(msg, "net: socket port out of range");
		return true;
	}

	// A slot whose sock.c side and whose session are both idle. The two
	// are checked together: a session is released only after tcp.c has
	// reported the connection closed.
	for (k = 0; k < NET_SOCK_SLOTS; k++)
		if (socks[k].state == SO_IDLE && !sock_tcp(k)) break;
	if (k == NET_SOCK_SLOTS) {
		z_port_refuse(msg, "net: every socket is in use");
		return true;
	}
	x = &socks[k];

	if (k == 0) {
		x->rxq = sock_rx_queue0;
	} else {
		x->rxq = malloc(SOCK_RX_QUEUE_LEN);
		if (!x->rxq) {
			z_port_refuse(msg, "net: no memory for another socket");
			return true;
		}
	}

	x->client_pid = msg->from;

	if (++sock_conn_seq < 3) sock_conn_seq = 3;
	x->conn_id = sock_conn_seq;

	x->rx_total = 0;
	x->rx_relayed = 0;
	x->rx_len = 0;
	x->rx_high = 0;
	tcp_stats_reset();
	x->win_last = 0xFFFF;			// force a fresh advertisement
	x->win_reopened = false;

	printf("net: socket %d connecting to ", k);
	print_ip(ip);
	printf(":%lu for pid %ld\n", (unsigned long)port, (long)x->client_pid);

	if (!sock_connect(k, ip, (uint16_t)port, sock_on_established,
			sock_on_data, sock_on_closed)) {
		sock_release(k);
		z_port_refuse(msg, "net: every tcp connection slot is in use");
		return true;
	}

	// Deliberately no CONNECTED/REFUSED yet -- see sock_on_established()
	// and sock_on_closed().
	x->state = SO_CONNECTING;
	return true;

}

// The session a message from a client belongs to: by connection id,
// which is unique across slots (sock_conn_seq). -1 if none.
static int sock_find(const z_msg_t *msg) {
	for (int k = 0; k < NET_SOCK_SLOTS; k++)
		if (socks[k].state == SO_ACTIVE && socks[k].port.connected &&
		    msg->tag == socks[k].port.conn_id)
			return k;
	return -1;
}

static bool handle_sock_port_data(const z_msg_t *msg) {

	int k = sock_find(msg);
	if (k < 0) return false;

	uint32_t len = z_blob_len(&msg->obj);
	const uint8_t *data = (const uint8_t *)z_blob_data(&msg->obj);
	// what does not fit the send queue waits, unacked (sock.h)
	int r = data && len ? sock_offer(k, data, len, msg->from, msg->tag) : SOCK_QUEUED;
	if (r == SOCK_QUEUED || r == SOCK_NOT_OPEN) z_port_send_ack(msg);
	else if (r == SOCK_OVER) {
		// more than zport lets a sender have outstanding: a misbehaving
		// client -- the only case that still ends a connection
		printf("net: socket %d: client exceeded its send window, dropping connection\n", k);
		z_port_send_ack(msg);
		sock_abort(k);
		z_port_close(&socks[k].port);
		sock_release(k);
	}
	return true;

}

static bool handle_sock_port_close(const z_msg_t *msg) {

	int k = sock_find(msg);
	sock_sess_t *x;
	if (k < 0) return false;
	x = &socks[k];

	printf("net: socket %d closed by peer after %lu bytes received "
		"(relayed %lu, queue peak %lu)\n", k,
		(unsigned long)x->rx_total, (unsigned long)x->rx_relayed,
		(unsigned long)x->rx_high);

	x->port.connected = false;
	sock_abort(k);		// the client is gone -- no reason to wait out a
						// graceful close
	sock_release(k);
	return true;

}

// A socket whose client is no longer running: reset. Its sends will never
// be acked, and it is not there to hear a CLOSE (zport.h); what it had
// held (sock.h) is in its memory, which may be another's by now --
// forgotten, unread and unacked.
static void sock_client_gone(int k) {
	sock_sess_t *x = &socks[k];
	printf("net: socket %d reset: its client (pid %ld) is gone\n", k, (long)x->client_pid);
	sock_drop_held(k, NULL);
	z_port_forget(&x->port);
	sock_abort(k);
	sock_release(k);
}

// sock.c's pump asks before each copy of held data -- once a second
// (sock_check_clients()) is not often enough to never read a dead
// client's memory.
static bool sock_alive(int k) { return z_port_pid_running(socks[k].client_pid); }

// Nothing tells net when a client exits or is killed without closing
// its port: `kill`, a crash, or wm's close icon on a window with
// Z_WIN_FLAG_CLOSE_KILLS_OWNER (web). Its socket stayed open until the
// server happened to close it -- for irc, which the server keeps open,
// indefinitely. Same check relay.c makes of its listeners, about once
// a second: a socket whose client is no longer running is reset.
static void sock_check_clients(void) {

	static uint32_t last;
	uint32_t now = z_uptime_ticks();

	if (now - last < Z_TICK_HZ) return;
	last = now;

	for (int k = 0; k < NET_SOCK_SLOTS; k++) {
		sock_sess_t *x = &socks[k];
		if (x->state == SO_IDLE || z_port_pid_running(x->client_pid)) continue;
		sock_client_gone(k);
	}

}

#endif

static void handle_telnet_port_connect(const z_msg_t *msg) {

#if NET_SOCK
	// A map argument is unambiguously a socket connect. See above.
	if (handle_sock_port_connect(msg)) return;
#else
	// Without NET_SOCK the map form is not merely unsupported, it is
	// unrecognisable -- and falling through to telnet would refuse it
	// with "telnet requires a target IP", which is true and useless.
	// Name the build option instead.
	if (msg->obj.type == Z_MAP) {
		z_port_refuse(msg, "net: built without NET_SOCK -- no raw sockets");
		return;
	}
#endif

#if SSH_ENABLE
	// An SSH token looks exactly like a telnet target IP on the wire --
	// both are a bare Z_UINT32 -- so SSH gets first refusal. It only
	// claims the message if the value matches a live token it issued,
	// so a real IP falls straight through to telnet below.
	if (handle_ssh_port_connect(msg)) return;
#endif

	// One telnet session at a time (telnet.c keeps one); ssh and
	// socket sessions no longer exclude it -- tcp.c has a pool.
	if (telnet_state != TN_IDLE) {
		z_port_refuse(msg, "net: a telnet session is already open");
		return;
	}

	if (msg->obj.type != Z_UINT32) {
		z_port_refuse(msg, "net: telnet requires a target IP");
		return;
	}

	uint32_t ip = msg->obj.val.uint32;
	telnet_client_pid = msg->from;

	printf("net: telnet connecting to ");
	print_ip(ip);
	printf(" for pid %ld\n", (long)telnet_client_pid);

	if (!telnet_connect(ip, telnet_on_established, telnet_on_data, telnet_on_closed)) {
		z_port_refuse(msg, "net: every tcp connection slot is in use");
		return;
	}

	telnet_state = TN_CONNECTING;
	// diagnostic: confirms the TCP layer actually accepted the
	// connection attempt and telnet_state is now TN_CONNECTING --
	// distinguishes "SYN sent, now waiting on the network" (this
	// line) from a silent failure somewhere in tcp.c/telnet.c between
	// here and either telnet_on_established() or telnet_on_closed()
	// eventually firing (see tcp.c's notify() and telnet.c's
	// on_tcp_event(), both of which now log unconditionally for the
	// same reason).
	printf("net: telnet_connect() accepted, state=TN_CONNECTING, "
		"waiting on TCP handshake\n");
	// deliberately no CONNECTED/REFUSED sent yet -- see
	// telnet_on_established()/telnet_on_closed() above, and this
	// file's own header comment on telnet_state.

}

static void handle_telnet_port_data(const z_msg_t *msg) {

	if (telnet_state == TN_ACTIVE && telnet_port.connected &&
		msg->tag == telnet_port.conn_id) {

		uint32_t len = z_blob_len(&msg->obj);
		void *data = z_blob_data(&msg->obj);
		if (data && len) telnet_send((const uint8_t *)data, (uint16_t)len);
		// telnet_send() returning false here (its own outbound queue
		// is full) just drops these bytes -- the same accepted
		// fire-and-forget flow-control gap docs/ports.md already
		// documents for the port protocol itself, not worth building
		// a second layer of backpressure over.

	}

	// tells `term` it's now safe to free its own z_obj_blob()
	// allocation for this message -- see z_port_send_ack()'s own
	// comment (zport.h) for why this has to come after the branch
	// above has genuinely finished reading `data` (telnet_send()
	// already copied whatever it needed via queue_bytes()'s own
	// memcpy(), telnet.c, before returning). Sent unconditionally,
	// even when the guard above didn't match and `data` was never
	// touched at all -- that's still a message `net` will never look
	// at again, and `term`'s own pending-sends slot for it
	// (Z_PORT_MAX_PENDING_SENDS, zport.h) needs an ack to ever be
	// freed regardless of whether `net` did anything useful with it.
	z_port_send_ack(msg);

}

static void handle_telnet_port_close(const z_msg_t *msg) {

	if (telnet_state != TN_ACTIVE || !telnet_port.connected ||
		msg->tag != telnet_port.conn_id) return;

	telnet_port.connected = false;
	telnet_abort();	// term already left -- no reason to wait out a
						// graceful FIN exchange with the remote server
	telnet_state = TN_IDLE;
	printf("net: telnet port closed by peer\n");

}

// a Z_NET_DNS_RESOLVE always carries a Z_STR (the hostname) --
// dns_resolve_start() (dns.c) handles every outcome itself, including
// replying directly to msg->from/msg->tag on failure, so there's
// nothing left for net.c to do here beyond basic payload validation.
static void handle_dns_resolve(const z_msg_t *msg) {

	if (msg->obj.type != Z_STR || !msg->obj.val.str) {
		reply_error(msg->from, Z_NET_DNS_RESOLVE_REPLY, msg->tag,
			"dns: bad request (expected a hostname string)");
		return;
	}

	dns_resolve_start(msg->obj.val.str, msg->from, msg->tag);

}

#if NTP_ENABLE

// -- time sync (sw/common/zntp.h, sw/apps/net/ntp.c) --

// A Z_NET_NTP_SYNC carries no payload -- there is exactly one thing it
// can mean and no parameters to it. Fire-and-forget on the sender's
// side, so nothing is sent back: see zntp.h on why a UI must not block
// on a public server's response time.
static void handle_ntp_sync(const z_msg_t *msg) {
	printf("net: ntp: sync requested by pid %ld\n", (long)msg->from);
	ntp_sync_now();
}

static void handle_ntp_status(const z_msg_t *msg) {

	uint32_t last = ntp_last_sync_ticks();
	net_reply_slot_t *r = net_reply_take();

	net_kv_u32(r, 0, "enabled", ntp_enabled ? 1 : 0);
	net_kv_u32(r, 1, "synced", ntp_ever_synced() ? 1 : 0);
	net_kv_u32(r, 2, "age", last ? (z_uptime_ticks() - last) : 0);
	z_msg_new_send(msg->from, Z_NET_NTP_STATUS, msg->tag, net_reply_map(r, 3));

}

#else

// NTP compiled out entirely (`make NTP_ENABLE=0`) -- ntp.o isn't even
// linked (see the Makefile's NTP_OBJ), so there is no ntp_sync_now()
// to call. Z_NET_NTP_SYNC is simply ignored in that build, and a
// status request still gets a well-formed reply saying so, rather than
// no reply at all: a caller waiting on one should learn that the
// answer is "not built in", not time out wondering.
static void handle_ntp_status(const z_msg_t *msg) {
	net_reply_slot_t *r = net_reply_take();
	net_kv_u32(r, 0, "enabled", 0);
	net_kv_u32(r, 1, "synced", 0);
	net_kv_u32(r, 2, "age", 0);
	z_msg_new_send(msg->from, Z_NET_NTP_STATUS, msg->tag, net_reply_map(r, 3));
}

#endif

static void check_tftp_progress(void) {

	if (!transfer_active) return;

	uint32_t len;
	char err[64];
	tftp_result_t r = tftp_poll(&len, err, sizeof(err));

	if (r == TFTP_RESULT_PENDING) return;

	transfer_active = false;

	if (!pending_is_put) {
		if (r == TFTP_RESULT_OK)
			printf("net: tftp get complete, %ld bytes\n", (long)len);
		else
			printf("net: tftp get failed: %s\n", err);
		return;
	}

	net_reply_slot_t *slot = net_reply_take();

	if (r == TFTP_RESULT_OK) {
		printf("net: tftp put complete, %ld bytes\n", (long)len);
		net_kv_u32(slot, 0, "ok", 1);
	} else {
		uint32_t i = 0;
		printf("net: tftp put failed: %s\n", err);
		while (err[i] && i + 1 < sizeof(slot->text)) {
			slot->text[i] = err[i];
			i++;
		}
		slot->text[i] = 0;
		net_kv_u32(slot, 0, "ok", 0);
		net_kv_lit(slot, 1, "error", slot->text);
	}

	z_msg_new_send(pending_to, Z_NET_TFTP_PUT_REPLY, pending_tag,
		net_reply_map(slot, 2));
	printf("net: tftp put reply sent to pid %ld\n", (long)pending_to);

}

int main(void) {

	// net.cfg first of all: whether netx runs instead of this is in it
	// (full = 0), and its phy= key is part of choosing the driver -- a
	// board with a MAC can be told to use a USB adapter instead, and one
	// without can be told not to wait for one.
	netcfg_t cfg;
	if (netcfg_load(&cfg) != 0) {
		printf("net: net.cfg parse error\n");
		return 1;
	}

#if !defined(NETX) && !defined(Z_SMALL)
	// netx, the full net, on the card (docs/netx.md), runs instead of
	// this unless net.cfg says full = 0. (Not in the small build: a 1MB
	// machine has no room for netx beside the boot set.) It registers as netx0 at once
	// and as net0 when its interfaces are up; until then this waits.
	// If it goes without becoming net0 (no interface, a card too old
	// for this flash), or never appears, this carries on as ever.
	if (cfg.full && z_exec_exists("netx") && z_proc_run("netx")) {
		uint32_t pid;
		bool seen = false;
		for (int t = 0; t < 100; t++) {
			z_proc_wait(Z_TICK_HZ / 10);
			if (z_pid_lookup("net0", &pid)) return 0;
			if (z_pid_lookup("netx0", &pid)) seen = true, t = 0;
			else if (seen) break;
		}
	}
#else
	// netx: only ever one of the two
	{
		uint32_t pid;
		char nx[16];
		if (z_pid_lookup("net0", &pid)) {
			printf("netx: net is running already\n");
			return 1;
		}
		z_pid_register("netx", nx, sizeof(nx));
	}
#endif	// NETX (the small build: neither)

	// Register the name FIRST, before touching hardware.
	//
	// This used to happen ~116 lines further down, after the ENC28J60
	// bring-up and a full DHCP acquisition -- seconds during which
	// z_pid_lookup("net0") missed and every caller silently fell
	// through to the fixed Z_PID_NET constant. On a boot where net
	// does not land on the pid that constant names (start it without
	// wm, say) those callers talk to whatever process IS at that pid.
	//
	// Nothing about being on the network is a precondition for having
	// a name: this process exists and can receive messages from the
	// moment it starts, which is exactly when it should be findable.
	// Registering here means a lookup either succeeds or the process
	// genuinely is not running.
	char net_name[24];
#ifndef NETX
	// (netx registers once an interface is up -- netx.c -- so that a
	// netx with none leaves flash net to carry on)
	if (z_pid_register("net", net_name, sizeof(net_name)))
		printf("net: registered as '%s'\n", net_name);
	else
		printf("net: name registration FAILED -- callers will not find "
			"this process\n");
#endif

	// The Ethernet interrupt, taken as a driver (docs/userspace_drivers.md,
	// "Phase 1"): it wakes this process and, since net is a driver, it
	// runs next. An edge -- one pulse per frame, latched -- so there is
	// nothing for the kernel to quieten. On a kernel without binding the
	// call fails and the kernel's older path (wake whatever registered as
	// "net0") still applies; on the USB-ethernet backend the line never
	// fires and nothing changes.
	if (z_irq_bind(Z_IRQ_ETH, 0, 0) == Z_OK)
		printf("net: ethernet interrupt bound\n");

	// diagnostic: distinguishes "this process's own execution jumped
	// back to main()" (canary stays MAGIC -- .bss was never re-zeroed,
	// since that only happens when fs_load() rewrites this process's
	// entire memory region from the on-disk binary, i.e. a genuine
	// fresh k_proc_create()+fs_load()+k_proc_start()) from "something
	// actually re-created and reloaded this process, just without
	// printing any of the usual `run`/`creating process`/`dock:
	// launching` messages every existing caller of k_proc_create()
	// already has" (canary reads 0 -- fresh .bss). A static local,
	// not a stack variable, specifically so it survives whichever of
	// those two things actually happened to reach this exact line
	// again. Added while investigating a real-hardware symptom: net
	// reappearing under a new pidreg name ("net1") with no visible
	// process-creation message anywhere in the log.
	static uint32_t entry_canary;
	// (the text kept short: flash net has no bytes to spare, and the
	// handover to netx above needed some)
	printf("net: main() entered, canary %08lx (0: a fresh load)\n",
		(unsigned long)entry_canary);
	entry_canary = 0xDEADBEEF;

	// Pick a driver before touching any of its registers -- see
	// net_phy.h's header and docs/csrs.md for the full story.
	//
	// net_phy_select() uses POSITIVE feature detection, so a bitstream
	// that predates rtl/csrs.v (and therefore cannot answer) is treated
	// as "unknown, proceed", not "absent, refuse" -- the same
	// backward-compatible choice the old #ifdef'd
	// z_soc_feature_confirmed_absent() check made here. Only a
	// CSR-capable bitstream reporting neither MAC returns NULL, which
	// is what makes it safe for sw/os/sh.c's `init` to start net on
	// every board rather than reserving its pid and giving up.
	// net.cfg first, because its phy= key is part of choosing the
	// driver: a board with a MAC can be told to use a USB adapter
	// instead, and one without can be told not to wait for one.
	if (cfg.has_file)
		printf("net: loaded net.cfg%s, %d network(s), first '%s'\n",
			cfg.has_wifi ? " (wifi)" : "", cfg.n_wifi, cfg.ssid);

#ifndef NETX
	if (!net_phy_select(cfg.phy)) {
		printf("net: this SOC build has no ethernet hardware "
			"(rtl/boards.vh's SPI_ETH or ETH_RMII, or a USB "
			"ethernet adapter on a build with USB host) -- nothing "
			"to do here, exiting cleanly.\n");
		return 1;
	}

	// The MSS to advertise is the NIC's (net_phy.h rx_mss): 1460 where
	// its buffer holds full frames well, 536 otherwise.
	if (net_phy->rx_mss) tcp_set_rx_mss(net_phy->rx_mss);

	// Static footprint, so a change to the buffers is visible rather
	// than something to infer from a board that stopped booting.
	//
	// `net` is a CORE app that runs on every board this tree
	// supports, and the receive queue and reassembly buffer here were
	// each raised in a hurry at one point. Printing them keeps that
	// honest.
#if NET_SOCK
	printf("net: buffers: %d sockets, rx queue %d, window %d (phy %d), "
		"mss %d, reassembly %s\n", (int)NET_SOCK_SLOTS,
		(int)SOCK_RX_QUEUE_LEN, (int)TCP_RX_WINDOW,
		(int)phy_rx_capacity(), (int)tcp_rx_mss(),
		TCP_REASSEMBLY ? "on" : "off");
#else
	printf("net: buffers: window %d, mss %d, reassembly %s\n",
		(int)TCP_RX_WINDOW, (int)tcp_rx_mss(),
		TCP_REASSEMBLY ? "on" : "off");
#endif

	// The window ceiling comes from the NIC, not from a constant.
	//
	// The driver is chosen at runtime and the three differ by 3x in
	// receive buffering, so a single compile-time number is either
	// unsafe on the smallest or wasteful on the largest. Advertising
	// more than the hardware can hold is what produced 153 dropped
	// segments in a 258KB transfer.
	tcp_set_rx_window_max(phy_rx_capacity());
	relay_init();

	printf("net: initializing %s...\n", NET_PHY_NAME);

	if (!phy_init(our_mac)) {
		printf("net: phy_init (%s) failed -- see that driver's header comment "
			"for what to check first.\n", NET_PHY_NAME);
		return 1;
	}

	// Detection picked the ESP32 link because the bitstream has one,
	// but the module is a PMOD that may not be plugged in -- while a USB
	// ethernet adapter is. With phy=auto, give the ESP32 a few seconds to
	// say HELLO; if it does not, and an adapter is attached, use that.
	// The ESP32's addresses (net.cfg's static lines, dhcp=0) are for the
	// inside of its NAT, not this network, so the adapter gets DHCP,
	// with them as the fallback.
	bool phy_fell_back = false;
	if (cfg.phy == NET_PHY_AUTO && net_phy->poll_wifi && usb_ecm_supported()) {
		uint32_t t0 = z_uptime_ticks();
		for (;;) {
			uint8_t junk[64];		// no frames come before HELLO
			uint32_t gone = z_uptime_ticks() - t0;
			if (esp32link_hello_ok()) break;
			if (gone >= ESP32_PROBE_MIN && usb_ecm_present()) break;
			if (gone >= ESP32_PROBE_MAX) break;
			esp32link_recv(junk, sizeof(junk));
			z_proc_wait(1);
		}
		if (!esp32link_hello_ok() && usb_ecm_present()) {
			printf("net: no HELLO from the ESP32, and a USB ethernet adapter "
				"is attached -- using the adapter (phy=builtin in net.cfg "
				"keeps the ESP32)\n");
			esp32link_hold();
			net_phy_use_usb();
			tcp_set_rx_mss(net_phy->rx_mss);
			tcp_set_rx_window_max(phy_rx_capacity());
			if (!phy_init(our_mac)) {
				printf("net: phy_init (%s) failed\n", NET_PHY_NAME);
				return 1;
			}
			phy_fell_back = true;
		}
	}

	// A wireless backend associates from the main loop below rather
	// than here, so wm keeps being scheduled while it happens (an
	// association takes seconds). Wired backends have no poll_wifi.
	if (net_phy->poll_wifi && cfg.has_wifi)
		printf("net: wifi STA '%s' deferred to main loop\n", cfg.ssid);

	// A NIC with an address of its own: use it, rather than the
	// locally-administered one above. USB ethernet only; see
	// net_phy.h's get_mac.
	if (net_phy->get_mac) net_phy->get_mac(our_mac);

	phy_debug_dump();
	printf("net: mac %02x:%02x:%02x:%02x:%02x:%02x\n",
		our_mac[0], our_mac[1], our_mac[2], our_mac[3], our_mac[4], our_mac[5]);

	eth_init(our_mac);

	// arp/ip/tcp all need to start out at "no address yet" (0) for
	// dhcp_acquire() to run at all -- see ip_handle()'s own comment
	// in ip.c and dhcp.c's header comment for why. Re-initialized
	// just below with whichever address actually wins (DHCP's lease,
	// or the static fallback), before anything past this point could
	// possibly care what our_ip is.
	arp_init(0);
	ip_init(0, 0, 0);
	tcp_init(0);

	uint32_t use_ip, use_netmask, use_gateway, use_dns = 0;

#if NET_DHCP
	int want_dhcp = NET_DHCP;
	if (cfg.dhcp != -1 && !phy_fell_back)
		want_dhcp = cfg.dhcp;
	if (want_dhcp) {
		if (dhcp_acquire(our_mac, &use_ip, &use_netmask, &use_gateway, &use_dns)) {
			printf("net: using dhcp-assigned address\n");
		} else {
			printf("net: dhcp unavailable, falling back to static "
				"config (see this file's header comment)\n");
			use_ip = cfg.ip ? cfg.ip : OUR_IP;
			use_netmask = cfg.mask ? cfg.mask : OUR_NETMASK;
			use_gateway = cfg.gw ? cfg.gw : OUR_GATEWAY;
		}
	} else {
		printf("net: dhcp=0 in net.cfg, using static config\n");
		use_ip = cfg.ip ? cfg.ip : OUR_IP;
		use_netmask = cfg.mask ? cfg.mask : OUR_NETMASK;
		use_gateway = cfg.gw ? cfg.gw : OUR_GATEWAY;
	}
#else
	// DHCP compiled out entirely (`make NET_DHCP=0`) -- not even
	// attempted, straight to the static config. dhcp.o itself isn't
	// even linked in this case (see the Makefile's DHCP_OBJ), so
	// there's no dhcp_acquire() to call here at all.
	printf("net: dhcp disabled at build time (NET_DHCP=0), using "
		"static config\n");
	use_ip = cfg.ip ? cfg.ip : OUR_IP;
	use_netmask = cfg.mask ? cfg.mask : OUR_NETMASK;
	use_gateway = cfg.gw ? cfg.gw : OUR_GATEWAY;
#endif

	// NET_STATIC_DNS is a standing override, not a DHCP-failure
	// fallback -- see this file's own comment on OUR_DNS above. If
	// it's unset (0), whatever DHCP provided (possibly also 0, i.e.
	// none) is used as-is.
	if (cfg.dns) use_dns = cfg.dns;
	else if (OUR_DNS) use_dns = OUR_DNS;
	dns_set_nameserver(use_dns);

	arp_init(use_ip);
	ip_init(use_ip, use_netmask, use_gateway);
	tcp_init(use_ip);
#else
	// netx: every interface (netx.c, docs/netx.md)
	uint32_t use_ip, use_netmask, use_gateway, use_dns = 0;
	relay_init();
	if (netx_bringup(&cfg, our_mac, &use_dns) != 0) {
		printf("netx: no interface started -- flash net carries on\n");
		return 1;
	}
	if (z_pid_register("net", net_name, sizeof(net_name)))
		printf("netx: registered as '%s'\n", net_name);
	if (cfg.dns) use_dns = cfg.dns;
	else if (OUR_DNS && !use_dns) use_dns = OUR_DNS;
	dns_set_nameserver(use_dns);
	use_ip = netif[0].ip;
	use_netmask = netif[0].mask;
	use_gateway = netif[0].gw;
	tcp_init(use_ip);
	netx_services(&cfg);
#endif

	// Arms the SNTP client (sw/apps/net/ntp.c). Deliberately AFTER
	// dns_set_nameserver() and the arp/ip/tcp re-init above: with the
	// default (hostname) server it needs a working nameserver, and
	// with any server it needs an address and a route. Nothing waits
	// on it -- the first request goes out a few seconds from now, off
	// ntp_poll(), and a machine that never manages a sync is a machine
	// that just doesn't know the time, not a broken one.
#if NET_NFS
	// net.cfg's nfs=: mounted at /nfs in the background (nfs.c); fs
	// hears when it is up.
	nfs_mount_at_boot(cfg.nfs);
#endif

#if NTP_ENABLE
	ntp_enabled = ntp_init(OUR_NTP);
#else
	printf("net: ntp disabled at build time (NTP_ENABLE=0)\n");
#endif

	// registers as "net0" (see sw/os/pidreg.h) -- callers can now

	printf("net: ip ");
	print_ip(use_ip);
	printf("/");
	print_ip(use_netmask);
	printf(", listening (arp + icmp echo + tftp + telnet%s + dns%s)\n",
#if SSH_ENABLE
		" + ssh",
#else
		"",
#endif
		ntp_enabled ? " + ntp" : "");

#if SSH_ENABLE
	// Seeded HERE, at boot, not lazily on the first request. The first
	// z_rng_secure() call runs a full reseed, and doing that inside
	// handle_ssh_prepare() would put it on repl's RPC deadline -- a
	// slow seed would then be indistinguishable from net never having
	// received the message at all.
	//
	// The line it prints is also the single most useful thing on this
	// console when `ssh` misbehaves: it says both that this net
	// UNDERSTANDS ssh and whether it has entropy to run it.
	printf("net: ssh support built in, entropy %s\n",
		z_rng_secure() ? "ok" : "UNAVAILABLE (ssh will refuse)");
#else
	printf("net: built without ssh support (SSH_ENABLE=0)\n");
#endif

	while (1) {

		NP_LOOP();
#ifdef NETX
		netif_set(0);		// the main loop's net_phy is the first interface's
#endif

		if (net_phy->poll_wifi && cfg.has_wifi)
			NP_PHASE(NP_WIFI, net_phy->poll_wifi(&cfg));

		NP_PHASE(NP_ETH, eth_poll());

		// flushes ip_send()'s pending packet (see ip.c's own comment)
		// the moment eth_poll() just above has processed an ARP reply
		// resolving whatever it was waiting on -- placed right after
		// eth_poll() specifically to minimize that latency, rather
		// than waiting for some later point in this same loop.
		NP_PHASE(NP_IP, ip_poll());

		NP_T0(_np_msg);
		z_msg_t msg;
		while (z_msg_read(&msg) == Z_OK) {
			// A listener's messages first: its DATA would otherwise be
			// claimed by a handler below that matches by tag alone.
			if (relay_msg(&msg)) continue;
			if (msg.subject == Z_NET_LISTEN) relay_listen(&msg);
			else if (msg.subject == Z_NET_UNLISTEN) relay_unlisten(&msg);
			else if (msg.subject == Z_STREAM_OPEN) handle_stream_open(&msg);
			else if (msg.subject == Z_NET_TFTP_PUT) handle_tftp_put_request(&msg);
			else if (msg.subject == Z_NET_DNS_RESOLVE) handle_dns_resolve(&msg);
			else if (msg.subject == Z_NET_BROWSE)
				mdns_browse_start(msg.obj.type == Z_STR ? msg.obj.val.str : NULL, msg.from, msg.tag);
#if NET_NFS
			else if (msg.subject == Z_NET_NFS_REQ) nfs_handle_msg(&msg);
#endif
			// A DNS reply arriving HERE, at net, is net's own DNS
			// request coming back to itself -- ntp.c asks dns.c
			// directly and names this process as the requester, since
			// the usual blocking wrapper (zdns.h's z_dns_resolve())
			// would deadlock when the caller is the process that has
			// to answer. See ntp.c's header comment. If the tag says
			// it isn't ntp's, fall through: something else in a later
			// version may be doing the same trick.
#if NTP_ENABLE
			else if (msg.subject == Z_NET_DNS_RESOLVE_REPLY &&
				ntp_handle_dns_reply(&msg)) { /* consumed */ }
			else if (msg.subject == Z_NET_NTP_SYNC) handle_ntp_sync(&msg);
#endif
			else if (msg.subject == Z_NET_NTP_STATUS) handle_ntp_status(&msg);
			// sh.c's `ic` command asks for the PHY's counters on the
			// serial console; no reply, the dump is the answer.
			else if (msg.subject == Z_NET_DEBUG_DUMP) phy_debug_dump();
#if SSH_ENABLE
			else if (msg.subject == Z_NET_SSH_PREPARE) handle_ssh_prepare(&msg);
#endif
			else if (msg.subject == Z_PORT_CONNECT) handle_telnet_port_connect(&msg);
			else if (msg.subject == Z_PORT_DATA) {
#if NET_SOCK
				if (!handle_sock_port_data(&msg))
#endif
#if SSH_ENABLE
				if (!handle_ssh_port_data(&msg))
#endif
				handle_telnet_port_data(&msg);
			}
			else if (msg.subject == Z_PORT_DATA_ACK) {
				z_port_handle_ack(&telnet_port, &msg);
#if SSH_ENABLE
				z_port_handle_ack(&ssh_port, &msg);
#endif
#if NET_SOCK
				// An ack frees a pending slot, which is exactly when
				// more of that socket's queue can move.
				for (int k = 0; k < NET_SOCK_SLOTS; k++) {
					// A closed port ignores acks. ACKWAIT is exactly
					// the wait for the ones still out.
					if (socks[k].state == SO_ACKWAIT)
						z_port_handle_ack_closed(&socks[k].port, &msg);
					else
						z_port_handle_ack(&socks[k].port, &msg);
					if (socks[k].rx_len) sock_rx_flush(k);
					if (socks[k].state == SO_ACKWAIT &&
						socks[k].port.pending_count == 0)
						sock_release(k);
				}
#endif
			}
			else if (msg.subject == Z_PORT_CLOSE) {
#if NET_SOCK
				if (!handle_sock_port_close(&msg))
#endif
#if SSH_ENABLE
				if (!handle_ssh_port_close(&msg))
#endif
				handle_telnet_port_close(&msg);
			}
			// The USB driver saying frames are waiting in its ring
			// (sw/common/zusbnet.h): the wake was the point, and
			// eth_poll() has already taken them.
			else if (msg.subject == Z_USB_EVENT) { }
#ifdef NETX
			// bt, for the ESP32's Bluetooth controller (netbt.h)
			else if (netbt_is_msg(msg.subject)) netbt_msg(&msg);
			// share0 serving the card over the XA-XD link (ML2): netx
			// leaves the link to it until it is done (zusbd.h)
			else if (msg.subject == Z_USBD_LINK_PAUSE ||
					msg.subject == Z_USBD_LINK_RESUME) {
				uint32_t sp;
				bool ok = z_pid_lookup(Z_USBD_SHARE_NAME, &sp) && sp == msg.from;
				if (msg.subject == Z_USBD_LINK_RESUME) {
					if (ok) xlink_eth_pause(false);
				} else {
					z_obj_t o;
					memset(&o, 0, sizeof(o));
					o.type = Z_UINT32;
					o.val.uint32 = ok ? 1 : 0;
					if (ok) {
						xlink_eth_pause(true);
						printf("netx: the link is share's (the PC's network on the carrier's USB pauses)\n");
					}
					(void)z_msg_new_send(msg.from, Z_USBD_LINK_PAUSED, 0, o);
				}
			}
#endif
			else if (!tftp_handle_stream_msg_checked(&msg)) {
				// Everything above is an explicit subject and tftp
				// claims the stream ones; anything left is a message
				// this build does not understand. Silently dropping it
				// is what made a stale net indistinguishable from a
				// broken one -- the sender just waits forever.
				printf("net: unhandled subject %ld from pid %ld\n",
					(long)msg.subject, (long)msg.from);
			}
		}

		NP_ACC(NP_MSG, _np_msg);
#ifdef NETX
		netbt_poll();
#endif

		NP_PHASE(NP_TFTP, check_tftp_progress());
		NP_PHASE(NP_TCP, tcp_poll());
		relay_poll();
		NP_PHASE(NP_TELNET, telnet_poll());
#if NET_SOCK
		NP_T0(_np_sock);
		sock_check_clients();
		sock_poll();
		sock_pump_held(sock_ack, sock_alive, sock_client_gone);
		for (int k = 0; k < NET_SOCK_SLOTS; k++) {
			// Drain anything the peer was too busy to take earlier.
			if (socks[k].rx_len) sock_rx_flush(k);
			// And announce a window that has reopened, from out here
			// rather than from inside tcp.c's receive path.
			if (socks[k].win_reopened) {
				socks[k].win_reopened = false;
				tcp_ack_now(sock_tcp(k));
			}
		}
		NP_ACC(NP_SOCK, _np_sock);
#endif
#if SSH_ENABLE
		NP_PHASE(NP_SSH, ssh_poll());
#endif
		NP_PHASE(NP_DNS, dns_poll());
		mdns_poll();
#if NET_NFS
		nfs_poll();
#endif
#if NTP_ENABLE
		// Cheap: one comparison in the state this is in almost all of
		// the time. See ntp.c's own ntp_poll().
		NP_PHASE(NP_NTP, ntp_poll());
#endif

		/* Desktop streaming: only meaningful on the backend whose
		 * gateway can serve it to a browser; free when nothing
		 * changed on screen. */
		if (net_phy->poll_wifi)
			NP_PHASE(NP_SCREEN, screen_poll(use_gateway));

		np_report();


		// Yield the rest of the timeslice.
		//
		// MEASURED, not assumed: removing this made tftp 7% SLOWER
		// (2.693s -> 2.896s for the same 88872-byte transfer with the
		// same processes running). The reasoning that said it should
		// help was backwards.
		//
		// TFTP is stop-and-wait, so once a block has been handed to the
		// shell this process has nothing to do until the shell replies.
		// Spinning here does not find the reply any sooner -- the reply
		// cannot exist until the shell RUNS -- it just makes the shell
		// wait out this process's full 1.37ms timeslice first. Yielding
		// gets the shell scheduled sooner and shortens the round trip.
		//
		// Note this is the opposite of what the CPU-bound `bench`
		// numbers suggested about blocking, and both are correct:
		// yielding costs throughput and buys latency. This loop is
		// bound by latency.
		//
		// Blocks until a frame arrives or the timeout expires.
		//
		// Z_IRQ_ETH wakes this process when a frame actually arrives
		// (rtl/ethmac_rmii.v's eth_int_o, and the ENC28J60's INT pin
		// via rtl/sysctl.v), so the timeout is not how packets are
		// noticed. It is a backstop for the periodic work this loop
		// still does -- ARP ageing, socket timers, TX retries -- and
		// insurance against a MAC that somehow leaves its RX buffer
		// occupied without the interrupt following.
		//
		// Ten wakes a second for housekeeping instead of 732 for
		// nothing. The scheduler shares the CPU between RUNNABLE
		// processes, so a process that wakes constantly takes a full
		// share out of whatever is in the foreground.
		//
		// TRIED AND REVERTED: going back to z_proc_wait(1), on the
		// theory that a lost wake was costing 100ms of latency, made
		// no difference to interactive traffic. So net's wait is not
		// what makes telnet feel slow, and the cheaper idle is the
		// better default.
		//
		// The ESP32 link used to be the exception, waking on every
		// kernel tick because "input, screen acks, incoming frames all
		// only arrive in answer to a poll this loop sends". That is no
		// longer true of the part that mattered: browser keyboard and
		// mouse events are pushed unsolicited into the BRAM receive
		// FIFO (esp32/zeitlos-nic screend.c), and an arrival there
		// raises Z_IRQ_ETH exactly as a wired MAC does. Waking 732
		// times a second bought nothing and cost a full scheduler share
		// -- with round-robin, a permanently runnable process takes
		// that share out of whatever is painting, which is where the
		// 80-120us per character cell of a terminal redraw went.
		//
		// So the wait is now the nearest deadline anybody has: how long
		// the driver may go without polling (esp32link.c's poll_gap()
		// -- every tick while a conversation is live, 100 ms when the
		// link is quiet) and when the next screen scan is due
		// (screen.c, only while a browser is watching). Whichever comes
		// first, capped by the same 100 ms backstop as the wired path.
		// The interrupt still cuts any of it short.
		// A USB adapter's frames come with a wake (Z_USB_EVENT,
		// sw/common/zusbnet.h), but the message loop above may have
		// read that wake AFTER eth_poll() looked at the ring -- the
		// frame is there and nothing is left to wake us for it. So
		// look again before sleeping. Stop-and-wait TFTP lost a block's
		// worth of sleep to this often enough to halve its speed.
		if (usb_ecm_rx_pending()) continue;

		// TCP segments waiting for room in the NIC (tcp_link_room()):
		// it frees without waking us, so look again next tick.
		if (tcp_tx_waiting()) {
			z_proc_wait(1);
			continue;
		}

#ifdef NETX
		if (netbt_idle_ticks() == 1) {
			z_proc_wait(1);
			continue;
		}
		if (netx_idle_ticks()) {
			uint32_t w = netx_idle_ticks() - 1;
#else
		if (net_phy->idle_ticks) {
			uint32_t w = net_phy->idle_ticks();
#endif
			uint32_t scan = screen_idle_ticks();
			if (scan && (!w || scan < w))
				w = scan;
			if (!w)
				w = 1;
			if (w > Z_TICK_HZ / 10)
				w = Z_TICK_HZ / 10;
			NP_SLEPT();
			z_proc_wait(w);
		} else {
			z_proc_wait(Z_TICK_HZ / 10);
		}

	}

}
