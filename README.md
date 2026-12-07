# Tonex One Knob

A one-knob controller for the **IK Multimedia ToneX One** (v1, no
Bluetooth), on a Waveshare **ESP32-S3-LCD-1.47B**. The ESP32 is the USB
host: the pedal plugs straight into the board's USB-C port, a rotary
encoder drives the menu on the 320×172 screen, and an Android phone can
control everything too, over Wi-Fi or Bluetooth.

![knob screens](docs/screens.png)

<img src="docs/phone.jpg" alt="phone app" width="280">

## What it does

- **Home**: the pedal's three preset slots **A / B / C** as big tabs (live
  slot filled in its preset colour), the focused slot's preset name, and
  volume / bypass status. Built to be read from standing height: nothing
  smaller than 16 px, navigation text at 20–28 px.
- **Slot page**: load any of the 20 presets into the slot, and open each
  block of the chain: Noise Gate, Compressor, EQ, Amp, Cabinet,
  Modulation, Delay, Reverb.
- **Block page**: every parameter of the block. Pressing a value opens a
  full-screen editor (48 px value, wide bar) with knob acceleration;
  changes go to the pedal as you turn.
- **Settings**: master volume, input trim, bypass, tempo source and BPM,
  tuning reference, cab sim bypass, direct monitor; phone connection
  (Wi-Fi / Bluetooth on/off, pairing codes, new password); brightness,
  display colours, screen flip, knob direction; pedal link status.
- **Phone app**: the same control from a phone browser (below).
- Knob turns on the pedal itself, and changes made from the phone, show
  up on the screen at once. The RGB LED shows the live preset's colour.

The pedal only edits the parameters of the **active** preset, so opening
a slot's page makes that slot live first.

## Controls

| Input | Action |
| --- | --- |
| Turn | move focus / change value |
| Press | open, select, start/finish editing. On Home, a slot that isn't live is made live; press it again to open it |
| Long press | on Home, open a slot without switching first. Elsewhere: back |
| BOOT button | back |
| Hold BOOT | toggle bypass, from any screen |

## Display colours

If colours on the panel look wrong (red shows as blue, everything looks
inverted or noisy), open **Settings › Colors**: five swatches labelled
RED, GREEN, BLUE, GREY, WHITE. Turn the knob through the 8 modes (panel
inversion × red/blue order × byte order) until each swatch matches its
name, then press to keep it. Back leaves the old mode.

### Contrast

Text on the knob and in the phone app meets WCAG 2 contrast: 7:1 for
text up to 20 px, 4.5:1 for text 24 px and up, 3:1 for dots, outlines
and filled bars. Preset and block colours come from the pedal, so they
are adjusted at runtime: coloured text is lightened until it reaches
the target, and filled areas pick black or white text by measured
contrast (lightened too if neither reaches it). Live slot tabs carry
only large text, so they keep stronger colours.
`tools/contrast_audit.py` checks every colour pair against these rules:

```bash
python3 -I tools/contrast_audit.py
```

## Phone control

The knob runs a Wi-Fi access point and a Bluetooth LE service. Both carry
the same JSON API (`src/net/api.h`) to the same phone app (`web/`, built
into one file the knob serves: no internet or app store needed).

**Over Wi-Fi** (any phone):

1. On the knob: **Settings › Connect phone**. Page 1 is a QR code that
   joins the knob's Wi-Fi (`ToneX-Knob-XXXX`, WPA2, random password).
2. Turn to page 2: a QR code that opens `http://192.168.4.1` with the PIN
   filled in. (Or open that address, tap *Connect over Wi-Fi* and type
   the 6-digit PIN.)
3. If Android says the network has no internet, choose to stay connected.

**Over Bluetooth** (Chrome on Android): Web Bluetooth only works in
secure (https) pages, so the copy served at `http://192.168.4.1` can't
use it. Host the app on https (Netlify, below), open it in Chrome, tap
*Connect over Bluetooth*, pick `ToneX Knob XXXX`, and type the 6-digit
code the knob shows when Android asks. The phone stays paired. The hosted
copy is Bluetooth only: no PIN field, no Wi-Fi button.

**Reloading the page** reconnects the way it was last connected, and
stays on the same view (`#/presets/a`, `#/chain/amp`, `#/settings`). Over Wi-Fi this
uses the saved PIN. Over Bluetooth it needs the browser to let the site
reuse the knob without the device picker (`navigator.bluetooth.getDevices()`):
where that's missing, the connect view says to tap *Connect over
Bluetooth* and pick the knob again (no pairing code: the phone stays
paired). *Disconnect*
in the pedal settings forgets the connection, so a reload stays on the
connect view.

