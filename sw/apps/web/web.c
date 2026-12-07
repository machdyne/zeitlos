/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * web -- an experimental text-mode web browser, and the system's
 * fetch service. See docs/web_app.md and docs/http.md.
 *
 * -- what is in this file, and what deliberately is not --
 *
 * This file is the parts that need the machine: a window, a message
 * loop, a socket, a file on the card. Everything with interesting
 * logic in it lives next door and is tested on the build machine:
 *
 *   url.c      RFC 3986 parsing and resolution      tests/test_url.c
 *   http.c     request building, response parsing   tests/test_http.c
 *   uni.c      UTF-8 folded to ASCII                tests/test_html.c
 *   html.c     bytes to blocks                      tests/test_html.c
 *   layout.c   blocks to pixels                     tests/test_layout.c
 *   page.c     the index and scroll arithmetic      tests/test_page.c
 *   find.c     find in page                         tests/test_find.c
 *   bookmark.c the bookmarks file and page          tests/test_bookmark.c
 *
 * That split is the whole strategy. A browser has more places to be
 * subtly wrong than anything else in this tree, and almost none of
 * them need hardware to be wrong on.
 *
 * -- how a page is fetched --
 *
 *   resolve the host        z_dns_ask(), answered in the main loop
 *   open a raw socket       Z_PORT_CONNECT {ip, port} to net
 *   send the request        http_build_request()
 *   feed the response       http_feed()
 *   spool the body          fs_write_chunk() to /tmp/web.spool
 *   index it                page_index_more(), a few blocks at a time
 *
 * The body is spooled to the card, and its first 64KB kept in memory
 * as well: the page is indexed and drawn from that copy while the
 * transfer runs, and from the spool once it is complete (prog_*,
 * below). That shows a page as it arrives without needing a read
 * handle and a write handle open on the same file at once, which is a
 * question about the filesystem this app should not be the first
 * thing to ask. page.c is written for the streaming case;
 * tests/test_page.c covers the switch from the copy to the spool.
 *
 * -- https --
 *
 * Fully verified: the chain is checked against a root store on the
 * card, the hostname must match, the dates must hold, and the server
 * must prove it holds the leaf's private key. Any of those failing
 * refuses the connection and says which one. See docs/tls.md.
 *
 * The WEB_TLS_INSECURE flag that existed while the verification
 * machinery was being written is GONE. There is no build of this app
 * that speaks TLS without checking certificates.
 *
 * Two things must be present, and their absence is a refusal rather
 * than a downgrade:
 *
 *   /data/web/roots.der   concatenated DER certificates, the trust store
 *   a set clock      z_rtc_valid(), which `net` gets from NTP
 *
 * Without a clock an expired certificate cannot be told from a
 * current one, and an expired certificate is the normal state of one
 * whose key has since been compromised.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "../../common/zpaths.h"
#include "../../common/zeitlos.h"
#include "../../common/zsoc.h"		// Z_TICK_HZ (with TLS, zrtc.h brought it)
#include "../../common/zwin.h"
#include "../../common/zwidget.h"
#include "../../common/zwm.h"
#include "../../common/zkbd.h"
#include "../../common/zgfx.h"
#include "../../common/zfont.h"
#include "../../common/zport.h"
#include "../../common/zstream.h"
#include "../../common/znet.h"
#include "../../common/zweb.h"
#include "../../common/zdns.h"
#include "../../common/zfsapp.h"
#include "../../common/zdialog.h"
#include "../../common/zco.h"
#include "../../common/zslice.h"

#include "url.h"
#include "../../common/zedit.h"
#include "../../common/zinflate.h"
#include "../../common/zimg.h"
#include "imgdec.h"
#if WEB_SVG
#include "../../common/zsvg.h"
#endif
#include "toolbar.h"
#include "http.h"
#include "smallweb.h"
#include "bodyview.h"		// the body, and scrolling it by blit		// gopher://, gemini:// -- docs/gopher_gemini.md
#if WEB_TLS
#include "tls.h"
#include "../../common/zrng.h"
#include "x509.h"
#include "../../common/zrtc.h"
#endif
#include "html.h"
#include "layout.h"
#include "page.h"
#include "find.h"
#include "bookmark.h"

// The default window, on a 640x480 screen.
//
// Deliberately not full screen: this is a multitasking system with a
// dock, and a browser that opens covering everything behaves like it
// is the only thing running. At 5x8 the content area is still around
// 100 columns, which is wider than the 80 that most prose was written
// for -- the constraint on readability here is the font, not the
// width.
#define WIN_W  540
#define WIN_H  400

// Height of the location strip at the top of the content area: one
// line of body text plus a pixel above and below plus the rule.
#define BAR_H  TB_H

// web's own folder (/data/web: roots.der, pins.txt) and the single
// spool file.
//
// One file, not one per URL. A URL cache needs eviction, a name
// mapping and a size budget; a single spool gives back/forward
// nothing and gives everything else -- re-wrapping on resize, serving
// the fetch service from the same bytes the renderer uses -- for a
// fixed 0 bytes of bookkeeping. A real cache is a Phase 4 item.
#define CACHE_DIR   Z_DIR_WEB_DATA
// The spool is scratch for one page, so it lives in /tmp.
//
// Measured on hardware: indexing a 258KB page meant re-reading it off
// the card at about 19 KB/s -- 13 seconds, against 1.4 for writing
// it. The spool has no business being on durable storage.
//
// /tmp is the ramdisk when there is one, and a card directory when
// there is not (a 1MB board: docs/ramdisk.md) -- the choice this file
// used to make for itself by trying /ram first. `web` still works from
// the card, slowly, which the timing lines will say plainly.
static const char *spool_path = Z_PATH_WEB_SPOOL;

// Redirect budget. Eight is what every mainstream browser uses; a
// site that needs more is looping.
#define MAX_REDIRECTS 8

// Blocks indexed per idle pass.
//
// Small on purpose. Indexing a 350KB page takes hundreds of
// milliseconds, and doing it in one go means the window does not
// repaint and wm starts reporting a missed redraw ack -- the same
// failure term's connect path hit (zport.h).
#define INDEX_BUDGET  24

// Eight, not thirty-two.
//
// Each entry is a URL_MAX buffer, so thirty-two was 32KB of .bss for
// a depth nobody reaches with two buttons and no menu. Eight covers
// the way this is actually used -- follow a few links, go back --
// and the oldest is dropped rather than refusing to record a new
// one.
#define HIST_MAX 8

static z_win_t win;
static z_scrollbar_t sbar;

static char self_name[24];
static uint32_t net_pid;

// -- the document --------------------------------------------------

static page_t pg;
static layout_cfg_t cfg;
static page_pos_t top;

static url_t cur_url;			// what is on screen (or being fetched)
static char home_url[URL_MAX];	// F12: what web was started with, if anything
static char cur_url_text[URL_MAX];

static int spool_rd = -1;		// read handle, open while a page is live
static int spool_wr = -1;

// -- a page shown while it arrives (docs/web_app.md, "While a page loads") --
//
// The body still goes to the spool as before, and the first PROG_HEAD
// bytes of it are kept in memory too: page.c reads those (spool_read())
// while the transfer runs, so the page is indexed and drawn as it
// comes, without a read handle on a file still being written. When the
// body is complete the spool is opened for reading and page.c goes on
// from where it got to, through the file -- the same bytes. A page
// bigger than the head shows its first part at once and the rest when
// it has all arrived. Stop keeps what came.
#define PROG_HEAD  (64u * 1024u)
static char *prog_head;			// in the arena (arena_setup()); NULL: none
static uint32_t prog_len;		// bytes of the body in it
static bool prog_on;			// this fetch is being shown as it arrives
static uint32_t prog_drawn;		// ticks, the body last drawn
static uint32_t prog_tried;		// prog_len when indexing last found nothing more

// -- the arena (docs/kernel.md, "Arenas") --
//
// Three things too big for the 64KB of stack and heap web starts with:
// the head of a page shown as it arrives, the bytes of a TLS handshake
// waiting to be processed, and the stack the handshake is processed
// on. Taken once, at start, and never resized, so the base never moves
// -- which a coroutine's stack must not. A board that has no arena to
// give (1MB) shows a page when it is complete and runs a handshake in
// one go, as web always did.
//
// It was malloc(64KB) for the head, out of a stack and heap of 64KB:
// it never succeeded on the board, and pages appeared only when complete.
#define HSQ_MAX		(32u * 1024u)
#define HS_STACK	(32u * 1024u)
#define AR_HSQ		PROG_HEAD
#define AR_STACK	(PROG_HEAD + HSQ_MAX)
#define AR_SIZE		(AR_STACK + HS_STACK)
static uint8_t *arena;

static void arena_setup(void) {
	void *base = NULL;
	uint32_t got = 0;
	if (z_arena_set(AR_SIZE, &base, &got) == Z_ARENA_OK && base && got >= AR_SIZE) {
		arena = base;
		prog_head = (char *)arena;
		printf("web: %lu KB of arena: pages shown as they arrive, handshakes in slices\n",
			(unsigned long)(AR_SIZE / 1024u));
	} else {
		if (base) z_arena_set(0, NULL, NULL);
		printf("web: no arena: pages shown when complete, handshakes in one go\n");
	}
}

// This fetch is an image for an in-place placeholder, not a page.
//
// Declared here rather than beside the image state below because the
// spool functions above the image code need it: an image fetch writes
// to its own handle and must not touch the page's.
static bool fetching_image;

// The image spool's write handle, separate from the page's.
static int img_wr = -1;
static uint32_t spool_len;

// Bytes of the current image or save fetch. Kept apart from spool_len,
// which is the PAGE's length and must not grow while a picture or a
// saved link arrives beside it -- the copy that saves a page, and the
// fetch service's stream, both read the spool up to spool_len.
static uint32_t side_len;

// -- saving to disk (docs/web_app.md, "Saving") --
//
// A save is written to "<name>.part" and renamed over the real name
// only once every byte is there, so a stopped or failed save leaves no
// half-written file -- the .part is removed instead.
//
// Two ways in. A page from http, https or a file is already in the
// spool exactly as it arrived (after Content-Encoding is undone), so
// it is COPIED from there, a chunk per pass of the main loop -- no
// network. Gopher and Gemini pages are spooled as the HTML they were
// converted to, which is not their source, so they -- and a link saved
// with Shift+Enter -- are FETCHED again straight into the file. That
// fetch is the image fetch with a different destination: fetching_image
// is set, img_wr is the .part, and the page is left alone.
static bool dl_on;				// a save is running
static bool dl_net;				// ...as a fetch (else a copy of the spool)
static int dl_wr = -1;			// the copy's write handle
static uint32_t dl_off;			// bytes copied
static char dl_path[256];
static char dl_tmp[256 + 8];

// A short message shown in the URL field in place of the address --
// "bookmarked", "saved 12 KB to ...", "not found" -- until the next
// key or page.
static char bar_note[192];

// -- find in page (docs/web_app.md, "Find in page") --
static find_t fnd;
static bool find_running;
static uint16_t find_top_sub;	// skip the part of the top block above the view

// The match, as drawn: its block and display line, the x offset from
// the text origin (cfg.x), and its size in pixels. Cleared by
// anything that moves the page.
static bool hl_on;
static uint32_t hl_block;
static uint16_t hl_sub;
static int hl_dx, hl_w, hl_h;

// Milliseconds since boot, for verify.c's timing report.
static uint32_t web_ms(void) {
	return (uint32_t)((uint64_t)z_uptime_ticks() * 1000u / 732u);
}

// -- phase timing --
//
// Every stage of a page load, printed when the page is ready.
//
// The point is to make optimisation arguable rather than intuitive.
// The handshake turned out to be 63 seconds and the root store 1.7,
// and both were guesses until they were measured. The body and index
// figures are the ones with nothing behind them yet.
static struct {
	uint32_t	t_fetch;		// start of this navigation
	uint32_t	t_dns;			// resolving the name
	uint32_t	t_connect;		// opening the socket
	uint32_t	t_ready;		// the TLS handshake
	uint32_t	t_body;			// receiving the body
	uint32_t	spool_ms;		// inside card writes
	uint32_t	crypto_ms;		// inside tls_feed (decrypt and parse)
	uint32_t	index_ms;		// inside page_index_more
	uint32_t	read_ms;		// of that, inside the spool read
	uint32_t	body_bytes;
} tm;

// fs_read_chunk() is sequential from wherever the handle sits, and
// fs_seek() is a syscall. page.c reads forward within a replay, so
// tracking the handle's position and seeking only when it actually
// differs turns most reads into a single syscall instead of two.
// Same optimisation sw/apps/read's rd_seek() makes, for the same
// reason: card I/O is where a reader on this machine spends its time.
static uint32_t spool_pos;

// Writes are batched through this rather than going to the card one
// HTTP chunk at a time.
//
// on_body() is called with whatever a record decrypted to -- often a
// kilobyte -- and an SD write has a fixed cost per call
// that dwarfs the bytes. net's queue filling at 34KB while the app
// had relayed only 25KB is that cost: the card, not the network, was
// setting the pace.
// 16KB, matching a maximum TLS record.
//
// An SD write costs far more per CALL than per byte, so the
// batch size is close to a direct multiplier on how fast the body can
// be drained -- and the body is drained on the same thread that has
// to keep acking net.
#define SPOOL_BUF 16384
static uint8_t spool_wbuf[SPOOL_BUF];
static uint32_t spool_wlen;

static bool spool_flush(void) {

	uint32_t t0;
	int rv;

	if (spool_wlen == 0) return true;
	if ((fetching_image ? img_wr : spool_wr) < 0) return false;

	t0 = web_ms();
	rv = fs_write_chunk(fetching_image ? img_wr : spool_wr,
		(const char *)spool_wbuf, (int)spool_wlen);
	tm.spool_ms += web_ms() - t0;

	if (rv < 0) return false;

	spool_wlen = 0;
	return true;

}

static uint32_t spool_read(void *user, uint32_t off, char *buf, uint32_t len) {

	int n;

	(void)user;

	// while it arrives: what is in memory
	if (prog_on) {
		if (off >= prog_len) return 0;
		if (off + len > prog_len) len = prog_len - off;
		memcpy(buf, prog_head + off, len);
		return len;
	}

	if (spool_rd < 0) return 0;
	if (off >= spool_len) return 0;
	if (off + len > spool_len) len = spool_len - off;

	{
		uint32_t t0 = web_ms();

		if (off != spool_pos) {
			if (fs_seek(spool_rd, off) < 0) return 0;
			spool_pos = off;
		}

		n = fs_read_chunk(spool_rd, buf, (int)len);
		tm.read_ms += web_ms() - t0;
	}
	if (n <= 0) return 0;

	spool_pos += (uint32_t)n;
	return (uint32_t)n;

}

// -- history -------------------------------------------------------
//
// URLs as text, not url_t. A url_t is about 1.4KB and 32 of them is
// 45KB of .bss for something that is re-parsed in microseconds.
// -- the toolbar --
//
// An editable URL field with Back and Forward beside it, rather than
// a label and a keypress that opens a dialog.
//
// The field is sw/common/zedit.c, the same widget the file dialog
// uses. It was private to zdialog.c until this became its second
// caller, which is exactly the condition that file's own comment set
// for moving it.
static char url_buf[URL_MAX];
static z_edit_t url_edit;

// Typing goes to the field; otherwise keys scroll the page. Clicking
// the field takes focus, clicking the page gives it back.
static bool url_focus;

// The URL bar shows progress while a page loads, and the text being
// typed the rest of the time. Without this, a status message would
// overwrite something half-typed.
static bool url_editing;

// Forgets any loaded image. Called whenever the page changes, since
// a block number means nothing once a different document is loaded.
// -- in-place images --
//
// ONE decoded image is held at a time, at the size of its placeholder
// box. Clicking a different image replaces it.
//
// One, because a decoded bitmap is the size of the box it fills and
// there is no dynamic memory: a page of twenty thumbnails would need
// a budget nobody can state in advance. One is the size that is
// always affordable and is what a reader actually looks at.
//
// The bitmap is sized for the largest box layout.c will produce -- a
// full content width by the 24-line height cap -- so any box fits
// whatever the window is.
#define IMG_MAX_W    640
#define IMG_MAX_H    (24 * 12)
#define IMG_WPL      ((IMG_MAX_W + 31) / 32)

static uint32_t img_bits[IMG_WPL * IMG_MAX_H];

static uint32_t img_block;			// which block it belongs to
static char     img_src[URL_MAX];	// its src, as the markup gave it
static int      img_w, img_h;		// as drawn
static bool     img_have;
static bool     img_loading;
static char     img_status[64];

// The image spool. A SEPARATE file from the page's, because the page
// is still being read from its own -- page.c fetches blocks on demand
// rather than holding the document in memory, so reusing the spool
// would destroy the page the image belongs to.
static char img_spool_path[URL_MAX];
static int  img_fd = -1;			// read, while it is sniffed (and an SVG read)

// The picture being decoded into img_bits, a slice per pass of the main
// loop (imgdec.h): the page stays live meanwhile, and Esc or Stop ends
// it. img_box_w/h is the box it was given.
static imgdec_t idec;
static int img_box_w, img_box_h;
static int img_shown_pct;			// in the bar, in tens
static void img_progress(void);
static void img_decode_stop(void);

// The box this block's placeholder occupies, in pixels.
//
// Asked of layout.c rather than recomputed here: the decode has to
// produce exactly what will be drawn, and two pieces of code deriving
// the same size independently is how a picture ends up one pixel
// wider than the frame around it.
static void img_box_size(uint32_t block, int *w, int *h) {

	// The block is no longer consulted: the decode size does not
	// depend on what the markup declared. Kept as a parameter so the
	// call site reads as "the box for this block".
	(void)block;

	// The size to DECODE INTO, which is NOT the placeholder's size.
	//
	// The decoder is given the whole area the image could occupy,
	// never the declared one, and the drawn box then follows whatever
	// came back (see cfg.img_src in layout.h).
	//
	// Honouring the declared size looked more respectful of the page
	// and was wrong, because zimg scales by POWERS OF TWO only. Real
	// markup does not match its files: en.wikipedia.org serves a
	// 120x179 thumbnail in a tag that says width="115" height="171".
	// Five pixels too wide to fit, no 115/120 scale available, so the
	// decoder dropped to 1/2 and produced 60x89 -- a quarter of the
	// area, for a five-pixel discrepancy nobody could see.
	//
	// The declared size still sizes the PLACEHOLDER, which is what it
	// is good for: it says how much room to leave before anything has
	// been loaded.
	*w = cfg.width > 0 ? cfg.width : 160;
	if (*w > IMG_MAX_W) *w = IMG_MAX_W;
	*h = IMG_MAX_H;

}

// Decodes what was spooled into img_bits, scaled to the box.
//
// zimg downscales by powers of two only, so an image is drawn at the
// largest 1/2^n that fits the placeholder rather than at exactly the
// declared size. A box that says 320x120 may therefore hold a 300x113
// picture -- which is honest about what was decoded, and better than
// resampling a dithered bitmap.
#if WEB_SVG

// Renders a spooled SVG into img_bits.
//
// Fitted to the placeholder box, which for a vector drawing is not a
// compromise: there is no native pixel size to lose. A logo declared
// 24x24 in the markup is drawn at 24x24 and looks right, where the
// same logo as a PNG would have been a blurry thumbnail.
// The drawing is one call into zsvg -- hundreds of ms for a busy one --
// so it runs a slice at a time (z_slice_run(), zslice.h): between
// slices wm is answered, Escape stops it, and anything else waits for
// the main loop, in order (next_msg()).
static void dispatch(z_msg_t *msg);

#define HELD_MAX 32
static z_msg_t held[HELD_MAX];
static int held_at, held_n;

