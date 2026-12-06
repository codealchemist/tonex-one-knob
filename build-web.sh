#!/usr/bin/env bash
# Builds both copies of the phone app with Vite (web/):
#   web/dist/index.html  the knob's copy; the firmware build embeds it
#   site/                the hosted copy for Netlify: installable, works
#                        offline, with its security headers (_headers)
# Installs the pinned packages first when they're missing or the lockfile
# changed (npm ci, install scripts off: see web/.npmrc).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"

. "$ROOT/tools/use-node.sh"  # Node version from .nvmrc
cd "$ROOT/web"

if [ ! -d node_modules ] || [ package-lock.json -nt node_modules/.package-lock.json ]; then
  npm ci
fi
npm run build
npm run build:site
echo "Built web/dist/index.html (knob) and site/ (Netlify)."
