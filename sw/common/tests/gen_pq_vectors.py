#!/usr/bin/env python3
# Regenerates the vector files for the post-quantum signatures and
# ML-KEM-1024 (test_zslhdsa.c, test_zmldsa.c, test_zmlkem.c built for
# 1024). docs/slhdsa.md, docs/mldsa.md, docs/mlkem.md.
#
#   python3 gen_pq_vectors.py <ACVP json-files dir> <spx_gen>
#
# <ACVP json-files dir>: gen-val/json-files of github.com/usnistgov/
#   ACVP-Server -- NIST's official vectors (internalProjection.json of
#   SLH-DSA-*-FIPS205, ML-DSA-*-FIPS204, ML-KEM-*-FIPS203).
# <spx_gen>: gen_slhdsa_spx.c built against the SPHINCS+ team's FIPS 205
#   code (github.com/sphincs/sphincsplus, branch bas/fips205, ref/,
#   PARAMS=sphincs-sha2-128s) -- an implementation sw/ext/slhdsa shares
#   no code with.
# Also: dilithium-py and kyber-py (pip), independent pure-Python
# implementations of FIPS 204 and FIPS 203.
#
# Only the parameter sets Zeitlos uses, and only the "external"/"pure"
# interface it calls (plus the internal key generation). Lines:
#   slhdsa_vectors.txt:  <src> kg <seed48> <pk> <sk>
#                        <src> sig <sk> <ctx|-> <msg|-> <addrnd|-> <sig>
#                        <src> ver <pk> <ctx|-> <msg|-> <sig> <0|1>
#   mldsa_vectors.txt:   <src> kg <seed32> <pk> <sk>
#                        <src> sig <sk> <ctx|-> <msg|-> <rnd|-> <sig>
#                        <src> ver <pk> <ctx|-> <msg|-> <sig> <0|1>
#   mlkem1024_vectors.txt: as gen_mlkem_vectors.py's mlkem_vectors.txt
import json, os, random, subprocess, sys
from dilithium_py.ml_dsa import ML_DSA_65 as D
from kyber_py.ml_kem import ML_KEM_1024 as K

acvp, spx = sys.argv[1], sys.argv[2]
random.seed(20261207)
def rb(n): return bytes(random.randrange(256) for _ in range(n))
def h(x): return x.lower() if x else "-"
def hb(b): return b.hex() if b else "-"
def load(name): return json.load(open(os.path.join(acvp, name, "internalProjection.json")))
def groups(d, ps, **kw):
	for g in d["testGroups"]:
		if g["parameterSet"] == ps and all(g.get(k) == v for k, v in kw.items()): yield g

# -- SLH-DSA-SHA2-128s --
out = []
for g in groups(load("SLH-DSA-keyGen-FIPS205"), "SLH-DSA-SHA2-128s"):
	for t in g["tests"]: out.append("nist kg %s%s%s %s %s" % (h(t["skSeed"]), h(t["skPrf"]), h(t["pkSeed"]), h(t["pk"]), h(t["sk"])))
for g in groups(load("SLH-DSA-sigGen-FIPS205"), "SLH-DSA-SHA2-128s", signatureInterface="external", preHash="pure"):
	for t in g["tests"]:
		out.append("nist sig %s %s %s %s %s" % (h(t["sk"]), h(t.get("context")), h(t["message"]),
			"-" if g["deterministic"] else h(t["additionalRandomness"]), h(t["signature"])))
for g in groups(load("SLH-DSA-sigVer-FIPS205"), "SLH-DSA-SHA2-128s", signatureInterface="external", preHash="pure"):
	for t in g["tests"]:
		out.append("nist ver %s %s %s %s %d" % (h(t["pk"]), h(t.get("context")), h(t["message"]), h(t["signature"]), 1 if t["testPassed"] else 0))
