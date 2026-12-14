# NSD Bridge

[Português (Brasil)](README.pt-BR.md)

**A wireless bridge to your Nintendo 3DS or DSi's SD card — from any browser, your terminal, or an AI coding assistant. Nothing hosted anywhere: it runs entirely on your own Wi-Fi.**

![License](https://img.shields.io/github/license/BC-Estrategias/nsd-bridge)
![Latest release](https://img.shields.io/github/v/release/BC-Estrategias/nsd-bridge)

> Drives **real hardware**. Writes modify a real SD card. Read the safety model below before you enable them.

## Install in 30 seconds

**3DS** — requires [Luma3DS](https://github.com/LumaTeam/Luma3DS) and [FBI](https://github.com/Steveice10/FBI) installed. Open FBI → **Remote install via QR code / URL** and scan:

<img src="docs/images/install-qr.png" alt="Install QR code" width="220">

Or grab the `.cia` / `.3dsx` straight from the [latest release](https://github.com/BC-Estrategias/nsd-bridge/releases/latest). Either way, the file always matches whatever is currently released — no version number to keep track of.

**Updates (3DS):** once installed, the app checks GitHub for a newer release a few seconds after it starts and, if there is one, the first row of its bottom-screen menu offers to install it — only when you press it. (Create `/3ds/nintendo-dev-agent/config/no-update-check` to turn the automatic check off.) Note: updating from inside the app needs a version that already has the updater (1.7.0 or newer), so if you installed an older CIA, install 1.7.0 once the usual way (FBI); after that, new versions install themselves. A CIA update replaces the Home Menu title; a `.3dsx` launched from the Homebrew Launcher only replaces that `.3dsx` file, so a Home Menu icon installed from an older CIA keeps its old version.

**CIA installer (3DS):** the app also installs other CIA files, replacing FBI for the common cases: *Installer* in its menu offers the SD card, a typed URL, the web page (button *Install CIA*, or `ndev install <ip> file.cia`) and a QR code. It always shows what it is and waits for your confirmation.

**Titles, Translations and Mods (3DS, 2.0):** *Titles* lists what is installed (launch, delete, pending titles), like FBI's list. *Translations* and *Mods* install Luma3DS LayeredFS patches published in a Nextcloud folder, with marks for what is installed, updates, uninstall and (for mods) a backup of what they replace. See [`docs/translations.md`](docs/translations.md).

**Sources (3DS, 2.2):** browse any folder on your own Nextcloud/ownCloud share and download a file, a whole folder, or install a `.cia` straight away — no catalog needed. The link is set in Settings (on the console, or pasted on the web page); browsing is under Installer > Download from a source.

**DSi** — requires [TWiLight Menu++](https://github.com/DS-Homebrew/TWiLightMenu) installed on the SD card. Grab `nsd-bridge-dsi-vX.Y.Z.nds` from the [latest release](https://github.com/BC-Estrategias/nsd-bridge/releases/latest), copy it anywhere TWiLight Menu++'s file browser reaches (its own `/nsd-bridge` folder, once created by a first run, works), and launch it from there. No QR install for DS homebrew; this one manual copy is the only one you'll ever need — every later update can be pushed straight to the console over Wi-Fi: run `ndev update <console-ip>` (it downloads the newest DSi build, checks it, and sends it; see below), and the web page shows a banner when a new version exists.

## Three ways in, one console app

```
Browser  ⇄  the page served by the console itself, port 8080 (NDP over WebSocket)   ⇄  ┐
ndev CLI ⇄  NDP v1 over TCP/Wi-Fi                                                    ⇄  ┼  NSD Bridge (3DS or DSi app)
AI agent ⇄  MCP (stdio) ⇄ the same bridge, on your computer                          ⇄  ┘
```

### 🌐 The web page — the main event
Open `http://<console-ip>:8080` (the address is on the console's top screen) in any browser on your network. No install, nothing to configure:
- Browse, view images, edit text files (atomic save, optional `.bak`)
- **Drag and drop** to upload — files or whole folders, SHA-256 checked, conflicts handled
- Select, cut/copy/paste, *move to…* / *copy to…*, a **trash** (nothing is ever destroyed without a second, explicit step)
- See every device paired with the console — even ones offline right now — and forget any of them, right from the page
- Portuguese and English, light/dark, works fine on a phone
- Press **R** on the console to turn it off

### 💻 `ndev` — the CLI
`find` · `info` · `ls` · `cat` · `get` · `put` · `mkdir` · `mv` · `cp` · `rm` · `purge` · `pair` · `access`

### 🤖 MCP — for AI assistants
A server with 13 `nintendo_*` tools (Claude Code, Codex, …): device info, list/stat/read/write/mkdir/move/delete, upload/download to a local sandbox folder, agent log. Finds the console on its own when the IP changes (DHCP).

## Why it's safe to point an AI at your SD card
- **Starts in DEVELOPMENT mode (writes on)** as of 2.3.3. Press **X** on the console to switch back to READ_ONLY. No network command can change the mode.
- **You choose the folders**, physically, on the console: **A** → *Access folders* → **Y** cycles closed → read → read+write. Nothing over the network can widen this.
- **System zones are never writable**, even inside an opened `/`: on the 3DS, `/Nintendo 3DS`, `/luma` (except `/luma/plugins`, `/luma/titles` and `/luma/locales`), `/boot.firm`, `/gm9`, `/private`; on the DSi, `/_nds` (TWiLight Menu++/nds-bootstrap's own folder); and, on either, the agent's own config.
- **The CLI and the MCP server must be paired**, by comparing a 6-digit number shown on both screens (X25519, nobody in the middle can fake a match). The key never crosses the network. **The MCP server has no pairing tool** — an assistant cannot pair itself. **The web page needs no pairing** (v1.7.1+): any device on your network that opens its address while the app is open can browse the opened folders, and nothing can be written until you press X on the console and open a folder for writing. If you would rather the browser paired too, create `config/require-web-pairing` on the SD card (see the FAQ on the page).
- **Deleting never destroys.** Items move to a trash first; only a person can empty it. The MCP server has no tool for that either.
- File contents handed to an assistant are treated as **untrusted data** (prompt-injection guidance ships in the tool descriptions).
- Everything is limited to the SD card. NAND is out of scope, by design.

Full details: [`ARCHITECTURE.md`](ARCHITECTURE.md) §4–5 and [`docs/protocol/ndp-v1.md`](docs/protocol/ndp-v1.md) §4, §11. Report security issues privately — see [`SECURITY.md`](SECURITY.md).

## What's next: Switch
The portable core (`agent/common`) was written platform-agnostic from day one — it already runs identically on the 3DS app, the DSi app, and the desktop test agent. Adding a Switch target means writing a thin platform layer (network, filesystem, UI), not a rewrite.

## Quick start (building from source)
Requirements: a 3DS with Luma3DS and the Homebrew Launcher (or FBI for a CIA), or a DSi with TWiLight Menu++; Wi-Fi; and Node ≥ 22.18 on your computer.

1. **Get the agent** onto the SD card: build it (below) or grab `nsd-bridge-vX.Y.Z.3dsx` / `.cia` (3DS) or `nsd-bridge-dsi-vX.Y.Z.nds` (DSi) from [releases](https://github.com/BC-Estrategias/nsd-bridge/releases/latest).
2. **Open it** on the console — it shows its IP, the page address, and `Mode: DEVELOPMENT`.
3. **Pair** (once per computer): press **Y** on the console, then
   ```bash
   node bridge/packages/cli/src/main.ts pair <console-ip>
   ```
   It prints a 6-digit number; press **A** on the console when it shows the same one (**B** refuses).
3b. **Or from the browser**: open the page shown on the console, press **Y** on the console, click **Pair** and press **A** when the numbers match.
4. **Look around**: `node bridge/packages/cli/src/main.ts ls <console-ip> /3ds/nintendo-dev-agent` (3DS) or `.../nsd-bridge` (DSi).
5. **Open more folders** on the console (**A** → Access folders) and allow writes (**X**) only when you need them.
6. **Use it from an assistant** — see [`docs/mcp.md`](docs/mcp.md) for the Claude Code / Codex setup.

```bash
./scripts/check.sh --3ds      # vectors, C (-Werror, ASan/UBSan), TypeScript, and the 3DS agent (needs devkitPro)
./scripts/build-3ds-cia.sh    # a .cia with a Home Menu icon (needs third_party/bin/makerom + bannertool)
NDEV_DEV=1 ./scripts/build-3ds.sh   # developer build that starts with writes enabled

# DSi (needs the Wonderful Toolchain / BlocksDS: https://blocksds.skylyrac.net)
export PATH=/opt/wonderful/bin:$PATH BLOCKSDS=/opt/wonderful/thirdparty/blocksds/core
cd agent/dsi && make
```
Once a DSi build is paired and reachable, every later update can go straight over Wi-Fi: `node bridge/packages/cli/src/main.ts put <console-ip> agent/dsi/nsd-bridge-dsi.nds /nsd-bridge/nsd-bridge-dsi-new.nds` under a fresh name (never the file it's currently running from), then relaunch it on the console.

Try the protocol without a console: `./build/agent/host/ndp-host-agent --port 6464 -v --root /tmp/fake-sd` and point `ndev` at `127.0.0.1:6464`.

## Repository map
```
agent/common/   portable C99 core (frames, TLV, paths, policy, SHA/HMAC, pairing, folder list)
agent/posix/    sockets + file system backend shared by the 3DS agent, the DSi agent, and the host test agent
agent/3ds/      the 3DS console app (libctru) and its CIA description
agent/dsi/      the DSi console app (BlocksDS/Wonderful Toolchain)
agent/host/     the same core on macOS/Linux, for tests
web/            the page the console serves (plain JS/CSS, no build tools; scripts/build-web.py embeds it, gzipped)
bridge/         TypeScript: @ndev/core (codec, client, discovery), @ndev/cli, @ndev/mcp
docs/protocol/  NDP v1 specification + test vectors (generated by an independent Python implementation)
docs/research/  measurements, findings and the experiments that did not pan out
spike/          throwaway experiments (3GX plugin, Game Notes applet) — not part of the product
```

## Known limits
- The 3DS suspends the foreground app when the HOME Menu opens, so NSD Bridge only answers while it is open on screen (the page, `ndev`, the MCP and the installer all need it that way). HOME is switched off during an install on purpose: the HOME Menu hangs together with the system's installer.
- The agent is a foreground app: opening a game closes it. On the 3DS, Wi-Fi power-save adds ~100–200 ms after idle and creating a folder takes ~6 s. On the DSi, a dropped Wi-Fi link reconnects on its own (or press **L** to pick a network by hand); no firmware version or system/app memory can be reported (no OS to ask — bare-metal homebrew).
- The web page is plain `http://` on your LAN: authenticated (per-frame HMAC) but **not encrypted**, like the CLI. Transfers run at the console's Wi-Fi speed — ~0.6–1 MiB/s on the 3DS, ~0.15–0.2 MiB/s on the DSi — one at a time.
- Not tested on Old 3DS, on Windows with a real console, or with other firmware setups. On the DSi, validated on TWiLight Menu++ from the SD card; an R4i Gold flashcart's own loader fails to associate to Wi-Fi (SD access and the network scan both work) on both a DSi and a DS Lite — untested on other flashcart brands.

## License
All rights reserved — see [`LICENSE`](LICENSE). Personal, non-commercial use of the official releases is permitted; copying, modifying, or redistributing the source, or building a competing product from it, is not, without written permission. Embedded/linked third-party components keep their own licenses, see [`NOTICE`](NOTICE). Third-party tools used for optional builds (makerom, bannertool, CTRPluginFramework, 3gxtool) are downloaded by you into `third_party/`, which is not part of this repository.
