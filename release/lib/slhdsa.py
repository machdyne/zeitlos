#!/usr/bin/env python3
#
# Zeitlos release tooling -- SLH-DSA-SHA2-128s (FIPS 205), the
# signature on releases (docs/distribution.md, docs/slhdsa.md).
#
# Pure Python, like ed25519.py beside it, so the release machine needs
# nothing installed. Written from FIPS 205 section by section (the
# algorithm numbers are in the comments) for the one parameter set
# Zeitlos uses; the boards check with sw/common/zslhdsa.c, a different
# implementation. test_slhdsa.py holds this file to NIST's ACVP
# vectors.
#
# Signing is ~2.2 million SHA-256 compressions: some seconds here.
# Nothing in it needs to be constant-time: it runs on the release
# machine, on keys nobody else can time.
#
#   keygen(seed48)             -> (pk 32, sk 64)
#   sign(sk, m, ctx=b"", addrnd=None) -> sig 7856  (pure SLH-DSA, Alg. 22)
#   verify(pk, m, sig, ctx=b"")       -> bool      (Alg. 24)

import hashlib
import hmac

# SLH-DSA-SHA2-128s (FIPS 205, Table 2)
N, H, D, HP, A, K, LGW, M = 16, 63, 7, 9, 12, 14, 4, 30
W = 1 << LGW
LEN1 = 8 * N // LGW             # 32
LEN2 = 3
LEN = LEN1 + LEN2               # 35
PK_BYTES, SK_BYTES = 2 * N, 4 * N
SIG_BYTES = N + K * (1 + A) * N + (H + D * LEN) * N      # 7856
NAME = "slh-dsa-sha2-128s"

# address types (FIPS 205, section 4.2)
WOTS_HASH, WOTS_PK, TREE, FORS_TREE, FORS_ROOTS, WOTS_PRF, FORS_PRF = range(7)


class Adrs(object):
    """The 32-byte address (FIPS 205, section 4.2)."""
    __slots__ = ("b",)

    def __init__(self, b=None):
        self.b = bytearray(b) if b is not None else bytearray(32)

    def copy(self):
        return Adrs(self.b)

    def _set(self, off, v):
        self.b[off:off + 4] = v.to_bytes(4, "big")

    def layer(self, v):
        self._set(0, v)

    def tree(self, v):
        self.b[4:16] = v.to_bytes(12, "big")

    def type_clear(self, t):
        self._set(16, t)
        self.b[20:32] = bytes(12)

    def keypair(self, v):
        self._set(20, v)

    def get_keypair(self):
        return int.from_bytes(self.b[20:24], "big")

    def chain(self, v):
        self._set(24, v)

    def tree_height(self, v):
        self._set(24, v)

    def hash_addr(self, v):
        self._set(28, v)

    def tree_index(self, v):
        self._set(28, v)

    def get_tree_index(self):
        return int.from_bytes(self.b[28:32], "big")

    def compressed(self):
        # ADRSc (section 11.2): layer's last byte, the tree address's
        # last 8, type's last byte, the last 12
        b = self.b
        return bytes(b[3:4] + b[8:16] + b[19:20] + b[20:32])


class _Ctx(object):
    """PK.seed's padded block, compressed once (section 11.2: every hash
    begins with PK.seed || toByte(0, 64 - n))."""

    def __init__(self, pk_seed, sk_seed=None):
        self.pk_seed = pk_seed
        self.sk_seed = sk_seed
        self.base = hashlib.sha256(pk_seed + bytes(64 - N))

    def th(self, adrs, m):
        # F, H and T_l alike (section 11.2.1)
        h = self.base.copy()
        h.update(adrs.compressed() + m)
        return h.digest()[:N]

    def prf(self, adrs):
        h = self.base.copy()
        h.update(adrs.compressed() + self.sk_seed)
        return h.digest()[:N]

    def chain(self, x, i, s, adrs):
        # Algorithm 5; the 18 bytes of ADRSc before the hash address
        # stay the same along a chain
        if s == 0:
            return x
        pre = adrs.compressed()[:18]
        tmp = x
        for j in range(i, i + s):
            h = self.base.copy()
            h.update(pre + j.to_bytes(4, "big") + tmp)
            tmp = h.digest()[:N]
        adrs.hash_addr(i + s - 1)
        return tmp


