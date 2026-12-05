# sw/apps/usbx -- usbx, the USB driver with a Bluetooth dongle's
# transport (docs/bluetooth.md, "usbx"): sw/apps/usb's sources built
# with -DUSBX -DUSBH_BT, on the card. Flash usb is the same sources
# without them, and hands over to this when it is on the card.
#
# Built here, not in sw/apps/usb, so that its objects never mix with
# flash usb's: usb's sources are linked into this directory (the same
# depth, so their relative includes hold) and usb's own Makefile runs
# with USBX=1 USBH_BT=1. The links are made at each build and are not
# checked in. (As sw/apps/netx.)

.PHONY: all clean links

all: links
	$(MAKE) -f ../usb/Makefile USBX=1 USBH_BT=1

links:
	@for f in ../usb/*.c ../usb/*.h; do \
		b=$$(basename $$f); [ -e $$b ] || ln -s $$f $$b; \
	done

clean:
	-$(MAKE) -f ../usb/Makefile USBX=1 USBH_BT=1 clean
	find . -maxdepth 1 -type l -delete
