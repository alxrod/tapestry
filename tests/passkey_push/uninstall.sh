#!/usr/bin/env bash
# uninstall.sh removes and disables the "Connect your phone" panel. Runs against a temp
# HOME with fake systemctl, omarchy and omarchy-shell that only record their calls.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

passed=0
failed=0
check() { # description, command...
  local what=$1
  shift
  if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
has() { grep -qxF -- "$1" "$2" 2>/dev/null; } # has LINE FILE
missing() { [[ ! -e $1 ]]; }

mkdir -p "$work/bin"
for fake in systemctl omarchy omarchy-shell; do
  printf '#!/usr/bin/env bash\necho "%s $*" >>"%s"\n' "$fake" "$work/calls" >"$work/bin/$fake"
  chmod +x "$work/bin/$fake"
done
export HOME=$work/home
unset XDG_CONFIG_HOME
plugin=$HOME/.config/omarchy/plugins/alex.passkey-push
mkdir -p "$plugin"
cp "$here"/../plugin/* "$plugin/"

PATH=$work/bin:$PATH "$here/../uninstall.sh" >"$work/out" 2>&1
check "uninstall: disables the panel plugin" has "omarchy plugin disable alex.passkey-push" "$work/calls"
check "uninstall: removes the panel plugin" missing "$plugin"
check "uninstall: rescans plugins" has "omarchy-shell -q shell rescanPlugins" "$work/calls"

echo "uninstall: $passed passed, $failed failed"
((failed == 0))
