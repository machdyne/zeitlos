#!/usr/bin/env python3
"""Print a `bt trace` file (/data/bt/trace.log, btsnoop, H4) as text.

    python3 tools/btsnoop.py trace.log            every packet, one line each
    python3 tools/btsnoop.py --hex trace.log      ...with their bytes

Wireshark opens the same file and decodes far more; this is for a quick
look without it, and for the docs' bring-up checklist
(docs/bluetooth.md, "Tracing"). The trace holds pairing keys and what
was typed: so does this output.
"""

import struct
import sys

EPOCH_1970 = 0x00dcddb30f2f8000

# Opcodes bt sends (sw/apps/bt/hci.h), and the vendor ones it uses.
OPS = {
    0x0401: "Inquiry", 0x0402: "Inquiry Cancel", 0x0405: "Create Connection",
    0x0406: "Disconnect", 0x0408: "Create Connection Cancel",
    0x0409: "Accept Connection", 0x040a: "Reject Connection",
    0x040b: "Link Key Reply", 0x040c: "Link Key Negative Reply",
    0x040d: "PIN Code Reply", 0x040e: "PIN Code Negative Reply",
    0x0411: "Authentication Requested", 0x0413: "Set Connection Encryption",
    0x0419: "Remote Name Request", 0x041a: "Remote Name Request Cancel",
    0x042b: "IO Capability Reply", 0x042c: "User Confirmation Reply",
    0x042d: "User Confirmation Negative Reply", 0x042f: "User Passkey Negative Reply",
    0x0434: "IO Capability Negative Reply", 0x080f: "Write Default Link Policy",
    0x0c01: "Set Event Mask", 0x0c03: "Reset", 0x0c13: "Write Local Name",
    0x0c14: "Read Local Name", 0x0c18: "Write Page Timeout", 0x0c1a: "Write Scan Enable",
    0x0c24: "Write Class of Device", 0x0c45: "Write Inquiry Mode",
    0x0c56: "Write Simple Pairing Mode", 0x1001: "Read Local Version",
    0x1002: "Read Local Commands", 0x1003: "Read Local Features",
    0x1005: "Read Buffer Size", 0x1009: "Read BD_ADDR",
    0x2001: "LE Set Event Mask", 0x2002: "LE Read Buffer Size",
    0x200b: "LE Set Scan Parameters", 0x200c: "LE Set Scan Enable",
    0x200d: "LE Create Connection", 0x200e: "LE Create Connection Cancel",
    0x2013: "LE Connection Update", 0x2019: "LE Start Encryption",
    0x2020: "LE Remote Conn Param Reply", 0x2025: "LE Read Local P-256 Key",
    0x2026: "LE Generate DHKey",
    0xfc20: "Realtek: download", 0xfc6d: "Realtek: read ROM version",
}

EVENTS = {
    0x01: "Inquiry Complete", 0x02: "Inquiry Result", 0x03: "Connection Complete",
    0x04: "Connection Request", 0x05: "Disconnection Complete",
    0x06: "Authentication Complete", 0x07: "Remote Name", 0x08: "Encryption Change",
    0x0e: "Command Complete", 0x0f: "Command Status", 0x10: "Hardware Error",
    0x13: "Number of Completed Packets", 0x16: "PIN Code Request",
    0x17: "Link Key Request", 0x18: "Link Key Notification",
    0x22: "Inquiry Result with RSSI", 0x2f: "Extended Inquiry Result",
    0x31: "IO Capability Request", 0x32: "IO Capability Response",
    0x33: "User Confirmation Request", 0x34: "User Passkey Request",
    0x36: "Simple Pairing Complete", 0x3b: "User Passkey Notification",
    0x3e: "LE Meta",
}

LE_SUB = {0x01: "Connection Complete", 0x02: "Advertising Report",
          0x03: "Connection Update Complete", 0x06: "Remote Conn Param Request",
          0x08: "P-256 Key Complete", 0x09: "DHKey Complete"}

SMP = {1: "Pairing Request", 2: "Pairing Response", 3: "Pairing Confirm",
       4: "Pairing Random", 5: "Pairing Failed", 6: "Encryption Information",
       7: "Central Identification", 8: "Identity Information",
       9: "Identity Address", 0x0a: "Signing Information", 0x0b: "Security Request",
       0x0c: "Public Key", 0x0d: "DHKey Check", 0x0e: "Keypress"}

