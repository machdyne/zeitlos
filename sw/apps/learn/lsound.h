/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * learn -- a sound clip (docs/learn_format.md, "Sound"): a WAV file of
 * PCM, mono, as the course's tools make them -- unsigned 8-bit at
 * 16000 Hz, the samples zv's audio has (docs/zv.md), which the mixer
 * plays as they are (docs/audio.md). 16-bit is read too. Shared by the
 * platforms that play it (learn.c on Zeitlos; Linux and the web hand the
 * file to SDL); header-only.
 */

#ifndef LSOUND_H
#define LSOUND_H

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

typedef struct {
	const uint8_t	*data;		// the samples, as in the file
	uint32_t		len;		// bytes of them
	uint32_t		rate;		// Hz
	uint8_t			bits;		// 8 (unsigned) or 16 (signed, little-endian)
	uint8_t			channels;
} lsnd_wav_t;

static inline uint32_t lsnd_le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint16_t lsnd_le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

// Reads a WAV file in memory. False if it is not PCM of 8 or 16 bits.
static inline bool lsnd_wav(const uint8_t *b, long n, lsnd_wav_t *w) {
	memset(w, 0, sizeof *w);
	if (n < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return false;
	long at = 12;
	bool fmt = false;
	while (at + 8 <= n) {
		uint32_t sz = lsnd_le32(b + at + 4);
		const uint8_t *c = b + at + 8;
		if (!memcmp(b + at, "fmt ", 4) && sz >= 16 && at + 8 + 16 <= n) {
			if (lsnd_le16(c) != 1) return false;		// PCM only
			w->channels = (uint8_t)lsnd_le16(c + 2);
			w->rate = lsnd_le32(c + 4);
			w->bits = (uint8_t)lsnd_le16(c + 14);
			fmt = true;
		} else if (!memcmp(b + at, "data", 4) && fmt) {
			uint32_t len = sz;
			if (at + 8 + (long)len > n) len = (uint32_t)(n - at - 8);
			w->data = c;
			w->len = len;
			return (w->bits == 8 || w->bits == 16) && w->channels >= 1 && w->channels <= 2 && w->rate >= 4000 && w->rate <= 48000;
		}
		at += 8 + (long)sz + (sz & 1);
	}
	return false;
}

// The clip as signed 8-bit mono, in place (the mixer's 8-bit samples):
// returns how many samples. (16-bit: the high byte; stereo: the left.)
static inline uint32_t lsnd_to_s8(lsnd_wav_t *w, int8_t *out) {
	uint32_t step = (uint32_t)(w->bits / 8) * w->channels, n = w->len / step;
	for (uint32_t i = 0; i < n; i++) {
		const uint8_t *s = w->data + i * step;
		out[i] = w->bits == 8 ? (int8_t)(s[0] ^ 0x80) : (int8_t)s[1];
	}
	return n;
}

#endif
