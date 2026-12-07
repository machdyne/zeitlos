# web -- an experimental web browser

Kind: a **desktop app** ([app_kinds.md](app_kinds.md)).

`sw/apps/web` is a text-mode web browser for Zeitlos. It renders
documents, follows links, and acts as a **fetch service** so that
other apps can make HTTP and HTTPS requests without containing any
network code of their own.

It also opens **`gopher://` and `gemini://`**, the small internet,
through the same page engine: see [gopher_gemini.md](gopher_gemini.md).

It is roughly a Lynx-class browser: no JavaScript, no CSS, no layout
beyond a single column. That is a smaller thing than a modern browser
by several orders of magnitude, and it is still enough to read
Wikipedia, documentation, mailing list archives, RFCs, plain-text
news, and the parts of the web that are still documents.

**Images are drawn**, as placeholder boxes that load in place when
clicked -- see [html_layout.md](html_layout.md).

**Status: it runs.** On a Lakritz board it fetches, verifies and
renders real pages from the public internet over TLS 1.3 with a
verified certificate chain. See [Where this stands](#where-this-stands).

| | |
|---|---|
| HTTP/1.1 | keep-alive, chunked, redirects, `Content-Encoding: gzip` |
| TLS 1.3 | ChaCha20-Poly1305, X.509 chain verification against a root store on the card |
| Gopher, Gemini | menus, text and gemtext converted to HTML; Gemini keys pinned on first use ([gopher_gemini.md](gopher_gemini.md)) |
| Signatures | RSA PKCS#1 and PSS, ECDSA P-256 and P-384, optionally hardware-accelerated |
| Documents | streaming HTML parser, sparse checkpoint index, unlimited page size |
| Images | BMP, PNM, GIF, JPEG and PNG, dithered to 1bpp; SVG rendered as vectors |

**F1** shows a short help box ([app_help.md](app_help.md)).

### Keys

| Key | What it does |
|---|---|
| F4, `g`, Ctrl+L | edit the address (Enter goes, Escape puts back what was there) |
| Tab / Enter | select the next link / follow it |
| Shift+Enter | save where the selected link points, without opening it ([Saving](#saving)) |
| Arrows, PgUp / PgDn, Space, Home / End | scroll |
| `b` or Backspace / `f` | back / forward |
| F5, `r` | reload |
| F3, Ctrl+F | find text in the page ([Find in page](#find-in-page)); F3 again finds the next |
| Ctrl+G | find the next match, wrapping round at the end |
| F12 | home: the page `web` was started with, or the bookmarks |
| Ctrl+D | bookmark this page; on a bookmarked page, remove it (asks first) ([Bookmarks](#bookmarks)) |
| Ctrl+B | show the bookmarks |
| Ctrl+S | save the page's source to a file ([Saving](#saving)) |
| Escape | stop loading (a page or a picture), finding or saving |
| F1 | help |

The function keys mean the same in every app ([keys.md](keys.md)).

## While a page loads

**The page appears as it arrives.** As soon as the first part of a
page is in, it is drawn, and it grows as more comes: a long article is
readable, and scrollable, well before the last of it is downloaded. The
status line counts what has arrived.

**Escape or Stop ends a load at any moment** -- while the name is being
looked up, while connecting, during the secure handshake, or halfway
through the page -- and the window answers keys and clicks throughout.
A page stopped part way keeps what had arrived: the status line says
"(the page so far)", and links, find and scrolling all work on it. The
same is true of a connection that drops mid-page. **F5** fetches it
again.

Looking up a name waits at most six seconds for an answer before
saying it could not.

Gopher menus and Gemini pages appear as they arrive too. A picture
drawn from SVG is drawn a little at a time, and **Escape** stops that
as well (the box says `stopped -- click to load`).

All of this needs memory the smallest boards do not have (below, "The
arena"): on a 1MB board a page appears when it is complete, and the
secure handshake runs in one go.

---

## Local files

Since 0.0.7 `web` opens a page on the machine itself: a `file:` URL, or
an absolute path typed into the bar (`/home/site/index.html` becomes
`file:///home/site/index.html`). The file browser opens `.htm` and
`.html` files this way ([file_browser.md](file_browser.md)).

The file is read into the spool like a response body -- 4KB per pass
of the main loop, so the window keeps answering `wm` and Stop works
while a large file is read -- and then goes through the same completion
as a `200 text/html` from a server. Everything after that is the
network path unchanged: indexing, the scroll position, the history, and
**relative links and images**, which resolve against the `file:` URL
and so are files beside the page. A saved site browses like the live
one. `%XX` in a link is decoded before the file is opened, so
`my%20page.html` is the file `my page.html`.

`net` is not needed and not asked. The page is read as UTF-8: there
are no response headers to name another character set.

## Bookmarks

**Ctrl+D** bookmarks the page on screen, at once, and the URL field says
"bookmarked". On a page that is already bookmarked it asks whether to
remove the bookmark instead -- one key both ways, so there is no list to
manage.

**Ctrl+B** shows them, as a page at the address `about:bookmarks`:
generated as HTML into the spool and then shown by the same renderer as
any page, so Tab, Enter, clicking, scrolling, Back and Find all work on
it with no code of their own. It can be typed into the address bar too.

They live in `/data/web/bookmarks.txt` (`Z_PATH_WEB_BOOKMARKS`), one per
line:

```
https://en.wikipedia.org/wiki/FPGA<TAB>Field-programmable gate array
gemini://geminiprotocol.net/<TAB>Project Gemini
```

Plain text so that it can be edited, sorted or copied with anything. A
line with no tab is a URL that is its own title; blank lines and lines
starting with `#` are skipped. The file is read when the list is shown,
and **written only when Ctrl+D is pressed** -- never on exit, never in
the background. `bookmark.c`, tested by `tests/test_bookmark.c`.

## Find in page

**Ctrl+F** asks for text (a prompt box), and the page scrolls to the
first match at or below the top of the view, with a box drawn round it.
**F3** or **Ctrl+G** finds the next; past the end the search wraps to the
top and says so ("found after wrapping to the top"), and when the text is
nowhere on the page it says that instead. Case does not matter. The
match is looked for in the text as displayed -- `&amp;` is `&` -- not in
the markup.

A long page is not repainted to be searched. The search walks the
document's blocks as text with `page_scan()` (page.c), which hands each
block over in place from the checkpoint index, 32 blocks per pass of the
main loop: the window keeps answering, the URL field shows how far it
has got, and **Escape stops it at once**. Only the match is drawn -- the
view does not move at all when the match is already on screen.

`find.c` holds the search itself -- what a match is, where to go next,
when a wrapped search has come round to where it began -- and
`layout_locate()` says where a character is drawn. `tests/test_find.c`
runs both against strings and through a 3,000-block page in steps of
every size.

## Saving

**Ctrl+S** saves the page's **source** -- the HTML, gemtext or text the
server sent, not the rendered text -- to a file chosen in the save dialog,
which starts in `/home` and offers a name from the URL: the last part of
the path, or `page.html` / `page.gmi` / `page.txt`. An existing file is
replaced only after asking.

**Shift+Enter** on a link selected with Tab saves where it points --
a file, an image, another page -- without opening it.

How the bytes are found:

- An **http, https or file** page is already in the spool exactly as it
  arrived (with `Content-Encoding: gzip` undone), so it is **copied** from
  there -- 16KB per pass of the main loop, no network.
- A **Gopher or Gemini** page is spooled as the HTML it was converted to,
  which is not its source, so it -- like a saved link -- is **fetched
  again** straight into the file, Gemini's status line stripped. That is
  the image fetch with a different destination: the page stays on
  screen, untouched, and the address bar keeps its address.

Either way the file is written as `<name>.part` and renamed to the name
only when every byte is there. **Escape** (or Stop) cancels at once and
removes the `.part`, as does a failure -- a server error status, a full
card, a Gemini response over the 4MB cap -- so a save never leaves a
half-written file under the name asked for. While a save runs, only
scrolling and Escape are taken: anything that fetched would take the
connection or the spool out from under it.

---

## Where this stands

**It runs.** On a Lakritz board it fetches, verifies and renders real
pages from the public internet -- en.wikipedia.org and google.com
among them -- over TLS 1.3 with a verified certificate chain.

This section used to say "Phase 1 is complete as source. It has never
been run", because there was no bare-metal RISC-V toolchain where it
was written. Everything below that line is still true and still how
the code is developed; what changed is that the result is now checked
against hardware as well.

- Every module with logic in it is compiled and tested on the build
  machine: **1,006 assertions across fourteen suites**, plus an
  off-device renderer that draws a real page to a PBM.
- `net.c` syntax-checks clean with the host compiler in all four
  combinations of `NET_SOCK` and `SSH_ENABLE`.
- `make check-sources` verifies every `.c` in the app is actually
  linked -- added after `toolbar.c` was written, tested, and left out
  of `OBJS`, which nothing noticed until the target linker did.

| File | What it is | Tested by |
|---|---|---|
| `url.c` | RFC 3986 parsing and resolution | `test_url.c`, 94 checks |
| `toolbar.c` | URL bar and button geometry | `test_toolbar.c`, 23 checks over a width sweep |
| `http.c` | request building, response parsing, gzip | `test_http.c`, 214 checks |
| `uni.c` | UTF-8 decoding and folding to ASCII | `test_html.c` |
| `html.c` | streaming HTML parser | `test_html.c`, 97 + invariants |
| `layout.c` | wrapping, styles, images, hit testing | `test_layout.c`, 249 checks |
| `page.c` | checkpoint index, scroll arithmetic | `test_page.c`, 193 checks |
| `find.c` | find in page | `test_find.c`, 62 checks, through `page.c` and `layout.c` |
| `bookmark.c` | the bookmarks file and `about:bookmarks` | `test_bookmark.c`, 31 checks |
| `imgdec.c` | a picture decoded into its box a slice at a time | `test_imgdec.c`, 1117 checks |
| `tls_crypto.c` | HMAC, HKDF, key schedule, AEAD | `test_tls_crypto.c`, 38 checks |
| `tls.c` | record layer, TLS 1.3 handshake | `test_tls.c`, live handshakes against OpenSSL |
| `der.c` | DER reader | `test_x509.c`, plus a mutation sweep under ASan |
| `x509.c` | certificate parsing, hostname matching | `test_x509.c`, 54 checks vs real certificates |
| `rsa.c` | PKCS#1 v1.5 and PSS | `test_rsa.c`, 20 checks |
| `ecdsa.c` | P-256 and P-384, software and hardware paths | `test_ecdsa.c` 10, plus 10 through a model of `rtl/montmul.v` |
| `sha384.c` | SHA-384 | `test_sha384.c`, 3 published vectors |
| `verify.c` | chain building and validation | `test_verify.c`, 44 checks |
| `web.c` | window, transport, fetch service | nothing. It needs the machine. |

Also outside this directory but load-bearing here:
`sw/common/zinflate.c` (30 checks against real gzip data),
`sw/common/zedit.c` (17), and `rtl/tests/tb_montmul.v` (51 products
in simulation).

**`web.c` remains untested by anything but the board**, and that is
where most of the bugs found on hardware have been -- spool handles,
fetch state, and which buffer a callback writes to.

```
cd sw/apps/web
make test                                  offline, always runs
make test-tls                              live handshake against OpenSSL
make test PAGES="$(ls ~/pages/*.html)"     invariants on real pages
make render DOC=~/pages/wikipedia.html && display /tmp/web.pbm
```

### What to expect on first run

`run net`, then `run web`, then press `g`.

Keys: arrows and PageUp/PageDown scroll, Home/End jump, Tab selects a
link, Enter follows it, `g` or Ctrl+L focuses the URL bar, `b` or
Backspace goes back, `f` forward, `r` reloads. In the URL bar, Enter
navigates and Escape restores what was there. Ctrl+F finds, Ctrl+D and
Ctrl+B bookmark, Ctrl+S saves -- see "Keys" at the top.

The mouse works on links, images, the URL bar, the Back and Forward
buttons, and the scrollbar, and the wheel scrolls three lines a notch
(the notches of a fast spin are added up and scrolled once, since each
scroll repaints the page).

`/data/web/roots.der` must be on the card for
HTTPS -- `make roots` builds it, see `sw/apps/web/roots/README.md`.
The clock must be set, which `net` does over NTP; a certificate
cannot be checked for expiry without one and `web` refuses rather
than skipping the check.

Clicking an image box loads the picture in place. Clicking a link
follows it.

### Pictures

A picture is fetched into its own spool (`/tmp/web.spool.img`) like
any other fetch, and then **decoded a slice at a time** from the main
loop, about 20 ms a pass (`imgdec.c` over `sw/common/zimgjob.h`,
[responsive.md](responsive.md)): the page scrolls, redraws and answers
keys while it decodes, the bar says `picture 40% -- Esc stops`, and the
Go button is Stop. **Esc** or **Stop** ends it at once; the page stays
and the box says `stopped -- click to load`. The picture appears when
it is done.

One picture is decoded at a time, as one is held at a time: clicking
another box, following a link, Back, Forward, reloading or opening any
other page drops the one under way. However it ends -- done, failed,
stopped or dropped -- its spool's handle is closed and the file
removed. Clicking the box that is already decoding does nothing.

The decoder runs in a coroutine on an 8KB stack (it uses about 2KB on
the board, PNG; JPEG about 0.5KB), which with its state and the 2KB
chunk being read is 10KB of `.bss`; it allocates nothing.
`tests/test_imgdec.c` (in `make test`) checks that a picture decoded in
slices is the picture decoded in one call (JPEG, PNG, PGM, in three box
sizes), that stopping it at thirty-odd points, or starting the next
picture over it, leaves no file open and no spool behind, and that a
spool that is not a picture fails and is cleaned up.

An SVG is rendered a slice at a time when it arrives ("SVG pictures in
slices", under For developers): Escape stops it.

Things that are known-missing rather than broken:

- **No text in SVG.** `<text>` needs font metrics, and every
  substitute gives a diagram whose labels are wrong rather than
  missing. Unknown elements are skipped, not fatal.
- **One image at a time.** A decoded bitmap is the size of its box
  and there is no dynamic memory, so clicking a second image
  replaces the first.
- **Fragment links jump to the top**, because there is no anchor
  index yet.
- **One socket**, so no parallel fetches (browsing and SSH no longer
  exclude each other). `web` now keeps that one connection alive
  across same-host requests rather than reopening it, and gives it
  back after ten idle seconds -- see [http.md](http.md).
- **No TLS session resumption**, so a redirect to a DIFFERENT host
  pays for a full handshake. `google.com` to `www.google.com` is two.
  See [tls_resumption.md](tls_resumption.md).
- **RSA chains are slow.** The hardware multiplier is 384-bit and
  covers ECDSA; an RSA-4096 root takes about 5.5 seconds and some
  servers hang up first.

---

## For developers

How it is built and how it is tested. Nothing here is needed to use it.

### Why no JavaScript

This is the first question anyone asks, so it is settled here rather
than left implied.

A JavaScript engine is not a feature that could be added later if
someone found the time. The smallest credible interpreters are
comparable in size to this entire operating system, and they are the
easy part. A page that runs JavaScript expects a DOM to mutate, a CSS
box model to lay out against, a layout engine that can be invalidated
and re-run, `fetch()` with an origin policy behind it, timers,
promises, and a garbage collector with pauses short enough not to be
noticed. Each of those is a subsystem. Together they are not a
browser feature, they are a different project.

The board this is aimed at has 32MB of RAM and a 1MB kernel pool by
default. A page that needs JavaScript to show its text is a page this
machine cannot show, and pretending otherwise by shipping a partial
engine would produce something that fails in complicated ways instead
of simple ones.

So the decision is permanent, and the design leans into it. Since
there is no script, there is no DOM: the HTML parser (`html.c`)
maintains an element stack and streams out blocks, never building a
tree. That single consequence is what makes it possible to read a
350KB page on a machine with a 1MB pool.

One deliberate consequence in the other direction: `<noscript>`
content **is** rendered. It is the fallback authors wrote for
browsers exactly like this one, and hiding it would be perverse.

For the parts of the web that genuinely require script, the intended
answer is Phase 6 -- an optional proxy running on another machine
that renders a page and sends back something this browser can
display. That keeps the complexity off the board rather than
pretending it does not exist.

---

### Architecture

#### `web` is a service, not just a window

Fetching a URL is at least as useful to the rest of the system as
rendering one. Rather than putting HTTP and TLS into `net` -- which
is a core app that has to stay small enough for a 1MB board -- all of
it lives in `web`, which registers itself as a fetch service.

```
  other app                  web                    net
      |                       |                      |
      |-- Z_STREAM_OPEN ----->|                      |
      |   {url: "https://..."}|                      |
      |                       |-- Z_PORT_CONNECT --->|   raw TCP
      |                       |   {ip, port}         |   (sock.c)
      |                       |<-- Z_PORT_DATA ----->|
      |                       |                      |
      |                       | TLS, HTTP, gzip,     |
      |                       | spool to /ram or card|
      |<-- Z_STREAM_CHUNK ----|                      |
```

So an app that wants an HTTPS request runs `net` and `web` and asks.
It contains no TLS, no certificate parsing, and no HTTP.

The cost is real and worth naming: an app that wants only to fetch a
URL loads all of `web`, including the renderer. `web` is therefore a
32MB-board app; it is unlikely to fit comfortably on Obst. If a
second serious consumer of the fetch service ever appears, the fix is
to split `http` and `tls` out into their own service app and leave
`web` as a renderer that calls it. **The service API is deliberately
addressed by registered name rather than by a hardcoded pid, so that
split costs zero changes in any client.**

#### What `net` gains, and what it does not

`net` needs exactly one addition: a **raw TCP socket provider**, so
that another process can open an arbitrary TCP connection through the
single TCB in `tcp.c`. It is a generalisation of the existing
`handle_telnet_port_connect()` path -- the port state machine, the
transmit queue and the ack-based flow control are already there and
are reused -- and it is behind `NET_SOCK ?= 1` so a small board can
compile it out.

It cannot simply reuse the telnet provider. `telnet.c` escapes a
literal `0xFF` byte as `IAC IAC`, which would corrupt roughly one
byte in 256 of a TLS record.

One socket at a time: `net` relays one. It no longer excludes telnet
or SSH -- `tcp.c` has a pool of connections now
([networking.md](networking.md), "Connections") -- so browsing during
an SSH session works.

#### Everything fetched is spooled

`web` writes every response body to a spool file as it arrives, and
serves the stream to its client from that file.

The spool goes on the **RAM disk** when there is one and the card
otherwise -- `/tmp/web.spool`, falling back to `/tmp/web.spool`. That is
worth thirty times the read speed when re-reading a page to index it;
see [ramdisk.md](ramdisk.md). `web` prints which it chose.

Three things fall out of spooling at all:

- The renderer and an external client use the same path, so the
  public API is the one the browser itself exercises.
- Back and forward are free, and re-rendering at a new window width
  costs no network.
- The connection is never stalled waiting for a slow consumer, which
  matters when the receive window is only as large as the NIC's
  buffer -- see [networking.md](networking.md).

#### Reading a page too large to hold

The document pipeline is modelled directly on `sw/apps/read`, which
already solved this problem for Markdown: keep a **sparse index** of
checkpoints, each a byte offset plus the parser state that went with
it, and reproduce any screen by seeking to the nearest checkpoint and
replaying forward. `html.c` is built to support exactly that. The
mechanism, and the one contract in it that is easy to get wrong, are
described in [html_layout.md](html_layout.md).

---

### TLS, and how it is gated

TLS 1.3 needs `TLS_CHACHA20_POLY1305_SHA256`, and every primitive for
it is already in this tree: X25519, ChaCha20, Poly1305 and BLAKE2b in
`sw/ext/monocypher`, SHA-256 in `sw/common/zsha256.c`, and X.509
parsing and signature verification in `web` itself.

During development there was a window where the record layer worked
and certificate verification did not, gated by a `WEB_TLS_INSECURE`
build flag. **That flag is gone**, along with every code path it
guarded: there is no build of this app that speaks TLS without
checking certificates. `make WEB_TLS=0` builds without TLS at all,
which is the option for a board where the crypto does not fit -- not
a way to switch checking off.

`docs/ssh.md` sets this tree's standard and it is followed here:
refuse, do not warn. A connection that looks encrypted and
authenticates nothing is worse than plain HTTP, because it looks
safe.

### `make check-sources`

Compares the `.c` files in the app directory against `OBJS` and fails
if any is missing.

It exists because `toolbar.c` was written, tested and left out of the
link, and **nothing noticed until the target linker did**. A file that
is compiled by nothing and referenced by nothing produces no error
anywhere: the host tests build their own file lists, and a dry run of
the Makefile happily compiles whatever it is told to.

The same check immediately found three dead files -- `p256.c`,
`p256.h` and a stray duplicate of `tests/test_page.c` -- that had been
unreferenced for many drops.

Host-only sources (`render.c`, `*_test.c`) are skipped by name.

### Scrolling

**Forward is a blit.** Scrolling down -- an arrow, the wheel, Page Down
-- moves the pixels already on the screen up and draws only the lines
that come into view at the bottom, instead of laying out and drawing the
whole body again. `sw/apps/web/bodyview.c`.

Lines here are not one height -- headings use the taller font, an image
is several lines, and blocks have gaps between them -- so the distance to
move is not "lines times a height". `bv_draw()` records, for every
display line it draws, which line it is (block, line within the block)
and where it went, and where drawing stopped. A forward scroll finds the
new top line in that record; its old position is the distance. One
hardware blit moves everything from it to the top of the view, the strip
opened at the bottom is cleared, drawing continues from the first line
that was not on the screen, and the link rectangles move with their
text.

When that cannot be done exactly it is a full draw, as before: the new
top is not on the screen (a jump of a screen or more), the window is
not wholly visible (the hardware would copy another window's pixels) or
is being dragged, its size changed, an image is loading, or a selected
link's box is on the screen (a blit would carry it along).

**Backward stays a full draw.** A line's position after scrolling back
depends on lines that were never drawn, so there is nothing recorded to
move by. The hardware can move content down (`zgfx.h`), so doing it
would mean measuring the lines above first -- a possible next step.

`tests/test_bodyview.c` draws at every starting position down several
documents (headings, lists, `<pre>`, tables, links, a paragraph longer
than the screen, a Gopher menu), scrolls forward by 1, 2, 3, 5, 12 and
20 lines through the blit -- the render harness emulates the hardware,
and refuses it by the same rule -- then draws from scratch at the same
place, and requires the body to be identical pixel for pixel, the
record identical line for line, and the link rectangles identical:
2,166 scrolls. A shift one pixel out, an uncleared strip, or a
continuation one line late each fail it by the thousand.

### The toolbar

An editable URL field, a Go button, and Back and Forward beside it.

```
+----------------------------------------+ +--+ +--+ +--+
| https://en.wikipedia.org/wiki/Main_Page | |Go| | <| |> |
+----------------------------------------+ +--+ +--+ +--+
```

**Go** navigates to what was typed in the field, or -- when the field
just shows the current page -- reloads it, as `r` does. While a page is
loading from the network it becomes **Stop** (a cross), and a click
abandons the load exactly as a failed one ends (`fetch_failed()`:
socket and spool let go, "stopped" on the status line). **Escape** stops
too, when the field does not have the keyboard. The button changes back
by itself when the load ends, however it ends. Name resolution does
not block (below), so a load is stoppable from the first moment.

The URL used to be a label, and opening a page meant `g` and a modal
dialog over the top of it — a step that existed only because there
was nowhere to type. Now `g` (or Ctrl+L, or a click) focuses the
field; Return navigates, Escape puts back what was there.

**While the field has focus, every key goes to it.** Otherwise `g` in
the middle of a hostname would open a dialog and space would scroll
the page out from under what is being typed.

`b` and `f` still work, as do Return for Go and Escape for Stop, so the
buttons are a convenience rather than the only way — which is why a window too narrow for everything drops
the **buttons** and keeps the field.

#### The field is a shared widget

`sw/common/zedit.c`. It was private to `zdialog.c`, whose own comment
set the condition for moving it:

> *"There is exactly one caller ... If a second caller appears, that
> is the moment to move it, not before."*

This is that caller. Moving rather than copying means the next
improvement lands in both — and one arrived immediately: the dialog's
version could not scroll, so a filename wider than the box ran off
the end of its own frame. `tests/test_edit.c` covers the editing and
the scrolling.

#### The button glyphs are testable too, for a reason

The first version of the arrows drew **nothing**. The buttons appeared
as empty frames, and the code -- a loop computing columns and
half-heights inline -- read as though it should work.

So the shape is now `toolbar_arrow_px()`, a pure function, and
`tests/test_toolbar.c` checks that it produces a visible number of
pixels, stays inside the frame, and that the two arrows are **mirror
images**. That last one failed on the first attempt: each triangle was
correct on its own and they were not mirrors, because the span they
occupied was not symmetric about the button's centre line. The fix is
to define one arrow and mirror the coordinate, which makes it true by
construction rather than by two pieces of arithmetic agreeing.

A **disabled** button still shows its arrow, stippled every other
pixel. It used to show an empty frame, on the reasoning that greying
is unavailable on one bit -- but an empty frame does not say "you
cannot go back", it says "this button is broken", which is exactly
how it was reported. On a fresh page both buttons are disabled, so
that was the state a user saw first.

#### The geometry is testable

`toolbar.c` is arithmetic with no window, no framebuffer and no
fonts, so `tests/test_toolbar.c` can sweep it across window widths
from 20 to 800 and check that nothing overlaps, nothing leaves the
window, and `toolbar_hit()` agrees with the drawn rectangles at every
boundary.

That matters because the failure is quiet: **a button whose drawn
rectangle and whose clickable rectangle differ by a pixel works
everywhere except at its own edge**, and nobody reports that. Both
come from `toolbar_geom()`, so they agree by construction rather than
by being kept in step.

#### History

Eight entries, not thirty-two. Each is a `URL_MAX` buffer, so the old
depth was 32KB of `.bss` for something nobody reaches with two
buttons and no menu. The oldest is dropped rather than refusing to
record a new one.

### The arena

web takes one arena at start ([kernel.md](kernel.md#arenas)), 128KB,
and never resizes it: the first 64KB of a page shown as it arrives
(`prog_head`), a 32KB queue for the server's bytes during a handshake,
and the handshake's 32KB stack. Not resizing it matters: a coroutine's
stack must not move. For the same reason web gives the Open and Save
dialogs no `arena_moved`, so they keep to 256 entries here
([widgets.md](widgets.md#big-folders-in-the-open-and-save-dialogs)).
Without an arena (1MB boards) there is no progressive display and the
handshake runs in one call, as before.

### Nothing waits: the handshake in slices

A TLS handshake is seconds of arithmetic on this CPU -- the key
exchange, and the certificate chain's signatures. It ran inside
`tls_feed()`, in the message handler, and for that long web read no
messages: no repaint, no Escape, and wm waiting on a redraw ack.

Now `tls_start()` and every `tls_feed()` until the connection is up run
in a coroutine (`zco.h`) on the arena's stack (`hs_main()`). The
arithmetic has checkpoints -- `z_slice_point()` in the Montgomery
multiplications of `bignum.c` and `ecdsa.c`, and after every Keccak
permutation for ML-KEM (`sw/common/zslice.h`, `zkeccak.c`) --
and `web_slice()` hands control back from one once about 10 ms have
gone; the main loop reads its messages and resumes it (`hs_pump()`).
The server's bytes that arrive meanwhile wait in the queue. Stopping
abandons the coroutine where it stands: between checkpoints it holds no
file and sends nothing of its own, and the next handshake starts over
with `tls_init()`. Once the connection is up the coroutine ends; what
came after the handshake is fed in the main loop, where the page's
callbacks (http, the spool, `fetch_failed()`) always run. Each
handshake logs how much of the stack it used.

`tests/test_rsa.c` verifies a 2048-bit signature in a coroutine that
hands back at every checkpoint, and checks the answers are the same.

With the handshake and the name lookup both answered as messages, the
drain of the mailbox before a new fetch went too: it threw away keys
and clicks (Escape among them) while it emptied the queue of the old
connection's data, which the `Z_PORT_DATA` handler drops by its
`conn_id` anyway.

### SVG pictures in slices

`img_render_svg()` runs `z_svg_render_bitmap()` through `z_slice_run()`
(`zslice.h`) on a 16KB stack: zsvg has checkpoints at each element and
every 16 rows of a large shape, wm is answered between slices, Escape
stops it, and other messages wait, in order, for the main loop
(`next_msg()`).

### Progressive display and name lookup

**Names.** `z_dns_resolve()` (`sw/common/zdns.c`) sends the question
and then reads messages until the answer comes, throwing the others
away -- fine for a command, wrong for a window. `web` instead calls
`z_dns_ask()`, which sends the question and returns a tag, and hands
each `Z_NET_DNS_RESOLVE_REPLY` to `z_dns_reply()`, which says whether
it is this question's answer (1), a failure (-1), or someone else's
(0). The main loop gives up after `DNS_WAIT_TICKS` (six seconds) and
wakes four times a second while a question is out. `z_dns_resolve()`
is now built on the same two calls.

**The page so far.** The body is still spooled to the card, as before.
The first `PROG_HEAD` bytes (64KB) are also kept in memory, and while
the transfer runs `spool_read()` serves `page.c` from that copy, so
indexing and drawing never wait on a card handle that the download is
writing. `page_set_size()` grows the document as bytes arrive; the main
loop indexes what is there (a stall guard stops it re-trying a slice
that has not grown) and redraws on a throttle. When the transfer ends,
reading switches to the spool file and the index continues from where
it was. A page larger than 64KB is shown up to that much while loading
and the rest once it completes. A Gopher menu or Gemini page starts
showing at the converter's first output (`sw_out()`, `prog_begin()`):
a redirect or a question produces none.

A failed or stopped transfer reopens the spool for reading and goes to
`W_INDEXING` with what it has, rather than discarding it.
`tests/test_page.c` indexes a head and then the whole, and checks the
result is the same as indexing the whole at once.

---

## Implementation notes

Measurements, bugs and decisions from its development, kept for whoever
works on it next.

### The head that never was

The first version of the page head was `malloc(64KB)`, out of web's
stack and heap of 64KB (`APP_STACK`). It could not succeed on the board,
so pages appeared only when complete there, while the host tests -- with
a host's heap -- showed them arriving. It is in the arena now.

### Phases

| Phase | Contents | State |
|---|---|---|
| 1a | URL, UTF-8 folding, HTML parser, layout engine, host tests, off-device renderer | **done** |
| 1b | Raw socket provider in `net`, fetch-service protocol, HTTP/1.1 client | **done** |
| 1c | The app: window, URL bar, checkpoint index, scrolling, link navigation, the fetch service | **done** |
| 2 | TLS 1.3 record layer and handshake | **done** |
| 3a | DER reader and X.509 parsing, hostname matching | **done** -- see [x509.md](x509.md) |
| 3b | RSA, ECDSA P-256 and P-384, SHA-384 | **done** -- see [x509.md](x509.md) |
| 3c | Chain validation, root store on the card | **done**. `WEB_TLS_INSECURE` is gone |
| 3d | Hardware Montgomery multiplier | **done** -- `rtl/montmul.v`, see [crypto_hw_options.md](crypto_hw_options.md) |
| 4a | HTTP keep-alive, RAM disk, indexed trust store, editable URL bar with history | **done** |
| 4b | gzip (`Content-Encoding`) | **done** -- `sw/common/zinflate.c`, see [http.md](http.md) |
| 4c | Image placeholders, loaded in place on click | **done** -- see [html_layout.md](html_layout.md) |
| 5a | PNG decoding | **done** -- see [png.md](png.md) |
| 5b | SVG rendering | **done** -- see [svg.md](svg.md) |
| 5c | TCP out-of-order reassembly | written, tested, and OFF -- see [networking.md](networking.md) |
| 5d | TLS session resumption | see [tls_resumption.md](tls_resumption.md) |
| 5e | Progressive rendering, reader mode, anchors, GET forms, bookmarks, find-in-page, saving, a real cache | bookmarks, find in page and saving to disk **done**; the rest open |
| 6 | Optional off-board proxy for the scripted web | |

#### Where the time goes

Measured on Lakritz loading `en.wikipedia.org/wiki/Main_Page`, 258KB
of HTML:

| | |
|---|---|
| HTML parse and index | ~12.5s |
| body transfer | ~10s (62KB on the wire, gzipped) |
| TLS handshake | ~14s, of which ~10s is certificate verification |
| storage, DNS, connect | under 1s |
| **total** | **~36s** |

It started at **100s**. Three changes did most of that: a hardware
Montgomery multiplier (verification 36s -> 10s), gzip (body 23s ->
10s), and matching the TCP window to the NIC's buffer, which stopped
the transfer failing outright.

What is left is independent of each other: the **HTML parser** (pure
CPU, no data cache), **TCP reassembly** (which would let the window
exceed the NIC buffer), and **RSA** verification on sites that use it.

#### Known risks, ranked

Written before any of this ran. Kept, with what actually happened.

1. **`net`'s TCP was written for a LAN.** *Correct, and the biggest
   one.* But the mechanism was not what this predicted: throughput is
   bounded by the NIC's receive buffer, not by round-trip time, because
   there is no out-of-order reassembly and a frame the hardware cannot
   hold is discarded along with everything behind it. See
   [networking.md](networking.md).
2. **One TCB.** *No longer true: `tcp.c` has a pool, and browsing
   during an SSH session works.* Still no parallel fetches -- `net`
   relays one socket. `web` now keeps that one
   connection alive across same-host requests rather than reopening
   it.
3. **X.509 parsing is attacker-controlled DER.** *Still true, still
   the right worry.* `der.c` has a mutation sweep under ASan;
   `sw/common/zinflate.c` joined it as a second attacker-controlled
   parser and got the same treatment.
4. **Card I/O may dominate page load.** *Wrong.* Storage is well under
   a second. The HTML parser is 12s and the body transfer is 10s;
   spooling never showed up.

The one nobody wrote down: **certificate verification**, which was 36
of the first 85 seconds and needed a hardware multiplier to fix.

---

### What is most likely to be wrong

In rough order of my own confidence:

1. **`tcp.c` over the open internet.** *Measured since: roughly
   25KB/s against a real host, about 1% of the 10Mbit link.* The
   window is now matched to the NIC's receive buffer, which stopped
   transfers failing; out-of-order reassembly is what would raise the
   ceiling. See [networking.md](networking.md).
2. ~~The blocking DNS resolve in `start_fetch()`.~~ Fixed: the
   question is sent with `z_dns_ask()` and the answer arrives as an
   ordinary message, so the window keeps answering `wm` while it
   waits. See "Progressive display and name lookup" under For
   developers.
3. **Card I/O.** Every byte goes to the spool and comes back out of
   it over an SPI SD interface. `page.c` seeks only when the
   handle is not already in the right place, which is the same
   optimisation `read` needed, but it has not been measured here.
4. **The service provider's stream path**, which is the least
   exercised code in the drop -- the browser itself does not use it.

Three of the bugs found while writing this were found only by the
invariants in `test_html.c` and `test_page.c`, and none by a unit
case: the parse from the start was correct every time. A fourth --
a checkpoint table that filled with duplicates until the replay
stride reached 128 -- was not caught by any assertion at all, only by
printing the numbers. That one is now asserted.
