/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * The line reader shared by test_zslhdsa.c and test_zmldsa.c: hex
 * fields, "-" for an empty one.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static size_t unhex(const char *s, uint8_t *out, size_t cap) {
	if (!strcmp(s, "-")) return 0;
	size_t n = strlen(s) / 2;
	if (n > cap) { printf("field too long\n"); exit(1); }
	for (size_t i = 0; i < n; i++) {
		unsigned v; sscanf(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v;
	}
	return n;
}

// Splits a line into at most 8 fields, in place.
static int fields(char *line, char *f[8]) {
	int n = 0;
	for (char *t = strtok(line, " \r\n"); t && n < 8; t = strtok(NULL, " \r\n")) f[n++] = t;
	return n;
}
