# Distributions

A **distribution** is someone publishing Zeitlos releases for boards to
update from: a name, a place where the releases are, and the keys they
are signed with. **Machdyne Zeitlos** is the one this tree builds by
default, and the only one known so far. A fork that publishes its own
releases is another; so is anyone hosting a set of their own.

What `update` does with a release is in [update.md](update.md). This
page is about where releases come from and why a board can trust them.

## What a distribution is

Three public facts, committed in `release/dist.cfg`:

```
name = Machdyne Zeitlos
url = http://zeitlos.machdyne.com/release/
key = slh-dsa-sha2-128s:<64 hex digits>
key = slh-dsa-sha2-128s:<64 hex digits>
```

- **name** is for people: `update` says where it is updating from.
- **url** is where boards fetch releases: the update store `zrelease`
  writes (objects named by hash, a manifest and its signature per
  release, `LATEST`), served as static files over plain HTTP.
- **key** is a public key. A board accepts a release whose manifest is
  signed by one of these keys, and nothing else. From 0.1.0 on they are
  **SLH-DSA** keys, written `slh-dsa-sha2-128s:<hex>` (see
  "Signatures"): the primary key, and a backup whose private half is
  kept offline. A bare `key = <64 hex digits>` is an Ed25519 key, which
  only boards before 0.1.0 check (see "Signatures" for the change).

`update` is built with them: `sw/apps/update/zdist.h` is made from
`dist.cfg` (`make -C sw/apps/update dist`) and committed, like
`sw/common/zabi.h`. The update build and `zrelease check` stop while it
is stale.

Two things are deliberately **not** in the repository, because the
repository is published: the **private key** that signs releases, and
**where `ship` uploads to**. Both are on the release machine only, in
`~/.zeitlos/` (or `$ZEITLOS_HOME`):

```
~/.zeitlos/slh.key        the SLH-DSA private key that signs: 128 hex digits, mode 600
~/.zeitlos/slh-backup.key its backup -- made here, then moved OFFLINE
~/.zeitlos/sign.key       the Ed25519 key, for boards before 0.1.0 only
~/.zeitlos/release.cfg    where ship uploads (below)
```

`zrelease` refuses a key file others can read, and one inside the
repository.

## Why plain HTTP is safe

Releases are fetched over plain HTTP, and the trust comes from the
signature, as Debian's apt has worked for decades:

1. `update` fetches the release's `manifest` and `manifest.sigs`, and
   checks the signature (SLH-DSA, FIPS 205; below) against the keys it
   trusts **before anything in the manifest is believed**.
2. The manifest names the release it is (`name v0.0.7`, signed), and
   `update` refuses one that is not the release it asked for: a server
   cannot pass off an older signed release as the one requested.
3. Every file is checked by **SHA-256** against the signed manifest
   before it is put in place. (Over TFTP a CRC is enough; it keeps out
   accidents, not people.)
4. Following `latest`, a release signed as **older** than the card's
   (its `made` time) is refused: a server going backwards may be serving
   an old release on purpose. Naming the older release, `update
   v0.0.6`, goes back to it; so does `-f`.

So a changed byte anywhere -- in transit, on a mirror, on a compromised
server -- stops the update or that file, and nothing unsigned reaches
the card. The private key is never on the server, so taking over the
server does not let anyone sign.

It also needs no clock, which TLS would (to check a certificate's
dates), and a new board with no card has none yet; and it costs `update`
far less code than TLS, X.509 and the ciphers would (some 80 KB and
33 KB of RAM, measured in `web`). And TLS would rest on the same
elliptic curves the signature no longer does.

What it does not give:

- **Privacy.** Someone watching the network can see that a board is
  updating and which files it fetches. They are public files.
- **Freshness beyond "not backwards".** A server can withhold a newer
  release; it cannot substitute an older one for a newer name.
- **A leaked key** can sign anything. The fix is a new key, and boards
  that trust only the old one have to be told (below). This is true of
  any key a board trusts.

TFTP is for development on a LAN: `zrelease tftp` does not sign, and
`update -t tftp` does not ask for a signature.

## Signatures

Every board's trust in an update rests on one signature, so it is the
one place Zeitlos uses the most conservative signature there is:
**SLH-DSA-SHA2-128s** (FIPS 205, [slhdsa.md](slhdsa.md)). It is built
from SHA-256 and nothing else -- no elliptic curves, which may be broken
or badly weakened, and no lattices -- and the files are already checked
by SHA-256 anyway.

