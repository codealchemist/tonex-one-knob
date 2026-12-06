#!/usr/bin/env bash
# Starts the phone app's dev server (Vite, web/) at http://127.0.0.1:5174;
# edits reload the page. Bluetooth works from there as it is.
#
#   ./dev-web.sh                          dev server only
#   ./dev-web.sh /dev/cu.usbmodem14401    plus the USB bridge to the knob
#                                         (tools/web_bridge.py), for the
#                                         Wi-Fi option over the cable
#
# Installs the pinned packages first when they're missing or the lockfile
# changed (npm ci, install scripts off: see web/.npmrc).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"

. "$ROOT/tools/use-node.sh"  # Node version from .nvmrc
cd "$ROOT/web"

if [ ! -d node_modules ] || [ package-lock.json -nt node_modules/.package-lock.json ]; then
  npm ci
fi

if [ $# -gt 0 ]; then
  if [ ! -e "$1" ]; then
    echo "No serial port $1. Plugged in? Try: ls /dev/cu.usbmodem*" >&2
    exit 1
  fi
  python3 -I "$ROOT/tools/web_bridge.py" "$1" &
  BRIDGE=$!
  trap 'kill "$BRIDGE" 2>/dev/null || true' EXIT
fi

npm run dev
