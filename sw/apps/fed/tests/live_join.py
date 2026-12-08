#!/usr/bin/env python3
# Joining, leaving and starting a network through the local interface --
# what a BBS's Sysop, Network screens do: STATUS, JOIN, LEAVE, NETWORK
# NEW. fed changes only its own lines in fed.cfg, keeps every other byte,
# and takes the change at once. docs/fed.md, "Joining".
#
#   make -C sw/apps/fed live
import os, stat, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fedlive import Net, Check, free_port

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["p", "j", "q", "r"], pub="p")

def cfg(n): return open(os.path.join(net.dirs[n], "fed.cfg")).read()

def status(c):
    l = c.req("STATUS")
    if not l or not l.startswith("OK "): return {}
    out = {"peers": {}, "networks": {}}
    for ln in c.data(int(l.split()[1])).decode().splitlines():
        w = ln.split(" ")
        if w[0] == "node": out["node"] = w
        elif w[0] == "network": out["networks"][w[1]] = ln
        elif w[0] == "peer": out["peers"][w[1]] = ln
    return out

def wait_status(c, test, timeout=20):
    until = time.time() + timeout
    while time.time() < until:
        s = status(c)
        if s and test(s): return s
        time.sleep(0.3)
    return status(c)

try:
    # p publishes t; j will join it with a code
    net.cfg("p", "subscribe: t/*\n", listen=True)
    net.start("p")
    ck(net.add("p", "addr=127.0.0.1:%d" % net.ports["p"]).returncode == 0, "p on its own list")
    # a key line wrapped over two words still reads (a copy a terminal broke)
    lj = net.lines["j"]
    ck(net.run("p", "add", "j", lj[:70], lj[70:], "sysop=jo").returncode == 0, "fed add: a key line in two pieces, joined")
    cp = net.client("p")
    s = wait_status(cp, lambda s: "list=2" in s["networks"].get("t", ""))
    ck(s.get("node", [""])[0] == "node" and s["node"][1] == net.ids["p"] and s["node"][3] == "p",
       "STATUS: this node -- id, name")
    ck("member=yes" in s["networks"].get("t", "") and "publisher=yes" in s["networks"]["t"] and "list=2" in s["networks"]["t"],
       "STATUS: t -- on the list, the publisher, two nodes (%s)" % s["networks"].get("t"))

    pk = net.pubkey.split(":")[1]
    pid, ppin = net.lines["p"].split(":")[1:3]
    code = "zfed2join:t:slh-dsa-sha2-128s:%s:%s:%s@127.0.0.1:%d" % (pk, pid, ppin, net.ports["p"])
    wrapped = " ".join(code[i:i + 50] for i in range(0, len(code), 50))

    own = "name: j\npoll_seconds: 1\n# j's own comment, kept\nretain: 30d\nsubscribe: local/*   # mine\n"
    open(os.path.join(net.dirs["j"], "fed.cfg"), "w").write(own)
    net.start("j")
    cj = net.client("j")
    ck(cj.req("JOIN zfed2join:t:nonsense").startswith("ERR"), "JOIN: not a code -- refused")
    ck(cj.req("JOIN " + code.replace("@127", "@")[:-6]).startswith("ERR"), "JOIN: no port -- refused")
    ck(cj.req("JOIN " + code.split("@")[0]).startswith("ERR"), "JOIN: no address -- refused, said why")
    ck(cfg("j") == own, "and fed.cfg untouched")
    r = cj.req("JOIN " + wrapped)
    ck(r and r.startswith("OK joined t"), "JOIN: a wrapped code, joined (%s)" % r)
    t = cfg("j")
    ck(t.startswith(own), "every byte of j's own kept, the new lines after")
    ck("network: t slh-dsa-sha2-128s:%s" % pk in t and "peer: %s 127.0.0.1:%d   # networks: t" % (net.lines["p"], net.ports["p"]) in t
       and "subscribe: t/*   # networks: t" in t, "network:, peer: and subscribe: added, marked")
    ck(open(os.path.join(net.dirs["j"], "fed.cfg.bak")).read() == own, "the old fed.cfg kept as fed.cfg.bak")
    ck(net.wait_log("j", "t: a list of 2 nodes", 30), "taken at once: the list arrives, no restart")
    s = wait_status(cj, lambda s: "state=ok" in s["peers"].get(net.ids["p"], ""))
    pl = s["peers"].get(net.ids["p"], "")
    ck("member=yes" in s["networks"].get("t", "") and "publisher=no" in s["networks"]["t"], "j: on t's list, not its publisher")
    ck("state=ok" in pl and "networks=t" in pl and " ok=" in pl and "127.0.0.1:%d" % net.ports["p"] in pl,
       "STATUS: the peer -- reached, in t (%s)" % pl)
    r = cj.req("JOIN " + code)
    ck(r and r.startswith("OK already t") and cfg("j") == t, "JOIN again: nothing changed (%s)" % r)
    other = code.replace(pk, ("0" if pk[0] != "0" else "1") + pk[1:])
    r = cj.req("JOIN " + other)
    ck(r and r.startswith("ERR") and "another publisher key" in r and cfg("j") == t, "the same name, another key: refused (%s)" % r)
    own_code = "zfed2join:t:slh-dsa-sha2-128s:%s:%s@127.0.0.1:1" % (pk, net.lines["j"][6:])
    ck(cj.req("JOIN " + own_code).startswith("ERR"), "a code naming this node itself: refused")

    # t's forums: the publisher key's, like its list
    fj = '{"network": "t", "forums": [{"topic": "t/forum/general", "name": "General", "desc": "Anything"}]}'
    r = cp.pub("t/forums", fj, kind="state", key="list", typ="bbs.forums", fmt="json")
    ck(r and r.startswith("OK "), "the publisher publishes t/forums, signed by its key (%s)" % r)
    r = cj.pub("t/forums", fj, kind="state", key="list", typ="bbs.forums", fmt="json")
    ck(r and r.startswith("ERR"), "a member may not (%s)" % r)
    cj.sub("bbs", "t/forums")
    got = cj.find(b"bbs.forums", 30)
    ck(got is not None and b"t/forum/general" in got[1] and "slh-dsa-sha2-128s" in " ".join(got[2]), "and j gets it, checked")
    cj.close(); cj = net.client("j")

    # q: a code whose address answers nothing -- STATUS says why
    dead = free_port()
    net.cfg("q", "", network=False)
    net.start("q")
    cq = net.client("q")
    r = cq.req("JOIN " + code.replace(":%d" % net.ports["p"], ":%d" % dead))
    ck(r and r.startswith("OK joined t"), "q joins, through an address nobody answers")
    s = wait_status(cq, lambda s: "state=failed" in s["peers"].get(net.ids["p"], ""))
    pl = s["peers"].get(net.ids["p"], "")
    ck("state=failed" in pl and "cannot connect" in pl and "member=no" in s["networks"].get("t", "") and "list=-" in s["networks"]["t"],
       "STATUS: failed, and why in words -- not on the list, none yet (%s)" % pl)
    r = cq.req("JOIN " + code)
    ck(r and r.startswith("OK updated t") and "127.0.0.1:%d   # networks: t" % net.ports["p"] in cfg("q"), "the right address: the peer's line updated (%s)" % r)
    r = cq.req("LEAVE t now")
    ck(r and r.startswith("OK left t") and "t" not in "".join(l for l in cfg("q").splitlines() if not l.startswith("name")),
       "LEAVE now: q never on the list -- every t line out (%s)" % r)

    # q starts a network of its own
    qa = "127.0.0.1:%d" % net.ports["q"]
    r = cq.req("NETWORK NEW m addr=" + qa)
    ck(r and r.startswith("OK started m slh-dsa-sha2-128s:"), "NETWORK NEW m (%s)" % r)
    kf = os.path.join(net.dirs["q"], "publisher-m.key")
    ck(os.path.exists(kf) and stat.S_IMODE(os.stat(kf).st_mode) == 0o600, "publisher-m.key made, only its owner may read it")
    s = wait_status(cq, lambda s: "list=1" in s["networks"].get("m", ""))
    ck("member=yes" in s["networks"].get("m", "") and "publisher=yes" in s["networks"]["m"] and "list=1" in s["networks"]["m"],
       "STATUS: m -- this node on it, its publisher (%s)" % s["networks"].get("m"))
    code_m = cq.req("LIST m")
    ck(code_m and code_m.startswith("OK "), "LIST m")
    lm = cq.data(int(code_m.split()[1])).decode()
    ck(qa in lm and net.ids["q"] in lm, "the first list: q, with its address")
    ck(cq.req("NETWORK NEW m").startswith("ERR"), "NETWORK NEW m again: refused")
    ck(cq.req("NETWORK NEW Bad_Name").startswith("ERR"), "a bad name: refused")
    ck(cq.req("LEAVE m").startswith("ERR"), "the publisher cannot leave its own network")
    ck(cp.req("LEAVE t").startswith("ERR"), "nor can p leave t")

    # j leaves t: asked over the network, then its lines out
    cp.sub("bbs", "t/leave")
    r = cj.req("LEAVE t")
    ck(r and r.startswith("OK leaving t"), "LEAVE t: on its way (%s)" % r)
    got = cp.find(b"fed.leave", 75)  # q, refused, held 127.0.0.1 back a while
    ck(got is not None and net.ids["j"].encode() in got[1] and "ml-dsa-65" in " ".join(got[2]),
       "p gets j's fed.leave on t/leave, signed by j")
    ck(net.wait_log("j", "left t", 20), "then j's t lines are taken out")
    t = cfg("j")
    ck(t == own, "fed.cfg as j had it before joining (%r)" % t)
    s = status(cj)
    ck("t" not in s.get("networks", {}) and not s.get("peers"), "STATUS: no network, no peer")
finally:
    net.done(ck, "fed live join")
