/* Host test of the AuroraOS release parser: cc -I source tests/aurora_manifest_test.c source/aurora_manifest.c -ljansson */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "aurora_manifest.h"

#define D64 "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789abcdef"

static void asset_json(char *buf, size_t cap, const char *name, const char *url, const char *digest, long size, int omit_url, int omit_size) {
  if (omit_url) {
    snprintf(buf, cap, "{\"name\":\"%s\",\"digest\":\"%s\",\"size\":%ld}", name, digest, size);
  } else if (omit_size) {
    snprintf(buf, cap, "{\"name\":\"%s\",\"browser_download_url\":\"%s\",\"digest\":\"%s\"}", name, url, digest);
  } else {
    snprintf(buf, cap, "{\"name\":\"%s\",\"browser_download_url\":\"%s\",\"digest\":\"%s\",\"size\":%ld}", name, url, digest, size);
  }
}

static void release_json(char *buf, size_t cap, const char *tag, const char *published_at, const char *prerelease, const char *assets_csv) {
  snprintf(buf, cap, "[{\"tag_name\":\"%s\",\"published_at\":\"%s\",\"prerelease\":%s,\"assets\":[%s]}]",
           tag, published_at, prerelease, assets_csv);
}

int main(void) {
  char j[2048], a0[300], a1[300], a2[300], assets[900], dg[100];
  aurora_release r, zero;

  memset(&zero, 0, sizeof zero);
  snprintf(dg, sizeof dg, "sha256:%s", D64);

  /* valid release, all three assets, prerelease true -> still accepted (differs from update_manifest.c) */
  asset_json(a0, sizeof a0, "assets.pak", "https://github.com/x/assets.pak", dg, 1518879, 0, 0);
  asset_json(a1, sizeof a1, "Aurora.firm", "https://github.com/x/Aurora.firm", dg, 84992, 0, 0);
  asset_json(a2, sizeof a2, "AURORAOS.BIN", "https://github.com/x/AURORAOS.BIN", dg, 842460, 0, 0);
  snprintf(assets, sizeof assets, "%s,%s,%s", a0, a1, a2);
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "true", assets);

  memset(&r, 0xAA, sizeof r);
  assert(aurora_parse_release(j, strlen(j), &r) == 1);
  assert(!strcmp(r.tag, "Beta-8-v0.1.7"));
  assert(!strcmp(r.published_at, "2026-12-05T00:00:00Z"));
  assert(!strcmp(r.files[AURORA_FILE_ASSETS].url, "https://github.com/x/assets.pak") && r.files[AURORA_FILE_ASSETS].size == 1518879);
  assert(!strcmp(r.files[AURORA_FILE_FIRM].url, "https://github.com/x/Aurora.firm") && r.files[AURORA_FILE_FIRM].size == 84992);
  assert(!strcmp(r.files[AURORA_FILE_BIN].url, "https://github.com/x/AURORAOS.BIN") && r.files[AURORA_FILE_BIN].size == 842460);
  assert(strlen(r.files[AURORA_FILE_ASSETS].sha256) == 64 && r.files[AURORA_FILE_ASSETS].sha256[0] == '0' && r.files[AURORA_FILE_ASSETS].sha256[26] == 'a'); /* upper-case digits lower-cased */

  /* prerelease:false is also fine either way -- this parser never filters on it */
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "false", assets);
  assert(aurora_parse_release(j, strlen(j), &r) == 1);

  /* one of the three required assets missing entirely */
  snprintf(assets, sizeof assets, "%s,%s", a0, a1); /* no AURORAOS.BIN */
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "true", assets);
  memset(&r, 0xAA, sizeof r);
  { int rc = aurora_parse_release(j, strlen(j), &r); assert(rc == 0 || rc == -1); }
  assert(memcmp(&r, &zero, sizeof r) == 0);

  /* malformed digest on one asset */
  asset_json(a2, sizeof a2, "AURORAOS.BIN", "https://github.com/x/AURORAOS.BIN", "sha256:zz", 842460, 0, 0);
  snprintf(assets, sizeof assets, "%s,%s,%s", a0, a1, a2);
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "true", assets);
  assert(aurora_parse_release(j, strlen(j), &r) == -1);

  /* missing browser_download_url */
  asset_json(a2, sizeof a2, "AURORAOS.BIN", NULL, dg, 842460, 1, 0);
  snprintf(assets, sizeof assets, "%s,%s,%s", a0, a1, a2);
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "true", assets);
  assert(aurora_parse_release(j, strlen(j), &r) == -1);

  /* missing size */
  asset_json(a2, sizeof a2, "AURORAOS.BIN", "https://github.com/x/AURORAOS.BIN", dg, 0, 0, 1);
  snprintf(assets, sizeof assets, "%s,%s,%s", a0, a1, a2);
  release_json(j, sizeof j, "Beta-8-v0.1.7", "2026-12-05T00:00:00Z", "true", assets);
  assert(aurora_parse_release(j, strlen(j), &r) == -1);

  /* empty array */
  assert(aurora_parse_release("[]", 2, &r) == 0);

  /* not-JSON, and a JSON object (not array) at the top level */
  assert(aurora_parse_release("not json", 8, &r) == -1);
  assert(aurora_parse_release("{\"tag_name\":\"x\"}", 17, &r) == -1);

  /* duplicate top-level keys inside the release object */
  {
    const char *dup = "[{\"tag_name\":\"v1\",\"tag_name\":\"v2\",\"assets\":[]}]";
    assert(aurora_parse_release(dup, strlen(dup), &r) == -1);
  }

  puts("aurora_manifest: all ok");
  return 0;
}
