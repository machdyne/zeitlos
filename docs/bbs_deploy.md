# Running a node in the cloud

A BBS and its zfed node ([fed.md](fed.md)) on a Linux cloud server:
callers by telnet and SSH, posts and mail exchanged with the rest of
the network. For Ubuntu 24.04; other systemd distributions differ
mostly in package names.

**The short way:** `sudo sw/apps/bbs/linux/install.sh` from a clone does
steps 2 to 7 -- it asks two names, and never touches your own SSH --
and, run again, updates ([quickstart.md](quickstart.md)). This page is
the long way, and why each step.

Run the commands as an ordinary user with sudo. The examples use
`bbs.example.com`, the network `mynet` and the node `mynode` --
substitute your own. Callers start on the **test ports 2323 (telnet)
and 2222 (SSH)**; "The usual ports" moves them to 23 and 22.

| port | |
|---|---|
| 22 | your own SSH -- untouched |
| 2323, later 23 | telnet, for callers |
| 2222, later 22 | SSH, for callers: a second sshd, for the BBS alone |
| 9070 | zfed: other nodes |

## 1. Before you start

- A DNS name pointing at the server.
- In the cloud provider's firewall: TCP 2222, 2323 and 9070 open.

## 2. Build and install

```
sudo apt update && sudo apt install -y build-essential git
git clone https://github.com/machdyne/zeitlos ~/zeitlos
cd ~/zeitlos
make -C sw/apps/bbs linux && make -C sw/apps/fed linux

sudo useradd --system --create-home --home-dir /var/lib/bbs --shell /bin/sh bbs
sudo passwd -d bbs
sudo install -m 755 sw/apps/bbs/bbs-linux /usr/local/bin/bbs
sudo install -m 755 sw/apps/fed/fed-linux /usr/local/bin/fed
sudo install -d -o bbs -g bbs -m 700 /var/lib/fed
sudo cp -r sw/apps/bbs/data/. /var/lib/bbs/
sudo chown -R bbs:bbs /var/lib/bbs
```

Everything runs as the `bbs` account. It has no password and the shell
`/bin/sh`, exactly: the only place it can log in is the BBS's own sshd
(step 6), which runs nothing but the BBS.

## 3. The node

```
sudo fed key
```

makes the node's seed and prints its **key line** -- `zfed2:...`, public,
safe to share -- and its fingerprint. The seed stays in
`/var/lib/fed/node.key`; nothing prints it. **Back it up** (step 9).

Then `/var/lib/fed/fed.cfg` (`sudo -u bbs nano /var/lib/fed/fed.cfg`) --
**only your node's own two lines**:

```
name: mynode
listen: 9070
```

**Starting a network, or joining one, is done from the BBS** once it
runs (step 5): call it, Sysop, `N` Network -- `S` starts one (a name,
this node's address; it makes the publisher key, `publisher-<name>.key`:
back it up), `J` joins one with the code from the publisher's letter.
fed changes `fed.cfg` itself and takes it at once. The rest of this step
is the same by hand, for those who prefer it.

**Starting a network by hand** -- your node publishes its list:

```
sudo fed publisher keygen
```

makes `/var/lib/fed/publisher.key` and prints its public key,
`slh-dsa-sha2-128s:...`. That key decides who is in your network: back
the file up offline, and publish the public key where members will look
for it -- your website, your repository. Then:

```
name: mynode
listen: 9070
network: mynet slh-dsa-sha2-128s:<the publisher key>
subscribe: mynet/*
```

and, once `fed` runs (step 5), put your own node on the list:
`sudo fed add mynode <your key line> addr=bbs.example.com:9070`.

**Joining one by hand** -- send your key line to its publisher first; they
tell you the network's name, their key line and their address; the
publisher key you take from where they publish it:

```
name: mynode
listen: 9070
network: mynet slh-dsa-sha2-128s:<the publisher key>
peer: <the publisher's key line> bbs.publisher.example:9070
subscribe: mynet/*
```

## 4. The BBS

Two files in `/var/lib/bbs`, **both** needed for federated forums:

- **`bbs.cfg`** -- your BBS's name and sysop, and **uncomment the last
  line**, which connects the BBS to its node:

  ```
  fed: /var/lib/fed/fed.sock
  ```

- **`forums.cfg`** -- nothing to do: joining carries the network's
  forums, and starting one offers to put yours on it; Sysop, `F` changes
  them later. (By hand: a sixth field on each forum the network carries,
  its topic, the same on every BBS --
  `general; General; 0; 10; Anything at all; mynet/forum/general`.)

## 5. Start it

```
sudo install -m 644 sw/apps/fed/linux/fed.service sw/apps/bbs/linux/bbs.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now fed bbs
journalctl -u bbs -n 20
```

The BBS's log must say **`fed: connected`**. Then call it -- **the first
account made is the sysop's**: `telnet bbs.example.com 2323`.

If you started a network, add nodes as they ask (step 8); `sudo fed
nodes` shows the list.

## 6. SSH for callers