static bool next_msg(z_msg_t *m) {
	if (held_n) { *m = held[held_at]; held_at = (held_at + 1) % HELD_MAX; held_n--; return true; }
	if (z_msg_read(m) != Z_OK) return false;
#if WEB_TLS
	// Entropy for TLS's keys: WHEN a key goes down or a packet arrives
	// is the person's or the network's, not this board's to predict.
	// Each process has its own generator (zrng.c), so it is this one's
	// own events that must stir it. Never counts toward z_rng_secure().
	z_rng_stir_event();
#endif
	return true;
}

static uint8_t svg_stack[16 * 1024];
typedef struct { z_svg_t *sv; int rv; } svg_job_t;

static void svg_fn(void *arg) {
	svg_job_t *j = arg;
	j->rv = z_svg_render_bitmap(j->sv, img_bits, IMG_WPL);
}

static bool svg_pump(void *ctx) {
	(void)ctx;
	z_msg_t m;
	bool go = true;
	while (z_msg_read(&m) == Z_OK) {
		switch (m.subject) {
		case Z_WM_SET_CLIP: case Z_WM_REDRAW: case Z_WM_WINDOW_MOVED: case Z_WM_WINDOW_RESIZED:
			dispatch(&m);
			break;
		case Z_WM_KEY:
			if (m.obj.type == Z_UINT32 && Z_WM_UNPACK_KEY_PRESSED(m.obj.val.uint32) &&
			    Z_WM_UNPACK_KEY_KEYSYM(m.obj.val.uint32) == 0x1b) { go = false; break; }
			/* fall through */
		default:
			if (held_n < HELD_MAX) held[(held_at + held_n++) % HELD_MAX] = m;
			else if (m.subject == Z_PORT_DATA) z_port_send_ack(&m);	// not left unanswered
			break;
		}
	}
	return go;
}

static bool img_render_svg(int box_w, int box_h) {

	static char text[WEB_SVG_MAX];
	static z_svg_edge_t edges[WEB_SVG_EDGES];

	z_svg_t sv;
	int n, rv;

	if (fs_seek(img_fd, 0) < 0) return false;

	n = fs_read_chunk(img_fd, text, WEB_SVG_MAX);
	if (n <= 0) {
		snprintf(img_status, sizeof(img_status), "empty file");
		return false;
	}

	if (n >= WEB_SVG_MAX) {
		snprintf(img_status, sizeof(img_status), "SVG too large");
		return false;
	}

	if (box_w > IMG_MAX_W) box_w = IMG_MAX_W;
	if (box_h > IMG_MAX_H) box_h = IMG_MAX_H;

	memset(&sv, 0, sizeof(sv));
	sv.doc = text;
	sv.len = (uint32_t)n;
	sv.x = 0; sv.y = 0;
	sv.w = box_w; sv.h = box_h;
	sv.edges = edges;
	sv.max_edges = WEB_SVG_EDGES;

	memset(img_bits, 0, sizeof(img_bits));

	{
		svg_job_t j = { &sv, Z_SVG_OK };
		if (!z_slice_run(svg_fn, &j, svg_stack, sizeof svg_stack, svg_pump, NULL)) {
			snprintf(img_status, sizeof(img_status), "stopped -- click to load");
			return false;
		}
		rv = j.rv;
	}

	if (rv != Z_SVG_OK) {
		snprintf(img_status, sizeof(img_status), "%s",
			z_svg_strerror(rv));
		return false;
	}

	img_w = box_w;
	img_h = box_h;

	printf("web: image SVG %.0fx%.0f -> %dx%d, %d shapes, %d edges\n",
		sv.src_w, sv.src_h, img_w, img_h, sv.n_shapes, sv.n_edges);

	return true;

}

#endif

// What img_decode_spooled() did.
#define IMG_DEC_FAILED   0		// img_status says why
#define IMG_DEC_DONE     1		// an SVG, drawn at once
#define IMG_DEC_STARTED  2		// a picture, decoding: img_pump()

// Starts the spooled picture on its way into img_bits, scaled to the
// box. A picture is decoded a slice at a time from the main loop
// (img_pump()); an SVG is drawn here, at once.
static int img_decode_spooled(int box_w, int box_h) {

	// 1KB. SVG is text, and its <svg> tag sits after an XML
	// declaration, a DOCTYPE and often a generator comment -- offset
	// 114 in an ordinary Inkscape file. A 16-byte sniff, which is all
	// a raster magic number needs, reported every real SVG as
	// unrecognised.
	static uint8_t hdr[1024];
	z_img_fmt_t fmt;
	int n;

	if (img_fd < 0) return IMG_DEC_FAILED;
	if (fs_seek(img_fd, 0) < 0) return IMG_DEC_FAILED;

	n = fs_read_chunk(img_fd, (char *)hdr, (int)sizeof(hdr));
	if (n <= 0) { snprintf(img_status, sizeof(img_status), "empty file"); return IMG_DEC_FAILED; }

#if WEB_SVG
	// SVG first: it is text, not one of zimg's formats, and it is
	// what site logos and Wikipedia's diagrams actually are.
	if (z_svg_sniff((const char *)hdr, (uint32_t)n))
		return img_render_svg(box_w, box_h) ? IMG_DEC_DONE : IMG_DEC_FAILED;
#endif

	fmt = z_img_sniff(hdr, n);
	if (fmt == Z_IMG_FMT_NONE) {
		snprintf(img_status, sizeof(img_status), "unrecognised image format");
		return IMG_DEC_FAILED;
	}

	if (box_w > IMG_MAX_W) box_w = IMG_MAX_W;
	if (box_h > IMG_MAX_H) box_h = IMG_MAX_H;
	img_box_w = box_w;
	img_box_h = box_h;

	// The job reads the spool through a handle of its own.
	fs_close_handle(img_fd);
	img_fd = -1;

	if (!imgdec_start(&idec, img_spool_path, img_bits, IMG_WPL, box_w, box_h)) {
		snprintf(img_status, sizeof(img_status), "%s",
			idec.job.err == Z_IMGJOB_E_MEM ? "no memory for it"
				: "cannot read the image spool");
		return IMG_DEC_FAILED;
	}
	img_shown_pct = -1;
	return IMG_DEC_STARTED;

}

static void img_forget(void) {
	// a picture still decoding goes too: its spool closed and removed
	imgdec_stop(&idec);
	img_have = false;
	img_loading = false;
	img_src[0] = '\0';
	cfg.img_src = NULL;
	img_status[0] = '\0';
}

static char hist[HIST_MAX][URL_MAX];
static int hist_n;
static int hist_at = -1;

// -- fetch state ---------------------------------------------------

typedef enum {
	W_IDLE = 0,
	W_RESOLVING,
	W_CONNECTING,
	W_RECEIVING,
	W_IMG,				// fetching an image for an in-place placeholder
	W_INDEXING,
	W_READY,
	W_ERROR,
} web_state_t;

static web_state_t state;

// A name being resolved (z_dns_ask()): its tag, 0 when none, and when
// to give up on an answer.
static uint32_t dns_tag;
static uint32_t dns_deadline;
#define DNS_WAIT_TICKS  (6 * Z_TICK_HZ)

// Sized to hold a whole URL and a sentence about it.
//
// It was 128, which is fine for "resolving example.com..." and not
// fine for "the site redirected to <url> -- https needs TLS...". The
// compiler says so (-Wformat-truncation), and the truncation is
// silent and safe, which is exactly why it would have shipped: the
// message would simply have stopped before naming the URL that is
// the only useful part of it.
static char status[URL_MAX + 128];

static z_port_t sock;
static bool sock_open;

// -- connection reuse --
//
// The origin the open socket belongs to, and whether the last
// response left it usable. A fetch to the same origin skips DNS, the
// TCP connect and -- the expensive part -- the whole TLS handshake.
//
// That is worth about fifteen seconds on this hardware. A same-host
// redirect used to pay for a second full handshake to a server it was
// already connected to, because http.c sent `Connection: close` on
// the reasoning that net has one TCB. Keeping the connection open
// uses that SAME one TCB; it simply does not close it.
//
// Kept as strings rather than a url_t: only the origin matters, and
// comparing three fields is clearer than comparing a struct with
// paths and queries in it.
static char conn_host[URL_HOST_MAX];
static uint16_t conn_port;
static bool conn_secure;
static bool conn_reusable;

// This fetch went out on an already-open socket.
//
// A server may close an idle connection at any moment, and it is
// entirely allowed to do so between our last read and our next
// write -- so a reused connection that dies without answering is
// NORMAL, not an error. It is retried once on a fresh socket.
//
// Only once, and only when nothing was received: a connection that
// died mid-response is a real failure, and retrying a request that
// may have been acted on is not something to do quietly.
static bool fetch_reused;
static bool fetch_retrying;

// When the idle connection should be dropped, in z_uptime_ticks().
//
// net has ONE TCB. Holding it open indefinitely for a page nobody is
// going to click on would deny it to every other app, which is what
// the original `Connection: close` was really protecting against.
// Ten seconds keeps it for the redirects and sub-fetches that follow
// a page load, and gives it back after that.
static uint32_t conn_idle_deadline;

#define CONN_IDLE_TICKS  (10u * 732u)

static void conn_forget(void) {
	conn_host[0] = '\0';
	conn_reusable = false;
	conn_idle_deadline = 0;
}

// Can the open socket carry this fetch?
static bool conn_matches(const url_t *u) {
	return sock_open && sock.connected && conn_reusable &&
		conn_host[0] &&
		!strcmp(conn_host, u->host) &&
		conn_port == url_port(u) &&
		conn_secure == (u->scheme == URL_SCHEME_HTTPS);
}

// A private copy of each Z_PORT_DATA payload.
//
// See the handler: the payload cannot be read after the ack, and the
// ack has to happen before processing. Sized above net's SOCK_CHUNK,
// which is 4096 -- an oversized payload is reported and dropped
// rather than overrunning this, so the two going out of step is
// visible rather than fatal.
// The DEFLATE window, for `Content-Encoding: gzip`.
//
// 32KB, and the largest single buffer in this app. It is here rather
// than inside http.c because not every user of that parser wants to
// spend it -- see zinflate.h.
//
// It pays for itself immediately: en.wikipedia.org's front page is
// 258KB of HTML and about a fifth of that gzipped, against a body
// transfer that is the largest cost of a page load on this machine.
static uint8_t inflate_window[Z_INFLATE_WINDOW];


static uint8_t port_rx[8192];

// Z_PORT_DATA messages and bytes seen since this connection opened.
// Declared out here rather than beside the TLS state because the
// handler that maintains them is not conditional on TLS.
static uint32_t port_msgs;
static uint32_t port_bytes;

static http_ctx_t http;
static http_response_t last_res;

// -- Gopher and Gemini (smallweb.c, docs/gopher_gemini.md) --
//
// Neither protocol has headers worth the name or a length: the server
// sends and closes. smallweb.c turns what arrives into HTML, which is
// spooled exactly as an HTTP body is, so everything after the spool --
// the index, layout, links, scrolling -- is the web page path
// unchanged.
static sw_ctx_t swc;
static url_t fetch_url;		// defined with the rest of the fetch state below

// Neither protocol says how long a response is: it ends when the server
// closes. So the client sets the limit -- past it the load stops and the
// page shows what arrived, with a note (sw_limit_note()). Without one, a
// capsule that streams, or one that never closes, fills the spool --
// /tmp/web.spool (the ramdisk, or the card without one) -- until the card is full.
#define SW_MAX_BYTES   (4u * 1024u * 1024u)

static uint32_t sw_rx;			// raw bytes received for this response
static bool sw_limit_hit;		// SW_MAX_BYTES reached; ended where it is safe
static bool sw_header_logged;

static bool sw_mode(void) {
	return fetch_url.scheme == URL_SCHEME_GOPHER ||
		fetch_url.scheme == URL_SCHEME_GEMINI;
}

static void on_body(void *user, const char *data, uint32_t len);

static void prog_begin(bool cp1252);
static bool prog_wanted(void);

// A Gopher menu or a Gemini page, as HTML: shown as it arrives too,
// from the converter's first output (a redirect or a question has none).
static void sw_out(void *user, const char *d, uint32_t n) {
	if (!prog_on && prog_wanted()) prog_begin(false);
	on_body(user, d, n);
}

static void sw_discard(void *user, const char *d, uint32_t n) {
	(void)user; (void)d; (void)n;
}

// Puts `url` + "?" in the URL bar with the caret after it, and the
// server's question on the status line: how both a Gemini input
// request (status 1x) and a Gopher search item (type 7) are answered.
// The user types after the '?' and presses Enter; smallweb.c encodes
// the query on the way out.
static void ask_in_bar(const url_t *u, const char *question);
static bool have_res;
static int redirects;
static url_t fetch_url;			// what the current request is for
static bool fetch_is_head;

// Gopher and Gemini bytes, from the socket or out of TLS. Declared
// outside the TLS block: `make WEB_TLS=0` uses it too.
static void sw_recv(const uint8_t *d, uint32_t n);

#if WEB_TLS

#define ROOTS_PATH  Z_PATH_WEB_ROOTS

// One TLS context, static because it holds a full record buffer and
// there is one connection in the system.
static tls_ctx_t tls;

// -- the root store --
//
// A single file of concatenated DER certificates:
//
//   for f in /etc/ssl/certs/*.pem
//   do openssl x509 -in "$f" -outform DER
//   done > roots.der
//
// INDEXED ON FIRST USE, then looked up from memory.
//
// The first version scanned the file linearly on every handshake,
// with two fs_seek() calls and two reads per certificate, parsing
// each until a subject matched. That was noted at the time as
// "deferred until there is a measurement to justify a format". The
// measurement arrived: against en.wikipedia.org the handshake
// finished only AFTER the server had given up and closed the
// connection -- net logged "session ended" before web logged "tls:
// up". A few hundred kilobytes off an SPI SD card, per
// connection, is seconds.
//
// The index holds a hash of each subject DN and where that
// certificate lives, so a lookup is a memory scan plus one seek and
// one read. The hash is only a FILTER: the DN is still compared byte
// for byte after parsing, so a collision costs a wasted read rather
// than the wrong trust anchor.
#define ROOT_MAX 320

static uint8_t root_buf[8192];

static struct {
	uint32_t	off;
	uint32_t	len;
	uint8_t		dn[8];			// first 8 bytes of SHA-256(subject DN)
} root_idx[ROOT_MAX];

static int root_n;
static bool root_indexed;

static void root_dn_hash(const der_t *dn, uint8_t out[8]) {
	uint8_t full[32];
	z_sha256(full, dn->p, dn->len);
	memcpy(out, full, 8);
}

// Reads the certificate at `off` into root_buf, returning its total
// length or 0 at end of file. `pos` tracks where the handle actually
// is, so a sequential walk needs no seeks at all -- two per
// certificate was most of the old cost.
static uint32_t root_read_at(int fd, uint32_t off, uint32_t *pos) {

	uint8_t hdr[4];
	uint32_t clen, total;

	if (*pos != off) {
		if (fs_seek(fd, off) < 0) return 0;
		*pos = off;
	}

	if (fs_read_chunk(fd, (char *)hdr, 4) != 4) return 0;
	*pos += 4;

	// Every certificate is a DER SEQUENCE, and at these sizes the
	// length is always the two-byte long form.
	if (hdr[0] != 0x30 || hdr[1] != 0x82) return 0;

	clen = ((uint32_t)hdr[2] << 8) | hdr[3];
	total = clen + 4;

	if (total > sizeof(root_buf)) return 0;

	memcpy(root_buf, hdr, 4);
	if (fs_read_chunk(fd, (char *)root_buf + 4, (int)clen) != (int)clen)
		return 0;
	*pos += clen;

	return total;

}

// The on-card index, when the store has one.
//
// tools/mkroots.py writes a header and a sorted table of (dn_hash,
// offset, length) in front of the certificates, so this app can read
// a few kilobytes and seek, instead of parsing every certificate in
// the file to find one.
//
// That cost 1.65 SECONDS on the first HTTPS fetch of every run, off a
// SPI SD card. It is build-time work and it belongs at build
// time.
//
// A store WITHOUT the header still works -- it is read as a plain
// concatenation, exactly as before. Old cards keep working; they are
// just slower.
#define ROOT_MAGIC0 0x4F4F525Au			// "ZROO"
#define ROOT_MAGIC1 0x00005354u			// "TS\0\0"

