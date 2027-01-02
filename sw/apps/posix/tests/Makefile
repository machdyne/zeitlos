# posix shell tests, built with the HOST compiler.
CC ?= cc
CFLAGS ?= -O1 -g -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-int-to-pointer-cast -I.. -I../../../common \
	-I../../../ext/xz -DXZ_USE_CRC64 -DXZ_USE_SHA256 -DXZ_DEC_CONCATENATED

run: px_shell_test px_case_test px_main_test rx_fuzz
	@./run.sh
	@python3 rx_fuzz.py ./rx_fuzz 20000

# sed's regular expressions against Python's re (rx_fuzz.py)
rx_fuzz: rx_fuzz.c ../rx.c ../rx.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ rx_fuzz.c ../rx.c

GZ = ../../../common/zgz.c ../../../common/zinflate.c ../../../common/zfsutil.c
XZ = ../../../common/zxz.c $(addprefix ../../../ext/xz/,xz_crc32.c xz_crc64.c xz_sha256.c xz_dec_stream.c xz_dec_lzma2.c)
# unzip and tar: the formats library's archive code, as the device links it
ZF = ../../../common/formats/zf_core.c ../../../common/formats/zf_xml.c \
	../../../common/formats/zf_zip.c ../../../common/formats/zf_arch.c
SRC = host_fs.c ../sh.c ../vfs.c ../tools.c ../text.c ../rx.c ../tree.c ../job.c $(GZ) $(XZ) $(ZF) ../../../common/zwalk.c \
	../../../common/zco.c ../../../common/zrtc.c

px_shell_test: run_sh.c $(SRC) ../posix.h
	$(CC) $(CFLAGS) -DPX_HOST_TEST=1 -o $@ run_sh.c $(SRC)

px_case_test: run_cases.c $(SRC) ../posix.h
	$(CC) $(CFLAGS) -DPX_HOST_TEST=1 -o $@ run_cases.c $(SRC)

# The main loop (run_main.c includes ../main.c), with a fake kernel and
# terminals around it.
px_main_test: run_main.c ../main.c $(SRC) ../posix.h
	$(CC) $(CFLAGS) -DPX_HOST_TEST=1 -DPX_HOST_MAIN=1 -o $@ run_main.c ../tab.c $(SRC) ../../../common/zline.c

clean:
	rm -f px_shell_test px_case_test px_main_test rx_fuzz

.PHONY: run clean