### Hosting the app on Netlify

The hosted copy is its own Vite build (`npm run build:site`): the same
app plus a web app manifest, icons, a service worker and a `_headers`
file with a strict Content-Security-Policy (no third-party content, the
inline script allowed by its hash, network access only to the site
itself), written to `site/`. Two scripts in the project root:

```bash
./build-web.sh
```

builds both copies (`web/dist/` for the knob, `site/` for Netlify),
installing the pinned packages first if needed.

```bash
./deploy-netlify.sh
```

builds, then runs `npm run deploy` in `deploy/`: the Netlify CLI
(pinned and reviewed, telemetry off) uploads `site/` to production.
Once, before the first deploy:

```bash
./deploy-netlify.sh login
```

```bash
./deploy-netlify.sh link
```

`login` opens the browser to sign in to Netlify (the CLI keeps the
token in the macOS Keychain, or in `~/Library/Preferences/netlify/` as
a fallback); `link` picks an existing site or
creates one and remembers it in `.netlify/state.json` (not committed).
`./deploy-netlify.sh status` shows both.

Other ways: drop the `site/` folder on app.netlify.com/drop (or on the
site's *Deploys* tab), or connect a Git repository: `netlify.toml` runs
the same build (Node 24, `npm ci` from the lockfile, install scripts
off) and publishes `site/`.

**Installing on the phone**: open the `https://….netlify.app` address in
Chrome on Android and tap **Install app** (on the connect screen, or in
the pedal settings), or use Chrome's menu › *Install app*. It then
opens from the home screen like any app, full screen, **without
internet** (on stage, in airplane mode with Bluetooth on): the service
worker keeps the page and icons on the phone. When the phone is online
it loads the latest deploy and replaces its copy.

The knob's own copy (`http://192.168.4.1`) has no service worker:
browsers allow them only on https, and the knob serves it anyway.

The icons are drawn by `python3 -I tools/make_icons.py` into
`web/public/icons/`.

Security: the access point uses a random WPA2 password, and the web app
must also send a random 6-digit PIN (5 wrong tries close the
connection). Bluetooth needs an authenticated, encrypted pairing (passkey
shown on the knob, Secure Connections, bonded). **Settings › New
password** makes a new Wi-Fi password and PIN. Both links can be switched
off in Settings.

### Working on the app

`web/` is a Vite + TypeScript + Preact project. Every package is pinned
and was reviewed (SECURITY_CHECK.md); `web/.npmrc` turns install scripts
off. `npm run build` type-checks and writes one self-contained
`web/dist/index.html` (script and styles inlined) for the firmware;
`npm run build:site` writes the installable hosted copy to `site/`.

| Path | What |
| --- | --- |
| `src/api/types.ts` | the knob's JSON messages, typed |
| `src/api/links.ts` | Wi-Fi (WebSocket) and Bluetooth LE transports |
| `src/api/store.ts` | app state, commands to the knob, `useStore()` |
| `src/lib/color.ts` | contrast rules for pedal colours (as `src/ui/theme.h`) |
| `src/components/` | views: connect, main (slots, the live preset with the Master knob, chain), preset list, chain block (with Revert), pedal settings; `ViewHeader` is their shared top bar |
| `src/lib/route.ts` | view URLs in the hash: `#/` main, `#/presets/a` preset list for slot A, `#/chain/amp` a chain block, `#/settings` |
| `src/styles.css` | the whole stylesheet; two columns from 900 px wide |
| `sw.js`, `public/` | service worker, manifest and icons (hosted build only) |

Dev mode: start the dev server from the project root and open
http://127.0.0.1:5174. Edits reload the page, and Bluetooth works from
there as it is.

```bash
./dev-web.sh
```

To use the Wi-Fi option over the USB cable instead, give the knob's serial
port (`ls /dev/cu.usbmodem*`). The script also starts the bridge
(`tools/web_bridge.py`), and the dev server forwards `/ws` to it, so edits
reload while the app stays connected to the firmware. Ctrl-C stops both.

```bash
./dev-web.sh /dev/cu.usbmodem14401
```

## Wiring

![Wiring diagram](docs/wiring.svg)

See [docs/HARDWARE.md](docs/HARDWARE.md) for the full pin map and the
schematic notes.

```
KY-040 +   -> 3V3          5 V supply + -> VBUS (header)
KY-040 GND -> GND          5 V supply - -> GND
KY-040 CLK -> IO6          ToneX One    -> USB-C port
KY-040 DT  -> IO5
KY-040 SW  -> IO4
```

The header VBUS pin is wired straight to the USB-C VBUS, so the 5 V supply
powers both the board and the pedal. **Never connect a computer to the
USB-C port while the header supply is on.**

## Two modes, chosen at boot

| At power-up the USB-C port sees… | Mode |
| --- | --- |
| a computer | **Dev mode**: the pedal is simulated in firmware (20 presets, full state). The serial port is a console: logs, keys that act as the knob, screenshots. |
| anything else (the pedal) | **USB host mode**: talks to the ToneX One. Logs go to the header TXD pin (GPIO43, 115200 8N1). |

Once in host mode the USB-C port is no longer a serial port. To flash
again: unplug the pedal and the 5 V supply, connect the computer, hold
**BOOT**, tap **RST** (or plug in while holding BOOT), release BOOT.

## Build and flash

Needs PlatformIO (`~/.platformio/penv/bin/pio`) and Node 22.23.5, the
version in `.nvmrc` (`nvm install`; the root scripts switch to it with
nvm on their own, Netlify reads it too).
Everything they pull is pinned and was reviewed: see
[SECURITY_CHECK.md](SECURITY_CHECK.md). Build the phone app first: the
firmware embeds `web/dist/index.html`, and the build stops if that file
is missing or older than `web/src`.

```bash
./build-web.sh
```

```bash
pio run -e s3-lcd-147b -t upload --upload-port /dev/cu.usbmodem14401
```

Three firmware builds share this repo:

| Build | Board | What it is |
|---|---|---|
| `s3-lcd-147b` | Waveshare ESP32-S3-LCD-1.47B | the knob: screen and rotary encoder, wired to the pedal |
| `s3-hub` | ESP32-S3 dual USB-C board, no screen | the hub: wired to the pedal, controlled from the app and the remote |
| `s3-remote` | Waveshare ESP32-S3-Touch-LCD-1.54 | the remote: a touch screen that controls the pedal through the hub over Bluetooth |

The hub needs its Bluetooth pairing code in `.env` (git-ignored): copy
`.env.example` and set `PAIRING_CODE` to six digits. The build stops
without it, or with an easy one.

```bash
pio run -e s3-hub -t upload --upload-port /dev/cu.usbmodem5C850653841
```

```bash
pio run -e s3-remote -t upload --upload-port /dev/cu.usbmodem14401
```

### Pairing with the hub

The hub has no screen, so it takes a fixed code (from `.env`), and only
while its pairing is open:

- **Nothing paired yet:** pairing is open on its own. Pair the remote and
  a phone; it closes 2 minutes after the last one.
- **Adding a device:** *Pair a new device* in the app's Pedal settings,
  or in the remote's settings, opens it for one device, 2 minutes.
- **Stop pairing** closes it; 3 wrong codes close it too.
- **Locked out** (no paired device left): hold the hub's BOOT button 10 s.
  It forgets every paired device and pairing opens again.

The hub keeps 3 paired devices (a limit of the core's Bluetooth library):
the app's Pedal settings lists them, with *Forget*. A phone and the remote
can be connected at once; both see every change.

### The remote

First start: *Find hubs*, tap the hub, enter its code. After that it
reconnects by itself.

- **Battery:** top right of the main screen: charge and a bolt while
  charging (red at 15 % and below); Settings shows the voltage.
- **Main screen:** slots A/B/C in the preset colours (tap one to switch;
  tap the live one again to edit the preset), the live preset's name, and
  three large buttons: **Bypass**, **Presets** (load one into the live
  slot) and **Volume** (shows the master volume).
- **Editing:** the preset's signal chain, each block with its summary and
  on/off; a block lists its parameters (a switch flips with a tap); a
  parameter opens full screen: value, slider, and -/+ one step, or the
  list of choices.
- **Volume:** full screen, with a slider and -/+ one step (0.1).
- **Settings:** screen brightness (10-100 %), dim after (default 1 min)
  screen off after (default 5 min) and sleep after (default 30 min), all
  kept across restarts; the
  hub's pairing (Pair a new device / Stop pairing),
  pair another hub, forget this hub.
- **Waking:** a touch or a button press wakes a dimmed or dark screen
  and does nothing else (holding PWR still powers off).
- **Deep sleep:** after the sleep time untouched (never while plugged
  into a computer) it disconnects and sleeps; touch can't wake it then,
  PWR or PLUS does (the press does nothing else). It reconnects in about
  a second.
- **Buttons:** BOOT and PLUS, press and hold, are set in Settings >
  Buttons (bypass, next/previous slot, slot A/B/C, volume +/-1,
  next/previous preset, volume screen, nothing). Defaults: BOOT bypass,
  PLUS next slot, PLUS hold previous slot. PWR is fixed: back, hold to
  power off on battery.

Its console (115200), for tests: `h` find hubs, `p` and six digits pair
with the first one found, `f` forget the hub, `n` next slot, `b` bypass,
`v` volume up, `m` show the state, `1`-`9` open a screen (`9` brightness), `+` `-` press the
open editor's buttons, `?` log its value, `c` the battery, `D` `O` the dim and screen-off lists, `K` buttons, `S` the sleep list, `Z` deep sleep for 10 s, `w`-`z` run BOOT/PLUS press/hold, `s` screenshot (for
`tools/screenshot.py`), `r` reboot.

Protocol unit tests run on the computer, no board needed:

```bash
sh tools/test_protocol.sh
```

## Dev console (dev mode)

Open the port at 115200 and press `h`. Keys: `[` `]` turn, `{` `}` fast
turn, `p` press, `P` long press, `b` back, `B` bypass, `s` screenshot,
`m` model dump, `i` encoder pin levels, `u` unplug/replug the simulated
pedal, `k` turn a knob on the simulated pedal, `l` list Bluetooth paired
devices, `X` forget them all, `r` reboot. The same keys work on the UART
console in host mode.

**Pedal link diagnostics** in the app: *Pedal settings › Diagnostics*
shows what the knob's pedal port sees (`Waiting for ToneX One`, `Not a
ToneX One (VID:PID)`...), how far reading the pedal got, frame and error
counts, and messages lost on the way to the phone. *Copy diagnostics*
(or *Raw data*) gives the same as JSON. Until the pedal is ready, every
view says which stage it's at instead of "Syncing".

Lines starting with `@` are JSON API messages (`@{"cmd":"hello"}`), so
the phone app can run on the computer against the real firmware, without
joining the knob's Wi-Fi:

```bash
python3 -I tools/web_bridge.py /dev/cu.usbmodem14401
```

then open http://localhost:8780 (any PIN works over the bridge's serial
link). It serves the built app; for live editing see *Working on the app*.

Screenshots, driven from the computer:

```bash
python3 tools/screenshot.py /dev/cu.usbmodem14401 =home 'p=slot' ']]]]p=amp'
python3 tools/contact_sheet.py shots/sheet.png shots/home.png shots/slot.png shots/amp.png
```

## First test with the real pedal

1. Flash, unplug the computer. Wire the encoder and the 5 V supply.
2. Plug the ToneX One into the USB-C port, then power on. (Order doesn't
   matter; hot-plugging is handled.)
3. Home should go from *Waiting for ToneX One* to the three slots with real preset
   names within a second or two. If not, read the UART log on TXD:
   `[USB]` lines say what was found on the bus (`Unsupported device`,
   claim errors, …).
4. Check, in order: slot switching (pedal follows), loading a preset into
   B, an amp gain change (audible), a pedal knob turn (screen follows),
   master volume, bypass.
5. Phone: join the knob's Wi-Fi from Settings › Connect phone and open
   the app; then try Bluetooth from Chrome on Android.
6. Things not yet confirmed on real hardware (they are from the reference
   project or the protocol's structure, not from this pedal):
   - the USB enumeration and claim path on this board;
   - knob turns on the pedal being reported live (else press *Resync*);
   - the screen orientation (Settings → *Flip screen*), colours
     (Settings → *Colors*) and knob direction (*Reverse knob*);
   - the phone app over real Wi-Fi and Bluetooth (tested here over the
     serial bridge, which runs the same API code but not the HTTP/BLE
     transports).

## Credits

The ToneX One protocol was worked out by Greg Smith in
[Builty/TonexOneController](https://github.com/Builty/TonexOneController)
(Apache-2.0); this project re-implements it. See [NOTICE](NOTICE).
