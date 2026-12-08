# bbs: a bulletin board system, and fed: federation

**Status: being built, in phases. Phases 1 (netserve), 2 (term), 3
(the BBS core) and 4 (messaging) are done: the BBS runs, on Zeitlos and
on Linux, with accounts, bulletins, forums, private mail, a new-scan,
who's online, profiles and sysop tools. Federation is next.** This page is the plan, the decisions behind
it, and -- from "Running it" down -- the BBS as it is. Each phase
updates it as it lands. The Linux server: [bbs_linux.md](bbs_linux.md).

The motivating deployment is **Machdyne BBS**, `bbs.machdyne.com`,
which currently runs Mystic and will move to this software -- hosted
on a Linux server for availability and more simultaneous callers --
with the sysop's own Zeitlos machine running a second node, not
necessarily reachable from the internet, that is fast to use locally
and whose posts go out to the network.

## What it is

- **`bbs`** (`sw/apps/bbs`): the BBS. A port provider, `bbs0`, reached
  over telnet and SSH through [netserve](netserve.md) (`noauth`
  listeners), or locally with `port bbs0` in `term`. Users and
  passwords, system bulletins at login, private messages, message
  forums, door games. No file areas (below: "Files").
- **`fed`** (`sw/apps/fed`): federation. Signed objects on topics,
  exchanged between nodes that each choose their own peers -- a
  publish/subscribe network with no master instance, of which forum
  posts are one kind of object.
- **Portable.** Both have a core that includes no Zeitlos headers, and
  a thin platform layer: one for Zeitlos, one for Linux. The same data
  directory works on either.

## Decisions so far

