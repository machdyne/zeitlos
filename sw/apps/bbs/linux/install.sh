#!/bin/sh
# A BBS and its zfed node on a Linux server, in one command -- and the
# same command again to update it. docs/quickstart.md; the long way, and
# why each step, is docs/bbs_deploy.md.
#
#   git clone https://github.com/machdyne/zeitlos && cd zeitlos
#   sudo sw/apps/bbs/linux/install.sh
#
# Asks two things the first time -- the BBS's name, and this node's name
# on a network -- then builds, installs and starts:
#
#   /usr/local/bin/bbs, fed          the programs
#   /var/lib/bbs, /var/lib/fed       their data, owned by the bbs account
#   bbs, fed, sshd-bbs               systemd units: telnet 2323, SSH 2222
#                                    for callers, zfed 9070
#
# Run again: builds and installs the programs, puts the units back and
# restarts -- nothing in /var/lib is touched, nor /etc/ssh/sshd_bbs_config
# once it exists, nor any `systemctl edit` of yours (the usual ports).
# Never touches your own SSH. With ufw active, opens the three ports.
#
# Options: --name "My BBS"  --node mynode  --yes (no questions: the
# defaults, or what is there already).
set -eu

NAME=""; NODE=""; YES=no
while [ $# -gt 0 ]; do
	case "$1" in
	--name) NAME="$2"; shift 2 ;;
	--node) NODE="$2"; shift 2 ;;
	--yes|-y) YES=yes; shift ;;
	-h|--help) sed -n '2,25p' "$0"; exit 0 ;;
	*) echo "install.sh: '$1'? --name NAME, --node NODE, --yes" >&2; exit 2 ;;
	esac
done

[ "$(id -u)" -eq 0 ] || { echo "install.sh: run it with sudo" >&2; exit 1; }
REPO=$(cd "$(dirname "$0")/../../../.." && pwd)
[ -f "$REPO/sw/apps/bbs/linux/main.c" ] || { echo "install.sh: run it from a clone of github.com/machdyne/zeitlos" >&2; exit 1; }
BBSD=/var/lib/bbs; FEDD=/var/lib/fed
FIRST=no; [ -f "$BBSD/bbs.cfg" ] || FIRST=yes

ask() {		# ask VAR "question" default
	if [ "$YES" = yes ] || [ ! -t 0 ]; then eval "$1=\"\$3\""; return; fi
	printf '%s [%s]: ' "$2" "$3"; read -r a
	[ -n "$a" ] || a=$3
	eval "$1=\"\$a\""
}

if [ "$FIRST" = yes ]; then
	[ -n "$NAME" ] || ask NAME "The BBS's name, as callers see it" "$(hostname -s) BBS"
	if [ -z "$NODE" ]; then
		d=$(hostname -s | tr 'A-Z_.' 'a-z--' | tr -cd 'a-z0-9-' | cut -c1-32)
		ask NODE "This node's name on a network (a-z 0-9 -)" "${d:-mynode}"
	fi
	case "$NODE" in *[!a-z0-9-]*|"") echo "install.sh: a node's name is a-z 0-9 -" >&2; exit 2 ;; esac
fi

echo "== building"
if ! command -v cc >/dev/null || ! command -v make >/dev/null; then
	command -v apt-get >/dev/null && { apt-get update -q && apt-get install -y -q build-essential; } \
		|| { echo "install.sh: needs cc and make (build-essential)" >&2; exit 1; }
fi
make -s -C "$REPO/sw/apps/bbs" linux
make -s -C "$REPO/sw/apps/fed" linux

echo "== installing"
id bbs >/dev/null 2>&1 || {
	useradd --system --create-home --home-dir "$BBSD" --shell /bin/sh bbs
	passwd -d bbs >/dev/null
}
install -m 755 "$REPO/sw/apps/bbs/bbs-linux" /usr/local/bin/bbs
install -m 755 "$REPO/sw/apps/fed/fed-linux" /usr/local/bin/fed
install -d -o bbs -g bbs -m 700 "$FEDD"
install -d -o bbs -g bbs -m 755 "$BBSD"

if [ "$FIRST" = yes ]; then
	# the data: the starting set, nothing already there replaced
	cp -rn "$REPO/sw/apps/bbs/data/." "$BBSD/" 2>/dev/null
	rm -f "$BBSD/bbs-board.cfg"
	esc=$(printf '%s' "$NAME" | sed 's/[&|\\]/\\&/g')
	sed -i -e "s|^name:.*|name: $esc|" -e "s|^# fed: /var/lib/fed/fed.sock|fed: /var/lib/fed/fed.sock|" "$BBSD/bbs.cfg"
	chown -R bbs:bbs "$BBSD"
fi
if [ ! -f "$FEDD/fed.cfg" ]; then
	# this node: its name and port; networks are joined from the BBS
	printf '# fed.cfg -- this node (docs/fed.md, "Configuration"). Networks are\n# joined or started from the BBS: Sysop, Network. fed adds their lines.\nname: %s\nlisten: 9070\npoll_seconds: 300\n' "$NODE" > "$FEDD/fed.cfg"
	chown bbs:bbs "$FEDD/fed.cfg"
fi
[ -f "$FEDD/node.key" ] || /usr/local/bin/fed --dir "$FEDD" key >/dev/null		# as root: fed gives it to bbs

echo "== SSH for callers (port 2222; your own SSH is not touched)"
mkdir -p /etc/ssh/bbs; mkdir -p -m 0755 /run/sshd
[ -f /etc/ssh/bbs/ssh_host_ed25519_key ] || ssh-keygen -q -t ed25519 -N "" -C bbs -f /etc/ssh/bbs/ssh_host_ed25519_key
[ -f /etc/ssh/sshd_bbs_config ] || install -m 644 "$REPO/sw/apps/bbs/linux/sshd_bbs_config" /etc/ssh/sshd_bbs_config
sshd -t -f /etc/ssh/sshd_bbs_config

echo "== starting"
install -m 644 "$REPO/sw/apps/fed/linux/fed.service" "$REPO/sw/apps/bbs/linux/bbs.service" \
	"$REPO/sw/apps/bbs/linux/sshd-bbs.service" /etc/systemd/system/
systemctl daemon-reload
systemctl enable -q fed bbs sshd-bbs
systemctl restart fed bbs sshd-bbs

if command -v ufw >/dev/null && ufw status 2>/dev/null | grep -q "Status: active"; then
	for p in 2222 2323 9070; do ufw allow "$p/tcp" >/dev/null; done
	echo "== ufw: 2222, 2323 and 9070 open"
fi

sleep 1
echo
if [ "$FIRST" = yes ]; then
	echo "Done. Call your BBS -- the first account made is the sysop's:"
	echo "    telnet $(hostname -f 2>/dev/null || hostname) 2323      or  ssh -p 2222 bbs@$(hostname -f 2>/dev/null || hostname)"
	echo "Then Sysop, Network: this node's key line; J joins a network, S starts one."
	echo "Open TCP 2222, 2323 and 9070 in your cloud provider's firewall too."
else
	echo "Updated and restarted."
fi
systemctl --no-pager --lines=0 status fed bbs sshd-bbs | grep -E "^[^ ]|Active:" || true
echo "Back up $FEDD/node.key (and any publisher-*.key there) somewhere safe."
