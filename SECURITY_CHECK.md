# Security check

Every external tool, package or piece of code is checked **before** it is run
or built into the firmware. Being well known, official, or documented as
trusted is not a reason to skip it. Re-run the check whenever a version
changes, and add a row to the log below.

## Procedure

1. **Inventory** — list exactly what will execute: on the host (CLIs,
   build scripts, compilers, Python packages pulled in by build hooks) and on
   the device (libraries compiled into the firmware).
2. **Provenance** — where it comes from, who publishes it, and the exact
   version. Ranges (`^`, `>=`) are not allowed in this project: pin exact
   versions or URLs.
3. **Integrity** — compare what was downloaded against the publisher's own
   release: published SHA256 digest of the archive, then a file-by-file
   SHA256 comparison of what was actually installed.
4. **Host-side code review** — anything that runs on the development machine
   at build/install time (platform builders, `extraScript`s, install hooks)
   is read and grepped for network access, subprocess calls, package
   installs, `eval`/`exec`, encoded blobs. Every hit gets an explanation.
5. **Firmware-side review** — libraries compiled into the firmware: no
   build-time scripts, licence compatible, no networking we didn't ask for.
6. **Reference code** — repositories read for protocol knowledge are cloned
   into a scratch directory with hooks disabled and **never built or run**.
   Their code is not copied into this repo; the protocol knowledge is
   re-implemented and credited.
7. **Record** — add the result to the log below, including anything that was
   accepted as a known risk.

## Log

### 2026-12-05 — initial setup

| Item | Runs on | Source | Result |
|---|---|---|---|
| PlatformIO Core 6.2.0 (`~/.platformio/penv`) | host | already installed | Existing tool; not re-installed. |
| pioarduino `platform-espressif32` **55.03.311** | host (build scripts) | github.com/pioarduino/platform-espressif32 release zip | Reviewed `platform.py`, `builder/*.py`, `builder/frameworks/*.py`. Findings below. |
| `toolchain-xtensa-esp-elf` 14.2.0_20260121 | host (compiler) | pioarduino zip is only a manifest (`tools.json`); the compiler itself is fetched from **github.com/espressif/crosstool-NG** release `esp-14.2.0_20260121` | Manifest SHA256 for macOS x86_64 = `02e5e342…26d4b2eeb`, equal to GitHub's published digest of the official asset. Downloaded the official tarball separately (hash matched) and compared all **3856 installed files by SHA256: 0 differences**. ✅ |
| `tool-xtensa-esp-elf-gdb` 17.1 | host (debugger, only when debugging) | pioarduino registry, pulled automatically with the toolchain | Not executed by builds or uploads. Not reviewed further; review before using a debugger. |
| arduino-esp32 core **3.3.11** + libs (ESP-IDF 5.5.5) | firmware | github.com/espressif/arduino-esp32 release, already installed | Espressif official. Provides `usb_host`, `esp_lcd` (ST7789) and NVS, so **no extra USB or display library is needed**. |
| esptool **5.3.0** | host (flashing) | already installed (pioarduino registry) | Existing tool. Used read-only to identify the board and back up its flash before any write. |
| **LVGL 9.5.0** | firmware | PlatformIO registry `lvgl/lvgl@9.5.0` | Compared to the official `v9.5.0` tag tarball from github.com/lvgl/lvgl: registry copy is a strict subset (docs/tests/images omitted), **0 differing files**. `library.json` has no `extraScript`/scripts. MIT. ✅ |
| Builty/TonexOneController @ `0a9a0fe` | — (reference only) | github.com/Builty/TonexOneController, Apache-2.0 | Cloned to a scratch dir with `core.hooksPath=/dev/null`, read only, never built or run. Protocol re-implemented in `src/tonex/protocol.*` with credit. |
| MKlimenko/PyTonexControl | — (reference only) | GitHub, Apache-2.0 | Cloned, read only. Derivative of the above; nothing used. |
| Waveshare ESP32-S3-LCD-1.47B schematic + demo zip | — (reference only) | files.waveshare.com (official) | Read only, never built. Pins, panel offsets and init sequence taken from them (docs/HARDWARE.md). |
| ESP32 core components for phone control: `WiFi`, `DNSServer`, `ESPmDNS`, `BLE` (NimBLE), ESP-IDF `esp_http_server` (WebSocket) | firmware | part of arduino-esp32 **3.3.11** / ESP-IDF 5.5.5, already installed and checked above | No new download. Confirmed in the core's `sdkconfig`: `CONFIG_HTTPD_WS_SUPPORT=y`, `CONFIG_BT_NIMBLE_ENABLED=y` with `SM_SC` (Secure Connections) and `NVS_PERSIST` (bonds). |
| LVGL `qrcode` (lib/qrcode) | firmware | inside the LVGL 9.5.0 tree compared above | Enabled with `LV_USE_QRCODE`; no new files. MIT. |
| `web/` phone app (source) | phone browser | written in this project | Preact + TypeScript, built into one self-contained file: no CDNs, fonts or other external requests at run time. Served gzipped from the firmware and hosted on Netlify. |
| `tools/*.py`, `tools/test_protocol.sh` | host | written in this project | Python standard library only (termios, zlib, gzip, base64, socket, hashlib), no packages installed; `embed_web.py` runs as a PlatformIO pre-build script (reads `web/dist/index.html`, never runs npm); `web_bridge.py` listens on 127.0.0.1 only; `contrast_audit.py` only reads the project's sources; `make_icons.py` draws the app icons (PNG via zlib); the test script runs the system C++ compiler on our own sources. Run with `python3 -I`. |
| Netlify hosting of the phone app | Netlify (static files) | netlify.com | Deployed from here with the Netlify CLI (`deploy/`, reviewed below); no Netlify build plugins. The security headers come from our Vite config. The hosted page talks to the knob over Bluetooth only; its CSP allows network access only to its own site (`connect-src 'self'`, for the service worker that caches the app) and no third-party content. |
| `build-web.sh`, `deploy-netlify.sh` | host | written in this project | Bash wrappers: `npm ci` (lockfiles, scripts off), the two Vite builds, the Netlify CLI's `login` / `link` / `status` / `deploy` via `deploy/package.json`. |