p = subprocess.Popen([spx], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
def spx_ask(line): p.stdin.write(line + "\n"); p.stdin.flush(); return p.stdout.readline().split()
for i in range(6):
	seed = rb(48); pk, sk = spx_ask("kg " + seed.hex())
	out.append("spx kg %s %s %s" % (seed.hex(), pk, sk))
	ctx = rb(random.choice([0, 1, 17, 255])); msg = rb(random.choice([0, 1, 64, 300]))
	rnd = rb(16) if i % 2 else b""
	(sig,) = spx_ask("sign %s %s %s %s" % (sk, hb(ctx), hb(msg), hb(rnd)))
	out.append("spx sig %s %s %s %s %s" % (sk, hb(ctx), hb(msg), hb(rnd), sig))
	out.append("spx ver %s %s %s %s 1" % (pk, hb(ctx), hb(msg), sig))
	bad = bytearray(bytes.fromhex(sig)); bad[random.randrange(len(bad))] ^= 1 << random.randrange(8)
	out.append("spx ver %s %s %s %s 0" % (pk, hb(ctx), hb(msg), bad.hex()))
	out.append("spx ver %s %s %s %s 0" % (pk, hb(ctx), hb(msg + b"x"), sig))
p.stdin.close(); p.wait()
open("slhdsa_vectors.txt", "w").write("\n".join(out) + "\n")
print("slhdsa_vectors.txt:", len(out))

# -- ML-DSA-65 --
out = []
for g in groups(load("ML-DSA-keyGen-FIPS204"), "ML-DSA-65"):
	for t in g["tests"]: out.append("nist kg %s %s %s" % (h(t["seed"]), h(t["pk"]), h(t["sk"])))
for g in groups(load("ML-DSA-sigGen-FIPS204"), "ML-DSA-65", signatureInterface="external", preHash="pure", externalMu=False):
	for t in g["tests"]:
		out.append("nist sig %s %s %s %s %s" % (h(t["sk"]), h(t.get("context")), h(t["message"]),
			"-" if g["deterministic"] else h(t["rnd"]), h(t["signature"])))
for g in groups(load("ML-DSA-sigVer-FIPS204"), "ML-DSA-65", signatureInterface="external", preHash="pure", externalMu=False):
	for t in g["tests"]:
		out.append("nist ver %s %s %s %s %d" % (h(t["pk"]), h(t.get("context")), h(t["message"]), h(t["signature"]), 1 if t["testPassed"] else 0))
for i in range(20):
	seed = rb(32); pk, sk = D._keygen_internal(seed)
	out.append("dilpy kg %s %s %s" % (seed.hex(), pk.hex(), sk.hex()))
	ctx = rb(random.choice([0, 1, 17, 255])); msg = rb(random.choice([0, 1, 64, 300]))
	rnd = rb(32) if i % 2 else bytes(32)
	sig = D._sign_internal(sk, bytes([0, len(ctx)]) + ctx + msg, rnd)
	out.append("dilpy sig %s %s %s %s %s" % (sk.hex(), hb(ctx), hb(msg), rnd.hex() if i % 2 else "-", sig.hex()))
	out.append("dilpy ver %s %s %s %s 1" % (pk.hex(), hb(ctx), hb(msg), sig.hex()))
	bad = bytearray(sig); bad[random.randrange(len(bad))] ^= 1 << random.randrange(8)
	out.append("dilpy ver %s %s %s %s %d" % (pk.hex(), hb(ctx), hb(msg), bad.hex(), 1 if D.verify(pk, msg, bytes(bad), ctx) else 0))
open("mldsa_vectors.txt", "w").write("\n".join(out) + "\n")
print("mldsa_vectors.txt:", len(out))

# -- ML-KEM-1024, as gen_mlkem_vectors.py does 768 --
out = []
kg, ed = load("ML-KEM-keyGen-FIPS203"), load("ML-KEM-encapDecap-FIPS203")
for g in groups(kg, "ML-KEM-1024"):
	for t in g["tests"]: out.append("nist kg %s %s %s %s" % (t["d"], t["z"], t["ek"], t["dk"]))
for g in groups(ed, "ML-KEM-1024"):
	f = g["function"]
	for t in g["tests"]:
		if f == "encapsulation": out.append("nist enc %s %s %s %s" % (t["ek"], t["m"], t["c"], t["k"]))
		elif f == "decapsulation": out.append("nist dec %s %s %s" % (t["dk"], t["c"], t["k"]))
		elif f == "encapsulationKeyCheck": out.append("nist ekc %s %d" % (t["ek"], 1 if t["testPassed"] else 0))
		elif f == "decapsulationKeyCheck": out.append("nist dkc %s %d" % (t["dk"], 1 if t["testPassed"] else 0))
for i in range(20):
	d, z, m = rb(32), rb(32), rb(32)
	ek, dk = K._keygen_internal(d, z)
	out.append("kyberpy kg %s %s %s %s" % (d.hex(), z.hex(), ek.hex(), dk.hex()))
	k, c = K._encaps_internal(ek, m)
	out.append("kyberpy enc %s %s %s %s" % (ek.hex(), m.hex(), c.hex(), k.hex()))
	out.append("kyberpy dec %s %s %s" % (dk.hex(), c.hex(), k.hex()))
	bad = bytearray(c); bad[random.randrange(len(bad))] ^= 1 << random.randrange(8)
	out.append("kyberpy dec %s %s %s" % (dk.hex(), bytes(bad).hex(), K._decaps_internal(dk, bytes(bad)).hex()))
open("mlkem1024_vectors.txt", "w").write("%d\n" % len(out) + "\n".join(out) + "\n")	# counted, as test_zmlkem.c reads it
print("mlkem1024_vectors.txt:", len(out))
