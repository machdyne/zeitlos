#ifndef NETBT_H
#define NETBT_H

/*
 * Zeitlos -- netx offers the ESP32's Bluetooth controller to bt
 * (docs/bluetooth.md, "The ESP32 as a controller"; zbt.h, the
 * Z_BT_LINK_* subjects). netx only: flash net has none of it.
 *
 * The rings are zusbbt.h's, as usbx serves a USB dongle with, so bt
 * runs either the same way. HCI packets cross the ZNIC link as
 * ZNIC_HCI frames (esp32link.c), H4-framed.
 */

#include <stdint.h>
#include "../../common/zeitlos.h"

// net's message loop: one of ours? Then netbt_msg() takes it.
int  netbt_is_msg(uint32_t subject);
void netbt_msg(const z_msg_t *m);

// net's loop, every time round: bt's packets to the ESP32, the ESP32's
// waiting ones into bt's rings, a client that died forgotten.
void netbt_poll(void);

// Ticks until netbt wants the loop again: 0 = no wish, 1 = now.
uint32_t netbt_idle_ticks(void);

// From esp32link.c's dispatch.
void netbt_hello(uint8_t fw, uint8_t caps);             // every HELLO
void netbt_state(const uint8_t *p, uint16_t n);         // ZNIC_HCI_STATE
void netbt_from_esp(const uint8_t *p, uint16_t n);      // ZNIC_HCI: H4

// Provided by esp32link.c.
void esp32link_hci_send(const uint8_t *h4, uint16_t n); // one ZNIC_HCI
void esp32link_hci_ctl(uint8_t on);                     // one ZNIC_HCI_CTL

#endif
