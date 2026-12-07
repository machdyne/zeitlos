# sw/apps/cryptobench -- what the primitives cost here. docs/cryptobench.md.
#
#   make          the Zeitlos app
#   make test     a host build, checking the known answers and the
#                 montmul arithmetic against a software model

APP = cryptobench
APP_LISTING = 0

MONO = ../../ext/monocypher
OBJS = zeitlos.o zobj.o zfsapp.o zsha256.o monocypher.o monocypher-ed25519.o \
	o2_mono.o o2_ed.o o2_sha.o hwsha.o ecdsa.o z25519.o $(MLKEM_OBJS) \
	$(MLKEM1024_OBJS) $(MLDSA_OBJS) $(SLHDSA_OBJS) cryptobench.o

# ML-KEM-768 (FIPS 203): sw/common/zmlkem.c over the vendored reference
# in sw/ext/mlkem (docs/mlkem.md)
MLKEM = ../../ext/mlkem
MLKEM_SRCS = kem indcpa polyvec poly ntt cbd reduce verify symmetric-shake
MLKEM_OBJS = zmlkem.o zfips202.o zkeccak.o $(patsubst %,mlkem_%.o,$(MLKEM_SRCS))
zmlkem.o: ../../common/zmlkem.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@
# SHA-3/SHAKE on zkeccak.c: the Keccak block when there is one
zfips202.o: ../../common/zfips202.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@
zkeccak.o: ../../common/zkeccak.c
	$(CC) $(CFLAGS) -c $< -o $@
mlkem_%.o: $(MLKEM)/%.c
	$(CC) $(CFLAGS) -DKYBER_K=3 -c $< -o $@

# ML-KEM-1024: the same reference again with KYBER_K=4 (its names carry
# the parameter set, so both link) behind sw/common/zmlkem1024.c
MLKEM1024_OBJS = zmlkem1024.o $(patsubst %,mlkem1024_%.o,$(MLKEM_SRCS))
zmlkem1024.o: ../../common/zmlkem1024.c ../../common/zmlkem.c
	$(CC) $(CFLAGS) -DKYBER_K=4 -c $< -o $@
mlkem1024_%.o: $(MLKEM)/%.c
	$(CC) $(CFLAGS) -DKYBER_K=4 -c $< -o $@

# ML-DSA-65 (FIPS 204): sw/common/zmldsa.c over the vendored reference in
# sw/ext/mldsa (docs/mldsa.md), its SHAKE through zfips202.c built a
# second time under the Dilithium names
MLDSA = ../../ext/mldsa
MLDSA_SRCS = sign packing polyvec poly ntt reduce rounding symmetric-shake
MLDSA_DEFS = -DDILITHIUM_MODE=3 -Drandombytes=zmldsa_randombytes
MLDSA_OBJS = zmldsa.o zfips202_mldsa.o $(patsubst %,mldsa_%.o,$(MLDSA_SRCS))
zmldsa.o: ../../common/zmldsa.c
	$(CC) $(CFLAGS) $(MLDSA_DEFS) -c $< -o $@
zfips202_mldsa.o: ../../common/zfips202.c
	$(CC) $(CFLAGS) -DZFIPS202_MLDSA -c $< -o $@
mldsa_%.o: $(MLDSA)/%.c
	$(CC) $(CFLAGS) $(MLDSA_DEFS) -c $< -o $@

# SLH-DSA-SHA2-128s (FIPS 205): sw/common/zslhdsa.c over the vendored
# slhdsa-c in sw/ext/slhdsa (docs/slhdsa.md)
SLHDSA = ../../ext/slhdsa
SLHDSA_OBJS = zslhdsa.o zslhdsa_sw256.o slh_dsa.o slh_sha2.o slh_sha2_512.o
zslhdsa.o: ../../common/zslhdsa.c
	$(CC) $(CFLAGS) -c $< -o $@
zslhdsa_sw256.o: ../../common/zslhdsa_sw256.c
	$(CC) $(CFLAGS) -c $< -o $@
slh_%.o: $(SLHDSA)/slh_%.c
	$(CC) $(CFLAGS) -c $< -o $@
slh_sha2_512.o: $(SLHDSA)/sha2_512.c
	$(CC) $(CFLAGS) -c $< -o $@

z25519.o: ../../common/z25519.c
	$(CC) $(CFLAGS) -c $< -o $@

# sw/apps/web's ECDSA, as web builds it: the montmul block, and its
# register file when the bitstream has one.
ecdsa.o: ../web/ecdsa.c
	$(CC) $(CFLAGS) -DEC_HW -c $< -o $@

override CFLAGS += -I../../common -I$(MONO)

# The two measured software copies of SHA-256 stay software: since the
# SHA-256 block (rtl/sha256.v), zsha256.c uses it wherever it can, and
# these lines are the comparison with it. hwsha.o is the driver as
# every app now gets it, renamed hw_*.
zsha256.o: ../../common/zsha256.c
	$(CC) $(CFLAGS) -DZ_SHA256_NO_HW -c $< -o $@
