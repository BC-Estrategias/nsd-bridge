#include "portpack.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

bool port_extras_up_to_date(const char *stored_etag, const char *fresh_etag) {
  return stored_etag[0] != '\0' && !strcmp(stored_etag, fresh_etag);
}

bool port_sidecar_get(const char *sidecar_text, const char *rel, char *out_etag, size_t cap) {
  size_t rlen = strlen(rel);
  const char *p = sidecar_text;
  out_etag[0] = '\0';
  while (*p) {
    const char *eol = strchr(p, '\n');
    size_t linelen = eol ? (size_t)(eol - p) : strlen(p);
    if (linelen > rlen && !strncmp(p, rel, rlen) && p[rlen] == '\t') {
      const char *v = p + rlen + 1;
      const char *end = eol ? eol : p + linelen;
      size_t vlen = (size_t)(end - v);
      if (vlen >= cap) vlen = cap - 1;
      memcpy(out_etag, v, vlen);
      out_etag[vlen] = '\0';
      return true;
    }
    p = eol ? eol + 1 : p + linelen;
  }
  return false;
}

/* Finds a line that starts with "key:" (byte-exact, case-sensitive - the catalog's own field
 * names) and copies its trimmed value into out. Trims leading spaces, and trailing spaces/\r (a
 * markdown hard line break leaves two trailing spaces). Returns false if the key's line isn't
 * found; out is left as an empty string either way it fails. */
static bool find_field(const char *text, const char *key, char *out, size_t cap) {
  size_t klen = strlen(key);
  const char *p = text;
  out[0] = '\0';
  while (*p) {
    const char *eol = strchr(p, '\n');
    size_t linelen = eol ? (size_t)(eol - p) : strlen(p);
    if (linelen > klen && !strncmp(p, key, klen) && p[klen] == ':') {
      const char *v = p + klen + 1;
      const char *end = eol ? eol : p + linelen;
      size_t vlen;
      while (v < end && *v == ' ') v++;
      while (end > v && (end[-1] == ' ' || end[-1] == '\r')) end--;
      vlen = (size_t)(end - v);
      if (vlen >= cap) vlen = cap - 1;
      memcpy(out, v, vlen);
      out[vlen] = '\0';
      return true;
    }
    p = eol ? eol + 1 : p + linelen;
  }
  return false;
}

/* One "|"-separated option segment, e.g. "[x]opcional" or "\[\]sim  " (brackets optionally
 * backslash-escaped): true iff it has 'x'/'X' directly between the two brackets. */
static bool option_checked(const char *seg, size_t len) {
  char buf[32];
  size_t i, n = 0;
  const char *p;
  for (i = 0; i < len && n + 1 < sizeof buf; i++)
    if (seg[i] != '\\') buf[n++] = seg[i];
  buf[n] = '\0';
  p = buf;
  while (*p == ' ') p++;
  return p[0] == '[' && (p[1] == 'x' || p[1] == 'X') && p[2] == ']';
}

/* 0-based index of the checked option among value's "|"-separated options, or -1 if none is
 * (or the field itself wasn't found, since find_field leaves value empty then). */
static int checked_index(const char *value) {
  const char *p = value;
  int idx = 0;
  while (*p) {
    const char *bar = strchr(p, '|');
    size_t seglen = bar ? (size_t)(bar - p) : strlen(p);
    if (option_checked(p, seglen)) return idx;
    p = bar ? bar + 1 : p + seglen;
    idx++;
  }
  return -1;
}

bool port_parse_info(const char *text, port_info *out) {
  char val[400];
  memset(out, 0, sizeof *out);
  out->release = PORT_RELEASE_OFF; /* safe default: an info.md we can't fully read never shows the port */
  if (!find_field(text, "Equipe", out->team, sizeof out->team)) return false; /* not recognizable as an info.md at all */
  find_field(text, "Vers\303\243o", out->version, sizeof out->version); /* "Versão" */
  find_field(text, "Pasta", out->folder, sizeof out->folder);
  find_field(text, "Conte\303\272do", out->content_desc, sizeof out->content_desc); /* "Conteúdo" */
  if (find_field(text, "Arquivos", val, sizeof val)) {
    int idx = checked_index(val); /* "opcional | sim | não" */
    out->has_extras = (idx == 0 || idx == 1);
    out->extras_mandatory = (idx == 1);
  }
  if (find_field(text, "Instala\303\247\303\243o", val, sizeof val)) { /* "Instalação" */
    out->install_github = (checked_index(val) == 1); /* "cia | github" */
  }
  find_field(text, "Reposit\303\263rio", out->repo_url, sizeof out->repo_url); /* "Repositório" */
  if (find_field(text, "3DS", val, sizeof val)) out->works_old3ds = (checked_index(val) == 0); /* "sim | não" */
  if (find_field(text, "New 3DS", val, sizeof val)) out->works_new3ds = (checked_index(val) == 0);
  if (find_field(text, "Libera\303\247\303\243o", val, sizeof val)) { /* "Liberação" */
    int idx = checked_index(val); /* "teste | sim | não" */
    out->release = idx == 0 ? PORT_RELEASE_TEST : idx == 1 ? PORT_RELEASE_PUBLIC : PORT_RELEASE_OFF;
  }
  return true;
}
