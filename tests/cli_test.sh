#!/usr/bin/env bash
# Tests bin/omarchy-canvas and bin/omarchy-canvas-layout-toggle in a throwaway HOME.
# hyprctl and the Omarchy notification/shell commands are stubs; Omarchy's real
# omarchy-hyprland-workspace-layout-{current,default} come from OMARCHY_BIN when given
# (a checkout of Omarchy's bin/), otherwise minimal stand-ins that read the same files.
# Usage: tests/cli_test.sh [OMARCHY_BIN]
# Conditions are passed to check() as single-quoted strings and evaluated there.
# shellcheck disable=SC2016,SC2034,SC2329
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
omarchy_bin=${1:-}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

export HOME="$tmp/home" XDG_STATE_HOME="" XDG_CONFIG_HOME=""
stubs="$tmp/bin"
mkdir -p "$HOME" "$stubs"
touch "$tmp/omarchy-canvas.so" "$tmp/canvas.lua"
export OMARCHY_CANVAS_PLUGIN="$tmp/omarchy-canvas.so" OMARCHY_CANVAS_LUA="$tmp/canvas.lua"
log="$tmp/calls.log"
: >"$log"

# hyprctl: workspace 3 is active; eval succeeds and is logged.
cat >"$stubs/hyprctl" <<'EOF'
#!/usr/bin/env bash
echo "hyprctl $*" >>"$CALLS"
case "$1" in
  activeworkspace) echo '{"id":3,"tiledLayout":"dwindle"}' ;;
  workspaces) echo '[{"id":3,"windows":2,"tiledLayout":"dwindle"},{"id":5,"windows":0,"tiledLayout":"dwindle"}]' ;;
  clients) echo '[]' ;;
  getoption) echo '{"str":"dwindle"}' ;;
  plugin) echo '[]' ;;
  eval|reload) ;;
esac
EOF
for cmd in omarchy-restart-hyprctl omarchy-shell omarchy-notification-send; do
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$CALLS"\n' "$cmd" >"$stubs/$cmd"
done
printf '#!/usr/bin/env bash\necho "$1"\n' >"$stubs/omarchy-i18n"

if [[ -n $omarchy_bin ]]; then
  cp "$omarchy_bin/omarchy-hyprland-workspace-layout-current" "$omarchy_bin/omarchy-hyprland-workspace-layout-default" "$stubs/"
else
  cat >"$stubs/omarchy-hyprland-workspace-layout-current" <<'EOF'
#!/usr/bin/env bash
f="$HOME/.local/state/omarchy/workspace-layouts/${1:-3}.lua"
m=$(sed -n 's/.*mode = "\([a-z]*\)".*/\1/p' "$f" 2>/dev/null)
echo "${m:-dwindle}"
EOF
  cat >"$stubs/omarchy-hyprland-workspace-layout-default" <<'EOF'
#!/usr/bin/env bash
m=$(sed -n 's/.*default = "\([a-z]*\)".*/\1/p' "$HOME/.local/state/omarchy/workspace-layouts/default.lua" 2>/dev/null)
echo "${m:-dwindle}"
EOF
fi
chmod +x "$stubs"/*
export PATH="$stubs:$PATH" CALLS="$log"

fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
modes="$HOME/.local/state/omarchy/workspace-layouts"
toggle="$root/bin/omarchy-canvas-layout-toggle"
cli="$root/bin/omarchy-canvas"

# Four-way cycle forward from dwindle, then back.
seen=()
for _ in 1 2 3 4; do
  "$toggle"
  seen+=("$(omarchy-hyprland-workspace-layout-current 3)")
done
check "forward cycle is scrolling floating canvas dwindle" '[[ "${seen[*]}" == "scrolling floating canvas dwindle" ]]'
check "back to the default removes the saved file" '[[ ! -f $modes/3.lua ]]'
"$toggle" back
check "back from dwindle is canvas" '[[ $(omarchy-hyprland-workspace-layout-current 3) == canvas ]]'
check "canvas is saved in Omarchy format" 'grep -qx "o.workspace_mode({ workspace = \"3\", mode = \"canvas\" })" "$modes/3.lua"'
check "canvas is applied through o.workspace_mode" 'grep -q "hyprctl eval o.workspace_mode({ workspace = \"3\", mode = \"canvas\" })" "$log"'

# Without the plugin installed, SUPER+L falls through to the stock toggle.
printf '#!/usr/bin/env bash\necho "stock-toggle $*" >>"$CALLS"\n' >"$stubs/omarchy-hyprland-workspace-layout-toggle"
chmod +x "$stubs/omarchy-hyprland-workspace-layout-toggle"
OMARCHY_CANVAS_PLUGIN="$tmp/missing.so" "$toggle" back
check "missing plugin defers to the stock toggle" 'grep -q "stock-toggle back" "$log"'

# enable / disable with an existing user menu file that has its own entries.
menu="$HOME/.config/omarchy/extensions/omarchy-menu.jsonc"
mkdir -p "$(dirname "$menu")"
cat >"$menu" <<'EOF'
{
  // my menu
  "personal": {"icon":"x","label":"Personal"},
  "personal.notes": {"icon":"y","label":"Notes","action":"notes"}
}
EOF
cp "$menu" "$tmp/menu.orig"
"$cli" enable >/dev/null
stub="$HOME/.local/state/omarchy/toggles/hypr/omarchy-canvas.lua"
check "enable writes the toggle stub" 'grep -qx "dofile(\"$OMARCHY_CANVAS_LUA\")" "$stub"'
parse_menu() {
  python3 -I - "$1" <<'PY'
import json, re, sys
raw = open(sys.argv[1], encoding="utf-8").read()
# Same two rules as Omarchy's shell/plugins/menu/MenuModel.js stripJsonc.
s = re.sub(r"^\s*//[^\n]*(\n|$)", "", raw, flags=re.M)
s = re.sub(r",(\s*[}\]])", r"\1", s)
print(" ".join(sorted(json.loads(s))))
PY
}
check "menu keeps user entries and adds canvas" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.canvas personal personal.notes" ]]'
"$cli" enable >/dev/null
check "enabling twice adds one row" '[[ $(grep -c "appearance.workspace-layout.canvas" "$menu") == 1 ]]'
check "enable reloads Hyprland" 'grep -q "omarchy-restart-hyprctl" "$log"'

"$cli" default canvas >/dev/null
check "default canvas is saved" 'grep -qx "o.workspace_mode({ default = \"canvas\" })" "$modes/default.lua"'
check "busy workspace keeps its own layout" '[[ $(omarchy-hyprland-workspace-layout-current 3) == canvas ]]'

"$cli" disable >/dev/null
check "disable removes the stub" '[[ ! -f $stub ]]'
check "disable restores the user menu exactly" 'cmp -s "$menu" "$tmp/menu.orig"'
check "disable drops a canvas default" '[[ ! -f $modes/default.lua ]]'

# A user with no menu file gets a valid one.
rm -f "$menu"
"$cli" enable >/dev/null
check "fresh menu file parses" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.canvas" ]]'

exit $fail
