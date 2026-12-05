/* Finds the newest AuroraOS release and the three files it publishes. Pure logic: no network, no
 * console services, so it is unit-tested on the host (agent/3ds/tests). The release JSON comes from
 * the GitHub releases list endpoint and is untrusted. Every AuroraOS release is a GitHub prerelease;
 * that is normal for this project, not a reason to reject it (unlike update_manifest.c's self-updater). */
#ifndef AURORA_MANIFEST_H
#define AURORA_MANIFEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AURORA_REPOSITORY "TeamAuroraOS/AuroraOS"
#define AURORA_FILE_ASSETS 0   /* assets.pak  -> sdmc:/Aurora/assets.pak */
#define AURORA_FILE_FIRM   1   /* Aurora.firm -> sdmc:/luma/payloads/Aurora.firm */
#define AURORA_FILE_BIN    2   /* AURORAOS.BIN -> sdmc:/AURORAOS.BIN */

typedef struct {
  char url[256];
  char sha256[65];   /* lower-case hex */
  uint32_t size;
} aurora_file;

typedef struct {
  char tag[32];            /* e.g. "Beta-8-v0.1.7", opaque label, no version math */
  char published_at[32];   /* ISO 8601 string from GitHub, display only */
  aurora_file files[3];    /* indexed by AURORA_FILE_* */
} aurora_release;

/* Parses GET /repos/TeamAuroraOS/AuroraOS/releases?per_page=1 (a JSON array; entry 0 is used).
 * Does NOT filter on draft/prerelease (every AuroraOS release is a prerelease).
 * 1 = all three named assets found and valid, 0 = empty array / no usable release,
 * -1 = malformed response or a required asset missing/invalid. */
int aurora_parse_release(const char *json, size_t len, aurora_release *out);

#endif
