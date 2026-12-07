#!/usr/bin/env python3
# Two fed daemons on this machine, over TCP, with local clients, set up as
# a sysop would. docs/fed.md.
#
#   make -C sw/apps/fed live
#
# a listens and holds the publisher key; b is outbound only and polls a
# every second. Posts published at either end reach a subscriber at the
# other, each read by the independent implementation (fed_ref.py), with
# the signatures it was given; subscriptions resume where they left off,
# across a client going away and a daemon restarting; c joins by its key
# line and is taken off again; a stranger gets not one byte back.
import os, socket, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fed_ref as R
from fedlive import Net, Check

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["a", "b", "c"])
try:
    net.cfg("a", "subscribe: t/*\n", listen=True)
    net.cfg("b", net.peer("a") + "subscribe: t/*\n")
    net.start("a"); net.start("b")
    r = net.add("a", "addr=127.0.0.1:%d" % net.ports["a"])
    ck(r.returncode == 0 and "published" in r.stdout, "the publisher's first list, with itself: " + r.stdout.strip())
    r = net.add("b", "sysop=bob")
    ck(r.returncode == 0 and "2 nodes" in r.stdout, "b added by its key line")
    ck(net.wait_log("b", "t: a list of 2 nodes", 60), "b has the list, signed by the publisher key")

    cb = net.client("b")
    replies = [cb.pub("t/forum", "post %d from b" % i, sig=["ml-dsa-65", None, "ed25519"][i]) for i in range(3)]
    ck(all(r and r.startswith("OK ") for r in replies), "b publishes three: %s" % replies)
    ca = net.client("a")
    ck((ca.sub("bbs", "t/*") or "").startswith("OK"), "a's client subscribes")
    got = [ca.find(b"from b", 20) for _ in range(3)]
    ck(all(got), "the three reach a's subscriber")
    ck(all(g and R.parse(g[1]) and R.parse(g[1])[2].hex() == net.ids["b"] for g in got),
       "each is b's object, as the independent implementation reads it")
    ck([g[2][0] for g in got if g] == ["ml-dsa-65", "unsigned", "ed25519"], "labelled with what each carries: %s" % [g[2] for g in got if g])
    ck([g[1].split(b"\n\n", 1)[1] for g in got if g] == [b"post %d from b" % i for i in range(3)], "in order, the right payloads")

    r = ca.pub("t/forum", "hello from a", sig="slh-dsa-sha2-128s")
    sb = net.client("b"); sb.sub("b-reader", "t/*")
    g = sb.find(b"hello from a", 20)
    ck(g is not None and g[2][0] == "slh-dsa-sha2-128s", "a's post reaches b's subscriber, signed with SLH-DSA")

    # a client that goes away resumes after what it ACKNOWLEDGED
    ca.close()
    for i in range(2): cb.pub("t/forum", "later %d" % i)
    ca = net.client("a"); ca.sub("bbs", "t/*")
    got = [ca.obj() for _ in range(3)]
    ck(all(got) and b"hello from a" in got[0][1] and b"later 0" in got[1][1] and b"later 1" in got[2][1],
       "a returning subscriber: the unacknowledged one again, then only what came since")
    # both daemons restart
    ca.close(); cb.close(); sb.close(); net.stop("a"); net.start("a"); net.stop("b"); net.start("b")
    cb = net.client("b")
    cb.pub("t/forum", "after restart")
    ca = net.client("a"); ca.sub("bbs", "t/*")
    g = ca.obj(timeout=40)
    ck(g is not None and b"after restart" in g[1], "after a restart: the new post, and nothing old again")

    # the local interface refuses what it cannot publish
    ck((cb.pub("T/Bad", "x") or "").startswith("ERR"), "a bad topic: ERR")
    ck((cb.pub("t/" + "x" * 100, "x") or "").startswith("ERR"), "a topic too long: ERR, not cut short")
    ck((cb.pub("t/forum", "x", sig="rsa") or "").startswith("ERR"), "an algorithm this node has no key for: ERR")
    ck((cb.pub("t/state", "v1", kind="state", key="k") or "").startswith("OK"), "a state object")
    ck((cb.pub("t/nodes", '{"network":"t","nodes":[]}', kind="state", key="list", typ="fed.nodes", fmt="json") or "").startswith("ERR"),
       "a list from a node without the publisher key: ERR")

    # c joins: its key line, added by the publisher
    net.cfg("c", net.peer("a") + "subscribe: t/*\n")
    r = net.add("c", "sysop=carol")
    ck(r.returncode == 0 and "3 nodes" in r.stdout, "c added by its key line")
    net.start("c")
    cc = net.client("c")
    ck((cc.pub("t/forum", "hello from c", sig="ml-dsa-65") or "").startswith("OK"), "c posts")
    g = ca.find(b"hello from c", 30)
    ck(g is not None and g[2][0] == "ml-dsa-65", "c's post reaches a's subscriber, its signature checked against c's keys")
    ck(net.wait_log("c", "t: a list of 3 nodes", 10), "and c has the list")
    # taken off
    r = net.run("a", "remove", "c")
    ck(r.returncode == 0 and "2 nodes" in r.stdout, "c removed")
    time.sleep(3)
    cc.pub("t/forum", "after removal")
    ck(ca.find(b"after removal", 6) is None, "taken off the list: c's next post never arrives")
    ck(net.wait_log("a", "not a node we talk to", 10), "a refused c's next session")
    cc.close(); net.stop("c")

    # a stranger: not one byte back
    s = socket.create_connection(("127.0.0.1", net.ports["a"]), timeout=5)
    s.sendall(b"ZFED2" + os.urandom(64))
    try: d = s.recv(100)
    except (socket.timeout, ConnectionResetError): d = b""
    ck(d == b"", "a stranger gets not one byte back (%d)" % len(d))
    s.close()
    logs = net.log("a") + net.log("b")
    ck("done" in logs and "not a node we talk to" in logs, "the logs say what happened")
finally:
    net.done(ck, "fed live")
