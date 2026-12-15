# Ports install feature — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a third installable catalog, **Ports**, to NSD Bridge's main menu (right below Mods),
sourced from a public read-only Nextcloud share, each port installable either from a GitHub
release URL or from versioned Nextcloud folders, with the same X-prefix hidden-catalog convention
Translations already has, plus an optional "arquivos extras" add-on package.

**Architecture:** Two new 3DS-source files mirror the existing `trpack.c`/`translations.c` split:
`portpack.c`/`.h` is pure, host-testable parsing logic (version-folder comparison reuses
`tr_version_cmp` from `trpack.h` directly); `ports.c`/`.h` is the 3DS-only orchestration (WebDAV
scan, hardware/hidden filtering, install dispatch) with its own `ui_ports.c` screen mirroring
`ui_trans.c`. The actual `.cia` download, SHA-256 check and AM install is delegated entirely to
the already-existing `installer_enqueue_url()` (`installer.c`) — no new install engine.

**Tech Stack:** C (libctru, citro2d, libcurl via the project's own `http()`/`list_dir()` pattern),
plain-C host tests (`scripts/check.sh`), the project's existing WebDAV/HTTP conventions.

**Spec:** `docs/superpowers/specs/2026-12-15-ports-install-design.md`

## Global Constraints

- No SHA-256 (or any other integrity check) for GitHub-sourced (`repositório.md`) downloads —
  confirmed by the user, trust the HTTPS URL as given.
- `arquivos extras/pacote.zip` extraction follows the exact same path-safety rule as Translations'
  own zip handling: only paths under `3ds/` are written; any entry containing `..` is rejected.
- The hidden-port toggle (hold L + press Y) is **shared** with Translations — one flag/file
  (`tr_hidden_mode_get`/`_set`), not a second one for Ports.
- `arquivos extras/pacote.zip`'s "don't re-download if unchanged" check uses the file's HTTP
  **ETag** (captured from the response header, following `sources.c`'s existing `g_resp_etag`
  pattern) — not a published checksum file.
- New 3DS source files are auto-picked-up by the 3DS build (`agent/3ds/Makefile`'s `CFILES` is a
  wildcard over `agent/3ds/source/*.c`) — no Makefile edit needed for the 3DS build itself. Host
  tests are NOT auto-discovered: each new host-testable file needs its own explicit `cc` line
  added to `scripts/check.sh`, mirroring the existing `trpack_test` lines exactly.
- A port whose compatibility marker for the current console's family isn't exactly `ativo`
  (missing file, `inativo`, or any other content) is hidden from the list entirely — never shown
  disabled, never installable.
- `obrigatorio.md` content exactly `sim` (after trimming trailing whitespace/newline) means the
  extras install automatically; anything else — `não`, missing file, garbage — means the user is
  asked. The safe default on ambiguity is always "ask", never "auto-install".

## Review Focus

- A `versao.txt` whose `cia=` line's size or hex digest doesn't actually match the real file (typo,
  stale edit) — must be caught by `installer_enqueue_url`'s own SHA-256 check at confirm/download
  time (it already refuses silently-wrong installs), not silently accepted by Ports' own parsing.
- Two `vX.Y` folders where the higher one is malformed (missing `versao.txt`, or a `cia=` line
  with the wrong field count) — must fall back to the next-highest valid version, not crash or
  silently show nothing installable.
- A port folder with **both** `repositório.md` and a `vX.Y` folder present (shouldn't happen, but
  the real share has already drifted from spec once — see the stale `v0.1/versao.txt` dados= line
  found during design) — `repositório.md` must win, the `vX.Y` folders must be ignored, not merged
  or conflated.
- `arquivos extras/obrigatorio.md` containing `sim` with trailing whitespace, a capital `Sim`, or
  CRLF line endings — must still compare correctly after trimming (same trimming style already
  used elsewhere in this codebase, e.g. `load_cache()`'s trailing CR/LF strip in `translations.c`).
- Re-installing a port whose `arquivos extras/pacote.zip` ETag is unchanged, but where the local
  extraction was interrupted or never completed last time — must not skip an incomplete install
  just because the ETag matches; the "skip" marker is only trustworthy once written after a fully
  successful extraction (mirrors the `pacote.sha256`-after-success rule from the original design).

---

### Task 1: `portpack.c`/`portpack.h` — pure parsing logic

**Files:**
- Create: `agent/3ds/source/portpack.h`
- Create: `agent/3ds/source/portpack.c`
- Test: `agent/3ds/tests/portpack_test.c`
- Modify: `scripts/check.sh` (register the new host test)

**Interfaces:**
- Consumes: `tr_version_cmp(const char *a, const char *b)` from `trpack.h` (already exists, already
  tested) — do not reimplement version comparison.
- Produces (used by Task 2/3):
  ```c
  typedef struct {
    char name[64];       /* e.g. "chrono-trigger-3ds.cia" */
    uint64_t size;
    uint8_t sha256[32];
    bool has_sha256;
  } port_file_ref;

  typedef struct {
    char version[16];        /* "0.2", from the "versao=" line */
    port_file_ref cia;       /* from the "cia=" line */
    port_file_ref p3dsx;     /* from the "3dsx=" line; has_sha256/size are 0 and present is false if absent */
    bool has_3dsx;
  } port_version;

  bool port_marker_active(const char *text);         /* true iff, after trimming trailing \r\n and spaces, text is exactly "ativo" */
  bool port_extras_mandatory(const char *text);      /* true iff, after the same trim, text is exactly "sim" */
  bool port_parse_versao(const char *text, port_version *out);  /* parses the versao.txt format below; false on any malformed line */
  bool port_hex32_to_bytes(const char *hex64, uint8_t out[32]); /* exactly 64 lowercase hex chars -> 32 bytes; false otherwise */
  /* names[i] is a vX.Y folder name, valid[i] says its versao.txt parsed successfully; returns the
   * index of the highest-numbered valid one via tr_version_cmp, or -1 if none are valid. */
  int port_pick_version_folder(const char *const *names, const bool *valid, int count);
  ```
  `versao.txt` format (confirmed against the real share):
  ```
  versao=0.2
  cia=chrono-trigger-3ds.cia 23747008 84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167
  3dsx=chrono-trigger-3ds.3dsx 23690784 305b9dce0d0fa0a2bd6d5b85814f72037d10e050aa4f6bc6e37cf43b62abd283
  ```
  (the `3dsx=` line is optional; no other lines are expected — ignore unknown lines rather than
  failing the whole parse, matching how `load_cache()` already treats unrecognized lines elsewhere
  in this codebase).

- [ ] **Step 1: Write the failing tests**

```c
/* agent/3ds/tests/portpack_test.c */
#include <assert.h>
#include <string.h>
#include "portpack.h"

int main(void) {
  assert(port_marker_active("ativo") == true);
  assert(port_marker_active("ativo\n") == true);
  assert(port_marker_active("ativo\r\n") == true);
  assert(port_marker_active("inativo") == false);
  assert(port_marker_active("Ativo") == false);
  assert(port_marker_active("") == false);

  assert(port_extras_mandatory("sim") == true);
  assert(port_extras_mandatory("sim\n") == true);
  assert(port_extras_mandatory("sim\r\n") == true);
  assert(port_extras_mandatory("não") == false);
  assert(port_extras_mandatory("") == false);
  assert(port_extras_mandatory("Sim") == false);

  {
    uint8_t out[32], expect[32];
    const char *hex = "84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d16";
    assert(port_hex32_to_bytes(hex, out) == true);
    assert(out[0] == 0x84 && out[31] == 0x16);
    assert(port_hex32_to_bytes("too-short", out) == false);
    (void)expect;
  }

  {
    const char *text =
      "versao=0.2\n"
      "cia=chrono-trigger-3ds.cia 23747008 84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167\n"
      "3dsx=chrono-trigger-3ds.3dsx 23690784 305b9dce0d0fa0a2bd6d5b85814f72037d10e050aa4f6bc6e37cf43b62abd283\n";
    port_version v;
    assert(port_parse_versao(text, &v) == true);
    assert(!strcmp(v.version, "0.2"));
    assert(!strcmp(v.cia.name, "chrono-trigger-3ds.cia"));
    assert(v.cia.size == 23747008);
    assert(v.cia.has_sha256 == true);
    assert(v.has_3dsx == true);
    assert(!strcmp(v.p3dsx.name, "chrono-trigger-3ds.3dsx"));
  }

  {
    /* no 3dsx= line: has_3dsx must be false, parse still succeeds */
    const char *text = "versao=0.1\ncia=x.cia 100 ";
    port_version v;
    /* malformed cia= (missing hash): the whole parse fails */
    assert(port_parse_versao(text, &v) == false);
  }

  {
    /* v0.10 is higher than v0.9 (numeric, not string, compare); the malformed higher one is skipped */
    const char *names[] = {"v0.9", "v0.10", "v0.11"};
    bool valid[]        = {true,   false,   true};
    assert(port_pick_version_folder(names, valid, 3) == 2); /* v0.11, since v0.10 is invalid */
    bool none_valid[] = {false, false, false};
    assert(port_pick_version_folder(names, none_valid, 3) == -1);
  }

  printf("portpack: all ok\n");
  return 0;
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cc -Wall -Wextra -I agent/3ds/source agent/3ds/tests/portpack_test.c agent/3ds/source/portpack.c -o build/portpack_test`
Expected: FAIL to compile — `portpack.h`/`portpack.c` do not exist yet.

- [ ] **Step 3: Implement `portpack.h`/`portpack.c`**

Trim trailing `\r`/`\n` the same way `load_cache()` does in `translations.c` before comparing. For
`port_parse_versao`, split on `\n`, then split each line on `=` then on spaces for the `cia=`/`3dsx=`
lines (`<name> <size> <sha256hex>`, exactly 3 fields) — a malformed `cia=` line fails the whole
parse (the `cia=` line is mandatory); a malformed or absent `3dsx=` line just leaves `has_3dsx`
false. `port_hex32_to_bytes` is a plain two-hex-digits-per-byte loop; reject non-hex characters or
a length other than 64.

- [ ] **Step 4: Run test to verify it passes**

Run the Step 2 command again, then run the built binary.
Expected: `portpack: all ok`, exit 0. Also add and run the ASan variant, mirroring the two existing
`trpack_test`/`trpack_test_asan` lines in `scripts/check.sh` exactly (same flags, same pattern) —
add two new lines for `portpack_test`/`portpack_test_asan` right after them.

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/portpack.h agent/3ds/source/portpack.c agent/3ds/tests/portpack_test.c scripts/check.sh
git commit -m "add portpack.c: pure parsing for ports (ativo/sim markers, versao.txt, hex sha256)"
```

---

### Task 2: `ports.c`/`ports.h` — catalog scan

**Files:**
- Create: `agent/3ds/source/ports.h`
- Create: `agent/3ds/source/ports.c`
- Modify: `agent/3ds/source/ui_internal.h` (add `device_is_new3ds()` declaration)
- Modify: `agent/3ds/source/main.c` (implement `device_is_new3ds()`)

**Interfaces:**
- Consumes: `port_marker_active`/`port_parse_versao`/`port_hex32_to_bytes` from Task 1;
  `tr_version_cmp`, `tr_name_hidden`, `tr_visible_name`, `tr_hidden_mode_get` from `trpack.h` /
  `translations.h` (all already exist); `dav_entry` from `trpack.h`.
- Produces (used by Task 3 and Task 4):
  ```c
  typedef struct {
    char name[96];          /* visible game-folder name (X-stripped if it was hidden) */
    bool hidden;            /* the raw folder name started with X */
    char team[48];          /* equipe.md, one line */
    char version[16];       /* chosen version: versao.txt's version, or "latest" for a GitHub source */
    bool from_github;       /* true: repositório.md source; false: Nextcloud vX.Y source */
    char cia_url[320];      /* fully resolved URL to download the .cia from */
    bool has_sha256;
    uint8_t sha256[32];
    bool has_extras;        /* "arquivos extras/pacote.zip" exists for this port */
    bool extras_mandatory;  /* arquivos extras/obrigatorio.md == "sim" */
    char extras_desc[160];  /* arquivos extras/pacote.md, one line */
    char instr_path[320];   /* resolved WebDAV path to this port's instrução.md, fetched on demand by Task 3/4 (not pre-loaded: it can be several paragraphs, and loading all entries' full text up front would waste memory for a catalog nobody is currently viewing) */
  } port_entry;

  typedef enum { PRT_IDLE, PRT_LISTING, PRT_READY, PRT_ERROR } prt_state;
  typedef struct { prt_state state; unsigned revision; } prt_status; /* install-in-progress fields are added in Task 3, listed there */

  void port_init(void);
  void port_shutdown(void);
  void port_list(bool force);           /* same force/cache semantics as tr_list */
  bool port_busy(void);
  void port_get(prt_status *out);
  int port_count(void);
  const port_entry *port_at(int i);
  ```

- [ ] **Step 1: Write the failing test**

Host-level unit testing of `ports.c` itself isn't practical (it's 3DS-only: libctru networking,
`static http()`/`list_dir()` against real WebDAV). Write instead a **small scan-ordering test
inside `portpack_test.c`** (Task 1's file) for the one piece of this task's logic that is pure and
worth pinning now: when both `repositório.md` and at least one `vX.Y` folder are present for a
port, the resolver must prefer `repositório.md`. Express it as a tiny pure helper added to
`portpack.h`/`.c` in this task:
```c
bool port_prefers_github(bool has_repositorio_md, bool has_any_version_folder); /* true unless has_repositorio_md is false */
```
```c
/* appended to portpack_test.c */
assert(port_prefers_github(true, true) == true);
assert(port_prefers_github(true, false) == true);
assert(port_prefers_github(false, true) == false);
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cc -Wall -Wextra -I agent/3ds/source agent/3ds/tests/portpack_test.c agent/3ds/source/portpack.c -o build/portpack_test`
Expected: FAIL — `port_prefers_github` undeclared.

- [ ] **Step 3: Implement `port_prefers_github`, then `ports.c`/`ports.h`**

`port_prefers_github` is a one-line function. For `ports.c`'s 3DS-only scan: follow
`translations.c`'s own `job_list()` structure (own `static http()`/`list_dir()` against the Ports
WebDAV root, configured the same way Translations' root is — a link/path held in the agent's own
config, not shared with Translations' link). For each game folder: read `3ds.md`/`new 3ds.md`,
keep the port only if the marker matching `device_is_new3ds()`'s current result is
`port_marker_active`; read `equipe.md`; record `instr_path` as this game folder's
`instrução.md` path (just the path — the content is fetched on demand in Task 3, see the
`port_entry.instr_path` field note above); check for `repositório.md` vs. `vX.Y` folders using
`port_prefers_github`; for the Nextcloud path, list version folders, parse each `versao.txt` via
`port_parse_versao`, pick the highest valid one via the new `port_pick_version_folder` (Task 1),
which already encodes the Review Focus fallback rule (skip any folder whose `versao.txt` failed to
parse, never crash or give up); for the GitHub path, read `repositório.md`'s single URL line.
Check `arquivos extras/pacote.md`/`obrigatorio.md` for `has_extras`/`extras_mandatory`/
`extras_desc`. Apply
`tr_name_hidden`/`tr_visible_name`/`tr_hidden_mode_get` exactly as `job_list()` already does for
Translations.

Add `bool device_is_new3ds(void);` to `ui_internal.h` next to `nsd_write_allowed`'s declaration,
and implement it in `main.c` next to where `g_is_new3ds` is already set from `APT_CheckNew3DS`
(just `return g_is_new3ds;`).

- [ ] **Step 4: Run test to verify it passes**

Run the Step 2 command again, then the binary: expect `portpack: all ok`. Then a full 3DS build:
`./scripts/build-3ds-cia.sh`, expect a clean build (0 warnings, 0 errors) — this is the first
point `ports.c` compiles against real libctru headers, so a clean build is this step's real proof,
even though no 3DS-side behavior is exercised by an automated test yet.

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/ports.h agent/3ds/source/ports.c agent/3ds/source/ui_internal.h agent/3ds/source/main.c agent/3ds/source/portpack.h agent/3ds/source/portpack.c agent/3ds/tests/portpack_test.c
git commit -m "add ports.c: catalog scan (hardware/hidden filtering, source selection)"
```

---

### Task 3: Install dispatch — `.cia` via `installer_enqueue_url`, extras via ETag

**Files:**
- Modify: `agent/3ds/source/ports.c`/`.h` (add the install entry point and extras handling)
- Modify: `agent/3ds/source/sources.c` *(read-only reference; do not modify — the ETag capture
  pattern it already has is the model to follow, not a function to call, since it is `static` and
  scoped to Sources' own HTTP use)*

**Interfaces:**
- Consumes: `installer_enqueue_url(const char *url, const uint8_t *sha256, const uint8_t *seed)`
  from `installer.h` (already exists); the `port_entry` fields from Task 2
  (`cia_url`/`has_sha256`/`sha256`/`has_extras`/`extras_mandatory`).
- Produces (used by Task 4):
  ```c
  void port_install(int i, bool include_extras);  /* i indexes port_at(i); include_extras is ignored when extras_mandatory is true (always included) or has_extras is false */
  bool port_fetch_instructions(int i, char *out, size_t cap); /* fetches port_at(i)'s instrução.md on demand; true and *out filled on success */
  ```
  Extends `prt_status` (from Task 2) with:
  ```c
  typedef enum { PRT_EXTRAS_NONE, PRT_EXTRAS_CHECKING, PRT_EXTRAS_DOWNLOADING, PRT_EXTRAS_EXTRACTING, PRT_EXTRAS_DONE, PRT_EXTRAS_ERROR } prt_extras_state;
  /* added to prt_status: */
  int active_index;              /* port_at() index of the install in progress, -1 if none */
  prt_extras_state extras_state; /* PRT_EXTRAS_NONE when the active port has no extras step pending */
  ```
  The `.cia` step's own progress is already fully covered by `installer.h`'s `ins_status`, read
  directly by Task 4 the same way `ui_inst.c` already does for every other install path in this
  app — `prt_status` only needs to track the extras step, which `installer.h` knows nothing about.

- [ ] **Step 1: Write the failing test**

As in Task 2, the orchestration itself (actual HTTP/ETag/zip) isn't host-testable. Pin the one pure
decision this task adds: whether to skip the extras download, given a stored and a fresh ETag.
Add to `portpack.h`/`.c`:
```c
bool port_extras_up_to_date(const char *stored_etag, const char *fresh_etag); /* false if stored_etag is empty; else strcmp == 0 */
```
```c
/* appended to portpack_test.c */
assert(port_extras_up_to_date("", "\"abc123\"") == false);
assert(port_extras_up_to_date("\"abc123\"", "\"abc123\"") == true);
assert(port_extras_up_to_date("\"abc123\"", "\"def456\"") == false);
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cc -Wall -Wextra -I agent/3ds/source agent/3ds/tests/portpack_test.c agent/3ds/source/portpack.c -o build/portpack_test`
Expected: FAIL — `port_extras_up_to_date` undeclared.

- [ ] **Step 3: Implement `port_extras_up_to_date`, then `port_install`**

`port_install`: resolve the chosen `port_entry`, call `installer_enqueue_url(e->cia_url, e->has_sha256 ? e->sha256 : NULL, NULL)`.
For extras (`has_extras && (extras_mandatory || include_extras)`): after the `.cia` install
succeeds (poll `installer_get()`/`ins_status.state == INS_DONE`, same pattern `ui_inst.c` already
uses to know an install finished), fetch the extras `pacote.zip`'s ETag header (via this file's own
`http()`, following `sources.c`'s `g_resp_etag`-capture style: a header callback that saves the
`ETag:` line); compare with `port_extras_up_to_date()` against a small stored sidecar file (write
it only **after** the zip is fully extracted — Review Focus: a stored ETag must never be trusted
if the extraction it belongs to didn't finish). The zip extraction itself: only write entries whose
path starts with `3ds/` and contains no `..` component (same rule as Translations' zip handling;
this is new code here, not shared with it).

- [ ] **Step 4: Run test to verify it passes**

Run the Step 2 command again, then the binary: expect `portpack: all ok`. Then
`./scripts/build-3ds-cia.sh`: expect a clean build.

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/ports.h agent/3ds/source/ports.c agent/3ds/source/portpack.h agent/3ds/source/portpack.c agent/3ds/tests/portpack_test.c
git commit -m "add port install dispatch: installer_enqueue_url for the cia, ETag-gated extras zip"
```

---

### Task 4: `ui_ports.c` — the screen

**Files:**
- Create: `agent/3ds/source/ui_ports.c`

**Interfaces:**
- Consumes: `port_list`/`port_get`/`port_count`/`port_at`/`port_install` from Task 2/3;
  `ins_status`/`installer_get()` from `installer.h` for the `.cia`-install progress/confirm UI
  (same objects `ui_inst.c` already reads — no new install-progress rendering is invented here,
  this screen just triggers `installer_enqueue_url` through `port_install` and otherwise lets the
  existing install-flow overlay in `ui.c` take over exactly as it already does for every other
  install path in the app).
- Produces (used by Task 5):
  ```c
  void uiports_open(void);
  ui_action uiports_handle(u32 down, u32 held, const touchPosition *touch, bool *redraw, bool *leave);
  void uiports_draw(const ui_model *m);
  ```
  (signatures mirror `uitr_open`/`uitr_handle`/`uitr_draw` exactly).

- [ ] **Step 1–4: no new automated test (3DS-only UI code, consistent with `ui_trans.c` having
  none either)**

Build the list screen: rows show `name` + `team` + `version` (+ a badge when `from_github` to make
the source visible at a glance, since the user may care which one a given port uses). Selecting a
port and pressing A opens a confirm screen that calls `port_fetch_instructions(i, ...)` and shows
its Markdown text (plain-text render is fine, same as `instrução.md`'s existing real content is
read today — no Markdown rendering engine needed, this project doesn't have one); if
`has_extras && !extras_mandatory`, the same screen shows a one-line toggle/checkbox reading
`extras_desc`. Confirming calls `port_install(i, chosen)`; otherwise `port_install(i, false)`
(extras handling inside `port_install` already covers the `extras_mandatory` case on its own).
While `prt_status.extras_state` is `PRT_EXTRAS_DOWNLOADING`/`_EXTRACTING`, show that under the
`.cia`'s own install progress (which `ins_status` already drives, same as every other install path
in this app). Hidden-port reveal: no new toggle — the existing L+Y combo in `ui_trans.c` already
flips the shared flag Task 2 reads via `tr_hidden_mode_get()`; `uiports_handle` does not need its
own copy of that chord.

Verify by a clean `./scripts/build-3ds-cia.sh` (0 warnings, 0 errors) after writing this file — no
automated runtime test, matching `ui_trans.c`'s own lack of one; end-to-end behavior is checked on
real hardware in Task 5.

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/ui_ports.c
git commit -m "add ui_ports.c: the Ports list/confirm screen"
```

---

### Task 5: Menu wiring, version bump, hardware pass

**Files:**
- Modify: `agent/3ds/source/ui.c` (`item_type` enum, screen enum, menu switch, dispatch block)
- Modify: `agent/common/include/ndp/ndp_defs.h` (`NDP_AGENT_VERSION`)
- Modify: `CHANGELOG.md`

**Interfaces:**
- Consumes: `uiports_open`/`uiports_handle`/`uiports_draw` from Task 4.

- [ ] **Step 1: Wire the menu**

In `ui.c`: add `IT_PORTS` to the `item_type` enum right after `IT_MODS` (so it renders directly
below Mods); add a `case IT_PORTS: return "Ports";` to the item-title switch; add `SCR_PORTS` to
the screen enum; add `case IT_PORTS: uiports_open(); go(SCR_PORTS); return UI_NONE;` to the
main-menu action switch; add a dispatch block mirroring `SCR_TRANSL`'s exactly
(`if (g_screen == SCR_PORTS) { ...uiports_handle(...); if (leave) go(SCR_MAIN); ... }`) in both the
input-handling and the drawing functions (the two places `SCR_TRANSL` already appears in `ui.c`).

- [ ] **Step 2: Bump version and changelog**

`NDP_AGENT_VERSION`: bump by one minor (`"2.4.0"`, since this is a new feature, not a fix).
`CHANGELOG.md`: a new top entry describing the Ports menu entry, the two source types, and the
optional extras package — in the same style as the existing entries. Do not mention the hidden-X
convention or the shared L+Y toggle by name (same constraint the hidden-games feature already has
in this project: that mechanism stays out of public-facing docs).

- [ ] **Step 3: Full verification**

Run `./scripts/check.sh`: expect every existing suite plus the new `portpack_test`/
`portpack_test_asan` green. Run `./scripts/build-3ds-cia.sh`: expect a clean build producing
`dist/nsd-bridge-v2.4.0.cia`. **Do not publish** — per this project's own established practice,
hand the built CIA/3dsx to the user for a real-hardware pass before any release: confirm the Ports
entry appears below Mods; confirm a GitHub-sourced port (Minish Cap) and a Nextcloud-sourced one
(Chrono Trigger) both list and install correctly; confirm a port whose active-console-family
marker is `inativo` is absent from the list; confirm the shared L+Y toggle reveals/hides an
`X`-prefixed port the same way it already does for Translations; confirm the `arquivos extras`
checkbox appears only when `obrigatorio.md` isn't `sim`, and that a mandatory extras package
installs without asking.

- [ ] **Step 4: Commit**

```bash
git add agent/3ds/source/ui.c agent/common/include/ndp/ndp_defs.h CHANGELOG.md
git commit -m "wire Ports into the main menu; bump to 2.4.0"
```
