# Loose-file extras distribution — design

**Why:** `extras_download_and_extract()` downloads the whole `Arquivo.zip` to a
temp file on the SD card, closes it, reopens it, and reads it back to extract
every entry — so a 515 MB payload costs roughly 1.5 GB of real SD I/O (write
the zip, read the zip, write the extracted files). Combined with the 3DS's
real per-call IPC overhead on small reads/writes (already addressed this
session by raising `ZBUF` 32 KiB → 256 KiB), this is the second, larger source
of the extremely slow extras installs observed on two different consoles.

**Goal:** eliminate the double round-trip by distributing "extras" as loose
files on the Nextcloud share, downloaded straight to their final destination —
the same direct-to-SD-file streaming the `.cia` install already uses, just
looped per file instead of once.

## Catalog format change

A game folder that today has a loose `Arquivo.zip` (or any `.zip`) instead has
a subfolder literally named `extras/`, containing the files loose, laid out
exactly as they should land under `info.md`'s `Pasta:` destination. For
Chrono Trigger: `Chrono Trigger - New 3DS/extras/musica/*.ctm`,
`.../extras/movies/*.ctv`.

`info.md`'s `Arquivos:`/`Conteúdo:` fields are unchanged — only what `extras`
*is* (a folder, not a zip) changes. `scan_game()` detects an `extras/`
subfolder instead of a loose `.zip`; a game with neither is just a `.cia`-only
install, as today.

## Sync algorithm (replaces extras_download_and_extract)

1. Recursively list the `extras/` subfolder (`list_dir()`, which already
   exists, called once per directory level found — Chrono Trigger needs 3
   calls: `extras/`, `extras/musica/`, `extras/movies/`). Depth capped at 4
   to bound a malformed/malicious catalog, same spirit as `ES_MAX`.
2. For every file found (skipping `__MACOSX/`, `tr_skip_name()` names, same
   as the old zip path): build `full_rel = dest_folder+1 + "/" + relpath`,
   reject with `tr_path_ok()` exactly as before.
3. Per-file skip check: HEAD it (`fetch_etag()`, already exists) and compare
   against a sidecar cache line for that `relpath`. A sidecar from the old
   single-ETag-per-zip format (or missing) is treated as "nothing cached" —
   simplest safe fallback, costs one full download the first time this
   version runs.
4. Files that changed: ensure the parent dir exists (`extras_mkdir_p`,
   already exists), stream the GET straight to `<dest>.nsdtmp` via the
   existing `sink_file`/`http()` pair, atomic `rename()` to the final path on
   success — same safety pattern the zip path already uses, just once per
   file instead of once per zip entry.
5. Progress: sum the sizes of files that need downloading up front (from
   step 1's listing + step 3's skip check), report cumulative bytes done
   across every file via the existing `set_extras_progress()`.
6. Rewrite the sidecar (one `relpath\tetag` line per file) only after every
   file in this pass succeeded — never mark a file cached from a run that
   didn't finish.

## What does not change

`info.md` parsing, the hidden-mode/X-prefix-replacement visibility rules, the
`.cia` install path, the confirm-screen UI, `extras_dest_ok()`'s destination
validation. Zip/inflate code (`tzip.h`, `zlib`) stays in the source tree only
if another feature still needs it — Translations' own zip loader is separate
and untouched.

## Migration

Existing Nextcloud game folders with a loose `.zip` keep working exactly as
today (the old `extras_download_and_extract()` path is kept, selected by
`e.from_zip` instead of removed) **until** that folder is migrated to an
`extras/` subfolder, which is the project's own call to make per game,
not a one-time flag day forced by this change.
