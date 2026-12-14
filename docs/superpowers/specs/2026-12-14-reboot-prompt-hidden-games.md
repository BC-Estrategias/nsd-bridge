# Post-install reboot prompt + hidden-games testing mode

Short design, agreed in conversation on 2026-12-14. Two independent features bundled into one plan
because they touch the same two files.

## Feature 1: post-install reboot prompt

**Why:** Dragon Quest XI and Xenoblade (heavy games) sometimes hang on their splash screen unless the
console is rebooted after a translation install. The real root cause in NSD Bridge itself was never
found (see the session's own investigation: two hypotheses tested and ruled out — the 4 MiB SOC buffer
and the unmatched New3DS speedup call — and the hang still reproduced with FBI instead of NSD Bridge,
pointing at system-level memory fragmentation, not a bug in this app). A reboot prompt is a practical
mitigation, not a fix.

**Behavior:** whenever a translation or mod install finishes successfully (`TRS_DONE`, `job == 0`, no
error), show a two-button prompt instead of today's plain "tap to continue" screen:
- Text: "É recomendado reiniciar o console após a instalação da tradução." /
  "A reboot is recommended after installing the translation."
- **A — Reiniciar console / Reboot console**: calls `APT_HardwareResetAsync()`.
- **B — Reiniciar depois / Reboot later**: today's behavior, `tr_dismiss()`.

Applies uniformly to both translations and mods (both share `job_install()`); does not apply to
uninstalls or to a failed install (`TRS_ERROR`).

**Non-goals:** finding the actual root cause of the hang; a "don't ask me again" setting (always ask).

## Feature 2: hidden-games testing mode

**Why:** the maintainer wants to test a translation on their own console before announcing it publicly,
without it showing up for every other NSD Bridge user browsing the same public WebDAV catalog share.

**Behavior:**
- A game folder in the catalog (the `Idioma/Jogo/Equipe/Versão` WebDAV hierarchy `job_list()` scans)
  whose name starts with `X` — e.g. `X000400000018F200 - Dragon Quest VIII - Journey of the Cursed
  King` — is skipped entirely (every team and version under it) unless hidden-games mode is on.
- Holding **Y for 10 seconds** on the translations/mods list toggles hidden-games mode. The toggle is
  persisted to a small marker file on the SD card, so it survives closing and reopening the app — it
  stays on until explicitly held again to turn off.
- When hidden-games mode is on, the `X` prefix is stripped before the name reaches the existing
  `tr_parse_ref()` parser (which requires the name to start with exactly 16 hex characters) — only the
  parsed game name changes, not the literal WebDAV path used to fetch it.

**Explicitly accepted tradeoff (confirmed with the maintainer):** this is a client-side UI filter, not
access control. The `X`-prefixed folder is exactly as reachable as any other folder on the same WebDAV
share by anyone who browses it directly, and the hold-Y-10s convention lives in this public repository's
own source code. That's fine for this use case — the goal is to not accidentally show work-in-progress
translations in the app's normal browsing, not to defend against someone deliberately looking for them.

**Explicitly out of scope / do not document publicly:** this feature must not be mentioned in
`README.md`, `README.pt-BR.md`, or `CHANGELOG.md` — source code and commit history only. Feature 1 (the
reboot prompt) is a normal, documented change and does go in `CHANGELOG.md`.

**Non-goals:** hiding at the team/version level (only whole games); any server-side/WebDAV permission
change; a UI indicator that hidden mode is on (a maintainer-only feature — discovering a quiet
convention, e.g. in `alog()`, is enough; no on-screen badge).
