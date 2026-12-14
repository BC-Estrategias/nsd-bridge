# Post-install reboot prompt + hidden-games testing mode Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** After any successful translation/mod install, offer to reboot the console (mitigates an
unresolved hang on heavy games like DQXI and Xenoblade); and let the maintainer hide a game's whole
catalog entry behind an `X`-prefixed folder name, revealed only by holding Y for 10 seconds, so a
translation can be tested privately before its public announcement.

**Architecture:** Two small, independent features sharing two files (`translations.c`/`.h`,
`ui_trans.c`). Feature 2's string-parsing logic (detecting/stripping the `X` prefix) is pure C, added to
the existing host-testable `trpack.c`/`trpack.h` pair alongside `tr_parse_ref()`. Feature 2's persisted
flag is a marker file (same pattern as the existing `EMPTY_MARK`/`.nsd-empty` convention), not testable
on the host (3DS SD I/O) — verified on hardware instead. Feature 1 reuses the existing two-button
confirm-screen pattern already used by `TRS_CONFIRM`.

**Tech Stack:** C (devkitARM/libctru), the project's own `cc`-based host test harness
(`scripts/check.sh`), WebDAV (existing `list_dir()`/`dav_parse()`), libctru's `APT_HardwareResetAsync()`.

**Spec:** [docs/superpowers/specs/2026-12-14-reboot-prompt-hidden-games.md](../specs/2026-12-14-reboot-prompt-hidden-games.md)

## Global Constraints
- Feature 2 (hidden-games mode) must not be mentioned in `README.md`, `README.pt-BR.md`, or
  `CHANGELOG.md` — source code and commit history only.
- Feature 1 (reboot prompt) applies to both translations and mods (`job_install()` is shared by
  `kind == 0` and `kind == 1`); never to uninstalls or to `TRS_ERROR`.
- The `X`-prefix hides a whole game (every team/version under it), not a single version.
- No on-screen indicator that hidden-games mode is on — `alog()` only.
- Build with `./scripts/build-3ds-cia.sh` and the host suite with `./scripts/check.sh` before calling any
  task done; this plan's own hardware verification step (install cycle, 10s Y-hold) is the maintainer's,
  not to be skipped at "done."

## Review Focus
- An `X`-prefixed game folder whose remainder isn't actually `tr_parse_ref`-valid (e.g. `X` followed by
  fewer than 16 hex characters) — must fall through to today's existing "invalid entry, skip" behavior,
  not crash or mis-parse. (Task 1)
- Holding Y across a state transition — e.g. the list is mid-refresh (`TRS_LISTING`) when the 10s mark
  hits — must not double-fire or toggle twice; the hold timer only runs in the plain list state already
  gated by the existing early-returns. (Task 3)
- Installing a mod (`kind == 1`), not just a translation (`kind == 0`) — the reboot prompt's `job == 0`
  gate already covers mods (shared `job_install()`), but the task's own test must exercise a mod install,
  not just a translation. (Task 4)
- A second install started right after dismissing with "B: Reiniciar depois" — state must return cleanly
  to `TRS_READY`/the list, identical to today's plain dismiss path, so nothing about the new branch
  leaves stale UI state behind. (Task 4)
- `APT_HardwareResetAsync()` failing (`R_FAILED`) — on real hardware this call practically never fails,
  but the code must not treat a failed call as if the console were already rebooting (e.g. leave the
  user on a frozen screen with no way back); log the failure and fall back to the normal dismiss path.
  (Task 4)

---

### Task 1: Hidden-name helpers in `trpack.c`/`trpack.h`

**Files:**
- Modify: `agent/3ds/source/trpack.h`
- Modify: `agent/3ds/source/trpack.c`
- Modify: `agent/3ds/tests/trpack_test.c`

**Interfaces:**
- Produces: `bool tr_name_hidden(const char *id_and_name)` — true iff `id_and_name[0] == 'X'` (a normal,
  already-valid "ID - Name" folder name always starts with a hex digit, never literal `X`, so this check
  alone is unambiguous).
- Produces: `const char *tr_visible_name(const char *id_and_name)` — returns `id_and_name + 1` when
  `tr_name_hidden(id_and_name)` is true, otherwise returns `id_and_name` unchanged.
