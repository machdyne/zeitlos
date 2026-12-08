#!/usr/bin/env python3
# A BBS joins a network, and leaves it, from its sysop's screens alone;
# the forum editor; the network's forums. docs/bbs.md, "The network" and
# "Forums".
#
#   make -C sw/apps/bbs live       (builds bbs-linux and ../fed's fed-linux)
#
# alpha publishes network t: its BBS puts its federated forums on
# t/forums. gamma -- a fed that follows no network, a BBS with forums of
# its own -- joins with the code from alpha's letter, pasted in two
# pieces: t's forums arrive and are carried, its own "general" untouched.
# Its sysop drops one and attaches it again; leaves t, which alpha's
# sysop sees as a request; then starts a network of its own. On alpha:
# forums added, changed, moved, put on the network, deleted and brought
# back, forums.cfg's comments kept.
import os, re, socket, subprocess, sys, tempfile, time, shutil

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
BBS = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./bbs-linux")
FED = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "../fed/fed-linux")
checks = fails = 0
def ck(ok, what):
    global checks, fails
    checks += 1
    if not ok:
        fails += 1
        print("FAIL:", what)

def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

base = tempfile.mkdtemp(prefix="bbs-join-")
FA, FG, BA, BG = [os.path.join(base, d) for d in ("fed-a", "fed-g", "bbs-a", "bbs-g")]
for d in (FA, FG, BA, BG): os.makedirs(d)
def key(d): return subprocess.check_output([FED, "--dir", d, "key"]).decode().splitlines()[1]
ka, kg = key(FA), key(FG)
pub = [l for l in subprocess.check_output([FED, "--dir", FA, "publisher", "keygen"]).decode().splitlines()
       if l.startswith("slh-dsa-sha2-128s:")][0]
pa, pg, ta, tg = free_port(), free_port(), free_port(), free_port()
open(os.path.join(FA, "fed.cfg"), "w").write(
    "name: alpha\nlisten: %d\npoll_seconds: 1\nsubscribe: t/*\nnetwork: t %s\n" % (pa, pub))
G_FED = "name: gamma\nlisten: %d\npoll_seconds: 1\n# gamma's own words\n" % pg
open(os.path.join(FG, "fed.cfg"), "w").write(G_FED)
A_FORUMS = ("# alpha's forums -- a comment that stays\n"
            "general; General; 0; 10; Anything at all; t/forum/general\n"
            "news; News; 0; 10; What happened; t/forum/news\n"
            "\n# below: this BBS only\n"
            "local; Local; 0; 10; This node only\n")
G_FORUMS = "general; Our general; 0; 10; Gamma's own\nchat; Chat; 0; 10; Talk\n"
for d, f, forums in ((BA, FA, A_FORUMS), (BG, FG, G_FORUMS)):
    open(os.path.join(d, "bbs.cfg"), "w").write("name: %s\nfed: %s/fed.sock\n" % (os.path.basename(d), f))
    open(os.path.join(d, "forums.cfg"), "w").write(forums)

procs = {}
def start(name, argv, sock=None):
    procs[name] = subprocess.Popen(argv, stderr=open(os.path.join(base, name + ".log"), "a"))
    if sock:
        for _ in range(200):
            if os.path.exists(sock): return
            time.sleep(0.05)
        raise SystemExit(name + " did not start")
def stop(name):
    procs[name].terminate(); procs[name].wait(timeout=10)

class Caller:
    """A caller by SSH, on the BBS's socket (live_fed.py's SshCaller)."""
    def __init__(self, bbsdir):
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(os.path.join(bbsdir, "bbs.sock"))
        self.s.sendall(b"ZBBS1 ssh 192.0.2.9 -\n")
        self.s.settimeout(0.2); self.screen = b""
        until = time.time() + 10
        answered = False
        while time.time() < until and b"NEW to join" not in self.screen:
            self.drain(0.2)
            if not answered and b"\x1b[6n" in self.screen:
                self.s.sendall(b"\x1b[1;1R"); answered = True
    def drain(self, secs):
        until = time.time() + secs
        while time.time() < until:
            try:
                d = self.s.recv(65536)
                if not d: return
                self.screen += d
            except socket.timeout: pass
    def type(self, s, wait=0.35):
        self.s.sendall(s.encode()); self.drain(wait)
    def now(self):
        return self.screen.split(b"\x1b[2J")[-1].decode("utf-8", "replace")
    def join(self, handle, pw="hunter22"):
        self.type("new\r"); self.type(handle + "\r"); self.type(pw + "\r"); self.type(pw + "\r")
        self.type("Somewhere\r"); self.type("y", 0.6)
        for _ in range(8):
            if b"Main menu" in self.screen[-3000:]: break
            self.type("\r", 0.25)
    def menu(self):
        for _ in range(8):
            if "Main menu" in self.now(): return
            self.type("q", 0.3)

