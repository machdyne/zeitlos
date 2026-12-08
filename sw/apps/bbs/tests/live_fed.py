#!/usr/bin/env python3
# Two BBS nodes over zfed: each a fed daemon and bbs-linux, callers on
# telnet. docs/bbs.md, "Federation".
#
#   make -C sw/apps/bbs live       (builds bbs-linux and ../fed's fed-linux)
#
# alpha publishes network t's node list, naming both. A caller's post on
# alpha reaches beta's forum as handle@alpha, and the other way; a local
# forum stays local; with alpha's fed down a post waits in the outbox and
# goes when it is back; what arrives from elsewhere cannot carry escape
# sequences or pose as someone on another node; one post sent twice is
# one message. Posts are signed as their writer chooses, and carry their
# labels to the other node.
import os, re, socket, subprocess, sys, tempfile, time, shutil, json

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

base = tempfile.mkdtemp(prefix="bbs-fed-")
FA, FB, BA, BB = [os.path.join(base, d) for d in ("fed-a", "fed-b", "bbs-a", "bbs-b")]
for d in (FA, FB, BA, BB): os.makedirs(d)
def key(d): return subprocess.check_output([FED, "--dir", d, "key"]).decode().splitlines()[1]
ka, kb = key(FA), key(FB)
# alpha holds the network's publisher key
pub = [l for l in subprocess.check_output([FED, "--dir", FA, "publisher", "keygen"]).decode().splitlines()
       if l.startswith("slh-dsa-sha2-128s:")][0]
pa, ta, tb = free_port(), free_port(), free_port()
open(os.path.join(FA, "fed.cfg"), "w").write(
    "name: alpha\nlisten: %d\npoll_seconds: 1\npeer: %s\nsubscribe: t/*\nnetwork: t %s\n" % (pa, kb, pub))
open(os.path.join(FB, "fed.cfg"), "w").write(
    "name: beta\npoll_seconds: 1\npeer: %s 127.0.0.1:%d\nsubscribe: t/*\nnetwork: t %s\n" % (ka, pa, pub))
FORUMS = "general; General; 0; 10; Anything at all; t/forum/general\nlocal; Local; 0; 10; This node only\n"
for d, f in ((BA, FA), (BB, FB)):
    open(os.path.join(d, "bbs.cfg"), "w").write("name: %s\nfed: %s/fed.sock\nradio: on\n" % (os.path.basename(d), f))
    open(os.path.join(d, "forums.cfg"), "w").write(FORUMS)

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
    def __init__(self, port):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.s.settimeout(0.2); self.screen = b""
        # The BBS asks where the cursor is (ESC [6n) to tell what the
        # terminal is: answered as a VT100 answers it, and the login
        # prompt waited for before anything is typed.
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
    def join(self, handle, pw="hunter22"):
        self.type("new\r"); self.type(handle + "\r"); self.type(pw + "\r"); self.type(pw + "\r")
        self.type("Somewhere\r"); self.type("y", 0.6)
        # past the bulletins and what is new, to the menu -- and no further:
        # Enter at the menu chooses an item
        for _ in range(8):
            if b"Main menu" in self.screen[-3000:]: break
            self.type("\r", 0.25)
    def post(self, forum, subject, lines, keys=""):
        # the full-screen editor (zetta): the Subject field, Enter, the
        # text, Ctrl-S to post; then the signature (keys, e.g. "n", "r")
        # and Enter to send -- in a forum carried by fed
        self.type("f"); self.type("%d\r" % forum); self.type("w"); self.type(subject + "\r")
        self.type("\r".join(lines))
        self.type("\x13", 0.8)
        if forum == 1:
            for k in keys: self.type(k)
            self.type("\r", 0.8)
        text = self.screen.decode("utf-8", "replace")
        # any key -> the forum's list; q -> the forum list; q -> the main menu
        self.type("\r"); self.type("q"); self.type("q")
        return text

class SshCaller(Caller):
    """A caller by SSH, as sshd's ForceCommand (bbs --connect) presents one:
    on the BBS's socket, "ZBBS1 ssh <peer> -" first."""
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
    def now(self):
        """What came after the screen was last cleared, as text."""
        return self.screen.split(b"\x1b[2J")[-1].decode("utf-8", "replace")