hwsha.o: ../../common/zsha256.c
	$(CC) $(CFLAGS) -Dz_sha256_init=hw_z_sha256_init -Dz_sha256_update=hw_z_sha256_update \
		-Dz_sha256_final=hw_z_sha256_final -Dz_sha256=hw_z_sha256 -c $< -o $@

monocypher.o: $(MONO)/monocypher.c
	$(CC) $(CFLAGS) -c $< -o $@
monocypher-ed25519.o: $(MONO)/monocypher-ed25519.c
	$(CC) $(CFLAGS) -c $< -o $@

# The same sources again at -O2 (the later flag wins over app.mk's -Os),
# every global symbol then renamed o2_*: one binary measures both.
# The list comes from all three objects together, so the calls between
# them (monocypher-ed25519.c into monocypher.c) are renamed alike.
o2raw_mono.o: $(MONO)/monocypher.c
	$(CC) $(CFLAGS) -O2 -c $< -o $@
o2raw_ed.o: $(MONO)/monocypher-ed25519.c
	$(CC) $(CFLAGS) -O2 -c $< -o $@
o2raw_sha.o: ../../common/zsha256.c
	$(CC) $(CFLAGS) -O2 -DZ_SHA256_NO_HW -c $< -o $@
o2.syms: o2raw_mono.o o2raw_ed.o o2raw_sha.o
	$(PREFIX)nm -g --defined-only $^ | awk 'NF == 3 { print $$3 " o2_" $$3 }' | sort -u > $@
o2_mono.o: o2raw_mono.o o2.syms
	$(PREFIX)objcopy --redefine-syms=o2.syms $< $@
o2_ed.o: o2raw_ed.o o2.syms
	$(PREFIX)objcopy --redefine-syms=o2.syms $< $@
o2_sha.o: o2raw_sha.o o2.syms
	$(PREFIX)objcopy --redefine-syms=o2.syms $< $@

.PHONY: test
HOSTCC = cc -std=gnu99 -O1 -Wall -Wextra -I$(CURDIR)/../../common -I$(CURDIR)/$(MONO)
test:
	rm -rf /tmp/cb_host && mkdir -p /tmp/cb_host
	cd /tmp/cb_host && $(HOSTCC) -DKYBER_K=3 -DZ_APP_NAME='"cryptobench"' -c \
		$(CURDIR)/cryptobench.c $(CURDIR)/tests/host.c $(CURDIR)/../../common/zsha256.c \
		$(CURDIR)/$(MONO)/monocypher.c $(CURDIR)/$(MONO)/monocypher-ed25519.c $(CURDIR)/../web/ecdsa.c \
		$(CURDIR)/../../common/z25519.c $(CURDIR)/../../common/zmlkem.c \
		$(patsubst %,$(CURDIR)/$(MLKEM)/%.c,$(MLKEM_SRCS)) $(CURDIR)/../../common/zfips202.c $(CURDIR)/../../common/zkeccak.c \
		$(CURDIR)/../../common/zslhdsa.c $(CURDIR)/../../common/zslhdsa_sw256.c \
		$(CURDIR)/$(SLHDSA)/slh_dsa.c $(CURDIR)/$(SLHDSA)/slh_sha2.c $(CURDIR)/$(SLHDSA)/sha2_512.c
	mkdir -p /tmp/cb_host/k4 /tmp/cb_host/dil
	cd /tmp/cb_host/k4 && $(HOSTCC) -DKYBER_K=4 -c $(CURDIR)/../../common/zmlkem1024.c $(patsubst %,$(CURDIR)/$(MLKEM)/%.c,$(MLKEM_SRCS)) \
		&& for f in *.o; do mv $$f k4_$$f; done
	cd /tmp/cb_host/dil && $(HOSTCC) $(MLDSA_DEFS) -c $(CURDIR)/../../common/zmldsa.c $(patsubst %,$(CURDIR)/$(MLDSA)/%.c,$(MLDSA_SRCS)) \
		&& $(HOSTCC) -DZFIPS202_MLDSA -c $(CURDIR)/../../common/zfips202.c -o zfips202_mldsa.o
	cc -o /tmp/cryptobench_host /tmp/cb_host/*.o /tmp/cb_host/k4/*.o /tmp/cb_host/dil/*.o
	cd /tmp && /tmp/cryptobench_host

CLEAN_EXTRA = o2.syms o2raw_*.o

# 128KB: ML-DSA-65 signing alone puts ~80KB on the stack (the 6x5
# matrix and its vectors; docs/mldsa.md), and there is no stack guard.
# The card stores this file as cryptob; the loader reads this header,
# not that name.
APP_STACK = 128K

include ../../common/app.mk
