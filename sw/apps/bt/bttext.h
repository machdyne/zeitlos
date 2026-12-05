#ifndef BT_TEXT_H
#define BT_TEXT_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * What `bt info` and `bt scan` print, from what the HCI layer found.
 * Pure, so the host tests check the text itself.
 */

#include <stdint.h>
#include "hci.h"

typedef struct {
    char *buf;
    uint32_t cap, len;
} bt_text_t;

void bt_text_init(bt_text_t *t, char *buf, uint32_t cap);
void bt_text_add(bt_text_t *t, const char *fmt, ...);

// The dongle and its controller: `bt info`.
void bt_text_info(bt_text_t *t, const hci_t *h, uint16_t vid, uint16_t pid);

// A finished scan: `bt scan`.
void bt_text_scan(bt_text_t *t, const hci_t *h);

// "a4:c1:38:02:7d:5e" for a little-endian address.
void bt_text_addr(char out[18], const uint8_t *a);

// What a class of device or an appearance says the device is: "keyboard",
// "phone"; NULL if nothing useful.
const char *bt_text_cod(uint32_t cod);
const char *bt_text_appearance(uint16_t a);

#endif
