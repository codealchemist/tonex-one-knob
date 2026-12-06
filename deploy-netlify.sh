#!/usr/bin/env bash
# Deploys the hosted phone app (site/) to Netlify with the Netlify CLI,
# pinned and reviewed in deploy/ (SECURITY_CHECK.md). Telemetry is off.
#
#   ./deploy-netlify.sh login    once: log in (opens the browser)
#   ./deploy-netlify.sh link     once: pick or create the Netlify site
#   ./deploy-netlify.sh status   who is logged in, which site is linked
#   ./deploy-netlify.sh          build both copies of the app, deploy site/
#
# The login is kept by the CLI in ~/Library/Preferences/netlify/, the
# linked site in .netlify/state.json (not committed).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
here="$ROOT"

. "$ROOT/tools/use-node.sh"  # Node version from .nvmrc
cd "$here/deploy"

# Install the pinned CLI when missing or when the lockfile changed.
if [ ! -d node_modules ] || [ package-lock.json -nt node_modules/.package-lock.json ]; then
  npm ci
fi

case "${1:-deploy}" in
  login | link | status)
    npm run --silent "$1"
    ;;
  deploy)
    "$here/build-web.sh"
    npm run --silent deploy
    ;;
  *)
    echo "usage: $0 [login | link | status]" >&2
    exit 2
    ;;
esac
