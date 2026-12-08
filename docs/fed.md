# zfed: messages between independent nodes

*The Zeitlos Federation Protocol, and `fed`, the program that speaks it.*

**Abstract.** zfed carries immutable messages between computers that
each choose their own peers, with no master node and no always-on server.
A network is defined by a list of its members, signed by its publisher;
anything from outside it is refused before it costs more than a few
bytes. Nodes exchange what the other lacks when they meet, by pulling, so
a machine that is off for a week, or connects out only when it can, loses
nothing. Forum posts, private mail sealed to the recipient's node, and
cancels ride on it. It is built for small machines -- an FPGA board with a
48 MHz RISC-V CPU and hardware assists for its cryptography -- as well as
for Linux servers, and its cryptography is post-quantum: ML-KEM-1024 for
sessions and mail, SLH-DSA for node lists, and a choice of signatures for
posts.

**Status.** zfed 2. Implemented and tested on Linux and on Zeitlos, on the
host; the BBS ([bbs.md](bbs.md)) uses it for forums, mail between nodes
and moderation. Costs marked *(est.)* are worked out from the measured
ML-KEM-768 figures and the published sizes of the others, and await a
board.

---

## 1. Why

Bulletin boards once federated over FidoNet: store and forward, dial up
at night, a hierarchy of hubs assigning addresses. Its virtues were real
-- a node that is offline most of the time still takes part -- and so
were its costs: a hierarchy to be admitted to, and a network whose shape
someone else decides.

Today's federated systems assume the opposite: an always-on HTTPS server,
pushing to others as things happen. That excludes the machines this
protocol is for -- a board on a desk, a machine behind a NAT that only
connects out, a node reachable over a slow radio link, or not at all for
days.

zfed keeps FidoNet's tolerance of absence and drops its hierarchy:

- **No master.** Each node chooses its peers. Any shape of peering -- a
  star, a ring, a mesh -- works, without loops or duplicates.
- **Absence is normal.** A node pulls what it missed when it next meets a
  peer, from where it left off. A cut-off session costs a repeat, never a
  gap.
- **Membership is explicit.** A network is a signed list. Spam from
  outside it has nowhere to land.
- **Small machines are first-class.** Every cost is counted on a 48 MHz
  board; checks come cheapest first; memory is static and bounded.
- **Content-agnostic.** zfed stores, checks and passes on objects. It does
  not interpret posts or letters; applications do.

## 2. Overview

| | |
|---|---|
| **node** | one running `fed`: a seed, and the keys made from it. A BBS is usually one node |
| **network** | the nodes a **node list** names, signed by the network's **publisher key**. A node may belong to several |
| **topic** | where an object belongs: `timeless/forum/general` |
| **object** | one immutable thing on a topic: a post, a letter, a cancel, a node list, a node's keys. Named by the hash of its bytes; signed, or not |
| **origin** | the node that made an object. Any node can relay it; none can change it |
| **peer** | a node this node meets directly. A node needs only one |

```
   apps (bbs, ...)                apps
        |  local interface          |
      [fed]  <-- session -->      [fed]  <-- session -->  [fed]
        |                           |                       |
      store                       store                   store
```

An application hands its node an object to publish; the node signs it if
asked, and stores it. When two nodes next hold a **session**, each pulls
from the other what it wants and lacks. What a node stores it also
relays. Because an object's name is the hash of its bytes, one that
reaches a node by two routes is stored once.

## 3. Algorithms

Every algorithm has one name, used everywhere: in a node's keys, on
signatures, in a network's profile and in configuration. Policies list
names, never "this strength or better".

| Name | For | Public key | Signature or ciphertext | Cost on a board *(est.)*, with the block / without |
|---|---|---|---|---|
| `ml-kem-1024` | sessions, mail | 1,568 B | 1,568 B | keygen 0.18 / 0.40 s, encaps 0.23 / 0.45 s, decaps 0.31 / 0.58 s |
| `slh-dsa-sha2-128s` | node lists; a post's signature | 32 B | 7,856 B | sign ≈1 min / ≈30 min; check ≈0.1 / ≈2 s |
| `ml-dsa-65` | a post's signature | 1,952 B | 3,309 B | sign ≈2 / ≈5 s; check 0.4–0.8 s |
| `ed25519` | a post's signature, radio. **Classical** | 32 B | 64 B | sign 0.25 s; check 0.13 s |

Beside them: SHA-256 for ids and pins, HMAC-SHA256 to derive keys, and
XChaCha20-Poly1305 for sessions and letters.

- **SLH-DSA** rests on SHA-256 alone, the most conservative choice, and is
  used where a signature must last: node lists, and posts that ask for
  it. A node offers SLH-DSA signing only where it is quick enough -- on
  Linux, and on boards with the SHA-256 block. Every node can check it.
- **ML-DSA-65** is the post-quantum signature a BBS uses by default.
- **Ed25519** is here although elliptic curves are assumed weakened: it is
  small enough for the radio, and its label says *classical*.
- ML-DSA and SLH-DSA sign **deterministically**, with the context `zfed`:
  the same post signed twice gives the same bytes.
- **Adding an algorithm** later is one more name here, one more key in
  nodes' bundles, and one more label. Nothing else changes; cryptography
  is never frozen ([freeze.md](freeze.md)).

