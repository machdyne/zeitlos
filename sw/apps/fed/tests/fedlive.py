#!/usr/bin/env python3
# Shared by the live tests (live_*.py): fed daemons on this machine, set
# up the way a sysop would -- `fed key`, `fed publisher keygen`, `fed
# trust`, `fed add` -- and a client for the local interface.
import os, socket, subprocess, sys, tempfile, time, shutil

class Check:
    def __init__(self): self.checks = self.fails = 0
    def __call__(self, ok, what):
        self.checks += 1
        if not ok:
            self.fails += 1
            print("FAIL:", what)

def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

class Client:
    def __init__(self, d):
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(os.path.join(d, "fed.sock"))
        self.buf = b""; self.s.settimeout(0.2)
    def send(self, b): self.s.sendall(b)
    def fill(self, until):
        while time.time() < until:
            try:
                d = self.s.recv(65536)
                if not d: return
                self.buf += d; return
            except socket.timeout: pass
    def line(self, timeout=5):
        until = time.time() + timeout
        while b"\n" not in self.buf and time.time() < until: self.fill(until)
        if b"\n" not in self.buf: return None
        l, self.buf = self.buf.split(b"\n", 1); return l.decode()
    def data(self, n, timeout=5):
        until = time.time() + timeout
        while len(self.buf) < n and time.time() < until: self.fill(until)
        b, self.buf = self.buf[:n], self.buf[n:]; return b
    def req(self, line, payload=b""):
        self.send(line.encode() + b"\n" + payload); return self.line()
    def pub(self, topic, text, kind="log", key="-", sig=None, radio=False, typ="bbs.post", fmt="text"):
        p = text.encode() if isinstance(text, str) else text
        extra = (" sig=" + sig if sig else "") + (" radio" if radio else "")
        return self.req("PUB %s %s %s %s %s %d%s" % (topic, typ, fmt, kind, key, len(p), extra), p)
    def sub(self, name, pattern): return self.req("SUB %s %s" % (name, pattern))
    def obj(self, timeout=10):
        """(position, object bytes, labels) of the next delivered object, ACKed; None on timeout."""
        l = self.line(timeout)
        if not l or not l.startswith("OBJ "): return None
        parts = l.split(" ")
        pos, n, labels = parts[1], int(parts[2]), parts[3:]
        b = self.data(n, timeout)
        self.send(b"ACK %s\n" % pos.encode())
        return int(pos), b, labels
    def find(self, needle, timeout=10):
        """The next delivered object holding needle (others ACKed and passed over); None."""
        until = time.time() + timeout
        while time.time() < until:
            g = self.obj(timeout=max(0.2, until - time.time()))
            if g and needle in g[1]: return g
        return None
    def close(self): self.s.close()

class Net:
    """Nodes by name, in a temporary directory; `pub` holds the publisher key."""
    def __init__(self, fed, names, network="t", pub="a"):
        self.fed, self.network = fed, network
        self.base = tempfile.mkdtemp(prefix="fed-live-")
        self.dirs, self.lines, self.ids, self.procs, self.ports = {}, {}, {}, {}, {}
        for n in names:
            d = os.path.join(self.base, n); os.makedirs(d); self.dirs[n] = d
            out = self.run(n, "key").stdout.splitlines()
            self.lines[n] = out[1]; self.ids[n] = out[1].split(":")[1]
            self.ports[n] = free_port()
        self.pub = pub
        out = self.run(pub, "publisher", "keygen").stdout
        self.pubkey = [l for l in out.splitlines() if l.startswith("slh-dsa-sha2-128s:")][0]
    def run(self, n, *args):
        return subprocess.run([self.fed, "--dir", self.dirs[n]] + list(args), capture_output=True, text=True)
    def cfg(self, n, text, listen=False, network=True):
        t = "name: %s\npoll_seconds: 1\n" % n
        if listen: t += "listen: %d\n" % self.ports[n]
        if network: t += "network: %s %s\n" % (self.network, self.pubkey)
        open(os.path.join(self.dirs[n], "fed.cfg"), "w").write(t + text)
    def peer(self, n, host=True, extra=""):
        """A peer: line for node n."""
        return "peer: %s%s%s\n" % (self.lines[n], " 127.0.0.1:%d" % self.ports[n] if host else "", extra)
    def start(self, n):
        log = open(os.path.join(self.dirs[n], "log.txt"), "a")
        sock = os.path.join(self.dirs[n], "fed.sock")
        if os.path.exists(sock): os.unlink(sock)
        self.procs[n] = subprocess.Popen([self.fed, "--dir", self.dirs[n], "--bind", "127.0.0.1"], stderr=log)
        for _ in range(200):
            if os.path.exists(sock): return
            time.sleep(0.05)
        raise SystemExit("fed did not start in " + self.dirs[n])
    def stop(self, n):
        self.procs[n].terminate(); self.procs[n].wait(timeout=10); del self.procs[n]
    def log(self, n): return open(os.path.join(self.dirs[n], "log.txt")).read()
    def add(self, n, *extra):
        return self.run(self.pub, "add", n, self.lines[n], *extra)
    def client(self, n): return Client(self.dirs[n])
    def wait_log(self, n, text, timeout=15):
        until = time.time() + timeout
        while time.time() < until:
            if text in self.log(n): return True
            time.sleep(0.2)
        return False
    def done(self, ck, title):
        for n in list(self.procs):
            try: self.stop(n)
            except Exception: self.procs[n].kill()
        print("%s: %d checks, %d failed" % (title, ck.checks, ck.fails))
        if ck.fails: print("logs in", self.base)
        else: shutil.rmtree(self.base)
        sys.exit(1 if ck.fails else 0)
