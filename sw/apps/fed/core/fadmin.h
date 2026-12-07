#ifndef FADMIN_H
#define FADMIN_H
/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * fed's commands, on Linux and on Zeitlos alike (docs/fed.md,
 * "Commands"): this node's key line; a network's node list, edited
 * through the running fed; the publisher key; which publisher key to
 * trust; a list saved and loaded by hand.
 */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
	// One request to the running fed's local interface: its first reply
	// line into `line`; after "OK n", n bytes into `data` (if not NULL).
	// The data's length, or -1 if fed could not be reached.
	int (*request)(const char *req, const uint8_t *payload, int plen,
		char *line, int lcap, uint8_t *data, int dcap, void *ctx);
	// This node's seed -- made first if there is none. False: none, and
	// none could be made.
	bool (*seed)(uint8_t seed[32], void *ctx);
	bool slh;								// this platform signs with SLH-DSA (fkeys.h)
	// fed.cfg: read whole, NUL-terminated; written whole.
	bool (*read_cfg)(char *text, int cap, void *ctx);
	bool (*write_cfg)(const char *text, void *ctx);
	// A secret file in fed's directory, made new (never over one): false
	// if it is there already, or could not be written.
	bool (*write_secret)(const char *name, const char *text, void *ctx);
	// Any file, by path: its length read (-1: none); written whole.
	int (*read_file)(const char *path, uint8_t *buf, int cap, void *ctx);
	bool (*write_file)(const char *path, const uint8_t *buf, int n, void *ctx);
	// A line to show the user (no newline in it).
	void (*out)(const char *line, void *ctx);
	const char *private_key_where;			// told with `key`: where the secret lives
	const char *how_to_start;				// told when fed is not running
	const char *how_to_restart;				// ... and when it must read fed.cfg again
	void *ctx;
} fadmin_io_t;

bool fadmin_is_command(const char *word);
// argv[0] is the command. 0 done; 1 refused (said why); 2 used wrongly.
int fadmin(const fadmin_io_t *io, const char *network, int argc, char **argv);

#endif
