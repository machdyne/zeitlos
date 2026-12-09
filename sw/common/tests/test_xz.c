/*
 * Zeitlos -- host test for sw/common/zxz.c: reading a .xz file.
 *
 *   python3 sw/common/tests/gen_xz_corpus.py /tmp/xzc
 *   cc -std=gnu99 -I sw/common -I sw/ext/xz -DXZ_USE_CRC64 -DXZ_USE_SHA256 \
 *      -DXZ_DEC_CONCATENATED -o /tmp/t sw/common/tests/test_xz.c sw/common/zxz.c \
 *      sw/ext/xz/xz_crc32.c sw/ext/xz/xz_crc64.c sw/ext/xz/xz_sha256.c \
 *      sw/ext/xz/xz_dec_stream.c sw/ext/xz/xz_dec_lzma2.c \
 *      && /tmp/t /tmp/xzc
 *
 * The app file API (zfsapp.h) is played by host files. Checked: files
 * with each kind of check, and concatenated streams, read back exactly
 * at awkward buffer sizes; and every way a .xz can be bad is reported
 * rather than returned as data -- a flipped bit, a file cut short, a
 * file that is not .xz, a dictionary over the limit, a missing file.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "zxz.h"

/* -- zfsapp.h, on the host -- */
static FILE *files[8];
int fs_open_read(const char *p) {
	int i;
	for (i = 0; i < 8; i++) if (!files[i]) { if (!(files[i] = fopen(p, "rb"))) return -1; return i; }
	return -1;
}
int fs_read_chunk(int h, void *buf, int n) { return (int)fread(buf, 1, (size_t)n, files[h]); }
int fs_close_handle(int h) { fclose(files[h]); files[h] = 0; return 1; }

static int fails, checks;
static void ck(int c, const char *what) { checks++; if (!c) { fails++; printf("FAIL: %s\n", what); } }
static uint8_t got[1 << 20], want[1 << 20], xz[1 << 20];

static uint32_t slurp(const char *p, uint8_t *b, uint32_t cap) {
	FILE *f = fopen(p, "rb"); uint32_t n;
	if (!f) { printf("FAIL: cannot open %s\n", p); exit(2); }
	n = (uint32_t)fread(b, 1, cap, f); fclose(f); return n;
}

static void write_file(const char *p, const uint8_t *b, uint32_t n) {
	FILE *f = fopen(p, "wb"); fwrite(b, 1, n, f); fclose(f);
}

/* the whole file through z_xz_read, `chunk` bytes at a time: the last
 * result, and how many bytes came before it */
static int32_t read_all(const char *path, uint32_t chunk, uint32_t dict_max, uint32_t *n) {
	static z_xz_t x;
	int32_t r;
	*n = 0;
	if ((r = z_xz_open(&x, path, dict_max)) != 0) return r == -1 ? -99 : r;
	while ((r = z_xz_read(&x, got + *n, chunk)) > 0) *n += (uint32_t)r;
	z_xz_close(&x);
	return r;
}

int main(int argc, char **argv) {
	const char *dir = argc > 1 ? argv[1] : ".";
	static const uint32_t chunks[] = { 1, 7, 4096 };
	char a[256], msg[200];
	uint32_t wn, n, xn, i;
	int32_t r;

	snprintf(a, sizeof(a), "%s/data.raw", dir);
	wn = slurp(a, want, sizeof(want));
	for (const char *const *f = (const char *const[]){ "crc32.xz", "crc64.xz", "sha256.xz",
			"none.xz", "cat.xz", 0 }; *f; f++)
		for (i = 0; i < 3; i++) {
			if (chunks[i] == 1 && strcmp(*f, "crc64.xz")) continue;     /* 1 byte at a time: once */
			snprintf(a, sizeof(a), "%s/%s", dir, *f);
			r = read_all(a, chunks[i], Z_XZ_DICT_MAX, &n);
			snprintf(msg, sizeof(msg), "%s, %u bytes at a time: all of it, then a clean end (r=%d, n=%u)",
				*f, chunks[i], (int)r, n);
			ck(r == 0 && n == wn && !memcmp(got, want, wn), msg);
		}

	snprintf(a, sizeof(a), "%s/empty.xz", dir);
	r = read_all(a, 4096, Z_XZ_DICT_MAX, &n);
	ck(r == 0 && n == 0, "an empty file's .xz: nothing, and a clean end");

	snprintf(a, sizeof(a), "%s/big_dict.raw", dir);
	wn = slurp(a, want, sizeof(want));
	snprintf(a, sizeof(a), "%s/big_dict.xz", dir);
	r = read_all(a, 4096, Z_XZ_DICT_MAX, &n);
	ck(r == 0 && n == wn && !memcmp(got, want, wn), "xz -9 (a 64 MB dictionary): read whole");
	r = read_all(a, 4096, 1u << 20, &n);
	ck(r == Z_XZ_E_MEMLIMIT && n == 0, "xz -9 with a 1 MB limit: refused, nothing returned");

	snprintf(a, sizeof(a), "%s/crc64.xz", dir);
	xn = slurp(a, xz, sizeof(xz));

	/* a flipped bit in the compressed data */
	memcpy(got, xz, xn); got[xn / 2] ^= 0x10;
	write_file("/tmp/zxz_bad.xz", got, xn);
	r = read_all("/tmp/zxz_bad.xz", 4096, Z_XZ_DICT_MAX, &n);
	snprintf(msg, sizeof(msg), "a flipped bit: reported as corrupt (r=%d)", (int)r);
	ck(r == Z_XZ_E_CORRUPT, msg);

	/* cut short: in the data, and just before the footer */
	for (i = 0; i < 2; i++) {
		uint32_t cut = i ? xn - 3 : xn / 3;
		write_file("/tmp/zxz_cut.xz", xz, cut);
		r = read_all("/tmp/zxz_cut.xz", 4096, Z_XZ_DICT_MAX, &n);
		snprintf(msg, sizeof(msg), "cut at %u of %u bytes: reported, not a clean end (r=%d)", cut, xn, (int)r);
		ck(r == Z_XZ_E_TRUNCATED || r == Z_XZ_E_CORRUPT, msg);
	}

	/* not .xz at all */
	write_file("/tmp/zxz_text.xz", (const uint8_t *)"just some text, not xz\n", 23);
	r = read_all("/tmp/zxz_text.xz", 4096, Z_XZ_DICT_MAX, &n);
	ck(r == Z_XZ_E_FORMAT && n == 0, "a text file: not a .xz file");

	r = read_all("/tmp/zxz_no_such_file.xz", 4096, Z_XZ_DICT_MAX, &n);
	ck(r == -99, "a missing file: open fails");

	ck(!strcmp(z_xz_strerror(Z_XZ_E_MEM), "not enough memory for its dictionary"), "strerror");

	printf("test_xz: %d/%d passed\n", checks - fails, checks);
	return fails ? 1 : 0;
}
