# sw/apps/bt -- Bluetooth (docs/bluetooth.md): the driver and its
# commands, one program. Build rules are shared: sw/common/app.mk.
#
# A card app: nothing of it is in flash. The USB side, the dongle's
# transport, is in `usb` (sw/apps/usb/usbh_bt.c, `make USBH_BT=1`).

APP = bt

# Integer-only printf; bt prints no 64-bit number.
ZFMT = 1
ZFMT_NO64 = 1

OBJS = zeitlos.o zobj.o zport.o zwin.o zgfx.o zfont_data.o zusbc.o \
	hci.o l2cap.o sdp.o rdesc.o host.o le.o smpcrypto.o rtlfw.o bttrace.o zfsapp.o zrng.o znetbt.o bttext.o bt.o

include ../../common/app.mk
