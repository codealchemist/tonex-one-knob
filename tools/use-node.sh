# Sourced by build-web.sh and deploy-netlify.sh: switches to the Node
# version in .nvmrc with nvm (Homebrew or standard install), or warns when
# nvm isn't there and the active Node differs. Expects ROOT to be set.
want="$(tr -d ' \n' < "$ROOT/.nvmrc")"
nvm_sh=""
for f in "${NVM_DIR:-$HOME/.nvm}/nvm.sh" /usr/local/opt/nvm/nvm.sh /opt/homebrew/opt/nvm/nvm.sh; do
  if [ -s "$f" ]; then nvm_sh="$f"; break; fi
done
if [ -n "$nvm_sh" ]; then
  export NVM_DIR="${NVM_DIR:-$HOME/.nvm}"
  set +u  # nvm.sh reads unset variables
  . "$nvm_sh" --no-use
  if ! nvm use --silent "$want" >/dev/null; then
    set -u
    echo "Node $want (.nvmrc) isn't installed. Run: nvm install $want" >&2
    exit 1
  fi
  set -u
elif [ "$(node -v)" != "v$want" ]; then
  echo "Warning: Node $(node -v), the project uses v$want (.nvmrc); nvm not found" >&2
fi
