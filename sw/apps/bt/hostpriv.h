#ifndef BT_HOSTPRIV_H
#define BT_HOSTPRIV_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * Between host.c (connections, jobs, BR/EDR pairing, the HID host) and
 * le.c (LE: connecting, SMP, ATT, HID over GATT). Not for bt.c.
 */

#include "host.h"

// LE job steps, after host.h's J_*.
#define J_LE_WAIT   20      // the background scan to stop before connecting
#define J_SMP       21      // pairing, or encryption with the bond's key
#define J_GATT      22      // finding the HID service, or turning its reports on

// host.c
void hp_say(host_t *b, int kind, const char *s);
void hp_say_addr(host_t *b, int kind, const char *pre, const uint8_t *a, const char *post);
host_conn_t *hp_by_handle(host_t *b, uint16_t hd);
host_conn_t *hp_by_addr(host_t *b, const uint8_t *a);
host_conn_t *hp_conn_new(host_t *b, const uint8_t *a);
int  hp_job_is(const host_t *b, const uint8_t *a);
void hp_job_end(host_t *b, int ok, const char *why);
void hp_job_fail(host_t *b, const char *why);
void hp_retry_more(host_t *b);
void hp_hid_start(host_t *b, host_conn_t *c, const bt_bond_t *bd);
void hp_report(host_t *b, host_conn_t *c, const uint8_t *p, int n);
void hp_put16(uint8_t *p, uint16_t v);
void hp_random(host_t *b, uint8_t *out, int n);

// le.c
void le_init(host_t *b);
void le_down(host_t *b);
void le_event(host_t *b, const uint8_t *p, int n);           // LE Meta
void le_pdu(host_t *b, host_conn_t *c, const uint8_t *p, int n);   // a whole L2CAP PDU
void le_encrypted(host_t *b, host_conn_t *c, uint8_t st, uint8_t on);
void le_refused(host_t *b, uint16_t op, uint8_t st);         // a command of ours, refused
void le_conn_gone(host_t *b, host_conn_t *c);
void le_job_go(host_t *b);                                   // b->job set up: connect
void le_step(host_t *b);
void le_cancel(host_t *b);                                   // the job's connecting, stopped
int  le_leds(host_t *b, host_conn_t *c, const uint8_t *r, int n);   // an LED report out

#endif
