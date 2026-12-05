/*
 * hcitun -- the ESP32's Bluetooth controller, tunnelled to Zeitlos.
 * See hcitun.h and docs/bluetooth.md, "The ESP32 as a controller".
 *
 * The controller is ESP-IDF's, used through its VHCI interface: H4
 * packets in (esp_vhci_host_send_packet), H4 packets out (the
 * notify_host_recv callback). Nothing of a Bluetooth host is here --
 * no pairing, no keys, no HID: Zeitlos's bt does all of that, for this
 * controller as for a USB dongle.
 *
 * Started only when Zeitlos asks (ZNIC_HCI_CTL), so a board nobody uses
 * Bluetooth on gives its radio time to WiFi alone. Once started it
 * stays: ESP-IDF cannot hand the controller's memory back.
 *
 * Out: the callback runs on the controller's own task, which must not
 * wait on the UART, so packets are copied into a ring buffer and the
 * `hci` task sends them -- unsolicited ZNIC_HCI frames, as ZNIC_INPUT
 * is: they are input, and a keystroke must not wait for a poll. A full
 * ring drops (and counts); Zeitlos's bt never lets that many commands
 * be outstanding, so only a flood of advertising reports could.
 *
 * In: Zeitlos's bt keeps to the controller's command credits and ACL
 * buffers, so the controller has room; VHCI may still say "not now"
 * for a moment, and the packet waits up to 100 ms for it.
 */

#include "hcitun.h"
#include "znic.h"
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_system.h"
#include <string.h>

#if CONFIG_BT_ENABLED

#include "esp_bt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"

static const char *TAG = "hci";

#define OUT_RING   8192

static RingbufHandle_t out_ring;
static SemaphoreHandle_t can_send;
static volatile int running, forwarding;
static uint32_t n_to_ctl, n_from_ctl, n_dropped;

uint8_t hcitun_caps(void)
{
#if CONFIG_IDF_TARGET_ESP32
	return HCITUN_CAP_BREDR | HCITUN_CAP_LE;
#else
	return HCITUN_CAP_LE;
#endif
}

static void host_send_available(void)
{
	if (can_send)
		xSemaphoreGive(can_send);
}

/* the controller's task: copy, never wait */
static int host_recv(uint8_t *data, uint16_t len)
{
	if (!forwarding || !len || len > ZNIC_MAX_PAYLOAD)
		return 0;
	if (xRingbufferSend(out_ring, data, len, 0) != pdTRUE)
		n_dropped++;
	return 0;
}

static const esp_vhci_host_callback_t vhci_cb = {
	.notify_host_send_available = host_send_available,
	.notify_host_recv = host_recv,
};

static void out_task(void *arg)
{
	(void)arg;
	for (;;) {
		size_t n;
		uint8_t *p = xRingbufferReceive(out_ring, &n, portMAX_DELAY);
		if (!p)
			continue;
		if (forwarding)
			znic_send(ZNIC_HCI, p, (uint16_t)n);
		n_from_ctl++;
		vRingbufferReturnItem(out_ring, p);
	}
}

uint8_t hcitun_ctl(uint8_t on)
{
	esp_err_t e;
	if (!on) {
		forwarding = 0;
		return 0;
	}
	if (running) {
		forwarding = 1;
		return 0;
	}
	if (!out_ring) {
		out_ring = xRingbufferCreate(OUT_RING, RINGBUF_TYPE_NOSPLIT);
		can_send = xSemaphoreCreateBinary();
		if (!out_ring || !can_send)
			return 0xff;
		xTaskCreate(out_task, "hci", 3072, NULL, 18, NULL);
	}
	esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
	if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE) {
		e = esp_bt_controller_init(&cfg);
		if (e != ESP_OK) {
			ESP_LOGE(TAG, "controller init: %s", esp_err_to_name(e));
			return (uint8_t)(e & 0xff) ? (uint8_t)(e & 0xff) : 0xfe;
		}
	}
	if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_INITED) {
#if CONFIG_IDF_TARGET_ESP32
		e = esp_bt_controller_enable(ESP_BT_MODE_BTDM);
#else
		e = esp_bt_controller_enable(ESP_BT_MODE_BLE);
#endif
		if (e != ESP_OK) {
			ESP_LOGE(TAG, "controller enable: %s", esp_err_to_name(e));
			return (uint8_t)(e & 0xff) ? (uint8_t)(e & 0xff) : 0xfe;
		}
	}
	e = esp_vhci_host_register_callback(&vhci_cb);
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "VHCI: %s", esp_err_to_name(e));
		return (uint8_t)(e & 0xff) ? (uint8_t)(e & 0xff) : 0xfe;
	}
	running = 1;
	forwarding = 1;
	ESP_LOGI(TAG, "controller up (%s), heap=%u", hcitun_caps() & HCITUN_CAP_BREDR ?
		"Classic and LE" : "LE", (unsigned)esp_get_free_heap_size());
	return 0;
}

void hcitun_to_controller(const uint8_t *p, uint16_t n)
{
	int waited = 0;
	if (!running || n < 2)
		return;
	while (!esp_vhci_host_check_send_available()) {
		if (waited >= 100) {
			n_dropped++;
			return;
		}
		xSemaphoreTake(can_send, pdMS_TO_TICKS(10));
		waited += 10;
	}
	/* VHCI takes a non-const pointer; it copies. */
	esp_vhci_host_send_packet((uint8_t *)p, n);
	n_to_ctl++;
}

void hcitun_stats(uint32_t *to_ctl, uint32_t *from_ctl, uint32_t *dropped)
{
	*to_ctl = n_to_ctl;
	*from_ctl = n_from_ctl;
	*dropped = n_dropped;
}

#else	/* built without Bluetooth */

uint8_t hcitun_caps(void) { return 0; }
uint8_t hcitun_ctl(uint8_t on) { (void)on; return 0xfd; }
void hcitun_to_controller(const uint8_t *p, uint16_t n) { (void)p; (void)n; }
void hcitun_stats(uint32_t *a, uint32_t *b, uint32_t *c) { *a = *b = *c = 0; }

#endif
