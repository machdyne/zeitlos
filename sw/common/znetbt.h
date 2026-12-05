#ifndef ZNETBT_H
#define ZNETBT_H

/*
 * Zeitlos -- netx's Bluetooth link, for bt: an ESP32's controller with
 * the rings and info a USB dongle has (zusbbt.h). zbt.h has the
 * subjects; docs/bluetooth.md, "The ESP32 as a controller".
 */

#include <stdbool.h>
#include "zusbbt.h"

// What netx offers. False: no net0, or one that does not answer (flash
// net, or a net without the ESP32 link).
bool z_netbt_info(z_usbbt_info_t *info);

// Attach, with bt's ring (which must stay where it is): netx's ring,
// or NULL. netx starts the controller; info.usable says when it runs.
const volatile z_usbbt_srv_t *z_netbt_open(z_usbbt_cli_t *cli);

void z_netbt_close(void);

// bt's tx ring has packets.
void z_netbt_kick(void);

// net0 is still the one attached to.
bool z_netbt_alive(void);

#endif
