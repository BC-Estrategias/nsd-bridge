/* Pure parsing for the Ports catalog: no network, no console services, so it is unit-tested on the
 * host (agent/3ds/tests). The Nextcloud share's text files (ativo/inativo, sim/não, versao.txt)
 * are untrusted. */
#ifndef PORTPACK_H
#define PORTPACK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  char name[64];       /* e.g. "chrono-trigger-3ds.cia" */
  uint64_t size;
  uint8_t sha256[32];
  bool has_sha256;
} port_file_ref;

typedef struct {
  char version[16];        /* "0.2", from the "versao=" line */
  port_file_ref cia;       /* from the "cia=" line */
  port_file_ref p3dsx;     /* from the "3dsx=" line; size/has_sha256 are 0/false if absent */
  bool has_3dsx;
} port_version;

bool port_marker_active(const char *text);         /* true iff, after trimming trailing \r\n and spaces, text is exactly "ativo" */
bool port_extras_mandatory(const char *text);      /* true iff, after the same trim, text is exactly "sim" */
bool port_parse_versao(const char *text, port_version *out);  /* parses versao.txt; false on a malformed/missing cia= line */
bool port_hex32_to_bytes(const char *hex64, uint8_t out[32]); /* exactly 64 lowercase hex chars -> 32 bytes; false otherwise */

/* names[i] is a vX.Y folder name, valid[i] says its versao.txt parsed successfully; returns the
 * index of the highest-numbered valid one via tr_version_cmp, or -1 if none are valid. */
int port_pick_version_folder(const char *const *names, const bool *valid, int count);

/* A port with both a repositório.md and version folders (shouldn't happen, but the real catalog
 * has already drifted from spec once) always uses the GitHub source; the version folders are
 * ignored, never merged with it. */
bool port_prefers_github(bool has_repositorio_md, bool has_any_version_folder);

/* An empty stored_etag means "never successfully extracted", so always re-download. */
bool port_extras_up_to_date(const char *stored_etag, const char *fresh_etag);

#endif