## 4. Node keys

**A node is a 32-byte seed.** On Zeitlos it is in the flash key/value
store (`apps.fed.nodekey`), made from the hardware random source on
first start -- `fed` will not make one without a seeded one; on Linux,
`node.key`, readable only by its owner. Everything is made from it:

```
prk  = HMAC-SHA256("zfed keys 2", seed)
id   = HMAC(prk, "node id" | 0x01)                                  the node's id: 32 bytes
ML-KEM-1024   d, z = HMAC(prk, "ml-kem-1024 d" | 0x01), HMAC(prk, "ml-kem-1024 z" | 0x01)
ML-DSA-65     seed = HMAC(prk, "ml-dsa-65" | 0x01)
Ed25519       seed = HMAC(prk, "ed25519" | 0x01)
SLH-DSA       SK.seed | SK.prf = HMAC(prk, "slh-dsa-sha2-128s sk" | 0x01),
              PK.seed = first 16 bytes of HMAC(prk, "slh-dsa-sha2-128s pk" | 0x01)
```

- **The id never changes**, even when the node gains or drops an
  algorithm. Its **short id** is the id's first 16 hex digits; shown
  grouped, it is the node's fingerprint.
- **The bundle** lists the node's public keys. It is binary, so that it
  fits through the radio:

  ```
  "ZFK2" | id (32) | n (1) | n x ( name length (1) | name | key length (2, BE) | key )
  ```

  keys sorted by name, each once, a KEM among them: 3.7 KB with all four.
  **Its pin is SHA-256(bundle).**
- **The key line** is how a node is named to others -- printed by `fed
  key`, taken by `fed add` and `peer:`:

  ```
  zfed2:<id, 64 hex>:<pin, 64 hex>
  ```

  A node that gains an algorithm has a new pin, so a new line; its
  publisher runs `fed set NAME key=LINE`.
- **The node publishes its bundle** as a state object of its own:
  `fed/node/<short id>`, key `keys`. It is taken only when its hash is the
  pin a list gives that id -- the pin is its authentication -- and any
  node may relay it. Sessions carry it too, so a first session never
  waits for it to arrive.
- The SLH-DSA key takes ~290,000 compressions to make (≈8 s with the
  block); its public half is kept in the bundle in the store, and made
  once.

## 5. Networks

### Node lists

A **node list** is a state object on `<network>/nodes`, key `list`:

```json
{"network": "timeless",
 "nodes": [{"id": "<64 hex>", "keys": "<64 hex: the pin>", "name": "machdyne",
            "sysop": "phil", "addr": "bbs.machdyne.com:9070"}],
 "moderators": [{"id": "<64 hex>", "topics": ["timeless/forum/*"]}],
 "profile": {"max_object": 16384, "require_sig": ["ml-dsa-65"], "kem": ["ml-kem-1024"],
             "radio": "off"}}
```

Each entry is a member's id and the pin of its keys; name, sysop and an
address where it takes connections are optional. A machine behind a NAT
is on the list by its id alone and simply connects out. **Anything wrong
in a list** -- a duplicate id, pin or name, a bad field, the wrong
network -- **and the whole list is refused**, the previous one standing:
guessing what a broken list meant would let nodes disagree about who is
in. Unknown fields are ignored.

### The publisher key

A network has **one publisher key**: an SLH-DSA key in a file of its own --
`publisher-<network>.key`, made when a network is started from a BBS
(`NETWORK NEW`), or `publisher.key`, made with `fed publisher keygen`;
fed uses whichever holds the key `fed.cfg` names. It is not made from any
node's seed, so replacing it never changes a node's identity. It lives
wherever the publisher keeps it -- on the publisher's server, so that
`fed add` signs at once, or on a PC.

**Each node trusts exactly one publisher key per network**, named in its
`fed.cfg`:

```
network: timeless slh-dsa-sha2-128s:<64 hex>
```

A list's **origin is the publisher key**, and it counts only with a valid
signature by it. Newest wins (time, then id), among lists under the
trusted key; a list under any other key does not count, whatever its
time. A new list clears every cursor, so that what was refused before it
is asked for again.

**If the key is lost or stolen:** the publisher makes a new one, `fed
trust`s it on its own node -- which publishes the current list again under
it -- and announces it somewhere members already trust and the old key's
machine cannot reach: the network's website, its repository. Each sysop
then runs `fed trust NETWORK slh-dsa-sha2-128s:<key>`. Nothing stored is
lost meanwhile -- posts, letters and keys do not depend on the publisher
key -- and each node keeps its current list until it switches. A thief
holding the old key can change membership until each sysop has switched:
the price of one key, and no more than a stolen server's node key costs
anyway.

**To change the key on purpose** (a new algorithm, or a key retired):
publish the list under both keys for a while; sysops switch when it suits
them; then stop publishing under the old one.

### Who is accepted

| objects on | from |
|---|---|
| `<network>/nodes`, `<network>/forums` | the trusted publisher key, signed by it |
| `fed/node/<short id>` | that node, its keys matching a pin a list gives it |
| `<network>/...` | that network's members (and this node, and peers and members configured by hand) |
| `fed/...`, anything else | a member of any network this node is in |

A sysop's `block:` overrides all of it. A connection is accepted from the
same ids, and, where the list gives a member an address, only from that
address.

