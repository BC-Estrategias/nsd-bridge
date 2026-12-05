/* AuroraOS install/update engine (3DS only): checks GitHub for the newest AuroraOS release and, on
 * request, downloads and verifies its three files before placing them on the SD card. Everything slow
 * runs on a worker thread so the bridge keeps answering and the screen keeps drawing. Mirrors updater.c's
 * shape; see aurora_manifest.h for the release parser this consumes. */
#ifndef AURORA_H
#define AURORA_H

#include <stdbool.h>

typedef enum { AUR_IDLE, AUR_CHECKING, AUR_READY, AUR_DOWNLOADING, AUR_VERIFYING, AUR_INSTALLING, AUR_DONE, AUR_ERROR } aur_state;

typedef struct {
  aur_state state;
  unsigned progress;            /* 0..100, current file */
  unsigned file_index;          /* which of the 3 files is active/just failed, 0..2 (AURORA_FILE_*) */
  unsigned revision;            /* bumps on every change, same convention as upd_status.revision */
  char latest_tag[32];
  char latest_published_at[32];
  char installed_tag[32];       /* empty if nothing installed by this feature yet */
  bool is_update;                /* installed_tag[0] && strcmp(installed_tag, latest_tag) != 0 */
  char message[64];             /* AUR_ERROR detail */
} aur_status;

void aurora_init(void);
void aurora_shutdown(void);
void aurora_check(void);        /* no-op while busy; looks up the latest release */
void aurora_install(void);      /* downloads+verifies+installs the 3 files found by the last check (no-op unless state is AUR_READY) */
void aurora_cancel(void);
void aurora_dismiss(void);      /* leaves AUR_DONE/AUR_ERROR back to AUR_READY (or AUR_IDLE if no release is cached) */
void aurora_get(aur_status *out);
bool aurora_busy(void);

#endif
