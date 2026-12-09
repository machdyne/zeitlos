#!/usr/bin/env python3
"""Corpus for test_xz.c: .xz files made by Python's lzma (liblzma, the
same library as XZ Utils), and the bytes they must decode to.

    python3 sw/common/tests/gen_xz_corpus.py /tmp/xzc
"""
import lzma
import os
import random
import sys

out = sys.argv[1] if len(sys.argv) > 1 else "."
os.makedirs(out, exist_ok=True)
rnd = random.Random(7)
words = b"water fire salt bread seed stone wood iron rope cloth".split()
text = b" ".join(rnd.choice(words) for _ in range(60000))       # about 300 KB, compresses
noise = bytes(rnd.getrandbits(8) for _ in range(70000))          # does not
data = text + noise


def put(name, b):
    with open(os.path.join(out, name), "wb") as f:
        f.write(b)


put("data.raw", data)
small = [{"id": lzma.FILTER_LZMA2, "preset": 6, "dict_size": 1 << 20}]
for name, check in (("crc32", lzma.CHECK_CRC32), ("crc64", lzma.CHECK_CRC64),
                    ("sha256", lzma.CHECK_SHA256), ("none", lzma.CHECK_NONE)):
    put(name + ".xz", lzma.compress(data, format=lzma.FORMAT_XZ, check=check, filters=small))
# two streams, as `cat a.xz b.xz` makes; and stream padding between them
half = len(data) // 2
a = lzma.compress(data[:half], check=lzma.CHECK_CRC64, filters=small)
b = lzma.compress(data[half:], check=lzma.CHECK_CRC32, filters=small)
put("cat.xz", a + b"\0" * 4 + b)
put("empty.raw", b"")
put("empty.xz", lzma.compress(b"", check=lzma.CHECK_CRC64))
# xz -9's dictionary, declared in the header whatever the data's size
put("big_dict.xz", lzma.compress(text[:4000], preset=9))
put("big_dict.raw", text[:4000])