| | decided | why |
|---|---|---|
| Reaching it | netserve `noauth` listeners; the BBS logs callers in itself | telnet needs an in-band login anyway, so SSH does the same: one login path. No delegation protocol between netserve and the BBS |
| SSH without credentials | accept `none`, any password, any key ([netserve.md](netserve.md#noauth)) | every client connects, whatever it tries first; the session is still encrypted |
| Safety of `noauth` | sessions are marked unauthenticated; shells refuse them ([ports.md](ports.md#who-is-connecting)) | a misconfigured listener fails closed, in the program that would hand out a shell |
| Config lists | `;`-separated | commas are legal in FAT names |
| Passwords | salted, iterated SHA-256 | simple and enough for a BBS; `zsha256` is already here. No Argon2 |
| Screens | one design for every terminal, VT100: layout, menus and meaning carried by text, position, reverse video and bold; no colour. Box drawing in UTF-8, which `term` draws ([terminal.md](terminal.md#line-drawing)); CP437 for callers who ask for it | `term` is 1bpp; the same screens must work there and in SyncTERM |
| Charsets | UTF-8 inside; per caller UTF-8, CP437 or ASCII at the edge | SyncTERM and friends expect CP437 |
| ANSI art | optional sysop files, not designed around | colour art does not survive 1bpp; shade blocks (dithered) do |
| Federation | a native protocol first; an FTN gateway optional, later | no master, peers chosen locally, reliable after downtime. FidoNet's addressing is assigned hierarchically. ActivityPub needs an always-on HTTPS server and is push-based |
| Federated content | typed, signed objects on topics (pub-sub): messages and events, not files | door leagues, bulletins, node lists, announcements (a Zeitlos update, told to the OS itself) ride the same network |
| Files | **not carried** -- neither file areas in the BBS nor files over fed | too big for LoRa, and the web, FTP and the like move files better. Perhaps later as an optional feature for other networks: off by default, sizes limited -- and not on ours |
| Doors | last: after the live server and the rest of federation; correspondence chess as a demo | |
| Names | the apps: `bbs`, `fed`. The network defined by Machdyne's node list: open ("Timeless Network" is a candidate). The protocol: to be named before phase 5 fixes it in the handshake | |

## Phases

| # | phase | status |
|---|---|---|
| 1 | **netserve**: listener lists; per-listener `noauth`, `any`, `subnet`; SSH `noauth`; the identity map; shells refuse unauthenticated sessions; `apps.netserve.ssh_sessions` | **done** -- [netserve.md](netserve.md) |
| 2 | **term**: private modes (`CSI ? 25 l` used to print), save/restore cursor, insert/delete/erase character, the cursor-position report and device attributes answered, DEC special graphics, RI/IND/NEL, SU/SD, full reset; box drawing, blocks and shades as cell codes, drawn at the cell size with dithered shades | **done** -- [terminal.md](terminal.md#escape-sequences-the-emulator-implements) |
| 3 | **BBS core**: portable core and platform layers (Zeitlos, Linux); `bbs0` with one state machine per caller; the output layer and terminal detection; users, signup, login; bulletins; menus; profiles; who's online; the local sysop; config; Linux deployment (systemd, OpenSSH `ForceCommand`) | **done** -- below, and [bbs_linux.md](bbs_linux.md) |
| 4 | **Messaging**: message base (append-only log and index, one writer), private mail, forums, new-scan, last-read, reader, editor with quoting | **done** -- "Messages", below |
| 5 | **fed core**: objects on topics with signatures chosen per post, node lists under a publisher key, the post-quantum session, the store, catch-up after downtime, outbound-only nodes, the local interface -- [fed.md](fed.md) | **done** on Linux and Zeitlos (zfed 2); zfed 1 had first light on hardware |
| 6 | **Federated BBS**: forums over fed; mail between nodes, sealed; cancels and moderation; retention | **done** ("Federation", below): the BBS keeps its posts, `fed` lets them go; a forum carried later gets its history. (No posting as someone on another node: an address is `handle@node`, and each node vouches only for its own users) |
| 7 | **Network profiles** -- LoRa's groundwork: a network's maximum object size, the signatures it requires and whether it takes radio posts, in its node list; a link's size limit, per peer (fed.md, "Profiles and links") | **done** |
| 8 | **The live server**: bbs.machdyne.com configured and running -- the BBS and `fed` on Linux, the end-to-end zfed test with a Zeitlos board | **done**: posts and lists between a board and the server |
| 9 | **More over fed**: network bulletins; **events** -- announcements to the OS itself (a Zeitlos update, say), signed by a publisher the network names; **LoRa** through `mesh`; an optional FTN gateway | |
| 10 | **Doors**: the door protocol, a `zdoor` helper, dropfile, relay and time limits; blackjack, then a multiplayer poker table; door leagues; correspondence chess, as a demo | |

**No migration** from the Mystic BBS: its users will be asked, on the
old board, to make new accounts; its messages kept as a plain text
archive, for history, not imported -- they would not be linked to users.

**Files** are not planned: not file areas, not files over fed (the
decision above). If other networks want them, they could come later as
an optional feature, off by default and size-limited, and not enabled
on ours.

## What the platform imposes

Found while planning, and worth knowing before any code:

- **Callers at once:** eight TCP connections in the system, two kept
  for outbound; netserve holds six sessions, SSH ones from its pool of
  `apps.netserve.ssh_sessions`. Four to six callers on a large board,
  two or three on a 1MB one -- the Linux host is for more.
- **One process, a state machine per caller.** No threads; anything
  that blocks (a hash, a file read) pauses every caller briefly.
- **Files:** FatFs with eight handles for the whole system, no locking,
  and no rename of a file open for writing
  ([filesystem.md](filesystem.md)). Open briefly; append-only logs whose
  index is written last; write-then-rename; one writer per file.
- **The screen is 80x25**: netserve refuses NAWS, and `term` is that
  size.
- **Throughput** is about 11 KB/s ([networking.md](networking.md#known-limits)).

## Running it

### On Zeitlos

`bbs` is an app (`sw/apps/bbs`) that registers the port `bbs0`. Its
files live in one directory, `/data/bbs` unless `apps.bbs.dir` in
`/sys/zeitlos.cfg` says otherwise ([config.md](config.md)); it makes the
directory on first start. For callers from the network, a `noauth`
listener in netserve ([netserve.md](netserve.md#listeners)):

```
apps.netserve.telnet: 23 repl0; 2323 bbs0 noauth any
apps.netserve.ssh: 22 posix0; 2222 bbs0 noauth any
```

netserve starts `bbs` when the first caller arrives, so nothing else is
needed for them. **Locally**, start it yourself -- `run bbs` in posix,
`(run "bbs")` in the REPL -- then `port bbs0` in `term`'s Open bar
(`term`'s Open bar connects; it does not start programs,
[terminal.md](terminal.md)). A local call is like any other: it logs in.

**At every start, with its zfed node:** Settings, **Services**, *BBS*,
Turn on ([settings_app.md](settings_app.md), "Services") -- `fed` and
`bbs` from then on, and now. The card's `bbs.cfg` connects the BBS to
`fed0`; joining a network is then the BBS's own Sysop, Network
([quickstart.md](quickstart.md)).

The **first account made is the sysop's** (level 255, the `S` item on
the menu): make yours before you open the listener to the world.

`bbs` is in the LARGE memory tier (see "Memory" below).

### On Linux

The same core as a server: telnet itself, SSH through OpenSSH, local
calls through `bbs --connect --local`. [bbs_linux.md](bbs_linux.md).

### The data directory

Everything the BBS keeps, in one place, the same on either platform --
copy it between a card and a server and it works:

| | |
|---|---|
| `bbs.cfg` | settings (below). Optional |
| `users.dat` | the accounts, 256 bytes each (below) |
| `bulletins/` | `*.txt` and `*.ans`, shown in name order |
| `text/` | screens that replace the built-in ones: `welcome.txt`, `menu.txt` |
| `forums.cfg` | the forums (below); a first one is made if missing |
| `node.id` | this BBS's id, 16 hex digits, made once (below) -- keep it with the messages |
| `msgs/` | each area's `.log` (the messages) and `.idx` (its index) |
| `lastread/` | `<user id>.txt`: where each user is in each forum |
| `forums-removed`, `forums-dropped` | forums deleted (to bring back) and network forums dropped (not carried again) |
| `net-forums`, `net-forums-<network>.json` | the networks' forums, as they last arrived; as last published (the publisher) |
| `join-requests-<network>`, `leave-requests-<network>`, `nodes-disabled-<network>` | a publisher's queue, and the nodes it disabled |

`sw/apps/bbs/data` is a starting point: a commented `bbs.cfg`, a first
bulletin, and a note on `text/`.

## Configuration

`<datadir>/bbs.cfg`, `key: value` lines like `/sys/zeitlos.cfg`. Not keys in
`/sys/zeitlos.cfg` itself, because the same directory has to work on a
Linux server, which has none. A `#` with blanks on both sides starts a
comment, so `name: Board #1` keeps its `#1`. Unknown keys are logged and
ignored; numbers are clamped to their range. Read at start.

| key | default | |
|---|---|---|
| `name` | `Zeitlos BBS` | on every title bar and the welcome screen |
| `sysop` | (none) | shown on the welcome screen; informational -- the sysop is whoever has level 255 |
| `nodes` | 4 | callers at once, 1-16. On Zeitlos each is ~5KB, and netserve's six sessions are a limit anyway |
| `new_users` | `yes` | may callers make accounts (`NEW` at the prompt) |
| `idle_minutes` | 15 | logged in and silent this long: goodbye |
| `login_seconds` | 120 | to get logged in (with some grace while typing) |
| `pw_iterations` | 2000 | SHA-256 rounds for passwords set from now on (below) |
| `new_level` | 10 | a new account's level |
| `fed` | (none) | where this node's `fed` is: a socket path on Linux, `fed0` on Zeitlos ("Federation") |
| `sign_allowed` | all four | the signatures callers may choose: `none ed25519 ml-dsa-65 slh-dsa-sha2-128s` |
| `sign_default` | `ml-dsa-65` | what Enter sends with; one not allowed falls back to the strongest that is, short of SLH-DSA |
| `radio` | `no` | may callers ask for a post to go by radio too |
| `radio_max` | 1000 | a radio post's subject and text, in characters (50-3000) |

## Callers' terminals

Every call starts with one question to the terminal: the BBS prints
`─` (three bytes of UTF-8) and asks where the cursor went (`CSI 6n`).

| answer | means | from then on |
|---|---|---|
| column 2 | the three bytes were one character: UTF-8 | UTF-8, ANSI |
| column 4 | three characters: an 8-bit terminal | CP437, ANSI -- SyncTERM, NetRunner, the DOS tradition |
| none in 2.5 s | no ANSI | plain ASCII: line drawing as `- \| +`, no escape sequences at all |

With an answer, a second question finds the screen's size (the cursor
sent to 999;999). Zeitlos's own `term` answers both since phase 2. A
terminal that answers nothing shows `─` and a few characters of the
question as a little noise before the welcome screen; that is the price
of asking, and why it is asked once.

Each user can override what was found, in **Profile and terminal**:
characters (detect, UTF-8, CP437, ASCII) and rows. The profile screen
has a box test -- two boxes and four shades -- to see which is right.

Input is translated too: a CP437 caller's `ü` (0x81) arrives as ü, so a
handle typed on SyncTERM is found when typed on `term`.

## Screens

**VT100, every screen.** A screen's meaning is in its text, its layout,
reverse video and bold -- no colour: Zeitlos's own `term` is one bit
deep, and every screen has to read the same there. The escape codes
used are VT100's alone: cursor position, erase, bold, reverse.
Characters are the ones every terminal here can draw: Latin-9 and line
drawing -- **not** an em dash or curly quotes, which `term` would show
as its missing-glyph box (the tests check for that) -- and key hints
are words, `Up/Dn` and `PgUp/PgDn`: CP437 has its arrows among the
control characters.

**The look:** a title bar across the top in bold reverse video, ` name
│ where you are`, with a count or the time at its right end; the keys
on the bottom line, under a rule. **Lightbars** everywhere a caller
chooses -- the main menu, the forum list, the message list, the
profile, the sysop's menu: a reverse-video bar moved with Up/Down
(PgUp/PgDn, Home, End), Enter to choose. Every item keeps its hot key,
so a caller who types letters sees no difference. The bar stops at the
ends: never round from the first item to Goodbye. Without ANSI, menus
are lists with `[K]` keys and a prompt.

**Pipe codes** in bulletins and `text/` screens -- the codes Mystic,
Renegade and friends use, so imported text keeps its look:

| code | |
|---|---|
| `\|00`-`\|15` | colours, DOS order: the bright ones (`\|08`-`\|15`) bold, the rest normal |
| `\|16`-`\|23` | background colours: nothing, on VT100 |
| `\|CL` `\|CR` | clear the screen; a new line |
| `\|BN` `\|SN` | the BBS's name; the sysop |
| `\|UH` `\|ND` | the caller's handle; their node |
| `\|DA` | the date and time now, UTC |
| `\|RV` `\|RO` | reverse video on, off -- ours |
| `\|\|` | a `\|` |

Anything else after `|` is shown as it is. On VT100 the colour codes
become bold (`|08`-`|15`) and normal (`|00`-`|07`); backgrounds do
nothing.

**Text from callers is never interpreted.** A handle, a location --
anything a caller typed -- is written without pipe codes and without
control characters, so nobody can clear everyone's screen from their
profile. The line editor refuses control characters as they are
typed, and handles refuse `|` and `@` outright (the latter joins a
handle to its BBS, phase 6).

**Bulletins** are `bulletins/*.txt` (UTF-8, pipe codes) and `*.ans`
(CP437 ANSI art: escape sequences passed to ANSI callers, dropped for
others; a SAUCE record is not shown). They are shown in name order,
titled by their name without a leading number: `01-house_rules.txt` is
"house rules". At login a caller sees the ones **changed since their
last call** -- all of them the first time -- and `B` shows them all.
Long ones are paged: Enter goes on, Q stops.

**The sysop's screens**, in `text/` (UTF-8, pipe codes; one screen each):

| file | |
|---|---|
| `notice.txt` | a notice in a frame on the welcome screen, above the login prompt -- "the BBS has moved", say. A first line `# Title` titles the frame |
| `welcome.txt` | replaces the welcome screen whole (the node line and the notice go with it) |
| `menu.txt` | replaces the main menu (list the keys yourself) |

## Arriving

After login, and after any new bulletins: **what is new** -- letters,
messages and in how many forums, replies to you -- then the **last
callers** and the **one-liners**, as many as the screen has room for.
`N` starts the new-scan from there, `Y` the replies to you, `O` the
one-liners; Enter goes to the main menu.

- **Last callers** (`C` on the main menu): the last 20 logins -- handle,
  location, when, telnet or ssh -- in `<datadir>/callers`.
- **One-liners** (`O`): a wall of lines of at most 70 characters, the
  last 30 kept, in `<datadir>/oneliners`. Anyone logged in adds one
  (`A`); the sysop sees them numbered and deletes one by its number
  (`D`).
- **Replies to you** (`Y`): the replies to your posts, in every forum,
  that you have not seen -- read one by one, like the new-scan. Reading
  them does not mark the rest of a forum read: the replies have a
  position of their own, a second number on the forum's line in
  `lastread/<id>.txt` (`general 12 30`). The main menu shows how many
  are waiting.

Both files are text, a line a record, fields separated by tabs; each is
rewritten whole, to a new file renamed into place.

## Messages
## Messages

### Forums

`<datadir>/forums.cfg`, one forum a line, fields separated by `;`:

```
# tag; name; level to read; level to write; description
general; General; 0; 10; Anything at all
announce; News; 0; 255; From the sysop
```

The **tag** is the forum's identity -- its files are `msgs/<tag>.*`, and
it will be its name on the network (phase 6) -- so it is lower-case
`a-z 0-9 - _`, at most 16, and never reused for something else.
The name and description are for people and can change. `mail` is taken.
Up to 31 forums; the order of the file is the order on screen. Read at
start. A missing file is made with `general` and `zeitlos`.

**Nobody needs to edit it by hand: Sysop, `F` Forums** -- a list of the
forums, each with its levels and its network topic or "local":

- **`A`** add one (its tag, name, description, levels); **`E`** or Enter
  change one (everything but its tag, which names its files);
  **`[` `]`** move it up or down.
- **`D`** delete one: **its messages are kept** (`msgs/<tag>.*`), and
  its line goes to `<datadir>/forums-removed`. **`R`** lists the removed
  ones -- and messages on disk that no forum has (a `forums.cfg` edited
  by hand) -- and Enter brings one back, as it was. A tag a removed forum
  had is not given to a new one: its messages would become the new
  forum's.
- **`T`**: a federated forum made local again (its messages stay), or --
  on the network's publisher -- a local one put on the network, as
  `<network>/forum/<tag>`.
- **`N`** (a BBS in a network it does not publish): the network's forums
  ("The network's forums", below).

Each change is written at once, **and only that forum's line changes**:
comments, blank lines and the order of everything else stay as they
were (a comment goes with the forum line after it); a deleted forum's
line goes, new ones go at the end; the old file is replaced by renaming,
never half-written. A deleted forum stays in memory, hidden, until the
BBS restarts -- no forum changes its number under a caller reading one --
and a caller in it is sent to the menu; it is not deleted while someone
is writing in it.

A caller sees the forums their level may read, numbered as they see
them; `W` appears only where they may write.

### Reading

- **`F`: the forums**, with how many are new and in all. Enter (or the
  forum's number) opens its **message list**.
- **`M`: your mail** -- the same list, of the letters addressed to you.
- **`N`: the new-scan.** Unread mail first, then every forum with
  something new, message by message. `Q` stops.
- **`Y`: replies to you** (above, "Arriving").

**The message list**: number, `*` for new, writer, `≈` if its writer
asked for radio, subject, date. It opens with the bar on the first new
message, or the last one; coming back from a message, on that message.
Up/Down move the bar, PgUp/PgDn a page, Home and End; Enter reads;
**a number typed and Enter** jumps to that message. **`/` finds**: text
typed on the bottom line, Enter, and the bar goes to the next message
whose writer or subject has it (ASCII letters in either case), round to
the start past the end; `/` and Enter alone finds the same again, Esc
gives up. `W` writes (where the caller may), `N` goes on to the next
forum with something new, `Y` shows only the replies to you in this
forum (`Y` or `Q` again for all), `Q` goes back. Moving the bar redraws two rows, not the screen.
Without ANSI the list is printed a page at a time: a number reads that
message, Enter turns the page, `P` turns back.

**The reader**: the header in a frame -- writer, date, subject, the
signature (federated forums), where it sits in its thread (`reply to
#202 · 3 replies`), or the recipient of a letter -- and the text in a
window under it that scrolls, the header staying put; the line under
the window says how much more there is.

| | |
|---|---|
| Right, Left (`N`, `P`), Enter | the next and previous message |
| Up/Down, PgUp/PgDn, Home/End, Space | the text; Space at its end goes on to the next message |
| `[` | the message this one replies to |
| `]` | its first reply -- or, with none, the next reply in the thread |
| `J` | jump to a message by its number |
| `L`, `Q` | the list, the bar on this message |
| `R`, `D` | reply; delete |
| `?` | the keys, in the window, until the next key |

At 40 columns (a board's own terminal) the frame has one column:
writer, subject, and the date with the signature in short; the thread
is under `[` and `]`. Without ANSI: the header, the text a page at a
time, and a prompt with the same keys.

**Message text is a caller's text** and is shown as it is: pipe codes
are not interpreted, control characters are not sent. Colours in
imported messages would need a decision of their own (there is no import: see "No migration").

**Last read** is kept per user per forum, in `lastread/<id>.txt`
(written to a new file and renamed over the old, when leaving a forum
and when logging off). A forum's "new" count is the messages after it,
deleted ones included. Mail is "read" by a flag on the letter itself.

**Deleting** is marking: the message stays in the log, flagged in the
index, and is skipped from then on. Its writer may delete it, the
recipient of a letter may, and the sysop may delete anything.

### Writing

`W` in a forum's list, or in the mail's (which asks for a handle
first), or `R` on a message. A reply takes `Re:` and the subject, is
addressed back to the writer of a letter, and may quote the original.

**Full-screen, with ANSI**: [zetta](zetta.md), nano-style -- To (for a
letter, checked against the users when it is left, and again on
sending) and Subject at the top, the text wrapped as it is typed, the
keys along the bottom:

| | |
|---|---|
| `^S` (or `^Z`) | posts -- Send, for a letter |
| `^Q` | (a reply) the quote window: the original's lines, Space to choose, Enter to put them in after `> ` (`>` before a line already quoted) |
| `^X` | leaves -- asking "Discard this message?" when something is written |
| `Esc` | a menu of everything |

It is stored as lines of at most 79 columns, the same way on as the
line editor's `/s`: local forums, mail and federated forums alike. A
paste of any length arrives whole: the editor takes 256 bytes at a
time, and the BBS hands it a long paste in pieces (it took 512 bytes of
a network read and lost the rest).
While writing, a caller's text (6 KB on Zeitlos) and ~5 KB for the
editor, its cut buffer and the original replied to are allocated, and
freed when the writing ends or the caller hangs up (`tests/test_bbs.c`
measures the heap across a hang-up mid-message).

**A line at a time**: without ANSI, and for anyone who chooses it in
their profile (`P`, then `E`: "Editor: full-screen, or a line at a
time"). It works on every terminal:

| | |
|---|---|
| a line and Enter | adds it; a word that would pass 76 characters moves to the next line by itself |
| `/s` | saves |
| `/a` | abandons |
| `/l` | lists what is written, numbered |
| `/d 3` | deletes line 3 |
| `/?` | the help |

A message is at most 200 lines and 8 KB (6 KB on Zeitlos); the editor
says when it is full. Its buffer exists only while someone writes, and
is freed however the writing ends -- saved, abandoned, or the caller
hanging up.

### Storage

Each area is two files, and the BBS is their only writer:

- `msgs/<tag>.log`: the messages, appended, never rewritten. Each is
  `ZM1 <length>`, `key: value` headers, a blank line, and the body --
  plain UTF-8, readable with any viewer:

  ```
  ZM1 184
  id: aa55d96374bb5231:general:2
  from: Anna
  from_id: 2
  subject: Re: First post
  date: 1790505396
  reply: 1
  reply_id: aa55d96374bb5231:general:1

  Phil wrote:
  > Hello from telnet.

  Hi Phil!
  ```

  Headers this version does not know are kept and ignored, so later
  versions can add some. A header value is one line: a newline in one
  becomes a space, so a subject cannot forge a `from:`.
- `msgs/<tag>.idx`: 32 bytes a message -- where it is in the log, its
  length, date, writer, recipient, what it replies to, and its flags
  (deleted, read) -- so lists and scans need not read the log.

**The log is written before the index.** A crash between the two
leaves the log ahead; at start, each area's index is compared with its
log and the missing messages indexed from it. Only whole records count
-- one that parses, fits, ends with its newline, and is followed by the
end of the log or another record -- so a torn write is not taken for a
message; the next message is written over it. Index entries that point
past the end of the log (a log restored from an older copy) are
ignored, and logged.

**Message ids** are `<node id>:<area>:<number>`: where the message was
written, and its number there. Unique without anyone handing numbers
out. `node.id` is 16 random hex digits made when the BBS first starts;
**keep it with the messages** -- copied to a new machine, the board is
the same board. (This BBS node id is the BBS's own, not `fed`'s.) A reply names what it
answers both by number (`reply`, meaningful here) and by id
(`reply_id`, meaningful anywhere).

## Federation

A forum can be carried over zfed ([fed.md](fed.md)): posts written on
any node of the network appear on all of them, signed as their writers
choose. Letters go between nodes too, sealed. On Linux and on Zeitlos.

**Configuring: two files, both needed.** `bbs.cfg`'s `fed:` line says
where this node's `fed` is, and a forum's sixth field in `forums.cfg` is
its topic -- **without the `fed:` line, a forum with a topic stays local**
(and the log says so at start):

```
# bbs.cfg
fed: /var/lib/fed/fed.sock          # on Zeitlos: fed0

# forums.cfg
general; General; 0; 10; Anything at all; timeless/forum/general
local;   Local;   0; 10; This node only
```

**A BBS can be in up to four networks** -- a topic's first segment names
its network. It is in the networks its forums' topics name, and in every
network fed follows (fed's `STATUS`, asked at each connect): one joined
while the BBS was away is carried too. With the `fed:` line, the BBS
connects to fed whether or not a forum has a topic -- so its sysop can
join or start a network from Sysop, Network ("The network"), and the
forums and topics come from there: no file is edited by hand. Its log
says `fed: connected`, or that it is trying every 5 seconds.

Per network: one `SUB` takes them all (`t/*,g2/*`); `PUBLISHER` is
asked of each; node names come from each list, and a letter's address
is `handle@node` -- or `handle@node.network` where two lists give the
name to different nodes (a letter from such a node shows the longer
form, so a reply goes back the right way).

### How a post travels

- The BBS connects to `fed` (`core/fedlink.c`), asks for this node's key
  (`KEY`) and what each allowed signature costs here (`COST`), and
  subscribes to `<network>/*`.
- **A post is published** (`PUB`) as JSON -- `from`, `subject`, `date`,
  `body`, `reply` (the parent's object id), a random `post` token -- and
  enters the forum **when `fed` delivers it back**, under its object id:
  one way in for every post, local or not.
- **Until `fed` says OK it waits in `<datadir>/fed-outbox`**, and is sent
  again after any reconnect; the token makes a post sent twice one
  message.
- **Delivery is at least once**: an object already among the forum's
  last 500 messages is acknowledged and skipped -- unless it comes again
  under its own id, having gained a signature: then it takes its new
  label.
- **The BBS keeps its posts; `fed` lets them go** (after 90 days, by
  default). A forum carried later gets what `fed` still holds on its
  topic -- once: topics ever carried are in `<datadir>/fed-topics`, so a
  forum removed and added back cannot bring deleted posts back.
- **Authors** show as `handle@node`, the name from the network's list
  (kept in `<datadir>/fed-names`), or its short id; this node's own as
  the plain handle.
- **What arrives is from other people's machines**: control characters
  are taken out (C1 too: U+009B is a whole CSI to some terminals), an
  `@` in a remote handle becomes `_` so nobody can pose as someone
  elsewhere, and a date more than a day from the object's own time is
  replaced by it.
- **Anything `fed` refuses is said to its writer**, in their own mailbox
  from `postmaster`: "Not posted: ..." or "Not sent: ...", naming why
  (too large for the network, a radio post the network takes none of,
  no keys yet for the node written to).

### Signatures and radio

When a post to a federated forum, or a letter to another node, is
written, the caller chooses how it is signed:

```
How should it be signed?
  M  ML-DSA-65 post-quantum  <
  S  SLH-DSA   strongest, ~60 s
  E  Ed25519   classical, small
  N  none      shown as unsigned
  R  radio: no, at most 1000 chars
Enter sends it, A abandons it:
```

- **Enter** sends with the BBS's default (`sign_default`, ML-DSA-65 out
  of the box). A letter or key picks another; `A` drops what was written.
- Only what `bbs.cfg` allows (`sign_allowed`) **and** this node's `fed`
  can sign with is offered -- SLH-DSA only on Linux and boards with the
  SHA-256 block. A slow one shows its cost, from `COST`, and the caller
  is told after sending that signing comes first. With only one choice
  and no radio, there is no question.
- **Radio** (`radio: on` in `bbs.cfg`; forums only): `R` asks for the
  post to go over LoRa too, where a node of the network has it. Radio
  posts are signed with Ed25519 or not at all, so `R` switches to
  Ed25519, and the others are greyed out; one longer than `radio_max`
  (subject and text) is refused at once. The network has the last word
  (its profile's `radio`, fed.md, "Profiles and links"): a network that
  takes none refuses it, and the writer is told.
- **Every federated message shows its label** under its subject, from
  what `fed` checked:

  ```
    Signed   ML-DSA-65, radio
  ```

  `SLH-DSA`, `ML-DSA-65`, `Ed25519 (classical)`, `unsigned (not
  verified)` -- its origin is a claim any member could make -- or `not
  checked here` (an algorithm this build does not know); `radio` if its
  writer asked for it, `by radio` if it reached this node over the air.
  Labels live in spare bits of the index entry, so the message base's
  format is unchanged; a local message has none.
- **Signing a post costs a few seconds on a board** (ML-DSA-65; SLH-DSA
  about a minute), spent by `fed` before it publishes. The link waits
  for it: its "no answer for a minute" reset allows twice the slowest
  cost on top.

### Mail between nodes

A letter's To is a handle here, or `handle@node` -- a node in the
network's list, checked as the field is left ("No node by that name on
the network."). It goes to `fed` as `MAIL`, through the outbox like a
post, signed as chosen, and `fed` seals it to that node (fed.md,
"Mail"): any node may carry it, only that one can read it. A letter on
this node's mail topic goes to `fed` to `OPEN`, and is acknowledged once
it is in its addressee's mailbox, from `phil@alpha`. No such user here:
it goes back from `postmaster`, "Not delivered: ..." -- never in answer
to a postmaster's own letter, or two nodes could answer each other for
ever.

### Deleting

Deleting a federated message (`D`: its writer, or the sysop) also sends
a **cancel** (fed.md, "Moderation"), which other nodes honour where this
node is the message's origin or a moderator of the forum. A sysop
deleting someone else's message deletes it here only. A cancel arriving
for a message here is put to `fed` (`CANCELLED`), and the message
deleted if it honoured it.

### Memory

The link adds ~87 KB of static data on the board: an object in (18 KB)
and out (17 KB), one work buffer (17 KB) for everything never needed at
once, the JSON parser's 1,024 tokens (24 KB) and the names (10 KB) --
names for lists of up to ~110 fully described nodes, keyed by the first
16 hex digits of a node's id.

### Testing

- `make -C sw/apps/bbs live`, `tests/live_join.py` (48 checks): a BBS
  joins a network and leaves it from its sysop's screens. alpha's BBS
  publishes t's forums; gamma -- a fed in no network, a BBS with forums
  of its own -- joins with the code, pasted in two pieces: `fed.cfg`
  changed, nothing else of it; t's forums carried, its own `general` kept
  and t's carried as `general-t`, with their history. A forum dropped and
  attached again; gamma starts a network of its own, its own forums on
  it, and is in two -- t's posts still arriving; then leaves t -- its t
  forums local, g2's kept, `fed.cfg`'s t lines gone, alpha's sysop
  seeing the request and granting it. On alpha, the forum editor: a
  forum added, a taken tag refused, put on the network (and t's forums
  published again), renamed, moved, deleted and brought back, every
  comment in `forums.cfg` kept.
- `make -C sw/apps/bbs live` (`tests/live_fed.py`, 75 checks): two
  nodes, each a `fed` and `bbs-linux`, callers on telnet in zetta. Posts
  both ways, as `handle@node`; signed with the default and labelled so on
  the other node, and on screen; one sent unsigned, labelled so; a radio
  post refused by the network, and its writer told; one too long for
  radio refused at once; a local forum staying local; the outbox while
  `fed` is down; a hostile post arriving clean; one post sent twice
  being one message; letters across nodes -- signed, sealed, never in
  either fed store in the clear -- and back; a letter to nobody, and to
  no such node; cancels honoured only where they should be; a forum
  carried later getting its history once. And joining: refused over
  telnet; by SSH a malformed line, half of one (the rest asked for) and
  a taken name refused by fed's check; two requests; the sysop told,
  this node's status and the list and the requests shown, one skipped,
  one declined (a letter), one approved (a letter, with the join code);
  a third `fed` joined with that code alone, and the forum arriving there;
  disabled and enabled again through fed; this node not removable.
- `tests/test_zport_fed.c` (in `make test`, 50 checks): the real `bbs.c`
  against a scripted kernel and `fed` -- the connect, an object in two
  pieces, a caller whose connection id is `fed`'s, `fed` closing, dying,
  and restarted on the same pid; refusals said to the writer; history;
  `COST` asked and kept; `sig=` and `radio` on `PUB` and `MAIL`; the
  link waiting out a slow signature; labels stored, and taken again when
  a signature is added, without bringing a deleted message back.

## The network

**Sysop, `N` Network, on every BBS with a `fed:` line** -- this node, from
fed's `STATUS`:

```
  This node   gamma    fingerprint 1012 37c6 882b 31d9
  Key line -- what a publisher needs to add this node; copy it whole:
zfed2:101237c6882b31d91c9c1c0c5883d8a74d13d056d19a222d39c0a2501594aaad:757d741a5
19bf1a72cfc04f3aa5626faa4086c71c8a717031e03380fefc31367
  t           on the list of 2 nodes
  Peers
    alpha               2 min ago, 3 new
```

-- the key line whole, at the left edge, to copy; each network, and
whether this node is on its list yet ("NOT on the list yet: send your
key line"); each peer and how its last session went, and when it
failed, why, in fed's words ("cannot connect: Connection refused").
Then:

- **`J` Join a network**: the **join code** from the publisher's letter,
  pasted; if it comes in pieces (a mail client wrapped it), each piece
  and Enter -- the field keeps asking for "the rest" until the code is
  whole, whitespace ignored. fed's `JOIN` adds the network to `fed.cfg`
  and takes it at once; the network's forums arrive when this node has
  had its first session (below).
- **`S` Start a network**: a name, and this node's address (`host:port`,
  where joining nodes reach it). fed's `NETWORK NEW` makes the publisher
  key (`publisher-<name>.key`) and the first list; the screen shows the
  publisher key -- to publish where joining sysops can check it -- and
  says to back the file up. Then "Put all of this BBS's forums on it?".
- **`L` Leave**: fed asks the publisher to take this node off the list
  (`fed.leave`, signed by this node) and takes the network out of
  `fed.cfg`; this BBS's forums of it become local, their messages kept.
  The publisher cannot leave its own network.
- **`F`** the forum editor; **`N`** (the publisher) the node list and
  the requests, below.

With several networks, `L` asks which to leave (not one this node
publishes), and `N` which network's nodes to show; the main menu's `J`
asks which network to join, where this BBS publishes more than one.

### The network's forums

The publisher's BBS publishes its federated forums on `<network>/forums`
(`bbs.forums`, a state object signed by the **publisher key**, so fed
takes it from nobody else) whenever they change:

```
{"network": "t", "forums": [{"topic": "t/forum/general", "name": "General", "desc": "Anything at all"}]}
```

**Every other BBS in the network carries them all** as they arrive --
under a tag of its own: the topic's last part, or, if that is taken
here, with the network's name (`general-t`), or numbered. **Nothing of
the BBS's own is renamed, merged or deleted.** Sysop, `F`, `N` shows
them: **`C`** carry one, **`D`** drop one (it stays here, local, with its
messages, and is not carried again: `<datadir>/forums-dropped`), **`A`**
attach one to a local forum (posts from then on go to the network).

### The node list and the requests

Where this BBS's `fed` holds its network's publisher key (it asks fed,
`PUBLISHER`, when it connects), the BBS adds nodes to the network --
with the sysop's yes, and no other work. fed owns the list: every change
is fed's own `add` or `remove`, run through its local interface (`ADMIN`,
fed.md, "The local interface") and checked as members check it. The BBS
owns the requests: they are from its users.

**Asking: `J` on the main menu**, "Join the network with your node" --
any user, **by SSH** (over telnet anyone in between could swap the key
line for their own; the screen says so). A form: the node's key line
(from `fed key` there), its name, its address (`host:port`, or none for
a node that only connects out), its sysop (their handle, one word).
**fed checks it as it would add it** (`ADMIN ... check-add`): a name or
key already on the list, a malformed line, an address the list cannot
hold -- refused there, with fed's reason, and asked again. Only a
request that would work reaches the sysop. Then its fingerprint, to
compare with what `fed key` showed, and "Send it to the sysop?". One
request per user: asking again replaces it, and `W` withdraws it.

**The sysop: Sysop, `N` Network, `N`** -- told on the arriving screen and
by a count beside Sysop on the main menu when requests are waiting:

- **The node list**: name, sysop, address, fingerprint; this node marked
  `*`; disabled ones last.
- **`R`: the requests**, one at a time -- who asked (since when, how many
  calls), the node, its address and fingerprint -- and **`Y`** approve:
  fed adds it, and the requester gets a letter from `postmaster` with the
  **join code** -- `zfed2join:<network>:<publisher key>:<this node's key
  line>@<this node's address>` -- to paste at Sysop, Network, `J`;
  **`N`** decline, and they are told; **`S`** skip, to decide later. A
  screen warns when this node has no address on the list, which the
  code needs.
- **Leave requests** in the same queue: a node's own `fed.leave`, signed
  by it -- **`Y`** takes it off the list, **`N`** keeps it.
- **`D`: disable**, and `D` again to enable: off the network's list,
  remembered here with its key line, sysop and address, so putting it
  back is one key. **`X`: remove** (for a disabled node: forget it).
  This node itself is neither. Every change is logged.

Kept per network in `<datadir>/join-requests-<network>`,
`leave-requests-<network>` and `nodes-disabled-<network>`, text, a
record a line (a BBS from before several networks: its files become the
first network it publishes, the first time it starts). The screens wait for fed's answers without holding the
BBS up; if the link drops, they say so.

## Users

`users.dat`: fixed 256-byte records, user *n* at byte (*n*-1) x 256,
fields written one at a time little-endian so the file reads the same
on RV32 and on x86. A change is one seek and one write of one record; a
new user is appended. Nothing is ever deleted -- a disabled account
keeps its record, id and handle, so messages that name it keep meaning
it.

**Handles**: 2 to 20 characters, any language; letters, digits, spaces
(one at a time, none at the ends), `- _ .`; no `@` or `|`; `new`, `all`
and `everyone` are reserved. Unique without regard to case (ASCII
letters folded).

**Levels**: 0-255; 255 is the sysop. New accounts get `new_level`. Only
the sysop level means anything yet; messaging (phase 4) will use the
rest.

**The sysop** (`S` on the menu): find a user by handle, set their
level, set a new password, disable or enable them (not yourself; nor
can you lower your own level -- another sysop can), and disconnect a
node.

**Logins**: three wrong passwords, five unknown handles, or Enter alone
at the handle prompt three times, end the call; each wrong password is
logged with the caller's address.

## Passwords

Salted, iterated SHA-256: *h* = SHA-256(salt ‖ password), then *h* =
SHA-256(*h* ‖ salt ‖ password), `pw_iterations` times in all. The salt
is 16 bytes from the TRNG (`bbs` warns at start if the TRNG is not
seeded, [trng.md](trng.md)); the iteration count is stored per user, so
raising it applies to passwords set afterwards and old ones still work.
Compared in constant time.

A hash **blocks every caller** while it runs -- one process, no
threads. **Measured on the board** ([cryptobench.md](cryptobench.md#results)):
2000 rounds, the default, takes **4.26 s** -- the slow login, and four
seconds in which nobody else on the BBS gets a character; 200 rounds
takes 0.42 s. On a Linux server 2000 rounds is a millisecond or two.
With the SHA-256 block ([sha256_hw.md](sha256_hw.md)) the same hash
goes through hardware, `bbs` unchanged: **2000 rounds in 0.63 s**
(measured), so the default is fine on a board with the block. On a board without the block, and until the
hashing is made incremental, `pw_iterations: 200` in `bbs.cfg` is the
setting; passwords already set keep their own count until they are
changed.

## Memory

On Zeitlos, `bbs` is in the **LARGE** tier (64KB of stack and heap,
`sw/os/kernel.h`). Each node is about 7KB, most of it a 4KB output ring;
four nodes by default. Someone writing a message has a 6KB editor
buffer besides, allocated when they start and freed when they stop; if
there is no memory for one, they are told to try again in a moment. Each caller can have eight 512-byte sends
waiting for acknowledgement. The reader keeps one 16KB buffer for the
text on the screen (a federated post can be that long), and the last
callers and one-liners one of 8KB -- one caller at a time uses each. A
moving lightbar redraws two rows, never the screen. A page of text stops early, with its "go
on" prompt, rather than let the ring overflow, so a dense page is never
cut off. On Linux the ring is 16KB.

## How it is built

```
sw/apps/bbs/
  core/        the BBS: portable C99, no Zeitlos headers
    bbs.h        the core's API and the platform's (plat_*)
    session.c    the callers: detection, login, joining, menus, pager, sysop
    reader.c     forums, mail, the new-scan, the reader, the editor
    msgbase.c    the message base: areas, log and index, repair, last read
    out.c        output: charsets, pipe codes, title bars
    users.c      users.dat, passwords, handles
    cfg.c        bbs.cfg
    text.c       UTF-8, CP437, dates
  bbs.c        Zeitlos: the port provider bbs0
  linux/       Linux: the server (telnet, the socket, --connect)
  (the platform -- files, clock, TRNG, log -- is sw/common/zplat.h,
   zplat_zeitlos.c and zplat_posix.c, shared with zfed's fed)
  data/        a starting data directory
  tests/       host tests
```

The core never waits. Input arrives with `bbs_input()`, output leaves
through `bbs_output()`/`bbs_consumed()` at whatever pace the connection
takes it, and `bbs_poll()` runs the timers. On Zeitlos, `bbs.c` follows
[ports.md](ports.md)'s rules: messages matched by sender and tag,
strangers rejected, acks counted after close, dead peers found by a
check once a second.

## Testing

```
make -C sw/apps/bbs test
```

- `tests/test_bbs.c` (229 checks): the core on the Linux platform with a
  fake clock. Its UTF-8 caller is `sw/common/zvt100.c`, the emulator
  `term` uses: it answers the detection probe by itself, and checks are
  made on the **screen as it would look** -- including that nothing on
  it is a glyph `term` cannot draw. Also a CP437 caller and a dumb one,
  as byte streams. Covers configuration, the user record, passwords,
  handles, detection, joining, the sysop, bulletins (new since the last
  call, paging, `.ans`), who's online, the user list with non-ASCII
  handles in aligned columns, injection through caller text, profiles,
  timeouts, every node busy, and that no NUL byte is ever sent. And
  messages: posting and the log's format, word wrap and the editor's
  commands, the new-scan's order, last read, replies and quoting, mail
  and who sees it, deleting and who may, forum levels, a bad
  `forums.cfg`, an index rebuilt after a crash, torn writes (including
  one whose length field fits), a forged header, a full editor, an
  editor abandoned by hanging up, and a restart. And finding one's way:
  the lightbar menus (the bar in reverse video, never wrapping round to
  Goodbye), the message list (the bar on the first new one, Down, Page
  Up and Down, a number typed), the reader (scrolling with the header
  kept, End, `[` and `]` through a thread, `J`, `?`, `L` back to the
  list at that message), finding (either case, onward, round from the
  end, again, nothing found, Esc), the reader at 40 columns (nothing
  past column 40), replies to you (counted, scanned, the forum
  left unread, the second number in `lastread`), a 2.4 KB paste arriving
  whole, the notice framed on the welcome screen, one-liners added and
  deleted by the sysop, the last callers, the list on a terminal
  without ANSI, and no colour code ever sent. Run twice: with the
  default sizes (8KB ring, 8KB editor) under AddressSanitizer, leak
  detection and UBSan; then with the Zeitlos sizes (4KB, 6KB).
- `tests/test_zport.c` (21 checks): the real `bbs.c` against a scripted
  kernel: local and network connects, the identity map, "busy", strangers
  by sender and by tag, the eight-send window, a dead peer, the BBS
  ending a call (its words first, then CLOSE), and the caller hanging up.
  Needs `vm.mmap_min_addr=0`; skipped otherwise.

Checked by breaking things on purpose, each of which fails the tests:
matching by tag alone, no dead-peer check, never closing, letting
control characters into fields, running pipe codes in caller text or
in message text, showing a caller someone else's mail, not repairing
the index, appending after a torn write instead of over it, accepting a
torn record whose length fits, letting anyone delete, letting a newline
into a header, and ignoring read levels. (Two of those first survived
-- a torn write left behind, and a torn record accepted -- which is how
the checks on the log's contents and the stricter repair came about.)

The Linux server was also run end to end: telnet (option negotiation,
CR LF / CR NUL / LF as Enter), `--connect` through a real pty both as a
local and an SSH caller (the address from `SSH_CONNECTION` in the log),
a caller dropping, and a clean stop on SIGTERM. For messaging: a post
over telnet, found by the new-scan over `--connect`, answered there
with a quote, and the answer read back over telnet.
