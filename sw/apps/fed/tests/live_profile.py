#!/usr/bin/env python3
# Network profiles and link limits, live: a MIXED network -- internet
# nodes, and nodes behind links too small for everything. docs/fed.md,
# "Profiles".
#
#   make -C sw/apps/fed live
#
# Network t: {"max_object": 8192, "require_sig": ["ml-dsa-65", "ed25519"]}.
# a and b talk freely; c and d are each behind a link to b limited to
# 1,500 bytes -- set on b's side for c (b withholds), on d's side for d
# (d refuses). Larger than the network: refused. Larger than a link: stays
# on the internet side. Small and signed: everywhere. Unsigned: refused
# where it is published. Keys and lists cross the small links whatever
# their size: they are what membership rests on.
import json, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fedlive import Net, Check

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["a", "b", "c", "d"])
try:
    net.cfg("a", "subscribe: t/*\n", listen=True)
    net.cfg("b", net.peer("a") + net.peer("c", host=False, extra=" max=1500") + net.peer("d", host=False) + "subscribe: t/*\n", listen=True)
    net.cfg("c", net.peer("b") + "subscribe: t/*\n")
    net.cfg("d", net.peer("b", extra=" max=1500") + "subscribe: t/*\n")
    for n in "abcd": net.start(n)
    lst = os.path.join(net.base, "list.json")
    open(lst, "w").write(json.dumps({"network": "t",
        "nodes": [{"id": net.ids[n], "keys": net.lines[n].split(":")[2], "name": n} for n in "abcd"],
        "profile": {"max_object": 8192, "require_sig": ["ml-dsa-65", "ed25519"]}}))
    r = net.run("a", "list", "publish", "t", lst)
    ck(r.returncode == 0, "a publishes the list with its profile: " + (r.stdout + r.stderr).strip())
    ck(all(net.wait_log(n, "t: a list of 4 nodes", 60) for n in "bcd"),
       "the list (~8 KB with its SLH-DSA signature) crosses both small links")
    ca = net.client("a")
    ck((ca.pub("t/forum", "unsigned") or "").startswith("ERR"), "unsigned, on a network that requires a signature: ERR")
    ck((ca.pub("t/forum", "x" * 9000, sig="ed25519") or "").startswith("ERR"), "larger than the network takes: ERR")
    ck((ca.pub("t/forum", "big " + "y" * 3000, sig="ed25519") or "").startswith("OK"), "3 KB, signed: taken")
    ck((ca.pub("t/forum", "small and signed", sig="ed25519") or "").startswith("OK"), "a small one, signed with Ed25519")
    ck((ca.pub("t/forum", "small, ML-DSA", sig="ml-dsa-65") or "").startswith("OK"),
       "a small one signed with ML-DSA-65 (3.3 KB of signature: over the small links' limit)")
    sb, sc, sd = net.client("b"), net.client("c"), net.client("d")
    for c in (sb, sc, sd): c.sub("s", "t/forum")
    ck(sb.find(b"big ", 30) is not None, "the 3 KB one reaches b, on the internet side")
    ck(sc.find(b"small and signed", 30) is not None, "the small Ed25519 one reaches c, behind b's limit")
    ck(sd.find(b"small and signed", 30) is not None, "and d, behind its own")
    time.sleep(3)
    ck(sc.find(b"big ", 3) is None and sd.find(b"big ", 3) is None, "the 3 KB one reaches neither")
    ck(sc.find(b"small, ML-DSA", 2) is None, "nor does the ML-DSA one, its signature too large for the links")
    logs = net.log("b") + net.log("d")
    ck("withheld" in logs, "b says it withheld some (larger than the link takes)")
    ck((ca.pub("t/forum", "radio", sig="ed25519", radio=True) or "").startswith("ERR"), "a radio post, the network taking none: ERR")
finally:
    net.done(ck, "fed live profile")
