#!/usr/bin/env python3
# Regenerates the vectors for test_fobj.c and test_fkeys.c from the
# independent reference (fed_ref.py):
#
#   fobj_vectors.txt   objects: made by the reference, each rule broken on
#                      purpose, random mutations -- with the reference's verdicts
#   fkeys_vectors.txt  node keys from seeds (id, bundle, pin), signatures by
#                      every algorithm (deterministic, so the C must make the
#                      same bytes), signature blocks good and bad, a publisher key
#
#   python3 gen_fed_vectors.py        (about a minute: SLH-DSA in pure Python)
import random, sys
import fed_ref as R
random.seed(20261207)
NOW = 1790505386
origins = [bytes(random.randrange(256) for _ in range(32)) for _ in range(4)]

def rnd_payload(fmt):
    n = random.choice([0, 1, 5, 40, 200, 1000])
    if fmt == b"bytes": return bytes(random.randrange(256) for _ in range(n))
    return "".join(random.choice("abc {}[]\":,é€🙂\n") for _ in range(n)).encode()[:n + 8]

# -- objects --
valid = []
for i in range(60):
    fmt = random.choice([b"json", b"text", b"bytes"])
    kind = random.choice([b"log", b"state"])
    valid.append(R.make(random.choice(origins), random.choice([b"timeless/forum/general", b"fed/node/0123456789abcdef", b"a", b"x.y/z_w-1"]),
        random.choice([b"bbs.post", b"fed.nodes", b"t"]), fmt, kind, random.choice([0, 1, NOW, NOW + 86400, NOW + 86401, 2**53]),
        random.choice([1, 2, 1042, 2**53]), rnd_payload(fmt), random.choice([b"list", b"a/b", b"x" * 64]), random.random() < 0.3))
valid.append(R.make(origins[0], b"t" * 96, b"y" * 64, b"bytes", b"log", NOW, 1, bytes(16384)))

cases = [(b, NOW) for b in valid]
def sub(b, old, new): return b.replace(old, new, 1)
base = R.make(origins[1], b"timeless/forum/general", b"bbs.post", b"text", b"log", NOW, 7, b"hello")
rad = R.make(origins[1], b"timeless/forum/general", b"bbs.post", b"text", b"log", NOW, 7, b"hello", radio=True)
st = R.make(origins[1], b"timeless/nodes", b"fed.nodes", b"json", b"state", NOW, 8, b"{}", b"list")
srad = R.make(origins[1], b"timeless/nodes", b"fed.nodes", b"json", b"state", NOW, 8, b"{}", b"list", radio=True)
broken = [sub(base, b"ZFED2", b"ZFED1"), sub(base, b"topic: ", b"topic:  "), sub(base, b"topic: ", b"Topic: "),
    sub(base, b"timeless/forum/general", b"timeless//general"), sub(base, b"timeless/forum/general", b"/timeless"),
    sub(base, b"timeless/forum/general", b"timeless/"), sub(base, b"timeless/forum/general", b"Timeless"),
    sub(base, b"timeless/forum/general", b"t" * 97), sub(base, b"bbs.post", b"bbs/post"), sub(base, b"bbs.post", b"y" * 65),
    sub(base, b"format: text", b"format: html"), sub(base, b"kind: log", b"kind: other"), sub(base, b"seq: 7", b"seq: 07"),
    sub(base, b"seq: 7", b"seq: 0"), sub(base, b"seq: 7", b"seq: -7"), sub(base, b"seq: 7", b"seq: %d" % (2**53 + 1)),
    sub(base, b"time: %d" % NOW, b"time: %d" % (NOW + 86401)), sub(base, b"len: 5", b"len: 6"), sub(base, b"len: 5", b"len: 4"),
    sub(base, b"len: 5", b"len: 16385"), sub(base, b"\nlen:", b"\r\nlen:"), sub(base, b"seq: 7\n", b"seq: 7 \n"),
    sub(base, b"kind: log\n", b"kind: log\nkey: x\n"), sub(st, b"key: list\n", b""), sub(st, b"key: list", b"key: A"),
    sub(base, b"type: bbs.post\n", b""), sub(base, b"type: bbs.post\nformat: text\n", b"format: text\ntype: bbs.post\n"),
    sub(base, b"len: 5\n", b"len: 5\nextra: 1\n"), base[:-1], sub(base, b"hello", b"he\xffo\x80"), sub(base, b"hello", b"he\x00lo"),
    sub(rad, b"radio: yes", b"radio: no"), sub(rad, b"radio: yes", b"radio: Yes"), sub(rad, b"radio: yes\n", b"radio: yes \n"),
    sub(base, b"len: 5\n", b"len: 5\nradio: yes\n"),			# after len: misplaced
    sub(srad, b"radio: yes\nkey: list\n", b"key: list\nradio: yes\n"),	# after key: misplaced
    sub(base, b"seq: 7\n", b"seq: 7\nradio: yes\nradio: yes\n"), rad, srad, base + b"x", base + b"\x01\x07ed25519"]
origin = base.split(b"origin: ")[1][:64]
broken.append(sub(base, origin, origin.upper()))
broken.append(R.make(origins[2], b"t", b"t", b"bytes", b"log", NOW, 1, b"\xff\x00\x80"))
broken.append(R.make(origins[2], b"t" * 96, b"y" * 64, b"text", b"state", NOW, 1, b"", b"k" * 64, True))
cases += [(b, NOW) for b in broken]
cases.append((sub(base, b"time: %d" % NOW, b"time: %d" % (NOW + 10**6)), 0))	# no clock: accepted
for _ in range(400):
    b = bytearray(random.choice(valid[:30] + [base, st, rad]))
    for _ in range(random.randrange(1, 3)):
        i = random.randrange(len(b)); r = random.random()
        if r < 0.5: b[i] = random.randrange(256)
        elif r < 0.75: del b[i]
        else: b.insert(i, random.choice(b"\n :0aA/\x00"))
    cases.append((bytes(b), NOW))

