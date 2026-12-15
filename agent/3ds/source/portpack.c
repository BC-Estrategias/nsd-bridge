#include "portpack.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trpack.h"

static void trim_trailing(char *s) {
  size_t l = strlen(s);
  while (l && (s[l - 1] == '\n' || s[l - 1] == '\r' || s[l - 1] == ' ')) s[--l] = '\0';
}

static bool trimmed_equals(const char *text, const char *expect) {
  char buf[32];
  if (strlen(text) >= sizeof buf) return false;
  snprintf(buf, sizeof buf, "%s", text);
  trim_trailing(buf);
  return !strcmp(buf, expect);
}

bool port_marker_active(const char *text) { return trimmed_equals(text, "ativo"); }
bool port_extras_mandatory(const char *text) { return trimmed_equals(text, "sim"); }

bool port_hex32_to_bytes(const char *hex64, uint8_t out[32]) {
  int i;
  if (strlen(hex64) != 64) return false;
  for (i = 0; i < 32; i++) {
    int hi = hex64[i * 2], lo = hex64[i * 2 + 1];
    if (!isxdigit((unsigned char)hi) || !isxdigit((unsigned char)lo)) return false;
    if (isupper((unsigned char)hi) || isupper((unsigned char)lo)) return false; /* lower-case hex only, matching the rest of this codebase */
    out[i] = (uint8_t)((isdigit(hi) ? hi - '0' : hi - 'a' + 10) << 4 | (isdigit(lo) ? lo - '0' : lo - 'a' + 10));
  }
  return true;
}

static bool parse_file_ref_line(const char *value, port_file_ref *out) {
  char name[64], hex[65];
  unsigned long long size;
  memset(out, 0, sizeof *out);
  if (sscanf(value, "%63s %llu %64s", name, &size, hex) != 3) return false;
  if (!port_hex32_to_bytes(hex, out->sha256)) return false;
  snprintf(out->name, sizeof out->name, "%s", name);
  out->size = (uint64_t)size;
  out->has_sha256 = true;
  return true;
}

bool port_parse_versao(const char *text, port_version *out) {
  char buf[600];
  char *line, *save = NULL;
  bool have_version = false, have_cia = false;
  memset(out, 0, sizeof *out);
  snprintf(buf, sizeof buf, "%s", text);
  for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    char tmp[600];
    char *eq;
    snprintf(tmp, sizeof tmp, "%s", line);
    trim_trailing(tmp);
    eq = strchr(tmp, '=');
    if (!eq) continue; /* unrecognized line: ignore, don't fail the whole parse */
    *eq = '\0';
    if (!strcmp(tmp, "versao")) {
      if (strlen(eq + 1) >= sizeof out->version) return false;
      snprintf(out->version, sizeof out->version, "%s", eq + 1);
      have_version = true;
    } else if (!strcmp(tmp, "cia")) {
      if (!parse_file_ref_line(eq + 1, &out->cia)) return false; /* cia= is mandatory and must be well-formed */
      have_cia = true;
    } else if (!strcmp(tmp, "3dsx")) {
      out->has_3dsx = parse_file_ref_line(eq + 1, &out->p3dsx);
      /* a malformed 3dsx= line just leaves has_3dsx false; it does not fail the whole parse */
    }
  }
  return have_version && have_cia;
}

int port_pick_version_folder(const char *const *names, const bool *valid, int count) {
  int best = -1, i;
  for (i = 0; i < count; i++) {
    if (!valid[i]) continue;
    if (best < 0 || tr_version_cmp(names[i], names[best]) > 0) best = i;
  }
  return best;
}

bool port_prefers_github(bool has_repositorio_md, bool has_any_version_folder) {
  (void)has_any_version_folder;
  return has_repositorio_md;
}

bool port_extras_up_to_date(const char *stored_etag, const char *fresh_etag) {
  return stored_etag[0] != '\0' && !strcmp(stored_etag, fresh_etag);
}