- Consumed by: Task 2's `job_list()` wiring.

- [ ] **Step 1: Write the failing tests** in `agent/3ds/tests/trpack_test.c` (add to `main()`, after the
  existing assertions, before `return 0;`):

```c
assert(tr_name_hidden("X000400000018F200 - Dragon Quest VIII") == true);
assert(tr_name_hidden("000400000018F200 - Dragon Quest VIII") == false);
assert(tr_name_hidden("") == false);
assert(!strcmp(tr_visible_name("X000400000018F200 - Dragon Quest VIII"), "000400000018F200 - Dragon Quest VIII"));
{
  const char *n = "000400000018F200 - Dragon Quest VIII";
  assert(tr_visible_name(n) == n); /* unchanged, same pointer, not a copy */
}
{
  tr_ref r;
  assert(tr_parse_ref("en", tr_visible_name("X000400000018F200 - Dragon Quest VIII"), "Team", "v1.0", &r));
  assert(!strcmp(r.id, "000400000018F200"));
  assert(!strcmp(r.game, "Dragon Quest VIII"));
}
```

- [ ] **Step 2: Run test to verify it fails**

Run: `cc -Wall -Wextra -I agent/3ds/source agent/3ds/tests/trpack_test.c agent/3ds/source/trpack.c -o build/trpack_test && ./build/trpack_test`
Expected: FAIL to compile — `tr_name_hidden`/`tr_visible_name` undeclared.

- [ ] **Step 3: Implement `tr_name_hidden` and `tr_visible_name` in `trpack.c`**, declare both in
  `trpack.h`. Place both right after `is_hex16()` (trpack.c, just above `tr_parse_ref`), since
  `tr_name_hidden` is a one-line check on `id_and_name[0]` and needs no helper beyond that.

- [ ] **Step 4: Run test to verify it passes**

Run: same command as Step 2.
Expected: PASS, no output, exit code 0. Also run the ASan variant:
`cc -g -fsanitize=address,undefined -fno-sanitize-recover=all -I agent/3ds/source agent/3ds/tests/trpack_test.c agent/3ds/source/trpack.c -o build/trpack_test_asan && ./build/trpack_test_asan`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/trpack.h agent/3ds/source/trpack.c agent/3ds/tests/trpack_test.c
git commit -m "add tr_name_hidden/tr_visible_name for the X-prefixed hidden-games convention"
```

---

### Task 2: Persisted hidden-mode flag + `job_list()` wiring

**Files:**
- Modify: `agent/3ds/source/translations.h`
- Modify: `agent/3ds/source/translations.c`

**Interfaces:**
- Consumes: Task 1's `tr_name_hidden()`/`tr_visible_name()`.
- Produces: `bool tr_hidden_mode_get(void)` and `void tr_hidden_mode_set(bool on)` (declared in
  `translations.h`), used by Task 3.

Not host-testable: this task's logic is file-existence I/O against `sdmc:` and a loop inside
`job_list()`, a 3DS-only WebDAV scan function with no host-side equivalent. Verified on hardware
alongside Task 3 (see Task 3's own verification step, which exercises both together) and as part of this
plan's final hardware pass (see Task 5).

- [ ] **Step 1: Add the flag file path and accessors to `translations.c`**, near the existing
  `CACHE_DIR` definition (line ~29):

```c
#define HIDDEN_FLAG_PATH "sdmc:/3ds/nintendo-dev-agent/show-hidden-games"

bool tr_hidden_mode_get(void) {
  struct stat sb;
  return stat(HIDDEN_FLAG_PATH, &sb) == 0;
}

