# Host tests for bt: the HCI layer and its text, and the host layer with
# everything under it (docs/bluetooth.md, "Testing").

default: test_hci test_host test_smpcrypto test_le test_rtl test_bttrace
CC ?= cc
CFLAGS = -std=gnu99 -Wall -Wextra -Wno-unused-parameter -O1 -g \
	-fsanitize=alignment,address,undefined -fno-sanitize-recover=all

test_hci: test_hci.c ../hci.c ../hci.h ../bttext.c ../bttext.h ../rtlfw.c ../../../common/zusbbt.h
	$(CC) $(CFLAGS) -o $@ test_hci.c ../hci.c ../bttext.c ../rtlfw.c
	./test_hci

HOST_SRC = ../host.c ../le.c ../smpcrypto.c ../hci.c ../l2cap.c ../sdp.c ../rdesc.c

HOST_H = ../host.h ../hostpriv.h ../hci.h ../l2cap.h ../sdp.h ../rdesc.h ../smpcrypto.h

test_smpcrypto: test_smpcrypto.c ../smpcrypto.c ../smpcrypto.h
	$(CC) $(CFLAGS) -o $@ test_smpcrypto.c ../smpcrypto.c
	./test_smpcrypto

test_bttrace: test_bttrace.c ../bttrace.c ../bttrace.h
	$(CC) $(CFLAGS) -o $@ test_bttrace.c ../bttrace.c
	./test_bttrace
	python3 ../../../../tools/btsnoop.py /tmp/test_bttrace.log | grep -q "4 packets"

test_rtl: test_rtl.c ../rtlfw.c ../rtlfw.h ../hci.c ../hci.h
	$(CC) $(CFLAGS) -o $@ test_rtl.c ../rtlfw.c ../hci.c
	./test_rtl

test_le: test_le.c $(HOST_SRC) $(HOST_H)
	$(CC) $(CFLAGS) -I../../../common -o $@ test_le.c $(HOST_SRC)
	./test_le

test_host: test_host.c $(HOST_SRC) $(HOST_H)
	$(CC) $(CFLAGS) -I../../../common -o $@ test_host.c $(HOST_SRC)
	./test_host

.PHONY: test_hci test_host test_smpcrypto test_le test_rtl test_bttrace
clean:
	rm -f test_hci test_host test_smpcrypto test_le test_rtl test_bttrace
