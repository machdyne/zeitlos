/*
 * Zeitlos -- reading a .xz file. See zxz.h.
 *
 * XZ Embedded's xz_dec_catrun() does the work; this is the file reading
 * around it and the mapping of its results to Z_XZ_E_*. Built with
 * XZ_USE_CRC64, XZ_USE_SHA256 and XZ_DEC_CONCATENATED (the app's
 * Makefile), so every check a .xz file can carry is verified.
 */
#include <stdint.h>
#include <stdbool.h>
#include "zfsapp.h"
#include "zxz.h"
#include "xz.h"

static bool crc_ready;

int z_xz_open(z_xz_t *x, const char *path, uint32_t dict_max) {
	if (!crc_ready) {
		xz_crc32_init();
		xz_crc64_init();
		crc_ready = true;
	}
	x->dec = NULL;
	x->handle = fs_open_read(path);
	if (x->handle < 0) return -1;
	// XZ_DYNALLOC: the dictionary is allocated once the header says how
	// big it is, and only if it is no more than dict_max.
	x->dec = xz_dec_init(XZ_DYNALLOC, dict_max);
	if (!x->dec) {
		fs_close_handle(x->handle);
		x->handle = -1;
		return Z_XZ_E_MEM;
	}
	x->in_len = x->in_pos = 0;
	x->eof = false;
	x->rv = 0;
	return 0;
}

static int32_t map(enum xz_ret r) {
	switch (r) {
	case XZ_STREAM_END:        return 1;
	case XZ_MEM_ERROR:         return Z_XZ_E_MEM;
	case XZ_MEMLIMIT_ERROR:    return Z_XZ_E_MEMLIMIT;
	case XZ_FORMAT_ERROR:      return Z_XZ_E_FORMAT;
	case XZ_OPTIONS_ERROR:     return Z_XZ_E_OPTIONS;
	case XZ_UNSUPPORTED_CHECK: return Z_XZ_E_OPTIONS;
	case XZ_BUF_ERROR:         return Z_XZ_E_TRUNCATED;
	default:                   return Z_XZ_E_CORRUPT;   // XZ_DATA_ERROR
	}
}

int32_t z_xz_read(z_xz_t *x, void *buf, uint32_t n) {

	struct xz_buf b;
	enum xz_ret r;

	if (x->rv == 1) return 0;
	if (x->rv < 0) return x->rv;

	b.out = (uint8_t *)buf;
	b.out_pos = 0;
	b.out_size = n;

	while (b.out_pos < b.out_size) {
		if (x->in_pos == x->in_len && !x->eof) {
			int got = fs_read_chunk(x->handle, x->in, (int)sizeof(x->in));
			if (got < 0) { x->rv = Z_XZ_E_READ; break; }
			if (got == 0) x->eof = true;
			x->in_len = (uint32_t)(got > 0 ? got : 0);
			x->in_pos = 0;
		}
		b.in = x->in;
		b.in_pos = x->in_pos;
		b.in_size = x->in_len;
		// finish = the file has nothing more: with concatenated streams
		// only that can say the last one has ended.
		r = xz_dec_catrun(x->dec, &b, x->eof && x->in_pos == x->in_len);
		x->in_pos = (uint32_t)b.in_pos;
		if (r == XZ_OK) continue;
		x->rv = map(r);
		break;
	}
	if (b.out_pos) return (int32_t)b.out_pos;
	return x->rv == 1 ? 0 : x->rv;
}

void z_xz_close(z_xz_t *x) {
	if (x->dec) xz_dec_end(x->dec);
	x->dec = NULL;
	if (x->handle >= 0) fs_close_handle(x->handle);
	x->handle = -1;
}

const char *z_xz_strerror(int32_t rv) {
	switch (rv) {
	case Z_XZ_E_TRUNCATED: return "truncated";
	case Z_XZ_E_READ:      return "read error";
	case Z_XZ_E_CORRUPT:   return "corrupt: bad data or a check that does not match";
	case Z_XZ_E_FORMAT:    return "not a .xz file";
	case Z_XZ_E_OPTIONS:   return "uses a filter or option this xz does not have";
	case Z_XZ_E_MEMLIMIT:  return "its dictionary is larger than this xz accepts";
	case Z_XZ_E_MEM:       return "not enough memory for its dictionary";
	}
	return "error";
}
