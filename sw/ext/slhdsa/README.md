# SLH-DSA (FIPS 205): slhdsa-c

Vendored from https://github.com/pq-code-package/slhdsa-c, commit
`4d41884ab277ad7511fdc54123744a565b79b9a1` (6 Dec 2026), unmodified --
only the files the SHA-2 parameter sets need. Licence: **Apache 2.0,
ISC or MIT**, at the user's choice (LICENSE). Originally Markku-Juhani
O. Saarinen's SLotH code, donated to the PQ Code Package project of the
Linux Foundation's PQCA.

A portable C implementation of **FIPS 205** with all twelve parameter
sets; it passes NIST's ACVP vectors, and parts of it are proved with
CBMC upstream. Zeitlos uses **SLH-DSA-SHA2-128s** through
sw/common/zslhdsa.c (docs/slhdsa.md).

Not used here: `sha2_256.c` except for its compression function
(zslhdsa.c has its own copies of the five functions around it, so that
every compression can go through the SHA-256 block -- see that file),
and nothing of the SHAKE parameter sets, the pre-hash variants or the
upstream test harness.

Upstream still calls itself work in progress and asks not to be relied
on in production yet. Zeitlos holds it to NIST's vectors and to the
SPHINCS+ team's own FIPS 205 code (sw/common/tests/Makefile.zslhdsa),
and to the RTL of the SHA-256 block (Makefile.zslhdsahw); re-vendor when
upstream tags a release.
