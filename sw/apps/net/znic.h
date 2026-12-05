#ifndef ZNIC_H
#define ZNIC_H

/*
 * ZNIC -- UART framing between Zeitlos (esp32link.c) and the ESP32
 * firmware (esp32/zeitlos-nic). See docs/esp32link.md.
 *
 *   0x7E 0x5A | ver:u8 | type:u8 | n:u16le | payload[n] | crc16-ccitt
 *
 * CRC is over ver..payload, init 0xFFFF, poly 0x1021, xorout 0.
 */

#include <stdint.h>

#define ZNIC_SYNC0        0x7E
#define ZNIC_SYNC1        0x5A
#define ZNIC_VER          1
#define ZNIC_MAX_PAYLOAD  1518

#define ZNIC_DATA      0x01
#define ZNIC_NOP       0x02
#define ZNIC_RX_POLL   0x03
#define ZNIC_HELLO     0x10
#define ZNIC_LINK      0x11
#define ZNIC_STA       0x20
#define ZNIC_STA_ACK   0x21
#define ZNIC_DATA_ACK  0x22
#define ZNIC_LOG       0x30	/* ESP32 -> Z: one ESP_LOG line (text) */
#define ZNIC_BURST     0x31	/* ESP32 -> Z: {n:u8}; exactly n framed
				   messages follow back to back. Sent only
				   when RX_POLL carried a credit >= 2. */
#define ZNIC_INPUT     0x32	/* browser -> ESP32 -> Z: {usage,mods,pressed}
				   one synthetic key event, net injects it */
#define ZNIC_MOUSE     0x33	/* browser -> ESP32 -> Z: {x_lo,x_hi,y_lo,y_hi,buttons}
				   buttons[2:0] = left/right/middle; bit 7 =
				   pointer left the visor (clear reg_vmouse) */
#define ZNIC_VIEWERS   0x34	/* ESP32 -> Z: {n:u8} WebSocket clients screend
				   has now. Sent when n changes and once a
				   second regardless (screend.c). */

#define ZNIC_HCI       0x35	/* both ways: one H4 HCI packet (type byte --
				   1 command, 2 ACL, 4 event -- then the packet).
				   ESP32 -> Z unsolicited, as INPUT; Z -> ESP32
				   unanswered. fw ver 3 (HELLO byte 8: caps) */
#define ZNIC_HCI_CTL   0x36	/* Z -> ESP32: {on:u8} start the controller / stop forwarding */
#define ZNIC_HCI_STATE 0x37	/* ESP32 -> Z: HCI_CTL's reply {status:u8, caps:u8} */
#define ZNIC_STA_OK    0

static inline uint16_t znic_crc16(const uint8_t *p, uint32_t n)
{
	uint16_t crc = 0xFFFF;
	while (n--) {
		crc ^= (uint16_t)(*p++) << 8;
		for (int i = 0; i < 8; i++)
			crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
			                     : (uint16_t)(crc << 1);
	}
	return crc;
}

#endif