ATT = {1: "Error", 2: "MTU Request", 3: "MTU Response", 4: "Find Information",
       5: "Find Information Response", 6: "Find By Type Value",
       7: "Find By Type Value Response", 8: "Read By Type", 9: "Read By Type Response",
       0x0a: "Read", 0x0b: "Read Response", 0x0c: "Read Blob", 0x0d: "Read Blob Response",
       0x12: "Write", 0x13: "Write Response", 0x1b: "Notification",
       0x1d: "Indication", 0x1e: "Confirmation", 0x52: "Write Command"}

L2SIG = {1: "Command Reject", 2: "Connection Request", 3: "Connection Response",
         4: "Configuration Request", 5: "Configuration Response",
         6: "Disconnection Request", 7: "Disconnection Response",
         8: "Echo Request", 9: "Echo Response", 0x0a: "Information Request",
         0x0b: "Information Response", 0x12: "Conn Param Update Request",
         0x13: "Conn Param Update Response"}


def describe(typ, p):
    if typ == 1 and len(p) >= 3:
        op = p[0] | p[1] << 8
        return "command  %-30s (0x%04x) %d bytes" % (OPS.get(op, "?"), op, p[2])
    if typ == 4 and len(p) >= 2:
        code = p[0]
        name = EVENTS.get(code, "?")
        extra = ""
        if code == 0x0e and len(p) >= 6:
            op = p[3] | p[4] << 8
            extra = "for %s, status 0x%02x" % (OPS.get(op, "0x%04x" % op), p[5])
        elif code == 0x0f and len(p) >= 6:
            op = p[4] | p[5] << 8
            extra = "for %s, status 0x%02x" % (OPS.get(op, "0x%04x" % op), p[2])
        elif code == 0x3e and len(p) >= 3:
            extra = LE_SUB.get(p[2], "subevent 0x%02x" % p[2])
        elif code in (0x03, 0x05, 0x06, 0x08, 0x36) and len(p) >= 3:
            extra = "status 0x%02x" % p[2]
        return "event    %-30s %s" % (name, extra)
    if typ == 2 and len(p) >= 8:
        handle = (p[0] | p[1] << 8) & 0x0fff
        pb = (p[1] >> 4) & 3
        if pb == 1:
            return "acl      handle 0x%03x continuation, %d bytes" % (handle, len(p) - 4)
        cid = p[6] | p[7] << 8
        d = p[8:]
        what = "cid 0x%04x" % cid
        if cid == 1 and d:
            what = "L2CAP " + L2SIG.get(d[0], "0x%02x" % d[0])
        elif cid == 5 and d:
            what = "LE signalling " + L2SIG.get(d[0], "0x%02x" % d[0])
        elif cid == 6 and d:
            what = "SMP " + SMP.get(d[0], "0x%02x" % d[0])
            if d[0] == 5 and len(d) > 1:
                what += " reason 0x%02x" % d[1]
        elif cid == 4 and d:
            what = "ATT " + ATT.get(d[0], "0x%02x" % d[0])
        elif d and d[0] in (0xa1, 0xa2):
            what = "HID %s report on cid 0x%04x" % ("input" if d[0] == 0xa1 else "output", cid)
        return "acl      handle 0x%03x  %s" % (handle, what)
    return "type %d, %d bytes" % (typ, len(p))


def read(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"btsnoop\0":
        raise SystemExit("%s: not a btsnoop file" % path)
    ver, link = struct.unpack(">II", data[8:16])
    if link != 1002:
        raise SystemExit("%s: datalink %d, expected 1002 (H4)" % (path, link))
    at = 16
    while at + 24 <= len(data):
        orig, incl, flags, drops, ts = struct.unpack(">IIIIQ", data[at:at + 24])
        pkt = data[at + 24:at + 24 + incl]
        at += 24 + incl
        if len(pkt) < incl or not pkt:
            break
        yield ts, flags, drops, pkt


def main(argv):
    hexdump = "--hex" in argv
    args = [a for a in argv if not a.startswith("--")]
    if not args:
        print(__doc__)
        return 2
    t0 = None
    n = 0
    for ts, flags, drops, pkt in read(args[0]):
        t0 = ts if t0 is None else t0
        n += 1
        line = "%9.3f %s %s" % ((ts - t0) / 1e6, "<" if flags & 1 else ">",
                                describe(pkt[0], pkt[1:]))
        print(line)
        if hexdump:
            print("            " + pkt.hex(" "))
    print("%d packets" % n)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
