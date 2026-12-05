/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * What `bt info` and `bt scan` print. See bttext.h.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "bttext.h"
#include "rtlfw.h"

void bt_text_init(bt_text_t *t, char *buf, uint32_t cap)
{
    t->buf = buf;
    t->cap = cap;
    t->len = 0;
    if (cap) buf[0] = 0;
}

void bt_text_add(bt_text_t *t, const char *fmt, ...)
{
    va_list ap;
    int n;
    if (t->len + 1 >= t->cap) return;
    va_start(ap, fmt);
    n = vsnprintf(t->buf + t->len, t->cap - t->len, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    t->len += (uint32_t)n;
    if (t->len >= t->cap) t->len = t->cap - 1;
}

void bt_text_addr(char out[18], const uint8_t *a)
{
    static const char hex[] = "0123456789abcdef";
    int k;
    for (k = 0; k < 6; k++) {
        out[k * 3] = hex[a[5 - k] >> 4];
        out[k * 3 + 1] = hex[a[5 - k] & 15];
        out[k * 3 + 2] = k < 5 ? ':' : 0;
    }
}

// Class of device (Assigned Numbers, "Baseband"): the major class in
// bits 12-8, its minor in 7-2. Only what tells a person which entry is
// theirs.
const char *bt_text_cod(uint32_t cod)
{
    uint32_t major = (cod >> 8) & 0x1f, minor = (cod >> 2) & 0x3f;
    switch (major) {
    case 1: return "computer";
    case 2: return "phone";
    case 3: return "network";
    case 4: return "audio";
    case 5:
        // peripheral: bits 7-6 keyboard / pointing, 5-2 the kind
        switch (minor >> 4) {
        case 1: return "keyboard";
        case 2: return "mouse";
        case 3: return "keyboard+mouse";
        }
        switch (minor & 0x0f) {
        case 1: return "joystick";
        case 2: return "gamepad";
        case 3: return "remote";
        case 5: return "tablet";
        }
        return "peripheral";
    case 6: return "imaging";
    case 7: return "wearable";
    case 8: return "toy";
    case 9: return "health";
    }
    return NULL;
}

// GAP appearance (Assigned Numbers): category in bits 15-6.
const char *bt_text_appearance(uint16_t a)
{
    switch (a) {
    case 0x03c1: return "keyboard";
    case 0x03c2: return "mouse";
    case 0x03c3: return "joystick";
    case 0x03c4: return "gamepad";
    case 0x03c5: return "tablet";
    }
    switch (a >> 6) {
    case 0x001: return "phone";
    case 0x002: return "computer";
    case 0x003: return "watch";
    case 0x00f: return "HID";
    case 0x025: return "audio";
    }
    return NULL;
}

void bt_text_info(bt_text_t *t, const hci_t *h, uint16_t vid, uint16_t pid)
{
    const hci_info_t *in = &h->info;
    char a[18];
    const char *m;

    if (vid == 0x303a)        // netx's ESP32 (netbt.c): pid is its HCITUN_CAP_* bits
        bt_text_add(t, "controller  the ESP32 on the network link (%s)\n",
                    (pid & 1) ? "Classic and LE" : "LE only");
    else
        bt_text_add(t, "dongle      %04x:%04x\n", vid, pid);
    if (h->state == HCI_FAILED) {
        bt_text_add(t, "controller  does not answer (Reset failed)\n");
        return;
    }
    if (h->state != HCI_READY) {
        bt_text_add(t, "controller  starting\n");
        return;
    }
    if (in->got & HCI_GOT_VERSION) {
        m = hci_manufacturer(in->manuf);
        bt_text_add(t, "made by     %s (%u)\n", m ? m : "?", in->manuf);
        bt_text_add(t, "HCI         %s, revision %u (0x%04x)\n",
                    hci_version_name(in->hci_ver), in->hci_rev, in->hci_rev);
        bt_text_add(t, "LMP         %s, subversion %u (0x%04x)\n",
                    hci_version_name(in->lmp_ver), in->lmp_sub, in->lmp_sub);
    }
    if (in->got & HCI_GOT_BDADDR) {
        bt_text_addr(a, in->bdaddr);
        bt_text_add(t, "address     %s\n", a);
    }
    if (in->got & HCI_GOT_NAME) bt_text_add(t, "name        %s\n", in->name);
    if (in->fw == HCI_FW_LOADED)
        bt_text_add(t, "firmware    loaded from the card (ROM version %u)\n", in->fw_rom);
    else if (in->fw == HCI_FW_FAILED)
        bt_text_add(t, "firmware    the download failed: running from its ROM\n");
    else if (in->fw < 0)
        bt_text_add(t, "firmware    not loaded: %s -- running from its ROM\n", rtlfw_error(in->fw));
    bt_text_add(t, "modes       BR/EDR%s\n", in->le ? " and LE" : "");
    if (in->got & HCI_GOT_BUFSIZE)
        bt_text_add(t, "ACL buffers %u x %u bytes\n", in->acl_num, in->acl_len);
    if (in->le && in->le_acl_len)
        bt_text_add(t, "LE buffers  %u x %u bytes\n", in->le_acl_num, in->le_acl_len);
    if (in->got & HCI_GOT_FEATURES) {
        const uint8_t *f = in->features;
        bt_text_add(t, "features    %02x %02x %02x %02x %02x %02x %02x %02x\n",
                    f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
    }
    bt_text_add(t, "event mask  %s\n", in->event_mask_full ? "all" : "reduced");
    if (h->hw_error) bt_text_add(t, "hw error    0x%02x\n", h->hw_error);
    if (h->timeouts) bt_text_add(t, "timeouts    %lu\n", (unsigned long)h->timeouts);
}

void bt_text_scan(bt_text_t *t, const hci_t *h)
{
    const hci_scan_t *s = &h->scan;
    char a[18];
    int k;

    if (!s->n) {
        bt_text_add(t, "nothing found\n");
    } else {
        bt_text_add(t, "address            type   rssi  kind            name\n");
    }
    for (k = 0; k < s->n; k++) {
        const hci_dev_t *d = &s->dev[k];
        const char *kind = d->le ? bt_text_appearance(d->appearance) : bt_text_cod(d->cod);
        char rs[8];
        bt_text_addr(a, d->addr);
        if (d->rssi == 127) strcpy(rs, "-");
        else snprintf(rs, sizeof rs, "%d", d->rssi);
        bt_text_add(t, "%s  %-5s  %4s  %-14s  %s\n", a,
                    d->le ? (d->addr_type ? "LE-r" : "LE") : "BR",
                    rs, kind ? kind : "-", d->name[0] ? d->name : "");
    }
    if (s->lost) bt_text_add(t, "(%u more not kept)\n", s->lost);
    bt_text_add(t, "inquiry: %s, mode %u, %lu responses; LE scan: %s, %lu reports\n",
                s->inq_status ? "refused" : "ran", h->info.inq_mode,
                (unsigned long)s->inq_results,
                !h->info.le ? "no LE" : s->le_ok ? "ran" : "refused",
                (unsigned long)s->adv_reports);
}