void tr_hidden_mode_set(bool on) {
  if (on) { FILE *f = fopen(HIDDEN_FLAG_PATH, "wb"); if (f) fclose(f); }
  else remove(HIDDEN_FLAG_PATH);
  alog("Translations: hidden-games mode %s", on ? "ON" : "off");
  tr_list(true);
}
```

Declare both in `translations.h` next to the other `tr_*` public declarations.

- [ ] **Step 2: Wire the filter into `job_list()`'s game loop** (translations.c, the `for (g = 0; g < ng
  ...)` loop, ~line 545-567):
  - Right after `if (!games[g].is_dir) continue;`, add:
    `if (tr_name_hidden(games[g].name) && !tr_hidden_mode_get()) continue;`
  - At the `tr_parse_ref(...)` call inside this loop, change the `games[g].name` argument to
    `tr_visible_name(games[g].name)`. Every other use of `games[g].name` in this loop (building the
    WebDAV path `p2`, i.e. `snprintf(p2, sizeof p2, "%s/%s", p1, games[g].name)`) stays untouched — the
    real path on the server still has the literal `X` prefix.

- [ ] **Step 3: Build and smoke-check**

Run: `./scripts/check.sh` (host suite; this task adds no new host-testable code, so this just confirms
nothing else broke) and a clean 3DS build: `./scripts/build-3ds-cia.sh`.
Expected: host suite green (4076+ checks, same as before this task); 3DS build succeeds with no new
warnings.

- [ ] **Step 4: Commit**

```bash
git add agent/3ds/source/translations.h agent/3ds/source/translations.c
git commit -m "add a persisted hidden-games flag and filter X-prefixed games out of the catalog by default"
```

---

### Task 3: Hold-Y-10s toggle in `ui_trans.c`

**Files:**
- Modify: `agent/3ds/source/ui_trans.c`

**Interfaces:**
- Consumes: Task 2's `tr_hidden_mode_get()`/`tr_hidden_mode_set()`.

Not host-testable (3DS input/timing). Verified on hardware: see the step below.

- [ ] **Step 1: Add hold-duration tracking in `uitr_handle()`**, right before the existing
  `if (down & KEY_Y) { tr_list(true); *redraw = true; return UI_NONE; }` line (~136), which sits after
  the `TRS_CONFIRM`/`TRS_WORKING`/`TRS_DONE`/`TRS_ERROR` early-returns — i.e. this only runs on the plain
  list screen, already satisfying the Review Focus item about not firing mid-transition:

```c
static uint64_t y_hold_since = 0;
if (held & KEY_Y) {
  if (!y_hold_since) y_hold_since = osGetTime();
  else if (osGetTime() - y_hold_since >= 10000) { tr_hidden_mode_set(!tr_hidden_mode_get()); y_hold_since = 0; *redraw = true; return UI_NONE; }
} else y_hold_since = 0;
```

(The existing `if (down & KEY_Y) { tr_list(true); ...}` line right after this keeps firing on the single
frame Y is first pressed, exactly as today — holding past 10s is additive, not a replacement.)

- [ ] **Step 2: Build**

Run: `./scripts/build-3ds-cia.sh`
Expected: succeeds, no new warnings (confirms `osGetTime()` — already used elsewhere via `<3ds.h>`,
already included in this file — resolves cleanly).

- [ ] **Step 3: Hardware verification** (manual, on the console already used this session):
  1. Put an `X`-prefixed test game folder in the catalog share.
  2. Open Translations, confirm the game does not appear.
  3. Hold Y for 10+ seconds on the list screen; confirm (via `alog`) the mode switched ON and the list
     refreshed; confirm the game now appears.
  4. Close and reopen NSD Bridge; confirm the game is still visible (flag persisted).
  5. Hold Y for 10+ seconds again; confirm the mode switched off and the game disappears again.

- [ ] **Step 4: Commit**

```bash
git add agent/3ds/source/ui_trans.c
git commit -m "hold Y for 10s to toggle hidden-games mode"
```

---

### Task 4: Post-install reboot prompt

**Files:**
- Modify: `agent/3ds/source/ui_trans.c`

**Interfaces:**
- Consumes: `tr_status.job` (0 = install, 1 = uninstall; already read elsewhere in this file as
  `bool un = s.job == 1;`), `tr_status.state == TRS_DONE`, `tr_dismiss()` (existing), libctru's
  `APT_HardwareResetAsync()`.

Not host-testable (3DS UI/hardware call). Verified on hardware: see the step below.

- [ ] **Step 1: Split the `TRS_DONE || TRS_ERROR` input branch** (~line 110-113) so a successful install
  (not uninstall, not error) gets its own two-button branch, ahead of the existing combined one:

```c
if (s.state == TRS_DONE && s.job == 0) {
  if ((down & KEY_A) || ((down & KEY_TOUCH) && tap_in(touch, 10, 145, 155, 195))) {
    Result r = APT_HardwareResetAsync();
    if (R_FAILED(r)) { alog("WARN: APT_HardwareResetAsync 0x%08lX", (unsigned long)r); tr_dismiss(); }
    *redraw = true;
  } else if ((down & KEY_B) || ((down & KEY_TOUCH) && tap_in(touch, 165, 145, 310, 195))) {
    tr_dismiss(); *redraw = true;
  }
  return UI_NONE;
}
if (s.state == TRS_DONE || s.state == TRS_ERROR) {
  if ((down & (KEY_A | KEY_B)) || ((down & KEY_TOUCH) && tap_in(touch, 0, 160, 320, 240))) { tr_dismiss(); *redraw = true; }
  return UI_NONE;
}
```

- [ ] **Step 2: Draw the new prompt** in `uitr_draw()`. In the `else if (s.state == TRS_DONE)` block
  (~line 348-351), after the existing green "Installed"/"Mod installed" line, add the reboot-recommended
  text only for `job == 0`:

```c
if (!un) ui_text(200, 172, 0.38f, COL_CYAN, UI_CENTER, "%s", UI_T("A reboot is recommended after installing the translation.", "É recomendado reiniciar o console após a instalação da tradução."));
```

  (Move the existing "Open the game with..." line, currently at y=156, or keep both — the spec only
  requires the reboot line to appear; placing it at y=172, a row below, keeps both visible without
  overlapping at this screen's text sizes.)

  Then update the bottom-chrome hint and buttons so they only apply the old single-"OK" look when this
  isn't the install-done case — change the `ui_bottom_chrome(...)` hint (~line 359) and the button draw
  (~line 363-367):

```c
s.state == TRS_DONE && s.job == 0 ? UI_T("A: Reboot   B: Later", "A: Reiniciar   B: Depois") : "A / B: OK"
```

  and in the button-drawing `if`/`else` chain, add a branch before the final `else`:

```c
} else if (s.state == TRS_DONE && s.job == 0) {
  button(10, 145, UI_RGB(0xe5, 0x39, 0x35), UI_T("A: Reboot", "A: Reiniciar"));
  button(165, 145, UI_RGB(0x42, 0x7a, 0xb8), UI_T("B: Later", "B: Depois"));
}
```

- [ ] **Step 3: Build**

Run: `./scripts/build-3ds-cia.sh`
Expected: succeeds, no new warnings.

- [ ] **Step 4: Hardware verification** (manual, covering the Review Focus item on mods specifically):
  1. Install a translation (`kind == 0`); confirm the new two-button screen and text appear, not the old
     single-OK screen.
  2. Press B; confirm it returns to the list exactly as the old single-OK dismiss did (no stuck state).
  3. Install a mod (`kind == 1`); confirm the same two-button screen appears (not just for translations).
  4. Press A on a mod install's done screen; confirm the console reboots.
  5. Uninstall a translation; confirm the old single-OK screen still appears (the new branch must not
     catch uninstalls).

- [ ] **Step 5: Commit**

```bash
git add agent/3ds/source/ui_trans.c
git commit -m "offer to reboot after a successful translation or mod install"
```

---

### Task 5: Docs and version

**Files:**
- Modify: `CHANGELOG.md`
- Modify: `agent/common/include/ndp/ndp_defs.h` (`NDP_AGENT_VERSION`)

**Interfaces:** none (docs/version only).

- [ ] **Step 1: Bump `NDP_AGENT_VERSION`** to the next patch version after whatever is live on
  `origin/main` at execution time (check `git log` / the latest published release first — do not assume
  a number here).

- [ ] **Step 2: Add a `CHANGELOG.md` entry for Feature 1 only** (the reboot prompt). Per this plan's
  Global Constraints, say nothing about Feature 2 (hidden-games mode) here, in `README.md`, or in
  `README.pt-BR.md`.

- [ ] **Step 3: Full hardware pass before publishing** — re-run Task 3 Step 3 and Task 4 Step 4 in full
  on the real console, build the CIA and 3dsx, and stop: do not publish a release until the maintainer
  explicitly asks for it (matching this session's established practice for every prior release).

- [ ] **Step 4: Commit**

```bash
git add CHANGELOG.md agent/common/include/ndp/ndp_defs.h
git commit -m "bump version, changelog for the post-install reboot prompt"
```
