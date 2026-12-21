/* Pure parsing for the Ports catalog: no network, no console services, so it is unit-tested on the
 * host (agent/3ds/tests). The Nextcloud share's info.md files are untrusted. */
#ifndef PORTPACK_H
#define PORTPACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool port_hex32_to_bytes(const char *hex64, uint8_t out[32]); /* exactly 64 lowercase hex chars -> 32 bytes; false otherwise */

/* An empty stored_etag means "never successfully extracted", so always re-download. */
bool port_extras_up_to_date(const char *stored_etag, const char *fresh_etag);

/* Looks up one "relpath\tetag\n" line in a loose-files extras sidecar (one line per file, built by
 * the syncing code, not by this parser). An exact match on relpath only - "musica/BGM_1" must not
 * match a stored "musica/BGM_11.ctm" line. False (and out_etag left empty) when rel isn't found. */
bool port_sidecar_get(const char *sidecar_text, const char *rel, char *out_etag, size_t cap);

/* "Liberação:" in info.md: PORT_RELEASE_TEST only shows with the shared hidden-games mode on
 * (the same L+Y toggle Translations uses), PORT_RELEASE_PUBLIC always shows, PORT_RELEASE_OFF
 * never shows at all - also the safe default when the field is missing or unreadable. */
typedef enum { PORT_RELEASE_TEST, PORT_RELEASE_PUBLIC, PORT_RELEASE_OFF } port_release;

typedef struct {
  char version[16];        /* "Versão:" - display only, no version comparison anymore */
  char team[48];           /* "Equipe:" */
  char folder[128];        /* "Pasta:" - the SD destination for the ROM and the extras zip, e.g. "/3ds/chrono-trigger-3ds" */
  char content_desc[160];  /* "Conteúdo:" - shown as the optional-extras description */
  bool has_extras;         /* "Arquivos:" opcional or sim (not não) */
  bool extras_mandatory;   /* "Arquivos:" sim (not opcional); meaningless when !has_extras */
  bool install_github;     /* "Instalação:" github (not cia) */
  char repo_url[300];      /* "Repositório:" - only meaningful when install_github */
  bool works_old3ds;       /* "3DS:" sim */
  bool works_new3ds;       /* "New 3DS:" sim */
  port_release release;    /* "Liberação:" */
} port_info;

/* Parses the checkbox-style info.md this catalog's games use: one "Key: value" line per field, a
 * tri/bi-option value written as "[x]optionA | []optionB" (brackets optionally backslash-escaped
 * the way some markdown editors save a hard line break, "x"/"X" marking the checked option, first
 * match wins if more than one is checked). Missing or unreadable fields keep the safest default
 * (no extras, neither console supported, release=OFF) so a broken info.md hides the port instead
 * of mis-installing it. Returns false only when "Equipe:" is entirely missing - unrecognizable as
 * an info.md at all. */
bool port_parse_info(const char *text, port_info *out);

#endif
