# Run a node

A BBS of your own, on a network of BBSes: its forums shared, mail
between them. Four steps; nothing to edit. ([bbs.md](bbs.md) and
[fed.md](fed.md) have the whole story.)

## 1. Start it

**On a Zeitlos board:** Settings, **Services**, *BBS, with its zfed
node*: **Turn on**. It starts now, and at every start from then on.

**On a Linux server** (Ubuntu or another systemd distribution):

```
git clone https://github.com/machdyne/zeitlos && cd zeitlos
sudo sw/apps/bbs/linux/install.sh
```

It asks the BBS's name and your node's name, then builds, installs and
starts everything: telnet on 2323, SSH for callers on 2222, other nodes
on 9070 -- open those in your cloud provider's firewall. Your own SSH is
not touched. Run it again to update.

## 2. Call your BBS

Board: a terminal, `port bbs0`. Server: `telnet localhost 2323`.
**The first account made is the sysop's.** Then **Sysop, Network**: at
the top, your node's **key line** -- `zfed2:` and 128 hex digits.

## 3. Ask to join

Call the network's BBS **by SSH** -- for the Zeitlos network,
`ssh bbs@bbs.machdyne.com` -- make an account, and press **J**: paste
your key line, your node's name and its address (`host:9070`, or none
on a board, which calls out). The sysop approves; you get a letter with
a **join code**, `zfed2join:...`.

## 4. Join

Back on your BBS: **Sysop, Network, J**, paste the join code. A code
broken over several lines? Paste each piece and Enter: it asks for the
rest until it is whole. Within a few minutes your node is on the list,
and the network's forums arrive -- your own forums stay as they are.
Sysop, Network shows how it goes, and says what is wrong if something
is.

## And then

- **Sysop, F**: your forums -- add, change, move, delete (their messages
  are kept: R brings one back), put on a network or make local.
- **Start a network of your own:** Sysop, Network, **S** -- a name, and
  your node's address. Back up the `publisher-<name>.key` it makes:
  the network's list can be signed with nothing else.
- **Leave one:** Sysop, Network, **L**. Your forums of it become local.
- **Back up** your node's seed: `/var/lib/fed/node.key` on a server (on
  a board it is in the flash).