### Joining

An id proves nothing by itself; who a node is has to come from somewhere
the publisher already trusts. So joining is not a protocol message:

1. On the new node, `fed key` prints its key line and fingerprint, without
   starting it -- and its BBS shows them, Sysop, Network.
2. Its sysop sends the line to the publisher over a channel the publisher
   trusts. **Through the publisher's BBS**, that is a form: `J` on its
   main menu, by SSH, checked by fed before the publisher sees it; the
   publisher approves with one key, and the new node's sysop gets a
   letter with the **join code** ([bbs.md](bbs.md), "The network").
3. The publisher runs `fed add NAME LINE [sysop=S] [addr=H:P]` -- or its
   BBS does, on approval. Every member takes the new list at its next
   session.
4. On the new node: the join code, through its BBS (Sysop, Network, J) or
   fed's `JOIN` -- fed adds the network's lines to `fed.cfg` and takes
   them at once. No editor, no restart.

**Key lines and join codes are read with whitespace anywhere in them
ignored**, so a copy a terminal or a mail client wrapped still works. A
damaged copy is still caught: not 64 + 64 hex digits is refused; a wrong
digit in the id changes the fingerprint both sides compare; a wrong
digit in the pin means the node's keys never match, and it is refused at
its first session. A join code is

```
zfed2join:<network>:slh-dsa-sha2-128s:<publisher key>:<node id>:<pin>@<host>:<port>
```

