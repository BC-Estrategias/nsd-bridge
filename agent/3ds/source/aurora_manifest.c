#include "aurora_manifest.h"

#include <ctype.h>
#include <jansson.h>
#include <string.h>

static bool text(json_t *o, const char *key, char *dst, size_t cap) {
  json_t *v = json_object_get(o, key);
  if (!json_is_string(v) || json_string_length(v) >= cap || strlen(json_string_value(v)) != json_string_length(v)) return false;
  memcpy(dst, json_string_value(v), json_string_length(v) + 1);
  return true;
}

static int file_slot(const char *name) {
  if (!strcmp(name, "assets.pak")) return AURORA_FILE_ASSETS;
  if (!strcmp(name, "Aurora.firm")) return AURORA_FILE_FIRM;
  if (!strcmp(name, "AURORAOS.BIN")) return AURORA_FILE_BIN;
  return -1;
}

int aurora_parse_release(const char *data, size_t len, aurora_release *out) {
  json_error_t err;
  json_t *root, *rel, *assets, *a;
  char name[64], digest[80];
  bool found[3] = { false, false, false };
  size_t i;
  int j;

  memset(out, 0, sizeof *out);
  root = json_loadb(data, len, JSON_REJECT_DUPLICATES, &err);
  if (!root) return -1;
  if (!json_is_array(root)) { json_decref(root); return -1; }
  if (json_array_size(root) == 0) { json_decref(root); return 0; }
  rel = json_array_get(root, 0);
  if (!json_is_object(rel) || !text(rel, "tag_name", out->tag, sizeof out->tag)) {
    json_decref(root); memset(out, 0, sizeof *out); return -1;
  }
  text(rel, "published_at", out->published_at, sizeof out->published_at); /* display-only; absence isn't fatal */
  assets = json_object_get(rel, "assets");
  if (!json_is_array(assets)) { json_decref(root); memset(out, 0, sizeof *out); return -1; }

  json_array_foreach(assets, i, a) {
    int slot;
    json_t *size;
    if (!json_is_object(a) || !text(a, "name", name, sizeof name)) continue;
    slot = file_slot(name);
    if (slot < 0 || found[slot]) continue;
    if (!text(a, "browser_download_url", out->files[slot].url, sizeof out->files[slot].url) ||
        !text(a, "digest", digest, sizeof digest) || strlen(digest) != 71 || strncmp(digest, "sha256:", 7) != 0) {
      json_decref(root); memset(out, 0, sizeof *out); return -1;
    }
    for (j = 7; j < 71; j++)
      if (!isxdigit((unsigned char)digest[j])) break;
    if (j != 71) { json_decref(root); memset(out, 0, sizeof *out); return -1; }
    size = json_object_get(a, "size");
    if (!json_is_integer(size)) { json_decref(root); memset(out, 0, sizeof *out); return -1; }
    for (j = 0; j < 64; j++) out->files[slot].sha256[j] = (char)tolower((unsigned char)digest[j + 7]);
    out->files[slot].size = (uint32_t)json_integer_value(size);
    found[slot] = true;
  }
  json_decref(root);
  if (!found[0] || !found[1] || !found[2]) { memset(out, 0, sizeof *out); return 0; }
  return 1;
}
