/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * The vendored SHA-256 compression, unmodified, as zslh_sw_compress():
 * the software path of zslhdsa.c's sha2_256_compress(). The file's
 * other functions are compiled under other names and dropped by the
 * linker; zslhdsa.c has its own (see there for why).
 */
#define sha2_256_compress   zslh_sw_compress
#define sha2_256_init       zslh_unused_256_init
#define sha2_224_init       zslh_unused_224_init
#define sha2_256_copy       zslh_unused_256_copy
#define sha2_256_update     zslh_unused_256_update
#define sha2_256_final_pad  zslh_unused_256_final_pad
#define sha2_256_final_len  zslh_unused_256_final_len
#define sha2_256            zslh_unused_256
#define sha2_224            zslh_unused_224
#include "../ext/slhdsa/sha2_256.c"
