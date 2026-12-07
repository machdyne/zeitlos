#!/usr/bin/env python3
# fed's commands, live: `fed key`, `fed nodes`, `fed add`, `fed set`, `fed
# remove`, `fed publisher keygen`, `fed trust`, `fed list save|load`.
# docs/fed.md, "Commands".
#
#   make -C sw/apps/fed live
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fedlive import Net, Check

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["a", "b", "r"])
try:
    k = net.run("b", "key")
    ck(k.returncode == 0 and k.stdout.splitlines()[1] == net.lines["b"] and "Fingerprint:" in k.stdout,
       "fed key: the key line, the same every time, and a fingerprint")
    ck("node.key" in k.stdout and "never share it" in k.stdout, "and where the private key is")
    ck(net.run("a", "publisher", "keygen").returncode != 0, "a second publisher keygen: refused, the key kept")
    net.cfg("a", "subscribe: t/*\n", listen=True)
    net.cfg("b", net.peer("a") + "subscribe: t/*\n")
    net.start("a"); net.start("b")
    ck(net.add("a", "addr=127.0.0.1:%d" % net.ports["a"]).returncode == 0, "fed add: the publisher itself")
    ck(net.add("b", "sysop=bob").returncode == 0, "fed add b")
    ck(net.add("b").returncode != 0, "b again: refused")
    ck(net.run("a", "add", "x", "zfed2:00:11").returncode != 0, "not a key line: refused")
    ck(net.run("a", "set", "b", "addr=bad").returncode != 0, "a bad address: refused before it goes out")
    ck(net.run("a", "set", "b", "name=bea").returncode == 0, "fed set: renamed")
    n = net.run("a", "nodes").stdout
    ck("bea" in n and "bob" in n and "(this node)" in n, "fed nodes: the list as it is")
    ck(net.wait_log("b", "a list of 2 nodes", 60), "b has it")
    # a list saved, and loaded by hand on a node with no peers (a radio-only one)
    save = os.path.join(net.base, "t.rec")
    ck(net.run("b", "list", "save", "t", save).returncode == 0 and os.path.getsize(save) > 7856, "fed list save: the signed record")
    net.cfg("r", "subscribe: t/*\n")
    net.start("r")
    r = net.run("r", "list", "load", save)
    ck(r.returncode == 0 and net.wait_log("r", "t: a list of 2 nodes", 10), "fed list load: taken, as from a peer")
    bad = bytearray(open(save, "rb").read()); bad[-5] ^= 1
    open(save + ".bad", "wb").write(bytes(bad))
    ck(net.run("r", "list", "load", save + ".bad").returncode != 0, "a record whose signature fails: refused")
    # the publisher key replaced: the old one moved away, a new one made, trusted
    os.rename(os.path.join(net.dirs["a"], "publisher.key"), os.path.join(net.dirs["a"], "publisher.old"))
    out = net.run("a", "publisher", "keygen").stdout
    newkey = [l for l in out.splitlines() if l.startswith("slh-dsa-sha2-128s:")][0]
    r = net.run("a", "trust", "t", newkey)
    ck(r.returncode == 0 and "published again" in r.stdout, "fed trust on the publisher: the list carried over to the new key")
    ck("network: t %s" % newkey in open(os.path.join(net.dirs["a"], "fed.cfg")).read(), "and fed.cfg says so")
    ck(net.run("a", "set", "bea", "sysop=beatrice").returncode == 0, "the publisher edits the list under the new key")
    time.sleep(3)
    ck("beatrice" not in net.run("b", "nodes").stdout, "b, trusting the old key, does not take it")
    r = net.run("b", "trust", "t", newkey)
    ck(r.returncode == 0, "the sysop of b runs fed trust, from the announcement")
    until = time.time() + 30
    while time.time() < until and "beatrice" not in net.run("b", "nodes").stdout: time.sleep(1)
    ck("beatrice" in net.run("b", "nodes").stdout, "b takes the newest list under the new key")
    ck(net.run("a", "remove", "bea").returncode == 0 and "1 node" in net.run("a", "nodes").stdout, "fed remove")
finally:
    net.done(ck, "fed live admin")
