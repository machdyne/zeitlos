#ifndef BT_RDESC_H
#define BT_RDESC_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * A HID report descriptor, read for what a keyboard, a mouse or a
 * touchpad sends (docs/bluetooth.md, "Reports"), and their reports
 * read with it. Written from the Device Class Definition for HID 1.11
 * (6.2.2, the report descriptor) and the HID Usage Tables.
 *
 * Not a general HID parser: it keeps the fields bt uses and lets the
 * rest go by.
 *
 *   keyboard   modifiers (Keyboard page, 0xE0-0xE7, one bit each), the
 *              key array (an Input array on the Keyboard page), or a
 *              bitmap of keys (an "n-key rollover" keyboard)
 *   pointer    buttons 1-3, X, Y, the wheel -- relative
 *   consumer   volume up, down and mute, as array or bits
 *   LEDs       Num, Caps and Scroll Lock (an Output report)
 *
 * Pure: the host tests feed it descriptors and reports.
 */

#include <stdint.h>

#define RD_MAX_KEYS     14      // keys held at once, array and bitmap together

typedef struct {
    uint8_t  id;                // report ID, 0 if the device uses none
    uint8_t  size;              // bits; 0: the field is not there
    uint16_t bit;               // where it starts, from the report's data
    uint8_t  count;
    uint8_t  sign;              // logical minimum < 0
    uint16_t usage_min;         // arrays and bitmaps: the first usage
} rd_field_t;

typedef struct {
    // keyboard
    rd_field_t mod[8];          // E0..E7, one bit each
    rd_field_t keys;            // an array of usages
    rd_field_t keymap;          // a bitmap: bit n is usage_min + n
    // pointer
    rd_field_t btn[3];
    rd_field_t x, y, wheel;
    // consumer: up to six usages as bits, or an array
    rd_field_t cons_bit[6];
    uint16_t   cons_usage[6];
    rd_field_t cons_arr;
    // output: the LEDs
    rd_field_t led[3];          // Num, Caps, Scroll
    uint8_t    led_bytes;       // the output report's length, without its ID
    uint8_t    ids;             // reports carry an ID byte
    uint8_t    errors;          // items it could not read
} rd_t;

// Reads a descriptor. 0 if it holds a keyboard or a pointer, -1 if
// neither (or it is malformed).
int rd_parse(rd_t *d, const uint8_t *p, int n);

// The boot protocol's fixed reports, for a device whose descriptor is
// not known: keyboard (ID 1: modifiers, reserved, six keys), mouse
// (ID 2: buttons, X, Y), with IDs as a Bluetooth HID device sends them
// in boot mode.
void rd_boot(rd_t *d);

int rd_has_keyboard(const rd_t *d);
int rd_has_pointer(const rd_t *d);

// What one input report says. A report that does not carry a part
// leaves its has_ flag 0, and the state from earlier reports stands.
typedef struct {
    uint8_t has_keys, has_ptr, has_cons;
    uint8_t mods;
    uint8_t nkeys;
    uint8_t keys[RD_MAX_KEYS];  // usages held
    uint8_t rollover;           // the keyboard said "too many keys"
    uint8_t buttons;            // bit 0 left, 1 right, 2 middle
    int16_t dx, dy, wheel;
    uint8_t cons;               // Z_RD_CONS_* held
} rd_report_t;

#define RD_CONS_VOLUP   1
#define RD_CONS_VOLDOWN 2
#define RD_CONS_MUTE    4

// Reads one input report (its ID byte first, if the device uses IDs).
// 0, or -1 if it is not one this descriptor describes.
int rd_input(const rd_t *d, const uint8_t *p, int n, rd_report_t *out);

// The LED output report for `locks` (bit 0 Num, 1 Caps, 2 Scroll),
// its ID byte first if there is one. Its length, 0 if the device has
// no LEDs.
int rd_leds(const rd_t *d, uint8_t locks, uint8_t *out, int cap);

#endif
