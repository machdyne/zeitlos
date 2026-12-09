#ifndef ZXZ_H
#define ZXZ_H
/*
 * Zeitlos -- reading a .xz file: XZ Embedded (sw/ext/xz) behind the app
 * file API, as zgz.h is for .gz. `xzcat` and `unxz` in posix use it; so
 * can any app.
 *
 *   static z_xz_t x;
 *   if (z_xz_open(&x, "/opt/ark/scrollr2.md.xz", Z_XZ_DICT_MAX) == 0) {
 *       int32_t n;
 *       while ((n = z_xz_read(&x, buf, sizeof(buf))) > 0) use(buf, n);
 *       if (n < 0) report(z_xz_strerror(n));
 *       z_xz_close(&x);
 *   }
 *
 * Memory. The decoder state is about 30 KB, and the dictionary is the
 * size the file was made with: `xz -6` 8 MB, `xz -9` 64 MB, `xz
 * --lzma2=preset=9e,dict=1MiB` 1 MB. Both come from malloc(), the
 * dictionary once the file's header says how big it must be. A file
 * whose dictionary is larger than `dict_max`, or than the free memory,
 * is refused with Z_XZ_E_MEMLIMIT / Z_XZ_E_MEM, never half-decoded. So
 * z_xz_close() must always be called: it frees both.
 *
 * Every block's check is verified -- CRC32, CRC64 or SHA-256, whichever
 * the file has -- and the index and footer at the end, so a corrupt or
 * cut-off file is reported, never returned as data. Concatenated .xz
 * streams (`cat a.xz b.xz`) read as one, as `xz -d` reads them. The BCJ
 * filters (for executables) are not built in: Z_XZ_E_OPTIONS.
 */
#include <stdint.h>
#include <stdbool.h>

#define Z_XZ_DICT_MAX     (64u << 20)   // xz -9's dictionary; malloc() decides the rest

#define Z_XZ_E_TRUNCATED  -10   // the file ended before the stream did
#define Z_XZ_E_READ       -11   // the file could not be read
#define Z_XZ_E_CORRUPT    -12   // bad data or a check that does not match
#define Z_XZ_E_FORMAT     -13   // not a .xz file
#define Z_XZ_E_OPTIONS    -14   // a filter or option this build does not have
#define Z_XZ_E_MEMLIMIT   -15   // its dictionary is larger than dict_max
#define Z_XZ_E_MEM        -16   // not enough free memory for its dictionary

struct xz_dec;

typedef struct {
	int handle;
	struct xz_dec *dec;
	uint8_t in[1024];
	uint32_t in_len, in_pos;
	bool eof;               // the file has nothing more
	int32_t rv;             // the last result: 0 reading, 1 done, < 0 an error
} z_xz_t;

// 0; -1 if the file cannot be opened, Z_XZ_E_MEM if the decoder cannot
// be allocated. dict_max: the largest dictionary to accept.
int z_xz_open(z_xz_t *x, const char *path, uint32_t dict_max);

// Up to n bytes: > 0 read; 0 the stream ended cleanly (checks, index
// and footer verified); < 0 Z_XZ_E_*. Bytes decoded before an error
// are returned first; the error comes on the next call.
int32_t z_xz_read(z_xz_t *x, void *buf, uint32_t n);

void z_xz_close(z_xz_t *x);
const char *z_xz_strerror(int32_t rv);

#endif
