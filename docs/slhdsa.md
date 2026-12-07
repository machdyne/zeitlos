# SLH-DSA: the hash-based signature

`sw/common/zslhdsa.h` / `zslhdsa.c`: **SLH-DSA-SHA2-128s** (FIPS 205,
2024) over slhdsa-c, vendored unmodified in `sw/ext/slhdsa` (its README
has the commit and licence).

```c
zslhdsa_keypair(pk, sk, seed48);                   // seed: from the TRNG
zslhdsa_sign(sig, m, mlen, ctx, ctxlen, sk, rnd16); // rnd16 NULL: deterministic
zslhdsa_verify(sig, m, mlen, ctx, ctxlen, pk);     // true: it checks
```

| | bytes |
|---|---|
| public key | 32 |
| secret key | 64 |
| signature | 7,856 |

**Why this one.** It is built from SHA-256 and nothing else: no
lattices and no curves, only the assumption that SHA-256 holds. That
makes it the most conservative signature there is, and the one Zeitlos
uses where a forged signature would cost the most. Releases and zfed
node lists are signed with it, and a post may be (docs/fed.md).

**The price** is size and signing time. Signing is about 2.2 million
SHA-256 compressions; checking a signature is about 2,150. So it fits
things that are signed rarely and checked often.

## The SHA-256 block

Every step of SLH-DSA is one SHA-256 compression. slhdsa-c does all
its hashing through six functions: `sha2_256_init`, `copy`, `update`,
`final_pad`, `final_len` and `sha2_256_compress`. Its hottest loop, the
WOTS+ chains, calls `compress` directly.

`zslhdsa.c` defines those six itself rather than linking slhdsa-c's
`sha2_256.c`. As a result every compression comes through one function,
which hands it to the SHA-256 block (`rtl/sha256.v`) when there is one:

- The block is claimed once per key pair, signature or check, not per
  compression. While a signature is being made, other programs'
  SHA-256 falls back to software, as `zsha256.c` already does when the
  block is taken.
- Afterwards the block's state is cleared, because in signing it is
  derived from the secret seed, and the block is released.
- Without the block, or when another program holds it, the software
  compression runs instead. That is slhdsa-c's own, built under another
  name by `zslhdsa_sw256.c`.

## Cost

Exact compression counts, from the host (`zslhdsa_compressions`):

| | compressions |
|---|---|
| key pair | 292,352 |
| signature | 2,218,201 (the message adds a few) |
| check | ~2,150 |

Under Verilator (`Makefile.zslhdsahw`) a compression through the block
takes 212 bus clocks, register traffic included. On the board each
register access costs ~31 CPU cycles (docs/cryptobench.md), so expect
roughly 1,300 cycles per compression:

| At 48 MHz, est. | SHA-256 block | software (~44,000 cycles per compression) |
|---|---|---|
| check | ~0.06 s | ~2 s |
| key pair | ~8 s | ~4.5 min |
| signature | ~1 min | ~34 min |

These are estimates. `cryptobench` measures them, and on a board with
the block it also makes a real key pair and signature.

## Testing

`make -C sw/common/tests -f Makefile.zslhdsa` (AddressSanitizer, UBSan)
runs 68 cases:

- **NIST's ACVP vectors** for SLH-DSA-SHA2-128s, using the pure
  interface Zeitlos calls:
  - 10 key generations;
  - 14 signatures, half deterministic and half hedged;
  - 14 checks, invalid signatures among them, one of them the wrong
    length.
- **The SPHINCS+ team's own FIPS 205 code**
  (github.com/sphincs/sphincsplus, branch `bas/fips205`), which shares
  no code with slhdsa-c: 6 key pairs and 6 signatures over random
  contexts and messages. Each signature is checked, along with a
  tampered copy and a changed message.

Then the RISC-V build is checked for divide instructions, as for ML-KEM.
The divider's timing depends on its operands, so a divide must never
touch a secret. Three divides are allowed, all on public values: the
parameter set's lengths, and the WOTS+ checksum of the message digest,
which the signature reveals anyway.

`make -C sw/common/tests -f Makefile.zslhdsahw` needs Verilator. It
builds `zslhdsa.c` against the **real `rtl/sha256.v`**, a bus cycle at
a time, and requires the following to come out exactly as the vectors
say:

- NIST's key generation;
- one of NIST's deterministic signatures (2.2 million compressions
  through the RTL);
- all 14 of NIST's checks.

After every operation the block must be released with its state
cleared. The run takes about 30 s on a PC.

The vectors come from `gen_pq_vectors.py`, which also writes ML-DSA's
and ML-KEM-1024's. `gen_slhdsa_spx.c` is its driver for the SPHINCS+
code.

## Memory

A signature is 7,856 bytes in the caller's buffer. The library's own
stack frames stay below 3 KB (`-fstack-usage`, rv32).
