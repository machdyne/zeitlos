#ifndef BT_RTLFW_H
#define BT_RTLFW_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Loading a Realtek Bluetooth controller's firmware (docs/bluetooth.md,
 * "Phase 1: Realtek"). A Realtek USB dongle -- the TP-Link UB500's
 * RTL8761BU among them -- starts from its ROM, and wants a patch from
 * Realtek's firmware file before it is a full controller.
 *
 * NOT clean-room, unlike the rest of bt. There is no specification for
 * this; it is written with FreeBSD's rtlbtfw (usr.sbin/bluetooth/
 * rtlbtfw, BSD-2-Clause, Adrian Chadd, Vladimir Kondratyev, Future Crew
 * LLC) as its reference -- the opcodes, the chip table, the file format
 * -- and rtlbtfw in turn credits Linux's btrtl. No code was copied; the
 * firmware itself is Realtek's, a binary nobody here can read anyway.
 *
 * Pure: the file is read through callbacks, so the host test runs it
 * against firmware files it makes up.
 */

#include <stdint.h>

#define RTLFW_FRAG          252     // bytes of firmware per download command
#define RTLFW_OP_READ_ROM   0xfc6d  // vendor: the ROM's version
#define RTLFW_OP_DOWNLOAD   0xfc20  // vendor: a piece of the patch

#define RTLFW_IC_CONFIG     0x01    // the config file must be there

// A chip, as Read Local Version shows it in ROM mode, and its files.
typedef struct {
    uint16_t lmp_sub, hci_rev;
    uint8_t  hci_ver;
    uint8_t  flags;                 // RTLFW_IC_*
    const char *name;               // "rtl8761bu": rtl8761bu_fw.bin, rtl8761bu_config.bin
} rtlfw_ic_t;

// The file, read where asked: file 0 the firmware, 1 the config.
typedef struct {
    void *up;
    int  (*size)(void *up, int file);                       // -1: not there
    int  (*read)(void *up, int file, uint32_t off, uint8_t *buf, int n);   // n read, or -1
} rtlfw_io_t;

// What rtlfw_prepare() made of the files.
typedef struct {
    rtlfw_io_t io;
    uint32_t patch_off;             // in the firmware file
    uint16_t patch_len;             // with the version in its last four bytes
    uint8_t  version[4];            // the file's firmware version, as it is in the file
    int32_t  config_len;            // 0 none
    uint32_t total;                 // bytes to send
    uint16_t frags;                 // download commands
    uint8_t  project;               // the project ID the file names
} rtlfw_t;

#define RTLFW_OK            0
#define RTLFW_E_NOFILE      -1      // the firmware file is not there
#define RTLFW_E_NOCONFIG    -2      // ...nor the config the chip needs
#define RTLFW_E_FORMAT      -3      // not a firmware file this reads
#define RTLFW_E_PROJECT     -4      // for another chip
#define RTLFW_E_NOPATCH     -5      // nothing in it for this ROM version
#define RTLFW_E_READ        -6

// Read Local Version's answer, in ROM mode, is a chip this knows (with
// Realtek's company identifier, 0x005d): its entry, or NULL.
const rtlfw_ic_t *rtlfw_ic(uint16_t manuf, uint16_t lmp_sub, uint16_t hci_rev, uint8_t hci_ver);

// The files checked and the patch for `rom` (0xfc6d's answer) found.
int rtlfw_prepare(rtlfw_t *f, const rtlfw_ic_t *ic, uint8_t rom, const rtlfw_io_t *io);

// Download command k (0 .. frags-1): its parameters -- the index byte,
// then the data -- into out (RTLFW_FRAG + 1); their length, or -1.
int rtlfw_fragment(const rtlfw_t *f, int k, uint8_t *out);

// For messages.
const char *rtlfw_error(int e);

#endif
