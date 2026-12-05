#ifndef HCITUN_H
#define HCITUN_H

/* The Bluetooth controller, for Zeitlos's `bt` (docs/bluetooth.md,
 * "The ESP32 as a controller"). Controller only: no Bluetooth host runs
 * here. HCI packets, H4-framed (a type byte, then the packet), cross
 * the ZNIC link as ZNIC_HCI frames, and bt on Zeitlos is the host, as it
 * is for a USB dongle. The ESP32 (ULX3S) is dual mode, Classic and LE;
 * the ESP32-C3 (Kabellos) is LE only. */

#include <stdint.h>

/* HCI_CAPS bits, in HELLO and HCI_STATE */
#define HCITUN_CAP_BREDR  0x01
#define HCITUN_CAP_LE     0x02

/* What this build can do: 0 when built without Bluetooth. */
uint8_t hcitun_caps(void);

/* ZNIC_HCI_CTL from Zeitlos: 1 start the controller (once; later
 * calls just answer), 0 stop forwarding. Returns the HCI_STATE status:
 * 0 running, else an esp_err_t's low byte. */
uint8_t hcitun_ctl(uint8_t on);

/* ZNIC_HCI from Zeitlos: an H4 packet for the controller. */
void hcitun_to_controller(const uint8_t *p, uint16_t n);

/* counters for the stat line */
void hcitun_stats(uint32_t *to_ctl, uint32_t *from_ctl, uint32_t *dropped);

#endif
