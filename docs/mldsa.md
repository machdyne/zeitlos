# ML-DSA: the lattice signature

`sw/common/zmldsa.h` / `zmldsa.c`: **ML-DSA-65** (FIPS 204, 2024) over
the pq-crystals Dilithium reference, vendored unmodified in
`sw/ext/mldsa` (its README has the commit and licence). The authors and
layout are the same as `sw/ext/mlkem`.

```c
zmldsa_keypair(pk, sk, seed32);                    // seed: from the TRNG
zmldsa_sign(sig, m, mlen, ctx, ctxlen, sk, rnd32); // rnd32 NULL: deterministic
zmldsa_verify(sig, m, mlen, ctx, ctxlen, pk);      // true: it checks
```

| | bytes |
|---|---|
| public key | 1,952 |
| secret key | 4,032 |
| signature | 3,309 |

**Why this one.** It is small and fast next to SLH-DSA
([slhdsa.md](slhdsa.md)), and it is a NIST standard at category 3. It
rests on module lattices, the same family as ML-KEM. In zfed it is one
of the signatures a poster may choose for a post, and the default for a
new BBS (docs/fed.md).

**Randomness** is the caller's, as in `zmlkem.h`:

- The key pair comes from a 32-byte seed.
- A signature takes 32 fresh bytes, giving the "hedged" signing that
  FIPS 204 recommends. NULL gives the deterministic variant.
- The library's `randombytes()` is renamed to `zmldsa_randombytes()`,
  which hands over the caller's key-pair seed once and halts on any
  other request.

**SHAKE** comes from `sw/common/zfips202.c`, built a second time with
`ZFIPS202_MLDSA` under the Dilithium names. So on a board with the
Keccak block, ML-DSA uses it, as ML-KEM does.

## Memory

The reference keeps the 6×5 matrix and its vectors on the stack. By
`-fstack-usage` on rv32:

| | deepest frame |
|---|---|
| signing | 78 KB |
| key pair | 60 KB |
| check | 57 KB |

There is no stack guard, so a program that uses ML-DSA needs `APP_STACK`
of **128K or more**. `cryptobench` has 128K.

## Testing

`make -C sw/common/tests -f Makefile.zmldsa` (AddressSanitizer, UBSan)
runs 150 cases:

- **NIST's ACVP vectors** for ML-DSA-65, using the pure interface:
  - 25 key generations;
  - 30 signatures, deterministic and hedged;
  - 15 checks, invalid signatures among them.
- **dilithium-py**, an independent implementation: 20 key pairs and 20
  signatures over random contexts and messages, each checked along with
  a tampered copy.

Then the RISC-V build is checked for divide instructions. The one
allowed is in `poly_uniform`, which expands the public matrix from its
public seed.

## Cost

Measured by `cryptobench`, with and without the Keccak block. Signing
retries until a candidate passes its checks: about five times on
average for ML-DSA-65, and a different number for each message. So
cryptobench reports the mean of 16 messages, with the fastest and
slowest, rather than the best run.
