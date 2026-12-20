# Ports — install feature design

> **2026-12-20 note:** after this was implemented and tested on hardware, the user restructured
> the live Nextcloud catalog to a different file scheme than the one this document describes below
> (a single `info.md` per game instead of separate `3ds.md`/`new 3ds.md`/`equipe.md`/`repositório.md`
> files and `vX.Y/versao.txt` version folders). The code was updated to match; this document was not
> rewritten, since it's a record of the original design, not living documentation. `ports.h`'s own
> doc comment and the CHANGELOG describe the format actually implemented.

## Intent / why

NSD Bridge already has Translations and Mods, each a browse → confirm → install flow against a
public read-only Nextcloud catalog. The user wants a third catalog, **Ports** (3DS/New3DS game
ports — e.g. Chrono Trigger, The Legend of Zelda: Minish Cap), installed the same way, as a new
main-menu entry right below Mods.

## Goals

- New main-menu entry **Ports**, between Mods and Installer, opening its own screen.
- Scans a public, read-only Nextcloud WebDAV share. The root lists one folder per game.
- Each port uses **exactly one** of two sources (ground-truthed against the real share,
  `T6rL7WAZF8YYWnq`):
  - **GitHub**: `repositório.md` — one line, a URL in `<...>` pointing straight at the latest
    `.cia` asset (confirmed real example: Minish Cap →
    `<https://github.com/BC-Estrategias/zelda-tmc-3ds/releases/latest/download/tmc-3ds-latest.cia>`).
    Trusted as given — **no SHA-256 check** for this source (explicit decision from the user:
    "pode manter assim e confiar").
  - **Nextcloud**: `vX.Y/` folders, one per version, each with a `versao.txt`:
    ```
    versao=0.2
    cia=chrono-trigger-3ds.cia 23747008 84f0a312cb098862030ba3dad9b1fa81895603f9f0e07168821a387172f7d167
    3dsx=chrono-trigger-3ds.3dsx 23690784 305b9dce0d0fa0a2bd6d5b85814f72037d10e050aa4f6bc6e37cf43b62abd283
    ```
    (format and fields confirmed against the real `v0.1`/`v0.2` of Chrono Trigger). Pick the
    **highest-numbered** `vX.Y` (compare as numbers — `v0.10` > `v0.9`, not a string sort). If
    both `repositório.md` and any `vX.Y` folder exist for the same port (shouldn't happen, but
    defensively): **`repositório.md` wins**, `vX.Y` folders are ignored.
- Common per-port files, regardless of source:
  - `equipe.md` — one line, team/owner (confirmed real value: "Game Again"). Shown in the list.
  - `instrução.md` — Markdown, shown at/after install (confirmed real example: Minish Cap's ROM
    placement + Luma3DS DSP-dump steps).
  - `3ds.md` / `new 3ds.md` — each file's content is exactly `ativo` or `inativo` (confirmed real
    values; Chrono Trigger has `3ds.md` = `inativo`, `new 3ds.md` = `ativo`). Controls whether the
    port is shown **at all** on this console, based on its hardware family — reuses the existing
    `APT_CheckNew3DS` result already plumbed into the shared UI model (`m->is_new3ds`), no new
    detection code needed. A port whose marker for the current console's family isn't exactly
    `ativo` (missing file, `inativo`, or anything else) is hidden from the list entirely — safe
    default: don't show something we don't positively know is compatible.
- Same hidden-port convention as Translations: a game folder named `X<rest>` is skipped unless
  the existing maintainer-only toggle is on. Reuses `tr_name_hidden`/`tr_visible_name` from
  `trpack.c` exactly as they are today (already pure, already shared, already tested).