def mail(c, to, subject, lines):
    # the mail's menu, W: zetta with To first; Ctrl-S sends
    c.type("m"); c.type("w"); c.type(to + "\r"); c.type(subject + "\r")
    c.type("\r".join(lines))
    c.type("\x13", 0.8)
    c.type("\r", 0.8)                            # signed as the BBS's default
    text = c.screen.decode("utf-8", "replace")
    c.type("\r"); c.type("q")                    # any key -> the mail's menu; q -> the main menu
    return text

def in_fed_store(feddir, needle):
    for root, _, files in os.walk(os.path.join(feddir, "store")):
        for f in files:
            if needle in open(os.path.join(root, f), "rb").read(): return True
    return False

def deleted(bbsdir, tag, needle):
    """Is the message holding `needle` marked deleted in the forum's index?
    (32-byte entries, little-endian: offset, length, ..., flags at 24.)"""
    import struct
    lp, ip = os.path.join(bbsdir, "msgs", tag + ".log"), os.path.join(bbsdir, "msgs", tag + ".idx")
    if not os.path.exists(ip): return None
    log, idx = open(lp, "rb").read(), open(ip, "rb").read()
    for i in range(0, len(idx) - 31, 32):
        off, ln = struct.unpack_from("<II", idx, i)
        if needle.encode() in log[off:off + ln]:
            return bool(struct.unpack_from("<I", idx, i + 24)[0] & 1)
    return None

def label(bbsdir, tag, needle):
    """The signature label of the message holding `needle` (IDX bits 4-6:
    1 unsigned, 3 Ed25519, 4 ML-DSA-65, 5 SLH-DSA), and its radio bit."""
    import struct
    lp, ip = os.path.join(bbsdir, "msgs", tag + ".log"), os.path.join(bbsdir, "msgs", tag + ".idx")
    if not os.path.exists(ip): return None
    log, idx = open(lp, "rb").read(), open(ip, "rb").read()
    for i in range(0, len(idx) - 31, 32):
        off, ln = struct.unpack_from("<II", idx, i)
        if needle.encode() in log[off:off + ln]:
            f = struct.unpack_from("<I", idx, i + 24)[0]
            return ((f >> 4) & 7, bool(f & 0x100))
    return None

def plain(b):
    """A screen's text without its escape sequences."""
    return re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", b.decode("utf-8", "replace"))

def log_of(bbsdir, tag):
    p = os.path.join(bbsdir, "msgs", tag + ".log")
    return open(p, "rb").read().decode("utf-8", "replace") if os.path.exists(p) else ""
def wait_for(pred, secs):
    until = time.time() + secs
    while time.time() < until:
        if pred(): return True
        time.sleep(0.2)
    return False

def fed_pub(fdir, topic, payload):
    s = socket.socket(socket.AF_UNIX); s.connect(os.path.join(fdir, "fed.sock"))
    p = payload.encode()
    s.sendall(b"PUB %s bbs.post json log - %d\n" % (topic.encode(), len(p)) + p)
    r = s.recv(200); s.close(); return r

