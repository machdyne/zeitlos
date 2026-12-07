#!/usr/bin/env python3
# An independent implementation of zfed 2's formats (docs/fed.md), written
# from the spec, not from the C: objects, signature blocks, node keys,
# bundles and key lines. Used by gen_fed_vectors.py and check_fobj.py.
#
# Its cryptography is other people's: `cryptography` (Ed25519),
# dilithium-py (ML-DSA-65), kyber-py (ML-KEM-1024), and release/lib/
# slhdsa.py (SLH-DSA-SHA2-128s, itself checked against NIST's vectors).
import hashlib, hmac, os, re, sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives import serialization
from cryptography.exceptions import InvalidSignature
from dilithium_py.ml_dsa import ML_DSA_65
from kyber_py.ml_kem import ML_KEM_1024
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../../release/lib"))
import slhdsa

MAX = 2**53
NAME = re.compile(rb"^[a-z0-9._-]+(/[a-z0-9._-]+)*$")
TYPE = re.compile(rb"^[a-z0-9._-]+$")
DEC = re.compile(rb"^(0|[1-9][0-9]*)$")
HEX64 = re.compile(rb"^[0-9a-f]{64}$")
ALG = re.compile(rb"^[a-z0-9-]{1,31}$")
CTX = b"zfed"
SIZES = {"ed25519": (32, 64), "ml-dsa-65": (1952, 3309), "slh-dsa-sha2-128s": (32, 7856),
         "ml-kem-1024": (1568, 1568)}
KEMS = {"ml-kem-1024"}

def dec(v):
    if not DEC.match(v): return None
    x = int(v)
    return x if x <= MAX else None

# -- objects --

def parse(b, now=0):
    """(id, size, origin) if b begins with an object that keeps every rule;
    None if not."""
    if not b.startswith(b"ZFED2\n"): return None
    pos, vals = 6, {}
    for name in ("topic", "type", "format", "kind", "origin", "time", "seq", "radio", "key", "len"):
        if name == "key" and vals.get("kind") != b"state": continue
        if name == "radio" and not b.startswith(b"radio:", pos): continue
        nl = b.find(b"\n", pos)
        if nl < 0 or nl >= 1024: return None
        line, prefix = b[pos:nl], name.encode() + b": "
        if not line.startswith(prefix): return None
        v = line[len(prefix):]
        if not v or any(c < 0x21 or c > 0x7e for c in v): return None
        vals[name] = v
        pos = nl + 1
    if pos >= len(b) or b[pos] != 0x0a: return None
    pos += 1
    if pos > 1024: return None
    if not NAME.match(vals["topic"]) or len(vals["topic"]) > 96: return None
    if not TYPE.match(vals["type"]) or len(vals["type"]) > 64: return None
    if vals["format"] not in (b"json", b"text", b"bytes"): return None
    if vals["kind"] not in (b"log", b"state"): return None
    if not HEX64.match(vals["origin"]): return None
    if "radio" in vals and vals["radio"] != b"yes": return None
    t, s, n = dec(vals["time"]), dec(vals["seq"]), dec(vals["len"])
    if t is None or s is None or n is None or s == 0 or n > 16384: return None
    if now and t > now + 86400: return None
    if "key" in vals and (not NAME.match(vals["key"]) or len(vals["key"]) > 64): return None
    if pos + n > len(b): return None
    payload = b[pos:pos + n]
    if vals["format"] in (b"json", b"text"):
        if b"\x00" in payload: return None
        try: payload.decode("utf-8")
        except UnicodeError: return None
    return hashlib.sha256(b[:pos + n]).digest(), pos + n, bytes.fromhex(vals["origin"].decode())

def make(origin, topic, typ, fmt, kind, time, seq, payload, key=None, radio=False):
    h = b"ZFED2\ntopic: %s\ntype: %s\nformat: %s\nkind: %s\norigin: %s\ntime: %d\nseq: %d\n" % (
        topic, typ, fmt, kind, origin.hex().encode(), time, seq)
    if radio: h += b"radio: yes\n"
    if kind == b"state": h += b"key: %s\n" % key
    h += b"len: %d\n\n" % len(payload)
    return h + payload

# -- signature blocks --

def block(sigs):
    """sigs: [(name, sig)] -> bytes"""
    if not sigs: return b""
    out = bytes([len(sigs)])
    for name, sig in sigs:
        out += bytes([len(name)]) + name.encode() + len(sig).to_bytes(2, "big") + sig
    return out