```
sudo mkdir -p /etc/ssh/bbs /run/sshd
sudo ssh-keygen -q -t ed25519 -N "" -C bbs -f /etc/ssh/bbs/ssh_host_ed25519_key
sudo install -m 644 sw/apps/bbs/linux/sshd_bbs_config /etc/ssh/sshd_bbs_config
sudo sshd -t -f /etc/ssh/sshd_bbs_config
sudo install -m 644 sw/apps/bbs/linux/sshd-bbs.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl enable --now sshd-bbs
```

Callers: `ssh -p 2222 bbs@bbs.example.com`, Enter at the (empty)
password, then the BBS's own login.

## 7. The machine's firewall

With `ufw`, **allow your own SSH first**, or enabling it cuts you off:

```
sudo ufw allow OpenSSH
sudo ufw allow 2222/tcp && sudo ufw allow 2323/tcp && sudo ufw allow 9070/tcp
sudo ufw enable
```

## 8. Adding a node -- another server, or a Zeitlos board

1. **The new node's key line:** `sudo fed key` on a server, `run fed
   key` on a board.
2. **On the publisher:** its sysop asks on your BBS (`J`, "Join the
   network", by SSH), and you approve under Sysop, Network, `N`, `R` --
   they get a letter with the **join code**. Or by hand, after comparing
   fingerprints: `sudo fed add newnode <its key line>`.
3. **On the new node:** its BBS running with its `fed:` line (step 4; on
   a board, uncomment `fed: fed0` in `/data/bbs/bbs.cfg`, then `run fed`
   and `run bbs` -- a board needs no `listen:`, it calls out). Call it,
   Sysop, Network, `J`, and paste the join code: fed joins, and the
   network's forums arrive.

## 9. Keeping it

- **Back up `/var/lib/fed/node.key`** off the server, and
  **`publisher.key`** if your node publishes its network's list: that
  key decides who is in the network. If it is ever lost or stolen, make a
  new one (`sudo fed publisher keygen`, the old file moved away), `sudo
  fed trust mynet <the new key>`, and announce it where members look:
  each of them runs the same `fed trust` ([fed.md](fed.md), "The
  publisher key"). Also `/var/lib/bbs`: the users and messages.
- **Updating:** `git -C ~/zeitlos pull`, build and install (step 2's
  `make` and `install` lines), `sudo systemctl restart fed bbs`.
- **Logs:** `journalctl -u fed -u bbs -u sshd-bbs`.

## 10. The usual ports

**Telnet to 23:** `sudo systemctl edit bbs`,

```
[Service]
ExecStart=
ExecStart=/usr/local/bin/bbs -d /var/lib/bbs -t 23
```

then open 23 in both firewalls and `sudo systemctl restart bbs`.

**SSH for callers to 22 -- move your own SSH off 22 first.** This is
the one step that can lock you out, so keep your session open until
step 3 works. Your own SSH goes to 2222 here, the port the BBS's sshd
had: so the two swap.

1. Open 2222 at the provider, and `sudo ufw allow 2222/tcp`.
2. Point the BBS's sshd at 22 (it starts later):
   `sudo sed -i 's/^Port 2222$/Port 22/' /etc/ssh/sshd_bbs_config`.
   Then free 2222 and move the machine's sshd onto it -- on Ubuntu 24.04
   it is started from a socket: `sudo systemctl stop sshd-bbs`, `sudo
   systemctl edit ssh.socket`,

   ```
   [Socket]
   ListenStream=
   ListenStream=0.0.0.0:2222
   ListenStream=[::]:2222
   ```

   (both lines: the socket binds IPv6 only, and one line leaves IPv4
   callers refused), then `sudo systemctl daemon-reload && sudo
   systemctl restart ssh.socket`. Without the socket (`systemctl
   is-active ssh.socket` says inactive): `Port 2222` in
   `/etc/ssh/sshd_config`, and `sudo systemctl restart ssh`.
3. **From a second terminal**, `ssh -p 2222 you@bbs.example.com`. Only
   when that works:
4. `sudo systemctl start sshd-bbs`. `sudo ss -tlnp | grep -E ':(22|2222) '`
   shows both. Your own client now finds the BBS's host key on 22 and
   warns: `ssh-keygen -R bbs.example.com`.

Undoing step 2, from the session still open: `sudo systemctl revert
ssh.socket`, daemon-reload, restart `ssh.socket`.

## When something is not right

The BBS's log says most of it (`journalctl -u bbs`):

| it says | |
|---|---|
| `'general' has a topic, but bbs.cfg has no fed: line` | step 4: uncomment `fed:` in `bbs.cfg`, restart the BBS |
| `fed: nothing at ... -- is fed running?` | `sudo systemctl start fed` |
| `'announce' is not a zfed topic` | the sixth field must be the whole topic: `mynet/forum/announce` |

And:

- **`sudo fed nodes` says the running fed is older:** `sudo systemctl
  restart fed`.
- **A node does not connect:** is it on the list (`sudo fed nodes`)? Is
  9070 open at the provider? Its own log says what its session did.
- **A post does not arrive elsewhere:** the forum's topic must be the
  same on both BBSes, letter for letter, and both need step 4.
- **`ssh -p 2222` keeps asking for a password:** `sudo passwd -d bbs`,
  and `sudo usermod -s /bin/sh bbs`.