**Findings in the pioarduino platform scripts (accepted, with mitigations):**

- `builder/penv_setup.py` installs Python packages into PlatformIO's own venv at
  build time with **unpinned lower bounds** (`cryptography>=45.0.3`, `rich>=14`,
  …). Mitigation: all of them were already present (`pip list` checked), and
  the installer only installs what's missing, so a build here fetches
  nothing new. A new machine would fetch the then-latest versions: run this
  check there.
- `install_pio_lock()` installs `pio-lock` from a **personal GitHub repo**
  (`m-mcgowan/pio-lock@v0.2.0`). Only runs when `custom_pio_lock = true` in
  `platformio.ini`. **Never set that option.**
- `install_freertos_gdb()` installs the `freertos-gdb` PyPI package (unpinned)
  into each GDB tool package that's present. The Xtensa GDB package is now
  present, so the next platform configure may fetch it. It's Espressif's
  package and only loaded by GDB, which this project doesn't run. Accepted.
- `subprocess` use elsewhere (`main.py`, `platform.py`) runs esptool,
  esp-idf-size, esp-coredump and toolchain `--version` checks only.

No other external code is executed. The host-side test (`tools/test_protocol.sh`)
and screenshot tool (`tools/screenshot.py`) are this repo's own code and use
only the system compiler and Python's standard library.

### 2026-12-06 — phone app on Vite + TypeScript + Preact

| Item | Runs on | Source | Result |
|---|---|---|---|
| Node 24.22.0 + npm 11.19.1 | host | already installed (nvm) | Existing tool; not re-installed. |
| `preact` **11.2.0** | phone browser (bundled into the app) | npm registry, published 2026-11-06 | Registry signature and npm provenance attestation (built from github.com/preactjs/preact by its CI) verified. No dependencies, no install scripts. MIT. |
| `vite` **8.3.8** (build/dev server) | host | npm registry, published 2026-11-11 | Signature + attestation verified. Pulls `rolldown` 1.2.19 (+ native `@rolldown/binding-darwin-x64`, attested), `lightningcss` 1.33.0 (+ native `lightningcss-darwin-x64`, signed, **no attestation**), `postcss` 8.5.33, `tinyglobby`, `fdir`, `picomatch`, `picocolors`, `nanoid`, `source-map-js`, `detect-libc`, `@oxc-project/types`, `fsevents` (macOS file watching). MIT / ISC / MPL-2.0 / BSD-3. |
| `typescript` **7.0.2** (type check) | host | npm registry, published 2026-07-08 | Signed, **no attestation**. A launcher that runs the native compiler from `@typescript/typescript-darwin-x64` (signed). Apache-2.0. |

Checks, in a scratch directory before anything entered the project:

- **Version choice**: the newest releases were hours to days old
  (vite 8.4.1, preact 11.3.0). Fresh releases are the usual target of npm
  supply-chain attacks, so the pins are releases at least two weeks old,
  and the whole tree was resolved with `npm install --before=2026-11-22`
  so no transitive package is newer either.
- **Install scripts**: installed with `ignore-scripts=true` (kept in
  `web/.npmrc`). One package declares one (`fsevents`, ships a prebuilt
  binary); it never ran.
- **Integrity**: npm checks every tarball against the lockfile's SHA-512.
  `npm audit signatures`: 19 of 19 packages have valid registry
  signatures, 10 also carry provenance attestations. The project's
  `package-lock.json` is identical (names, versions, integrity) to the
  reviewed scratch tree.