SNAPS = os.environ.get("BBS_SNAPS")	# a directory: each screen named below, as an 80x24 VT100 shows it
def snap(c, name):
    if not SNAPS: return
    import pyte
    sc = pyte.Screen(80, 24); st = pyte.ByteStream(sc); st.feed(c.screen)
    open(os.path.join(SNAPS, name + ".txt"), "w").write("\n".join(sc.display) + "\n")

def wait_for(pred, secs):
    until = time.time() + secs
    while time.time() < until:
        if pred(): return True
        time.sleep(0.3)
    return pred()

def text(p):
    try: return open(p).read()
    except OSError: return ""

def in_fed_store(feddir, needle):
    for root, _, files in os.walk(os.path.join(feddir, "store")):
        for f in files:
            try:
                if needle in open(os.path.join(root, f), "rb").read(): return True
            except OSError: pass			# renamed under us: a file being replaced
    return False

def log_of(bbsdir, tag): return text(os.path.join(bbsdir, "msgs", tag + ".log"))
def fed_nodes(): return subprocess.run([FED, "--dir", FA, "nodes"], capture_output=True, text=True).stdout

def fed_pub(fdir, topic, payload):
    s = socket.socket(socket.AF_UNIX); s.connect(os.path.join(fdir, "fed.sock"))
    p = payload.encode()
    s.sendall(b"PUB %s bbs.post json log - %d\n" % (topic.encode(), len(p)) + p)
    r = s.recv(200); s.close(); return r