def _base_2b(x, b, out_len):
    # Algorithm 4
    out, bits, total, i = [], 0, 0, 0
    for _ in range(out_len):
        while bits < b:
            total = (total << 8) | x[i]
            i += 1
            bits += 8
        bits -= b
        out.append((total >> bits) & ((1 << b) - 1))
    return out


def _wots_digits(m):
    msg = _base_2b(m, LGW, LEN1)
    csum = sum(W - 1 - v for v in msg)
    csum <<= (8 - (LEN2 * LGW) % 8) % 8
    return msg + _base_2b(csum.to_bytes((LEN2 * LGW + 7) // 8, "big"), LGW, LEN2)


def _wots_pk(c, adrs):
    # Algorithm 6
    sk_adrs = adrs.copy()
    sk_adrs.type_clear(WOTS_PRF)
    sk_adrs.keypair(adrs.get_keypair())
    tmp = []
    for i in range(LEN):
        sk_adrs.chain(i)
        sk = c.prf(sk_adrs)
        adrs.chain(i)
        tmp.append(c.chain(sk, 0, W - 1, adrs))
    pk_adrs = adrs.copy()
    pk_adrs.type_clear(WOTS_PK)
    pk_adrs.keypair(adrs.get_keypair())
    return c.th(pk_adrs, b"".join(tmp))


def _wots_sign(c, m, adrs):
    # Algorithm 7
    msg = _wots_digits(m)
    sk_adrs = adrs.copy()
    sk_adrs.type_clear(WOTS_PRF)
    sk_adrs.keypair(adrs.get_keypair())
    sig = []
    for i in range(LEN):
        sk_adrs.chain(i)
        sk = c.prf(sk_adrs)
        adrs.chain(i)
        sig.append(c.chain(sk, 0, msg[i], adrs))
    return b"".join(sig)


def _wots_pk_from_sig(c, sig, m, adrs):
    # Algorithm 8
    msg = _wots_digits(m)
    tmp = []
    for i in range(LEN):
        adrs.chain(i)
        tmp.append(c.chain(sig[i * N:(i + 1) * N], msg[i], W - 1 - msg[i], adrs))
    pk_adrs = adrs.copy()
    pk_adrs.type_clear(WOTS_PK)
    pk_adrs.keypair(adrs.get_keypair())
    return c.th(pk_adrs, b"".join(tmp))


def _xmss_node(c, i, z, adrs):
    # Algorithm 9
    if z == 0:
        adrs.type_clear(WOTS_HASH)
        adrs.keypair(i)
        return _wots_pk(c, adrs)
    lnode = _xmss_node(c, 2 * i, z - 1, adrs)
    rnode = _xmss_node(c, 2 * i + 1, z - 1, adrs)
    adrs.type_clear(TREE)
    adrs.tree_height(z)
    adrs.tree_index(i)
    return c.th(adrs, lnode + rnode)


def _xmss_sign(c, m, idx, adrs):
    # Algorithm 10
    auth = [_xmss_node(c, (idx >> j) ^ 1, j, adrs) for j in range(HP)]
    adrs.type_clear(WOTS_HASH)
    adrs.keypair(idx)
    return _wots_sign(c, m, adrs) + b"".join(auth)


def _xmss_pk_from_sig(c, idx, sig, m, adrs):
    # Algorithm 11
    adrs.type_clear(WOTS_HASH)
    adrs.keypair(idx)
    node = _wots_pk_from_sig(c, sig[:LEN * N], m, adrs)
    auth = sig[LEN * N:]
    adrs.type_clear(TREE)
    adrs.tree_index(idx)
    for k in range(HP):
        adrs.tree_height(k + 1)
        a = auth[k * N:(k + 1) * N]
        if (idx >> k) & 1 == 0:
            adrs.tree_index(adrs.get_tree_index() // 2)
            node = c.th(adrs, node + a)
        else:
            adrs.tree_index((adrs.get_tree_index() - 1) // 2)
            node = c.th(adrs, a + node)
    return node


XMSS_BYTES = (HP + LEN) * N


def _ht_sign(c, m, idx_tree, idx_leaf):
    # Algorithm 12
    adrs = Adrs()
    adrs.tree(idx_tree)
    sig = _xmss_sign(c, m, idx_leaf, adrs)
    out = [sig]
    root = _xmss_pk_from_sig(c, idx_leaf, sig, m, adrs)
    for j in range(1, D):
        idx_leaf = idx_tree % (1 << HP)
        idx_tree >>= HP
        adrs.layer(j)
        adrs.tree(idx_tree)
        sig = _xmss_sign(c, root, idx_leaf, adrs)
        out.append(sig)
        if j < D - 1:
            root = _xmss_pk_from_sig(c, idx_leaf, sig, root, adrs)
    return b"".join(out)


def _ht_verify(c, m, sig, idx_tree, idx_leaf, pk_root):
    # Algorithm 13
    adrs = Adrs()
    adrs.tree(idx_tree)
    node = _xmss_pk_from_sig(c, idx_leaf, sig[:XMSS_BYTES], m, adrs)
    for j in range(1, D):
        idx_leaf = idx_tree % (1 << HP)
        idx_tree >>= HP
        adrs.layer(j)
        adrs.tree(idx_tree)
        node = _xmss_pk_from_sig(c, idx_leaf, sig[j * XMSS_BYTES:(j + 1) * XMSS_BYTES], node, adrs)
    return node == pk_root


def _fors_sk(c, adrs, idx):
    # Algorithm 14
    sk_adrs = adrs.copy()
    sk_adrs.type_clear(FORS_PRF)
    sk_adrs.keypair(adrs.get_keypair())
    sk_adrs.tree_index(idx)
    return c.prf(sk_adrs)


def _fors_node(c, i, z, adrs):
    # Algorithm 15
    if z == 0:
        sk = _fors_sk(c, adrs, i)
        adrs.tree_height(0)
        adrs.tree_index(i)
        return c.th(adrs, sk)
    lnode = _fors_node(c, 2 * i, z - 1, adrs)
    rnode = _fors_node(c, 2 * i + 1, z - 1, adrs)
    adrs.tree_height(z)
    adrs.tree_index(i)
    return c.th(adrs, lnode + rnode)


def _fors_sign(c, md, adrs):
    # Algorithm 16
    idx = _base_2b(md, A, K)
    out = []
    for i in range(K):
        out.append(_fors_sk(c, adrs, (i << A) + idx[i]))
        for j in range(A):
            s = (idx[i] >> j) ^ 1
            out.append(_fors_node(c, (i << (A - j)) + s, j, adrs))
    return b"".join(out)


def _fors_pk_from_sig(c, sig, md, adrs):
    # Algorithm 17
    idx = _base_2b(md, A, K)
    roots = []
    for i in range(K):
        part = sig[i * (A + 1) * N:(i + 1) * (A + 1) * N]
        adrs.tree_height(0)
        adrs.tree_index((i << A) + idx[i])
        node = c.th(adrs, part[:N])
        for j in range(A):
            a = part[(j + 1) * N:(j + 2) * N]
            adrs.tree_height(j + 1)
            if (idx[i] >> j) & 1 == 0:
                adrs.tree_index(adrs.get_tree_index() // 2)
                node = c.th(adrs, node + a)
            else:
                adrs.tree_index((adrs.get_tree_index() - 1) // 2)
                node = c.th(adrs, a + node)
        roots.append(node)
    pk_adrs = adrs.copy()
    pk_adrs.type_clear(FORS_ROOTS)
    pk_adrs.keypair(adrs.get_keypair())
    return c.th(pk_adrs, b"".join(roots))


def _h_msg(r, pk_seed, pk_root, m):
    # section 11.2.1: MGF1-SHA-256(R || PK.seed || SHA-256(R || PK.seed
    # || PK.root || M), m)
    seed = r + pk_seed + hashlib.sha256(r + pk_seed + pk_root + m).digest()
    out, ctr = b"", 0
    while len(out) < M:
        out += hashlib.sha256(seed + ctr.to_bytes(4, "big")).digest()
        ctr += 1
    return out[:M]


def _split(digest):
    # Algorithms 19 and 20, lines 7-10
    ka = (K * A + 7) // 8                       # 21
    tb = (H - H // D + 7) // 8                  # 7
    lb = (H // D + 7) // 8                      # 2
    md = digest[:ka]
    idx_tree = int.from_bytes(digest[ka:ka + tb], "big") % (1 << (H - H // D))
    idx_leaf = int.from_bytes(digest[ka + tb:ka + tb + lb], "big") % (1 << (H // D))
    return md, idx_tree, idx_leaf


def keygen_internal(sk_seed, sk_prf, pk_seed):
    # Algorithm 18
    c = _Ctx(pk_seed, sk_seed)
    adrs = Adrs()
    adrs.layer(D - 1)
    pk_root = _xmss_node(c, 0, HP, adrs)
    return pk_seed + pk_root, sk_seed + sk_prf + pk_seed + pk_root


def keygen(seed):
    """seed: 48 random bytes (SK.seed, SK.prf, PK.seed)."""
    if len(seed) != 3 * N:
        raise ValueError("SLH-DSA seed must be %d bytes" % (3 * N))
    return keygen_internal(seed[:N], seed[N:2 * N], seed[2 * N:])


def sign_internal(sk, m, addrnd=None):
    # Algorithm 19
    sk_seed, sk_prf, pk_seed, pk_root = sk[:N], sk[N:2 * N], sk[2 * N:3 * N], sk[3 * N:]
    opt_rand = addrnd if addrnd is not None else pk_seed
    r = hmac.new(sk_prf, opt_rand + m, hashlib.sha256).digest()[:N]
    md, idx_tree, idx_leaf = _split(_h_msg(r, pk_seed, pk_root, m))
    c = _Ctx(pk_seed, sk_seed)
    adrs = Adrs()
    adrs.tree(idx_tree)
    adrs.type_clear(FORS_TREE)
    adrs.keypair(idx_leaf)
    sig_fors = _fors_sign(c, md, adrs)
    pk_fors = _fors_pk_from_sig(c, sig_fors, md, adrs)
    return r + sig_fors + _ht_sign(c, pk_fors, idx_tree, idx_leaf)


def verify_internal(m, sig, pk):
    # Algorithm 20
    if len(sig) != SIG_BYTES or len(pk) != PK_BYTES:
        return False
    pk_seed, pk_root = pk[:N], pk[N:]
    r = sig[:N]
    fors_len = K * (A + 1) * N
    sig_fors, sig_ht = sig[N:N + fors_len], sig[N + fors_len:]
    md, idx_tree, idx_leaf = _split(_h_msg(r, pk_seed, pk_root, m))
    c = _Ctx(pk_seed)
    adrs = Adrs()
    adrs.tree(idx_tree)
    adrs.type_clear(FORS_TREE)
    adrs.keypair(idx_leaf)
    pk_fors = _fors_pk_from_sig(c, sig_fors, md, adrs)
    return _ht_verify(c, pk_fors, sig_ht, idx_tree, idx_leaf, pk_root)


def _prefix(ctx):
    if len(ctx) > 255:
        raise ValueError("SLH-DSA context longer than 255 bytes")
    return bytes([0, len(ctx)]) + ctx


def sign(sk, m, ctx=b"", addrnd=None):
    """Pure SLH-DSA (Algorithm 22). addrnd None: the deterministic
    variant."""
    return sign_internal(sk, _prefix(ctx) + m, addrnd)


def verify(pk, m, sig, ctx=b""):
    """Algorithm 24."""
    if len(ctx) > 255:
        return False
    return verify_internal(_prefix(ctx) + m, sig, pk)


def public_key(sk):
    return sk[2 * N:]
