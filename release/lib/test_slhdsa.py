#!/usr/bin/env python3
#
# Zeitlos release tooling -- slhdsa.py, the release signature.
#
#   python3 release/lib/test_slhdsa.py
#
# Every case in sw/common/tests/slhdsa_vectors.txt (gen_pq_vectors.py):
# NIST's ACVP vectors for SLH-DSA-SHA2-128s -- key generation,
# deterministic and hedged signing, checks with invalid signatures among
# them -- and the SPHINCS+ team's own FIPS 205 code's. The same file
# holds the boards' sw/common/zslhdsa.c, a different implementation, to
# the same answers. About half a minute.

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import slhdsa

VECTORS = os.path.join(ROOT, "sw", "common", "tests", "slhdsa_vectors.txt")
fails = 0
count = {"kg": 0, "sig": 0, "ver": 0}


def hx(s):
    return b"" if s == "-" else bytes.fromhex(s)


def check(ok, what):
    global fails
    if not ok:
        fails += 1
        print("  FAIL: " + what)


for n, line in enumerate(open(VECTORS), 1):
    f = line.split()
    if len(f) < 2:
        continue
    src, kind = f[0], f[1]
    count[kind] += 1
    where = "line %d (%s %s)" % (n, src, kind)
    if kind == "kg":
        pk, sk = slhdsa.keygen(hx(f[2]))
        check(pk == hx(f[3]) and sk == hx(f[4]), where)
        check(slhdsa.public_key(sk) == pk, where + ": public_key()")
    elif kind == "sig":
        sig = slhdsa.sign(hx(f[2]), hx(f[4]), hx(f[3]), hx(f[5]) or None)
        check(sig == hx(f[6]), where)
    elif kind == "ver":
        check(slhdsa.verify(hx(f[2]), hx(f[4]), hx(f[5]), hx(f[3])) == (f[6] == "1"), where)

check(len(slhdsa.sign(bytes(64), b"x")) == slhdsa.SIG_BYTES, "signature size")
try:
    slhdsa.sign(bytes(64), b"x", bytes(256))
    check(False, "a 256-byte context was accepted")
except ValueError:
    pass
check(not slhdsa.verify(bytes(32), b"x", bytes(slhdsa.SIG_BYTES), bytes(256)), "a 256-byte context checked")

print("slhdsa.py: %d key pairs, %d signatures, %d checks; %d failed"
      % (count["kg"], count["sig"], count["ver"], fails))
sys.exit(1 if fails else 0)