try:
    start("fed-a", [FED, "--dir", FA, "--bind", "127.0.0.1"], os.path.join(FA, "fed.sock"))
    start("fed-g", [FED, "--dir", FG, "--bind", "127.0.0.1"], os.path.join(FG, "fed.sock"))
    ck(subprocess.run([FED, "--dir", FA, "add", "alpha", ka, "addr=127.0.0.1:%d" % pa], capture_output=True).returncode == 0,
       "alpha publishes t's list")
    start("bbs-a", [BBS, "-d", BA, "-t", str(ta)], os.path.join(BA, "bbs.sock"))
    start("bbs-g", [BBS, "-d", BG, "-t", str(tg)], os.path.join(BG, "bbs.sock"))
    import json
    hello = json.dumps({"from": "phil", "subject": "Hello", "date": int(time.time()), "body": "Hello from Alpha", "post": "tok-hello"})
    ck(fed_pub(FA, "t/forum/general", hello).startswith(b"OK"), "(a post on t/forum/general)")

    # -- alpha's BBS: the network's forums, published --
    ck(wait_for(lambda: in_fed_store(FA, b"bbs.forums") and in_fed_store(FA, b"t/forum/news"), 15),
       "alpha's BBS publishes t/forums -- its two federated forums")

    # -- the forum editor --
    phil = Caller(BA); phil.join("phil")
    phil.type("s"); phil.type("f", 0.6)
    s = phil.now()
    ck("Forums" in s and "general" in s and "t/forum/news" in s and "local" in s, "Sysop, F: the forums, each with its network")
    snap(phil, "1-forums")
    phil.type("a", 0.4); phil.type("dev\r"); phil.type("Development\r"); phil.type("Building it\r"); phil.type("\r"); phil.type("\r", 0.6)
    fa = text(os.path.join(BA, "forums.cfg"))
    ck("dev; Development; 0; 10; Building it\n" in fa and fa.startswith(A_FORUMS), "A: dev added at the end, every other byte kept")
    phil.type("a", 0.4); phil.type("news\r", 0.4)
    ck("A forum here has that tag" in phil.screen.decode("utf-8", "replace")[-600:], "a tag taken: refused")
    phil.type("\r", 0.6)
    for _ in range(3): phil.type("\x1b[B")                       # the bar on dev
    phil.type("t", 0.4)
    ck("Put dev on t, as t/forum/dev?" in phil.now(), "T on a local forum: put it on the network?")
    snap(phil, "2-forums-share")
    phil.type("y", 0.8)
    ck("dev; Development; 0; 10; Building it; t/forum/dev" in text(os.path.join(BA, "forums.cfg")), "dev on t now")
    ck(wait_for(lambda: in_fed_store(FA, b"t/forum/dev"), 10), "and t/forums published again, with it")
    phil.type("\x1b[A", 0.2)                                      # local
    phil.type("e", 0.4); phil.type("\x08" * 5 + "Local here\r"); phil.type("\r"); phil.type("\r"); phil.type("\r", 0.6)
    fa = text(os.path.join(BA, "forums.cfg"))
    ck("local; Local here; 0; 10; This node only\n" in fa and "# below: this BBS only\n" in fa, "E: local renamed, the comment above it kept")
    phil.type("[", 0.6)
    fa = text(os.path.join(BA, "forums.cfg"))
    ck(fa.index("local;") < fa.index("news;") and "# below: this BBS only\nlocal;" in fa, "[: local up one, its comment with it")
    phil.type("d", 0.4)
    ck("Delete local?" in phil.now(), "D: delete local?")
    phil.type("y", 0.6)
    fa = text(os.path.join(BA, "forums.cfg"))
    ck("local;" not in fa and "# below: this BBS only" in fa and "local; Local here" in text(os.path.join(BA, "forums-removed")),
       "deleted: out of forums.cfg, kept in forums-removed")
    phil.type("r", 0.6)
    ck("Forums removed" in phil.now() and "local" in phil.now(), "R: the removed forums")
    snap(phil, "3-forums-removed")
    phil.type("\r", 0.8)
    fa = text(os.path.join(BA, "forums.cfg"))
    ck("local; Local here; 0; 10; This node only" in fa and "local" not in text(os.path.join(BA, "forums-removed")),
       "Enter: local back, as it was")
    phil.type("q", 0.4); phil.type("q", 0.4); phil.menu()

    # -- gamma joins: its sysop, the code in two pieces --
    gina = Caller(BG); gina.join("gina")
    gina.type("s"); gina.type("n", 1.5)
    h = gina.now()
    ck("in no network yet" in h and kg in h.replace("\r\n", ""), "gamma, Sysop, Network: no network; its key line, whole")
    snap(gina, "4-gamma-network-none")
    ck(subprocess.run([FED, "--dir", FA, "add", "gamma", kg], capture_output=True).returncode == 0, "(alpha's sysop adds gamma)")
    code = "zfed2join:t:%s:%s@127.0.0.1:%d" % (pub, ka[6:], pa)
    gina.type("j", 0.5)
    ck("Join code" in gina.now(), "J: the join code asked for")
    gina.type(code[:100] + "\r", 0.4)
    ck("the rest" in gina.screen.decode("utf-8", "replace")[-300:], "the first piece: the rest asked for")
    snap(gina, "5-gamma-join-code")
    gina.type(code[100:] + "\r", 2.0)
    s = gina.screen.decode("utf-8", "replace")[-1500:]
    ck("Done." in s and "joined t" in s, "the second: joined (%s)" % s[-300:])
    snap(gina, "6-gamma-joined")
    gf = text(os.path.join(FG, "fed.cfg"))
    ck(gf.startswith(G_FED) and "network: t " + pub in gf, "gamma's fed.cfg: t added, its own lines kept")
    ck(wait_for(lambda: "t/forum/general" in text(os.path.join(BG, "forums.cfg")), 40), "t's forums arrive in gamma's BBS")
    gfo = text(os.path.join(BG, "forums.cfg"))
    ck(gfo.startswith(G_FORUMS), "gamma's own forums untouched")
    ck(re.search(r"^general-t; General; 0; 10; Anything at all; t/forum/general$", gfo, re.M) is not None
       and "; t/forum/news" in gfo and "; t/forum/dev" in gfo, "carried: t's general as general-t (its own kept), news, dev")
    ck(wait_for(lambda: "Hello from Alpha" in log_of(BG, "general-t"), 30), "and their posts, as history")
    gina.type("\r", 0.3)
    gina.type("r", 1.5)
    ck("on the list" in gina.now() and "alpha" in gina.now(), "Network again: on t's list; alpha as a peer")
    snap(gina, "7-gamma-network")

    # -- the network's forums, from gamma: drop one, attach it again --
    gina.type("f", 0.6); gina.type("n", 0.6)
    s = gina.now()
    ck("The networks' forums" in s and "carried, as general-t" in s and "carried, as news" in s, "F, N: t's forums, how each is carried")
    snap(gina, "8-gamma-net-forums")
    for _ in range(1): gina.type("\x1b[B")
    gina.type("d", 0.4); gina.type("y", 0.6)
    gfo = text(os.path.join(BG, "forums.cfg"))
    ck(re.search(r"^news; News; 0; 10; What happened$", gfo, re.M) is not None and "t/forum/news" in text(os.path.join(BG, "forums-dropped")),
       "D: news dropped -- local now, remembered as dropped")
    ck("dropped" in gina.now(), "shown as dropped")
    gina.type("a", 0.4); gina.type("news\r", 0.6)
    ck("news; News; 0; 10; What happened; t/forum/news" in text(os.path.join(BG, "forums.cfg"))
       and "t/forum/news" not in text(os.path.join(BG, "forums-dropped")), "A: attached to news again")
    gina.type("q", 0.4); gina.type("q", 0.4)

    # -- gamma starts a network of its own, and is in two --
    gina.type("s"); gina.type("n", 1.5)
    gina.type("s", 0.5); gina.type("g2\r"); gina.type("127.0.0.1:%d\r" % pg, 2.0)
    s = gina.screen.decode("utf-8", "replace")[-1500:]
    ck("g2 started" in s and "slh-dsa-sha2-128s:" in s and "publisher-g2.key" in s, "S: g2 started -- its publisher key, and back it up")
    snap(gina, "11-gamma-started")
    ck(os.path.exists(os.path.join(FG, "publisher-g2.key")), "publisher-g2.key beside fed.cfg")
    gina.type("y", 1.0)
    gfo = text(os.path.join(BG, "forums.cfg"))
    ck("; g2/forum/general" in gfo and "; g2/forum/chat" in gfo, "its own forums on g2")
    ck("; t/forum/general" in gfo and "; t/forum/news" in gfo, "t's still carried: in two networks now")
    ck(wait_for(lambda: in_fed_store(FG, b"g2/forum/chat") and in_fed_store(FG, b"bbs.forums"), 15), "g2/forums published")
    hello2 = json.dumps({"from": "phil", "subject": "Again", "date": int(time.time()), "body": "Still here, t", "post": "tok-again"})
    ck(fed_pub(FA, "t/forum/general", hello2).startswith(b"OK"), "(another post on t)")
    ck(wait_for(lambda: "Still here, t" in log_of(BG, "general-t"), 40), "and t's posts still arrive, beside g2's")
    gina.type("\r", 0.3); gina.type("r", 1.5)
    h = gina.now()
    ck("this node publishes it" in h and "on the list of 2 nodes" in h, "Network: g2 its own, t joined")
    snap(gina, "11a-gamma-two-networks")

    # -- gamma leaves t; g2 stays --
    gina.type("l", 0.5)
    ck("Leave it?" in gina.screen.decode("utf-8", "replace")[-800:], "L: leave t? (g2 is its own: not offered)")
    gina.type("y", 1.5)
    s = gina.screen.decode("utf-8", "replace")[-1200:]
    ck("leaving t" in s and "local now" in s, "leaving: asked; this BBS's t forums local")
    gfo = text(os.path.join(BG, "forums.cfg"))
    ck("t/forum/" not in gfo and "general-t; General" in gfo and "; g2/forum/chat" in gfo, "gamma's forums.cfg: t's forums local, kept; g2's as they were")
    ck(wait_for(lambda: "network: t" not in text(os.path.join(FG, "fed.cfg")), 60), "then t out of gamma's fed.cfg")
    gf = text(os.path.join(FG, "fed.cfg"))
    ck(gf.startswith(G_FED) and "network: g2 " in gf and "peer:" not in gf, "g2's lines kept, t's peer gone")
    ck(wait_for(lambda: "\t" + kg[6:70] in text(os.path.join(BA, "leave-requests-t")), 30), "alpha's BBS: gamma's request to leave t")
    phil.type("s"); phil.type("n", 1.5)
    snap(phil, "9a-alpha-network")
    phil.type("n", 1.5)
    ck("1 request" in phil.now(), "alpha's sysop: the node list, 1 request")
    snap(phil, "9-alpha-nodes")
    phil.type("r", 0.6)
    ck("Request 1 of 1: to leave" in phil.now() and "gamma" in phil.now(), "R: gamma asks to leave")
    snap(phil, "10-alpha-leave-request")
    phil.type("y", 4.0)
    ck(wait_for(lambda: "gamma" not in fed_nodes(), 10), "Y: gamma off t's list")
    ck("gamma" not in text(os.path.join(BA, "leave-requests-t")), "and the request gone")
finally:
    for n in list(procs):
        try: stop(n)
        except Exception: procs[n].kill()
print("bbs join: %d checks, %d failed" % (checks, fails))
if fails:
    print("logs in", base)
else:
    shutil.rmtree(base)
sys.exit(1 if fails else 0)