`<release>/manifest.sigs`, one line per key:

```
slh-dsa-sha2-128s <public key, 64 hex> <signature, 15,712 hex>
```

The signature is pure SLH-DSA, deterministic, over the **SHA-256 of the
manifest's bytes**, with the context string `zeitlos manifest`. The
board hashes the manifest as it arrives and never holds it whole; the
check is ~2,150 SHA-256 compressions (through the SHA-256 block where a
board has one). `update` reads no other file and knows no other
algorithm; a line in one it does not know is passed over, so a later
release can add one.

The release machine signs in plain Python (`release/lib/slhdsa.py`, a
few seconds a release); the board checks with `sw/common/zslhdsa.c`, a
different implementation. Both are held to NIST's vectors, and to each
other: `update`'s tests check what the Python signed.

**The keys.** `zrelease keygen --slh --add` makes two: `slh.key`, which
signs, and `slh-backup.key`, which boards trust as well and whose
private half belongs **offline** (a USB stick, a safe) -- the way back if
`slh.key` is lost, without reflashing a single board. `zrelease` signs
with every SLH-DSA key it finds, and refuses to sign if `dist.cfg`
trusts none of them.

### The change, at 0.1.0

Boards up to 0.0.9 check `manifest.sig`, an Ed25519 signature, and read
it into a 2 KB buffer -- too small for an SLH-DSA line, which is why the
new signatures are in a file of their own. So 0.1.0 is signed **both
ways**: `manifest.sigs` for itself and later, and one last
`manifest.sig` so that 0.0.9 boards can update to it. From 0.1.0 on,
`update` contains no Ed25519 code at all.

On the release machine:

```
$ release/zrelease keygen --slh --add   # slh.key, slh-backup.key; both public keys into dist.cfg
  (move ~/.zeitlos/slh-backup.key offline now)
$ make -C sw/apps/update dist           # zdist.h: the SLH-DSA keys
$ git commit release/dist.cfg sw/apps/update/zdist.h
  ... build and ship 0.1.0: signed with SLH-DSA, and with sign.key while
      dist.cfg still lists its (bare) key ...
```

After 0.1.0 is out: delete the bare `key = ...` line from `dist.cfg`
(the Ed25519 one), and move `sign.key` off the release machine.
`zrelease` then writes no `manifest.sig`, and 0.0.9 boards update to
0.1.0 first (`update v0.1.0`), as the release that bridges.

**Until the SLH-DSA keys are in `dist.cfg`, an `update` built from this
tree trusts no key at all** and refuses every release, saying so. That is
on purpose: there is no key to fall back to.

## Making a distribution

On the release machine, once:

```
$ release/zrelease keygen --slh --add  # ~/.zeitlos/slh.key and slh-backup.key, their public keys into release/dist.cfg
$ make -C sw/apps/update dist        # sw/apps/update/zdist.h from it
$ git commit release/dist.cfg sw/apps/update/zdist.h
```

A fork also changes `name` and `url` in `dist.cfg`. Nothing else in the
code names Machdyne.

Then, per release, `zrelease build` writes the update store beside the
images (`release/dist/update/release/`, one store for every version, as
the server has it), and `zrelease ship` signs it and uploads it.

## Publishing

`zrelease ship VERSION` does two things:

1. **GitHub**: the release and every asset, as before -- every image,
   `zeitlos-arkmedium.img.gz` included.
2. **The distribution's server**: the update store, signed, and the
   images people download (`zeitlos.img.gz`, `zeitlos-serious.img.gz`,
   `zeitlos-base.img.gz`; not arkmedium, which is on GitHub only).

`--no-server` does only the first, `--server-only` only the second.
`ship` refuses to sign with a key `dist.cfg` does not list, since every
board would refuse what it signs.

The server part is rsync, as `~/.zeitlos/release.cfg` says:

```
slh_key     = ~/.zeitlos/slh.key               (the default; the backup beside it, slh-backup.key)
sign_key    = ~/.zeitlos/sign.key              (the default; Ed25519, until 0.1.0)
ship_store  = zeitlos@host:/srv/zeitlos/release/
ship_images = zeitlos@host:/srv/zeitlos/images/
ship_ssh    = ssh -i ~/.ssh/zeitlos_release    (optional)
```

