/* Ports catalog (3DS game ports): a public, read-only Nextcloud WebDAV share, one folder per game.
 * Each port is installed either from a GitHub release URL (repositório.md) or from versioned
 * Nextcloud folders (vX.Y/versao.txt) - never both. The actual .cia download, SHA-256 check and AM
 * install is delegated entirely to installer_enqueue_url() (installer.h); this module only scans
 * the catalog and decides what to show and what to install. */
#ifndef PORTS_H
#define PORTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  char name[96];          /* visible game-folder name (X-stripped if it was hidden) */
  bool hidden;            /* the raw folder name started with X */
  char team[48];          /* equipe.md, one line */
  char version[16];       /* chosen version: versao.txt's version, or "latest" for a GitHub source */
  bool from_github;       /* true: repositório.md source; false: Nextcloud vX.Y source */
  char cia_url[600];      /* fully resolved URL to download the .cia from (Nextcloud: token embedded, path percent-encoded) */
  bool has_sha256;
  uint8_t sha256[32];
  bool has_extras;        /* "arquivos extras/pacote.zip" exists for this port */
  char extras_path[360];  /* this port's "<game>/arquivos extras/pacote.zip" WebDAV path */
  bool extras_mandatory;  /* arquivos extras/obrigatorio.md == "sim" */
  char extras_desc[160];  /* arquivos extras/pacote.md, one line */
  char instr_path[320];   /* resolved WebDAV path to this port's instrução.md, fetched on demand */
} port_entry;

typedef enum { PRT_IDLE, PRT_LISTING, PRT_READY, PRT_ERROR } prt_state;
typedef enum { PRT_EXTRAS_NONE, PRT_EXTRAS_CHECKING, PRT_EXTRAS_DOWNLOADING, PRT_EXTRAS_EXTRACTING, PRT_EXTRAS_DONE, PRT_EXTRAS_ERROR } prt_extras_state;
typedef struct {
  prt_state state;
  unsigned revision;      /* bumps on every change: the UI redraws when it moves */
  int active_index;       /* port_at() index of the install in progress, -1 if none */
  prt_extras_state extras_state;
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
