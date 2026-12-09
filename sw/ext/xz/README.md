# XZ Embedded

Upstream: https://tukaani.org/xz/embedded.html /
https://github.com/tukaani-project/xz-embedded

A small `.xz` **decompressor** in C, by Lasse Collin and Igor Pavlov,
the one the Linux kernel uses for its own compressed images. It is not
XZ Utils (the `xz` program and liblzma): there is no compressor here,
no command-line tool, no scripts and nothing under the GPL or LGPL.
`.xz` files are made on a build host, with `xz` or Python's `lzma`.

Vendored, not a submodule, for the same reasons as `../monocypher`: a
frozen copy of somebody else's library, byte-for-byte checkable. Every
file is under the BSD Zero Clause License (0BSD; see `COPYING`).

## Provenance

Commit `52f2742ffcc8e19ad8fed94c03b8b16337b28bd0` (2026-11-20), from
`linux/include/linux/xz.h`, `linux/lib/xz/` and
`userspace/xz_config.h`, flattened into this one directory, as the
files' own `#include`s expect. Verify with:

    sha256sum sw/ext/xz/* | grep -v README.md

    1a26599942c5b3e1350ed4e9c2f8da4bb1c59c52f4e0e410545b41b479739247  AUTHORS
    d9ff4f089509582e7b197e86f3d2d66948b89169f27c1f2349eb0d1ed4459309  COPYING
    59196b9c8296815f6a029f26d202bcd404078e27fc6e9bc4077db5f6865664c7  xz.h
    f3bbdf80d71e3c072e955c68d87b497470aac10e43d37102ca698c042b6685fa  xz_config.h
    e6373b6d1aa11535260e153d8d7c62485ce82fbcb1d9dd66e6d984025771eec6  xz_crc32.c
    cc6d80bc48c3d0ae963c5b61ac85f21a26efc733bc2ae61cbb8f39f09f5e85f6  xz_crc64.c
    8b45fdbd9c03ef62c116a041dbdee93bed23a02cc08bd2d4cdffe91f3d595980  xz_dec_bcj.c
    61a13cd019cbf443b7d485f43f67cc97b0fe4ef0b90053e6e967dc7713ae83a5  xz_dec_lzma2.c
    d665fa0e94b4d53e7e8e57f3794e3100bf97baf0d6088cbf2bf306bdcf1fd36c  xz_dec_stream.c
    c9b113b42fd756818f3f611dbcd73f603d76fb373d3e92d179aa1a5355d203c4  xz_lzma2.h
    9d8d116354cca408ef17a10cd544a955ea5d26e8f9f50885e99adab9135917d5  xz_private.h
    f8ed3318e56a2dbe2bd95d35e874f9c813bdd2e20212faad6b2bc1197731de59  xz_sha256.c
    89e80af27003ad39f3122ad447861ec574fa235a0c6339c26bb48a53c3d9e12b  xz_stream.h

**Unmodified.** Local needs go in `sw/common/zxz.c`, the Zeitlos
wrapper (`z_xz_open`, `z_xz_read`, `z_xz_close`), never in here.

## Build flags

    -I sw/ext/xz -DXZ_USE_CRC64 -DXZ_USE_SHA256 -DXZ_DEC_CONCATENATED

CRC-32 is always on; these add CRC-64 (`xz`'s default check) and
SHA-256, and streams one after another (`cat a.xz b.xz`). Link
`xz_crc32.c xz_crc64.c xz_sha256.c xz_dec_stream.c xz_dec_lzma2.c`.

`xz_dec_bcj.c` holds the branch/call/jump filters (`xz --x86` and
the like), which only help executables; it compiles to nothing unless
an `XZ_DEC_<arch>` is defined, and nothing in Zeitlos defines one.
A file that uses such a filter is refused as "uses a filter or option
this xz does not have".

## Memory

The decoder's state is about 30 KB; the dictionary is what the file's
header declares, from `malloc()`, one file at a time. `xz -9` (or
`-9e`) declares 64 MB whatever the file's size, which a small machine
cannot give: such a file is refused with "not enough memory", never
half decoded. Files meant for Zeitlos should be made with a small
dictionary:

    xz -9e --lzma2=preset=9e,dict=1MiB file