static bool root_read_index(int fd) {

	uint8_t hdr[24];
	uint32_t m0, m1, ver, count, i;
	uint32_t t0 = z_uptime_ticks();

	if (fs_seek(fd, 0) < 0) return false;
	if (fs_read_chunk(fd, (char *)hdr, 24) != 24) return false;

	m0 = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) |
		((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
	m1 = (uint32_t)hdr[4] | ((uint32_t)hdr[5] << 8) |
		((uint32_t)hdr[6] << 16) | ((uint32_t)hdr[7] << 24);

	if (m0 != ROOT_MAGIC0 || m1 != ROOT_MAGIC1) return false;

	ver = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8) |
		((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
	count = (uint32_t)hdr[12] | ((uint32_t)hdr[13] << 8) |
		((uint32_t)hdr[14] << 16) | ((uint32_t)hdr[15] << 24);

	// A version this app does not know is not a store to guess at.
	// Falling back to the plain scan reads the same file correctly,
	// just slowly, which is the right failure.
	if (ver != 1 || count == 0) return false;
	if (count > ROOT_MAX) count = ROOT_MAX;

	for (i = 0; i < count; i++) {
		uint8_t e[16];
		if (fs_read_chunk(fd, (char *)e, 16) != 16) return false;
		memcpy(root_idx[i].dn, e, 8);
		root_idx[i].off = (uint32_t)e[8] | ((uint32_t)e[9] << 8) |
			((uint32_t)e[10] << 16) | ((uint32_t)e[11] << 24);
		root_idx[i].len = (uint32_t)e[12] | ((uint32_t)e[13] << 8) |
			((uint32_t)e[14] << 16) | ((uint32_t)e[15] << 24);
	}

	root_n = (int)count;

	printf("web: root store: %d certificates, prebuilt index, %lu ms\n",
		root_n, (unsigned long)((z_uptime_ticks() - t0) * 1000u / 732u));

	return true;

}

static void root_build_index(void) {

	int fd;
	uint32_t off = 0, pos = 0;
	uint32_t t0 = z_uptime_ticks();

	if (root_indexed) return;
	root_indexed = true;			// one attempt, success or not
	root_n = 0;

	fd = fs_open_read(ROOTS_PATH);
	if (fd < 0) {
		printf("web: no root store at %s\n", ROOTS_PATH);
		return;
	}

	// A store built by tools/mkroots.py carries its own index.
	if (root_read_index(fd)) {
		fs_close_handle(fd);
		return;
	}

	// Otherwise: a plain concatenation, parsed here. Correct, and
	// about 1.6 seconds slower.
	if (fs_seek(fd, 0) < 0) { fs_close_handle(fd); return; }

	for (;;) {

		x509_cert_t c;
		const char *e = NULL;
		uint32_t total = root_read_at(fd, off, &pos);

		if (total == 0) break;

		if (root_n < ROOT_MAX && x509_parse(root_buf, total, &c, &e)) {
			root_idx[root_n].off = off;
			root_idx[root_n].len = total;
			root_dn_hash(&c.subject, root_idx[root_n].dn);
			root_n++;
		}

		off += total;

	}

	fs_close_handle(fd);

	printf("web: root store: %d certificates indexed in %lu ms\n",
		root_n, (unsigned long)((z_uptime_ticks() - t0) * 1000u / 732u));

}

static bool web_find_root(void *user, const der_t *issuer, x509_cert_t *out) {

	int fd;
	uint8_t want[8];
	uint32_t pos = 0;
	bool found = false;

	(void)user;

	root_build_index();
	if (root_n == 0) return false;

	root_dn_hash(issuer, want);

	fd = fs_open_read(ROOTS_PATH);
	if (fd < 0) return false;

	for (int i = 0; i < root_n; i++) {

		const char *e = NULL;
		uint32_t total;

		if (memcmp(root_idx[i].dn, want, 8)) continue;

		total = root_read_at(fd, root_idx[i].off, &pos);
		if (total == 0) continue;

		if (!x509_parse(root_buf, total, out, &e)) continue;

		// The hash was only a filter; the DN itself decides.
		if (out->subject.len == issuer->len &&
			!memcmp(out->subject.p, issuer->p, issuer->len)) {
			found = true;
			break;
		}

	}

	fs_close_handle(fd);
	return found;

}

// Whether the CURRENT fetch is over TLS.
//
// DERIVED, not stored. This used to be a `tls_active` flag, and the
// flag had to be set AFTER sock_disconnect(), because that function
// cleared it while tearing down the previous connection. Nothing
// enforced that ordering, and it was in fact already broken:
// start_fetch() set the flag and then called sock_disconnect(), so
// every https fetch ran as PLAINTEXT HTTP to port 443 -- the
// connection opened, an unencrypted request went out, the server
// closed it, and it surfaced as "connection closed before any
// response" from the HTTP layer with no TLS code having run at all.
//
// A derived value cannot fall out of step with the thing it
// describes, so the class of bug goes away rather than this one
// instance of it.
static bool tls_in_use(void) {
	return fetch_url.scheme == URL_SCHEME_HTTPS ||
		fetch_url.scheme == URL_SCHEME_GEMINI;
}

// -- Gemini's certificates: trust on first use --
//
// docs/gopher_gemini.md, "Certificates". Gemini servers almost all
// present self-signed certificates, so the CA check that protects
// https would refuse nearly every capsule. The protocol's own answer
// is TOFU: remember each server's key the first time, and refuse if it
// ever changes. tls_set_pin() (tls.h) still requires the server to
// PROVE it holds the key (CertificateVerify); what it replaces is only
// the question of whose key it should be.
//
// Pins live in /data/web/pins.txt, one "host:port HEX" line per server, the
// hex being the SHA-256 of the server's public key (not of the whole
// certificate, so renewing with the same key is not a change). A pin
// that cannot be written (no card) is kept for the session.
#define PINS_PATH   Z_PATH_WEB_PINS
#define PIN_MEM     8

static struct { char hp[URL_HOST_MAX + 8]; uint8_t fp[32]; } pin_mem[PIN_MEM];
static int pin_mem_n;
static bool pin_was_new;

static void hex32(const uint8_t fp[32], char out[65]) {
	static const char hx[] = "0123456789abcdef";
	for (int i = 0; i < 32; i++) {
		out[2 * i] = hx[fp[i] >> 4];
		out[2 * i + 1] = hx[fp[i] & 15];
	}
	out[64] = 0;
}

static bool gemini_pin(void *user, const char *host, const uint8_t fp[32],
	const char **why) {

	char key[URL_HOST_MAX + 8], hex[65];
	char *file, *p;
	int klen, i;

	(void)user; (void)host;
	snprintf(key, sizeof(key), "%s:%u", fetch_url.host,
		(unsigned)url_port(&fetch_url));
	klen = (int)strlen(key);
	hex32(fp, hex);
	pin_was_new = false;

	for (i = 0; i < pin_mem_n; i++) {
		if (strcmp(pin_mem[i].hp, key)) continue;
		if (!memcmp(pin_mem[i].fp, fp, 32)) return true;
		*why = "this capsule's key has changed since it was first "
			"seen -- refusing (docs/gopher_gemini.md)";
		return false;
	}

	file = fs_mallocfile(PINS_PATH);
	for (p = file; p && *p; ) {
		char *eol = strchr(p, '\n');
		if (!strncmp(p, key, (size_t)klen) && p[klen] == ' ') {
			bool same = !strncmp(p + klen + 1, hex, 64);
			free(file);
			if (same) return true;
			*why = "this capsule's key has changed since it was first "
				"seen -- if that is expected, delete its line from "
				PINS_PATH;
			printf("web: gemini: %s key %s does not match its pin\n", key, hex);
			return false;
		}
		p = eol ? eol + 1 : NULL;
	}

	// First contact: pin it.
	{
		int old = file ? (int)strlen(file) : 0;
		int n = old + klen + 1 + 64 + 1;
		char *nf = malloc((size_t)n + 1);
		bool saved = false;
		if (nf) {
			if (old) memcpy(nf, file, (size_t)old);
			snprintf(nf + old, (size_t)(n - old + 1), "%s %s\n", key, hex);
			fs_mkdir(CACHE_DIR);
			saved = fs_write_file(PINS_PATH, nf, n) == n;
			free(nf);
		}
		if (!saved && pin_mem_n < PIN_MEM) {
			snprintf(pin_mem[pin_mem_n].hp, sizeof(pin_mem[0].hp), "%s", key);
			memcpy(pin_mem[pin_mem_n].fp, fp, 32);
			pin_mem_n++;
		}
		printf("web: gemini: pinned %s %s%s\n", key, hex,
			saved ? "" : " (for this session only)");
	}
	free(file);
	pin_was_new = true;
	return true;

}
static bool tls_req_sent;

// tls.c hands back ciphertext to put on the wire.
static bool tls_send_failed;

static void tls_on_send(void *user, const uint8_t *d, uint32_t n) {
	(void)user;
	if (!sock_open) { tls_send_failed = true; return; }
	// A dropped record is not a dropped keystroke. Losing part of a
	// TLS record makes the connection unrecoverable in a way that
	// surfaces much later, or -- as here, for the ClientHello -- as a
	// server that simply closes on a connection it was never spoken
	// to. Swallowing the return value hid exactly that.
	if (z_port_send(&sock, d, n) != Z_OK) tls_send_failed = true;
}

// ...and plaintext coming the other way, which is just HTTP.
static void sw_recv(const uint8_t *d, uint32_t n);

static void tls_on_data(void *user, const uint8_t *d, uint32_t n) {
	(void)user;
	if (state != W_RECEIVING) return;
	if (sw_mode()) sw_recv(d, n);
	else http_feed(&http, (const char *)d, n);
}

// Bytes seen from the peer before the handshake completed. Reported
// on failure: "closed after 0 bytes" and "closed after 4000 bytes"
// are completely different problems and the error text alone cannot
// tell them apart.
static uint32_t tls_rx_bytes;

// When the handshake started, in z_uptime_ticks() (~732Hz).
//
// A TLS 1.3 client says NOTHING between ClientHello and Finished, so
// a server waiting on a flight that never completes just sits there
// -- and so did this app, for over a minute, until the server's own
// timeout closed the connection. Failing here first turns that into
// a report with numbers in it instead of a hang.
static uint32_t tls_start_ticks;

// When the handshake began, for reporting how long it took. The
// answer matters: a server that closes before the client has finished
// verifying is not a protocol failure, it is a speed one.
static uint32_t tls_t0;


// ~15 seconds. Long enough for a slow path plus a chain verification
// on this CPU, short enough not to look like a lockup.
#define TLS_HANDSHAKE_TIMEOUT_TICKS  (15u * 732u)

// -- the handshake in slices (docs/web_app.md, "Nothing waits") --
//
// A handshake is seconds of arithmetic on this CPU: the key exchange,
// and above all the certificate chain's signatures (an RSA-2048 one is
// thousands of Montgomery multiplications). It used to run inside
// tls_feed(), called from the message handler, and for that long web
// read no messages: no repaint, no Escape, no Stop, and wm waiting on a
// redraw.
//
// Now tls_start() and every tls_feed() before the connection is up run
// in a coroutine (zco.h) on a stack in the arena. The arithmetic has
// checkpoints (z_slice_point(), in bignum.c's and ecdsa.c's Montgomery
// multiplications); web_slice() hands control back from one once about
// 10 ms have gone, and the main loop reads its messages before resuming
// it. The server's bytes that arrive meanwhile wait in a queue (hsq) in
// the arena. Stopping abandons the coroutine where it stands: it holds
// no file and sends nothing of its own between checkpoints, only
// memory, which the next handshake starts over (tls_init()).
//
// Once the connection is up the coroutine finishes the queue and ends;
// records after that are fed directly, as before -- decrypting one is
// milliseconds.
static zco_t hs_co;
static bool hs_on;			// the coroutine has the TLS input
static bool hs_busy;		// it handed back mid-computation, not for bytes
static bool hs_start;		// its first act: tls_start()
static bool hs_full;		// the queue overflowed: the handshake fails
static uint32_t hsq_r, hsq_n;
static uint32_t hs_t0;

static void web_slice(void) {
	if (zco_current() != &hs_co) return;
	if (z_uptime_ticks() - hs_t0 < Z_TICK_HZ / 100) return;
	hs_busy = true;
	zco_yield();
	hs_busy = false;
}

static void hs_main(void *arg) {
	(void)arg;
	if (hs_start) {
		hs_start = false;
		if (!tls_start(&tls)) return;
	}
	for (;;) {
		// Up to the end of the handshake only: what follows is the
		// page, whose callbacks (http, the spool, fetch_failed()) run
		// in the main loop, never in here (hs_pump()).
		while (hsq_n && !tls_failed(&tls) && !tls_established(&tls)) {
			uint32_t at = hsq_r % HSQ_MAX;
			uint32_t n = hsq_n < HSQ_MAX - at ? hsq_n : HSQ_MAX - at;
			tls_feed(&tls, arena + AR_HSQ + at, n);
			hsq_r += n;
			hsq_n -= n;
		}
		if (tls_failed(&tls) || tls_established(&tls)) return;
		zco_yield();		// for more of the server's bytes
	}
}

static void hs_begin(void) {
	zco_init(&hs_co, hs_main, NULL, arena + AR_STACK, HS_STACK);
	hs_on = true;
	hs_busy = false;
	hs_full = false;
	hs_start = true;
	hsq_r = hsq_n = 0;
}

static void hs_stop(void) {
	if (!hs_on) return;
	zco_abandon(&hs_co);
	hs_on = false;
	hsq_n = 0;
}

static void hs_queue(const uint8_t *d, uint32_t n) {
	if (n > HSQ_MAX - hsq_n) { hs_full = true; return; }
	while (n) {
		uint32_t at = (hsq_r + hsq_n) % HSQ_MAX;
		uint32_t k = n < HSQ_MAX - at ? n : HSQ_MAX - at;
		memcpy(arena + AR_HSQ + at, d, k);
		hsq_n += k;
		d += k;
		n -= k;
	}
}

#endif

// Everything above the socket goes through these two, so that the
// HTTP layer never learns whether it is talking through TLS. That is
// the same reason tls.c takes callbacks rather than a socket: one
// path, exercised either way.
static bool transport_send(const uint8_t *d, uint32_t n) {
#if WEB_TLS
	if (tls_in_use()) return tls_write(&tls, d, n);
#endif
	return z_port_send(&sock, d, n) == Z_OK;
}

static void transport_recv(const uint8_t *d, uint32_t n) {
#if WEB_TLS
	if (tls_in_use()) {
		uint32_t t0 = web_ms();
		if (!tls_established(&tls)) tls_rx_bytes += n;
		if (hs_on) { hs_queue(d, n); return; }	// the coroutine's (above)
		tls_feed(&tls, d, n);
		tm.crypto_ms += web_ms() - t0;
		return;
	}
#endif
	if (state != W_RECEIVING) return;
	if (sw_mode()) sw_recv(d, n);
	else http_feed(&http, (const char *)d, n);
}

// Bytes of a Gopher or Gemini response, from the socket or out of TLS.
// Counted against SW_MAX_BYTES; at the limit the rest is not converted
// and sw_limit_hit is set -- and acted on by the port handler after
// transport_recv() returns, NOT here: this can run inside tls_feed(),
// which must not have the connection torn down under it.
static void sw_recv(const uint8_t *d, uint32_t n) {

	if (sw_limit_hit) return;
	if (n > SW_MAX_BYTES - sw_rx) {
		n = SW_MAX_BYTES - sw_rx;
		sw_limit_hit = true;
	}
	if (dl_net) {
		// Saving: Gemini's header line goes to the parser a byte at a
		// time, so that exactly the bytes after it are the file.
		uint32_t i = 0;
		while (swc.gemini && !swc.header_done && i < n)
			sw_feed(&swc, (const char *)d + i++, 1);
		if (i < n && (!swc.gemini || sw_status_class(&swc) == 2))
			on_body(NULL, (const char *)d + i, n - i);
	} else
		sw_feed(&swc, (const char *)d, n);
	sw_rx += n;

	// What the server said, once: the first thing to look at when a
	// capsule does something unexpected.
	if (swc.gemini && swc.header_done && !sw_header_logged) {
		sw_header_logged = true;
		printf("web: gemini: %d %s\n", swc.status, swc.meta);
	}

}

// -- the fetch service ---------------------------------------------
//
// A request from another process. One at a time, because `net` has
// one TCB; a second is queued rather than refused, since a client
// that got "busy" could only retry in a loop doing the same thing
// worse.
#define SVC_QUEUE 4

typedef struct {
	bool		used;
	uint32_t	pid;
	uint32_t	tag;
	char		url[URL_MAX];
	char		accept[64];
	bool		head;
	uint32_t	handle;
} svc_req_t;

static svc_req_t svc_q[SVC_QUEUE];
static int svc_active = -1;			// index into svc_q, or -1 for our own
static uint32_t svc_next_handle = 1;

static zstream_producer_t svc_stream;
static bool svc_streaming;
static uint32_t svc_stream_off;
static uint32_t svc_stream_handle;

// -- forward declarations ------------------------------------------

static void repaint(void);
static void img_overlay(uint32_t block, layout_img_t *o);
static void start_fetch(const url_t *u, bool push_history);
static bool from_redirect;
static void fetch_failed(const char *why);
static void local_close(void);
static void handle_port_msg(z_msg_t *msg);
static bool is_bm_url(const url_t *u);
static void bookmarks_begin(void);
static void save_commit(void);
static void save_abandon(const char *why);

// -- drawing -------------------------------------------------------

static int view_x, view_y, view_w, view_h;

// The content area in SCREEN coordinates, refreshed on every
// relayout(). z_win_* drawing calls take content-relative
// coordinates; z_fb_* calls -- which is what layout.c uses, because
// it has to be usable from tests/render.c without a window manager --
// take screen ones. Keeping the rect here means the conversion is one
// addition at each of the three places that need it, rather than
// something to get right per call.
static z_clip_t crect;

static layout_hit_t hits[LAYOUT_MAX_HITS];
static int nhits;
static bodyview_t bv;		// bodyview.h: set up in relayout()
static int sel_link = -1;

static void relayout(void) {

	int cw = z_win_content_w(&win);
	int ch = z_win_content_h(&win);
	int sb = 10;

	z_win_content_rect(&win, &crect);

	view_x = 2;
	view_y = BAR_H;
	view_w = cw - 4 - sb;
	view_h = ch - BAR_H;

	if (view_w < 32) view_w = 32;
	if (view_h < 16) view_h = 16;

	memset(&cfg, 0, sizeof(cfg));
	// A SCREEN x-origin, not a content-relative one. layout.h explains
	// why that choice is made once here rather than at every call.
	cfg.x = crect.x0 + view_x;
	cfg.width = view_w;
	cfg.body = &z_font_5x8;
	cfg.img = img_overlay;
	cfg.head = &z_font_6x12;
	cfg.links_live = (state == W_READY);

	z_scrollbar_set_geom(&sbar, cw - sb, BAR_H, view_h);

	bv.pg = &pg;
	bv.cfg = &cfg;
	bv.win = &win;
	bv.crect = &crect;
	bv.view_y = view_y;
	bv.view_h = view_h;
	bv.body_w = cw - sb;
	bv.hits = hits;
	bv.nhits = &nhits;
	bv.max_hits = LAYOUT_MAX_HITS;

}

// The location strip. Shows the URL while a page is up and the
// status while one is loading -- one line, because a second would
// cost 9 of the 480 pixels available and say nothing new.
// A button: a frame, and an arrow pointing the way it goes.
//
// The shape comes from toolbar_arrow_px() rather than being computed
// here, because the first version of this computed it inline and drew
// nothing at all -- the buttons appeared as empty boxes and the code
// read as though it should work.
//
// A DISABLED button still shows its arrow, stippled. It used to show
// an empty frame, on the theory that greying is unavailable on one
// bit; but an empty frame does not say "you cannot go back", it says
// "this button is broken", which is precisely how it was reported.
static void draw_arrow(int x, int y, int h, bool left, bool live) {

	z_clip_t c;
	int dx, dy;

	z_win_content_rect(&win, &c);

	// The frame, as four one-pixel fills. Drawn with the blitter
	// rather than the line rasterizer for the same single-engine
	// reason as the URL field -- see zedit.h.
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y, TB_BTN_W, 1, 1);
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y + h - 1, TB_BTN_W, 1, 1);
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y, 1, h, 1);
	z_fb_hw_fill_rect(c.x0 + x + TB_BTN_W - 1, c.y0 + y, 1, h, 1);

	// The arrow, a pixel at a time. It is at most a few dozen pixels
	// and this runs once per bar repaint, so a run-length version
	// would be more code for time nobody can measure.
	for (dy = 0; dy < h; dy++) {
		for (dx = 0; dx < TB_BTN_W; dx++) {
			if (!toolbar_arrow_px(dx, dy, TB_BTN_W, h, left)) continue;
			if (!live && !toolbar_stipple(dx, dy)) continue;
			z_fb_hw_fill_rect(c.x0 + x + dx, c.y0 + y + dy, 1, 1, 1);
		}
	}

}

static void draw_bar(void);
static void go_to_text(const char *text);

// -- Go / Stop --
//
// The button beside the URL field is Go while nothing is loading and
// Stop while the network is busy. Go takes you to what was typed in the
// field -- or, when the field just shows the current page, reloads it,
// as 'r' does. Stop abandons the fetch the way a failed one ends
// (fetch_failed(), which lets go of the socket and the spool), so there
// is one way a load ends early, not two. Escape stops too, when the URL
// field does not have the keyboard.
//
// Any of it can be stopped: resolving the name (asked of net without
// waiting, z_dns_ask()), connecting, or receiving -- a page shown as
// it arrived keeps what came. Indexing the page that arrived is local
// work that finishes by itself.
static bool net_busy(void) {
	return state == W_RESOLVING || state == W_CONNECTING ||
		state == W_RECEIVING || state == W_IMG;
}

// The button is Stop while a picture decodes, too.
static bool busy(void) {
	return net_busy() || imgdec_busy(&idec);
}

// What the button showed when the bar was last drawn, so the main loop
// redraws it exactly when that stops being true.
static bool drawn_busy;

static void web_stop(void) {
	// Logged either way: whether a Stop arrived, and in which state, is
	// the first question when one seems not to work.
	printf("web: stop (state %d, %s)\n", (int)state,
		net_busy() ? "stopping" : imgdec_busy(&idec) ? "stopping the picture"
			: "nothing loading");
	if (net_busy()) fetch_failed("stopped");
	else if (imgdec_busy(&idec)) img_decode_stop();
}