try:
    start("fed-a", [FED, "--dir", FA, "--bind", "127.0.0.1"], os.path.join(FA, "fed.sock"))
    start("fed-b", [FED, "--dir", FB, "--bind", "127.0.0.1"], os.path.join(FB, "fed.sock"))
    ck(subprocess.run([FED, "--dir", FA, "add", "alpha", ka, "addr=127.0.0.1:%d" % pa], capture_output=True).returncode == 0 and
       subprocess.run([FED, "--dir", FA, "add", "beta", kb], capture_output=True).returncode == 0, "alpha publishes the list")
    start("bbs-a", [BBS, "-d", BA, "-t", str(ta)], os.path.join(BA, "bbs.sock"))
    start("bbs-b", [BBS, "-d", BB, "-t", str(tb)], os.path.join(BB, "bbs.sock"))
    time.sleep(2)

    # -- a post on alpha, in the federated forum --
    phil = Caller(ta); phil.join("phil")
    shown = phil.post(1, "Hello from Alpha", ["The first post over zfed.", "Two lines of it."])
    ck("How should it be signed?" in shown and "ML-DSA-65" in shown and "Ed25519" in shown,
       "written: the caller chooses how it is signed")
    ck("Sent to the network" in shown, "the caller is told it went to the network")
    ck(wait_for(lambda: "Hello from Alpha" in log_of(BB, "general"), 20), "it reaches beta's forum")
    lb = log_of(BB, "general")
    ck("from: phil@alpha" in lb, "as phil@alpha, the name from the node list")
    ck("Two lines of it." in lb, "the whole body")
    ck(wait_for(lambda: label(BB, "general", "Hello from Alpha") == (4, False), 10),
       "signed with ML-DSA-65, the default -- and so labelled on beta (%s)" % (label(BB, "general", "Hello from Alpha"),))
    ck(label(BA, "general", "Hello from Alpha") == (4, False), "and on alpha, where it was written")
    la = log_of(BA, "general")
    ck("from: phil\n" in la and re.search(r"id: [0-9a-f]{64}\n", la) is not None,
       "on alpha too, as plain phil, under its object id")

    # -- one on beta, back --
    anna = Caller(tb); anna.join("anna")
    anna.post(1, "Hello from Beta", ["Right back at you."])
    ck(wait_for(lambda: "from: anna@beta" in log_of(BA, "general"), 20), "a post on beta reaches alpha as anna@beta")

    # -- deleting a federated post (docs/fed.md, "Moderation") --
    # anna is beta's first account: its sysop. She may delete phil's post
    # THERE -- but beta is neither its origin nor a moderator, so the
    # cancel she sends is honoured nowhere else.
    ck(deleted(BB, "general", "Hello from Alpha") is False, "(beta has phil's post)")
    anna.type("f"); anna.type("1\r"); anna.type("a")
    ck(re.search(r"Signed\s+ML-DSA-65", plain(anna.screen)) is not None, "anna reads it: 'Signed ML-DSA-65'")
    anna.type("d", 0.8)
    ck("a cancel sent to the network" in anna.screen.decode("utf-8", "replace"), "anna, beta's sysop, deletes phil's post on beta")
    ck(deleted(BB, "general", "Hello from Alpha") is True, "deleted on beta")
    time.sleep(8)
    ck(deleted(BA, "general", "Hello from Alpha") is False, "but not on alpha: beta's cancel is not honoured there")
    anna.type("q"); anna.type("q"); anna.type("q")
    # phil deletes a post of his own: alpha is its origin -- honoured everywhere
    phil.post(1, "To be withdrawn", ["Posted, then deleted by its writer."])
    ck(wait_for(lambda: deleted(BB, "general", "To be withdrawn") is False, 20), "(phil's second post on beta)")
    phil.type("f"); phil.type("1\r"); phil.type("a")
    for _ in range(3):
        # the message on the screen now: what came after the last clear
        if b"To be withdrawn" in phil.screen.split(b"\x1b[2J")[-1]: break
        phil.type("n")
    phil.type("d", 0.8)
    ck(deleted(BA, "general", "To be withdrawn") is True, "phil deletes it on alpha")
    ck(wait_for(lambda: deleted(BB, "general", "To be withdrawn") is True, 25), "and on beta: his node's cancel honoured there")
    ck(deleted(BB, "general", "Hello from Beta") is False, "beta's own post untouched")
    phil.type("q"); phil.type("q"); phil.type("q")

    # -- unsigned, as its writer chose: so labelled --
    phil.post(1, "Not signed", ["Plain."], keys="n")
    ck(wait_for(lambda: label(BB, "general", "Not signed") == (1, False), 20), "a post sent unsigned: 'unsigned' on beta")
    # -- radio: Ed25519 chosen for it; a network that takes none says so --
    shown = phil.post(1, "Over the air", ["Short."], keys="r")
    ck("radio: yes" in plain(shown.encode()), "R: radio asked for")
    ck(wait_for(lambda: "Not posted: Over the air" in log_of(BA, "mail"), 20) and "takes no radio posts" in log_of(BA, "mail"),
       "network t takes no radio posts: phil is told so, in his mailbox")
    phil.screen = b""
    phil.type("f"); phil.type("1\r"); phil.type("w"); phil.type("Too long\r")
    for _ in range(12): phil.type("radio " * 15 + "\r", 0.15)	# 1,080 characters, a line at a time
    phil.type("\x13", 0.8); phil.type("r")
    ck("Too long for radio" in plain(phil.screen), "over 1,000 characters: too long for radio, said at once")
    phil.type("a"); phil.type("\r"); phil.type("q"); phil.type("q")

    # -- a local forum stays local --
    phil.post(2, "Just here", ["Not for the network."])
    time.sleep(4)
    ck("Just here" in log_of(BA, "local") and "Just here" not in log_of(BB, "local") and
       "Just here" not in log_of(BB, "general"), "a local forum's post stays on its node")

    # -- alpha's fed down: the post waits, then goes --
    stop("fed-a")
    time.sleep(1)
    shown = phil.post(1, "Queued while down", ["Sent when fed is back."])
    ck("Waiting for this node's fed" in shown, "fed down: the caller is told it waits")
    ob = os.path.join(BA, "fed-outbox")
    ck(os.path.exists(ob) and os.path.getsize(ob) > 0, "it is in the outbox")
    start("fed-a", [FED, "--dir", FA, "--bind", "127.0.0.1"], os.path.join(FA, "fed.sock"))
    ck(wait_for(lambda: "Queued while down" in log_of(BB, "general"), 30), "fed back: the post goes, and reaches beta")
    ck(wait_for(lambda: not os.path.exists(ob) or os.path.getsize(ob) == 0, 10), "and the outbox is empty")

    # -- what arrives from elsewhere: no escapes, no posing --
    evil = json.dumps({"from": "anna@beta", "subject": "Hi\u001b[2J", "date": int(time.time()),
                       "body": "ok\u001b]0;title\u0007 then \u009b31m red", "post": "evil1"})
    ck(fed_pub(FA, "t/forum/general", evil).startswith(b"OK"), "(a hostile post published on alpha)")
    ck(wait_for(lambda: "title then" in log_of(BB, "general"), 20), "it reaches beta")
    lb = log_of(BB, "general")
    ck("from: anna_beta@alpha" in lb, "an '@' in a remote handle cannot pose as anna@beta")
    raw = open(os.path.join(BB, "msgs", "general.log"), "rb").read()
    ck(b"\x1b" not in raw and b"\xc2\x9b" not in raw and b"\x07" not in raw, "no escape, no C1 CSI, no bell: taken out")

    # -- one post sent twice is one message --
    twice = json.dumps({"from": "carl", "subject": "Once", "date": int(time.time()), "body": "only once", "post": "tok-twice"})
    fed_pub(FA, "t/forum/general", twice)
    time.sleep(1.1)
    fed_pub(FA, "t/forum/general", twice)				# a new object: a later time
    time.sleep(6)
    ck(log_of(BB, "general").count("only once") == 1, "the same post twice (two objects, one token): one message")
    ck(log_of(BA, "general").count("only once") == 1, "on alpha too")
    # -- mail between nodes: sealed to the node, into the addressee's mailbox --
    shown = mail(phil, "anna@beta", "Hello Anna", ["A letter across nodes.", "Only beta can read it."])
    ck("Sent over the network, sealed" in shown, "phil writes to anna@beta: sent, sealed")
    ck(wait_for(lambda: label(BB, "mail", "Hello Anna") == (4, False), 25), "signed, ML-DSA-65: labelled so in anna's mail")
    ck(wait_for(lambda: "Hello Anna" in log_of(BB, "mail"), 25), "it arrives in beta's mail")
    lb = log_of(BB, "mail")
    ck("from: phil@alpha" in lb and "to: anna\n" in lb and "Only beta can read it." in lb,
       "from phil@alpha, to anna, the whole letter")
    ck(in_fed_store(FA, b"ZML2") and in_fed_store(FB, b"ZML2"), "(both fed stores hold the sealed letter)")
    ck(not in_fed_store(FA, b"Only beta can read it.") and not in_fed_store(FB, b"Only beta can read it."),
       "and in neither node's fed store in the clear: sealed all the way")
    mail(anna, "phil@alpha", "Re: Hello Anna", ["Got it. Hello back."])
    ck(wait_for(lambda: "Hello back." in log_of(BA, "mail"), 25) and "from: anna@beta" in log_of(BA, "mail"),
       "anna answers phil@alpha: it arrives, from anna@beta")

    # -- nobody by that name there: it comes back --
    mail(phil, "nobody@beta", "Anyone?", ["Is anybody home?"])
    ck(wait_for(lambda: "Not delivered: Anyone?" in log_of(BA, "mail"), 30), "a letter to nobody@beta: back to phil, not delivered")
    la = log_of(BA, "mail")
    ck("from: postmaster@beta" in la and "no user called nobody at beta" in la, "from beta's postmaster, saying why")

    # -- a node that is not on the network: refused at once --
    phil.type("m"); phil.type("w"); phil.type("anna@nowhere\r")
    ck("No node by that name on the network." in phil.screen.decode("utf-8", "replace"), "anna@nowhere: no such node, said at once")
    phil.type("\x18"); phil.type("y"); phil.type("\r"); phil.type("q")

    # -- a forum carried later: its history, once --
    older = json.dumps({"from": "carl", "subject": "Early news", "date": int(time.time()), "body": "news from before", "post": "tok-early"})
    ck(fed_pub(FA, "t/forum/news", older).startswith(b"OK"), "(a post on t/forum/news, which beta's BBS does not carry)")
    ck(wait_for(lambda: in_fed_store(FB, b"news from before"), 20), "it reaches beta's fed -- not shown: no forum for it")
    stop("bbs-b")
    open(os.path.join(BB, "forums.cfg"), "a").write("news; News; 0; 10; Carried later; t/forum/news\n")
    start("bbs-b", [BBS, "-d", BB, "-t", str(tb)], os.path.join(BB, "bbs.sock"))
    ck(wait_for(lambda: "news from before" in log_of(BB, "news"), 20), "beta's BBS carries it now: the older post arrives, as history")
    ck(wait_for(lambda: "the history of 1 forum taken" in open(os.path.join(base, "bbs-b.log")).read(), 10),
       "and says so: the history of 1 forum taken")
    ck(log_of(BB, "general").count("only once") == 1, "general, carried all along, not sent again")
    # -- joining the network from the BBS: asked by SSH, approved by the sysop --
    FC, FD = os.path.join(base, "fed-c"), os.path.join(base, "fed-d")
    for d in (FC, FD): os.makedirs(d)
    kc, kd = key(FC), key(FD)
    tel = Caller(ta); tel.join("tess")
    tel.type("j", 0.6)
    ck("needs a call by SSH" in tel.screen.decode("utf-8", "replace"), "join over telnet: refused, saying why (SSH)")
    carl = SshCaller(BA); carl.join("carl")
    carl.type("j", 0.6)
    ck("fed key" in carl.now() and "Key line" in carl.now(), "join by SSH: the form, asking for the key line")
    carl.type("zfed2:1x\r")
    ck("That is not a key line" in carl.now(), "a malformed key line: said at once")
    carl.type(kc[:60] + "\r", 0.4)
    ck("the rest" in carl.now(), "half of one (a wrapped copy): the rest asked for")
    carl.type("\r", 0.4)
    ck("That is not a key line" in carl.now(), "Enter alone then: not one -- asked again")
    carl.type(kc + "\r"); carl.type("alpha\r"); carl.type("\r"); carl.type("\r", 1.5)
    ck("That would not work" in carl.now() and "alpha is on the list already" in carl.now(),
       "a name already on the list: refused by fed's own check, before the sysop sees it")
    carl.type("y"); carl.type(kc + "\r"); carl.type("gamma\r"); carl.type("\r"); carl.type("\r", 1.5)
    fp = kc[6:10] + " " + kc[10:14]
    ck("Send it to the sysop?" in carl.now() and fp in carl.now(), "checked by fed: shown with its fingerprint, to send")
    carl.type("y", 0.6)
    ck("Your request is with the sysop" in carl.now(), "sent")
    ck("gamma" in open(os.path.join(BA, "join-requests-t")).read(), "kept in join-requests")
    # a second, to be declined
    dora = SshCaller(BA); dora.join("dora")
    dora.type("j", 0.6); dora.type(kd + "\r"); dora.type("delta\r"); dora.type("\r"); dora.type("\r", 1.5); dora.type("y", 0.6)
    # the sysop: told at the menu, and the requests in the Network screen
    for c in (tel, carl, dora): c.s.close()			# four callers at once, here: room for the sysop
    time.sleep(1)
    sys_ = SshCaller(BA)
    sys_.type("phil\r"); sys_.type("hunter22\r", 1.0)
    for _ in range(5):
        if "pending join request" in sys_.screen.decode("utf-8", "replace") or "Main menu" in sys_.now(): break
        sys_.type("\r", 0.3)
    ck("2 pending join requests" in sys_.screen.decode("utf-8", "replace"), "the sysop, arriving: 2 pending join requests")
    for _ in range(3):
        if "Main menu" in sys_.now(): break
        sys_.type("\r", 0.3)
    sys_.type("s"); sys_.type("n", 1.5)
    home = sys_.now()
    ck("This node" in home and "this node publishes it" in home and ka in home.replace("\r\n", "").replace("\n", ""),
       "Sysop, Network: this node, its key line whole, publishing t")
    sys_.type("n", 1.5)
    ck("Network: t" in sys_.now() and "alpha" in sys_.now() and "beta" in sys_.now() and "2 requests" in sys_.now(),
       "Sysop, Network: the node list, and 2 requests")
    sys_.type("r", 0.6)
    ck("Request 1 of 2: to join" in sys_.now() and "carl" in sys_.now() and "gamma" in sys_.now() and fp in sys_.now(),
       "R: the first request -- who, the node, its fingerprint")
    sys_.type("s", 0.6)
    ck("Request 2 of 2: to join" in sys_.now() and "delta" in sys_.now(), "S: skipped for later, the next one")
    sys_.type("n", 0.8)
    ck("Request 1 of 1: to join" in sys_.now() and "gamma" in sys_.now(), "N: declined; the skipped one is still there")
    sys_.type("y", 4.0)
    ck(wait_for(lambda: "gamma" in subprocess.run([FED, "--dir", FA, "nodes"], capture_output=True, text=True).stdout, 10),
       "Y: gamma on the network's list, published by alpha's fed")
    ck(not os.path.exists(os.path.join(BA, "join-requests-t")) or "gamma" not in open(os.path.join(BA, "join-requests-t")).read(),
       "and the request gone")
    lm = log_of(BA, "mail")
    ck("Your request to join the network" in lm and "delta" in lm and "declined" in lm, "dora told: declined")
    ck("Your node is on the network" in lm, "carl told: approved")
    code = re.search(r"^zfed2join:\S+$", lm, re.M)
    ck(code is not None and code.group(0) == "zfed2join:t:%s:%s@127.0.0.1:%d" % (pub, ka[6:], pa),
       "the letter: the join code -- t, its publisher key, alpha's key and address")
    # gamma's fed takes the code (what its BBS's Join does): nothing else
    if code:
        open(os.path.join(FC, "fed.cfg"), "w").write("name: gamma\npoll_seconds: 1\n")
        start("fed-c", [FED, "--dir", FC, "--bind", "127.0.0.1"], os.path.join(FC, "fed.sock"))
        s = socket.socket(socket.AF_UNIX); s.connect(os.path.join(FC, "fed.sock"))
        s.sendall(b"JOIN " + code.group(0).encode() + b"\n")
        r = s.recv(300); s.close()
        ck(r.startswith(b"OK joined t"), "gamma's fed: JOIN with the code (%r)" % r)
        ck(wait_for(lambda: in_fed_store(FC, b"Hello from Alpha"), 40), "gamma, joined from the letter alone: the forum arrives")
    # disable, and enable again: one key each, through fed
    ck("gamma" in sys_.now() and "Network: t" in sys_.now(), "after the last request: the node list again, gamma on it")
    for _ in range(2): sys_.type("\x1b[B")
    sys_.type("d"); sys_.type("y", 4.0)
    ck(wait_for(lambda: "gamma" not in subprocess.run([FED, "--dir", FA, "nodes"], capture_output=True, text=True).stdout, 10)
       and "(disabled)" in sys_.now(), "D: gamma off the network's list, shown here as disabled")
    sys_.type("d"); sys_.type("y", 4.0)
    ck(wait_for(lambda: "gamma" in subprocess.run([FED, "--dir", FA, "nodes"], capture_output=True, text=True).stdout, 10)
       and "(disabled)" not in sys_.now(), "D again: enabled -- back on the list, with the same key")
    sys_.type("\x1b[A"); sys_.type("\x1b[A"); sys_.type("x", 0.4)
    ck("Not this node" in sys_.now(), "X on alpha itself: refused")
finally:
    for n in list(procs):
        try: stop(n)
        except Exception: procs[n].kill()
print("bbs over fed: %d checks, %d failed" % (checks, fails))
if fails:
    print("logs in", base)
else:
    shutil.rmtree(base)
sys.exit(1 if fails else 0)