-- the network, the publisher key to trust, and the node (usually the
publisher's) to reach it through.

A node that tries before it is listed is refused, and waits before trying
again -- doubling from 30 seconds to at most ten minutes.

**Leaving** is asked by the node itself: `LEAVE` publishes a `fed.leave`
on `<network>/leave` -- `{"network": ..., "id": ...}`, signed with
ML-DSA-65 by the leaving node -- which the publisher's BBS shows beside
its join requests. The network's lines stay in `fed.cfg`, marked
`# leaving`, until a session with one of the network's nodes has carried
it; then they are taken out (or at once: `LEAVE <network> now`). The
publisher decides; until it does, the node is still on the list -- but
no longer follows the network.

## 6. Objects

### Encoding

An object is bytes, **never re-encoded**: a node stores and forwards
exactly what it received.

```
ZFED2\n
topic: <topic>\n
type: <type>\n
format: json | text | bytes\n
kind: log | state\n
origin: <64 lowercase hex: the origin's id>\n
time: <decimal>\n
seq: <decimal>\n
radio: yes\n            optional: its poster asked for radio
key: <key>\n            state objects only
len: <decimal>\n
\n
<len bytes of payload>
```

- **The id is SHA-256 of the whole object.** Every header line -- `radio`
  too -- is part of it, so changing one makes another object.
- Lines end in `\n` alone; after each `:` exactly one space; values are
  printable ASCII without spaces. Fields in exactly this order; any other
  field, a missing one, or `key:` on a log object is refused.
- `topic` 1-96 bytes, `key` 1-64, both `a-z 0-9 / . _ -` with no empty
  segment; `type` 1-64 bytes of `a-z 0-9 . _ -`.
- `time` is the origin's clock, Unix seconds; an object more than a day
  ahead of this node's clock is refused. `seq` counts the origin's
  objects. Both decimal, no sign, no leading zero, at most 2^53.
- A payload is **at most 16 KB**; the header at most 1 KB.

### Payloads

zfed carries payloads; it does not define them. `format:` says how one is
encoded -- `json`, `text` (UTF-8) or `bytes` -- and `type:` what it means.
Where `fed` reads a payload itself -- node lists, cancels -- it accepts a
**strict subset of JSON** ([zjson.md](zjson.md)), because two parsers
reading one object differently is how checks get bypassed: UTF-8 only, no
duplicate keys, integers only within ±2^53, nesting at most 16 deep.

### Log and state

- **log** objects are kept, each one, until retention expires: posts,
  letters, cancels.
- **state** objects carry a `key:` and replace each other: for one topic,
  origin and key only the newest is kept (highest time, then highest id):
  node lists, bundles.

### Signatures

Signatures travel **beside** an object, never in it, in a **signature
block**:

```
count (1) | count x ( name length (1) | name | sig length (2, BE) | sig )
```

What a signature by `name` covers:

```
"zfed sig 2\0" | name | 0x00 | origin id (32) | object id (32)
```

- The algorithm's **name is signed**, so one algorithm's signature cannot
  pass for another's.
- It is checked with **the origin's key for that algorithm, from its
  bundle**, which its list entry pins -- never with a key carried in an
  object. A list's is checked with the publisher key.
- At most eight signatures, 12 KB, a block.

What a node does with them:

1. One that checks is **kept**.
2. One that fails is **dropped**, and logged; the object is judged on the
   rest. A relay cannot hide a genuine post by attaching a bad signature.
3. One by an algorithm this build does not know is **kept unchecked** and
   passed on, for a newer node further along.
4. **Signatures only accumulate.** An object that arrives again with a
   signature the node lacks is stored again with both blocks merged, the
   older copy superseded; an unsigned copy never replaces a signed one.
   So a signature can be added to an old post later (`SIGN`), and spreads
   like anything new.
5. Each is checked once, when it arrives; the store holds only what
   checked.

**Unsigned means unverified.** An unsigned object's origin is a claim
that any member could make; the node that passed it on vouches only for
having done so. A network that wants none sets `require_sig`. The node
signs on its users' behalf, **before** it publishes -- so a post never
changes from unsigned to signed as it spreads.

**What readers see**, from the stored signatures, strongest first:

| Label | |
|---|---|
| `SLH-DSA` | a valid `slh-dsa-sha2-128s` signature |
| `ML-DSA-65` | a valid `ml-dsa-65` signature |
| `Ed25519 (classical)` | a valid `ed25519` signature only |
| `unsigned` | none: its origin is a claim |
| `<name>: not checked` | an algorithm this build does not know |

## 7. Topics

| topic | kind | |
|---|---|---|
| `<network>/nodes` | state | the network's node list, under its publisher key |
| `<network>/forums` | state | the forums its BBSs carry (`bbs.forums`, key `list`), under its publisher key |
| `<network>/leave` | log | a node's request to be taken off the list (`fed.leave`) |
| `<network>/forum/<tag>` | log | a forum |
| `<network>/mail/<short id>` | log | letters for one node, sealed to it |
| `<network>/cancel` | log | cancels |
| `fed/node/<short id>` | state | a node's bundle, published by that node |

Scoping by network means two networks that share a node do not merge
their forums by accident. **Patterns** select topics: a literal path, or
one ending `/*` for everything below it.

## 8. Sessions

A session is one TCP connection, **both directions over it**: whichever
side connected, each then pulls from the other. A node that only connects
out still sends and receives every time.

**The handshake.** Each side proves who it is by opening what was sealed
to its key -- no signatures -- and a fresh key on the connecting side gives
forward secrecy: a seed stolen later opens no recorded session. I is the
connecting node, R the listening one; S is the KEMs both nodes' bundles
have (today `ml-kem-1024`):

```
I -> R  HI    "ZFED2" | I's id | the pin of R's keys I holds (zeros: none)        69 bytes
R -> I  KEYS  "ZFED2" | the pin of I's keys R holds | length (2) | R's bundle object, if I lacks it
I -> R  KEX   length (2) | I's bundle object, if R lacks it
              | for each KEM in S: Encaps(R's key) | a fresh key ekE                3.1 KB
R -> I  KEX   for each KEM in S: Encaps(ekE) | Encaps(I's key)                      3.1 KB

th   = SHA-256("zfed handshake 2" | the four messages)
prk  = HMAC-SHA256(th, ssR... | ssE... | ssI...)
i2r  = HMAC(prk, "zfed i2r" | 0x01),  r2i = HMAC(prk, "zfed r2i" | 0x01)
```

- **R decides from HI, before any cryptography**: is the id listed, from
  its listed address, and within its rate limit? A stranger costs R a
  69-byte read and gets not one byte back.
- Bundles are checked against the pin the list gives -- or, for a peer no
  list names yet, its `peer:` line -- and every KEM key passes FIPS 203's
  check before it is used.
- **Authentication is confirmed by the first frame**: R's `HELLO`
  decrypts only for an I talking to the real R; I answers only then, and
  its `HELLO` decrypts only for the real I.
- **Cost *(est.)*:** ≈1.0 s for I and ≈0.8 s for R with the Keccak block,
  ≈2 s and ≈1.5 s without; 2 round trips. Sessions run every
  `poll_seconds`.

**Then:** HELLO (the store's epoch and the patterns wanted), GET (after
my cursor into your store), a stream of OBJ, END (the position served up
to), BYE. The receiver checks each object cheapest first -- the rules,
wanted, its origin a member, already here with these signatures, then
the signatures -- and **records its cursor only once what it stored is
durable**. A session cut anywhere costs a repeat, never a gap. Nothing
echoes: an object is never sent back to the peer it came from. A peer
whose store was lost starts a new epoch, and is sent everything again;
ids weed out what it has. Handshakes are rate-limited per id and per
address, doubling up to ten minutes.

**Frames:** a 2-byte length, then XChaCha20-Poly1305 with the direction's
key, a 64-bit counter as the nonce (little-endian, then zeros), the
length as associated data. At most 32 KB of plaintext, its first byte the
type:

| type | | body |
|---|---|---|
| 2 | HELLO | our store's epoch (8 bytes), the patterns we want (`\n`-separated) |
| 3 | GET | after this position (4 bytes) |
| 4 | OBJ | the object's position (4 bytes), the object, its signature block |
| 5 | END | the position served up to (4 bytes) |
| 6 | BYE | -- |

A frame that does not decrypt, a message out of place, 30 s without
finishing the handshake, or 60 s with nothing arriving ends the session;
the cursor stays where it was.

## 9. Storage

`fed` is its store's only writer. Each object is appended to a log in
arrival order -- with its signature block, as a **record** -- at a
**position**, in segments of 1 MB or 30 days; beside it, an id index, a
state table, and per-peer cursors. Writes go log first, tables after; a
torn record at the end is written over, and tables behind the log are
brought up to it at start. Every crash this claims to survive is made to
happen in the tests.

**Every record has its source**: 8 bytes of SHA-256 of the id of the peer
that delivered it and that peer's store epoch (0: made here). That keeps
an object from being sent back where it came from. A store from zfed 1 is
refused, not misread: remove it, and peers send everything again.

**Retention** is each node's own setting: 90 days by default, per topic
pattern. Whole segments are dropped once everything in them has expired;
current state objects in them are first copied forward. An object already
expired when it arrives is not stored.

## 10. Mail

A letter to `anna@lakeside` is a log object on
`<network>/mail/<lakeside's short id>`, sealed to **every KEM key in
lakeside's bundle**, so that reading it means breaking all of them:

```
"ZML2" | n (1) | n x ( name length (1) | name | ciphertext )
       | nonce (24) | XChaCha20-Poly1305(the letter) | tag (16)

prk  = HMAC-SHA256("zfed mail 2", ss_1 | ... | ss_n)
key  = HMAC-SHA256(prk, "zfed mail key" | recipient id | SHA-256(header) | 0x01)
```

the header -- the magic through the last ciphertext -- authenticated. With
ML-KEM-1024 alone it costs **1,625 bytes** on top of the letter; sealing
≈0.23 s and opening ≈0.31 s on a board with the block *(est.)*. It floods
like anything else: any node may carry it, only lakeside can read it.

- **Signing a letter is optional**, as for a post; the signature covers
  the sealed object, so carriers see who signed, not what was said.
- **What is visible**: who writes to which node, when, and about how much.
- **Applications never see a key**: they ask their node to `MAIL` a letter
  to a node (by id, short id, name, or `name@network`) and to `OPEN` one.
  A bare name that two networks' lists give to different nodes is refused
  as ambiguous, never guessed.
- **Mail never goes to radio.**

## 11. Moderation

Local first: a sysop can block an origin outright, and a BBS sysop can
delete anything on their own node. Beyond that, **cancels**:

- A cancel is a log object on `<network>/cancel`:
  `{"id": "<the target's id>", "topic": "<its topic>"}`. **It is always
  signed** -- `fed` signs one itself, with ML-DSA-65, if asked to publish
  it without -- and an unsigned one is refused.
- It is **honoured** when it comes from the target's origin, or from a
  **moderator** the network's list names for the target's topic --
  judged by the target's own topic, never by what the cancel says.
- An honoured cancel marks its target **cancelled**: not delivered to
  applications or relayed again. A target that has not arrived yet is
  **refused when it does**.
- The network knows nodes, not users: which of its users may cancel is a
  node's own business (the BBS: the writer, or its sysop).

## 12. Profiles and links

A node list may carry a **profile**, which every member enforces:

| field | default | |
|---|---|---|
| `max_object` | none | larger objects on the network's topics are refused, when published and on arrival (512 B up to the largest object) |
| `require_sig` | `[]` | if not empty, every object on the network's topics needs a valid signature by one of these algorithms -- unsigned copies included, wherever they come from |
| `kem` | `["ml-kem-1024"]` | the KEMs every node of the network must have |
| `radio` | `"off"` | `off`; `ed25519` (radio posts taken only signed with Ed25519); `any` |

Lists and bundles are exempt from `max_object`: membership and keys rest
on them.

**Links.** A network that is partly internet and partly radio is **one
network with some small links in it**, not two networks joined by
gateways. A link's limit is set per peer, in `fed.cfg` (`peer: LINE
HOST:PORT max=700`): larger objects are **not sent over that link** and
**refused from it**, whichever end is configured. Large posts stay on the
internet side; small ones reach the rest. Lists and bundles cross
whatever their size.

## 13. Radio

LoRa matters as a fallback -- if internet access became unavailable --
and for places without it: a remote village, a camp. Its realistic uses
are short, local, mostly public messages, and on amateur bands
encryption is not allowed at all. So radio carries **small posts that ask
for it**, and nothing that needs to be private.

**Through `mesh`.** The `mesh` app ([mesh_app.md](mesh_app.md)) is the
only program that speaks Meshtastic; the firmware does the radio work --
routing, retransmission, the duty cycle, and the channel's encryption.
`fed` exchanges bytes with `mesh` through its port `mesh0`, on a
Meshtastic application port. LoRa is Zeitlos only.

**A post goes to radio only if its poster asks**: the BBS publishes it
with `radio: yes` in its header, part of its id, so no one can switch it
on for a signed post. On the link (`core/fradio.c`), packets of 233 bytes:

```
'I' n(1) n x id(16)                                     I have these (at most 14)
'W' id(16) bitmap(0..32)                                these fragments, please (none: all)
'F' id(16) len(2) index(1) count(1) data(<= 212)        a fragment
```

- **Announced**: only objects marked for radio, under the link's limit,
  unsigned or signed with Ed25519 alone -- never what came by radio, since
  Meshtastic carries packets across hops itself.
- **Fragments are broadcast**: one transmission serves every listener
  that lacks the object. Put back together, an object is checked against
  its id, then as a session checks one; missing fragments are asked for
  again, a few times.
- **Paced**: at most one packet each `pace` milliseconds. At most **4 KB**
  an object (`FRADIO_MAX`): a 1,000-character post with an Ed25519
  signature is ≈1.3 KB, seven fragments.
- **On arrival**, the network's profile decides (`radio`). A post that came
  over the air is labelled so where it landed, beside `radio` everywhere.
- **Node lists do not fit** under 4 KB with an SLH-DSA signature. A node on
  radio alone takes its list by hand: `fed list save NETWORK FILE` where
  it is, `fed list load FILE` on that node. Bundles fit (3.9 KB).
- The Meshtastic channel should be a private one, with its own random
  256-bit key: symmetric, so a quantum computer only halves its strength.
  Unsigned posts on it can be sent by anyone with that key; their label
  says so.

```
radio: port=300 channel=1 max=2048 pace=2000     # fed.cfg -- Zeitlos only
```

## 14. Security considerations

**What is protected.**
- **Membership**: nothing from outside a network's list is stored or
  relayed; a connection from a stranger ends before any cryptography.
- **Sessions** are confidential and mutually authenticated, post-quantum,
  with forward secrecy.
- **Letters** are readable only by the node they are sealed to.
- **Signed objects** are the origin's; signatures are kept apart from what
  they sign, so no relay can change one without detection, or remove one
  without the object arriving signed by another route.

**What is not.**
- **Unsigned objects**: their origin is a claim any member could make.
- **Forums are public to the network**: every member stores them. Assume
  forums can reach anyone, a radio link included.
- **Metadata**: who writes to which node, when and how much; which listed
  node is connecting (its id is sent in the clear, so a stranger can be
  refused cheaply).
- **A member node can publish anything** on its network's topics. The
  answers are moderation, blocking, and taking it off the list.
- **A node's own compromise** exposes its letters and lets its keys sign.
- **The publisher key** decides membership. Whoever holds it can change
  the list until members `fed trust` another (section 5).

**Denial of service.** A stranger costs a node 69 bytes read. Handshakes
are rate-limited per id and per address. Every object is checked
cheapest first, signatures last, and only those new to the node; sizes
are bounded everywhere; malformed input is refused, never repaired.

**Clocks.** An object's time is its origin's claim, bounded only a day
into the future. It orders state objects and drives retention; nothing
else depends on it being true.

### Quantum computers

A large enough quantum computer would break elliptic curves -- and this
design assumes new mathematics may do so sooner. So:

- **Encryption, where a recording can be broken later**, is post-quantum
  only: ML-KEM-1024 for sessions and mail, never an elliptic curve. The
  formats take two or more KEMs combined -- an attacker then has to break
  all of them -- when a second is chosen; today there is one.
- **Signatures that must last** -- node lists, and the releases `update`
  takes ([distribution.md](distribution.md)) -- are SLH-DSA, which rests on
  SHA-256 alone.
- **A post's signature is its poster's choice**, labelled, from ML-DSA-65
  to Ed25519. A stronger one can be added to an old post later.
- SHA-256 and XChaCha20-Poly1305 are only weakened, with ample margin: ids
  and pins stay sound.

## 15. The local interface

Applications do not speak the protocol; they talk to their own node's
`fed` in text lines -- the port `fed0` on Zeitlos, a Unix socket
(`<dir>/fed.sock`, mode 0600) on Linux, the same lines on both:

```
PUB <topic> <type> <format> <kind> <key or -> <len> [sig=NAME] [radio]\n  then the payload
    -> OK <id> <position>\n | ERR <why>\n        after signing; ERR names the rule that refused it
SIGN <id> <name>\n          one more signature on one of this node's objects
    -> OK\n | ERR <why>\n
COST <name>\n               what signing costs here, in seconds, for an application to show
    -> OK <seconds> sign | OK 0 nosign\n
SUB <name> <pattern>[,<pattern>...][ <topic>,<topic>...]\n    (t/*,g2/*: a BBS in two networks)
    -> OK subscribed after <position>\n
    -> OBJ <position> <len> <signatures> [radio] [air]\n then the object -- one at a time
       <signatures>: the checked algorithms, strongest first, comma-separated
       ("name?" for one this build does not know), or "unsigned"
       with topics: their HISTORY first -- what the subscription had gone
       past -- then HIST END\n, then the stream as ever
ACK <position>\n            also remembered as <name>'s place
KEY\n
    -> OK <id> <short id> <name> <key line> <algorithms>\n
LIST <network>\n             -> OK <len>\n then its current list, as published (OK 0: none yet)
RECORD <network>\n           -> OK <len>\n then the list's whole record, signed
LOAD <len>\n then a record  a list taken by hand, checked as from a peer
TRUST <network> <alg>:<key>\n   the publisher key fed.cfg now names, taken at once
MAIL <node> <type> <len> [sig=NAME]\n then the letter -- sealed to that node, published
OPEN <len>\n then a sealed payload
    -> OK <len>\n then the letter | ERR not a letter to this node, or tampered with\n
CANCELLED <id>\n             -> OK yes | OK no
PUBLISHER <network>\n        -> OK yes <alg>:<key> | OK no   this node holds the network's publisher key?
ADMIN <network> <command> <words>\n
    -> OK <code> <len>\n then what it said: one of the commands below, run
       by the running fed -- add, set, remove, nodes, and check-add (all
       that add checks, the new list checked as members will, nothing
       published). code: 0 done, 1 refused, 2 used wrongly
STATUS\n                     -> OK <len>\n then lines:
    node <id> <short id> <name or -> listen=<port>
    network <name> <alg>:<key> list=<nodes or -> member=yes|no publisher=yes|no [leaving]
    peer <id> <host:port or -> networks=<a,b or -> state=never|ok|failed|busy
         last=<s ago or -> ok=<s ago or -> next=<s or -> new=<n> why=<the last failure, in words>
JOIN <join code>\n           -> OK joined|updated|already <network>: <words>\n | ERR <why>\n
LEAVE <network> [now]\n      -> OK leaving|left <network>: <words>\n | ERR <why>\n
NETWORK NEW <name> [addr=HOST:PORT]\n
    -> OK started <name> slh-dsa-sha2-128s:<publisher key>\n | ERR <why>\n
```

**STATUS** is what a sysop screen needs to say what is wrong: per
network, on its list or not; per peer, its last session either way, and
when one failed, why -- "cannot connect: Connection refused", "cannot
resolve bbs.example.com", "not a node we talk to".

**JOIN, LEAVE and NETWORK NEW change `fed.cfg`**, and the running fed
takes it at once: peers keep their timing and their status, a session
under way keeps its peer, a network new here asks every peer from the
start; a radio's settings wait for a restart. Only their own lines change
-- every other byte, the sysop's comments included, stays; the lines fed
adds say so (`# networks: t`), and LEAVE takes out only those, and the
network's `network:` line. The old text is kept as `fed.cfg.bak`; the
new one is checked whole before it is written. In detail:

- **JOIN** adds `network:`, `peer:` and `subscribe: <network>/*` for that
  network only. The same network and key again: nothing changes but a
  peer's address. The same name under another publisher key: refused --
  never a silent switch of trust (`fed trust` is for that). A peer
  listed for another network already is not listed twice.
- **LEAVE**: above, "Joining". The network's publisher cannot leave it.
- **NETWORK NEW** makes `publisher-<name>.key` (only its owner may read
  it: back it up), adds `network:` and `subscribe:`, and publishes the
  first list -- this node on it, with its address.

**Delivery is at least once**: an object counts as delivered when its
ACK is read; one delivered before a crash may come again, and one that
gains a signature comes again at its new position -- so consumers treat a
repeat id as the same object, and take its newer labels. A field too long
is refused, never cut short. A client whose first line ends in `\r` (a
person at a terminal: `port fed0`) gets its typing echoed and `\r\n` line
ends; a program gets the bytes exactly.

## 16. Configuration and commands

`fed.cfg` (on Zeitlos in `/data/fed`, or `apps.fed.dir`):

```
name: machdyne                                  # this node's name
listen: 9070                                    # takes connections; omit for outbound only
poll_seconds: 900
network: timeless slh-dsa-sha2-128s:3b7c...     # a network, and the publisher key it trusts
peer: zfed2:6a1f...:91d2... bbs.machdyne.com:9070    # connect to it (its key line); the
                                                # same peer twice: one, the later line's address
peer: zfed2:5c0b...:44aa... max=700             # it connects to us, over a small link
member: 5e2a...                                 # take its objects, list or not (an id)
subscribe: timeless/*                           # plus, always: every network's list,
                                                # this node's own mail, fed/node/*
retain: 90d; timeless/door/*=30d
block: 0f3e...                                  # an id
```

The commands -- `sudo fed ...` on Linux (`--dir` defaults to
`/var/lib/fed`; run as root, `fed` becomes that directory's owner first),
`run fed ...` on Zeitlos -- never JSON by hand:

| | |
|---|---|
| `fed key` | this node's key line, fingerprint and algorithms; its seed made first if there is none |
| `fed nodes` | each network's list: names, short ids, sysops, addresses |
| `fed add NAME LINE [sysop=S] [addr=H:P]` | a node added, the list signed and published -- where `publisher.key` is |
| `fed set NAME [sysop=S] [addr=H:P] [name=N] [key=LINE]` | one entry changed |
| `fed remove NAME` | one taken off (by name, id or short id) |
| `fed publisher keygen` | `publisher.key` made; its public key printed |
| `fed trust NETWORK slh-dsa-sha2-128s:KEY` | the publisher key `fed.cfg` trusts for a network, taken at once |
| `fed list save NETWORK FILE`, `fed list load FILE` | a signed list carried by hand, for a node on radio alone |
| `fed list publish NETWORK FILE` | a list written by hand -- its profile, its moderators -- checked, signed, published |

Each change is checked exactly as members will check it before it goes
out, and the list is edited as text: its profile, its moderators and
fields a later version adds stay exactly as they were. **On Zeitlos a
command is at most 95 characters**, and a key line alone is 135: `run fed
add` with a key line does not fit, and says so. There, a list goes out by
`fed list publish` from a file -- or is managed where the publisher key is
kept, on Linux.

**Which key is which:**

| | what it is | where | share it? |
|---|---|---|---|
| **key line** | `zfed2:<id>:<pin>`: how other nodes know this one | `fed key` | **yes** |
| **fingerprint** | the short id, grouped | `fed key` | yes |
| **seed** | everything this node is | `node.key` on Linux; `apps.fed.nodekey` on Zeitlos | **never** -- back it up |
| **publisher key** | who decides a network's members | `publisher-<network>.key` or `publisher.key`, on the publisher's machine | its public half: **yes**, on a channel members trust; the file: **never** |
| **join code** | `zfed2join:...`: a network, its publisher key, a node to reach it | the approval letter | with the node joining |

---

## Implementation

The code is `sw/apps/fed`:

| | |
|---|---|
| `core/fobj.c` | objects: make, parse, id |
| `core/fsig.c` | algorithms by name, signature blocks, checking |
| `core/fkeys.c` | a node's keys from its seed; bundles, pins, key lines; publisher keys |
| `core/fstore.c` | the store: records, signatures merged |
| `core/fsess.c` | sessions, the handshake |
| `core/fnet.c` | node lists, moderators, profiles |
| `core/fmail.c` | sealing and opening |
| `core/fradio.c` | the radio link |
| `core/fnode.c` | the node: configuration, membership, signatures and policy, sessions, the local interface, mail, cancels |
| `core/fadmin.c` | the commands |
| `linux/main.c` | the Linux daemon: `poll()`, TCP, the Unix socket |
| `zeitlos/fed.c` | Zeitlos: `net`'s listener and raw sockets, the port `fed0` |
| `sw/common/` | `zmlkem1024.c`, `zmldsa.c`, `zslhdsa.c` over the vendored references ([mlkem.md](mlkem.md), [mldsa.md](mldsa.md), [slhdsa.md](slhdsa.md)); `z25519.c`, `zsha256.c`, `zkeccak.c`, `zjson.c` -- with hardware paths |

**Tests** (`make -C sw/apps/fed test`, and `make live`):

| suite | checks | what |
|---|---|---|
| `test_fobj` | 7, over 506 vectors | objects, against an independent Python implementation (`fed_ref.py`), both ways |
| `test_fkeys` | 35 | keys from seeds, bundles, key lines, and every algorithm's signatures **byte for byte** against `cryptography`, dilithium-py and the release tooling's SLH-DSA; signature blocks; bad bundles |
| `test_fstore` | 82 | every crash the store claims to survive, made to happen; a fuzz against a model; cancels; sources; signatures merged, and after a crash |
| `test_fsess` | 25 | stores syncing both ways; relays; a store lost; a session cut at 47 points; strangers, an impostor, the wrong node, tampering; a bad signature dropped |
| `test_handshake` | 13 | the whole handshake, known answers recomputed with kyber-py |
| `test_fnode` | 60 | configuration, rate limits, membership from real signed lists, the local interface |
| `test_fnet` | 15 | every kind of wrong list refused whole; moderators; profiles |
| `test_fmail` | 12 | sealed letters byte for byte against Python; every byte tampered with; round trips |
| `test_fradio` | 22 | three nodes and the air -- clean, 30% lost, 10% damaged, a stranger; what is never announced |
| `test_zfed` | 17 | the Zeitlos program against a scripted kernel, a real Linux `fed` over TCP, and a scripted `mesh0` |
| `test_zadmin` | 11 | `run fed ...` against a real Linux `fed`, its output on the posix terminal |
| `live_fed.py` | 26 | two and three daemons: signed posts both ways, resuming, joining and leaving |
| `live_mail.py` | 11 | keys spreading by themselves; a letter only its node can open |
| `live_cancel.py` | 11 | authors, others, moderators; a cancel before its target |
| `live_profile.py` | 14 | a mixed network: required signatures, the network's limit, link limits at either end |
| `live_admin.py` | 32 | the commands; the same through ADMIN, and every refusal check-add makes; a list saved and loaded; the publisher key replaced, and members following |

`tests/gen_fed_vectors.py`, `gen_handshake_kat.py` and `gen_mail_kat.py`
regenerate the known answers.

### On Zeitlos

`run fed`. It registers `fed0`, keeps its files in `/data/fed`, reads its
seed from the key/value store, listens through `net` and dials its peers
through `net`'s raw sockets, one at a time -- every connect and DNS lookup
answered in its loop, since blocking helpers would drop other sessions'
messages. Its image is ~345 KB, its static memory ~1.4 MB -- three
sessions of ~80 KB, client buffers sized for a 29 KB record -- for the
32 MB boards; its stack 128 KB, for ML-DSA. The address check in lists
knows only literal IP addresses there.

### The board's limits

- **One outbound connection at a time**: two client sockets in the whole
  system. Inbound connections count against the TCP pool of eight; `fed`
  takes at most two.
- **About 11 KB/s.** 1,000 typical posts are about 1 MB.
- **Eight file handles for the whole system**; `fed` never holds more than
  two.
- **Signing blocks fed while it runs**: ML-DSA a few seconds; SLH-DSA, on
  a board with the block, about a minute -- long enough for a session in
  progress to time out and be tried again.
- **Catching up costs checks**: 1,000 ML-DSA-signed posts ≈7–13 min
  *(est.)*, Ed25519 ≈2 min (measured). Each is checked once.

### Hardware

Three blocks make the numbers above ([crypto_hw_options.md](crypto_hw_options.md)):

- **SHA-256** ([sha256_hw.md](sha256_hw.md)): ids, pins, HMAC -- and
  SLH-DSA, which is nearly all SHA-256; with it, a board signs with
  SLH-DSA.
- **Keccak** ([keccak_hw.md](keccak_hw.md)): ML-KEM's and ML-DSA's hashing.
- **montmul with a register file** ([montmul.md](montmul.md),
  [z25519.md](z25519.md)): Ed25519, with Monocypher's exact verdicts.

Each is claimed by one process at a time; the kernel clears and releases a
block whose owner dies, so nothing leaks between processes.