static void draw_go(int x, int y, int h) {

	z_clip_t c;

	z_win_content_rect(&win, &c);
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y, TB_BTN_W, 1, 1);
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y + h - 1, TB_BTN_W, 1, 1);
	z_fb_hw_fill_rect(c.x0 + x, c.y0 + y, 1, h, 1);
	z_fb_hw_fill_rect(c.x0 + x + TB_BTN_W - 1, c.y0 + y, 1, h, 1);

	if (busy()) {
		for (int dy = 0; dy < h; dy++)
			for (int dx = 0; dx < TB_BTN_W; dx++)
				if (toolbar_cross_px(dx, dy, TB_BTN_W, h))
					z_fb_hw_fill_rect(c.x0 + x + dx, c.y0 + y + dy, 1, 1, 1);
	} else {
		z_win_draw_text(&win, x + (TB_BTN_W - 2 * z_font_5x8.w) / 2,
			y + (h - z_font_5x8.h) / 2, "Go", 1, &z_font_5x8);
	}

}

// Go: the typed URL if the field has been edited, else a reload.
static void web_go(void) {

	bool typed = url_focus && url_editing && url_buf[0];

	url_focus = false;
	url_editing = false;

	if (typed) {
		go_to_text(url_buf);
	} else if (cur_url_text[0]) {
		url_t u;
		if (url_parse(cur_url_text, &u)) start_fetch(&u, false);
	} else {
		draw_bar();
	}

}

static void draw_bar(void) {

	int cw = z_win_content_w(&win);
	toolbar_t tb;

	toolbar_geom(cw, &tb);

	z_win_fill_rect(&win, 0, 0, cw, BAR_H, 0);

	// While a page is loading the field shows progress; the rest of
	// the time it shows the URL, or whatever is being typed into it.
	if (!url_editing) {
		if (bar_note[0] && (state == W_READY || state == W_IDLE ||
			state == W_ERROR))
			z_edit_set(&url_edit, bar_note);
		else if (state == W_READY || state == W_IDLE)
			z_edit_set(&url_edit, cur_url_text);
		else
			z_edit_set(&url_edit, status);
	}

	url_edit.focus = url_focus;
	z_edit_draw(&win, &url_edit, tb.field_x, 1, tb.field_w, BAR_H - 3,
		&z_font_5x8);

	drawn_busy = busy();
	if (tb.buttons) {
		draw_go(tb.go_x, 1, BAR_H - 3);
		draw_arrow(tb.back_x, 1, BAR_H - 3, true, hist_at > 0);
		draw_arrow(tb.fwd_x, 1, BAR_H - 3, false, hist_at + 1 < hist_n);
	}

	z_win_hw_line(&win, 0, BAR_H - 1, cw - 1, BAR_H - 1, 1);

}

// What layout.c should draw in place of a placeholder box.
//
// Filled in per block, so a page with twenty images draws boxes for
// nineteen of them and the picture for the one that was clicked.
static void img_overlay(uint32_t block, layout_img_t *o) {

	o->bits = NULL;
	o->caption = NULL;

	if (img_status[0] && block == img_block)
		o->caption = img_status;

	if (!img_have || block != img_block) return;

	o->bits = img_bits;
	o->wpl = IMG_WPL;
	o->w = img_w;
	o->h = img_h;
	o->caption = NULL;

}

static void draw_body(void) {

	// The drawing -- and the record of which line is where, which is what
	// lets a forward scroll move pixels instead of redrawing them -- is
	// bodyview.c. docs/web_app.md, "Scrolling".
	bv_draw(&bv, top);

	if (sel_link >= 0 && sel_link < nhits) {
		const layout_hit_t *h = &hits[sel_link];
		z_fb_hw_box(h->x - 1, h->y - 1, h->x + h->w, h->y + h->h,
			1, &crect);
		// A blit would carry the box along with the text it framed.
		bv_invalidate(&bv);
	}

	// The find match, boxed the same way, when its line is on screen.
	if (hl_on) {
		for (int k = 0; k < bv.nvis; k++) {
			int y;
			if (bv.vblock[k] != hl_block || bv.vsub[k] != hl_sub) continue;
			y = crect.y0 + bv.vy[k];
			z_fb_hw_box(cfg.x + hl_dx - 1, y - 1, cfg.x + hl_dx + hl_w,
				y + hl_h, 1, &crect);
			bv_invalidate(&bv);
			break;
		}
	}

}

static void draw_scrollbar(void) {

	// Over BLOCKS, not display lines -- page.h says why. A line-based
	// scrollbar would have to re-count every block in the document on
	// every window resize.
	int32_t total = (int32_t)page_blocks(&pg);
	int32_t page_span = 8;

	if (total < 1) total = 1;

	z_scrollbar_set_range(&sbar, total, page_span);
	z_scrollbar_set_value(&sbar, (int32_t)top.block);
	z_scrollbar_draw(&sbar, true);

}

// Draws the window. Does NOT acknowledge a redraw.
//
// z_win_redraw_done() is only for redraws the WM ASKED for: it blocks
// wm, per window, back-to-front, before letting anything in front
// draw its own content (zwin.h). Sending it for self-initiated
// repaints -- which is what this app does on every scroll, every
// status change and every fetch transition -- leaves wm's ordering
// accounting wrong, and the visible symptom is a DIALOG that takes
// seconds to appear, because the dialog is a window in front of this
// one and wm is waiting on an ordering that will never resolve.
static void repaint(void) {

	relayout();
	draw_bar();

	// The page is left alone while an image loads.
	//
	// draw_body() clears the whole content area before redrawing it,
	// so a repaint driven by a changing status line -- resolving,
	// connecting, handshaking, receiving -- blanked and redrew the
	// page several times over the course of one image fetch. On this
	// CPU that is visible as flicker, and the page did not change:
	// only the status did.
	//
	// The one body redraw an image DOES need -- to put "Loading
	// image..." in its box -- is done explicitly by load_image()
	// before this takes effect, and another follows when the picture
	// arrives.
	if (!fetching_image) draw_body();
	else bv_invalidate(&bv);	// the body was not redrawn to match

	draw_scrollbar();

}

// A full repaint including the body, for the moments an image fetch
// genuinely changes what is on the page.
static void repaint_all(void) {
	relayout();
	draw_bar();
	draw_body();
	draw_scrollbar();
}

// The Z_WM_REDRAW path, and the only place the acknowledgement
// belongs.
static void repaint_for_wm(void) {
	repaint();
	z_win_redraw_done(&win);
}

// -- scrolling -----------------------------------------------------

static int lines_per_screen(void) {
	int lh = z_font_5x8.h + 1;
	int n = view_h / lh;
	return n > 0 ? n : 1;
}

// Display lines occupied by an image block at the edge of the view.
//
// `dir` is the direction of travel: scrolling down asks about the
// block at the top, scrolling up about the one just above it, since
// that is the one about to come into view.
//
// Returns 0 when the block in question is not an image, which leaves
// scrolling exactly as it was for text.
static int32_t img_block_lines(int32_t dir) {

	static html_line_t l;
	uint32_t b = top.block;

	if (dir < 0) {
		if (b == 0) return 0;
		b--;
	}

	if (page_fetch(&pg, b, 1, &l) != 1) return 0;
	if (l.kind != HTML_IMAGE) return 0;

	return layout_count(&l, &cfg);

}

// Wheel notches received but not yet scrolled; see the main loop.
static int32_t wheel_pending;

static void scroll_by(int32_t lines) {

	// A single-line step onto or off an image moves the WHOLE image.
	//
	// Stepping through a picture a text line at a time is wrong for
	// the same reason stepping through a paragraph a pixel at a time
	// would be: the line is not the unit the content is made of.
	if (lines == 1 || lines == -1) {
		int32_t n = img_block_lines(lines);
		if (n > 1) lines = (lines > 0) ? n : -n;
	}

	if (page_advance(&pg, &cfg, &top, lines) != 0) {
		sel_link = -1;
		hl_on = false;
		// Forward: move what is on the glass and draw only the new lines
		// (bodyview.c); anything it cannot do exactly, a full repaint.
		if (lines > 0 && !fetching_image && bv_scroll_to(&bv, top))
			draw_scrollbar();
		else
			repaint();
	}
}

static void scroll_to_top(void) {
	hl_on = false;
	top.block = 0;
	top.sub = 0;
	sel_link = -1;
	repaint();
}

static void scroll_to_end(void) {
	if (page_blocks(&pg) == 0) return;
	hl_on = false;
	top.block = page_blocks(&pg) - 1;
	top.sub = 0;
	page_advance(&pg, &cfg, &top, -(lines_per_screen() - 1));
	sel_link = -1;
	repaint();
}

// -- spool ---------------------------------------------------------

static void spool_close(void) {
	if (spool_rd >= 0) { fs_close_handle(spool_rd); spool_rd = -1; }
	if (spool_wr >= 0) { fs_close_handle(spool_wr); spool_wr = -1; }
}

static bool spool_begin(void) {

	// An image gets its OWN write handle and leaves the page's spool
	// completely alone.
	//
	// The first version reused spool_wr, so spool_close() below shut
	// spool_rd -- the handle page.c fetches blocks through. The page
	// went blank the instant an image was clicked, which looked like
	// the image had replaced the document.
	if (fetching_image) {
		// A save fetch: the same, into the .part beside the chosen
		// name. Reopened from empty on a redirect.
		if (dl_net)
			snprintf(img_spool_path, sizeof(img_spool_path), "%s", dl_tmp);
		else
			snprintf(img_spool_path, sizeof(img_spool_path), "%s.img",
				spool_path);
		if (img_wr >= 0) { fs_close_handle(img_wr); img_wr = -1; }
		fs_unlink(img_spool_path);
		img_wr = fs_open_write(img_spool_path);
		if (img_wr < 0) {
			fetch_failed(dl_net ? "cannot create the file"
				: "cannot open the image spool for writing");
			return false;
		}
		spool_wlen = 0;
		side_len = 0;
		return true;
	}

	spool_close();

	// The directory may not exist on a fresh card. fs_open_write()
	// does not create parents, so a missing /data/web is reported as a
	// plain "cannot open" -- which is true and unhelpful, hence the
	// specific message below.
	spool_wr = fs_open_write(spool_path);
	if (spool_wr < 0) {
		fetch_failed("cannot open the spool for writing");
		return false;
	}

	spool_len = 0;
	spool_wlen = 0;
	return true;

}

static bool spool_finish(void) {

	if (!spool_flush()) {
		fetch_failed("write to the spool failed -- card full?");
		return false;
	}

	// An image closes its own handle; the page's spool is untouched
	// and still open for reading.
	if (fetching_image) {
		if (img_wr >= 0) { fs_close_handle(img_wr); img_wr = -1; }
		return true;
	}

	if (spool_wr >= 0) { fs_close_handle(spool_wr); spool_wr = -1; }

	spool_rd = fs_open_read(spool_path);
	if (spool_rd < 0) {
		fetch_failed("cannot re-open the spool for reading");
		return false;
	}

	spool_pos = 0;
	return true;

}

// -- HTTP callbacks ------------------------------------------------

static void on_headers(void *user, const http_response_t *r) {

	(void)user;

	last_res = *r;
	have_res = true;

	// The server's half of the bargain. It may close whatever we
	// asked for, and a response that is not self-delimiting cannot
	// be followed by anything either -- http.c decides both.
	conn_reusable = r->keep_alive;

	// A redirect's body is not worth spooling -- it is a courtesy
	// page nobody will see, and the next request is about to reuse
	// the same spool file.
	if (r->status >= 300 && r->status < 400 && r->has_location) return;

	snprintf(status, sizeof(status), "receiving %s...",
		r->content_type[0] ? r->content_type : "response");

	// A page for this window: shown as it arrives (prog_on, above).
	// Not a picture, a save, a page another app asked for, or a HEAD.
	if (!fetching_image && !dl_net && svc_active < 0 && !fetch_is_head && !sw_mode())
		prog_begin(!strcmp(r->charset, "iso-8859-1") ||
			!strcmp(r->charset, "windows-1252") ||
			!strcmp(r->charset, "latin1"));

}

// The page from here on is the one arriving, shown as it comes
// (prog_on): the head buffer empty, the page reset to read it.
// A fetch for this window's page: not a picture, a save, a page another
// app asked for, or a HEAD.
static bool prog_wanted(void) {
	return !fetching_image && !dl_net && svc_active < 0 && !fetch_is_head &&
		state == W_RECEIVING;
}

static void prog_begin(bool cp1252) {
	if (!prog_head) return;
	prog_on = true;
	prog_len = 0;
	prog_tried = 0;
	prog_drawn = z_uptime_ticks();
	page_reset(&pg);
	page_set_charset(&pg, cp1252 ? HTML_CS_CP1252 : HTML_CS_UTF8);
	page_set_size(&pg, 0, false);
	top.block = 0;
	top.sub = 0;
	sel_link = -1;
	hl_on = false;
	// links on it resolve against it from now on
	cur_url = fetch_url;
	url_format(&cur_url, cur_url_text, sizeof(cur_url_text), true);
}

static void on_body(void *user, const char *data, uint32_t len) {

	(void)user;

	// The ACTIVE handle, which for an image is img_wr.
	//
	// Testing spool_wr alone dropped every byte of an image: spool_wr
	// is -1 throughout an image fetch by design, so the spool file
	// was created, written to zero times, and decoded as "empty
	// file".
	if ((fetching_image ? img_wr : spool_wr) < 0 || len == 0) return;

	if (last_res.status >= 300 && last_res.status < 400 &&
		last_res.has_location) return;

	{
		uint32_t off = 0;

		while (off < len) {

			uint32_t take = SPOOL_BUF - spool_wlen;

			if (take > len - off) take = len - off;
			memcpy(spool_wbuf + spool_wlen, data + off, take);
			spool_wlen += take;
			off += take;

			if (spool_wlen == SPOOL_BUF && !spool_flush()) {
				fetch_failed("write to the spool failed -- card full?");
				return;
			}

		}
	}

	if (fetching_image) side_len += len;
	else spool_len += len;
	tm.body_bytes += len;

	if (prog_on && prog_len < PROG_HEAD) {
		uint32_t k = len < PROG_HEAD - prog_len ? len : PROG_HEAD - prog_len;
		memcpy(prog_head + prog_len, data, k);
		prog_len += k;
		page_set_size(&pg, prog_len, false);
	}

	// Repainting per chunk would be a repaint every 536 bytes. Once
	// every 16KB is often enough to show progress and rare enough not
	// to be the reason the transfer is slow.
	{
		uint32_t got = fetching_image ? side_len : spool_len;
		if ((got & 0x3FFF) < len) {
			snprintf(status, sizeof(status), "%s... %lu KB",
				dl_net ? "saving" : "receiving", (unsigned long)(got / 1024));
			draw_bar();
		}
	}

}

// -- transport -----------------------------------------------------

static void sock_disconnect(void) {
#if WEB_TLS
	hs_stop();
	if (tls_in_use() && sock_open && tls_established(&tls)) tls_close(&tls);
	tls_req_sent = false;
#endif
	if (sock_open) {
		z_port_close(&sock);
		sock_open = false;
	}
	memset(&sock, 0, sizeof(sock));
}

static void fetch_failed(const char *why) {

	dns_tag = 0;			// an answer still to come is not wanted

	// A page shown as it arrived, stopped or cut off: what came stays,
	// read from the spool from now on, and indexed to its end. The bar
	// says why it ended.
	if (prog_on && !fetching_image && prog_len > 0) {
		sock_disconnect();
		local_close();
		prog_on = false;
		spool_flush();
		if (spool_wr >= 0) { fs_close_handle(spool_wr); spool_wr = -1; }
		spool_rd = fs_open_read(spool_path);
		spool_pos = 0;
		page_set_size(&pg, spool_rd >= 0 ? spool_len : 0, true);
		state = W_INDEXING;
		snprintf(status, sizeof(status), "%s (the page so far)", why);
		printf("web: fetch ended early: %s, %lu bytes shown\n", why, (unsigned long)spool_len);
		repaint();
		return;
	}
	prog_on = false;

	sock_disconnect();
	// Not for an image or a save: the page's spool is still open for
	// reading, and closing it here blanked the page whenever a picture
	// could not be fetched.
	if (!fetching_image) spool_close();
	local_close();

	// An image that failed leaves the PAGE alone -- it is still
	// there, still readable, and the reader only asked for a
	// picture. The box says what went wrong; the document does not
	// become an error screen because one image was unreachable.
	if (fetching_image && dl_net) {
		save_abandon(why);
		return;
	}

	if (fetching_image) {
		fetching_image = false;
		img_loading = false;
		if (img_wr >= 0) { fs_close_handle(img_wr); img_wr = -1; }
		if (!img_status[0])
			snprintf(img_status, sizeof(img_status), "%s", why);
		state = W_READY;
		printf("web: image fetch failed: %s\n", why);
		repaint_all();
		return;
	}

	state = W_ERROR;
	snprintf(status, sizeof(status), "%s", why);

	// On the console as well. The window shows only the LAST failure,
	// and a run of retries where each one fails differently is
	// exactly the case where that is not enough to work from.
	printf("web: fetch failed: %s\n", why);

	// What this side actually received, to sit next to net's
	// "relayed" figure.
	//
	// If the two agree, no message was lost and the corruption is in
	// ordering or in this app's handling; if web's total is short,
	// bytes went missing between the two processes. Those are
	// different bugs and the error text cannot tell them apart.
	if (port_msgs)
		printf("web: received %lu msgs, %lu bytes on this connection\n",
			(unsigned long)port_msgs, (unsigned long)port_bytes);

	// A queued service request fails with the same message its own
	// client can act on.
	if (svc_active >= 0) {
		svc_req_t *q = &svc_q[svc_active];
		z_obj_t reply = z_obj_map(2);
		z_map_set(&reply, "ok", z_obj_uint32(0));
		z_map_set(&reply, "error", z_obj_str(why));
		z_msg_new_send(q->pid, Z_WEB_FETCH_REPLY, q->tag, reply);
		q->used = false;
		svc_active = -1;
	}

	repaint();

}

// Sends the request once the socket is up.
static void send_request(void) {

	static char req[2048];
	uint32_t n;

	if (sw_mode()) {
		n = sw_request(&fetch_url, req, sizeof(req));
		if (n == 0) { fetch_failed("that URL is too long to request"); return; }
		printf("web: %s request %.*s\n",
			fetch_url.scheme == URL_SCHEME_GEMINI ? "gemini" : "gopher",
			(int)(n - 2), req);
		snprintf(conn_host, sizeof(conn_host), "%s", fetch_url.host);
		conn_port = url_port(&fetch_url);
		conn_secure = (fetch_url.scheme == URL_SCHEME_GEMINI);
		conn_reusable = false;		// both protocols close after one response
		sw_rx = 0;
		sw_limit_hit = false;
		sw_header_logged = false;
		memset(&last_res, 0, sizeof(last_res));
		last_res.status = 200;
		have_res = true;
		// A save wants the bytes as sent, not the HTML they become:
		// sw_recv() writes them itself and the converter's output is
		// thrown away (it still reads Gemini's header line).
		sw_begin(&swc, &fetch_url, dl_net ? sw_discard : sw_out, NULL);
		if (!transport_send((const uint8_t *)req, n)) {
			fetch_failed("could not send the request");
			return;
		}
		state = W_RECEIVING;
		snprintf(status, sizeof(status), "requesting %s...", fetch_url.host);
		repaint();
		return;
	}

	n = http_build_request(req, sizeof(req),
		fetch_is_head ? "HEAD" : "GET", &fetch_url, NULL, true, true);

	if (n == 0) { fetch_failed("could not build the request"); return; }

	{
		char target[URL_PATH_MAX * 2];
		url_request_target(&fetch_url, target, sizeof(target));
		printf("web: req %s %s host=%s\n",
			fetch_is_head ? "HEAD" : "GET", target, fetch_url.host);
	}

	// The origin this socket now belongs to. Recorded here rather
	// than at connect time so it covers the reuse path too.
	snprintf(conn_host, sizeof(conn_host), "%s", fetch_url.host);
	conn_port = url_port(&fetch_url);
	conn_secure = (fetch_url.scheme == URL_SCHEME_HTTPS);
	conn_reusable = false;			// until the response says otherwise

	http_init(&http, fetch_is_head, on_headers, on_body, NULL);
	http_set_inflate(&http, inflate_window);
	have_res = false;

	if (!transport_send((const uint8_t *)req, n)) {
		fetch_failed("could not send the request");
		return;
	}

	state = W_RECEIVING;
	snprintf(status, sizeof(status), "requesting %s...", fetch_url.host);
	repaint();

}