- Optional extra files, confirmed real layout: a sibling folder **`arquivos extras/`** (not nested
  inside any `vX.Y`) may hold:
  - `pacote.zip` — extra files extracted onto the SD card after the `.cia` installs, same path
    safety rule as Translations' own zip handling (only under `3ds/`, reject any entry with `..`).
  - `pacote.md` — one-line description shown to the user (confirmed real example: "Vídeos das
    cutscenes e áudios remasterizados").
  - `obrigatorio.md` — confirmed real value `não`. Exactly `sim` means the extras install
    automatically with the port, no separate prompt. Anything else (including `não`, or the file
    missing) means the user is asked, at confirm time, whether to include them — the opt-in
    behavior originally described, now gated by this file instead of always asking.

## Non-goals

- No SHA-256 (or any other integrity check) for `repositório.md`/GitHub-sourced installs.
- No new install/queue engine — `installer.c`'s existing queue already serializes every install
  in the app, Ports included, for free.
- No change to Translations' or Mods' own code or on-disk format.
- No change to the self-update or AuroraOS install flows.

## Approach (confirmed with the user — not a menu of options)

A new module pair, **`ports.c`/`ports.h`** (catalog scan, source/version selection, filtering) +
**`ui_ports.c`** (the screen), mirroring the existing `translations.c` + `trpack.c` + `ui_trans.c`
split. The actual `.cia` download, SHA-256 check, and AM install is **delegated entirely to the
existing `installer_enqueue_url()`** (`installer.c`) — passing the SHA-256 bytes parsed from
`versao.txt` for a Nextcloud-sourced port, or `NULL` for a GitHub-sourced one. That function
already handles progress, the confirm screen, queueing behind any other active install, and even
warns on its own if the CIA's own header says New-3DS-only (`cia_info.new3ds_only`) — nothing of
that is rebuilt.

Rejected, and why:
- **A third `kind` inside `translations.c`** — the catalog hierarchy is flatter (game → files,
  not language → game → team → version) and the install target is different (AM via `.cia`
  through `installer.c`, not a zip extracted into a game folder). Forcing it in would scatter
  `kind == 2` checks through an already-large file for little real sharing.
- **A standalone download/install engine just for Ports** — `installer_enqueue_url()` /
  `installer_enqueue_file()` already do exactly this, are already used generically (QR, Sources,
  manual URL, no domain restriction), and are already tested; reimplementing would duplicate
  proven code for no benefit.

The `arquivos extras/pacote.zip` extraction is new, standalone code in `ports.c` — inspired by
Translations' own path-safety rule, but not literally shared with it (that code is coupled to
`tr_pack` today and not worth disentangling for this).

## Wiring into the app (confirmed by reading the current code)

- `ui.c`: `item_type` enum gets `IT_PORTS` added right after `IT_MODS` (so it renders directly
  below Mods, as asked); the screen enum gets `SCR_PORTS` added; the main-menu `switch` gets
  `case IT_PORTS: uiports_open(); go(SCR_PORTS); return UI_NONE;`; a dispatch block mirroring
  `SCR_TRANSL`'s (`uiports_handle`/`uiports_draw`, `leave` → `go(SCR_MAIN)`).
- Hidden-port toggle: reuses the **existing persisted flag** (`tr_hidden_mode_get`/`_set`, today
  in `translations.h`/`.c`, toggled by holding L + pressing Y). **Open point, see below.**

## Catalog layout (ground-truthed against the real share, not assumed)

```
<raiz do link>/
  <Nome do Jogo>/
    equipe.md              uma linha: equipe/responsável
    instrução.md           Markdown: o que fazer depois de instalar
    3ds.md                 "ativo" | "inativo"
    new 3ds.md             "ativo" | "inativo"
    repositório.md         fonte GitHub: <url do .cia mais recente>
    -- OU, nunca os dois --
    v0.1/
      versao.txt           versao=0.1 / cia=<arquivo> <tamanho> <sha256> / 3dsx=... (opcional)
      <arquivo>.cia
      <arquivo>.3dsx       opcional
    v0.2/
      ...
    arquivos extras/       opcional, irmã das pastas de versão (não dentro de uma vX.Y)
      pacote.zip           arquivos extras pro cartão (mesma regra: só dentro de 3ds/, sem ..)
      pacote.md            descrição de uma linha, mostrada ao usuário
      obrigatorio.md        "sim" (instala sem perguntar) | "não" ou ausente (usuário escolhe)
```

## Open points — resolved

1. **Shared maintainer-mode toggle.** Confirmed: holding L + Y toggles hidden-X filtering for
   both Translations and Ports at once — one shared flag/file, not a second toggle for Ports.
2. **Skipping a redundant re-download of `arquivos extras/pacote.zip`.** Confirmed: via the file's
   HTTP **ETag**, captured from the response header on a GET — reusing the exact pattern
   `sources.c` already has for its own resumable downloads (`g_resp_etag`, captured in the header
   callback, stored to a small sidecar file). No PROPFIND/XML parsing needed, no published
   checksum file, no extra manual step for whoever updates `pacote.zip`: store the ETag after a
   successful extraction; before downloading, compare against a fresh ETag (a lightweight
   HEAD-equivalent — this server answers plain GETs with the header already, so the existing
   `http()` helper's header callback is all that's needed); skip the download if unchanged.

## What's left to the plan/builder

- Exact list/confirm screen layout — reuse `ui_trans.c`'s visual style (rows, scrolling, badges),
  adapted to Ports' flatter catalog and the extras opt-in checkbox when `obrigatorio.md` isn't
  `sim`.
- Hex-string-to-bytes SHA-256 parsing: reuse whatever the codebase already uses for this (the
  updater/Translations engines already parse hashes out of text) rather than writing it again.
- Tests: host-testable pure logic (vX.Y comparison, `ativo`/`inativo` parsing, the `obrigatorio.md`
  rule, hidden-X filtering — the last one already covered by existing `trpack` tests) vs. the
  3DS-only hardware behavior (console-model filtering, actual WebDAV scan, actual install),
  deferred to manual testing on real hardware, consistent with the rest of this app.
