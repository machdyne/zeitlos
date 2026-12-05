/*
 * Zeitlos -- bt's side of netx's Bluetooth link (zbt.h, Z_BT_LINK_*;
 * docs/bluetooth.md, "The ESP32 as a controller"). The same five calls
 * as zusbc.c's z_usbbt_*, to net0 instead of usb0, with the same rings.
 */

#include <string.h>
#include "zeitlos.h"
#include "zsoc.h"
#include "zbt.h"
#include "znetbt.h"

static uint32_t link_pid;           // the net0 bt is attached to, 0 none
static uint32_t tag_next = 0x6e62;

// One request; the reply's blob is netx's ring, or NULL.
static const volatile z_usbbt_srv_t *ask(uint32_t subject, const void *data, uint32_t len)
{
    uint32_t pid, tag = ++tag_next;
    static z_blob_t b;
    z_obj_t o;
    z_msg_t m;
    const z_usbbt_srv_t *s;
    // Only netx has the link; flash net would print every request it
    // does not know on the console. netx registers "netx0" as well.
    if (!z_pid_lookup("netx0", &pid) || !z_pid_lookup("net0", &pid)) return NULL;
    memset(&o, 0, sizeof o);
    if (data) {
        b.data = (uint8_t *)data;
        b.len = len;
        o.type = Z_BLOB;
        o.val.ptr = &b;
    } else {
        o.type = Z_UINT32;
    }
    if (z_msg_new_send(pid, subject, tag, o) != Z_OK) return NULL;
    // An older net, or a net without the ESP32 link, never answers:
    // a second, then nothing.
    if (z_msg_recv_match(&m, Z_BT_LINK_REPLY, tag, Z_TICK_HZ) != Z_OK) return NULL;
    s = (const z_usbbt_srv_t *)z_blob_data(&m.obj);
    if (!s || z_blob_len(&m.obj) < sizeof *s) return NULL;
    return (const volatile z_usbbt_srv_t *)s;
}

bool z_netbt_info(z_usbbt_info_t *info)
{
    const volatile z_usbbt_srv_t *s = ask(Z_BT_LINK_INFO, NULL, 0);
    if (!s) return false;
    memcpy(info, (const void *)&s->info, sizeof *info);
    return true;
}

const volatile z_usbbt_srv_t *z_netbt_open(z_usbbt_cli_t *cli)
{
    const volatile z_usbbt_srv_t *s = ask(Z_BT_LINK_OPEN, cli, sizeof *cli);
    uint32_t pid;
    if (!s || s->result != 0) return NULL;
    if (z_pid_lookup("net0", &pid)) link_pid = pid;
    return s;
}

void z_netbt_close(void)
{
    if (link_pid) (void)ask(Z_BT_LINK_CLOSE, NULL, 0);
    link_pid = 0;
}

void z_netbt_kick(void)
{
    z_obj_t o;
    if (!link_pid) return;
    memset(&o, 0, sizeof o);
    o.type = Z_UINT32;
    (void)z_msg_new_send(link_pid, Z_BT_LINK_KICK, 0, o);
}

bool z_netbt_alive(void)
{
    uint32_t pid;
    return link_pid && z_pid_lookup("net0", &pid) && pid == link_pid;
}