// The response is complete. Either follow a redirect or hand over
// what arrived.
static void response_done(void) {

	sock_disconnect();

	if (!have_res) { fetch_failed("no response"); return; }

	// Gopher and Gemini: finish the conversion, then express the
	// outcome in the HTTP terms the rest of this function works in --
	// a success is text/html in the spool, a Gemini redirect is a 3xx
	// with a Location, so the redirect limit and loop check below
	// apply to it unchanged.
	if (sw_mode() && (!fetching_image || dl_net)) {

		char msg[SW_META_MAX + 64];

		// A save is all of it or nothing.
		if (dl_net && sw_limit_hit) {
			fetch_failed("it is longer than 4 MB");
			return;
		}

		// Cut short at SW_MAX_BYTES: say so, at the end of what arrived.
		if (sw_limit_hit) {
			static const char note[] = "\n<hr><p>[This page was longer "
				"than 4 MB. Only the first 4 MB were loaded.]</p>\n";
			if (swc.pre) sw_out(NULL, "</pre>", 6);
			sw_out(NULL, note, sizeof(note) - 1);
			swc.pre = false;
		}

		sw_end(&swc);
		printf("web: %s: %lu bytes received, %lu written to the spool\n",
			swc.gemini ? "gemini" : "gopher",
			(unsigned long)sw_rx, (unsigned long)spool_len);

		if (swc.gemini) {
			switch (sw_status_class(&swc)) {
			case 1:
				if (dl_net) {
					fetch_failed("the capsule asks for input -- open it first");
					return;
				}
				sock_disconnect();
				spool_close();
				ask_in_bar(&fetch_url, swc.meta[0] ? swc.meta : "input requested");
				return;
			case 2:
				break;
			case 3:
				// A truncated URL is a different URL (url.h): refuse
				// one that does not fit rather than follow half of it.
				if (strlen(swc.meta) >= sizeof(last_res.location)) {
					fetch_failed("the capsule redirected to a URL too long to follow");
					return;
				}
				last_res.status = 302;
				memcpy(last_res.location, swc.meta, strlen(swc.meta) + 1);
				last_res.has_location = true;
				break;
			case 6:
				fetch_failed("this capsule wants a client certificate, "
					"which this browser does not have");
				return;
			case 0:
				fetch_failed("that is not a Gemini response");
				return;
			default:
				snprintf(msg, sizeof(msg), "gemini %d: %s", swc.status,
					swc.meta[0] ? swc.meta : "failed");
				fetch_failed(msg);
				return;
			}
			if (!dl_net && sw_status_class(&swc) == 2 &&
				swc.body == SW_BODY_DISCARD) {
				snprintf(msg, sizeof(msg), "cannot show %s", swc.meta);
				fetch_failed(msg);
				return;
			}
#if WEB_TLS
			if (pin_was_new)
				printf("web: gemini: first visit to %s, its key is now pinned\n",
					fetch_url.host);
#endif
		} else if (!dl_net && swc.body == SW_BODY_DISCARD) {
			snprintf(msg, sizeof(msg), "gopher items of type '%c' cannot "
				"be shown here", swc.gopher_type);
			fetch_failed(msg);
			return;
		}

		snprintf(last_res.content_type, sizeof(last_res.content_type), "text/html");
		snprintf(last_res.charset, sizeof(last_res.charset), "utf-8");

	}

	printf("web: http %u\n", (unsigned)last_res.status);
	if (last_res.has_location)
		printf("web: loc %s\n", last_res.location);

	// -- redirects --
	if (last_res.status >= 300 && last_res.status < 400 &&
		last_res.has_location) {

		url_t dest;

		if (++redirects > MAX_REDIRECTS) {
			fetch_failed("too many redirects");
			return;
		}

		if (!url_resolve_str(&fetch_url, last_res.location, &dest)) {
			fetch_failed("redirect to an unparseable URL");
			return;
		}

		{
			char dbuf[URL_MAX];
			url_format(&dest, dbuf, sizeof(dbuf), false);
			printf("web: dest %s\n", dbuf);
		}

		// A redirect to where we already are is a loop, and it will
		// never resolve itself. Catching it here names the problem;
		// letting the counter run to eight reports "too many
		// redirects" after eight full TLS handshakes and says
		// nothing about why.
		if (url_same_origin(&dest, &fetch_url) &&
			!strcmp(dest.path, fetch_url.path) &&
			dest.has_query == fetch_url.has_query &&
			!strcmp(dest.query, fetch_url.query)) {
			fetch_failed("the server redirected this page to itself");
			return;
		}

		// An https page must never be redirected down to http. The
		// user asked for a secure connection and the answer to "the
		// server would rather you did not have one" is no.
		if (fetch_url.scheme == URL_SCHEME_HTTPS &&
			dest.scheme != URL_SCHEME_HTTPS) {
			fetch_failed("refused a redirect from https to http");
			return;
		}

		fetch_url = dest;
		// An image or a save is not where the reader is: the bar keeps
		// the page's address.
		if (!fetching_image)
			url_format(&fetch_url, cur_url_text, sizeof(cur_url_text), true);
		snprintf(status, sizeof(status), "redirected to %s",
			fetching_image ? fetch_url.host : cur_url_text);
		repaint();
		from_redirect = true;
		start_fetch(&fetch_url, false);
		return;

	}

	tm.t_body = web_ms() - tm.t_fetch - tm.t_dns - tm.t_connect - tm.t_ready;

	// A save of an error page is not a save.
	if (dl_net && fetching_image &&
		(last_res.status < 200 || last_res.status >= 300)) {
		char msg[48];
		snprintf(msg, sizeof(msg), "the server answered %u",
			(unsigned)last_res.status);
		fetch_failed(msg);
		return;
	}

	if (!spool_finish()) return;

	if (fetching_image && dl_net) {
		fetching_image = false;
		state = W_READY;
		save_commit();
		return;
	}

	// An image finishes here: decode it into the placeholder box and
	// repaint. The page's URL, index and scroll position are all
	// untouched, which is the whole point of doing it this way.
	if (fetching_image) {

		int bw, bh;

		fetching_image = false;
		img_loading = false;
		state = W_READY;

		img_fd = fs_open_read(img_spool_path);

		img_box_size(img_block, &bw, &bh);
		switch (img_decode_spooled(bw, bh)) {
		case IMG_DEC_STARTED:
			// Decoded from the main loop (img_pump()); the box keeps
			// its caption meanwhile and the bar shows how far.
			img_progress();
			return;
		case IMG_DEC_DONE:
			img_have = true;
			break;
		default:
			img_have = false;
			break;
		}

		// The box now follows the picture, so there is no leftover
		// between the image and the text below it.
		if (img_have) {
			cfg.img_src = img_src;
			cfg.img_dw = img_w;
			cfg.img_dh = img_h;
		}

		if (img_fd >= 0) { fs_close_handle(img_fd); img_fd = -1; }
		fs_unlink(img_spool_path);

		if (!img_have && !img_status[0])
			snprintf(img_status, sizeof(img_status), "could not decode");

		// The body, explicitly: this is the moment the page changes.
		repaint_all();
		return;

	}

	cur_url = fetch_url;
	url_format(&cur_url, cur_url_text, sizeof(cur_url_text), true);

	// A service request wants the headers and a handle, not a render.
	if (svc_active >= 0) {

		svc_req_t *q = &svc_q[svc_active];
		z_obj_t reply = z_obj_map(7);

		q->handle = svc_next_handle++;

		z_map_set(&reply, "ok", z_obj_uint32(1));
		z_map_set(&reply, "status", z_obj_uint32(last_res.status));
		z_map_set(&reply, "content_type", z_obj_str(last_res.content_type));
		z_map_set(&reply, "charset", z_obj_str(last_res.charset));
		z_map_set(&reply, "length", z_obj_uint32(spool_len));
		z_map_set(&reply, "url", z_obj_str(cur_url_text));
		z_map_set(&reply, "handle", z_obj_uint32(q->handle));
		z_msg_new_send(q->pid, Z_WEB_FETCH_REPLY, q->tag, reply);

		state = W_READY;
		snprintf(status, sizeof(status), "served %lu bytes to pid %lu",
			(unsigned long)spool_len, (unsigned long)q->pid);
		repaint();
		return;

	}

	// -- our own page --

	if (prog_on) {
		// Shown as it arrived: the index goes on from where it got to,
		// now through the spool -- whose start is the same bytes. Where
		// the reader has scrolled to stays.
		prog_on = false;
		page_set_size(&pg, spool_len, true);
	} else {
		page_reset(&pg);
		page_set_charset(&pg,
			(!strcmp(last_res.charset, "iso-8859-1") ||
			 !strcmp(last_res.charset, "windows-1252") ||
			 !strcmp(last_res.charset, "latin1"))
				? HTML_CS_CP1252 : HTML_CS_UTF8);
		page_set_size(&pg, spool_len, true);

		top.block = 0;
		top.sub = 0;
		sel_link = -1;
	}

	state = W_INDEXING;
	snprintf(status, sizeof(status), "reading %lu bytes...",
		(unsigned long)spool_len);
	repaint();

}

// -- decoding it, a slice at a time ---------------------------------
//
// The fetch has finished and the picture is in its spool; the main loop
// calls img_pump() whenever no message is waiting (docs/responsive.md).

// "picture 40% -- Esc stops" in the bar, in tens.
static void img_progress(void) {
	int pct = imgdec_permille(&idec) / 100;
	if (pct == img_shown_pct) return;
	img_shown_pct = pct;
	snprintf(bar_note, sizeof(bar_note), "picture %d%% -- Esc stops", pct * 10);
	draw_bar();
}

// It is over, one way or another: the picture into its box, or the box
// says why not. The spool is closed and gone by now.
static void img_decoded(int st) {

	const z_imgjob_t *j = &idec.job;

	if (!strncmp(bar_note, "picture ", 8)) bar_note[0] = 0;

	if (st == Z_IMGJOB_DONE) {

		img_w = j->w < img_box_w ? j->w : img_box_w;
		img_h = j->h < img_box_h ? j->h : img_box_h;
		img_have = img_w > 0 && img_h > 0;
		img_status[0] = 0;

		if (j->err != Z_IMG_OK)
			printf("web: image cut short: %s\n", z_img_strerror(j->err));

		// The BOX is printed too. Without it a scaled-down image is a
		// mystery: the only thing that decides the scale is whether the
		// source fits the box (zimg.c's fit_scale()), so the box is the
		// number that explains the result.
		printf("web: image %s -> %dx%d box %dx%d%s\n",
			z_img_fmt_name(j->fmt), img_w, img_h, img_box_w, img_box_h,
			j->ordered ? ", ordered dither" : "");

	} else {

		img_have = false;
		if (st == Z_IMGJOB_STOPPED)
			snprintf(img_status, sizeof(img_status), "stopped -- click to load");
		else if (j->err == Z_IMGJOB_E_MEM)
			snprintf(img_status, sizeof(img_status), "no memory for it");
		else if (j->err == Z_IMGJOB_E_OPEN)
			snprintf(img_status, sizeof(img_status), "cannot read the image spool");
		else
			snprintf(img_status, sizeof(img_status), "%s", z_img_strerror(j->err));

	}

	// The box now follows the picture, so there is no leftover
	// between the image and the text below it.
	if (img_have) {
		cfg.img_src = img_src;
		cfg.img_dw = img_w;
		cfg.img_dh = img_h;
	}

	// The body, explicitly: this is the moment the page changes.
	repaint_all();

}

static void img_pump(void) {
	int st = imgdec_step(&idec, Z_TICK_HZ / 50);
	if (st == Z_IMGJOB_RUNNING) img_progress();
	else img_decoded(st);
}

// Esc or Stop: the picture stops at once and the page stays.
static void img_decode_stop(void) {
	if (!imgdec_busy(&idec)) return;
	imgdec_stop(&idec);
	printf("web: image decode stopped\n");
	img_decoded(Z_IMGJOB_STOPPED);
}

// -- loading an image in place -------------------------------------
//
// The page stays exactly as it is: the image goes to its OWN spool
// file and is decoded into img_bits, and only the placeholder box
// changes.
//
// This reuses start_fetch() rather than running a second fetch path
// beside it. Everything that is hard -- DNS, TLS, redirects, keep
// alive, the receive loop -- is the same, and the only differences
// are where the bytes land and what happens when they stop. A
// parallel path would have been a second place for every one of those
// bugs to live.
//
// It also inherits connection reuse, so clicking an image on the page
// you just loaded usually costs no handshake at all.
static void load_image(uint32_t block, const html_line_t *l) {

	url_t dest;

	if (state == W_RECEIVING || state == W_IMG) return;	// one at a time
	if (imgdec_busy(&idec) && block == img_block) return;	// on its way

	if (!l->nlinks) {
		snprintf(img_status, sizeof(img_status), "this image has no address");
		img_block = block;
		repaint();
		return;
	}

	if (!url_resolve_str(&cur_url, l->links[0], &dest)) {
		snprintf(img_status, sizeof(img_status), "bad image address");
		img_block = block;
		repaint();
		return;
	}

	// Set before anything blocks, so the box says what is happening
	// rather than sitting inert through a lookup and a fetch.
	img_forget();
	img_loading = true;
	img_block = block;
	snprintf(img_src, sizeof(img_src), "%s", l->links[0]);
	snprintf(img_status, sizeof(img_status), "Loading image...");

	// Before fetching_image is set, so the body is drawn once with
	// the caption in it. Everything after this leaves the page alone.
	repaint_all();

	// Tells spool_begin(), repaint() and the completion path that
	// this fetch is an image. The page's own URL, index and pixels
	// are all left untouched.
	fetching_image = true;

	start_fetch(&dest, false);

}

// -- local files ---------------------------------------------------
//
// file: URLs, and absolute paths typed into the bar (go_to_text()).
// The file is copied into the spool by local_pump(), LOCAL_CHUNK bytes
// per pass of the main loop, so the window keeps answering wm and
// Stop works while a large file is read; then response_done() takes
// it as a 200 text/html response. Copying rather than indexing the
// file where it lies keeps one path for everything after the fetch:
// a page on the card, its images and its links are handled by the
// same code as a page from the network.

#define LOCAL_CHUNK 4096

static int32_t local_fd = -1;

static void local_close(void) {
	if (local_fd >= 0) { fs_close_handle(local_fd); local_fd = -1; }
}

