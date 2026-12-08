# sw/apps/fed -- zfed. docs/fed.md.
#
#   make            the Zeitlos app (build rules: sw/common/app.mk)
#   make linux      the Linux daemon, ./fed-linux
#   make test       host tests: objects, keys and signatures, the handshake
#                   and sealed letters against an independent Python
#                   implementation (tests/fed_ref.py, gen_*.py: `cryptography`,
#                   dilithium-py, kyber-py), the store, sessions, the node,
#                   node lists, the radio link -- and zeitlos/fed.c against a
#                   scripted kernel and a real Linux fed
#   make live       two Linux daemons over TCP, and a third joining

APP = fed
APP_LISTING = 0

# The core, the Zeitlos platform, Monocypher (Ed25519, XChaCha20-Poly1305),
# and the post-quantum set (docs/fed.md, "Algorithms"), each built with
# its own defines: ML-KEM-1024, ML-DSA-65, SLH-DSA-SHA2-128s.
SRC_DIRS = core zeitlos ../../ext/monocypher
OBJS = zeitlos.o zobj.o zport.o zwin.o zgfx.o zfont_data.o zcfg.o zfsapp.o zrng.o zsha256.o zjson.o z25519.o \
	monocypher.o monocypher-ed25519.o $(PQ_OBJS) \
	fobj.o fsig.o fkeys.o fstore.o fsess.o fnet.o fmail.o fradio.o fnode.o fadmin.o zplat_zeitlos.o fed.o
override CFLAGS += -I../../common -Icore

COMMON = ../../common
MONO = ../../ext/monocypher
MLKEM = ../../ext/mlkem
MLDSA = ../../ext/mldsa
SLHDSA = ../../ext/slhdsa
MLKEM_SRCS = kem indcpa polyvec poly ntt cbd reduce verify symmetric-shake
MLDSA_SRCS = sign packing polyvec poly ntt reduce rounding symmetric-shake
MLDSA_DEFS = -DDILITHIUM_MODE=3 -Drandombytes=zmldsa_randombytes

# -- the post-quantum set, for the board (as sw/apps/cryptobench builds it) --
PQ_OBJS = zmlkem1024.o $(patsubst %,mlkem1024_%.o,$(MLKEM_SRCS)) zfips202.o zkeccak.o \
	zmldsa.o zfips202_mldsa.o $(patsubst %,mldsa_%.o,$(MLDSA_SRCS)) \
	zslhdsa.o zslhdsa_sw256.o slh_dsa.o slh_sha2.o slh_sha2_512.o
zmlkem1024.o: $(COMMON)/zmlkem1024.c $(COMMON)/zmlkem.c
	$(CC) $(CFLAGS) -DKYBER_K=4 -c $< -o $@
mlkem1024_%.o: $(MLKEM)/%.c
	$(CC) $(CFLAGS) -DKYBER_K=4 -c $< -o $@
zfips202.o: $(COMMON)/zfips202.c
	$(CC) $(CFLAGS) -DKYBER_K=4 -c $< -o $@
zkeccak.o: $(COMMON)/zkeccak.c
	$(CC) $(CFLAGS) -c $< -o $@
zmldsa.o: $(COMMON)/zmldsa.c
	$(CC) $(CFLAGS) $(MLDSA_DEFS) -c $< -o $@
zfips202_mldsa.o: $(COMMON)/zfips202.c
	$(CC) $(CFLAGS) -DZFIPS202_MLDSA -c $< -o $@
mldsa_%.o: $(MLDSA)/%.c
	$(CC) $(CFLAGS) $(MLDSA_DEFS) -c $< -o $@
zslhdsa.o: $(COMMON)/zslhdsa.c
	$(CC) $(CFLAGS) -c $< -o $@
zslhdsa_sw256.o: $(COMMON)/zslhdsa_sw256.c
	$(CC) $(CFLAGS) -c $< -o $@
slh_%.o: $(SLHDSA)/slh_%.c
	$(CC) $(CFLAGS) -c $< -o $@
slh_sha2_512.o: $(SLHDSA)/sha2_512.c
	$(CC) $(CFLAGS) -c $< -o $@

# -- the same, for the host: objects in $(HB), linked into every test --
HB = /tmp/fedhost
HOST_PQ = $(HB)/zmlkem1024.o $(patsubst %,$(HB)/mlkem1024_%.o,$(MLKEM_SRCS)) $(HB)/zfips202.o $(HB)/zkeccak.o \
	$(HB)/zmldsa.o $(HB)/zfips202_mldsa.o $(patsubst %,$(HB)/mldsa_%.o,$(MLDSA_SRCS)) \
	$(HB)/zslhdsa.o $(HB)/zslhdsa_sw256.o $(HB)/slh_dsa.o $(HB)/slh_sha2.o $(HB)/slh_sha2_512.o
HCC = cc -std=c99 -O2 -c
.PHONY: hostpq
hostpq: $(HOST_PQ)
$(HB):
	mkdir -p $(HB)
$(HB)/zmlkem1024.o: $(COMMON)/zmlkem1024.c $(COMMON)/zmlkem.c | $(HB)
	$(HCC) -DKYBER_K=4 $< -o $@
$(HB)/mlkem1024_%.o: $(MLKEM)/%.c | $(HB)
	$(HCC) -DKYBER_K=4 $< -o $@
$(HB)/zfips202.o: $(COMMON)/zfips202.c | $(HB)
	$(HCC) -DKYBER_K=4 $< -o $@
$(HB)/zkeccak.o: $(COMMON)/zkeccak.c | $(HB)
	$(HCC) $< -o $@
