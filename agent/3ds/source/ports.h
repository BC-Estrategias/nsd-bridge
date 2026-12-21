/* Ports catalog (3DS game ports): a public, read-only Nextcloud WebDAV share, one folder per game.
 * A single info.md per game carries every field (team, which console families it supports, release
 * status, install source); the install source is either a GitHub release URL ("Instalação: github",
 * with a "Repositório:" line) or a single loose .cia file found in the folder ("Instalação: cia") -
 * never both. Optional extras content is either a loose .zip (downloaded whole, then extracted) or
 * an "extras" subfolder (synced file-by-file, no zip round-trip - the newer, faster format); either
 * one lands under the SD folder info.md's "Pasta:" line names. The actual .cia download and AM
 * install is delegated entirely to installer_enqueue_url() (installer.h); this module only scans
 * the catalog and decides what to show and what to install. */
#ifndef PORTS_H
#define PORTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  char name[96];          /* the game-folder name, shown as-is */
  bool hidden;            /* info.md's "Liberação:" was "teste" - only shown via the shared hidden-games mode */
  char team[48];          /* info.md's "Equipe:" */
  char version[16];       /* info.md's "Versão:" - display only, not used to pick anything */
  bool from_github;       /* true: info.md's "Instalação: github" source; false: a loose .cia in the game folder */
  char cia_url[600];      /* fully resolved URL to download the .cia from (Nextcloud: token embedded, path percent-encoded) */
  bool has_sha256;         /* always false for this catalog's current format; kept for a possible future hash field */
  uint8_t sha256[32];
  bool has_extras;        /* a loose .zip or an "extras" subfolder exists and info.md's "Arquivos:" isn't "não" */
  char extras_path[360];  /* WebDAV path to either "<game>/<name>.zip" or "<game>/extras" - told apart by a ".zip" suffix */
  bool extras_mandatory;  /* info.md's "Arquivos: sim" (not "opcional") */
  char extras_desc[160];  /* info.md's "Conteúdo:", one line */
  char extras_dest[128];  /* info.md's "Pasta:" - the SD folder the extras zip is extracted under, e.g. "/3ds/chrono-trigger-3ds" */
  char instr_path[320];   /* resolved WebDAV path to this port's instrução.md, fetched on demand */
} port_entry;

typedef enum { PRT_IDLE, PRT_LISTING, PRT_READY, PRT_ERROR } prt_state;
typedef enum { PRT_EXTRAS_NONE, PRT_EXTRAS_CHECKING, PRT_EXTRAS_DOWNLOADING, PRT_EXTRAS_EXTRACTING, PRT_EXTRAS_DONE, PRT_EXTRAS_ERROR } prt_extras_state;
typedef struct {
  prt_state state;
  unsigned revision;      /* bumps on every change: the UI redraws when it moves */
  int active_index;       /* port_at() index of the install in progress, -1 if none */
  prt_extras_state extras_state;
  uint64_t extras_done;   /* bytes of the extras zip downloaded so far; valid only while PRT_EXTRAS_DOWNLOADING */
  uint64_t extras_total;  /* the zip's Content-Length, 0 if the server didn't report one (no percentage then) */
} prt_status;

void port_init(void);
void port_shutdown(void);
void port_list(bool force);          /* scans the catalog; force re-scans even if already listed */
bool port_busy(void);
void port_get(prt_status *out);
int port_count(void);
const port_entry *port_at(int i);

/* Installs port_at(i)'s .cia via installer_enqueue_url(); include_extras is ignored when
 * extras_mandatory is true (always included) or has_extras is false. */
void port_install(int i, bool include_extras);
/* Fetches port_at(i)'s instrução.md on demand. True and *out filled on success. */
bool port_fetch_instructions(int i, char *out, size_t cap);

#endif