static int hexval(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// The path of a file: URL, %XX decoded: a link to "my%20page.html"
// names the file "my page.html".
static void local_path(const url_t *u, char *out, uint32_t cap) {
	uint32_t o = 0;
	for (const char *p = u->path; *p && o + 1 < cap; p++) {
		int hi, lo;
		if (p[0] == '%' && (hi = hexval(p[1])) >= 0 && (lo = hexval(p[2])) >= 0) {
			out[o++] = (char)(hi * 16 + lo);
			p += 2;
		} else
			out[o++] = *p;
	}
	out[o] = 0;
}

static void local_begin(void) {

	char path[URL_PATH_MAX];

	local_close();
	local_path(&fetch_url, path, sizeof(path));
	local_fd = fs_open_read(path);
	if (local_fd < 0) {
		char msg[URL_PATH_MAX + 32];
		snprintf(msg, sizeof(msg), "cannot open %s", path);
		fetch_failed(msg);
		return;
	}
	if (!spool_begin()) { local_close(); return; }

	memset(&last_res, 0, sizeof(last_res));
	last_res.status = 200;
	snprintf(last_res.content_type, sizeof(last_res.content_type), "text/html");
	have_res = true;
	conn_reusable = false;

	state = W_RECEIVING;
	snprintf(status, sizeof(status), "reading %s...", path);
	draw_bar();

}

// One chunk; at the end of the file, the response is complete.
static void local_pump(void) {

	static char chunk[LOCAL_CHUNK];

	int32_t n = fs_read_chunk(local_fd, chunk, LOCAL_CHUNK);
	if (n < 0) {
		local_close();
		fetch_failed("read failed");
		return;
	}
	if (n > 0) {
		// A short read is not the end: only 0 is. The next chunk
		// comes on the next pass.
		on_body(NULL, chunk, (uint32_t)n);
		return;
	}
	local_close();
	response_done();

}

static void dns_resolved(uint32_t ip);

// What a message is to the name being resolved, if one is.
static void dns_answer(const z_msg_t *msg) {
	uint32_t ip;
	char err[64];
	int r;
	if (!dns_tag || state != W_RESOLVING) return;
	r = z_dns_reply(msg, dns_tag, &ip, err, sizeof(err));
	if (r < 0) return;
	if (r == 1) { dns_resolved(ip); return; }
	{
		char why[96];
		dns_tag = 0;
		snprintf(why, sizeof(why), "could not resolve that host: %s", err);
		fetch_failed(why);
	}
}

static void start_fetch(const url_t *u, bool push_history) {

	uint32_t ip;
	bool bm_page = is_bm_url(u);	// about:bookmarks, made here

	// A page still arriving is let go: this is another load.
	prog_on = false;

	if (!bm_page && !url_is_network(u) && u->scheme != URL_SCHEME_FILE) {
		if (u->scheme == URL_SCHEME_OTHER) {
			char msg[160];
			snprintf(msg, sizeof(msg), "cannot follow a %s: link",
				u->scheme_text);
			fetch_failed(msg);
		} else {
			fetch_failed("not a http://, https://, gopher:// or gemini:// URL");
		}
		return;
	}

#if !WEB_TLS
	if (u->scheme == URL_SCHEME_HTTPS) {

		char msg[URL_MAX + 128];
		char where[URL_MAX];

		url_format(u, where, sizeof(where), false);

		// Two different situations, and saying the same thing for
		// both is actively misleading.
		//
		// Asking for an https URL and being told this build has no
		// TLS is a complete explanation. Asking for an HTTP URL and
		// being told the same thing is not: nothing the person did
		// mentioned https, and the sentence reads as though the
		// browser refused their request rather than the server's
		// redirect. Almost every site on the web now answers port 80
		// with exactly this redirect, so the misleading half is the
		// COMMON case, not the rare one.
		if (from_redirect)
			snprintf(msg, sizeof(msg),
				"the site redirected to %s -- https needs TLS, which "
				"this build does not have", where);
		else
			snprintf(msg, sizeof(msg),
				"https needs TLS, which this build does not have");

		fetch_failed(msg);
		return;

	}
#endif

	// A Gopher search item is asked for its terms before anything is
	// fetched: without them the server has nothing to answer.
	if (u->scheme == URL_SCHEME_GOPHER && sw_gopher_type(u) == '7' &&
		!u->has_query) {
		ask_in_bar(u, "search: type the terms after the ? and press Enter");
		return;
	}

	if (u->scheme != URL_SCHEME_FILE && !bm_page &&
		!net_pid && !z_pid_lookup("net0", &net_pid)) {
		fetch_failed("net is not running -- try `run net`");
		return;
	}

	fetch_url = *u;

	// A new page: what was said, found or highlighted on the old one
	// means nothing now.
	if (!fetching_image) {
		if (dl_on && !dl_net) save_abandon("another page was opened");
		bar_note[0] = 0;
		hl_on = false;
		find_running = false;
		if (fnd.result == FIND_FOUND) fnd.result = FIND_IDLE;
	}

	// An image fetch does not change where the reader is. Writing the
	// image's address here put it in the URL bar, which said the
	// browser had navigated to the picture -- and after the fetch the
	// page it belonged to was gone from the bar as well as the
	// screen.
	if (!fetching_image)
		url_format(&fetch_url, cur_url_text, sizeof(cur_url_text), true);


	if (push_history) {
		redirects = 0;
		from_redirect = false;
		if (hist_at + 1 < HIST_MAX) {
			hist_at++;
			hist_n = hist_at + 1;
			snprintf(hist[hist_at], URL_MAX, "%s", cur_url_text);
		}
	}

	if (port_msgs)
		printf("web: prev conn: %lu msgs, %lu bytes\n",
			(unsigned long)port_msgs, (unsigned long)port_bytes);
	port_msgs = 0;
	port_bytes = 0;

	// An image is never a redirect continuation. The flag is page
	// state and left set from the last navigation, which made the
	// console call an image fetch "(redirect)".
	if (fetching_image) from_redirect = false;

	if (fetching_image) {
		char where[URL_MAX];
		url_format(&fetch_url, where, sizeof(where), true);
		printf("web: %s fetch %s\n", dl_net ? "save" : "image", where);
	} else
	printf("web: fetch %s%s\n", cur_url_text,
		from_redirect ? " (redirect)" : "");

	memset(&tm, 0, sizeof(tm));
	tm.t_fetch = web_ms();

	// Reset the HTTP parser HERE, at the start of the fetch, not in
	// send_request().
	//
	// send_request() is only reached once a TLS handshake completes,
	// so between connections the context kept whatever state the LAST
	// response left it in -- ST_DONE. The first byte to arrive on the
	// next connection then found http_done() already true, and
	// response_done() ran against the previous response's headers.
	//
	// The visible result was a page that appeared to redirect to
	// itself: the 301 and the Location being acted on were connection
	// one's, replayed against connection two's URL.
	http_init(&http, false, on_headers, on_body, NULL);
	have_res = false;

	// A local file is read into the spool like a response body, a
	// chunk per pass of the main loop, and then goes through
	// response_done() like one -- so indexing, links, images and the
	// history behave exactly as for a page from the network.
	if (fetch_url.scheme == URL_SCHEME_FILE) {
		if (!fetching_image) img_forget();
		local_begin();
		return;
	}

	if (bm_page) {
		img_forget();
		bookmarks_begin();
		return;
	}

	// Reuse the open connection when this fetch is to the same
	// origin and the last response left it usable.
	//
	// Everything below -- teardown, DNS, connect, handshake -- is
	// skipped, and the request goes out on the socket that is
	// already up.
	if (!fetch_retrying && conn_matches(&fetch_url)) {

		printf("web: reusing connection to %s\n", fetch_url.host);

		if (!spool_begin()) return;

		fetch_reused = true;
		conn_idle_deadline = 0;
		state = W_RECEIVING;
		tm.t_dns = 0;
		tm.t_connect = 0;
		tm.t_ready = 0;
		send_request();
		return;

	}

	fetch_reused = false;
	fetch_retrying = false;

	// A block number means nothing once a different document is
	// loaded, so a held image would reappear over an unrelated
	// paragraph. Not cleared for an image fetch, which is not a new
	// document.
	if (!fetching_image) img_forget();

	sock_disconnect();
	conn_forget();

	// Anything still coming from the connection just torn down is
	// acked and dropped by the Z_PORT_DATA handler (its conn_id is not
	// the new one's). This used to drain the mailbox here, because the
	// name lookup below blocked; it no longer does, and the drain threw
	// away keys and clicks -- Escape among them.

	state = W_RESOLVING;
	snprintf(status, sizeof(status), "resolving %s...", fetch_url.host);
	repaint();

	// The name is asked for and the answer handled when it arrives
	// (dispatch(), dns_answer()): the main loop keeps reading messages
	// meanwhile, so Stop and Escape work and the window repaints. It
	// used to be z_resolve_host(), which waited up to five seconds and
	// threw away every message that came in while it did -- keys,
	// clicks and wm's redraw requests among them.
	tm.t_dns = web_ms();

	if (z_parse_ipv4(fetch_url.host, &ip)) { dns_resolved(ip); return; }

	{
		char err[64];
		dns_tag = z_dns_ask(fetch_url.host, err, sizeof(err));
		if (!dns_tag) { fetch_failed(err); return; }
		dns_deadline = z_uptime_ticks() + DNS_WAIT_TICKS;
	}

}

// The host's address is known: on to the connection.
static void dns_resolved(uint32_t ip) {

	z_obj_t arg;

	dns_tag = 0;
	tm.t_dns = web_ms() - tm.t_dns;

	if (!spool_begin()) return;

	state = W_CONNECTING;
	snprintf(status, sizeof(status), "connecting to %s...", fetch_url.host);
	repaint();

	// The port handshake is done BY HAND rather than through
	// z_port_connect_arg_timeout(), which blocks until net answers.
	// net does not answer until a real TCP handshake resolves, and
	// that is up to tcp.c's whole retry budget (~31.5s). Blocking
	// that long means no repaints and wm reporting a missed redraw
	// ack -- exactly the bug term's connect path had to grow a custom
	// message pump to avoid. Sending the CONNECT and handling
	// CONNECTED/REFUSED in the main loop avoids needing one.
	arg = z_obj_map(2);
	z_map_set(&arg, "ip", z_obj_uint32(ip));
	z_map_set(&arg, "port", z_obj_uint32(url_port(&fetch_url)));
	z_msg_new_send(net_pid, Z_PORT_CONNECT, 0, arg);

}

// -- navigation ----------------------------------------------------

static void ask_in_bar(const url_t *u, const char *question) {

	url_t q = *u;
	char where[URL_MAX];

	q.has_query = false;
	q.query[0] = 0;
	q.fragment[0] = 0;
	url_format(&q, where, sizeof(where) - 1, false);
	strcat(where, "?");

	state = W_READY;
	url_focus = true;
	z_edit_set(&url_edit, where);
	snprintf(status, sizeof(status), "%s", question);
	repaint();

}

static void go_to_text(const char *text) {

	url_t u;
	char buf[URL_MAX];

	// A bare "example.com" is what a person types. Treat anything
	// with no scheme and no leading slash as a hostname rather than
	// as a relative path, which is what every browser does and is the
	// difference between the URL bar being usable and not.
	if (!strstr(text, "://") && text[0] != '/' && !strchr(text, ' ') &&
		strncmp(text, "about:", 6)) {
		snprintf(buf, sizeof(buf), "http://%s", text);
		text = buf;
	}

	// An absolute path is a file on this machine: what the file
	// browser hands over for a double-clicked .html, and what a person
	// types to look at one (docs/web_app.md, "Local files").
	if (text[0] == '/') {
		size_t n = strlen(text);
		if (n + 8 > sizeof(buf)) {
			fetch_failed("that path is too long");
			return;
		}
		memcpy(buf, "file://", 7);
		memcpy(buf + 7, text, n + 1);
		text = buf;
	}

	if (!url_parse(text, &u) ||
		(!url_is_network(&u) && u.scheme != URL_SCHEME_FILE &&
		 !is_bm_url(&u))) {
		fetch_failed("that is not a URL this browser can open");
		return;
	}

	start_fetch(&u, true);

}

static void load_image(uint32_t block, const html_line_t *l);

// One block, for following or saving a link. Shared: each is 6KB.
static html_line_t link_line;

// A link on the current page, as a URL. The bookmarks page has no base
// to resolve against (about: is not hierarchical), and every link on
// it is absolute anyway.
static bool resolve_href(const char *href, url_t *dest) {
	if (cur_url.scheme == URL_SCHEME_OTHER)
		return url_parse(href, dest) && dest->scheme != URL_SCHEME_NONE;
	return url_resolve_str(&cur_url, href, dest);
}

static void follow_link(uint32_t block, uint8_t idx) {

	html_line_t *lp = &link_line;
	url_t dest;

	if (page_fetch(&pg, block, 1, lp) != 1) return;
	if (idx >= lp->nlinks) return;

	// An image box is clickable like a link, but clicking it loads
	// the picture in place rather than navigating away from the page
	// it illustrates.
	if (lp->kind == HTML_IMAGE) { load_image(block, lp); return; }

	if (!resolve_href(lp->links[idx], &dest)) {
		fetch_failed("that link is not a URL this browser can parse");
		return;
	}

	// A link to the same page with only a fragment is a jump, not a
	// fetch. Without this, clicking a table-of-contents entry
	// re-downloads the article.
	if (url_same_origin(&dest, &cur_url) &&
		!strcmp(dest.path, cur_url.path) &&
		dest.has_query == cur_url.has_query &&
		!strcmp(dest.query, cur_url.query)) {
		// No anchor index yet -- Phase 4. Go to the top, which is at
		// least honest about not knowing where the anchor is.
		scroll_to_top();
		return;
	}

	start_fetch(&dest, true);

}

static void go_back(void) {
	if (hist_at <= 0) return;
	hist_at--;
	{
		url_t u;
		if (url_parse(hist[hist_at], &u)) start_fetch(&u, false);
	}
}

static void go_forward(void) {
	if (hist_at + 1 >= hist_n) return;
	hist_at++;
	{
		url_t u;
		if (url_parse(hist[hist_at], &u)) start_fetch(&u, false);
	}
}

// -- the fetch service ---------------------------------------------

static void svc_start_next(void) {

	int i;

	// Not while a page is being saved: a fetch rewrites the spool the
	// save is reading.
	if (svc_active >= 0 || state == W_RESOLVING || state == W_CONNECTING ||
		state == W_RECEIVING || dl_on) return;

	for (i = 0; i < SVC_QUEUE; i++) {
		if (svc_q[i].used && svc_q[i].handle == 0) {
			url_t u;
			svc_active = i;
			if (!url_parse(svc_q[i].url, &u)) {
				fetch_failed("unparseable URL");
				return;
			}
			redirects = 0;
			fetch_is_head = svc_q[i].head;
			start_fetch(&u, false);
			return;
		}
	}

}

static void handle_web_fetch(const z_msg_t *msg) {

	z_obj_t *o;
	int slot = -1;

	for (int i = 0; i < SVC_QUEUE; i++)
		if (!svc_q[i].used) { slot = i; break; }

	if (slot < 0) {
		z_obj_t reply = z_obj_map(2);
		z_map_set(&reply, "ok", z_obj_uint32(0));
		z_map_set(&reply, "error", z_obj_str("web: fetch queue is full"));
		z_msg_new_send(msg->from, Z_WEB_FETCH_REPLY, msg->tag, reply);
		return;
	}

	if (msg->obj.type != Z_MAP ||
		!(o = z_map_find((z_obj_t *)&msg->obj, "url")) ||
		o->type != Z_STR || !o->val.str) {
		z_obj_t reply = z_obj_map(2);
		z_map_set(&reply, "ok", z_obj_uint32(0));
		z_map_set(&reply, "error", z_obj_str("web: fetch needs a url string"));
		z_msg_new_send(msg->from, Z_WEB_FETCH_REPLY, msg->tag, reply);
		return;
	}

	memset(&svc_q[slot], 0, sizeof(svc_q[slot]));
	svc_q[slot].used = true;
	svc_q[slot].pid = msg->from;
	svc_q[slot].tag = msg->tag;
	snprintf(svc_q[slot].url, URL_MAX, "%s", o->val.str);

	o = z_map_find((z_obj_t *)&msg->obj, "method");
	if (o && o->type == Z_STR && o->val.str &&
		(!strcmp(o->val.str, "HEAD") || !strcmp(o->val.str, "head")))
		svc_q[slot].head = true;

	svc_start_next();

}

static void handle_web_cancel(const z_msg_t *msg) {

	uint32_t h;

	if (msg->obj.type != Z_UINT32) return;
	h = msg->obj.val.uint32;

	for (int i = 0; i < SVC_QUEUE; i++) {
		if (svc_q[i].used && svc_q[i].handle == h &&
			svc_q[i].pid == msg->from) {
			if (svc_active == i) {
				sock_disconnect();
				svc_active = -1;
				state = W_IDLE;
			}
			svc_q[i].used = false;
		}
	}

	if (svc_streaming && svc_stream_handle == h) {
		zstream_producer_close(&svc_stream);
		svc_streaming = false;
	}

}

static void handle_stream_open(z_msg_t *msg) {

	z_obj_t *o;
	uint32_t h;
	int i, found = -1;

	if (svc_streaming) {
		zstream_reject(msg->from, msg->tag, "web: a body stream is already open");
		return;
	}

	if (msg->obj.type != Z_MAP ||
		!(o = z_map_find(&msg->obj, "handle")) || o->type != Z_UINT32) {
		zstream_reject(msg->from, msg->tag, "web: open needs {handle}");
		return;
	}

	h = o->val.uint32;

	for (i = 0; i < SVC_QUEUE; i++)
		if (svc_q[i].used && svc_q[i].handle == h && svc_q[i].pid == msg->from)
			found = i;

	// A stale handle is rejected rather than silently serving
	// whatever happens to be in the spool -- which by then is a
	// different page.
	if (found < 0 || spool_rd < 0) {
		zstream_reject(msg->from, msg->tag, "web: unknown or expired handle");
		return;
	}

	zstream_accept(&svc_stream, msg->from, msg->tag);
	svc_streaming = true;
	svc_stream_off = 0;
	svc_stream_handle = h;

}

// One chunk per call, driven from the idle path so that serving a
// large body does not stop this process reading messages.
static void svc_stream_pump(void) {

	static char buf[ZSTREAM_CHUNK_SIZE_DEFAULT];
	uint32_t n;

	if (!svc_streaming) return;

	if (svc_stream_off >= spool_len) {
		zstream_send_eof(&svc_stream);
		svc_streaming = false;
		return;
	}

	n = spool_read(NULL, svc_stream_off, buf, sizeof(buf));

	if (n == 0) {
		zstream_send_error(&svc_stream, "web: spool read failed");
		svc_streaming = false;
		return;
	}

	zstream_send_chunk(&svc_stream, buf, n);
	svc_stream_off += n;

}

// -- input ---------------------------------------------------------


static void select_link(int dir) {

	if (nhits == 0) return;

	if (sel_link < 0) sel_link = (dir > 0) ? 0 : nhits - 1;
	else sel_link += dir;

	// Off either end scrolls rather than wrapping: wrapping to the
	// other end of the screen is disorienting, and the next link is
	// almost always just off the edge.
	if (sel_link >= nhits) {
		sel_link = -1;
		scroll_by(lines_per_screen() / 2);
		if (nhits) sel_link = 0;
	} else if (sel_link < 0) {
		sel_link = -1;
		scroll_by(-(lines_per_screen() / 2));
		if (nhits) sel_link = nhits - 1;
	}

	repaint();

}

// -- notes on the bar ----------------------------------------------

static void help_on_msg(z_msg_t *msg, void *user);

static void note(const char *msg) {
	snprintf(bar_note, sizeof(bar_note), "%s", msg);
	draw_bar();
}

// -- bookmarks (docs/web_app.md, "Bookmarks"; bookmark.c) ----------
//
// The file is read when the list is shown or a bookmark is toggled,
// and written ONLY by Ctrl+D -- never on exit, never "just in case".

static bool is_bm_url(const url_t *u) {
	return u->scheme == URL_SCHEME_OTHER &&
		!strcmp(u->scheme_text, "about") && !strcmp(u->path, "bookmarks");
}

static void bm_spool_out(void *user, const char *d, uint32_t n) {
	on_body(user, d, n);
}

// about:bookmarks: the list as HTML, into the spool, and from there
// the same completion as any page -- so it is indexed, drawn, scrolled
// and its links followed by the code that does that for the web.
static void bookmarks_begin(void) {

	char *file;

	if (!spool_begin()) return;

	memset(&last_res, 0, sizeof(last_res));
	last_res.status = 200;
	snprintf(last_res.content_type, sizeof(last_res.content_type), "text/html");
	snprintf(last_res.charset, sizeof(last_res.charset), "utf-8");
	have_res = true;
	conn_reusable = false;

	file = fs_mallocfile((char *)Z_PATH_WEB_BOOKMARKS);
	bm_html(file, file ? (uint32_t)strlen(file) : 0, Z_PATH_WEB_BOOKMARKS,
		bm_spool_out, NULL);
	free(file);

	response_done();

}

// Ctrl+D: bookmark this page, or -- when it already is -- ask, and
// remove it.
static void toggle_bookmark(void) {

	z_dialog_ctx_t ctx = { &win, help_on_msg, NULL };
	char *file, *nf;
	uint32_t len, n;
	char line[BM_LINE_MAX];

	if (state != W_READY || !cur_url_text[0]) {
		note("open a page first, then Ctrl+D bookmarks it");
		return;
	}
	if (is_bm_url(&cur_url)) {
		note("this is the bookmarks page -- Ctrl+D on a page adds it");
		return;
	}

	file = fs_mallocfile((char *)Z_PATH_WEB_BOOKMARKS);
	len = file ? (uint32_t)strlen(file) : 0;

	if (bm_find(file, len, cur_url_text, NULL, NULL)) {

		int yes = z_dialog_confirm(&ctx, "Bookmark",
			"This page is bookmarked.\nRemove the bookmark?",
			Z_DIALOG_YES_NO);

		repaint();
		if (yes == Z_DIALOG_YES) {
			len = bm_remove(file, len, cur_url_text);
			if (len ? fs_write_file((char *)Z_PATH_WEB_BOOKMARKS, file,
					(int)len) == (int)len
				: fs_unlink((char *)Z_PATH_WEB_BOOKMARKS) != 0)
				note("bookmark removed");
			else
				note("could not write the bookmarks file");
		}
		free(file);
		return;

	}

	n = bm_format(line, sizeof(line), cur_url_text, page_title(&pg));
	nf = n ? malloc(len + n + 2) : NULL;
	if (!nf) {
		free(file);
		note(n ? "out of memory" : "this address cannot be bookmarked");
		return;
	}

	if (len) memcpy(nf, file, len);
	if (len && nf[len - 1] != '\n') nf[len++] = '\n';
	memcpy(nf + len, line, n + 1);
	len += n;
	free(file);

	fs_mkdir(Z_DIR_WEB_DATA);
	if (fs_write_file((char *)Z_PATH_WEB_BOOKMARKS, nf, (int)len) == (int)len)
		note("bookmarked -- Ctrl+B lists them");
	else
		note("could not write the bookmarks file");
	free(nf);

}

static void show_bookmarks(void) {
	url_t u;
	// Not under an image fetch, which would take the list for a picture.
	if (fetching_image) { note("an image is loading -- Esc stops it"); return; }
	if (url_parse(BM_PAGE_URL, &u)) start_fetch(&u, true);
}

// -- find in page (docs/web_app.md, "Find in page"; find.c) --------
//
// The document is searched as text, block by block, FIND_BUDGET blocks
// per pass of the main loop: nothing is drawn until there is a match,
// a long page stays responsive while it is searched, and Escape stops
// it at once.

#define FIND_BUDGET  32

static bool find_cb(void *user, uint32_t block, const html_line_t *l) {

	(void)user;

	// A fresh search starts at the top of the VIEW, which may be part
	// way down its first block.
	if (find_top_sub) {
		uint16_t s, e;
		if (block == fnd.block && fnd.off == 0 && !fnd.wrapped &&
			layout_line_range(l, &cfg, find_top_sub, &s, &e))
			fnd.off = fnd.start_off = s;
		find_top_sub = 0;
	}

	if (!find_feed(&fnd, block, l->text, l->len)) return false;

	if (fnd.result == FIND_FOUND) {

		layout_loc_t loc;

		hl_block = block;
		hl_sub = 0;
		hl_on = false;

		if (layout_locate(l, &cfg, (uint16_t)fnd.found_off, &loc)) {
			// Boxed on its first line only, if it wraps.
			uint32_t n = fnd.nlen;
			if (fnd.found_off + n > loc.end)
				n = loc.end > fnd.found_off ? loc.end - fnd.found_off : 1;
			hl_sub = (uint16_t)loc.line;
			hl_dx = loc.x - cfg.x;
			hl_w = (int)n * loc.cw;
			hl_h = loc.ch + 1;
			hl_on = true;
		}

	}

	return true;

}

// The match: left where it is if its line is already in full view,
// otherwise scrolled to, two lines down from the top for context.
static void find_show(void) {

	bool seen = false;

	snprintf(bar_note, sizeof(bar_note), "\"%s\" found%s -- F3 finds the next",
		fnd.needle, fnd.wrapped ? " after wrapping to the top" : "");

	for (int k = 0; k < bv.nvis; k++)
		if (bv.vblock[k] == hl_block && bv.vsub[k] == hl_sub &&
			bv.vy[k] + hl_h <= view_y + view_h)
			seen = true;

	if (!seen || !bv.valid) {
		top.block = hl_block;
		top.sub = hl_sub;
		page_advance(&pg, &cfg, &top, -2);
		sel_link = -1;
	}

	repaint();

}

static void find_step(void) {

	uint32_t n;

	if (state != W_READY) { find_running = false; return; }

	n = page_scan(&pg, fnd.block, FIND_BUDGET, find_cb, NULL);
	if (fnd.result == FIND_RUN && n < FIND_BUDGET) find_wrap(&fnd);

	if (fnd.result == FIND_RUN) {
		snprintf(bar_note, sizeof(bar_note), "finding \"%s\"... %lu of %lu",
			fnd.needle, (unsigned long)fnd.block,
			(unsigned long)page_blocks(&pg));
		draw_bar();
		return;
	}

	find_running = false;

	if (fnd.result == FIND_FOUND) { find_show(); return; }

	snprintf(bar_note, sizeof(bar_note), "\"%s\" is not on this page",
		fnd.needle);
	hl_on = false;
	repaint();

}

static bool find_ready(void) {
	if (state == W_READY && page_blocks(&pg)) return true;
	note("there is no page to search yet");
	return false;
}

static void find_from_view(void) {
	find_top_sub = top.sub;
	find_begin(&fnd, fnd.needle, top.block, 0);
	hl_on = false;
	find_running = true;
}

// Ctrl+F.
static void find_prompt(void) {

	z_dialog_ctx_t ctx = { &win, help_on_msg, NULL };
	char buf[FIND_MAX];

	if (!find_ready()) return;

	if (!z_dialog_prompt(&ctx, "Find", "Find in this page:",
		fnd.nlen ? fnd.needle : NULL, buf, sizeof(buf))) {
		repaint();
		return;
	}

	repaint();
	if (!find_ready()) return;

	if (!find_begin(&fnd, buf, top.block, 0)) return;
	find_from_view();

}

// F3, Ctrl+G: the next match, or the first one below the view when the
// last search ended (or was on another page); the prompt if there has
// been no search yet.
static void find_next(void) {

	if (!fnd.nlen) { find_prompt(); return; }
	if (!find_ready()) return;

	if (find_again(&fnd)) { hl_on = false; find_running = true; }
	else find_from_view();

}

// -- saving to disk (docs/web_app.md, "Saving") --------------------
//
// See dl_on. Only ever started by Ctrl+S or Shift+Enter; nothing here
// writes the card on its own.

// The save dialog, then -- if the name is taken -- whether to replace
// it. Sets dl_path and dl_tmp.
static bool save_ask(const char *suggest) {

	z_dialog_ctx_t ctx = { &win, help_on_msg, NULL };
	z_fs_info_t info;
	bool ok;

	ok = z_dialog_save(&ctx, Z_DIR_HOME, suggest, dl_path, sizeof(dl_path));

	if (ok && fs_stat(dl_path, &info)) {
		char msg[sizeof(dl_path) + 32];
		snprintf(msg, sizeof(msg), "%s exists.\nReplace it?", dl_path);
		ok = z_dialog_confirm(&ctx, "Save", msg, Z_DIALOG_YES_NO) ==
			Z_DIALOG_YES;
	}

	repaint();
	if (!ok) return false;

	snprintf(dl_tmp, sizeof(dl_tmp), "%s.part", dl_path);
	return true;

}

// The .part is complete: it becomes the file.
static void save_commit(void) {

	z_fs_info_t info;
	uint32_t bytes = dl_net ? side_len : dl_off;
	int err = 0;

	if (dl_wr >= 0) { fs_close_handle(dl_wr); dl_wr = -1; }

	if (fs_stat(dl_path, &info)) fs_unlink(dl_path);	// replace was agreed

	if (fs_rename(dl_tmp, dl_path, &err))
		snprintf(bar_note, sizeof(bar_note), "saved %lu bytes to %.150s",
			(unsigned long)bytes, dl_path);
	else
		snprintf(bar_note, sizeof(bar_note),
			"saved as %.130s -- could not rename it (error %d)", dl_tmp, err);

	printf("web: %s\n", bar_note);

	dl_on = false;
	dl_net = false;
	draw_bar();

}

// Stopped or failed: nothing is left behind but the message.
static void save_abandon(const char *why) {

	if (dl_net) {
		fetching_image = false;
		img_loading = false;
		if (img_wr >= 0) { fs_close_handle(img_wr); img_wr = -1; }
		state = W_READY;
	}
	if (dl_wr >= 0) { fs_close_handle(dl_wr); dl_wr = -1; }

	fs_unlink(dl_tmp);

	dl_on = false;
	dl_net = false;

	snprintf(bar_note, sizeof(bar_note), "not saved: %s", why);
	printf("web: save: %s\n", bar_note);
	draw_bar();

}

// Fetched into the file: see dl_on.
static void save_fetch(const url_t *u) {

	url_t dest = *u;

	dl_on = true;
	dl_net = true;
	url_focus = false;
	url_editing = false;
	redirects = 0;
	fetch_is_head = false;
	fetching_image = true;

	start_fetch(&dest, false);

}

// One chunk of the spool into the .part, per pass of the main loop.
//
// Through spool_wbuf, which is idle: a copy runs only on a page that
// has finished loading, and no fetch can start until it ends. 16KB per
// call because an SD write costs per call far more than per byte.
static void save_copy_pump(void) {

	uint32_t want = spool_len - dl_off, n;

	if (want == 0) { save_commit(); return; }
	if (want > SPOOL_BUF) want = SPOOL_BUF;

	n = spool_read(NULL, dl_off, (char *)spool_wbuf, want);
	if (n == 0) { save_abandon("could not read the page back"); return; }

	if (fs_write_chunk(dl_wr, spool_wbuf, (int)n) != (int)n) {
		save_abandon("could not write -- card full?");
		return;
	}

	dl_off += n;
	snprintf(bar_note, sizeof(bar_note), "saving... %lu of %lu KB",
		(unsigned long)(dl_off / 1024), (unsigned long)(spool_len / 1024));
	draw_bar();

}

// A gopher search item cannot be fetched without its terms.
static bool save_wants_query(const url_t *u) {
	return u->scheme == URL_SCHEME_GOPHER && sw_gopher_type(u) == '7' &&
		!u->has_query;
}

// Ctrl+S: the page's source.
static void save_page(void) {

	char name[96];
	const char *ext = ".html";
	bool refetch = cur_url.scheme == URL_SCHEME_GEMINI ||
		cur_url.scheme == URL_SCHEME_GOPHER;

	if (state != W_READY || spool_rd < 0 || !cur_url_text[0]) {
		note("there is no page to save yet");
		return;
	}
	if (refetch && save_wants_query(&cur_url)) {
		note("a search cannot be saved");
		return;
	}

	if (cur_url.scheme == URL_SCHEME_GEMINI) ext = ".gmi";
	else if (cur_url.scheme == URL_SCHEME_GOPHER &&
		sw_gopher_type(&cur_url) != 'h') ext = ".txt";

	url_file_name(&cur_url, ext, name, sizeof(name));
	if (!save_ask(name)) return;

	if (refetch) { save_fetch(&cur_url); return; }

	fs_unlink(dl_tmp);
	dl_wr = fs_open_write(dl_tmp);
	if (dl_wr < 0) { note("not saved: cannot create the file"); return; }

	dl_on = true;
	dl_net = false;
	dl_off = 0;
	url_focus = false;
	url_editing = false;
	note("saving...");

}

// Shift+Enter: where the selected link points, fetched into a file
// without opening it.
static void save_link(void) {

	char name[96];
	url_t dest;
	const layout_hit_t *h;

	if (state != W_READY || sel_link < 0 || sel_link >= nhits) {
		note("Tab to a link first -- Shift+Enter saves where it points");
		return;
	}

	h = &hits[sel_link];
	if (page_fetch(&pg, h->block, 1, &link_line) != 1 ||
		h->link >= link_line.nlinks) return;

	if (!resolve_href(link_line.links[h->link], &dest) ||
		(!url_is_network(&dest) && dest.scheme != URL_SCHEME_FILE)) {
		note("that link cannot be saved");
		return;
	}
	if (save_wants_query(&dest)) { note("a search cannot be saved"); return; }

	url_file_name(&dest, NULL, name, sizeof(name));
	if (!save_ask(name)) return;

	save_fetch(&dest);

}

static bool scroll_key(uint32_t k) {
	return k == Z_KEY_DOWN || k == Z_KEY_UP || k == Z_KEY_PAGEDOWN ||
		k == Z_KEY_PAGEUP || k == ' ' || k == Z_KEY_HOME || k == Z_KEY_END;
}

static void show_help(void);

static void handle_key(uint32_t k, uint8_t mods) {

	if (k == Z_KEY_HELP) { show_help(); return; }	// docs/app_help.md

	// A note lasts until the next key.
	if (bar_note[0] && !find_running && !dl_on) {
		bar_note[0] = 0;
		draw_bar();
	}

	// While a page is being saved only scrolling, and Escape to stop
	// it: anything that fetched would take the connection or the
	// spool out from under the save.
	if (dl_on && k != 0x1b && !scroll_key(k)) {
		note("saving -- Esc stops it");
		return;
	}

	// While the URL field has focus, typing goes there and nowhere
	// else -- otherwise 'g' in the middle of a hostname would open a
	// dialog and space would scroll the page out from under it.
	if (url_focus) {

		switch (k) {

		case '\r':
		case '\n':
			url_focus = false;
			url_editing = false;
			if (url_buf[0]) go_to_text(url_buf);
			else draw_bar();
			return;

		case 0x1b:				// Escape: put back what was there
			url_focus = false;
			url_editing = false;
			draw_bar();
			return;

		default:
			if (z_edit_key(&url_edit, k)) {
				url_editing = true;
				draw_bar();
			}
			return;

		}

	}

	switch (k) {

	case 0x1b:				// Escape: stop a find, a save, or loading
		if (find_running) {
			find_running = false;
			note("find stopped");
		} else if (dl_on && !dl_net) {
			save_abandon("stopped");
		} else {
			web_stop();
		}
		break;
	case Z_KEY_DOWN:      scroll_by(1); break;
	case Z_KEY_UP:        scroll_by(-1); break;
	case Z_KEY_PAGEDOWN:
	case ' ':             scroll_by(lines_per_screen() - 2); break;
	case Z_KEY_PAGEUP:    scroll_by(-(lines_per_screen() - 2)); break;
	case Z_KEY_HOME:      scroll_to_top(); break;
	case Z_KEY_END:       scroll_to_end(); break;

	case '\t':            select_link(1); break;

	case '\r':
	case '\n':
		if (mods & Z_KBD_MOD_SHIFT) save_link();
		else if (sel_link >= 0 && sel_link < nhits)
			follow_link(hits[sel_link].block, hits[sel_link].link);
		break;

	case 0x02:            show_bookmarks(); break;	// Ctrl+B
	case 0x04:            toggle_bookmark(); break;	// Ctrl+D
	case 0x06:            find_prompt(); break;		// Ctrl+F
	case 0x07:									// Ctrl+G
	case Z_KEY_FIND:      find_next(); break;	// F3: find, then next
	case 0x13:            save_page(); break;		// Ctrl+S

	case Z_KEY_APP_HOME:	// F12: home (docs/keys.md)
		go_to_text(home_url[0] ? home_url : "about:bookmarks");
		break;

	case 'g':
	case Z_KEY_PROMPT:		// F4: the app's prompt (docs/keys.md)
	case 0x0C:				// Ctrl+L, as everywhere else
		// Focus the field rather than opening a dialog. The URL is
		// already on screen and already the thing being edited; a
		// modal box over the top of it was a step that existed only
		// because there was nowhere to type.
		url_focus = true;
		url_editing = true;
		z_edit_set(&url_edit, cur_url_text);
		draw_bar();
		break;

	case 'b':
	case 0x08:				// Backspace
		go_back();
		break;

	case 'f':             go_forward(); break;

	case 'r':
	case Z_KEY_F5:			// F5 refreshes, as in every browser
		if (cur_url_text[0]) {
			url_t u;
			if (url_parse(cur_url_text, &u)) start_fetch(&u, false);
		}
		break;

	default:
		break;

	}

}

static void handle_mouse(uint32_t packed) {

	int cx, cy;
	uint8_t buttons = (uint8_t)Z_WM_UNPACK_MOUSE_BUTTONS(packed);

	if (!z_win_mouse_content_xy(&win, packed, &cx, &cy)) return;

	if (z_scrollbar_has_pointer(&sbar, cx, cy)) {
		if (z_scrollbar_mouse(&sbar, cx, cy, buttons)) {
			top.block = (uint32_t)sbar.value;
			top.sub = 0;
			if (top.block >= page_blocks(&pg) && page_blocks(&pg))
				top.block = page_blocks(&pg) - 1;
			sel_link = -1;
			repaint();
		}
		return;
	}

	// The toolbar. Handled before the W_READY test below, so the
	// buttons and the field still work while a page is loading --
	// which is exactly when someone wants Back or a different URL.
	{
		toolbar_t tb;
		toolbar_hit_t hit;

		toolbar_geom(z_win_content_w(&win), &tb);
		hit = toolbar_hit(&tb, cx, cy);

		if (hit != TB_HIT_NONE) {

			if (!(buttons & 1)) return;

			if (dl_on && hit != TB_HIT_GO) {
				note("saving -- Stop or Esc stops it");
				return;
			}

			switch (hit) {

			case TB_HIT_GO:
				if (dl_on && !dl_net) save_abandon("stopped");
				else if (busy()) web_stop();
				else web_go();
				break;

			case TB_HIT_BACK:
				if (hist_at > 0) go_back();
				break;

			case TB_HIT_FORWARD:
				if (hist_at + 1 < hist_n) go_forward();
				break;

			case TB_HIT_FIELD:
				if (!url_focus) {
					url_focus = true;
					url_editing = true;
					z_edit_set(&url_edit, cur_url_text);
				}
				z_edit_click(&url_edit, cx, tb.field_x, &z_font_5x8);
				draw_bar();
				break;

			default:
				break;

			}

			return;

		}
	}

	// A click in the page gives focus back, so typing scrolls again.
	if (url_focus && (buttons & 1)) {
		url_focus = false;
		url_editing = false;
		draw_bar();
	}

	if (!(buttons & 1) || state != W_READY || dl_on) return;

	// Hit rectangles are in SCREEN coordinates, because that is what
	// layout.c draws in; the pointer arrives content-relative.
	{
		int sx = crect.x0 + cx;
		int sy = crect.y0 + cy;

		for (int i = 0; i < nhits; i++) {
			const layout_hit_t *h = &hits[i];
			if (sx >= h->x && sx < h->x + h->w &&
				sy >= h->y && sy < h->y + h->h) {
				follow_link(h->block, h->link);
				return;
			}
		}
	}

}

// -- messages ------------------------------------------------------

// What the bytes just taken in mean: the handshake failed or is done
// (the request goes out), the response ended or failed. After every
// Z_PORT_DATA, and after every slice of the handshake (hs_pump()).
static void rx_after(void) {

#if WEB_TLS
	if (tls_in_use() && tls_failed(&tls)) {
		fetch_failed(tls_error(&tls));
		return;
	}
	if (tls_in_use() && !tls_req_sent && tls_established(&tls)) {
		tls_req_sent = true;
		tm.t_ready = web_ms() - tm.t_fetch - tm.t_dns - tm.t_connect;
		printf("web: tls: up after %lu bytes, %lu ms, %s\n",
			(unsigned long)tls_rx_bytes, (unsigned long)tm.t_ready,
			tls_post_quantum(&tls) ? "X25519MLKEM768" : "x25519 (classical)");
		send_request();
	}
	// The server's close_notify ends the body, exactly as a TCP
	// close does for plain HTTP.
	// A Gopher or Gemini response that reached SW_MAX_BYTES ends
	// here, where tearing the connection down is safe.
	if (sw_mode() && sw_limit_hit && state == W_RECEIVING) {
		printf("web: %s response passed %u MB -- stopped there\n",
			fetch_url.scheme == URL_SCHEME_GEMINI ? "gemini" : "gopher",
			(unsigned)(SW_MAX_BYTES >> 20));
		response_done();
		return;
	}
	if (tls_in_use() && tls_closed(&tls) && state == W_RECEIVING) {
		if (sw_mode()) { response_done(); return; }
		http_eof(&http);
		if (http_error(&http)) fetch_failed(http_error(&http));
		else response_done();
		return;
	}
#endif

	if (state == W_RECEIVING && http_done(&http)) response_done();
	else if (state == W_RECEIVING && http_error(&http))
		fetch_failed(http_error(&http));
}

#if WEB_TLS
// A slice of the handshake, from the main loop: about 10 ms, then the
// messages again (web_slice()). Then what it led to, as for bytes.
static void hs_pump(void) {
	if (!hs_on) return;
	hs_t0 = z_uptime_ticks();
	uint32_t t0 = web_ms();
	bool more = zco_resume(&hs_co);
	tm.crypto_ms += web_ms() - t0;
	if (!more) {
		hs_on = false;
		if (hs_co.overflow) { fetch_failed("tls: the handshake ran out of stack"); return; }
		printf("web: tls: handshake slices used %lu of %lu bytes of stack\n",
			(unsigned long)zco_stack_used(&hs_co), (unsigned long)HS_STACK);
		// what came after the handshake, fed as any later record is
		while (hsq_n && tls_established(&tls) && !tls_failed(&tls)) {
			uint32_t at = hsq_r % HSQ_MAX;
			uint32_t n = hsq_n < HSQ_MAX - at ? hsq_n : HSQ_MAX - at;
			hsq_r += n;
			hsq_n -= n;
			tls_feed(&tls, arena + AR_HSQ + at, n);
		}
		hsq_n = 0;
	}
	if (hs_full) { fetch_failed("tls: the server sent too much during the handshake"); return; }
	if (tls_send_failed && !tls_established(&tls)) {
		fetch_failed("could not send the TLS handshake to net");
		return;
	}
	rx_after();
}
#endif

static void handle_port_msg(z_msg_t *msg) {

	switch (msg->subject) {

	case Z_PORT_CONNECTED:
		if (state != W_CONNECTING) {
			// A CONNECTED that arrives when we are not waiting for
			// one belongs to a connection already abandoned. Worth
			// saying: it means the teardown and the new attempt have
			// overlapped.
			printf("web: stray Z_PORT_CONNECTED in state %d\n", (int)state);
			break;
		}
		port_msgs = 0;
		port_bytes = 0;
		sock.peer_pid = msg->from;
		sock.conn_id = (msg->obj.type == Z_UINT32) ? msg->obj.val.uint32 : 0;
		sock.connected = true;
		sock_open = true;
		tm.t_connect = web_ms() - tm.t_fetch - tm.t_dns;
#if WEB_TLS
		if (tls_in_use()) {
			// The request cannot go out until the handshake finishes.
			// It is sent from the Z_PORT_DATA path instead, the first
			// time tls_established() becomes true.
			tls_init(&tls, fetch_url.host, tls_on_send, tls_on_data, NULL);

			// Gemini authenticates by pin instead of by CA, and a pin
			// has no dates, so it needs no clock. See gemini_pin().
			if (fetch_url.scheme == URL_SCHEME_GEMINI) {
				tls_set_pin(&tls, gemini_pin, NULL);
			} else
			// The clock and the trust store. Both are refusals when
			// missing, not things to work around.
			{
				uint32_t sec = 0, sub = 0;
				if (!z_rtc_valid()) {
					fetch_failed("the clock is not set, so certificate "
						"dates cannot be checked -- run net for NTP");
					return;
				}
				z_rtc_get(&sec, &sub);
				(void)sub;
				tls_set_verify(&tls, (int64_t)sec, web_find_root, NULL);
			}

			tls_req_sent = false;
			snprintf(status, sizeof(status), "TLS handshake with %s...",
				fetch_url.host);
			repaint();
			tls_send_failed = false;
			tls_rx_bytes = 0;
			tls_start_ticks = z_uptime_ticks();
			tls_t0 = z_uptime_ticks();
			state = W_RECEIVING;
			if (arena) {
				// in slices, from here on (hs_main()): the key share is
				// made in the first of them
				hs_begin();
				hs_pump();
				break;
			}
			if (!tls_start(&tls)) { fetch_failed(tls_error(&tls)); return; }
			if (tls_send_failed) {
				fetch_failed("could not send the TLS handshake to net");
				return;
			}
			printf("web: tls: ClientHello sent to %s\n", fetch_url.host);
			break;
		}
#endif
		send_request();
		break;

	case Z_PORT_REFUSED:
		fetch_failed((msg->obj.type == Z_STR && msg->obj.val.str)
			? msg->obj.val.str : "the connection was refused");
		break;

	case Z_PORT_DATA: {

		uint32_t len = z_blob_len(&msg->obj);
		void *data = z_blob_data(&msg->obj);

		// COPY, then ack, then process.
		//
		// Acking early matters: it frees net's pending-send slot, and
		// with a window of Z_PORT_MAX_PENDING_SENDS, holding the ack
		// until parsing finishes leaves net with bytes TCP has
		// already acknowledged and nowhere to put them.
		//
		// But the ack is a SYSCALL, and `data` points into the
		// message payload. Once net is told the slot is free it can
		// run and reuse that memory -- while this side is still
		// reading it. That is not theoretical: it corrupted a
		// 4KB certificate record on the wire, decrypting the first
		// record of a flight correctly and failing the second, with
		// byte counts on both sides agreeing exactly because nothing
		// was lost, only overwritten.
		//
		// Copying first costs one memcpy per chunk and makes the
		// lifetime question go away.
		if (len > sizeof(port_rx)) {
			printf("web: oversized port payload %lu\n", (unsigned long)len);
			z_port_send_ack(msg);
			break;
		}
		if (data && len) memcpy(port_rx, data, len);

		z_port_send_ack(msg);

		// Data from a connection that is no longer the current one is
		// ACKED AND DISCARDED.
		//
		// Closing a socket and immediately opening another -- which
		// is what following a redirect does -- leaves net still
		// flushing its queue from the old session while this app is
		// blocked in DNS for the new one. Those bytes arrive after
		// the mailbox drain and before the new connection's first
		// record, and feeding them to a fresh TLS context produced
		// "oversized record": a record length read out of the middle
		// of the previous page's certificate.
		//
		// The ack still has to happen, or net's pending slot never
		// frees.
		if (!sock_open || !sock.connected ||
			msg->tag != sock.conn_id) {
			printf("web: dropped %lu stale bytes (conn %lu, want %lu)\n",
				(unsigned long)z_blob_len(&msg->obj),
				(unsigned long)msg->tag, (unsigned long)sock.conn_id);
			break;
		}

		// Arrival accounting.
		//
		// "net relayed 4524 bytes and web saw 0" is the shape of the
		// failure being chased, and it cannot be told apart from
		// "web never ran" without counting on this side too.
		// Counted always, printed only at the end of a connection.
		// The serial console is visibly interleaving output between
		// processes, and a line per chunk makes the lines that matter
		// unreadable.
		port_msgs++;
		port_bytes += len;

		if (data && len && state == W_RECEIVING)
			transport_recv(port_rx, len);

		rx_after();
		break;
	}

	case Z_PORT_CLOSE:
		sock.connected = false;
		sock_open = false;
		// A reused connection the server had already closed. Retry
		// once on a fresh socket -- see fetch_reused.
		if (fetch_reused && state == W_RECEIVING && port_bytes == 0) {
			printf("web: reused connection was closed, retrying fresh\n");
			conn_forget();
			sock_open = false;
			sock.connected = false;
			fetch_retrying = true;
			spool_close();
			start_fetch(&fetch_url, false);
			break;
		}

#if WEB_TLS
		// A TLS connection that closes before the handshake finishes
		// is a TLS failure, and reporting it through http_eof() gave
		// "connection closed before any response" -- which is true of
		// the HTTP layer and says nothing about what actually went
		// wrong one layer down.
		if (tls_in_use() && !tls_established(&tls) && state == W_RECEIVING) {
			printf("web: tls: closed during handshake after %lu bytes "
				"from the server\n", (unsigned long)tls_rx_bytes);
			fetch_failed(tls_error(&tls)
				? tls_error(&tls)
				: "the server closed the connection during the TLS "
				  "handshake");
			break;
		}
#endif
		if (state == W_RECEIVING) {
			if (sw_mode()) { response_done(); break; }
			http_eof(&http);
			if (http_error(&http)) fetch_failed(http_error(&http));
			else response_done();
		}
		break;

	default:
		break;

	}

}

// One message, as the main loop handles it. Also the help box's
// on_msg: while it is up, everything not addressed to it lands here
// (keys and the pointer are the box's), so the page keeps loading and
// the window keeps its region and acks its redraws.
static void dispatch(z_msg_t *msg) {

	switch (msg->subject) {

	case Z_NET_DNS_RESOLVE_REPLY:
		dns_answer(msg);
		break;

	case Z_WM_KEY:
		if (msg->obj.type != Z_UINT32) break;
		if (!Z_WM_UNPACK_KEY_PRESSED(msg->obj.val.uint32)) break;
		handle_key(Z_WM_UNPACK_KEY_KEYSYM(msg->obj.val.uint32),
			(uint8_t)Z_WM_UNPACK_KEY_MODIFIERS(msg->obj.val.uint32));
		break;

	case Z_WM_MOUSE:
		if (msg->obj.type == Z_UINT32) handle_mouse(msg->obj.val.uint32);
		break;

	case Z_WM_WHEEL:
		// Accumulated, and applied once the mailbox is empty
		// (below): scroll_by() repaints the page, and a fast
		// spin arrives as a burst of notches.
		if (msg->obj.type == Z_UINT32)
			wheel_pending += Z_WM_WHEEL_NOTCHES(msg->obj.val.uint32);
		break;

	case Z_WM_SET_CLIP:
		z_win_apply_clip(&win, &msg->obj);
		break;

	case Z_WM_REDRAW:
		z_win_apply_redraw(&win, msg->obj.type == Z_UINT32
			? msg->obj.val.uint32 : 0);
		repaint_for_wm();
		break;

	case Z_WM_WINDOW_RESIZED:
		if (z_win_apply_resized(&win, &msg->obj)) {
			// The viewport keeps its top BLOCK across a
			// resize but not its sub-line: the block it was
			// showing now wraps differently, and a sub-line
			// index into the old wrapping means nothing.
			top.sub = 0;
			sel_link = -1;
			repaint();
		}
		break;

	case Z_WM_WINDOW_MOVED:

		// No repaint of our own: relayout() rebuilds crect
		// from the new position at the top of every repaint,
		// and the REDRAW wm sends after a move asks for one
		// anyway.
		z_win_parse_rect(&win, &msg->obj);
		break;

	case Z_PORT_CONNECTED:
	case Z_PORT_REFUSED:
	case Z_PORT_DATA:
	case Z_PORT_CLOSE:
		handle_port_msg(msg);
		break;

	case Z_PORT_DATA_ACK:
		z_port_handle_ack(&sock, msg);
		break;

	case Z_WEB_FETCH:
		handle_web_fetch(msg);
		break;

	case Z_WEB_CANCEL:
		handle_web_cancel(msg);
		break;

	case Z_STREAM_OPEN:
		handle_stream_open(msg);
		break;

	case Z_STREAM_PULL:
		svc_stream_pump();
		break;

	case Z_STREAM_ABORT:
		if (svc_streaming) {
			zstream_producer_close(&svc_stream);
			svc_streaming = false;
		}
		break;

	default:
		break;

	}

}

// F1: the help box (docs/app_help.md). Its on_msg is dispatch(), so
// a load in progress carries on underneath it.
static void help_on_msg(z_msg_t *msg, void *user) {
	(void)user;
	dispatch(msg);
}

static void show_help(void) {
	static const char help[] =
		"A text-mode web browser for http, https, gopher and gemini.\n\n"
		"F4, g, Ctrl+L\tEdit the URL (Enter goes, Esc undoes)\n"
		"Tab\tSelect the next link\n"
		"Enter\tFollow the selected link\n"
		"Up/Down\tScroll a line\n"
		"Space/PgDn\tScroll a page (PgUp back)\n"
		"Home/End\tTop or end of the page\n"
		"b, Bksp\tBack (f: forward)\n"
		"F5, r\tReload\n"
		"F3, Ctrl+F\tFind in the page (again: next; Ctrl+G too)\n"
		"F12\tHome: the page web started with, or the bookmarks\n"
		"Ctrl+D\tBookmark the page (again: remove)\n"
		"Ctrl+B\tShow the bookmarks\n"
		"Ctrl+S\tSave the page's source to a file\n"
		"Shift+Enter\tSave the selected link's target\n"
		"Esc\tStop loading, finding or saving\n\n"
		"Click a link to follow it, or an image box to load the "
		"image. The toolbar has Go/Stop, Back and Forward.";
	z_dialog_ctx_t ctx = { &win, help_on_msg, NULL };
	z_dialog_help(&ctx, "Web help", help, "web_app");
	repaint();
}

int main(void) {

	printf("web: starting\n");

	if (z_win_create_flags(&win, "web", WIN_W, WIN_H, -1, -1,
		Z_WIN_FLAG_CLOSE_ICON | Z_WIN_FLAG_CLOSE_KILLS_OWNER |
		Z_WIN_FLAG_RESIZABLE | Z_WIN_FLAG_MIN_IS_CREATE) != Z_OK) {
		printf("web: failed to create window -- is wm running?\n");
		return 1;
	}

	// Registered immediately, before any network work, for the same
	// reason net.c registers first: this process can receive messages
	// from the moment it starts, which is when it should be findable.
	// A lookup then either succeeds or the process genuinely is not
	// running.
	if (z_pid_register("web", self_name, sizeof(self_name)))
		printf("web: registered as '%s'\n", self_name);
	else
		printf("web: name registration FAILED -- the fetch service "
			"will not be findable\n");

	z_scrollbar_init(&sbar, &win, Z_SB_VERT);

	printf("web: spool: %s\n", spool_path);

	// The URL bar starts focused, holding "https://".
	//
	// There is nothing else to do in an empty browser, and the caret
	// sits after the scheme so a hostname can simply be typed. https
	// rather than http because a bare hostname on port 80 is a
	// redirect at best on most of the web now, and this browser pays
	// for a whole extra connection to follow one.
	z_edit_init(&url_edit, url_buf, sizeof(url_buf), "https://");
	url_focus = true;
	url_editing = true;

	page_init(&pg, spool_read, NULL);

	arena_setup();

#if WEB_TLS
	z_slice = web_slice;
	verify_set_clock(web_ms);
#endif

	snprintf(status, sizeof(status), "web -- type a URL and press Enter");
	relayout();

	{
		char arg[URL_MAX];
		// z_launch_path_take(): a path with a space in it arrives
		// quoted from a shell, and bare from the file browser.
		if (z_launch_path_take(arg, sizeof(arg))) {
			// Launched with a URL, or a file (docs/web_app.md,
			// "Local files"): that is where the reader wants to
			// be, so the bar gives up focus and the page gets it.
			url_focus = false;
			url_editing = false;
			snprintf(home_url, sizeof(home_url), "%s", arg);
			go_to_text(arg);
		} else {
			// Now that a window paints only inside the region it has
			// been given, the paint that used to run here before
			// take() reached nothing: take() is what applies the
			// first SET_CLIP. Repaint once the region is in.
			repaint();
		}
	}

	for (;;) {

		z_msg_t msg;

		while (next_msg(&msg)) {

			dispatch(&msg);

		}

		// The wheel: three lines a notch, up = back, like term, text
		// and read -- by the same scroll_by() as the arrow keys, so it
		// works whenever they do (with no page, it does nothing).
		if (wheel_pending) {
			int32_t n = wheel_pending;
			wheel_pending = 0;
			scroll_by(-3 * n);
		}

		// Go becomes Stop when a load reaches the network and back
		// when it ends, however it ends -- redrawn here rather than at
		// each of the many places the state changes.
		if (busy() != drawn_busy) draw_bar();

		// -- idle work --
		//
		// Indexing and stream serving both happen here, a bounded
		// amount at a time, so that neither stops this process from
		// reading messages. A 350KB page indexed in one go is
		// hundreds of milliseconds of no repaints, which wm reports
		// as a missed redraw ack.
#if WEB_TLS
		// A handshake that has stalled. See tls_start_ticks.
		if (tls_in_use() && state == W_RECEIVING && !tls_established(&tls) &&
			sock_open &&
			z_uptime_ticks() - tls_start_ticks > TLS_HANDSHAKE_TIMEOUT_TICKS) {
			char msg[128];
			uint32_t recs = 0, msgs = 0;
			uint8_t last = 0, tstate = 0;
			tls_progress(&tls, &recs, &msgs, &last, &tstate);
			snprintf(msg, sizeof(msg),
				"TLS handshake stalled -- %lu bytes, %lu records, "
				"%lu messages (last type %u), state %u",
				(unsigned long)tls_rx_bytes, (unsigned long)recs,
				(unsigned long)msgs, (unsigned)last, (unsigned)tstate);
			printf("web: tls: %s\n", msg);
			fetch_failed(msg);
			continue;
		}
#endif

#if WEB_TLS
		// The handshake, a slice at a time: when it handed back mid-sum,
		// or there are bytes for it.
		if (hs_on && (hs_busy || hsq_n)) { hs_pump(); continue; }
#endif

		if (local_fd >= 0 && net_busy()) { local_pump(); continue; }

		// A name that net has not answered for: given up on.
		if (state == W_RESOLVING && dns_tag &&
			(int32_t)(z_uptime_ticks() - dns_deadline) > 0) {
			fetch_failed("could not resolve that host: no answer from net");
			continue;
		}

		// A page being saved from the spool, and a search: a bounded
		// step each, between messages, so Escape is seen at once.
		if (dl_on && !dl_net) { save_copy_pump(); continue; }
		if (find_running) { find_step(); continue; }

		// A picture into its box, a slice at a time.
		if (imgdec_busy(&idec)) { img_pump(); continue; }

		// A page arriving: indexed as far as it has come, and drawn --
		// at once while the screen is not yet full, then a few times a
		// second (the bar and the scrollbar follow).
		// Tried again only once more has come: a block cut off at the end
		// of what has arrived cannot be finished yet.
		if (state == W_RECEIVING && prog_on && prog_len > prog_tried && !page_indexed(&pg)) {
			uint32_t before = page_blocks(&pg);
			{
				uint32_t t0 = web_ms();
				page_index_more(&pg, INDEX_BUDGET);
				tm.index_ms += web_ms() - t0;
			}
			if (page_blocks(&pg) == before) prog_tried = prog_len;
			if (page_blocks(&pg) != before &&
				(before < (uint32_t)lines_per_screen() ||
				 z_uptime_ticks() - prog_drawn > Z_TICK_HZ / 3)) {
				prog_drawn = z_uptime_ticks();
				draw_body();
				draw_scrollbar();
			}
			continue;
		}

		if (state == W_INDEXING) {

			{
				uint32_t t0 = web_ms();
				page_index_more(&pg, INDEX_BUDGET);
				tm.index_ms += web_ms() - t0;
			}

			if (page_indexed(&pg)) {

				uint32_t total = web_ms() - tm.t_fetch;
				uint32_t body_ms = tm.t_body ? tm.t_body : 1;

				// One line per phase. The console interleaves between
				// processes, so short lines survive where a long one
				// arrives unreadable.
				printf("web: time: dns %lu, connect %lu, secure %lu ms\n",
					(unsigned long)tm.t_dns, (unsigned long)tm.t_connect,
					(unsigned long)tm.t_ready);
				printf("web: time: body %lu B in %lu ms = %lu B/s\n",
					(unsigned long)tm.body_bytes, (unsigned long)body_ms,
					(unsigned long)(tm.body_bytes * 1000u / body_ms));
				printf("web: time: of that, crypto %lu ms, card %lu ms\n",
					(unsigned long)tm.crypto_ms, (unsigned long)tm.spool_ms);
				// Reading versus parsing. With the spool in RAM the
				// index barely got faster, which says the time is in
				// html.c rather than in storage -- but that was an
				// inference, and this makes it a measurement.
				printf("web: time: index %lu ms (read %lu, parse %lu) "
					"for %lu blocks\n",
					(unsigned long)tm.index_ms, (unsigned long)tm.read_ms,
					(unsigned long)(tm.index_ms > tm.read_ms
						? tm.index_ms - tm.read_ms : 0),
					(unsigned long)page_blocks(&pg));
				printf("web: time: total %lu ms\n", (unsigned long)total);

				if (conn_reusable && sock_open)
					conn_idle_deadline = web_ms() * 0 + z_uptime_ticks()
						+ CONN_IDLE_TICKS;

				state = W_READY;
				if (page_title(&pg)[0]) z_win_set_title(&win, page_title(&pg));
				repaint();
			} else {
				// Cheap progress, without a full repaint per pass.
				snprintf(status, sizeof(status), "reading... %lu blocks",
					(unsigned long)page_blocks(&pg));
				draw_bar();
			}

			continue;		// stay hot until the index is finished

		}

		if (svc_streaming) { svc_stream_pump(); continue; }

		// Give net's only TCB back once nothing has used the open
		// connection for a while.
		if (conn_idle_deadline && state != W_RECEIVING &&
			(int32_t)(z_uptime_ticks() - conn_idle_deadline) > 0) {
			printf("web: closing idle connection to %s\n", conn_host);
			sock_disconnect();
			conn_forget();
		}

		svc_start_next();

#if WEB_TLS
		// Wake periodically during a handshake so the stall check
		// above actually runs -- z_proc_wait(0) blocks until a
		// message, and a stalled handshake is precisely the case
		// where no message is coming.
		if (tls_in_use() && state == W_RECEIVING && !tls_established(&tls)) {
			z_proc_wait(732);
			continue;
		}
#endif

		// Resolving: woken now and then for the deadline above, as no
		// message comes if net never answers.
		if (state == W_RESOLVING && dns_tag) {
			z_proc_wait(Z_TICK_HZ / 4);
			continue;
		}

		z_proc_wait(0);

	}

	return 0;

}
