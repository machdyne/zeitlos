# ML-DSA (FIPS 204): the pq-crystals Dilithium reference

Vendored from https://github.com/pq-crystals/dilithium, `ref/`, commit
`d35ba3fe5449bee3e6d43e1f296c3ca818bd36be` (3 Jun 2026), unmodified --
the library files only (no tests, benchmarks or `randombytes.c`).
Licence: **CC0 (public domain)** or Apache 2.0 (LICENSE); its Keccak
code is public domain too. The same authors and layout as sw/ext/mlkem.

This branch (`master`) is **ML-DSA as standardized in FIPS 204**,
including the stricter infinity-norm check of issue #113. Zeitlos builds
it with `DILITHIUM_MODE=3` (**ML-DSA-65**) through sw/common/zmldsa.c
(docs/mldsa.md), with `-Drandombytes=zmldsa_randombytes` -- the wrapper
gives it the caller's seed and never anything else -- and its SHAKE
from sw/common/zfips202.c (built with `ZFIPS202_MLDSA`), so through the
Keccak block where there is one; `fips202.c` here is not compiled.

The maintained successor is **mldsa-native**
(https://github.com/pq-code-package/mldsa-native), which could replace
this behind sw/common/zmldsa.h without a caller changing.
