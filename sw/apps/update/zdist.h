#ifndef ZDIST_H
#define ZDIST_H

/*
 * zdist.h -- GENERATED from release/dist.cfg by release/lib/dist.py
 * (`make -C sw/apps/update dist`). Do not edit.
 *
 * The distribution `update` follows when zeitlos.cfg does not name
 * another (system.update.url, system.update.key): its name, where its
 * releases are, and the SLH-DSA public keys whose signatures it
 * accepts, "slh-dsa-sha2-128s:<hex>", separated by spaces.
 * docs/distribution.md.
 */

#define Z_DIST_NAME "Machdyne Zeitlos"
#define Z_DIST_URL  "http://zeitlos.machdyne.com/release/"
#define Z_DIST_KEYS "slh-dsa-sha2-128s:f38e4cf41cc56ebc8c3c7c024fb7cda35a9481a96808b32a1bea3c76c98b37c6 slh-dsa-sha2-128s:a1e8f8b06cb8385627fc566925493212b1fd4ca0664ffa554ace4b932fc05d14"

#endif
