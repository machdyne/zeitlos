#!/usr/bin/env python3
# Cancels and moderation, live: four fed daemons over TCP. docs/fed.md,
# "Moderation".
#
#   make -C sw/apps/fed live
#
# a publishes network t's list: a, b, c and x, with c the moderator of
# t/forum/*. An author's cancel is honoured everywhere, and a cancelled
# post is not given to anyone again; another node's cancel of someone
# else's post is not honoured; a moderator's is -- on the topics it
# moderates, and only when the cancel names the target's true topic. A
# cancel that arrives BEFORE its target: x publishes while offline, c
# cancels it by id, x comes back -- and its post is refused. Every
# cancel is signed, by fed itself.
import json, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fedlive import Net, Check

ck = Check()
net = Net(os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./fed-linux"), ["a", "b", "c", "x"])

def cancel(c, oid, topic):
    r = c.pub("t/cancel", json.dumps({"id": oid, "topic": topic}), typ="fed.cancel", fmt="json")
    return r and r.startswith("OK")
def pub(c, topic, text):
    r = c.pub(topic, text, sig="ed25519")
    return r.split()[1] if r and r.startswith("OK ") else None
def wait(pred, secs=15):
    until = time.time() + secs
    while time.time() < until:
        if pred(): return True
        time.sleep(0.3)
    return False
def everywhere(oid, answer, nodes, secs=15):
    return wait(lambda: all(c.req("CANCELLED " + oid) == "OK " + answer for c in nodes), secs)

try:
    net.cfg("a", "subscribe: t/*\n" + net.peer("b", host=False) + net.peer("c", host=False), listen=True)
    net.cfg("b", net.peer("a") + "subscribe: t/*\n", listen=True)
    net.cfg("c", net.peer("a") + "subscribe: t/*\n")
    net.cfg("x", "subscribe: t/*\n")
    for n in "abc": net.start(n)
    lst = os.path.join(net.base, "list.json")
    open(lst, "w").write(json.dumps({"network": "t",
        "nodes": [{"id": net.ids[n], "keys": net.lines[n].split(":")[2], "name": n} for n in "abcx"],
        "moderators": [{"id": net.ids["c"], "topics": ["t/forum/*"]}]}))
    r = net.run("a", "list", "publish", "t", lst)
    ck(r.returncode == 0, "a publishes the list, c its moderator: " + (r.stdout + r.stderr).strip())
    ca, cb, cc = net.client("a"), net.client("b"), net.client("c")
    ck(net.wait_log("c", "t: a list of 4 nodes", 40), "c has the list")

    # -- 1. an author's cancel --
    p1 = pub(cb, "t/forum/general", "b's post, to be withdrawn")
    time.sleep(4)
    ck(p1 and cancel(cb, p1, "t/forum/general"), "b cancels its own post")
    ck(everywhere(p1, "yes", (ca, cb, cc)), "honoured on a, b and c")
    fresh = net.client("a"); fresh.sub("fresh1", "t/forum/*")
    ck(fresh.find(b"to be withdrawn", 4) is None, "a new subscriber on a is not given it")

    # -- 2. another node's cancel: not honoured --
    p2 = pub(ca, "t/forum/general", "a's post")
    time.sleep(4)
    cancel(cb, p2, "t/forum/general")
    time.sleep(5)
    ck(all(c.req("CANCELLED " + p2) == "OK no" for c in (ca, cb, cc)), "b cancelling a's post: honoured nowhere")

    # -- 3. the moderator's: honoured --
    cancel(cc, p2, "t/forum/general")
    ck(everywhere(p2, "yes", (ca, cb, cc)), "c, the forum's moderator, cancelling it: honoured everywhere")

    # -- 4. a moderator outside its topics, or naming a false topic --
    p3 = pub(ca, "t/news", "not a forum")
    time.sleep(4)
    cancel(cc, p3, "t/forum/general")			# a lie about its topic
    cancel(cc, p3, "t/news")					# the truth -- but c does not moderate t/news
    time.sleep(5)
    ck(all(c.req("CANCELLED " + p3) == "OK no" for c in (ca, cb, cc)),
       "c cancelling on t/news -- lying about the topic, or not: honoured nowhere")

    # -- 5. a cancel that arrives before its target --
    net.start("x")
    cx = net.client("x")
    p4 = pub(cx, "t/forum/general", "x's post, written offline")
    cx.close(); net.stop("x")
    ck(p4 is not None, "x publishes while offline")
    cancel(cc, p4, "t/forum/general")
    time.sleep(4)
    open(os.path.join(net.dirs["x"], "fed.cfg"), "a").write(net.peer("b"))
    net.start("x")
    ck(net.wait_log("b", "cancelled before it came", 40), "x comes back: b refuses the post, cancelled before it came")
    fresh = net.client("b"); fresh.sub("fresh2", "t/forum/*")
    ck(fresh.find(b"written offline", 4) is None, "and gives it to no one")
finally:
    net.done(ck, "fed live cancel")