$(HB)/zmldsa.o: $(COMMON)/zmldsa.c | $(HB)
	$(HCC) $(MLDSA_DEFS) $< -o $@
$(HB)/zfips202_mldsa.o: $(COMMON)/zfips202.c | $(HB)
	$(HCC) -DZFIPS202_MLDSA $< -o $@
$(HB)/mldsa_%.o: $(MLDSA)/%.c | $(HB)
	$(HCC) $(MLDSA_DEFS) $< -o $@
$(HB)/zslhdsa.o: $(COMMON)/zslhdsa.c | $(HB)
	$(HCC) $< -o $@
$(HB)/zslhdsa_sw256.o: $(COMMON)/zslhdsa_sw256.c | $(HB)
	$(HCC) $< -o $@
$(HB)/slh_%.o: $(SLHDSA)/slh_%.c | $(HB)
	$(HCC) $< -o $@
$(HB)/slh_sha2_512.o: $(SLHDSA)/sha2_512.c | $(HB)
	$(HCC) $< -o $@

HOST_SRC = core/fobj.c core/fsig.c core/fkeys.c core/fstore.c core/fsess.c core/fnet.c core/fmail.c core/fradio.c \
	$(COMMON)/zplat_posix.c $(COMMON)/zjson.c $(COMMON)/zsha256.c $(COMMON)/z25519.c \
	$(MONO)/monocypher.c $(MONO)/monocypher-ed25519.c $(HOST_PQ)
TCC = cc -std=c99 -g -Wall -Wextra -fsanitize=address,undefined -I core -I $(COMMON)

.PHONY: test linux live

# fed on Linux: a daemon (linux/main.c). docs/fed.md.
linux: $(HOST_PQ)
	cc -std=gnu99 -O2 -Wall -Wextra -o fed-linux linux/main.c core/fnode.c core/fadmin.c $(HOST_SRC)

# Two daemons on this machine, over TCP, with local clients: tests/live_fed.py
live: linux
	python3 tests/live_fed.py ./fed-linux
	python3 tests/live_mail.py ./fed-linux
	python3 tests/live_cancel.py ./fed-linux
	python3 tests/live_profile.py ./fed-linux
	python3 tests/live_admin.py ./fed-linux
	python3 tests/live_join.py ./fed-linux
test: $(HOST_PQ)
	$(TCC) -o /tmp/test_fobj tests/test_fobj.c $(HOST_SRC)
	cd tests && /tmp/test_fobj
	$(TCC) -o /tmp/test_fkeys tests/test_fkeys.c $(HOST_SRC)
	cd tests && /tmp/test_fkeys
	$(TCC) -o /tmp/test_fstore tests/test_fstore.c $(HOST_SRC)
	/tmp/test_fstore
	$(TCC) -o /tmp/test_fsess tests/test_fsess.c $(HOST_SRC)
	/tmp/test_fsess
	$(TCC) -o /tmp/test_handshake tests/test_handshake.c $(HOST_SRC)
	/tmp/test_handshake
	$(TCC) -std=gnu99 -o /tmp/test_fnode tests/test_fnode.c core/fnode.c core/fadmin.c $(HOST_SRC)
	/tmp/test_fnode
	$(TCC) -o /tmp/test_fnet tests/test_fnet.c core/fnet.c $(COMMON)/zjson.c
	/tmp/test_fnet
	cc -std=c99 -O1 -Wall -I core -I $(COMMON) -o /tmp/test_fmail tests/test_fmail.c $(HOST_SRC)
	/tmp/test_fmail
	cc -std=gnu99 -O1 -Wall -Wextra -I core -I $(COMMON) -o /tmp/test_fradio tests/test_fradio.c $(HOST_SRC)
	/tmp/test_fradio
	$(MAKE) --no-print-directory linux
	cc -std=gnu99 -g -Wall -no-pie -I core -I $(COMMON) -o /tmp/test_zfed tests/test_zfed.c \
		core/fnode.c core/fadmin.c $(HOST_SRC) $(COMMON)/zport.c $(COMMON)/zobj.c $(COMMON)/zeitlos.c $(COMMON)/zcfg.c
	@/tmp/test_zfed ./fed-linux; r=$$?; if [ $$r -eq 77 ] && command -v qemu-x86_64 >/dev/null; then \
		qemu-x86_64 -B 0x100000000 /tmp/test_zfed ./fed-linux; r=$$?; fi; if [ $$r -eq 77 ]; then \
		echo "(zeitlos/fed.c's test needs vm.mmap_min_addr=0, or qemu-x86_64 -- skipped)"; elif [ $$r -ne 0 ]; then exit $$r; fi
	cc -std=gnu99 -g -Wall -no-pie -I core -I $(COMMON) -o /tmp/test_zadmin tests/test_zadmin.c \
		core/fnode.c core/fadmin.c $(HOST_SRC) $(COMMON)/zport.c $(COMMON)/zobj.c $(COMMON)/zeitlos.c $(COMMON)/zcfg.c
	@/tmp/test_zadmin ./fed-linux; r=$$?; if [ $$r -eq 77 ] && command -v qemu-x86_64 >/dev/null; then \
		qemu-x86_64 -B 0x100000000 /tmp/test_zadmin ./fed-linux; r=$$?; fi; if [ $$r -eq 77 ]; then \
		echo "(test_zadmin needs vm.mmap_min_addr=0, or qemu-x86_64 -- skipped)"; elif [ $$r -ne 0 ]; then exit $$r; fi
	cd tests && python3 check_fobj.py

CLEAN_EXTRA = fed-linux

# 128KB: signing with ML-DSA-65 goes ~80KB deep (docs/mldsa.md).
APP_STACK = 128K

include ../../common/app.mk