in three passes: the objects first, then the manifests and their
signatures (`--delay-updates`, so each release's two appear together),
`LATEST` last -- a board never finds a manifest whose files are not
there yet. Nothing on the server is deleted: old releases stay, so
boards can still go back to them. Images go to `ship_images/vVERSION/`.

### The server

Static files, nothing else: no CGI, no PHP, nothing from the repository
runs there. The `zeitlos` account should be able to do one thing, write
into its directory with rsync, and not have a shell. With OpenSSH's
`rrsync` (shipped with rsync), its `~/.ssh/authorized_keys` holds the
release machine's public key as:

```
command="rrsync /srv/zeitlos",restrict ssh-ed25519 AAAA... release machine
```

and the paths in `release.cfg` are then relative to `/srv/zeitlos`.

Served over **plain HTTP**. A site that redirects everything to HTTPS
needs an exception for the release path, ahead of the redirect -- with
nginx, for example:

```
server {
    listen 80;
    server_name zeitlos.machdyne.com;
    location ^~ /release/ {
        alias /srv/zeitlos/release/;
        autoindex off;
    }
    location ^~ /images/ {
        alias /srv/zeitlos/images/;
    }
}
```

A host name of its own (`zeitlos.machdyne.com`) keeps it apart from
anything else on the web server, and lets it move to another server by
changing DNS. `update` says plainly when a server answers with a
redirect to `https://`: it cannot follow it, and should not need to.

Any static web server works -- keep-alive and `Content-Length` (or
chunks) are all `update` uses -- including one on a LAN:

```
$ release/zrelease http --dest /srv/www/zeitlos/release    # signed, like ship's
> update v0.0.7 -t http http://192.168.1.10/zeitlos/release/
```

## Following another distribution

A board follows the distribution its `update` was built with, unless
`/sys/zeitlos.cfg` on its card says otherwise ([config.md](config.md)):

```
system.update.url: http://example.org/zeitlos/release/
system.update.key: slh-dsa-sha2-128s:<their public key, 64 hex digits>
```

The URL alone is a **mirror** of the built-in distribution: same keys,
another server. URL and key are **another distribution**. Since
`update` needs a card anyway, and `zeitlos.cfg` is a file an update
keeps once it has been edited, this survives updates and goes with the
card. `update -t http URL` uses a URL once, with the same keys. A bare
64-digit key there is an Ed25519 one, which `update` from 0.1.0 on
refuses by name.

## Changing the key

A board knows the keys its `update` was built with (and the one in its
`zeitlos.cfg`). So a distribution changes keys in two steps:

1. Add the new key to `dist.cfg` and sign with **both**:
   `manifest.sigs` has one line per key, and a board accepts any line
   by a key it trusts. New builds of `update` carry both keys; old ones
   keep working.
2. Much later, stop signing with the old one. A board still on the old
   flash then refuses, and says why: reflash it, or put the new key in
   `system.update.key` (`system.update.key2` holds a second one).

Keys need changing rarely: a key that never leaves the release machine
can last as long as its algorithm does. The reasons to retire one are
that it leaked -- and then step 1 cannot help, since whoever has it can
sign too, which is what the offline backup key is for -- or that its
algorithm fell, which is what the change at 0.1.0 was.

## Known distributions

| name | URL | |
|---|---|---|
| Machdyne Zeitlos | `http://zeitlos.machdyne.com/release/` | this tree's default |

## Files

| | |
|---|---|
| `release/dist.cfg` | the distribution: name, URL, public keys |
| `release/lib/dist.py` | reads it, writes `zdist.h`, keygen, the release machine's config |
| `release/lib/slhdsa.py` | SLH-DSA-SHA2-128s in plain Python (FIPS 205): `manifest.sigs` |
| `release/lib/ed25519.py` | Ed25519 in plain Python (RFC 8032): `manifest.sig`, for boards before 0.1.0 |
| `release/lib/store.py` | `sign()`, `check_sigs()`, `check_sig()` |
| `sw/apps/update/zdist.h` | the distribution as `update` has it (generated) |
| `sw/apps/update/upd.c` | `sig_start()`, `sig_finish()`: what the board checks |
| `sw/common/zslhdsa.c` | the board's SLH-DSA ([slhdsa.md](slhdsa.md)) |
| `sw/apps/update/upd_net.c` | the HTTP client |