def parse_block(b):
    """[(name, sig)], or None if malformed."""
    if not b: return []
    if len(b) > 12288 or b[0] > 8: return None
    p, out = 1, []
    for _ in range(b[0]):
        if p + 1 > len(b): return None
        nl = b[p]; p += 1
        if p + nl + 2 > len(b) or not ALG.match(b[p:p + nl]): return None
        name = b[p:p + nl].decode(); p += nl
        sl = int.from_bytes(b[p:p + 2], "big"); p += 2
        if sl == 0 or p + sl > len(b): return None
        if name in SIZES and (name in KEMS or SIZES[name][1] != sl): return None
        out.append((name, b[p:p + sl])); p += sl
    return out if p == len(b) else None

def message(name, origin, oid):
    return b"zfed sig 2\x00" + name.encode() + b"\x00" + origin + oid

def sign(name, secret, origin, oid):
    m = message(name, origin, oid)
    if name == "ed25519": return Ed25519PrivateKey.from_private_bytes(secret).sign(m)
    if name == "ml-dsa-65": return ML_DSA_65.sign(secret, m, CTX, deterministic=True)
    if name == "slh-dsa-sha2-128s": return slhdsa.sign(secret, m, CTX)
    raise ValueError(name)

def check(name, pk, origin, oid, sig):
    m = message(name, origin, oid)
    if name == "ed25519":
        try: Ed25519PublicKey.from_public_bytes(pk).verify(sig, m); return True
        except (InvalidSignature, ValueError): return False
    if name == "ml-dsa-65": return ML_DSA_65.verify(pk, m, sig, CTX)
    if name == "slh-dsa-sha2-128s": return slhdsa.verify(pk, m, sig, CTX)
    return False

# -- node keys --

def _h(key, msg): return hmac.new(key, msg, hashlib.sha256).digest()

class Node:
    """A node's keys, from its seed, with or without SLH-DSA."""
    def __init__(self, seed, slh=True):
        prk = _h(b"zfed keys 2", seed)
        d = lambda label: _h(prk, label.encode() + b"\x01")
        self.id = d("node id")
        self.kem_ek, self.kem_dk = ML_KEM_1024.key_derive(d("ml-kem-1024 d") + d("ml-kem-1024 z"))
        self.dsa_pk, self.dsa_sk = ML_DSA_65.key_derive(d("ml-dsa-65"))
        self.ed_seed = d("ed25519")
        self.ed_pk = Ed25519PrivateKey.from_private_bytes(self.ed_seed).public_key().public_bytes(
            serialization.Encoding.Raw, serialization.PublicFormat.Raw)
        self.slh = None
        if slh:
            self.slh_pk, self.slh_sk = slhdsa.keygen(d("slh-dsa-sha2-128s sk") + d("slh-dsa-sha2-128s pk")[:16])
            self.slh = True
        keys = [("ed25519", self.ed_pk), ("ml-dsa-65", self.dsa_pk), ("ml-kem-1024", self.kem_ek)]
        if slh: keys.append(("slh-dsa-sha2-128s", self.slh_pk))
        self.bundle = bundle(self.id, keys)
        self.pin = hashlib.sha256(self.bundle).digest()
        self.line = "zfed2:%s:%s" % (self.id.hex(), self.pin.hex())

    def secret(self, name):
        return {"ed25519": self.ed_seed, "ml-dsa-65": self.dsa_sk,
                "slh-dsa-sha2-128s": self.slh_sk if self.slh else None}[name]

    def sign(self, name, oid):
        return sign(name, self.secret(name), self.id, oid)

def bundle(nid, keys):
    keys = sorted(keys)
    out = b"ZFK2" + nid + bytes([len(keys)])
    for name, k in keys:
        out += bytes([len(name)]) + name.encode() + len(k).to_bytes(2, "big") + k
    return out

def parse_bundle(b):
    """(id, {name: key}), or None."""
    if len(b) < 37 or len(b) > 4096 or b[:4] != b"ZFK2" or not 1 <= b[36] <= 8: return None
    p, keys, last, kem = 37, {}, None, False
    for _ in range(b[36]):
        if p + 1 > len(b): return None
        nl = b[p]; p += 1
        if p + nl + 2 > len(b) or not ALG.match(b[p:p + nl]): return None
        name = b[p:p + nl].decode(); p += nl
        if last is not None and name <= last: return None
        last = name
        kl = int.from_bytes(b[p:p + 2], "big"); p += 2
        if kl == 0 or p + kl > len(b): return None
        if name in SIZES and SIZES[name][0] != kl: return None
        kem = kem or name in KEMS
        keys[name] = b[p:p + kl]; p += kl
    if p != len(b) or not kem: return None
    return b[4:36], keys