with open("fobj_vectors.txt", "w") as f:
    f.write("%d\n" % len(cases))
    ok = 0
    for b, now in cases:
        p = R.parse(b, now)
        if p is None: f.write("0 0 - %d %s\n" % (now, b.hex()))
        else:
            ok += 1
            f.write("1 %d %s %d %s\n" % (p[1], p[0].hex(), now, b.hex()))
print("fobj_vectors.txt: %d cases, %d keep the rules" % (len(cases), ok), file=sys.stderr)

# -- keys, signatures, blocks --
out = []
seeds = [bytes(range(32)), bytes(random.randrange(256) for _ in range(32))]
nodes = [R.Node(seeds[0], slh=True), R.Node(seeds[1], slh=False)]
for i, n in enumerate(nodes):
    out.append("node %s %d %s %s %s" % (seeds[i].hex(), 1 if n.slh else 0, n.id.hex(), n.pin.hex(), n.bundle.hex()))
    out.append("line %d %s" % (i, n.line))
oid = bytes(random.randrange(256) for _ in range(32))
oid2 = bytes(random.randrange(256) for _ in range(32))
for i, n in enumerate(nodes):
    for name in ["ed25519", "ml-dsa-65"] + (["slh-dsa-sha2-128s"] if n.slh else []):
        sig = n.sign(name, oid)
        assert R.check(name, R.parse_bundle(n.bundle)[1][name], n.id, oid, sig)
        out.append("sig %d %s %s %s" % (i, name, oid.hex(), sig.hex()))
        bad = bytearray(sig); bad[len(bad) // 2] ^= 1
        out.append("bad %d %s %s %s" % (i, name, oid.hex(), bytes(bad).hex()))	# altered
        out.append("bad %d %s %s %s" % (i, name, oid2.hex(), sig.hex()))		# another object
    other = nodes[1 - i]
    out.append("bad %d %s %s %s" % (i, "ed25519", oid.hex(), other.sign("ed25519", oid).hex()))	# another node
# blocks
ed = nodes[0].sign("ed25519", oid)
blocks = [R.block([]), R.block([("ed25519", ed)]), R.block([("ed25519", ed), ("future-sig", b"\x01\x02")]),
    bytes([1, 7]) + b"ed25519" + (64).to_bytes(2, "big") + ed[:63],					# short
    bytes([1, 7]) + b"ed25519" + (63).to_bytes(2, "big") + ed[:63],					# wrong size for ed25519
    bytes([1, 11]) + b"ml-kem-1024" + (64).to_bytes(2, "big") + ed,					# a KEM is not a signature
    bytes([1, 7]) + b"Ed25519" + (64).to_bytes(2, "big") + ed,						# bad name
    bytes([9]) + R.block([("ed25519", ed)])[1:],									# count over 8
    R.block([("ed25519", ed)]) + b"\x00",											# a byte past it
    bytes([2]) + R.block([("ed25519", ed)])[1:],									# count says two
    bytes([1, 0]) + (64).to_bytes(2, "big") + ed,									# empty name
    bytes([1, 3]) + b"abc" + (0).to_bytes(2, "big")]								# empty signature
for b in blocks:
    p = R.parse_block(b)
    out.append("block %d %d %s" % (0 if p is None else 1, -1 if p is None else len(p), b.hex() or "-"))
# a publisher key: SLH-DSA from its own 48-byte seed
pseed = bytes(random.randrange(256) for _ in range(48))
ppk, psk = R.slhdsa.keygen(pseed)
lid = bytes(random.randrange(256) for _ in range(32))
out.append("pub %s %s %s %s %s" % (pseed.hex(), ppk.hex(), nodes[0].id.hex(), lid.hex(),
    R.sign("slh-dsa-sha2-128s", psk, nodes[0].id, lid).hex()))
# bundles that must be refused
b0 = nodes[1].bundle
bad_bundles = [b0[:-1], b0 + b"\x00", b"ZFK1" + b0[4:], b0[:36] + b"\x00" + b0[37:],
    R.bundle(nodes[1].id, [("ed25519", nodes[1].ed_pk)]),						# no KEM
    R.bundle(nodes[1].id, [("ed25519", nodes[1].ed_pk[:31]), ("ml-kem-1024", nodes[1].kem_ek)])]	# wrong size
swapped = b"ZFK2" + nodes[1].id + bytes([2])
for name, k in [("ml-kem-1024", nodes[1].kem_ek), ("ed25519", nodes[1].ed_pk)]:
    swapped += bytes([len(name)]) + name.encode() + len(k).to_bytes(2, "big") + k
bad_bundles.append(swapped)												# not sorted
for b in bad_bundles:
    assert R.parse_bundle(b) is None
    out.append("badbundle %s" % b.hex())
good_future = R.bundle(nodes[1].id, [("ml-kem-1024", nodes[1].kem_ek), ("zz-future", b"\x05" * 40)])
assert R.parse_bundle(good_future)
out.append("goodbundle %s" % good_future.hex())
open("fkeys_vectors.txt", "w").write("\n".join(out) + "\n")
print("fkeys_vectors.txt: %d lines" % len(out), file=sys.stderr)
