#ifndef BT_BTTRACE_H
#define BT_BTTRACE_H

/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * `bt trace`: every HCI packet between bt and the controller, in the
 * btsnoop format (datalink 1002, H4), which Wireshark opens as it is
 * (docs/bluetooth.md, "Tracing"). Pure: the bytes go out through a
 * callback, so the host test reads back what it wrote.
 *
 * What a trace holds is private: link keys and LTKs as they are made
 * and used, and every key typed on a Bluetooth keyboard while it runs.
 */

#include <stdint.h>

#define BTTRACE_BUF     2048

typedef struct {
    int  (*write)(void *up, const uint8_t *p, int n);  // n written, or -1
    void *up;
    uint8_t  on;
    uint8_t  full;                  // stopped at max
    uint32_t max;                   // bytes, then it stops
    uint32_t bytes;                 // written so far, header included
    uint32_t packets, dropped;
    int      n;
    uint8_t  buf[BTTRACE_BUF];
} bttrace_t;

// The file's header; on. t->write, t->up, t->max set first.
int  bttrace_start(bttrace_t *t);

// One packet: in = from the controller; type = H4 (1 command, 2 ACL,
// 4 event); usec = microseconds since 1970 (or since boot, without a
// clock: Wireshark's relative times are still right).
void bttrace_packet(bttrace_t *t, int in, uint8_t type, const uint8_t *p, int n,
                    uint64_t usec);

// What is buffered, out. 0, or -1 (and off) if the write failed.
int  bttrace_flush(bttrace_t *t);

#endif