- **Host-side code review**: grepped everything that runs at build time
  for subprocesses, network access and dynamic code. Hits and why they
  are acceptable: Vite's `http`/`https`/`net` use is the dev server and
  its proxy (127.0.0.1, only to the bridge we configure); `fetch` in Vite
  loads `?init` WebAssembly URLs (unused here); `new Function` in Vite
  evaluates local config values and in Rolldown builds AST visitors from
  fixed code; `child_process` in Vite launches an editor on Windows,
  in Rolldown checks for musl via `ldd` on Linux and installs a binding
  only inside WebContainers, in `detect-libc` reads the C library on
  Linux, and in `typescript` starts its native compiler. No telemetry,
  no network access during `vite build`.
- **Accepted risk**: the native binaries of `lightningcss` and
  `typescript` have registry signatures but no provenance attestation,
  so their link to the public source can't be checked mechanically.
- **Updating**: change the exact versions in `web/package.json`, install
  with `--before=<two weeks ago>` in a scratch directory, repeat these
  checks, then copy the lockfile.

### 2026-12-06 — Netlify CLI for deploys

| Item | Runs on | Source | Result |
|---|---|---|---|
| `netlify-cli` **27.20.1** | host (`deploy/`, run by `deploy-netlify.sh`) | npm registry, published 2026-11-19 | 944 packages, 285 MB. Kept apart from the app in `deploy/` with its own lockfile, so app builds (and Netlify's Git builds) never install it. MIT. |

Checks, in a scratch directory first:

- **Version choice**: newest release at least two weeks old; the tree
  resolved with `npm install --before=2026-11-22`. `deploy/package-lock.json`
  is identical (names, versions, integrity) to the reviewed tree.
- **Integrity**: `npm audit signatures`: 944 of 944 packages have valid
  registry signatures, 194 also carry provenance attestations.
- **Install scripts** (`ignore-scripts=true` in `deploy/.npmrc`, none
  ran): `netlify-cli` (shell completion and a welcome message, read in
  full), `esbuild` (checks its binary; the platform package is installed
  anyway), `unix-dgram` (native syslog binding, optional, left unbuilt).
- **Native code**: `esbuild`, `sharp` (images), `@napi-rs/keyring`,
  `@netlify/local-functions-proxy`: used by the CLI's local dev and
  functions features, not by `login`, `link`, `status` or `deploy`.
- **Telemetry**: the CLI sends usage and error reports to
  analytics.services.netlify.com unless `NETLIFY_TELEMETRY_DISABLED` is
  set (read in `dist/utils/telemetry/utils.js`); every script in
  `deploy/package.json` sets it. No update check against npm.
- **Credentials**: `netlify login` stores the token in the macOS
  Keychain (through `@napi-rs/keyring`); a token in the older plain
  `~/Library/Preferences/netlify/config.json` is still read, and the CLI
  offers to move it to the Keychain only when asked interactively.
  `link` stores only the site id in `.netlify/state.json`.
- **Malware scan** of all 11,013 JS/JSON/shell files for decoded-code
  `eval`/`Function`, credential paths, chat webhooks and paste sites,
  crypto wallets, `curl | sh`: only credential-path hits, all benign
  (`global-directory`, `@pnpm/npm-conf` read npm's own `.npmrc`;
  `lambda-local`, the local functions emulator, reads `~/.aws/credentials`
  when emulating AWS Lambda, which our deploy never does; two test files).
- **Accepted risk**: 944 packages can't be read line by line. The
  mitigations are the two-week cooldown, signatures, no install scripts,
  telemetry off, the scan above, and running only four commands of it.

### 2026-12-06 — Node version pinned in `.nvmrc`

| Item | Runs on | Source | Result |
|---|---|---|---|
| Node **22.23.5** (latest 22.x, LTS "Jod", released 2026-11-11, a security release) | host | already installed with nvm (Homebrew nvm, which checks downloads against nodejs.org's SHASUMS256) | Existing tool; not re-installed. `build-web.sh` and `deploy-netlify.sh` switch to it through `tools/use-node.sh`; Netlify reads `.nvmrc`. The app builds byte-identical under Node 22 and 24. |


### 2026-12-06 — ESP-IDF USB enumerator vendored (`src/tonex/idf_enum/`)

| Item | Runs on | Source | Result |
|---|---|---|---|
| ESP-IDF **v5.5.5** `components/usb/enum.c` and `private_include/{enum,hcd,hub,usb_private,usbh}.h` | ESP32 (compiled into the firmware) | `raw.githubusercontent.com/espressif/esp-idf/v5.5.5/…`; the tag object (ff1bac0a) points to commit b774170ff46, the commit the pinned core's `esp-idf` line in `versions.txt` names, so it is the source of the `libusb.a` we already link | Read: the enumeration state machine and the control requests it sends; no network, storage or crypto code, no I/O beyond the USB host stack's own calls. One change: the enumerator's descriptor limit, 256 → 2048 bytes. Apache-2.0 header kept. A version check stops the build if the core's IDF changes. |
