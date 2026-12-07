#!/usr/bin/env python3
# Mail between nodes, live: three fed daemons over TCP. docs/fed.md,
# "Mail".
#
#   make -C sw/apps/fed live
#
# a publishes network t's list, naming a, b and c; b and c are a's peers.
# Every node's keys (its bundle) spread by themselves; a letter from a to
# b, by name, is sealed with ML-KEM-1024, carried, and opened on b to
# exactly what was sent -- and on c, which carries it too, it does not
# open, nor on a, which sealed it. A bundle no list pins is refused.
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fedlive import Net, Check

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["a", "b", "c"])
try:
    net.cfg("a", "subscribe: t/*\n", listen=True)
    net.cfg("b", net.peer("a") + "subscribe: t/*\n")
    net.cfg("c", net.peer("a") + "subscribe: t/*\n")
    for n in "abc": net.start(n)
    for n in "abc": net.add(n)
    ck(all(net.wait_log(n, "t: a list of 3 nodes", 60) for n in "bc"), "b and c have the list")
    ca, cb, cc = net.client("a"), net.client("b"), net.client("c")
    letter = b"From: anna\nSubject: hello\n\nA letter for b, and no one else."
    r = None
    until = time.time() + 30
    while time.time() < until:			# b's keys reach a by themselves
        r = ca.req("MAIL b mail.letter %d sig=ml-dsa-65" % len(letter), letter)
        if r and r.startswith("OK"): break
        time.sleep(1)
    ck(r and r.startswith("OK"), "a writes to b by name, sealed to b's keys: %s" % r)
    ck((ca.req("MAIL nobody mail.letter 1", b"x") or "").startswith("ERR"), "to a node no list names: ERR")
    sb = net.client("b"); sb.sub("mail", "t/mail/*")
    g = sb.obj(30)
    ck(g is not None and g[2][0] == "ml-dsa-65", "the letter reaches b, signed by a")
    sealed = g[1][g[1].index(b"\n\n") + 2:] if g else b""
    ck(len(sealed) == len(letter) + 1625, "1,625 bytes on top of the letter (ML-KEM-1024): %d" % (len(sealed) - len(letter)))
    r = cb.req("OPEN %d" % len(sealed), sealed)
    ck(r == "OK %d" % len(letter) and cb.data(len(letter)) == letter, "b opens it: exactly what was sent")
    ck((cc.req("OPEN %d" % len(sealed), sealed) or "").startswith("ERR"), "c carries it, and cannot open it")
    ck((ca.req("OPEN %d" % len(sealed), sealed) or "").startswith("ERR"), "nor can a, which sealed it")
    t = bytearray(sealed); t[100] ^= 1
    ck((cb.req("OPEN %d" % len(t), bytes(t)) or "").startswith("ERR"), "a letter altered on the way: refused")
    # a bundle for b that no list pins, made by hand: c cannot publish one
    # under b's id, and one under its own topic with other keys is refused
    sid_b = net.ids["b"][:16]
    ck((cc.pub("fed/node/" + sid_b, b"ZFK2" + bytes(40), kind="state", key="keys", typ="fed.keys", fmt="bytes") or "").startswith("ERR"),
       "c publishing on b's keys topic: refused")
    ck((cc.pub("fed/node/" + net.ids["c"][:16], b"ZFK2" + bytes.fromhex(net.ids["c"]) + bytes([1, 11]) + b"ml-kem-1024" +
              (1568).to_bytes(2, "big") + bytes(1568), kind="state", key="keys", typ="fed.keys", fmt="bytes") or "").startswith("ERR"),
       "c publishing keys its list entry does not pin: refused")
finally:
    net.done(ck, "fed live mail")
