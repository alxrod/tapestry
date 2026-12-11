#!/usr/bin/env bash
# Tests bin/tapestry and bin/tapestry-layout-toggle in a throwaway HOME.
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

export HOME="$tmp/home" XDG_STATE_HOME="" XDG_CONFIG_HOME="" XDG_DATA_HOME=""
stubs="$tmp/bin"
mkdir -p "$HOME" "$stubs"
touch "$tmp/omarchy-tapestry.so" "$tmp/tapestry.lua"
echo 'return { window_width = 0.30 }' >"$tmp/tapestry-glasses.lua"
export OMARCHY_CANVAS_PLUGIN="$tmp/omarchy-tapestry.so" OMARCHY_CANVAS_LUA="$tmp/tapestry.lua"
export OMARCHY_CANVAS_GLASSES="$tmp/tapestry-glasses.lua"
mkdir -p "$tmp/notifications"
echo '{"id":"tapestry.notifications"}' >"$tmp/notifications/manifest.json"
echo 'Service {}' >"$tmp/notifications/Service.qml"
export OMARCHY_CANVAS_NOTIFICATIONS="$tmp/notifications"
mkdir -p "$tmp/dock"
echo '{"id":"tapestry.dock"}' >"$tmp/dock/manifest.json"
echo 'Dock {}' >"$tmp/dock/Dock.qml"
export OMARCHY_CANVAS_DOCK="$tmp/dock"
dock="$HOME/.config/omarchy/plugins/tapestry.dock"
mkdir -p "$tmp/island"
echo '{"id":"tapestry.island"}' >"$tmp/island/manifest.json"
echo 'BarWidget {}' >"$tmp/island/Island.qml"
export OMARCHY_CANVAS_ISLAND="$tmp/island"
mkdir -p "$tmp/glasses-time/i18n"
echo '{"id":"tapestry.glasses-time"}' >"$tmp/glasses-time/manifest.json"
echo 'BarWidget {}' >"$tmp/glasses-time/GlassesTime.qml"
echo '{}' >"$tmp/glasses-time/i18n/en.json"
export OMARCHY_CANVAS_GLASSES_TIME="$tmp/glasses-time"
glasses_time="$HOME/.config/omarchy/plugins/tapestry.glasses-time"
island="$HOME/.config/omarchy/plugins/tapestry.island"
mkdir -p "$tmp/skills/tapestry-agent"
echo '# tapestry-agent' >"$tmp/skills/tapestry-agent/SKILL.md"
export OMARCHY_CANVAS_SKILLS="$tmp/skills"
skill_target="$tmp/skills/tapestry-agent"
# The installed Hyprland's pkg-config file: none unless a test writes one (hyprland_pc VERSION).
export OMARCHY_CANVAS_HYPRLAND_PC="$tmp/hyprland.pc"
hyprland_pc() { printf 'Name: Hyprland\nVersion: %s\n' "$1" >"$OMARCHY_CANVAS_HYPRLAND_PC"; }
# `hyprctl version -j` as Hyprland's builds print it (fields trimmed): VERSION and TAG.
hypr_version() { printf '{"branch":"","commit":"abc","version":"%s","dirty":false,"tag":"%s","commits":"7000"}\n' "$1" "$2"; }
skill_links=("$HOME/.claude/skills/tapestry-agent" "$HOME/.codex/skills/tapestry-agent" "$HOME/.agents/skills/tapestry-agent")
# links_to TARGET: every agent's skill entry is a link to TARGET.
links_to() {
  local link
  for link in "${skill_links[@]}"; do
    [[ -L $link && $(readlink "$link") == "$1" ]] || return 1
  done
}
no_links() {
  local link
  for link in "${skill_links[@]}"; do
    [[ ! -L $link ]] || return 1
  done
}
mkdir -p "$tmp/omnibar/i18n"
for f in MenuSwitch.qml Omnibar.qml BarWidget.qml glow-bridge.py i18n/en.json; do echo "$f" >"$tmp/omnibar/$f"; done
echo '{"id":"tapestry.omnibar","omarchy":{"clonedFrom":"omarchy.menu"}}' >"$tmp/omnibar/manifest.json"
old_omnibar="$HOME/.config/omarchy/plugins/alex.omnibar"
mkdir -p "$old_omnibar"
echo '{"id":"alex.omnibar","omarchy":{"clonedFrom":"omarchy.menu"}}' >"$old_omnibar/manifest.json"
export OMARCHY_CANVAS_OMNIBAR="$tmp/omnibar"
omnibar="$HOME/.config/omarchy/plugins/tapestry.omnibar"
mkdir -p "$tmp/welcome"
for f in Watcher.qml Welcome.qml Checklist.qml Coach.qml Practice.qml tour.js; do echo "$f" >"$tmp/welcome/$f"; done
echo '{"id":"tapestry.welcome"}' >"$tmp/welcome/manifest.json"
export OMARCHY_CANVAS_WELCOME="$tmp/welcome"
welcome_dir="$HOME/.config/omarchy/plugins/tapestry.welcome"
# enable --reopen-welcome waits this long for the shell's plugin reload after copying files.
export OMARCHY_CANVAS_WELCOME_SETTLE=0
theme_name="$HOME/.local/state/omarchy/current/theme.name"
mkdir -p "$(dirname "$theme_name")"
echo tokyo-night >"$theme_name"
log="$tmp/calls.log"
: >"$log"

# hyprctl: workspace 3 is active; eval and dispatch succeed and are logged; clients prints
# $HYPR_CLIENTS (none when unset). version prints $HYPR_VERSION_JSON
# (nothing when unset: a version that can't be read). plugin list prints $HYPR_PLUGINS, or with
# $HYPR_PLUGINS_FILE that file's list, which `plugin unload` empties (unless $HYPR_UNLOAD_REFUSED).
cat >"$stubs/hyprctl" <<'EOF'
#!/usr/bin/env bash
echo "hyprctl $*" >>"$CALLS"
case "$1" in
  version) [[ -z ${HYPR_VERSION_JSON:-} ]] || echo "$HYPR_VERSION_JSON" ;;
  activeworkspace) if [[ -n ${HYPR_ACTIVE:-} ]]; then echo "$HYPR_ACTIVE"; else echo '{"id":3,"tiledLayout":"dwindle"}'; fi ;;
  workspaces) if [[ -n ${HYPR_WORKSPACES:-} ]]; then echo "$HYPR_WORKSPACES"; else echo '[{"id":3,"windows":2,"tiledLayout":"dwindle"},{"id":5,"windows":0,"tiledLayout":"dwindle"}]'; fi ;;
  clients) echo "${HYPR_CLIENTS:-[]}" ;;
  dispatch) echo ok ;;
  getoption) echo '{"str":"dwindle"}' ;;
  plugin)
    if [[ -n ${HYPR_PLUGINS_FILE:-} ]]; then
      [[ ${2:-} != unload || -n ${HYPR_UNLOAD_REFUSED:-} ]] || echo '[]' >"$HYPR_PLUGINS_FILE"
      [[ ${2:-} != list ]] || cat "$HYPR_PLUGINS_FILE"
    else
      echo "${HYPR_PLUGINS:-[]}"
    fi ;;
  eval|reload) ;;
esac
EOF
for cmd in omarchy-restart-hyprctl omarchy-notification-send; do
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$CALLS"\n' "$cmd" >"$stubs/$cmd"
done
# omarchy-shell: logged (rescanPlugins and the rest answer nothing); `shell summon` and
# `shell ping` answer ok like the real one, unless $SHELL_DOWN.
cat >"$stubs/omarchy-shell" <<'EOF'
#!/usr/bin/env bash
echo "omarchy-shell $*" >>"$CALLS"
[[ $1 == shell && ($2 == summon || $2 == ping) && -z ${SHELL_DOWN:-} ]] && echo ok
exit 0
EOF
printf '#!/usr/bin/env bash\necho "$1"\n' >"$stubs/omarchy-i18n"
# pacman -Q omarchy-tapestry: $PACMAN_TAPESTRY as the installed version; not installed when unset.
cat >"$stubs/pacman" <<'EOF'
#!/usr/bin/env bash
[[ $1 == -Q && ${2:-} == omarchy-tapestry && -n ${PACMAN_TAPESTRY:-} ]] || exit 1
echo "omarchy-tapestry $PACMAN_TAPESTRY"
EOF
# omarchy plugin enable|disable: logged; fails while $OMARCHY_PLUGIN_FAILS is set. With
# $ENABLE_FAILS_FIRST=N, `plugin enable` fails its first N calls (counted in $ENABLE_TRIES), as
# while the shell hasn't noticed a new plugin folder yet.
# omarchy theme set: logged, and recorded as the current theme like the real one.
cat >"$stubs/omarchy" <<'EOF'
#!/usr/bin/env bash
echo "omarchy $*" >>"$CALLS"
if [[ $1 == theme && $2 == set ]]; then
  echo "$3" >"$HOME/.local/state/omarchy/current/theme.name"
  exit 0
fi
if [[ $1 == plugin && $2 == enable && -n ${ENABLE_FAILS_FIRST:-} ]]; then
  tries=$(($(cat "$ENABLE_TRIES" 2>/dev/null || echo 0) + 1))
  echo "$tries" >"$ENABLE_TRIES"
  ((tries > ENABLE_FAILS_FIRST)) || exit 1
fi
[[ -z ${OMARCHY_PLUGIN_FAILS:-} ]]
EOF

# Agent computer use's tools. Only uv is needed here (OMARCHY_CANVAS_AGENT_NEEDS names the
# commands; the build tools are the build machine's business). uv: tool dir [--bin], and tool
# install, which logs, writes the receipt and puts the tool's command in the bin folder: hypruse
# logs and prints its doctor ($HYPRUSE_DOCTOR); deskpilot logs, and its plugin build leaves the
# build deskpilot names after the running Hyprland's commit (abc in hypr_version).
export OMARCHY_CANVAS_AGENT_NEEDS="uv:uv"
uv_tools="$tmp/uv-tools" uv_bin="$tmp/uv-bin"
export UV_TOOLS="$uv_tools" UV_BIN="$uv_bin" A11Y_SWITCH="$tmp/a11y-switch"
cat >"$stubs/uv" <<'UV'
#!/usr/bin/env bash
if [[ $1 == tool && $2 == dir ]]; then
  if [[ ${3:-} == --bin ]]; then echo "$UV_BIN"; else echo "$UV_TOOLS"; fi
  exit 0
fi
echo "uv $*" >>"$CALLS"
[[ $1 == tool && $2 == install ]] || exit 1
if [[ -n ${UV_FAILS:-} ]]; then echo "network down" >&2; exit 1; fi
spec=${4:-$3}
name=${spec%%[ =@]*}
mkdir -p "$UV_TOOLS/$name" "$UV_BIN"
echo "requirements = [{ name = \"$spec\" }]" >"$UV_TOOLS/$name/uv-receipt.toml"
if [[ $name == hypruse ]]; then
  cat >"$UV_BIN/hypruse" <<'HYPRUSE'
#!/usr/bin/env bash
echo "hypruse $*" >>"$CALLS"
if [[ $1 == doctor ]]; then printf '%s\n' "${HYPRUSE_DOCTOR:-[ok] session}"; fi
if [[ $1 == a11y && ${2:-} == on ]]; then echo on >"$A11Y_SWITCH"; fi
if [[ $1 == a11y && -z ${2:-} ]]; then echo "session accessibility switch: $(cat "$A11Y_SWITCH" 2>/dev/null || echo off)"; fi
HYPRUSE
else
  cat >"$UV_BIN/deskpilot" <<'DESKPILOT'
#!/usr/bin/env bash
echo "deskpilot $*" >>"$CALLS"
mkdir -p "$HOME/.local/share/deskpilot"
touch "$HOME/.local/share/deskpilot/deskpilot-abc-123.so"
echo '{}'
DESKPILOT
fi
chmod +x "$UV_BIN/$name"
UV
# omarchy-default-agent: prints the chosen agent (~/.config/omarchy/defaults/agent); --select
# AGENT logs and chooses it (tapestry never should).
cat >"$stubs/omarchy-default-agent" <<'AGENT'
#!/usr/bin/env bash
file="$HOME/.config/omarchy/defaults/agent"
case ${1:-} in
  "") if [[ -f $file ]]; then cat "$file"; fi ;;
  --select) echo "omarchy-default-agent $*" >>"$CALLS"; mkdir -p "${file%/*}"; echo "$2" >"$file" ;;
  *) echo "omarchy-default-agent $*" >>"$CALLS"; exit 1 ;;
esac
AGENT
# A default agent chosen (any would do), so enable has nothing to say about it outside the tests
# for it.
mkdir -p "$HOME/.config/omarchy/defaults"
echo claude >"$HOME/.config/omarchy/defaults/agent"

if [[ -n $omarchy_bin ]]; then
  cp "$omarchy_bin/omarchy-hyprland-workspace-layout-current" "$omarchy_bin/omarchy-hyprland-workspace-layout-default" "$stubs/"
else
  # As Omarchy's: the workspace's saved mode, then the saved default, then Hyprland's report.
  cat >"$stubs/omarchy-hyprland-workspace-layout-current" <<'EOF'
#!/usr/bin/env bash
dir="$HOME/.local/state/omarchy/workspace-layouts"
if [[ -n $1 ]]; then
  ws=$1
  tiled=$(hyprctl workspaces -j | jq -r --arg id "$ws" 'first(.[] | select((.id | tostring) == $id) | .tiledLayout) // empty')
else
  read -r ws tiled < <(hyprctl activeworkspace -j | jq -r '"\(.id) \(.tiledLayout // "")"')
fi
m=$(sed -n 's/.*mode = "\([a-z]*\)".*/\1/p' "$dir/$ws.lua" 2>/dev/null)
if [[ -z $m && -f $dir/default.lua ]]; then m=$(omarchy-hyprland-workspace-layout-default); fi
m=${m:-$tiled}
echo "${m:-dwindle}"
EOF
  cat >"$stubs/omarchy-hyprland-workspace-layout-default" <<'EOF'
#!/usr/bin/env bash
m=$(sed -n 's/.*default = "\([a-z]*\)".*/\1/p' "$HOME/.local/state/omarchy/workspace-layouts/default.lua" 2>/dev/null)
echo "${m:-dwindle}"
EOF
fi
chmod +x "$stubs"/*
export PATH="$stubs:$PATH" CALLS="$log" ENABLE_TRIES="$tmp/enable-tries"

fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
modes="$HOME/.local/state/omarchy/workspace-layouts"
toggle="$root/bin/tapestry-layout-toggle"
cli="$root/bin/tapestry"

# Four-way cycle forward from dwindle, then back.
seen=()
for _ in 1 2 3 4; do
  "$toggle"
  seen+=("$(omarchy-hyprland-workspace-layout-current 3)")
done
check "forward cycle is scrolling floating tapestry dwindle" '[[ "${seen[*]}" == "scrolling floating tapestry dwindle" ]]'
check "back to the default removes the saved file" '[[ ! -f $modes/3.lua ]]'
"$toggle" back
check "back from dwindle is tapestry" '[[ $(omarchy-hyprland-workspace-layout-current 3) == tapestry ]]'
check "tapestry is saved in Omarchy format" 'grep -qx "o.workspace_mode({ workspace = \"3\", mode = \"tapestry\" })" "$modes/3.lua"'
check "tapestry is applied through o.workspace_mode" 'grep -q "hyprctl eval o.workspace_mode({ workspace = \"3\", mode = \"tapestry\" })" "$log"'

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
# Omarchy's browser entry, as its migrations copy it into the user's applications folder.
browser_entry="$HOME/.local/share/applications/omarchy-browser.desktop"
mkdir -p "${browser_entry%/*}"
printf '%s\n' '[Desktop Entry]' 'Version=1.0' 'Name=Browser' 'Exec=omarchy-launch-browser %U' 'Type=Application' \
  'MimeType=x-scheme-handler/http;x-scheme-handler/https;' >"$browser_entry"
cp "$browser_entry" "$tmp/browser-entry.orig"
# Omarchy's ~/.bashrc, whose rc sets BROWSER=omarchy-launch-browser.
printf '%s\n' '[[ $- != *i* ]] && return' 'source "$OMARCHY_PATH/default/bash/rc"' '' '# Add your own exports here.' >"$HOME/.bashrc"
cp "$HOME/.bashrc" "$tmp/bashrc.orig"
"$cli" enable >/dev/null
stub="$HOME/.local/state/omarchy/toggles/hypr/tapestry.lua"
check "enable writes the toggle stub" 'grep -qF "dofile(\"$OMARCHY_CANVAS_LUA\")" "$stub"'
glasses="$HOME/.config/hypr/tapestry-glasses.lua"
check "enable copies the glasses settings" 'cmp -s "$glasses" "$OMARCHY_CANVAS_GLASSES"'
echo 'return { window_width = 0.25 }' >"$glasses"
"$cli" enable >/dev/null
check "enable keeps the user's glasses settings" 'grep -q "0.25" "$glasses"'
notif="$HOME/.config/omarchy/plugins/tapestry.notifications"
check "enable copies the notifications plugin" 'cmp -s "$notif/Service.qml" "$OMARCHY_CANVAS_NOTIFICATIONS/Service.qml" && [[ ! -L $notif ]]'
check "enable switches notifications over" 'grep -q "omarchy plugin enable tapestry.notifications" "$log"'
check "enable copies the dock plugin" 'cmp -s "$dock/Dock.qml" "$OMARCHY_CANVAS_DOCK/Dock.qml" && [[ ! -L $dock ]]'
check "enable switches the dock over" 'grep -q "omarchy plugin enable tapestry.dock" "$log"'
check "enable copies the omnibar plugin" 'diff -r "$omnibar" "$OMARCHY_CANVAS_OMNIBAR" >/dev/null && [[ ! -L $omnibar ]]'
check "enable switches the menu over" 'grep -q "omarchy plugin enable tapestry.omnibar" "$log"'
check "enable turns off another menu replacement first" \
  '(( $(grep -n "omarchy plugin disable alex.omnibar" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy plugin enable tapestry.omnibar" "$log" | head -1 | cut -d: -f1) ))'
check "enable copies the glasses-time widget" 'cmp -s "$glasses_time/GlassesTime.qml" "$OMARCHY_CANVAS_GLASSES_TIME/GlassesTime.qml" && [[ -f $glasses_time/i18n/en.json ]]'
check "enable copies the island widget" 'cmp -s "$island/Island.qml" "$OMARCHY_CANVAS_ISLAND/Island.qml" && [[ ! -L $island ]]'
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
check "menu keeps user entries and adds tapestry" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry personal personal.notes tapestry tapestry.glasses-theme-dark tapestry.glasses-theme-laptop tapestry.glasses-theme-light tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'
"$cli" enable >/dev/null
check "enabling twice adds one row" '[[ $(grep -c "appearance.workspace-layout.tapestry" "$menu") == 1 && $(grep -c "trigger.toggle.xreal-wear-on" "$menu") == 1 ]]'
check "enabling twice adds one Tapestry submenu" '[[ $(grep -c "\"tapestry\":" "$menu") == 1 && $(grep -cF "\"tapestry.glasses-theme-dark\"" "$menu") == 1 ]]'
check "enable reloads Hyprland" 'grep -q "omarchy-restart-hyprctl" "$log"'
check "enable leaves the theme alone" '[[ $(<"$theme_name") == tokyo-night ]] && ! grep -q "omarchy theme set" "$log"'
check "the stub loads tapestry.lua when it is there" '[[ $(lua -e "dofile = function(p) io.write(p) end" "$stub") == "$OMARCHY_CANVAS_LUA" ]]'
mv "$OMARCHY_CANVAS_LUA" "$tmp/gone.lua"
lua "$stub" && stub_rc=0 || stub_rc=$?
mv "$tmp/gone.lua" "$OMARCHY_CANVAS_LUA"
check "the stub is harmless once tapestry.lua is gone" '[[ $stub_rc == 0 ]]'
hook="$HOME/.config/omarchy/hooks/post-update.d/60-tapestry"
check "enable adds the post-update hook" 'grep -q "tapestry update --if-needed" "$hook"'
theme_hook="$HOME/.config/omarchy/hooks/theme-set.d/60-tapestry"
check "enable adds the theme-set hook" 'grep -q "tapestry theme-changed" "$theme_hook"'
check "enable points Omarchy's browser entry at tapestry link, saving its own command" \
  'grep -qx "Exec=tapestry link %U" "$browser_entry" && [[ $(<"$HOME/.local/state/tapestry/link-exec") == "omarchy-launch-browser %U" ]]'
check "  and ends ~/.bashrc with the line that points BROWSER at tapestry-link, the rest as it was" \
  'diff <(head -n -1 "$HOME/.bashrc") "$tmp/bashrc.orig" >/dev/null && tail -n 1 "$HOME/.bashrc" | grep -q "then BROWSER=tapestry-link; fi # tapestry: "'
# refresh: a copied plugin file that differs from the package is brought up to date.
echo stale >"$dock/Dock.qml"
"$cli" refresh
check "refresh brings a stale copy up to date" 'cmp -s "$dock/Dock.qml" "$OMARCHY_CANVAS_DOCK/Dock.qml"'
mkdir -p "$tmp/passkey-plugin" "$HOME/.config/omarchy/plugins/alex.passkey-push"
for f in manifest.json Card.qml Pairing.qml Panel.qml; do echo "new $f" >"$tmp/passkey-plugin/$f"; echo old >"$HOME/.config/omarchy/plugins/alex.passkey-push/$f"; done
OMARCHY_CANVAS_PASSKEY_PLUGIN="$tmp/passkey-plugin" "$cli" refresh
check "refresh also brings a paired passkey panel up to date" 'cmp -s "$HOME/.config/omarchy/plugins/alex.passkey-push/Panel.qml" "$tmp/passkey-plugin/Panel.qml"'
rm -rf "$HOME/.config/omarchy/plugins/alex.passkey-push"
echo stale >"$omnibar/i18n/en.json"
"$cli" bar laptop
check "bar (run after every plugin load) refreshes the copies" 'cmp -s "$omnibar/i18n/en.json" "$OMARCHY_CANVAS_OMNIBAR/i18n/en.json"'
"$cli" status >"$tmp/status" 2>&1
check "status: web links go through tapestry" 'grep -qx "web links: through tapestry (Omarchy.s browser entry runs tapestry link %U)" "$tmp/status"'
check "  and terminal tools' links too" 'grep -qx "terminal tools. links: through tapestry (a line in ~/.bashrc sets BROWSER=tapestry-link in new terminals)" "$tmp/status"'
cp "$tmp/browser-entry.orig" "$browser_entry"
"$cli" status >"$tmp/status" 2>&1
check "  Omarchy's entry copied over (omarchy-refresh-applications): status says so, and how to fix it" \
  'grep -qx "web links: not through tapestry: Omarchy.s browser entry was copied over (it runs omarchy-launch-browser %U); .tapestry refresh. takes it back" "$tmp/status"'
"$cli" bar laptop
check "  bar (after every plugin load) takes it back" \
  'grep -qx "Exec=tapestry link %U" "$browser_entry" && [[ $(<"$HOME/.local/state/tapestry/link-exec") == "omarchy-launch-browser %U" ]]'
# rebuild: only when Hyprland's build ID isn't the one compiled into the plugin.
printf '#!/usr/bin/env bash\necho "    Build ID: $(cat "$FAKE_BUILD_ID")"\n' >"$stubs/readelf"; chmod +x "$stubs/readelf"
# yay lists the package as foreign (from the AUR): nothing recorded that it was installed otherwise.
printf '#!/usr/bin/env bash\n[[ $1 == -Qmq ]] && { echo omarchy-tapestry; exit; }\necho "yay $*" >>"$CALLS"\n' >"$stubs/fake-yay"; chmod +x "$stubs/fake-yay"
touch "$tmp/Hyprland"; chmod +x "$tmp/Hyprland"
export OMARCHY_CANVAS_HYPRLAND="$tmp/Hyprland" OMARCHY_CANVAS_YAY=fake-yay FAKE_BUILD_ID="$tmp/build-id"
echo "hyprland-build-aaa" >"$OMARCHY_CANVAS_PLUGIN"
echo aaa >"$FAKE_BUILD_ID"
: >"$log"
"$cli" rebuild --if-needed
check "rebuild does nothing for the Hyprland it was built for" '! grep -q "^yay" "$log"'
echo bbb >"$FAKE_BUILD_ID"
"$cli" rebuild --if-needed >/dev/null
check "rebuild rebuilds the package when Hyprland changed" 'grep -qx "yay -S --rebuild --noconfirm --answerdiff None --answerclean None omarchy-tapestry" "$log"'
OMARCHY_CANVAS_YAY=no-such-yay "$cli" rebuild --if-needed >/dev/null 2>&1 && no_yay_rc=0 || no_yay_rc=$?
check "rebuild without yay says what to run and fails" '[[ $no_yay_rc == 1 ]]'
: >"$OMARCHY_CANVAS_PLUGIN"

# enable loads a plugin Hyprland didn't, when it was built for the running Hyprland (a reload doesn't
# retry a path it refused before a package replaced the file).
echo "hyprland-build-aaa" >"$OMARCHY_CANVAS_PLUGIN"
echo aaa >"$FAKE_BUILD_ID"
: >"$log"
OMARCHY_CANVAS_RUNNING_HYPRLAND="$tmp/Hyprland" "$cli" enable >/dev/null 2>&1 || true
check "enable loads a plugin built for the running Hyprland" 'grep -qx "hyprctl plugin load $OMARCHY_CANVAS_PLUGIN" "$log"'
check "  after the reload" '(( $(grep -n "omarchy-restart-hyprctl" "$log" | head -1 | cut -d: -f1) < $(grep -n "hyprctl plugin load" "$log" | head -1 | cut -d: -f1) ))'
echo bbb >"$FAKE_BUILD_ID"
: >"$log"
OMARCHY_CANVAS_RUNNING_HYPRLAND="$tmp/Hyprland" "$cli" enable >/dev/null 2>&1 || true
check "enable doesn't load a plugin built for another Hyprland" '! grep -q "hyprctl plugin load" "$log"'
echo aaa >"$FAKE_BUILD_ID"
: >"$log"
OMARCHY_CANVAS_RUNNING_HYPRLAND="$tmp/Hyprland" HYPR_PLUGINS='[{"name":"tapestry"}]' "$cli" enable >/dev/null 2>&1 || true
check "enable doesn't load a plugin that is already loaded" '! grep -q "hyprctl plugin load" "$log"'
: >"$log"
"$cli" enable >/dev/null 2>&1 || true
check "enable loads nothing without a running Hyprland" '! grep -q "hyprctl plugin load" "$log"'
: >"$OMARCHY_CANVAS_PLUGIN"

"$cli" default tapestry >/dev/null
check "default tapestry is saved" 'grep -qx "o.workspace_mode({ default = \"tapestry\" })" "$modes/default.lua"'
check "busy workspace keeps its own layout" '[[ $(omarchy-hyprland-workspace-layout-current 3) == tapestry ]]'

"$cli" disable >/dev/null
check "disable removes the stub" '[[ ! -f $stub ]]'
check "disable removes the post-update hook" '[[ ! -f $hook ]]'
check "disable releases kept shapes before reloading" \
  '(( $(grep -n "hyprctl tapestry-aspect release" "$log" | tail -1 | cut -d: -f1) < $(grep -n "omarchy-restart-hyprctl" "$log" | tail -1 | cut -d: -f1) ))'
check "disable gives notifications back" 'grep -q "omarchy plugin disable tapestry.notifications" "$log" && [[ ! -e $notif ]]'
check "disable gives the dock back" 'grep -q "omarchy plugin disable tapestry.dock" "$log" && [[ ! -e $dock ]]'
check "disable gives the menu back" 'grep -q "omarchy plugin disable tapestry.omnibar" "$log" && [[ ! -e $omnibar ]]'
check "disable restores the user menu exactly" 'cmp -s "$menu" "$tmp/menu.orig"'
check "disable removes the island widget" '[[ ! -e $island ]]'
check "disable removes the glasses-time widget" '[[ ! -e $glasses_time ]]'
check "disable drops a tapestry default" '[[ ! -f $modes/default.lua ]]'
check "disable leaves the theme alone" '[[ $(<"$theme_name") == tokyo-night ]]'
check "disable removes the theme-set hook" '[[ ! -e $theme_hook ]]'
check "disable gives Omarchy's browser entry its own command back, exactly" \
  'cmp -s "$browser_entry" "$tmp/browser-entry.orig" && [[ ! -e $HOME/.local/state/tapestry/link-exec ]]'
check "disable takes tapestry's line out of ~/.bashrc, leaving it exactly as it was" 'cmp -s "$HOME/.bashrc" "$tmp/bashrc.orig"'
"$cli" bar laptop
rm -f "$HOME/.local/state/tapestry/screen"
check "  bar while disabled leaves the entry Omarchy's" 'cmp -s "$browser_entry" "$tmp/browser-entry.orig"'
"$cli" status >"$tmp/status" 2>&1
check "  status: Omarchy's own" 'grep -qx "web links: Omarchy.s own (its browser entry runs omarchy-launch-browser %U)" "$tmp/status"'
check "  and terminal tools' links Omarchy's own" 'grep -qx "terminal tools. links: Omarchy.s own (BROWSER=omarchy-launch-browser)" "$tmp/status"'
mv "$browser_entry" "$tmp/browser-entry.away"
"$cli" status >"$tmp/status" 2>&1
check "  status with no Omarchy browser entry: not through tapestry" 'grep -q "^web links: not through tapestry (no Omarchy browser entry at " "$tmp/status"'
mv "$tmp/browser-entry.away" "$browser_entry"

# A user with no menu file gets a valid one.
rm -f "$menu"
"$cli" enable >/dev/null
check "fresh menu file parses" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry tapestry tapestry.glasses-theme-dark tapestry.glasses-theme-laptop tapestry.glasses-theme-light tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'

# wear: a flag tapestry.lua reads, applied with a reload; off by default.
wear_flag="$HOME/.local/state/tapestry/wear-switch-on"
check "wear detection is off by default" '[[ $("$cli" wear) == off ]]'
: >"$log"
"$cli" wear on >/dev/null
check "wear on sets the flag and reloads" '[[ -f $wear_flag && $("$cli" wear) == on ]] && grep -q "omarchy-restart-hyprctl" "$log"'
check "status shows wear detection on" '"$cli" status >"$tmp/status" && grep -qx "wear detection: on" "$tmp/status"'
"$cli" wear off >/dev/null
check "wear off clears the flag" '[[ ! -e $wear_flag && $("$cli" wear) == off ]]'
check "wear rejects other values" '! "$cli" wear maybe >/dev/null 2>&1'
check "the menu offers On while it is off" 'grep -q "\"trigger.toggle.xreal-wear-on\".*! -f ~/.local/state/tapestry/wear-switch-on" "$menu"'
check "the menu offers Off while it is on" 'grep -q "\"trigger.toggle.xreal-wear-off\".*&& -f ~/.local/state/tapestry/wear-switch-on" "$menu"'
old_off="$HOME/.local/state/tapestry/wear-switch-off"
: >"$old_off"
"$cli" enable >/dev/null
check "enable deletes the old off flag" '[[ ! -e $old_off && $("$cli" wear) == off ]]'
# An upgrade that never runs enable (the post-update hook, the plugin's bar calls) still moves over.
sed -i -e 's/! -f ~\/.local\/state\/tapestry\/wear-switch-on/-f ~\/.local\/state\/tapestry\/wear-switch-off/' \
  -e 's/&& -f ~\/.local\/state\/tapestry\/wear-switch-on/\&\& ! -f ~\/.local\/state\/tapestry\/wear-switch-off/' "$menu"
: >"$old_off"
check "the old-style rows are set up for the refresh test" 'grep -q "wear-switch-off" "$menu"'
"$cli" refresh >/dev/null
check "refresh deletes the old off flag" '[[ ! -e $old_off ]]'
check "refresh replaces the old wear rows" '! grep -q "wear-switch-off" "$menu" && grep -q "\"trigger.toggle.xreal-wear-on\".*! -f ~/.local/state/tapestry/wear-switch-on" "$menu"'
# A menu written before the Tapestry submenu existed gets it from a refresh (the plugin's bar calls).
grep -vF -e '"tapestry":' -e tapestry.glasses-theme "$menu" >"$tmp/m" && cat "$tmp/m" >"$menu"
check "the pre-submenu menu is set up for the refresh test" '! grep -q tapestry.glasses-theme "$menu"'
"$cli" refresh >/dev/null
check "refresh adds the Tapestry submenu to an older menu" \
  '[[ $(grep -c "\"tapestry\":" "$menu") == 1 && $(grep -c "\"tapestry.glasses-theme-dark\"" "$menu") == 1 && $(grep -c "\"tapestry.glasses-theme-light\"" "$menu") == 1 ]]'
cp "$menu" "$tmp/menu-after-refresh"
"$cli" refresh >/dev/null
check "a second refresh leaves the menu file alone" 'cmp -s "$menu" "$tmp/menu-after-refresh"'

# status names the features the loaded plugin switched off because Hyprland hooks didn't install,
# from the file the plugin writes at load; nothing extra when every hook installed.
disabled_file="$HOME/.local/state/tapestry/disabled-features"
loaded_list='[{"name":"tapestry"}]'
HYPR_PLUGINS=$loaded_list "$cli" status >"$tmp/status-all-hooks"
check "status with every hook in says nothing about disabled features" '! grep -q "^disabled" "$tmp/status-all-hooks"'
check "status still reports enabled and loaded" 'grep -qx "enabled:   yes" "$tmp/status-all-hooks" && grep -qx "loaded:    yes" "$tmp/status-all-hooks"'
mkdir -p "$(dirname "$disabled_file")"
cat >"$disabled_file" <<'EOF'
# Written by the tapestry plugin at load: features off because Hyprland function hooks didn't install.
reason=no hooks on this CPU
features=Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard, agent dialogs parented late, no floating windows on a tapestry
hooks=renderWindow damageSurface damageWindow recheckSolitary invalidateMonitorGeometries setPositionGlobal renderLayer setNewParent changeFloatingMode commitWindow
EOF
HYPR_PLUGINS=$loaded_list "$cli" status >"$tmp/status-no-hooks"
check "status lists the features off and why" 'grep -qx "disabled (no hooks on this CPU): Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard, agent dialogs parented late, no floating windows on a tapestry" "$tmp/status-no-hooks"'
check "status keeps its other lines" '[[ $(grep -v "^disabled" "$tmp/status-no-hooks") == "$(cat "$tmp/status-all-hooks")" ]]'
check "the disabled line matches neither the enabled nor the loaded grep" '[[ $(grep -c "enabled[^a-z]*yes" "$tmp/status-no-hooks") == 1 && $(grep -c "loaded" "$tmp/status-no-hooks") == 1 ]]'
"$cli" status >"$tmp/status-unloaded"
check "status ignores the file while the plugin isn't loaded" '! grep -q "^disabled" "$tmp/status-unloaded"'
rm -f "$disabled_file"
# Agent computer use is off on a running Hyprland older than 0.57 (Omarchy 4.5's 0.56): status says
# so in the same form, loaded or not; on 0.57, or a version it can't read, nothing.
HYPR_VERSION_JSON=$(hypr_version 0.56.2 v0.56.2) HYPR_PLUGINS=$loaded_list "$cli" status >"$tmp/status-old-hypr"
check "status on Hyprland 0.56: agent computer use off, and why" \
  'grep -qx "disabled (Hyprland 0.56.2; needs Omarchy 4.6 or newer, Hyprland 0.57): agent computer use" "$tmp/status-old-hypr"'
# Without agent computer use, no lines about its skills and tools either.
check "  its other lines as before, without the agent skills' and tools'" \
  '[[ $(grep -v "^disabled" "$tmp/status-old-hypr") == "$(grep -vE "^(skill |hypruse:|deskpilot:|agent tools:|chrome a11y:)" "$tmp/status-all-hooks")" ]]'
HYPR_VERSION_JSON=$(hypr_version 0.56.2 v0.56.2) "$cli" status >"$tmp/status-old-hypr"
check "  with the plugin not loaded too" 'grep -q "^disabled (Hyprland 0.56.2; .*): agent computer use$" "$tmp/status-old-hypr"'
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) HYPR_PLUGINS=$loaded_list "$cli" status >"$tmp/status-new-hypr"
check "status on Hyprland 0.57 says nothing about agents" '! grep -q "^disabled" "$tmp/status-new-hypr"'

# The loaded plugin against the installed package. Hyprland keeps a loaded plugin by its path, so
# after a package upgrade the session runs the old one until the next login: update, enable and
# status say so; with no Hyprland to ask, or nothing to compare, they say nothing.
export OMARCHY_CANVAS_HYPRLAND="$tmp/no-hyprland"
plugins() { # NAME:VERSION...: `hyprctl plugin list -j` with those plugins
  local spec items=()
  for spec in "$@"; do items+=("{\"name\":\"${spec%%:*}\",\"author\":\"x\",\"handle\":\"7f00\",\"version\":\"${spec#*:}\",\"description\":\"d\"}"); done
  local IFS=,
  echo "[${items[*]}]"
}
up() { # ARGS...: tapestry update, output in $out/$err, status in $rc
  rc=0
  "$cli" update "$@" >"$tmp/up-out" 2>"$tmp/up-err" || rc=$?
  out=$(<"$tmp/up-out") err=$(<"$tmp/up-err")
}
critical() { grep -q "^omarchy-notification-send -u critical .*Tapestry update not finished" "$log"; }
: >"$log"
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.3) up
check "update, the loaded plugin is the installed one: succeeds quietly" '[[ $rc == 0 && -z $out && -z $err ]] && ! critical'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.2) up
check "update, Hyprland still runs the old plugin: exits 3" '[[ $rc == 3 ]]'
check "  and says the update isn't finished, with both versions" '[[ $err == *"THE UPDATE IS NOT FINISHED: Hyprland is still running Tapestry 0.1.2."* && $err == *"0.1.3-1 is installed, and loads only in a new session."* ]]'
check "  and how to log out" '[[ $err == *"Log out and back in to finish it:  "* ]]'
check "  with no success line" '[[ -z $out ]]'
check "  and a critical notification" 'critical'
: >"$log"
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.2) up --if-needed
check "update --if-needed (the post-update hook) too: exits 3 and says so" '[[ $rc == 3 && $err == *"THE UPDATE IS NOT FINISHED"* ]] && critical'
: >"$log"
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins hyprexpo:0.1.2 tapestry:0.1.3 hyprbars:0.2) up
check "update, other plugins listed around it: compares tapestry's only" '[[ $rc == 0 && -z $err ]] && ! critical'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins hyprexpo:0.1.3 tapestry:0.1.2) up
check "  and catches tapestry's stale one among them" '[[ $rc == 3 && $err == *"running Tapestry 0.1.2."* ]]'
PACMAN_TAPESTRY=1:0.1.3-2 HYPR_PLUGINS=$(plugins tapestry:0.1.3) up
check "update, an epoch and another pkgrel: the same plugin" '[[ $rc == 0 && -z $err ]]'
PACMAN_TAPESTRY=0.1.13-1 HYPR_PLUGINS=$(plugins tapestry:0.1.1) up
check "update, 0.1.1 loaded against 0.1.13: stale (not a prefix match)" '[[ $rc == 3 ]]'
: >"$log"
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS="HYPRLAND_INSTANCE_SIGNATURE not set! (is hyprland running?)" up
check "update with no Hyprland session to ask: succeeds quietly" '[[ $rc == 0 && -z $out && -z $err ]] && ! critical'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins hyprexpo:0.1.0) up
check "update, Hyprland runs no tapestry plugin: nothing to compare" '[[ $rc == 0 && -z $err ]]'
HYPR_PLUGINS=$(plugins tapestry:0.1.2) up
check "update, pacman doesn't list the package (built by hand): nothing to compare" '[[ $rc == 0 && -z $err ]]'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS='[{"name":"tapestry"}]' up
check "update, the loaded plugin reports no version: nothing to compare" '[[ $rc == 0 && -z $err ]]'
# No hyprctl at all (a tty without Hyprland installed): only the tools the check needs.
nohypr="$tmp/nohypr-bin"
mkdir -p "$nohypr"
for t in bash env jq awk id pacman; do ln -sf "$(PATH="$stubs:$PATH" command -v "$t")" "$nohypr/$t"; done
rc=0; PACMAN_TAPESTRY=0.1.3-1 PATH="$nohypr" "$nohypr/bash" "$cli" update >"$tmp/up-out" 2>"$tmp/up-err" || rc=$?
check "update with no hyprctl at all: succeeds quietly" '[[ $rc == 0 && ! -s $tmp/up-out && ! -s $tmp/up-err ]]'

PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.3) "$cli" status >"$tmp/status-current"
check "status, current: the installed and loaded versions" 'grep -qx "installed: yes (0.1.3-1)" "$tmp/status-current" && grep -qx "loaded:    yes (0.1.3)" "$tmp/status-current"'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.2) "$cli" status >"$tmp/status-stale"
check "status, stale: flags the loaded version and says how to finish" \
  'grep -qE "^loaded:    0\.1\.2 \(STALE: 0\.1\.3-1 is installed; log out and back in to finish the update: .+\)$" "$tmp/status-stale"'
check "  and still shows the plugin's own status" 'grep -q "^plugin: " "$tmp/status-stale"'
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS="no answer" "$cli" status >"$tmp/status-nosession"
check "status with no session: loaded no, the installed version" 'grep -qx "loaded:    no" "$tmp/status-nosession" && grep -qx "installed: yes (0.1.3-1)" "$tmp/status-nosession"'

# enable in a session that already runs an older plugin: Hyprland keeps it, and enable says so.
rc=0
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.2) "$cli" enable >"$tmp/en-out" 2>"$tmp/en-err" || rc=$?
check "enable over a stale plugin: exits 3, says the update isn't finished, no success line" \
  '[[ $rc == 3 ]] && grep -q "THE UPDATE IS NOT FINISHED" "$tmp/en-err" && ! grep -q "Tapestry enabled" "$tmp/en-out"'
rc=0
PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.3) "$cli" enable >"$tmp/en-out" 2>"$tmp/en-err" || rc=$?
check "enable with the installed plugin loaded: enabled, as before" '[[ $rc == 0 ]] && grep -q "Tapestry enabled" "$tmp/en-out" && ! grep -q "NOT FINISHED" "$tmp/en-err"'

# disable: a plugin the config reload left loaded (one loaded with `hyprctl plugin load`) is
# unloaded, after the reload; one the reload unloaded is left alone.
plugins tapestry:0.1.2 >"$tmp/plugins.json"
: >"$log"
HYPR_PLUGINS_FILE="$tmp/plugins.json" "$cli" disable >/dev/null 2>"$tmp/dis-err"
check "disable unloads a plugin the reload left loaded" 'grep -qx "hyprctl plugin unload $OMARCHY_CANVAS_PLUGIN" "$log" && [[ $(<"$tmp/plugins.json") == "[]" ]]'
check "  after the reload" '(( $(grep -n "omarchy-restart-hyprctl" "$log" | tail -1 | cut -d: -f1) < $(grep -n "hyprctl plugin unload" "$log" | head -1 | cut -d: -f1) ))'
check "  quietly" '[[ ! -s $tmp/dis-err ]]'
"$cli" enable >/dev/null 2>&1 || true
plugins tapestry:0.1.2 >"$tmp/plugins.json"
HYPR_PLUGINS_FILE="$tmp/plugins.json" HYPR_UNLOAD_REFUSED=1 "$cli" disable >/dev/null 2>"$tmp/dis-err"
check "disable, Hyprland keeps it anyway: says to log out" 'grep -q "log out and back in to unload it" "$tmp/dis-err"'
"$cli" enable >/dev/null 2>&1 || true
: >"$log"
"$cli" disable >/dev/null
check "disable with the plugin already unloaded: no unload" '! grep -q "hyprctl plugin unload" "$log"'
"$cli" enable >/dev/null 2>&1 || true

# The logout command the message gives: Omarchy's own, else uwsm's when it runs the session, else
# Hyprland's exit dispatcher in Lua syntax (0.56 and 0.57 refuse `hyprctl dispatch exit` under a
# Lua config). Run with a PATH of only what each case has.
logout_in() { # DIR: the command say_stale names, run with PATH=DIR
  PACMAN_TAPESTRY=0.1.3-1 HYPR_PLUGINS=$(plugins tapestry:0.1.2) PATH="$1" "$1/bash" "$cli" update 2>&1 >/dev/null |
    sed -n 's/^tapestry: Log out and back in to finish it:  //p'
}
lo="$tmp/logout-bin"
mkdir -p "$lo"
for t in bash env jq awk id pacman hyprctl; do ln -sf "$(PATH="$stubs:$PATH" command -v "$t")" "$lo/$t"; done
check "logout: no Omarchy, no uwsm: Hyprland's exit dispatcher" '[[ $(logout_in "$lo") == "hyprctl dispatch '"'"'hl.dsp.exit()'"'"'" ]]'
printf '#!/usr/bin/env bash\nexit 0\n' >"$lo/uwsm"
printf '#!/usr/bin/env bash\n[[ "$*" == "--user is-active --quiet wayland-wm@*.service" && -n ${UWSM_ACTIVE:-} ]]\n' >"$lo/systemctl"
chmod +x "$lo/uwsm" "$lo/systemctl"
check "logout: uwsm installed but not running the session: the dispatcher" '[[ $(logout_in "$lo") == *"hl.dsp.exit()"* ]]'
check "logout: uwsm running the session: uwsm stop" '[[ $(UWSM_ACTIVE=1 logout_in "$lo") == "uwsm stop" ]]'
ln -sf "$stubs/omarchy" "$lo/omarchy"
check "logout: omarchy without omarchy-system (too old to log out): not Omarchy's" '[[ $(UWSM_ACTIVE=1 logout_in "$lo") == "uwsm stop" ]]'
printf '#!/usr/bin/env bash\nexit 0\n' >"$lo/omarchy-system"
chmod +x "$lo/omarchy-system"
check "logout: Omarchy (4.5 and 4.6 alike): omarchy logout" '[[ $(UWSM_ACTIVE=1 logout_in "$lo") == "omarchy logout" ]]'
unset OMARCHY_CANVAS_HYPRLAND

# bar glasses / laptop: side widgets beside the clock, and exactly those back.
shell_json="$HOME/.config/omarchy/shell.json"
mkdir -p "$(dirname "$shell_json")"
cat >"$shell_json" <<'EOF'
{"version":1,"bar":{"position":"top","layout":{
  "left":[{"id":"omarchy.menu"},"omarchy.workspaces"],
  "centerBegin":[{"id":"omarchy.indicators"}],
  "center":[{"id":"omarchy.clock","format":"HH:mm"}],
  "centerEnd":[{"id":"omarchy.weather"}],
  "right":[{"id":"omarchy.network"},{"id":"omarchy.power"}]}}}
EOF
cp "$shell_json" "$tmp/shell.orig"
ids() { jq -r --arg s "$1" '[.bar.layout[$s][] | if type == "object" then .id else . end] | join(" ")' "$shell_json"; }
: >"$log"
"$cli" bar glasses
check "bar glasses switches to Lupine" '[[ $(<"$theme_name") == lupine && $(grep -c "omarchy theme set lupine" "$log") == 1 ]]'
check "the theme switches before the bar" '[[ $(grep -v "^hyprctl eval" "$log" | grep -n "omarchy theme set" | head -1 | cut -d: -f1) -le 1 ]]'
check "bar glasses tells tapestry.lua (passkey-push's QR window hides)" '[[ $(grep -c "^hyprctl eval if tapestry_screen_changed then tapestry_screen_changed() end$" "$log") == 1 ]]'
check "and before the theme" '[[ $(grep -n -e "^hyprctl eval" -e "omarchy theme set" "$log" | head -1) == *"hyprctl eval"* ]]'
check "status names the laptop theme" '"$cli" status >"$tmp/status" && grep -qx "theme:     lupine (laptop theme: tokyo-night)" "$tmp/status"'
check "bar glasses empties the sides" '[[ -z $(ids left) && -z $(ids right) ]]'
check "left widgets sit before the clock" '[[ $(ids centerBegin) == "tapestry.island omarchy.menu omarchy.workspaces omarchy.indicators omarchy.spacer" ]]'
check "right widgets sit after the clock" '[[ $(ids centerEnd) == "omarchy.spacer omarchy.weather omarchy.network omarchy.power tapestry.island" ]]'
check "the island ends are start and end" '[[ $(jq -c "[.bar.layout[][] | objects | select(.id == \"tapestry.island\") | .edge]" "$shell_json") == "[\"start\",\"end\"]" ]]'
check "the spacers are 24 px" '[[ $(jq "[.bar.layout[][] | objects | select(.id == \"omarchy.spacer\") | .size] | unique" -c "$shell_json") == "[24]" ]]'
inode=$(stat -c %i "$shell_json")
"$cli" bar glasses
check "bar glasses twice leaves the file alone" '[[ $(stat -c %i "$shell_json") == "$inode" ]]'
check "bar glasses twice sets the theme once" '[[ $(grep -c "omarchy theme set lupine" "$log") == 1 ]]'
"$cli" bar laptop parked
check "parked: the laptop gets its bar back" '[[ $(ids left) == "omarchy.menu omarchy.workspaces" ]]'
check "parked: tapestry.lua is told too" '[[ $(grep -c "^hyprctl eval if tapestry_screen_changed" "$log") == 3 ]]'
check "parked: the laptop gets its theme back" '[[ $(<"$theme_name") == tokyo-night ]]'
"$cli" bar glasses
check "back on: Lupine again" '[[ $(<"$theme_name") == lupine && $(grep -c "omarchy theme set lupine" "$log") == 2 ]]'
# A bar gathered before the island widget existed gets its ends, once.
jq '.bar.layout |= map_values(if type == "array" then map(select((type == "object" and .canvasGlasses == "island") | not)) else . end)' "$shell_json" >"$tmp/s" && mv "$tmp/s" "$shell_json"
"$cli" enable >/dev/null
check "enable adds the island ends to a gathered bar" '[[ $(grep -c "tapestry.island" "$shell_json") == 2 ]]'
# A bar still gathered while the laptop shows (its `bar laptop` under way): enable leaves the
# screen and the theme to the plugin.
echo laptop >"$HOME/.local/state/tapestry/screen"
echo tokyo-night >"$theme_name"
: >"$log"
"$cli" enable >/dev/null
check "enable doesn't take a gathered bar for the glasses" \
  '[[ $(<"$HOME/.local/state/tapestry/screen") == laptop && $(<"$theme_name") == tokyo-night ]] && ! grep -q "omarchy theme set" "$log"'
echo glasses >"$HOME/.local/state/tapestry/screen"
echo lupine >"$theme_name"
"$cli" bar glasses
check "bar glasses keeps one pair of ends" '[[ $(grep -c "tapestry.island" "$shell_json") == 2 ]]'
# A widget added meanwhile stays where it was put.
jq '.bar.layout.centerEnd += [{"id":"omarchy.camera"}]' "$shell_json" >"$tmp/s" && mv "$tmp/s" "$shell_json"
"$cli" bar laptop
check "unplugged: the theme comes back" '[[ $(<"$theme_name") == tokyo-night ]]'
check "bar laptop puts the side widgets back" '[[ $(ids left) == "omarchy.menu omarchy.workspaces" && $(ids right) == "omarchy.network omarchy.power" ]]'
check "bar laptop removes the spacers" '[[ $(ids centerBegin) == "omarchy.indicators" && $(ids centerEnd) == "omarchy.weather omarchy.camera" ]]'
check "bar laptop drops its marks" '! grep -q canvasGlasses "$shell_json"'
jq '.bar.layout.centerEnd |= map(select(.id != "omarchy.camera"))' "$shell_json" >"$tmp/s" && mv "$tmp/s" "$shell_json"
check "bar glasses then laptop is a round trip" '[[ $(jq -S . "$shell_json") == "$(jq -S . "$tmp/shell.orig")" ]]'
"$cli" bar laptop
check "bar laptop when nothing moved changes nothing" '[[ $(jq -S . "$shell_json") == "$(jq -S . "$tmp/shell.orig")" ]]'
# A theme picked while the glasses show (Omarchy then runs the theme-set hook) becomes the laptop
# theme, and the glasses go back to Lupine.
"$cli" bar glasses
omarchy theme set rose-pine
"$cli" theme-changed rose-pine
check "a theme picked on the glasses gives way to Lupine" '[[ $(<"$theme_name") == lupine ]]'
check "and becomes the laptop theme" '[[ $(<"$HOME/.local/state/tapestry/theme-before") == rose-pine ]]'
"$cli" theme-changed lupine
check "Lupine on the glasses changes nothing" '[[ $(<"$HOME/.local/state/tapestry/theme-before") == rose-pine ]]'
"$cli" bar laptop
check "the laptop gets the theme picked on the glasses" '[[ $(<"$theme_name") == rose-pine ]]'
# A theme picked while the laptop shows is the laptop theme, Lupine too.
omarchy theme set catppuccin
"$cli" theme-changed catppuccin
"$cli" bar glasses
"$cli" bar laptop
check "a theme picked on the laptop comes back after the glasses" '[[ $(<"$theme_name") == catppuccin ]]'
omarchy theme set lupine
"$cli" theme-changed lupine
: >"$log"
"$cli" bar glasses
"$cli" bar laptop
check "a Lupine picked on the laptop stays" '[[ $(<"$theme_name") == lupine ]] && ! grep -q "omarchy theme set" "$log"'
"$cli" theme-changed >/dev/null 2>&1 && bad_rc=0 || bad_rc=$?
check "theme-changed needs a theme" '[[ $bad_rc == 1 ]]'
# No shell.json: the theme still follows the glasses.
echo tokyo-night >"$theme_name"
mv "$shell_json" "$tmp/shell.keep"
"$cli" bar glasses
"$cli" bar laptop
check "without a shell.json the theme still comes back" '[[ $(<"$theme_name") == tokyo-night ]]'
mv "$tmp/shell.keep" "$shell_json"
"$cli" bar glasses parked >/dev/null 2>&1 && bad_rc=0 || bad_rc=$?
check "parked only goes with laptop" '[[ $bad_rc == 1 ]]'

# glasses-theme: light (Lupine) by default; dark (Vantablack) is a flag, kept across plugs.
dark_flag="$HOME/.local/state/tapestry/glasses-theme-dark"
before_file="$HOME/.local/state/tapestry/theme-before"
check "the glasses theme is light by default" '[[ $("$cli" glasses-theme) == light && ! -e $dark_flag ]]'
check "status shows the glasses theme" '"$cli" status >"$tmp/status" && grep -qx "glasses theme: light (lupine)" "$tmp/status"'
check "glasses-theme rejects other values" '! "$cli" glasses-theme blue >/dev/null 2>&1'
check "the menu offers Dark while it is light" 'grep -q "\"tapestry.glasses-theme-dark\".*! -f ~/.local/state/tapestry/glasses-theme-dark.*\"action\":\"tapestry glasses-theme dark\"" "$menu"'
check "the menu offers Light while it is dark" 'grep -q "\"tapestry.glasses-theme-light\".*&& (-f ~/.local/state/tapestry/glasses-theme-dark.*\"action\":\"tapestry glasses-theme light\"" "$menu"'
# Picked while the laptop shows: saved, nothing switches until the glasses take over.
"$cli" bar laptop
echo tokyo-night >"$theme_name"
: >"$log"
"$cli" glasses-theme dark >/dev/null
check "dark on the laptop sets the flag and leaves the theme" '[[ -f $dark_flag && $("$cli" glasses-theme) == dark && $(<"$theme_name") == tokyo-night ]] && ! grep -q "omarchy theme set" "$log"'
check "status shows the dark glasses theme" '"$cli" status >"$tmp/status" && grep -qx "glasses theme: dark (vantablack)" "$tmp/status"'
"$cli" bar glasses
check "dark: the glasses show Vantablack" '[[ $(<"$theme_name") == vantablack && $(<"$before_file") == tokyo-night ]] && ! grep -q "omarchy theme set lupine" "$log"'
"$cli" theme-changed vantablack
check "Vantablack on the glasses changes nothing" '[[ $(<"$before_file") == tokyo-night ]]'
# A theme picked by hand on the glasses, Lupine too, gives way to the dark glasses theme.
omarchy theme set lupine
"$cli" theme-changed lupine
check "a Lupine picked on dark glasses gives way to Vantablack" '[[ $(<"$theme_name") == vantablack && $(<"$before_file") == lupine ]]'
echo tokyo-night >"$before_file"
"$cli" bar laptop
check "dark: unplugging gives back the laptop theme" '[[ $(<"$theme_name") == tokyo-night ]]'
# Switched while the glasses show: at once, and the laptop theme stays the one unplugging gives back.
"$cli" bar glasses
: >"$log"
"$cli" glasses-theme light >/dev/null
check "light on the glasses switches to Lupine at once" '[[ ! -e $dark_flag && $(<"$theme_name") == lupine && $(grep -c "omarchy theme set lupine" "$log") == 1 ]]'
check "  keeping the laptop theme" '[[ $(<"$before_file") == tokyo-night ]]'
"$cli" theme-changed lupine
check "  and its theme-set hook changes nothing" '[[ $(<"$theme_name") == lupine && $(<"$before_file") == tokyo-night ]]'
: >"$log"
"$cli" glasses-theme dark >/dev/null
check "dark on the glasses switches to Vantablack at once" '[[ $(<"$theme_name") == vantablack && $(grep -c "omarchy theme set vantablack" "$log") == 1 && $(<"$before_file") == tokyo-night ]]'
"$cli" theme-changed vantablack
: >"$log"
"$cli" glasses-theme dark >/dev/null
check "dark again changes nothing" '[[ $(<"$theme_name") == vantablack ]] && ! grep -q "omarchy theme set" "$log"'
"$cli" bar laptop
check "after switching on the glasses, unplugging still gives back the laptop theme" '[[ $(<"$theme_name") == tokyo-night ]]'
# A switch that didn't go through leaves Lupine on the dark glasses; unplugging still gives way.
"$cli" bar glasses
echo lupine >"$theme_name"
"$cli" bar laptop
check "a light theme left on dark glasses still gives way" '[[ $(<"$theme_name") == tokyo-night ]]'
# The user's own laptop theme is Lupine: dark glasses give it back.
omarchy theme set lupine
"$cli" theme-changed lupine
"$cli" bar glasses
check "a Lupine laptop: dark glasses show Vantablack" '[[ $(<"$theme_name") == vantablack ]]'
"$cli" bar laptop
check "  and give Lupine back" '[[ $(<"$theme_name") == lupine ]]'
"$cli" glasses-theme light >/dev/null
echo tokyo-night >"$theme_name"
"$cli" theme-changed tokyo-night
# laptop: the glasses keep the laptop's look, its theme and its wallpaper ground. The plugin reads
# the flag through tapestry.lua, so every choice reloads to hand it over at once.
laptop_flag="$HOME/.local/state/tapestry/glasses-theme-laptop"
: >"$log"
"$cli" glasses-theme laptop >/dev/null
check "laptop sets its flag and reloads, so the plugin draws the laptop's look" \
  '[[ -f $laptop_flag && ! -e $dark_flag && $("$cli" glasses-theme) == laptop ]] && grep -q "omarchy-restart-hyprctl" "$log"'
: >"$log"
"$cli" glasses-theme dark >/dev/null
check "dark drops the laptop flag and reloads" '[[ ! -e $laptop_flag && -f $dark_flag ]] && grep -q "omarchy-restart-hyprctl" "$log"'
: >"$log"
"$cli" glasses-theme light >/dev/null
check "light drops both flags and reloads" '[[ ! -e $laptop_flag && ! -e $dark_flag ]] && grep -q "omarchy-restart-hyprctl" "$log"'
# While the glasses show, the look changes with the theme, so the outgoing theme's wallpaper never
# lights up on them: laptop reloads once the laptop's theme is back, a glasses theme before its own
# goes on.
"$cli" bar glasses
: >"$log"
"$cli" glasses-theme laptop >/dev/null
check "laptop on the glasses: the laptop's theme back first, then the reload" \
  '(( $(grep -n "omarchy theme set tokyo-night" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy-restart-hyprctl" "$log" | tail -1 | cut -d: -f1) ))'
: >"$log"
"$cli" glasses-theme light >/dev/null
check "light on the glasses: the reload first, then Lupine" \
  '(( $(grep -n "omarchy-restart-hyprctl" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy theme set lupine" "$log" | head -1 | cut -d: -f1) ))'
"$cli" bar laptop
check "  and unplugging still gives back the laptop theme" '[[ $(<"$theme_name") == tokyo-night ]]'

# A disable the shell refuses leaves the plugin in place, so Omarchy can still give its own back.
"$cli" enable >/dev/null
OMARCHY_PLUGIN_FAILS=1 "$cli" disable >/dev/null 2>&1
check "a failed plugin disable keeps the notifications plugin" '[[ -f $notif/manifest.json ]]'
check "a failed plugin disable keeps the dock plugin" '[[ -f $dock/manifest.json ]]'
check "a failed plugin disable keeps the omnibar plugin" '[[ -f $omnibar/manifest.json ]]'
"$cli" disable >/dev/null
# A shell that won't enable the plugins (not running yet) fails enable, so an installer retries.
OMARCHY_PLUGIN_FAILS=1 "$cli" enable >/dev/null 2>&1 && enable_rc=0 || enable_rc=$?
check "enable fails when the shell can't enable its plugins" '[[ $enable_rc == 1 ]]'
"$cli" disable >/dev/null

# The agent skill: enable links it wherever Omarchy links its own skills, each agent's skills
# folder made when missing as Omarchy makes them, whichever agent is the default; nothing stops
# enable, and a folder that can't be made is a note.
rm -rf "$HOME/.claude" "$HOME/.codex" "$HOME/.agents" "$HOME/.pi" "$HOME/.gemini" "$HOME/.hermes"
echo 'not a folder' >"$HOME/.codex"
"$cli" enable >/dev/null 2>"$tmp/skill-err" && skill_rc=0 || skill_rc=$?
check "enable links the agent skill into every agent's skills folder Omarchy links into" \
  '[[ $skill_rc == 0 && $(readlink "${skill_links[0]}") == "$skill_target" && $(readlink "${skill_links[2]}") == "$skill_target" &&
    $(readlink "$HOME/.pi/agent/skills/tapestry-agent") == "$skill_target" && $(readlink "$HOME/.gemini/config/skills/tapestry-agent") == "$skill_target" &&
    $(readlink "$HOME/.hermes/skills/tapestry-agent") == "$skill_target" && $(<"$HOME/.codex") == "not a folder" ]]'
rm -f "$HOME/.codex"
rm -rf "$HOME/.agents"
mkdir -p "$HOME/.agents"
echo 'not a folder' >"$HOME/.agents/skills"
"$cli" refresh 2>"$tmp/skill-err" && skill_rc=0 || skill_rc=$?
check "  a link that can't be made is a note, not a failure" \
  '[[ $skill_rc == 0 && $(<"$HOME/.agents/skills") == "not a folder" ]] && grep -q "couldn.t link the tapestry-agent skill at $HOME/.agents/skills/tapestry-agent" "$tmp/skill-err"'
rm -f "$HOME/.agents/skills"
mkdir -p "$HOME/.codex"
"$cli" refresh
check "  refresh links it for agents installed since" 'links_to "$skill_target"'
# Nothing depends on which agent is the default, or on there being one.
rm -f "$HOME/.config/omarchy/defaults/agent"
rm -rf "$HOME/.claude" "$HOME/.codex"
"$cli" refresh 2>/dev/null
check "  with no default agent, the same folders" 'links_to "$skill_target"'
mkdir -p "$HOME/.hermes/profiles/work"
"$cli" refresh 2>/dev/null
check "  and each Hermes profile's, as Omarchy links them" '[[ $(readlink "$HOME/.hermes/profiles/work/skills/tapestry-agent") == "$skill_target" ]]'
echo claude >"$HOME/.config/omarchy/defaults/agent"
# A stale link of ours (a checkout's, from dev mode) is replaced; a missing one comes back.
ln -sfn "$tmp/old checkout/agents/skills/tapestry-agent" "${skill_links[0]}"
rm "${skill_links[1]}"
"$cli" refresh
check "refresh replaces a stale link of ours and restores a missing one" 'links_to "$skill_target"'
# The user's own entries: a folder, and a link to their own copy.
rm "${skill_links[1]}" "${skill_links[2]}"
mkdir -p "${skill_links[1]}"
echo mine >"${skill_links[1]}/SKILL.md"
ln -s "$tmp/my-skill" "${skill_links[2]}"
users_kept() {
  [[ -d ${skill_links[1]} && ! -L ${skill_links[1]} && $(<"${skill_links[1]}/SKILL.md") == mine &&
    $(readlink "${skill_links[2]}") == "$tmp/my-skill" ]]
}
"$cli" enable >/dev/null 2>"$tmp/skill-err"
check "enable leaves the user's own skill entries alone, and says so" \
  'users_kept && [[ $(grep -c "isn.t a link tapestry made" "$tmp/skill-err") == 2 ]]'
"$cli" refresh 2>"$tmp/skill-err"
check "  refresh too, quietly (it runs from the post-update hook)" 'users_kept && ! grep -q "isn.t a link tapestry made" "$tmp/skill-err"'
"$cli" disable >/dev/null
check "disable removes only tapestry's skill links" '[[ ! -e ${skill_links[0]} && ! -L ${skill_links[0]} ]] && users_kept'
"$cli" refresh
check "refresh while disabled links nothing" '[[ ! -e ${skill_links[0]} && ! -L ${skill_links[0]} ]]'
rm -rf "${skill_links[1]}" "${skill_links[2]}"
# The skill only where agent computer use works: by the installed Hyprland (hyprland.pc), else the
# running one. On 0.56 enable doesn't link it, and says why; refresh removes the links tapestry
# made, and only those. Once `omarchy update` installs 0.57, the post-update hook's refresh links
# it, before Hyprland restarts into 0.57.
hyprland_pc 0.56.2
"$cli" enable >/dev/null 2>"$tmp/skill-err"
check "enable on Hyprland 0.56 links no skill, and says why" \
  'no_links && grep -q "agent skills aren.t linked: agent computer use needs Omarchy 4.6 or newer (Hyprland 0.57)" "$tmp/skill-err"'
hyprland_pc 0.57.2
"$cli" refresh
check "  refresh once Omarchy 4.6's Hyprland is installed links it (the post-update hook)" 'links_to "$skill_target"'
HYPR_VERSION_JSON=$(hypr_version 0.56.2 v0.56.2) "$cli" refresh
check "  installed 0.57, still running 0.56 (no restart yet): stays linked" 'links_to "$skill_target"'
rm "${skill_links[2]}"
ln -s "$tmp/my-skill" "${skill_links[2]}"
hyprland_pc 0.56.2
"$cli" refresh 2>"$tmp/skill-err"
check "refresh on Hyprland 0.56 removes tapestry's links, quietly, and keeps the user's" \
  '[[ ! -e ${skill_links[0]} && ! -L ${skill_links[0]} && ! -L ${skill_links[1]} && $(readlink "${skill_links[2]}") == "$tmp/my-skill" && ! -s $tmp/skill-err ]]'
rm -f "${skill_links[2]}" "$OMARCHY_CANVAS_HYPRLAND_PC"
HYPR_VERSION_JSON=$(hypr_version 0.56.2 v0.56.2) "$cli" refresh
check "no hyprland.pc: by the running Hyprland (0.56: not linked)" 'no_links'
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) "$cli" refresh
check "  (0.57: linked)" 'links_to "$skill_target"'
hyprland_pc 0.56.2
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) "$cli" refresh
check "  the installed one decides over the running one" 'no_links'
rm -f "$OMARCHY_CANVAS_HYPRLAND_PC"
"$cli" refresh
check "  neither readable: linked, as before" 'links_to "$skill_target"'
"$cli" disable >/dev/null

# Several skills: each is linked, its status said, and removed by disable. A new skill is a name.
mkdir -p "$tmp/skills/tapestry-present"
echo '# tapestry-present' >"$tmp/skills/tapestry-present/SKILL.md"
export OMARCHY_CANVAS_SKILL_NAMES="tapestry-agent tapestry-present"
rm -rf "$HOME/.claude" "$HOME/.codex" "$HOME/.agents" "$HOME/.hermes/profiles"
# Where status says a skill is linked: Omarchy's agent folders, in its order.
all_skill_dirs() {
  local d home='~' dirs=()
  for d in .agents .claude .codex .pi/agent .gemini/config .hermes; do dirs+=("$home/$d/skills/$1"); done
  echo "${dirs[*]}"
}
"$cli" enable >/dev/null 2>&1
check "every skill in the list is linked for every agent" \
  '[[ $(readlink "$HOME/.claude/skills/tapestry-present") == "$tmp/skills/tapestry-present" && $(readlink "${skill_links[0]}") == "$skill_target" ]]'
"$cli" status >"$tmp/status" 2>&1
check "  status says where each is linked" \
  'grep -qx "skill tapestry-agent: linked $(all_skill_dirs tapestry-agent)" "$tmp/status" &&
    grep -qx "skill tapestry-present: linked $(all_skill_dirs tapestry-present)" "$tmp/status"'
# The default agent's folder gone after enable (removed and installed again): status says how to fix
# it, and refresh, or the first `tapestry agent`, links them again.
rm -rf "$HOME/.claude"
"$cli" status >"$tmp/status" 2>&1
check "  ~/.claude gone: status says they are missing and to run refresh" \
  'grep -qx "skill tapestry-present: linked $(all_skill_dirs tapestry-present | sed "s| ~/.claude/skills/tapestry-present||"); MISSING at ~/.claude/skills/tapestry-present (run .tapestry refresh.)" "$tmp/status"'
"$cli" refresh 2>/dev/null
check "  refresh links them again" '[[ $(readlink "$HOME/.claude/skills/tapestry-present") == "$tmp/skills/tapestry-present" ]]'
rm -rf "$HOME/.claude"
mkdir -p "$HOME/.claude"
"$cli" agent home >/dev/null 2>&1 || true
check "  so does the first tapestry agent command" \
  '[[ $(readlink "$HOME/.claude/skills/tapestry-present") == "$tmp/skills/tapestry-present" && $(readlink "${skill_links[0]}") == "$skill_target" ]]'
# Each skill on its own: the user's own tapestry-present in an agent's folder stays, beside the
# tapestry-agent link made there, and disable leaves it.
rm -f "$HOME/.codex/skills/tapestry-present"
mkdir -p "$HOME/.codex/skills/tapestry-present"
echo mine >"$HOME/.codex/skills/tapestry-present/SKILL.md"
"$cli" enable >/dev/null 2>"$tmp/skill-err"
check "  a user's own tapestry-present is left, beside tapestry-agent's link, and enable says so" \
  '[[ ! -L $HOME/.codex/skills/tapestry-present && $(<"$HOME/.codex/skills/tapestry-present/SKILL.md") == mine &&
    $(readlink "${skill_links[1]}") == "$skill_target" ]] && grep -q "codex/skills/tapestry-present isn.t a link tapestry made" "$tmp/skill-err"'
"$cli" disable >/dev/null
check "  disable removes each" '[[ ! -L $HOME/.claude/skills/tapestry-present && ! -L ${skill_links[0]} ]]'
check "  and leaves the user's own" '[[ $(<"$HOME/.codex/skills/tapestry-present/SKILL.md") == mine ]]'
rm -rf "$HOME/.codex/skills/tapestry-present"
unset OMARCHY_CANVAS_SKILL_NAMES
# The package's own list (no OMARCHY_CANVAS_SKILL_NAMES) is tapestry-agent and tapestry-present.
"$cli" enable >/dev/null 2>&1
check "the packaged list links tapestry-agent and tapestry-present" \
  '[[ $(readlink "$HOME/.claude/skills/tapestry-present") == "$tmp/skills/tapestry-present" && $(readlink "${skill_links[0]}") == "$skill_target" ]]'
"$cli" disable >/dev/null
rm -rf "$tmp/skills/tapestry-present"
# A package without one of them (built before it existed): the other is linked, nothing said.
"$cli" enable >/dev/null 2>"$tmp/skill-err" && skill_rc=0 || skill_rc=$?
check "  a package without tapestry-present links tapestry-agent alone, quietly" \
  '[[ $skill_rc == 0 && $(readlink "${skill_links[0]}") == "$skill_target" && ! -e $HOME/.claude/skills/tapestry-present && ! -L $HOME/.claude/skills/tapestry-present ]] && ! grep -q "tapestry-present" "$tmp/skill-err"'
"$cli" disable >/dev/null

# Agent computer use's tools, readied by enable and refresh ahead of the first click: hypruse and
# deskpilot with uv, deskpilot's plugin built for the running Hyprland; once ready, a refresh
# changes nothing.
rm -rf "$uv_tools" "$uv_bin" "$HOME/.local/share/deskpilot" "$A11Y_SWITCH"
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2)
export HYPR_VERSION_JSON
# Omarchy's Chrome flags file, its last line without a newline; Chromium's has the flag already.
chrome_flags="$HOME/.config/chrome-flags.conf" chromium_flags="$HOME/.config/chromium-flags.conf"
mkdir -p "$HOME/.config"
printf '%s' '--ozone-platform=wayland' >"$chrome_flags"
printf '%s\n' '--ozone-platform=wayland' '--force-renderer-accessibility' >"$chromium_flags"
: >"$log"
"$cli" enable >/dev/null 2>"$tmp/agent-err"
check "enable installs hypruse and deskpilot with uv and builds deskpilot's plugin" \
  'grep -qx "uv tool install --force hypruse==[0-9.]*" "$log" && grep -q "^uv tool install --force deskpilot @ git+https://github.com/alxrod/deskpilot@" "$log" &&
    grep -qx "deskpilot plugin build" "$log" && [[ -f $HOME/.local/share/deskpilot/deskpilot-abc-123.so ]]'
"$cli" status >"$tmp/status" 2>&1
check "  status: hypruse with its doctor, deskpilot's plugin built" \
  'grep -qx "hypruse:   $uv_bin/hypruse; doctor: no failures" "$tmp/status" && grep -q "^deskpilot: [0-9a-f]\{7\}; plugin built for this Hyprland" "$tmp/status"'
check "enable gives Chrome its accessibility tree: the flag on a line of its own, the session switch on" \
  '[[ $(<"$chrome_flags") == $'"'"'--ozone-platform=wayland\n--force-renderer-accessibility'"'"' && $(<"$A11Y_SWITCH") == on ]]'
check "  and records only the file it added the flag to" \
  '[[ $(<"$HOME/.local/state/tapestry/chrome-a11y") == "$chrome_flags" && $(grep -c force-renderer "$chromium_flags") == 1 ]]'
check "  status says so" 'grep -qx "chrome a11y: flag chrome-flags.conf chromium-flags.conf; session switch on; on at each login" "$tmp/status"'
HYPRUSE_DOCTOR=$'[ok] session\n[FAIL] dependencies missing: grim\n[FAIL] screenshot' "$cli" status >"$tmp/status" 2>&1
check "  and names what hypruse's doctor fails" \
  'grep -qx "hypruse:   $uv_bin/hypruse; doctor: 2 failing (dependencies missing: grim;screenshot)" "$tmp/status"'
snapshot() { find "$HOME" "$uv_tools" "$uv_bin" -printf '%P %y %l %T@\n' 2>/dev/null | sort; }
before=$(snapshot)
: >"$log"
"$cli" refresh 2>"$tmp/agent-err"
"$cli" refresh 2>>"$tmp/agent-err"
check "refresh twice when ready changes nothing and says nothing" \
  '[[ $(snapshot) == "$before" && ! -s $tmp/agent-err ]] && ! grep -qE "^(uv tool install|deskpilot)" "$log"'
rm -f "$HOME/.local/share/deskpilot/deskpilot-abc-123.so"
"$cli" refresh 2>/dev/null
echo off >"$A11Y_SWITCH"
"$cli" refresh 2>/dev/null
check "a new login (switch off again): refresh turns it on" '[[ $(<"$A11Y_SWITCH") == on ]]'
check "  a new Hyprland (no build for its commit): refresh builds the plugin again" '[[ -f $HOME/.local/share/deskpilot/deskpilot-abc-123.so ]]'
mkdir -p "$tmp/own-bin"
printf '#!/usr/bin/env bash\necho "own hypruse $*" >>"$CALLS"\n' >"$tmp/own-bin/hypruse"
chmod +x "$tmp/own-bin/hypruse"
rm -rf "$uv_tools/hypruse" "$uv_bin/hypruse"
: >"$log"
PATH="$tmp/own-bin:$PATH" "$cli" refresh 2>/dev/null
check "a hypruse of the user's own on PATH is kept: uv installs none" '! grep -q "install --force hypruse" "$log"'
rm -rf "$uv_tools" "$uv_bin" "$HOME/.local/share/deskpilot"
OMARCHY_CANVAS_AGENT_NEEDS="uv:uv nonexistent-cc:gcc nonexistent-make:make" "$cli" refresh 2>"$tmp/agent-err"
check "without the build tools: the one pacman command, nothing installed" \
  'grep -qx "tapestry: agent computer use needs gcc make: sudo pacman -S --needed gcc make" "$tmp/agent-err" && [[ ! -e $uv_bin ]]'
OMARCHY_CANVAS_AGENT_NEEDS="uv:uv nonexistent-cc:gcc" "$cli" status >"$tmp/status" 2>&1
check "  and status says it" \
  'grep -qx "agent tools: gcc missing (sudo pacman -S --needed gcc, then .tapestry refresh.)" "$tmp/status" && grep -q "^hypruse:   not installed" "$tmp/status" && grep -q "^deskpilot: not installed" "$tmp/status"'
mv "$stubs/uv" "$stubs/uv.off"
"$cli" status >"$tmp/status" 2>&1
check "  without uv: status says deskpilot needs it" \
  'grep -qx "agent tools: uv missing (sudo pacman -S --needed uv, then .tapestry refresh.)" "$tmp/status" && grep -q "^deskpilot: can.t install or check it without uv" "$tmp/status"'
mv "$stubs/uv.off" "$stubs/uv"
UV_FAILS=1 "$cli" refresh 2>"$tmp/agent-err" && agent_rc=0 || agent_rc=$?
check "a failed uv install is a note, not a failure" '[[ $agent_rc == 0 ]] && grep -q "couldn.t install deskpilot with uv: network down" "$tmp/agent-err"'
hyprland_pc 0.56.2
: >"$log"
HYPR_VERSION_JSON=$(hypr_version 0.56.2 v0.56.2) "$cli" refresh 2>/dev/null
check "Hyprland 0.56 (no agent computer use): nothing installed or built" '! grep -qE "^(uv|deskpilot) " "$log"'
rm -f "$OMARCHY_CANVAS_HYPRLAND_PC"
"$cli" disable >/dev/null
check "disable takes out only the flag tapestry added, and no switch at the next login" \
  '[[ $(<"$chrome_flags") == --ozone-platform=wayland && $(grep -c force-renderer "$chromium_flags") == 1 && ! -e $HOME/.local/state/tapestry/chrome-a11y ]]'
rm -f "$chrome_flags" "$chromium_flags"

# Omarchy's default agent is the user's choice, made in Omarchy: enable never picks one or asks
# about it, set or not.
agent_file="$HOME/.config/omarchy/defaults/agent"
rm -f "$agent_file"
: >"$log"
"$cli" enable >"$tmp/agent-out" 2>"$tmp/agent-err"
check "enable with no default agent picks none, and says nothing about it" \
  '[[ ! -f $agent_file ]] && ! grep -q "omarchy-default-agent" "$log" && ! grep -qi "default agent" "$tmp/agent-out" "$tmp/agent-err"'
"$cli" status >"$tmp/status" 2>&1
check "  status says none is chosen" 'grep -qx "default agent: none (choose one in Omarchy.s Agents panel, or .omarchy default agent NAME.)" "$tmp/status"'
echo codex >"$agent_file"
: >"$log"
"$cli" enable >"$tmp/agent-out" 2>"$tmp/agent-err"
check "  one already chosen stays" '[[ $(<"$agent_file") == codex ]] && ! grep -q "omarchy-default-agent" "$log"'
"$cli" status >"$tmp/status" 2>&1
check "  status names it" 'grep -qx "default agent: codex" "$tmp/status"'
echo claude >"$agent_file"
"$cli" disable >/dev/null
unset HYPR_VERSION_JSON
# Every agent's folder there again, for the dev mode tests' links_to.
mkdir -p "$HOME/.claude" "$HOME/.codex" "$HOME/.agents"

# Moving over from omarchy-canvas: a HOME as the old package left it, then enable.
old_home="$tmp/old-home"
old_state="$old_home/.local/state"
old_plugins="$old_home/.config/omarchy/plugins"
make_old_install() {
  rm -rf "$old_home"
  mkdir -p "$old_state/omarchy/toggles/hypr" "$old_state/omarchy/workspace-layouts" "$old_state/omarchy-canvas" \
    "$old_state/omarchy/current" "$old_home/.config/hypr" "$old_home/.config/omarchy/extensions" \
    "$old_home/.config/omarchy/hooks/post-update.d"
  printf 'local f = io.open("/usr/share/omarchy-canvas/canvas.lua")\nif f then f:close(); dofile("/usr/share/omarchy-canvas/canvas.lua") end\n' \
    >"$old_state/omarchy/toggles/hypr/omarchy-canvas.lua"
  echo 'hl.config({})' >"$old_state/omarchy/toggles/hypr/omarchy-canvas-glasses-off.lua"
  echo 'o.workspace_mode({ workspace = "1", mode = "canvas" })' >"$old_state/omarchy/workspace-layouts/1.lua"
  echo 'o.workspace_mode({ workspace = "2", mode = "scrolling" })' >"$old_state/omarchy/workspace-layouts/2.lua"
  echo 'o.workspace_mode({ default = "canvas" })' >"$old_state/omarchy/workspace-layouts/default.lua"
  : >"$old_state/omarchy-canvas/wear-switch-off"
  echo tokyo-night >"$old_state/omarchy-canvas/theme-before"
  printf '2026-12-01\t1:00:00\t0:45:00\n' >"$old_state/omarchy-canvas/glasses-time.tsv"
  echo lupine >"$old_state/omarchy/current/theme.name"
  echo 'return { window_width = 0.20 }' >"$old_home/.config/hypr/canvas-glasses.lua"
  local id
  for id in dock notifications island glasses-time omnibar; do
    mkdir -p "$old_plugins/omarchy-canvas.$id"
    echo "{\"id\":\"omarchy-canvas.$id\"}" >"$old_plugins/omarchy-canvas.$id/manifest.json"
  done
  # The bar gathered for the glasses, as the old `bar glasses` left it; the omnibar as a bare id.
  cat >"$old_home/.config/omarchy/shell.json" <<'EOF'
{"version":1,"bar":{"position":"top","layout":{
  "left":[],
  "centerBegin":[{"id":"omarchy-canvas.island","edge":"start","canvasGlasses":"island"},{"id":"omarchy.menu","canvasGlasses":"left"},{"id":"omarchy.spacer","size":24,"canvasGlasses":"spacer"}],
  "center":[{"id":"omarchy.clock"}],
  "centerEnd":[{"id":"omarchy.spacer","size":24,"canvasGlasses":"spacer"},{"id":"omarchy-canvas.glasses-time"},{"id":"omarchy.network","canvasGlasses":"right"},{"id":"omarchy-canvas.island","edge":"end","canvasGlasses":"island"}],
  "right":["omarchy-canvas.omnibar"]}}}
EOF
  # The menu rows the old enable wrote, above the user's own.
  cat >"$old_home/.config/omarchy/extensions/omarchy-menu.jsonc" <<'EOF'
{
  // omarchy-canvas: added by `omarchy-canvas enable`, removed by `omarchy-canvas disable`
  "appearance.workspace-layout.canvas": {"icon":"x","label":"Canvas","when":"[[ -f /usr/lib/omarchy-canvas/omarchy-canvas.so ]]","action":"omarchy-canvas default canvas"},
  "trigger.toggle.xreal-wear-on": {"icon":"x","label":"Wear Detection On","when":"[[ -x /usr/bin/omarchy-canvas ]]","action":"omarchy-canvas wear on"},
  "trigger.toggle.xreal-wear-off": {"icon":"x","label":"Wear Detection Off","when":"[[ -x /usr/bin/omarchy-canvas ]]","action":"omarchy-canvas wear off"},
  "personal": {"icon":"x","label":"Personal"}
}
EOF
  printf 'omarchy-canvas refresh\nomarchy-canvas rebuild --if-needed\n' >"$old_home/.config/omarchy/hooks/post-update.d/60-omarchy-canvas"
}
snapshot() { (cd "$old_home" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum); }
make_old_install
old_marks=$(grep -o '"canvasGlasses"' "$old_home/.config/omarchy/shell.json" | wc -l)
: >"$log"
HOME=$old_home "$cli" enable >/dev/null && migrate_rc=0 || migrate_rc=$?
check "migration: enable succeeds" '[[ $migrate_rc == 0 ]]'
check "migration: the old toggles stub is gone" '[[ ! -e $old_state/omarchy/toggles/hypr/omarchy-canvas.lua ]]'
check "migration: the new stub is written" '[[ -f $old_state/omarchy/toggles/hypr/tapestry.lua ]]'
check "migration: the old glasses-off toggle is gone" '[[ ! -e $old_state/omarchy/toggles/hypr/omarchy-canvas-glasses-off.lua ]]'
check "migration: a saved canvas workspace is a tapestry" 'grep -qx "o.workspace_mode({ workspace = \"1\", mode = \"tapestry\" })" "$old_state/omarchy/workspace-layouts/1.lua"'
check "migration: other saved layouts stay" 'grep -qx "o.workspace_mode({ workspace = \"2\", mode = \"scrolling\" })" "$old_state/omarchy/workspace-layouts/2.lua"'
check "migration: a canvas default is a tapestry default" 'grep -qx "o.workspace_mode({ default = \"tapestry\" })" "$old_state/omarchy/workspace-layouts/default.lua"'
check "migration: the state dir moves" '[[ ! -e $old_state/omarchy-canvas && -f $old_state/tapestry/glasses-time.tsv ]]'
check "migration: the old off flag goes, and wear detection is off" '[[ ! -e $old_state/tapestry/wear-switch-off && $(HOME=$old_home "$cli" wear) == off ]]'
check "migration: theme-before moves with it" '[[ $(<"$old_state/tapestry/theme-before") == tokyo-night ]]'
check "migration: the glasses theme stays in force" '[[ $(<"$old_state/omarchy/current/theme.name") == lupine ]] && ! grep -q "omarchy theme set" "$log"'
check "migration: the user's glasses settings move" '[[ ! -e $old_home/.config/hypr/canvas-glasses.lua ]] && grep -q "0.20" "$old_home/.config/hypr/tapestry-glasses.lua"'
for id in dock notifications island glasses-time omnibar; do
  check "migration: omarchy-canvas.$id is disabled, then deleted" \
    'grep -qx "omarchy plugin disable omarchy-canvas.$id" "$log" && [[ ! -e $old_plugins/omarchy-canvas.$id ]]'
done
check "migration: the old omnibar goes before the new one is enabled" \
  '(( $(grep -n "omarchy plugin disable omarchy-canvas.omnibar" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy plugin enable tapestry.omnibar" "$log" | head -1 | cut -d: -f1) ))'
check "migration: the new plugins are installed" '[[ -f $old_plugins/tapestry.dock/manifest.json && -f $old_plugins/tapestry.island/manifest.json && -f $old_plugins/tapestry.omnibar/manifest.json ]]'
old_shell="$old_home/.config/omarchy/shell.json"
check "migration: no old bar ids are left" '! grep -q "omarchy-canvas\." "$old_shell"'
check "migration: the island ends keep their place" \
  '[[ $(jq -c "[.bar.layout.centerBegin[0].id, .bar.layout.centerEnd[-1].id, .bar.layout.centerEnd[-1].edge]" "$old_shell") == "[\"tapestry.island\",\"tapestry.island\",\"end\"]" ]]'
check "migration: glasses time and a bare omnibar id are renamed" \
  '[[ $(jq -c "[.bar.layout.centerEnd[1].id, .bar.layout.right[0]]" "$old_shell") == "[\"tapestry.glasses-time\",\"tapestry.omnibar\"]" ]]'
check "migration: the canvasGlasses marks stay" '[[ $(grep -o "\"canvasGlasses\"" "$old_shell" | wc -l) == "$old_marks" ]]'
HOME=$old_home "$cli" bar laptop parked
check "migration: bar laptop still finds the gathered widgets" \
  '[[ $(jq -c "[.bar.layout.left[].id, .bar.layout.right[] | if type == \"object\" then .id else . end]" "$old_shell") == "[\"omarchy.menu\",\"tapestry.omnibar\",\"omarchy.network\"]" ]] && ! grep -q canvasGlasses "$old_shell"'
HOME=$old_home "$cli" bar glasses
old_menu="$old_home/.config/omarchy/extensions/omarchy-menu.jsonc"
check "migration: the old menu mark and row are gone" '! grep -q "omarchy-canvas" "$old_menu"'
check "migration: the menu has the new rows once, and the user's" \
  '[[ $(parse_menu "$old_menu") == "appearance.workspace-layout.tapestry personal tapestry tapestry.glasses-theme-dark tapestry.glasses-theme-laptop tapestry.glasses-theme-light tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" && $(grep -c "xreal-wear-on" "$old_menu") == 1 ]]'
check "migration: the old post-update hook is gone" '[[ ! -e $old_home/.config/omarchy/hooks/post-update.d/60-omarchy-canvas && -f $old_home/.config/omarchy/hooks/post-update.d/60-tapestry ]]'
HOME=$old_home "$cli" status >"$tmp/old-status"
check "migration: status lists the tapestry" 'grep -qx "tapestries: 1" "$tmp/old-status"'
snapshot >"$tmp/migrated"
HOME=$old_home "$cli" enable >/dev/null && rerun_rc=0 || rerun_rc=$?
check "migration: running enable again succeeds and changes nothing" '[[ $rerun_rc == 0 ]] && snapshot | cmp -s - "$tmp/migrated"'

# Both state dirs (tapestry enable ran before): what is already in the new one stays, the rest moves.
make_old_install
mkdir -p "$old_state/tapestry"
printf '2026-12-02\t0:10:00\t0:05:00\n' >"$old_state/tapestry/glasses-time.tsv"
echo 'return { window_width = 0.40 }' >"$old_home/.config/hypr/tapestry-glasses.lua"
HOME=$old_home "$cli" enable >/dev/null
check "migration: the new state dir keeps its own files" 'grep -q "^2026-12-02" "$old_state/tapestry/glasses-time.tsv"'
check "migration: the missing ones move over" '[[ $(<"$old_state/tapestry/theme-before") == tokyo-night ]]'
check "migration: only what couldn't move stays behind" '[[ $(ls "$old_state/omarchy-canvas") == glasses-time.tsv ]]'
check "migration: new glasses settings win over the old ones" 'grep -q "0.40" "$old_home/.config/hypr/tapestry-glasses.lua"'

# A shell that can't disable the old plugins keeps them, and enable fails so it is run again.
make_old_install
OMARCHY_PLUGIN_FAILS=1 HOME=$old_home "$cli" enable >/dev/null 2>&1 && failed_rc=0 || failed_rc=$?
check "migration: an old plugin that can't be disabled stays" '[[ -f $old_plugins/omarchy-canvas.dock/manifest.json && -f $old_plugins/omarchy-canvas.island/manifest.json ]]'
check "migration: and enable fails, to be run again" '[[ $failed_rc == 1 ]]'
HOME=$old_home "$cli" enable >/dev/null
check "migration: the next enable finishes it" '[[ -z $(find "$old_plugins" -maxdepth 1 -name "omarchy-canvas.*") ]]'

# Dev mode: tapestry.lua, the commands and passkey-push's watcher from a checkout, all user-level.
# systemctl is a stand-in: passkey-push.service is installed (LoadState loaded) and running, unless
# PASSKEY_LOADSTATE / PASSKEY_ACTIVE say otherwise.
cat >"$stubs/systemctl" <<'EOF'
#!/usr/bin/env bash
echo "systemctl $*" >>"$CALLS"
case "$*" in
  "--user show -p LoadState --value passkey-push.service") echo "${PASSKEY_LOADSTATE:-loaded}" ;;
  "--user is-active --quiet passkey-push.service") [[ ${PASSKEY_ACTIVE:-yes} == yes ]] ;;
esac
EOF
chmod +x "$stubs/systemctl"
state="$HOME/.local/state/tapestry"
dev_state="$state/dev"
dev_bin="$state/dev-bin"
dropin="$HOME/.config/systemd/user/passkey-push.service.d/tapestry-dev.conf"
# Two checkouts: this one, and a copy whose path has a space and systemd's % in it.
ck_a=$root
ck_b="$tmp/check out%b"
mkdir -p "$ck_b"
cp -r "$root/bin" "$root/lua" "$root/passkey-push" "$root/shell" "$ck_b/"
echo '// checkout b' >>"$ck_b/shell/notifications/Service.qml"
# The shell plugins, installed from the stand-in packaged folders (passkey-push's panel as
# `passkey-push pair` leaves it), come from the dev checkout while dev mode is on.
notifications="$HOME/.config/omarchy/plugins/tapestry.notifications"
panel="$HOME/.config/omarchy/plugins/alex.passkey-push"
export OMARCHY_CANVAS_PASSKEY_PLUGIN="$tmp/passkey-plugin"
# plugins_from CHECKOUT: every installed shell plugin's files are CHECKOUT's.
plugins_from() {
  local ck=$1 spec dir src file
  for spec in "tapestry.notifications|shell/notifications|Service.qml" "tapestry.dock|shell/dock|Dock.qml" \
    "tapestry.omnibar|shell/omnibar|MenuSwitch.qml Omnibar.qml BarWidget.qml glow-bridge.py i18n/en.json" \
    "tapestry.island|shell/island|Island.qml" "tapestry.glasses-time|shell/glasses-time|GlassesTime.qml i18n/en.json" \
    "alex.passkey-push|passkey-push/plugin|Card.qml Pairing.qml Panel.qml"; do
    IFS='|' read -r dir src file <<<"$spec"
    for file in $file manifest.json; do
      cmp -s "$ck/$src/$file" "$HOME/.config/omarchy/plugins/$dir/$file" || return 1
    done
  done
}
# plugins_packaged: they are the stand-in packaged ones again.
plugins_packaged() {
  cmp -s "$notifications/Service.qml" "$OMARCHY_CANVAS_NOTIFICATIONS/Service.qml" &&
    cmp -s "$dock/Dock.qml" "$OMARCHY_CANVAS_DOCK/Dock.qml" &&
    cmp -s "$omnibar/Omnibar.qml" "$OMARCHY_CANVAS_OMNIBAR/Omnibar.qml" &&
    cmp -s "$island/Island.qml" "$OMARCHY_CANVAS_ISLAND/Island.qml" &&
    cmp -s "$glasses_time/GlassesTime.qml" "$OMARCHY_CANVAS_GLASSES_TIME/GlassesTime.qml" &&
    cmp -s "$panel/Panel.qml" "$OMARCHY_CANVAS_PASSKEY_PLUGIN/Panel.qml"
}
# Runs a stub as Hyprland would, printing what it asks of hl.env and dofile.
run_stub() {
  PATH=${1:-/usr/bin} lua -e 'hl = { env = function(k, v) print("env " .. k .. "=" .. v) end }
    dofile = function(p) print("dofile " .. p) end' "$stub"
}

: >"$log"
check "dev: off to begin with" '[[ $("$cli" dev) == "Dev mode is off." ]]'
check "dev off when off says so and changes nothing" \
  '[[ $("$cli" dev off) == "Dev mode is off; nothing to undo." && ! -s $log ]]'
"$cli" dev a b >/dev/null 2>&1 && dev_rc=0 || dev_rc=$?
check "dev takes one checkout" '[[ $dev_rc == 1 ]]'

# Not enabled: dev mode needs the stub enable writes.
HOME="$tmp/never-enabled" "$cli" dev "$ck_a" >/dev/null 2>"$tmp/dev-err" && dev_rc=0 || dev_rc=$?
check "dev refuses while tapestry isn't enabled" '[[ $dev_rc == 1 ]] && grep -q "tapestry enable" "$tmp/dev-err" && [[ ! -e $tmp/never-enabled/.local/state/tapestry/dev ]]'

"$cli" enable >/dev/null
mkdir -p "$panel"
cp "$OMARCHY_CANVAS_PASSKEY_PLUGIN"/* "$panel/"
cp "$stub" "$tmp/stub.enabled"
: >"$log"
"$cli" dev "$tmp/no-such-checkout" >/dev/null 2>"$tmp/dev-err" && dev_rc=0 || dev_rc=$?
check "dev: a missing checkout fails with a message" '[[ $dev_rc == 1 ]] && grep -q "no checkout at $tmp/no-such-checkout" "$tmp/dev-err"'
check "  and changes nothing" '[[ ! -e $dev_state && ! -e $dev_bin && ! -e $dropin ]] && cmp -s "$stub" "$tmp/stub.enabled" && ! grep -q restart-hyprctl "$log"'
mkdir -p "$tmp/not-a-checkout/bin" && cp "$cli" "$tmp/not-a-checkout/bin/"
"$cli" dev "$tmp/not-a-checkout" >/dev/null 2>"$tmp/dev-err" && dev_rc=0 || dev_rc=$?
check "dev: a folder without tapestry.lua and passkey-push isn't a checkout" \
  '[[ $dev_rc == 1 ]] && grep -q "it has no lua/tapestry.lua passkey-push/passkey-push" "$tmp/dev-err" && [[ ! -e $dev_state ]]'
ck_old="$tmp/checkout-without-dev"
cp -r "$ck_b" "$ck_old"
sed -i 's/^cmd_dev()/cmd_other()/' "$ck_old/bin/tapestry"
"$cli" dev "$ck_old" >/dev/null 2>"$tmp/dev-err" && dev_rc=0 || dev_rc=$?
check "dev: a checkout without the dev command is refused (dev off couldn't run from it)" \
  '[[ $dev_rc == 1 ]] && grep -q "has no dev command" "$tmp/dev-err" && [[ ! -e $dev_state ]]'

# On. ~/.local/bin is never touched: on Omarchy it comes after /usr/bin on PATH.
mkdir -p "$HOME/.local/bin"
echo 'mine' >"$HOME/.local/bin/tapestry"
: >"$log"
"$cli" dev "$ck_a" >"$tmp/dev-out"
check "dev on records the checkout" '[[ $(<"$dev_state") == "$ck_a" ]]'
check "dev on links the checkout's commands" \
  '[[ $(readlink "$dev_bin/tapestry") == "$ck_a/bin/tapestry" && $(readlink "$dev_bin/tapestry-layout-toggle") == "$ck_a/bin/tapestry-layout-toggle" ]]'
check "dev on leaves a ~/.local/bin/tapestry alone" '[[ ! -L $HOME/.local/bin/tapestry && $(<"$HOME/.local/bin/tapestry") == mine ]]'
check "dev on: the stub loads the checkout's tapestry.lua" '[[ $(run_stub | grep ^dofile) == "dofile $ck_a/lua/tapestry.lua" ]]'
check "dev on: the stub puts the links first on Hyprland's PATH" '[[ $(run_stub /usr/bin:/bin | grep ^env) == "env PATH=$dev_bin:/usr/bin:/bin" ]]'
check "  once: a reload doesn't add it again" '[[ -z $(run_stub "/x:$dev_bin:/usr/bin" | grep ^env) ]]'
check "  and it is a plain file, which Omarchy's toggles load" '[[ -f $stub && ! -L $stub ]]'
printf '%s\n' "# tapestry dev: passkey-push from $ck_a; 'tapestry dev off' removes this file." "[Service]" "ExecStart=" \
  "ExecStart=\"$ck_a/passkey-push/passkey-push\" watch" >"$tmp/dropin.expected"
check "dev on: the drop-in only replaces ExecStart" 'cmp -s "$dropin" "$tmp/dropin.expected"'
check "dev on: daemon-reload, then the running watcher restarts" \
  '(( $(grep -n "systemctl --user daemon-reload" "$log" | head -1 | cut -d: -f1) < $(grep -n "systemctl --user try-restart passkey-push.service" "$log" | head -1 | cut -d: -f1) ))'
check "dev on reloads Hyprland" 'grep -q "omarchy-restart-hyprctl" "$log"'
check "dev on says what runs from where" \
  'grep -q "^Dev mode on, from $ck_a:" "$tmp/dev-out" && grep -q "passkey-push .*$ck_a/passkey-push/passkey-push watch (restarted)" "$tmp/dev-out" && grep -q "still packaged .*plugin (.so)" "$tmp/dev-out"'
check "dev on copies the checkout's shell plugins over the installed ones" 'plugins_from "$ck_a"'
check "  and says so" 'grep -q "shell plugins .*$ck_a/shell/" "$tmp/dev-out"'
check "dev on points the agent skill's links at the checkout's" 'links_to "$ck_a/agents/skills/tapestry-agent"'
check "  tapestry-present's too" '[[ $(readlink "$HOME/.claude/skills/tapestry-present") == "$ck_a/agents/skills/tapestry-present" ]]'
check "dev with no argument names the checkout" '[[ $("$cli" dev) == "Dev mode is on, from $ck_a." ]]'
# grep without -q: one that stops at an early line would fail the pipe under pipefail.
check "status shows dev mode" '"$cli" status | grep -x "dev mode:  $ck_a" >/dev/null'

# Nothing that writes the stub (enable, and the migration inside it) or runs around it (refresh,
# update, the post-update and theme-set hooks, bar) puts the packaged path back while dev mode is on.
cp "$stub" "$tmp/stub.dev"
stub_kept() { cmp -s "$stub" "$tmp/stub.dev"; }
echo stale >"$notifications/Service.qml"
"$cli" enable >/dev/null
check "dev mode survives enable" 'stub_kept'
check "  and enable copies the checkout's shell plugins" 'plugins_from "$ck_a"'
mkdir -p "$HOME/.local/state/omarchy/toggles/hypr"
echo 'dofile("/usr/share/omarchy-canvas/canvas.lua")' >"$HOME/.local/state/omarchy/toggles/hypr/omarchy-canvas.lua"
"$cli" enable >/dev/null
check "dev mode survives the migration from omarchy-canvas" 'stub_kept && [[ ! -e $HOME/.local/state/omarchy/toggles/hypr/omarchy-canvas.lua ]]'
echo stale >"$notifications/Service.qml"
echo stale >"$panel/Panel.qml"
"$cli" refresh
check "dev mode survives refresh" 'stub_kept'
check "  and refresh copies the checkout's shell plugins, not the packaged ones" 'plugins_from "$ck_a"'
"$cli" update --if-needed >/dev/null 2>&1 || true
"$cli" rebuild >/dev/null 2>&1 || true
check "dev mode survives update and rebuild" 'stub_kept'
# The hooks run `tapestry` by name: with Hyprland's PATH, that is the checkout's.
: >"$log"
PATH="$dev_bin:$PATH" bash "$hook" >/dev/null 2>&1 || true
check "dev mode survives the post-update hook" 'stub_kept'
PATH="$dev_bin:$PATH" bash "$theme_hook" catppuccin; sleep 0.3
check "dev mode survives the theme-set hook" 'stub_kept'
echo stale >"$notifications/Service.qml"
"$cli" bar glasses
check "  bar copies the checkout's shell plugins too" 'plugins_from "$ck_a"'
"$cli" bar laptop
check "dev mode survives bar (run after every plugin load)" 'stub_kept'
check "dev mode is still on" '[[ $(<"$dev_state") == "$ck_a" && -L $dev_bin/tapestry && -f $dropin ]]'

# Switch to another checkout: everything follows it.
: >"$log"
"$cli" dev "$ck_b" >"$tmp/dev-out"
check "dev switches checkouts" '[[ $(<"$dev_state") == "$ck_b" && $(readlink "$dev_bin/tapestry") == "$ck_b/bin/tapestry" ]]'
check "  the stub loads the new one" '[[ $(run_stub | grep ^dofile) == "dofile $ck_b/lua/tapestry.lua" ]] && ! grep -qF "$ck_a/" "$stub"'
check "  the drop-in quotes a path with a space and escapes %" 'grep -qxF "ExecStart=\"$tmp/check out%%b/passkey-push/passkey-push\" watch" "$dropin" && [[ $(grep -c "^ExecStart" "$dropin") == 2 ]]'
check "  the watcher restarts again" 'grep -q "systemctl --user try-restart passkey-push.service" "$log"'
check "  and it says so" 'grep -q "^Dev mode switched from $ck_a to $ck_b:" "$tmp/dev-out"'
check "  the shell plugins follow it" 'plugins_from "$ck_b" && grep -q "checkout b" "$notifications/Service.qml"'
check "  the skill's links go to the packaged one, as that checkout has none" 'links_to "$skill_target"'
# A checkout with one of the skills: that one comes from it, the other stays packaged.
mkdir -p "$ck_b/agents/skills/tapestry-agent" "$tmp/skills/tapestry-present"
echo '# tapestry-agent, checkout b' >"$ck_b/agents/skills/tapestry-agent/SKILL.md"
echo '# tapestry-present' >"$tmp/skills/tapestry-present/SKILL.md"
"$cli" refresh
check "  a checkout with only tapestry-agent: that one from it, tapestry-present packaged" \
  '[[ $(readlink "${skill_links[0]}") == "$ck_b/agents/skills/tapestry-agent" && $(readlink "$HOME/.claude/skills/tapestry-present") == "$tmp/skills/tapestry-present" ]]'
rm -r "$ck_b/agents" "$tmp/skills/tapestry-present"
"$cli" refresh
check "  and back to the packaged one when it goes" 'links_to "$skill_target"'

# A refused foreign file in the links folder.
: >"$log"
rm "$dev_bin/tapestry-layout-toggle"
echo 'not ours' >"$dev_bin/tapestry-layout-toggle"
"$cli" dev "$ck_a" >/dev/null 2>"$tmp/dev-err" && dev_rc=0 || dev_rc=$?
check "dev refuses to replace a command it didn't link" '[[ $dev_rc == 1 && $(<"$dev_bin/tapestry-layout-toggle") == "not ours" ]] && grep -q "move it away" "$tmp/dev-err"'
check "  and changes nothing" '[[ $(<"$dev_state") == "$ck_b" ]] && ! grep -q restart-hyprctl "$log"'
rm "$dev_bin/tapestry-layout-toggle"
ln -s "$ck_b/bin/tapestry-layout-toggle" "$dev_bin/tapestry-layout-toggle"

# The checkout is deleted while in dev mode.
mv "$ck_b" "$tmp/ck_b.away"
check "status says the checkout is gone" '"$cli" status | grep -x "dev mode:  $ck_b (gone: .*tapestry dev off.*)" >/dev/null'
check "dev says it is gone" '[[ $("$cli" dev) == *"which is gone"* ]]'
check "the stub falls back to the packaged tapestry.lua" '[[ $(run_stub | grep ^dofile) == "dofile $OMARCHY_CANVAS_LUA" ]]'
"$cli" refresh
check "refresh falls back to the packaged shell plugins" 'plugins_packaged'
# Off, run from another checkout (the links point nowhere now).
: >"$log"
"$ck_a/bin/tapestry" dev off >"$tmp/dev-out"
check "dev off cleans up after a deleted checkout" '[[ ! -e $dev_state && ! -e $dev_bin && ! -e $dropin && ! -e ${dropin%/*} ]]'
check "dev off writes exactly the stub enable writes" 'cmp -s "$stub" "$tmp/stub.enabled"'
check "dev off: daemon-reload and the watcher back on the package" \
  'grep -q "systemctl --user daemon-reload" "$log" && grep -q "systemctl --user try-restart passkey-push.service" "$log"'
check "dev off reloads Hyprland and says so" 'grep -q omarchy-restart-hyprctl "$log" && grep -q "^Dev mode off (was $ck_b)" "$tmp/dev-out"'
check "dev off leaves a ~/.local/bin/tapestry alone" '[[ $(<"$HOME/.local/bin/tapestry") == mine ]]'
check "status has no dev line once off" '! "$cli" status | grep -q "^dev mode"'
: >"$log"
check "dev off again is a no-op" '[[ $("$cli" dev off) == "Dev mode is off; nothing to undo." && ! -s $log ]]'
mv "$tmp/ck_b.away" "$ck_b"

# No passkey-push installed: the watcher is skipped, with a note.
: >"$log"
PASSKEY_LOADSTATE=not-found "$cli" dev "$ck_a" >"$tmp/dev-out"
check "dev without passkey-push installed skips the watcher" \
  '[[ ! -e $dropin ]] && ! grep -q "daemon-reload\|try-restart" "$log" && grep -q "passkey-push .*isn.t installed" "$tmp/dev-out"'
check "  and redirects the rest" '[[ $(<"$dev_state") == "$ck_a" && -L $dev_bin/tapestry ]] && grep -qF -- "-- tapestry dev:" "$stub"'
check "  the shell plugins included" 'plugins_from "$ck_a"'
"$cli" dev off >"$tmp/dev-out"
check "  off again" 'cmp -s "$stub" "$tmp/stub.enabled" && [[ ! -e $dev_state ]]'
check "dev off copies the packaged shell plugins back" 'plugins_packaged && grep -q "the shell plugins" "$tmp/dev-out"'
check "  and points the skill's links at the packaged one" 'links_to "$skill_target"'

# A stopped watcher isn't started (try-restart), and the summary says when it takes effect.
PASSKEY_ACTIVE=no "$cli" dev "$ck_a" >"$tmp/dev-out"
check "dev with the watcher stopped leaves it stopped" '! grep -q "systemctl --user restart\|systemctl --user start" "$log" && grep -q "(when it next starts)" "$tmp/dev-out"'

# disable turns dev mode off first, and enable afterwards is the packaged one.
: >"$log"
"$cli" disable >/dev/null
check "disable turns dev mode off" '[[ ! -e $dev_state && ! -e $dev_bin && ! -e $dropin && ! -e $stub ]]'
check "  and puts the watcher back on the package" 'grep -q "systemctl --user try-restart passkey-push.service" "$log"'
check "  and removes the skill's links to the checkout" 'no_links'
"$cli" enable >/dev/null
check "enable after disable writes the packaged stub" 'cmp -s "$stub" "$tmp/stub.enabled"'
"$cli" disable >/dev/null

# --- tapestry glasses-simulate ------------------------------------------------------------------
# The plugin's hyprctl tapestry-xreal-simulate, as a file: "MONITOR DEADLINE" (epoch seconds, or
# "-" for none), with the clock at $SIM_NOW. Like the plugin, it runs `tapestry bar glasses` when a
# simulation starts and `tapestry bar laptop` when one ends (off or the deadline), so the theme's
# round trip is the real one. $SIM_REAL: real glasses are plugged in ($SIM_REAL_UNWORN: and off the
# head). $SIM_OLD: a plugin from before the command. `unworn` and `worn` keep a third field, "unworn",
# and run `tapestry bar laptop parked` and `tapestry bar glasses` as the plugin's park and unpark do;
# off while unworn ends it as an unplug. The policy itself (deadline, refusals, what's left out, the
# wear path) is in plugin_core_tests.cc.
simbin="$tmp/simbin"
mkdir -p "$simbin"
cat >"$simbin/hyprctl" <<'EOF'
#!/usr/bin/env bash
echo "hyprctl $*" >>"$CALLS"
now=${SIM_NOW:-1000}
reply() {
  if [[ -s $SIM_STATE ]]; then
    read -r mon until worn <"$SIM_STATE"
    if [[ $until == - ]]; then echo "simulated $mon${worn:+ $worn}"; else echo "simulated $mon $((until - now))${worn:+ $worn}"; fi
  elif [[ -n ${SIM_REAL:-} ]]; then echo "connected${SIM_REAL_UNWORN:+ unworn}"
  else echo none; fi
}
end() { rm -f "$SIM_STATE"; "$SIM_CLI" bar laptop >/dev/null; }
if [[ -s $SIM_STATE ]]; then
  read -r _ until _ <"$SIM_STATE"
  [[ $until == - ]] || ((now < until)) || end
fi
case "$1" in
  plugin) echo "[{\"name\":\"tapestry\"${SIM_VERSION:+,\"version\":\"$SIM_VERSION\"}}]" ;;
  monitors) echo '[{"name":"eDP-1","focused":false},{"name":"HDMI-A-1","focused":true}]' ;;
  tapestry-xreal-simulate)
    [[ -z ${SIM_OLD:-} ]] || { echo "unknown request"; exit 0; }
    case "${2:-status}" in
      status) reply ;;
      off) [[ ! -s $SIM_STATE ]] || end; reply ;;
      worn | unworn)
        if [[ ! -s $SIM_STATE ]]; then echo "refused: no glasses are simulated (tapestry glasses-simulate on)"; exit 0; fi
        read -r mon until worn <"$SIM_STATE"
        if [[ $2 == unworn && -z $worn ]]; then
          echo "$mon $until unworn" >"$SIM_STATE"; "$SIM_CLI" bar laptop parked >/dev/null
        elif [[ $2 == worn && -n $worn ]]; then
          echo "$mon $until" >"$SIM_STATE"; "$SIM_CLI" bar glasses >/dev/null
        fi
        reply
        ;;
      on)
        if [[ ! -s $SIM_STATE && -n ${SIM_REAL:-} ]]; then echo "refused: XREAL glasses are plugged in"; exit 0; fi
        [[ $3 == eDP-1 || $3 == HDMI-A-1 ]] || { echo "refused: no monitor $3 is showing"; exit 0; }
        started=yes
        [[ ! -s $SIM_STATE ]] || started=""
        worn=""
        [[ ! -s $SIM_STATE ]] || read -r _ _ worn <"$SIM_STATE"
        if [[ -n ${4:-} ]]; then echo "$3 $((now + $4))${worn:+ $worn}" >"$SIM_STATE"; else echo "$3 -${worn:+ $worn}" >"$SIM_STATE"; fi
        [[ -z $started ]] || "$SIM_CLI" bar glasses >/dev/null
        reply
        ;;
      *) echo "usage: tapestry-xreal-simulate on <monitor> [seconds] | off | status" ;;
    esac
    ;;
  *) exit 0 ;;
esac
EOF
chmod +x "$simbin/hyprctl"
export SIM_STATE="$tmp/sim-state" SIM_CLI="$cli"
sim() { PATH="$simbin:$PATH" "$cli" "$@"; }
sim_rc() { rc=0; out=$(sim "$@" 2>"$tmp/sim-err") || rc=$?; err=$(<"$tmp/sim-err"); }
echo tokyo-night >"$theme_name"
rm -f "$SIM_STATE" "$HOME/.local/state/tapestry/theme-before"
"$cli" bar laptop >/dev/null
: >"$log"

check "glasses-simulate says off at first" '[[ $(sim glasses-simulate) == off ]]'
sim status >"$tmp/sim-status"
check "  status shows no glasses" 'grep -qx "glasses:   none" "$tmp/sim-status"'
sim_rc glasses-simulate on --for 30m
check "on: the focused monitor, for 30m as seconds" '[[ $rc == 0 ]] && grep -qx "hyprctl tapestry-xreal-simulate on HDMI-A-1 1800" "$log" && [[ $out == *"on HDMI-A-1 for 30m 0s"* ]]'
check "  the plugin gathers the bar: the glasses theme" '[[ $(<"$theme_name") == lupine && $(grep -c "omarchy theme set lupine" "$log") == 1 ]]'
check "  glasses-simulate says where and how long" '[[ $(SIM_NOW=1001 sim glasses-simulate) == "SIMULATED on HDMI-A-1 (ends in 29m 59s; tapestry glasses-simulate off)" ]]'
SIM_NOW=1001 sim status >"$tmp/sim-status"
check "  tapestry status shows it" 'grep -qx "glasses:   SIMULATED on HDMI-A-1 (ends in 29m 59s; tapestry glasses-simulate off)" "$tmp/sim-status"'
sim_rc glasses-simulate on --for 30m
check "on again: still one simulation, the theme set once" '[[ $rc == 0 && $(<"$SIM_STATE") == "HDMI-A-1 2800" && $(grep -c "omarchy theme set lupine" "$log") == 1 ]]'
sim_rc glasses-simulate on --monitor eDP-1 --for=2h
check "on --monitor moves it, with a new deadline" '[[ $rc == 0 ]] && grep -qx "hyprctl tapestry-xreal-simulate on eDP-1 7200" "$log" && [[ $(sim glasses-simulate) == *"on eDP-1 (ends in 2h 0m;"* ]]'
: >"$log"
sim_rc glasses-simulate off
check "off ends it as an unplug: the laptop theme back" '[[ $rc == 0 && ! -s $SIM_STATE && $(<"$theme_name") == tokyo-night ]] && grep -qx "hyprctl tapestry-xreal-simulate off" "$log"'
check "  and says off" '[[ $(sim glasses-simulate) == off ]]'
: >"$log"
sim_rc glasses-simulate off
check "off again: nothing to do, nothing sent" '[[ $rc == 0 && $out == "Glasses simulation is already off." ]] && ! grep -q "tapestry-xreal-simulate off" "$log"'

# Simulation shows whichever glasses theme is chosen, and the choice applies to it at once.
sim glasses-theme dark >/dev/null
: >"$log"
sim_rc glasses-simulate on
check "dark chosen: simulation shows Vantablack" '[[ $rc == 0 && $(<"$theme_name") == vantablack ]] && ! grep -q "omarchy theme set lupine" "$log"'
sim glasses-theme light >/dev/null
check "  light while simulating: Lupine at once" '[[ $(<"$theme_name") == lupine && $(<"$HOME/.local/state/tapestry/theme-before") == tokyo-night ]]'
sim glasses-theme dark >/dev/null
check "  dark again: Vantablack at once" '[[ $(<"$theme_name") == vantablack ]]'
sim glasses-simulate off >/dev/null
check "  off from dark: the laptop theme back" '[[ $(<"$theme_name") == tokyo-night ]]'
sim glasses-simulate on >/dev/null
check "  on again: the saved dark choice" '[[ $(<"$theme_name") == vantablack ]]'
sim glasses-simulate off >/dev/null
sim glasses-theme light >/dev/null
: >"$log"

sim_rc glasses-simulate on
check "on with no --for: no deadline" '[[ $rc == 0 ]] && grep -qx "hyprctl tapestry-xreal-simulate on HDMI-A-1" "$log" && [[ $(sim glasses-simulate) == "SIMULATED on HDMI-A-1 (until tapestry glasses-simulate off or logout)" ]]'
sim glasses-simulate off >/dev/null
sim_rc glasses-simulate on --for 90
check "--for 90: seconds" 'grep -qx "hyprctl tapestry-xreal-simulate on HDMI-A-1 90" "$log"'
check "  the deadline passes: it ends on its own, theme back" '[[ $(SIM_NOW=1090 sim glasses-simulate) == off && $(<"$theme_name") == tokyo-night ]]'
sim_rc glasses-simulate on --for 1h30m
check "--for 1h30m" '[[ $rc == 0 ]] && grep -qx "hyprctl tapestry-xreal-simulate on HDMI-A-1 5400" "$log"'
sim glasses-simulate off >/dev/null
for bad in 0 0m abc 5d -5 169h 1m30 ""; do
  : >"$log"
  sim_rc glasses-simulate on --for "$bad"
  check "--for '$bad' is refused before asking the plugin" '[[ $rc == 1 && $err == *"--for takes a duration"* ]] && ! grep -q "simulate on" "$log"'
done
sim_rc glasses-simulate on --monitor 'eDP-1;rm'
check "a monitor name with odd characters is refused" '[[ $rc == 1 && $err == *"isn'"'"'t a monitor name"* ]]'
sim_rc glasses-simulate on --monitor DP-9
check "a monitor that isn't showing: the plugin's refusal" '[[ $rc == 1 && $err == "tapestry: no monitor DP-9 is showing" ]]'
check "glasses-simulate rejects other verbs and flags" '! sim glasses-simulate maybe >/dev/null 2>&1 && ! sim glasses-simulate on --bogus >/dev/null 2>&1 && ! sim glasses-simulate off now >/dev/null 2>&1'

SIM_REAL=1 sim_rc glasses-simulate on
check "real glasses in: on is refused" '[[ $rc == 1 && $err == "tapestry: XREAL glasses are plugged in" && ! -s $SIM_STATE ]]'
check "  glasses-simulate says why it is off" '[[ $(SIM_REAL=1 sim glasses-simulate) == "off (real XREAL glasses are plugged in)" ]]'
SIM_REAL=1 sim status >"$tmp/sim-status"
check "  status shows the real ones" 'grep -qx "glasses:   XREAL plugged in" "$tmp/sim-status"'

SIM_OLD=1 sim_rc glasses-simulate on
check "a plugin without the command: says to update" '[[ $rc == 1 && $err == *"can'"'"'t simulate glasses; update it"* ]]'
SIM_OLD=1 sim status >"$tmp/sim-status"
check "  and status has no glasses line" '! grep -q "^glasses:" "$tmp/sim-status"'
rc=0; "$cli" glasses-simulate on >/dev/null 2>"$tmp/sim-err" || rc=$?
check "no plugin loaded: refused, with the reason" '[[ $rc == 1 ]] && grep -q "plugin isn.t loaded" "$tmp/sim-err"'
"$cli" status >"$tmp/sim-status"
check "  status has no glasses line" '! grep -q "^glasses:" "$tmp/sim-status"'
rm -f "$SIM_STATE"

# --- tapestry glasses-simulate unworn | worn ----------------------------------------------------
screen_file="$HOME/.local/state/tapestry/screen"
: >"$log"
sim_rc glasses-simulate unworn
check "unworn without a simulation: a clear error, nothing sent" '[[ $rc == 1 && $err == *"no glasses are simulated"*"tapestry glasses-simulate on"* ]] && ! grep -q "tapestry-xreal-simulate unworn" "$log"'
sim_rc glasses-simulate worn
check "  worn too" '[[ $rc == 1 && $err == *"no glasses are simulated"* ]] && ! grep -q "tapestry-xreal-simulate worn" "$log"'
SIM_REAL=1 sim_rc glasses-simulate unworn
check "  real glasses in: their sensor decides" '[[ $rc == 1 && $err == *"real XREAL glasses are plugged in; their wear sensor"* ]] && ! grep -q "tapestry-xreal-simulate unworn" "$log"'
rc=0; "$cli" glasses-simulate unworn >/dev/null 2>"$tmp/sim-err" || rc=$?
check "  no plugin loaded: refused" '[[ $rc == 1 ]] && grep -q "plugin isn.t loaded" "$tmp/sim-err"'
check "  extra words are a usage error" '! sim glasses-simulate unworn now >/dev/null 2>&1 && ! sim glasses-simulate worn Virtual-1 >/dev/null 2>&1'

sim glasses-simulate on >/dev/null
: >"$log"
sim_rc glasses-simulate unworn
check "unworn: sent to the plugin, and said" '[[ $rc == 0 && $out == "Simulated glasses off the head: their screen goes black"* ]] && grep -qx "hyprctl tapestry-xreal-simulate unworn" "$log"'
check "  the laptop's screen, bar and theme (parked)" '[[ $(<"$screen_file") == laptop && $(<"$theme_name") == tokyo-night ]]'
check "  glasses-simulate says off the head" '[[ $(sim glasses-simulate) == "SIMULATED on HDMI-A-1, off the head (until tapestry glasses-simulate off or logout)" ]]'
sim status >"$tmp/sim-status"
check "  tapestry status says off the head" 'grep -qx "glasses:   SIMULATED on HDMI-A-1, off the head (until tapestry glasses-simulate off or logout)" "$tmp/sim-status"'
SIM_VERSION=0.1.4 sim status >"$tmp/sim-status"
check "  also from a plugin that reports its version" 'grep -q "^loaded:    0.1.4\|^loaded:    yes (0.1.4)" "$tmp/sim-status" && grep -qx "glasses:   SIMULATED on HDMI-A-1, off the head (until tapestry glasses-simulate off or logout)" "$tmp/sim-status"'
sim_rc glasses-simulate unworn
check "  unworn again: already off" '[[ $rc == 0 && $out == "The simulated glasses are already off the head." ]]'
sim_rc glasses-simulate worn
check "worn: back on, the glasses' screen again" '[[ $rc == 0 && $out == "Simulated glasses back on the head"* && $(<"$screen_file") == glasses && $(<"$theme_name") == lupine ]] && grep -qx "hyprctl tapestry-xreal-simulate worn" "$log"'
check "  status as before" '[[ $(sim glasses-simulate) == "SIMULATED on HDMI-A-1 (until tapestry glasses-simulate off or logout)" ]]'
sim_rc glasses-simulate worn
check "  worn again: already on" '[[ $rc == 0 && $out == "The simulated glasses are already on the head." ]]'
sim glasses-simulate on --for 30m >/dev/null
sim glasses-simulate unworn >/dev/null
check "a deadline and off the head, both said" '[[ $(SIM_NOW=1001 sim glasses-simulate) == "SIMULATED on HDMI-A-1, off the head (ends in 29m 59s; tapestry glasses-simulate off)" ]]'
sim_rc glasses-simulate off
check "off while off the head: an unplug, the laptop theme back, no wear state left" '[[ $rc == 0 && ! -s $SIM_STATE && $(<"$theme_name") == tokyo-night && $(<"$screen_file") == laptop && $(sim glasses-simulate) == off ]]'
SIM_REAL=1 SIM_REAL_UNWORN=1 sim status >"$tmp/sim-status"
check "real glasses off the head: status says so" 'grep -qx "glasses:   XREAL plugged in, off the head" "$tmp/sim-status"'
check "  glasses-simulate still says why it is off" '[[ $(SIM_REAL=1 SIM_REAL_UNWORN=1 sim glasses-simulate) == "off (real XREAL glasses are plugged in)" ]]'
rm -f "$SIM_STATE"

# The welcome window: installed by enable; opened by `welcome`, and by `welcome --auto` the first
# time on a tapestry, then on an empty tapestry unless "Don't show again" is set.
: >"$log"
"$cli" enable >/dev/null
check "enable installs the welcome plugin" '[[ -f $welcome_dir/Welcome.qml && -f $welcome_dir/tour.js && -f $welcome_dir/manifest.json ]]'
check "enable enables it" 'grep -qx "omarchy plugin enable tapestry.welcome" "$log"'
welcome_seen="$HOME/.local/state/tapestry/welcome-seen"
welcome_off="$HOME/.local/state/tapestry/welcome-off"
# Workspace 3 has no saved layout of its own (the toggle tests above left it a tapestry).
rm -f "$welcome_seen" "$welcome_off" "$modes/3.lua"
busy='{"id":3,"windows":2,"tiledLayout":"tapestry"}'
empty='{"id":3,"windows":0,"tiledLayout":"tapestry"}'
tiled='{"id":3,"windows":0,"tiledLayout":"dwindle"}'
summons() { grep -c "omarchy-shell shell summon tapestry.welcome" "$log" || true; }
: >"$log"
HYPR_ACTIVE=$tiled "$cli" welcome --auto
check "auto: never on a workspace that isn't a tapestry" '[[ $(summons) == 0 && ! -e $welcome_seen ]]'
HYPR_ACTIVE=$busy "$cli" welcome --auto
check "auto: the first time on a tapestry, windows or not" '[[ $(summons) == 1 && -f $welcome_seen ]]'
HYPR_ACTIVE=$busy "$cli" welcome --auto
check "auto: not again on a busy tapestry" '[[ $(summons) == 1 ]]'
HYPR_ACTIVE=$empty "$cli" welcome --auto
check "auto: on an empty tapestry" '[[ $(summons) == 2 ]]'
"$cli" welcome off
HYPR_ACTIVE=$empty "$cli" welcome --auto
check "auto: not once Don't show again is set" '[[ $(summons) == 2 && -f $welcome_off ]]'
"$cli" welcome
check "welcome opens it anyway" '[[ $(summons) == 3 ]]'
"$cli" welcome on
check "welcome on clears Don't show again" '[[ ! -e $welcome_off ]]'
check "welcome fails without the shell" '! SHELL_DOWN=1 "$cli" welcome 2>/dev/null'
# --focus: the tour's Finish brings the welcome window back into focus mode by focusing it.
: >"$log"
HYPR_CLIENTS='[{"address":"0xaa","title":"Tapestry practice 1"},{"address":"0xbb","title":"Welcome to Tapestry"}]' "$cli" welcome --focus && focus_rc=0 || focus_rc=$?
check "welcome --focus focuses the welcome window, by its title" '[[ $focus_rc == 0 ]] && grep -qxF "hyprctl dispatch hl.dsp.focus({ window = \"address:0xbb\" })" "$log"'
: >"$log"
HYPR_CLIENTS='[{"address":"0xaa","title":"Tapestry practice 1"}]' "$cli" welcome --focus && focus_rc=0 || focus_rc=$?
check "  fails, focusing nothing, when it isn't open" '[[ $focus_rc == 1 ]] && ! grep -q "hyprctl dispatch" "$log"'
# --login: as the shell starts, once per Hyprland session, on a tapestry with windows or none.
login() { XDG_RUNTIME_DIR="$tmp/run" HYPRLAND_INSTANCE_SIGNATURE="${SIG:-one}" "$cli" welcome --login; }
mkdir -p "$tmp/run"
: >"$log"
HYPR_ACTIVE=$empty login
check "login: opens on an empty tapestry" '[[ $(summons) == 1 && -f $tmp/run/omarchy-canvas/welcome-login-one ]]'
HYPR_ACTIVE=$empty login
check "login: once per Hyprland session (a shell restart opens nothing)" '[[ $(summons) == 1 ]]'
HYPR_ACTIVE=$busy SIG=two login
check "login: the next session opens it again, windows or not" '[[ $(summons) == 2 ]]'
HYPR_ACTIVE=$tiled SIG=three login
check "login: not on a workspace that isn't a tapestry" '[[ $(summons) == 2 && ! -e $tmp/run/omarchy-canvas/welcome-login-three ]]'
HYPR_ACTIVE=$empty SIG=four SHELL_DOWN=1 login && login_rc=0 || login_rc=$?
check "login: fails while the shell can't open it, and isn't counted" '[[ $login_rc == 1 && ! -e $tmp/run/omarchy-canvas/welcome-login-four ]]'
: >"$log"
HYPR_ACTIVE=$empty SIG=four login
check "  so the watcher's next try opens it" '[[ $(summons) == 1 && -f $tmp/run/omarchy-canvas/welcome-login-four ]]'
"$cli" welcome off
: >"$log"
HYPR_ACTIVE=$empty SIG=five login
check "login: not once Don't show again is set" '[[ $(summons) == 0 ]]'
"$cli" welcome on
rm -f "$welcome_seen"
: >"$log"
HYPR_ACTIVE=$busy SHELL_DOWN=1 "$cli" welcome --auto && auto_rc=0 || auto_rc=$?
check "auto: quiet when the shell is down, and not counted as seen" '[[ $auto_rc == 0 && ! -e $welcome_seen ]]'
"$cli" welcome off
HYPR_ACTIVE=$busy "$cli" welcome --auto
check "auto: the first time even with Don't show again set" '[[ $(summons) == 2 && -f $welcome_seen ]]'
"$cli" welcome on
# Hyprland may still report the old layout right after a change (or dwindle before the plugin
# loads): the saved layout the toggle writes first counts too.
rm -f "$welcome_seen"
printf 'o.workspace_mode({ workspace = "3", mode = "tapestry" })\n' >"$modes/3.lua"
: >"$log"
HYPR_ACTIVE='{"id":3,"windows":2,"tiledLayout":"dwindle"}' "$cli" welcome --auto
check "auto: a saved tapestry counts while Hyprland still says dwindle" '[[ $(summons) == 1 ]]'
HYPR_ACTIVE='{"id":3,"windows":0,"tiledLayout":"dwindle"}' "$cli" welcome --auto
check "auto: and an empty one, from Hyprland's window count" '[[ $(summons) == 2 ]]'
# Omarchy's floating keeps the tiled layout it replaced in Hyprland's report: the saved mode decides.
rm -f "$welcome_seen"
printf 'o.workspace_mode({ workspace = "3", mode = "floating" })\n' >"$modes/3.lua"
: >"$log"
HYPR_ACTIVE=$busy "$cli" welcome --auto
check "auto: not on a floating workspace that Hyprland still reports as tapestry" '[[ $(summons) == 0 && ! -e $welcome_seen ]]'
rm -f "$modes/3.lua"
rm -f "$welcome_seen"
printf 'o.workspace_mode({ workspace = "3", mode = "floating" })\n' >"$modes/3.lua"
: >"$log"
HYPR_ACTIVE=$busy "$toggle"
check "SUPER+L onto tapestry opens it the first time" '[[ $(summons) == 1 ]]'
rm -f "$welcome_seen"
HYPR_ACTIVE=$busy "$toggle"
check "SUPER+L off tapestry doesn't" '[[ $(summons) == 1 ]]'
rm -f "$modes/3.lua"
rm -f "$welcome_seen"
"$cli" disable >/dev/null
: >"$log"
HYPR_ACTIVE=$busy "$cli" welcome --auto
check "auto: never while tapestry isn't enabled" '[[ $(summons) == 0 && ! -e $welcome_seen ]]'
"$cli" enable >/dev/null
rm -f "$welcome_seen"
: >"$log"
# The empty active workspace follows the new default; Hyprland still reports dwindle.
HYPR_WORKSPACES='[{"id":3,"windows":0,"tiledLayout":"dwindle"}]' HYPR_ACTIVE=$tiled "$cli" default tapestry >/dev/null
check "default tapestry opens it the first time on a tapestry" '[[ $(summons) == 1 ]]'
rm -f "$modes/default.lua" "$modes/3.lua"

# onboarding --json: the checklist rows, in order, and their fixes. Only what the user can act on:
# one row for Tapestry being on and up to date, with the one fix it needs; the steps a user takes;
# the optional features last; nothing the user can't change.
has_row() { "$cli" onboarding --json | jq -e --arg id "$1" 'any(.rows[]; .id == $id)' >/dev/null; }
state_of() { "$cli" onboarding --json | jq -r --arg id "$1" '.rows[] | select(.id == $id) | .state'; }
fix_of() { "$cli" onboarding --json | jq -c --arg id "$1" '.rows[] | select(.id == $id) | .fix.argv'; }
fix_label() { "$cli" onboarding --json | jq -r --arg id "$1" '.rows[] | select(.id == $id) | .fix | "\(.label) \(.detached)"'; }
# The rows that depend on what's installed may be missing; the rest are always there.
rows_order='^tapestry default( computer)? wear( passkey)?$'
check "onboarding: the rows, in order" '[[ $("$cli" onboarding --json | jq -r "[.rows[].id] | join(\" \")") =~ $rows_order ]]'
check "onboarding: wear and passkey are the optional features" \
  '[[ $("$cli" onboarding --json | jq -r "[.rows[] | select(.section == \"optional\") | .id] | join(\" \")") =~ ^wear( passkey)?$ ]]'
# Built for this Hyprland, so Update (which comes first) doesn't apply.
echo "hyprland-build-aaa" >"$OMARCHY_CANVAS_PLUGIN"
echo aaa >"$FAKE_BUILD_ID"
check "onboarding: not loaded, Turn on" '[[ $(state_of tapestry) == todo && $(fix_of tapestry) == "[\"tapestry\",\"enable\",\"--reopen-welcome\"]" ]]'
check "onboarding: Turn on runs detached" '[[ $(fix_label tapestry) == "Turn on true" ]]'
check "onboarding: not loaded, plugin_on false" '[[ $("$cli" onboarding --json | jq -r .plugin_on) == false ]]'
export HYPR_PLUGINS=$loaded_list
check "onboarding: loaded, plugin_on true, no Turn on" '[[ $("$cli" onboarding --json | jq -r .plugin_on) == true && $(fix_label tapestry) != "Turn on true" ]]'
echo bbb >"$FAKE_BUILD_ID"
check "onboarding: Hyprland changed, Update in a terminal" '[[ $(state_of tapestry) == todo && $(fix_of tapestry) == "[\"omarchy-launch-floating-terminal-with-presentation\",\"tapestry update\"]" ]]'
check "onboarding: Update runs detached" '[[ $(fix_label tapestry) == "Update true" ]]'
echo aaa >"$FAKE_BUILD_ID"
check "onboarding: built for this Hyprland, no Update" '[[ $(fix_label tapestry) != "Update true" ]]'
: >"$FAKE_BUILD_ID"
check "onboarding: no build ID, no Update" '[[ $(fix_label tapestry) != "Update true" ]]'
echo aaa >"$FAKE_BUILD_ID"
echo stale >"$welcome_dir/Welcome.qml"
check "onboarding: a stale copy, Refresh" '[[ $(state_of tapestry) == todo && $(fix_of tapestry) == "[\"tapestry\",\"refresh\",\"--restart-shell\"]" ]]'
check "onboarding: Refresh runs detached" '[[ $(fix_label tapestry) == "Refresh true" ]]'
check "onboarding: checking changes nothing" '[[ $(<"$welcome_dir/Welcome.qml") == stale ]]'
unset HYPR_PLUGINS
: >"$OMARCHY_CANVAS_PLUGIN"
"$cli" refresh
check "refresh brings the welcome copy up to date" 'cmp -s "$welcome_dir/Welcome.qml" "$OMARCHY_CANVAS_WELCOME/Welcome.qml"'
: >"$log"
"$cli" refresh --restart-shell && restart_rc=0 || restart_rc=$?
check "refresh --restart-shell restarts the shell, then reopens the window" \
  '[[ $restart_rc == 0 ]] && (( $(grep -n "^omarchy restart shell$" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy-shell shell summon tapestry.welcome" "$log" | head -1 | cut -d: -f1) ))'
start=$SECONDS
SHELL_DOWN=1 OMARCHY_CANVAS_WELCOME_TRIES=1 "$cli" refresh --restart-shell 2>/dev/null && restart_rc=0 || restart_rc=$?
check "refresh --restart-shell fails when the shell doesn't come back" '[[ $restart_rc != 0 ]] && (( SECONDS - start < 3 ))'
map_available() { "$cli" onboarding --json | jq -r .map_available; }
check "onboarding: no Map row, and none available until the plugin loads" '! has_row map && [[ $(map_available) == false ]]'
export HYPR_PLUGINS=$loaded_list
check "onboarding: Map available" '[[ $(map_available) == true ]]'
mkdir -p "$(dirname "$disabled_file")"
printf 'reason=no hooks on this CPU\nfeatures=Map, rounded corners\n' >"$disabled_file"
check "onboarding: Map off on this CPU" '[[ $(map_available) == false ]] && ! has_row map'
rm -f "$disabled_file"
unset HYPR_PLUGINS
# The default layout is a switch: on makes tapestry the default, off gives Omarchy's dwindle back.
default_toggle() { "$cli" onboarding --json | jq -c '.rows[] | select(.id == "default") | .toggle'; }
agent_row() { "$cli" onboarding --json | jq -c --arg id "$1" '.rows[] | select(.id == $id)'; }
check "onboarding: the default layout is a switch with tapestry and dwindle" \
  '[[ $(default_toggle | jq -c "[.on_argv, .off_argv]") == "[[\"tapestry\",\"default\",\"tapestry\"],[\"tapestry\",\"default\",\"dwindle\"]]" ]]'
if [[ $(omarchy-hyprland-workspace-layout-default) == tapestry ]]; then
  check "onboarding: tapestry is the default, the switch on (done), saying what on does" \
    '[[ $(default_toggle | jq -r .on) == true && $(state_of default) == done ]] && agent_row default | jq -e "(.label == \"Tapestry is the default layout\") and (.subtitle | startswith(\"Every new workspace\"))" >/dev/null'
else
  check "onboarding: tapestry isn't the default, the switch off (off), saying what off does" \
    '[[ $(default_toggle | jq -r .on) == false && $(state_of default) == off ]] && agent_row default | jq -e "(.label == \"Tapestry isn\u0027t the default layout\") and (.subtitle | startswith(\"New workspaces open in\"))" >/dev/null'
fi
check "onboarding: every row says what Tapestry does for it" \
  '"$cli" onboarding --json | jq -e "all(.rows[]; (.subtitle // \"\") != \"\")" >/dev/null'
wear_toggle() { "$cli" onboarding --json | jq -c '.rows[] | select(.id == "wear") | .toggle'; }
check "onboarding: wear is a switch, off" '[[ $(wear_toggle) == "{\"on\":false,\"on_argv\":[\"tapestry\",\"wear\",\"on\"],\"off_argv\":[\"tapestry\",\"wear\",\"off\"]}" && $(state_of wear) == off ]]'
"$cli" wear on >/dev/null
check "onboarding: wear on" '[[ $(wear_toggle | jq -r .on) == true && $(state_of wear) == done ]]'
"$cli" wear off >/dev/null
export OMARCHY_CANVAS_PASSKEY_PUSH=no-such-passkey-push
check "onboarding: no passkey-push, no row" '! has_row passkey'
printf '#!/usr/bin/env bash\necho "passkey-push $*" >>"$CALLS"\n' >"$tmp/passkey-push"
chmod +x "$tmp/passkey-push"
export OMARCHY_CANVAS_PASSKEY_PUSH="$tmp/passkey-push"
check "onboarding: passkey-push not paired, Connect phone" '[[ $(state_of passkey) == todo && $(fix_of passkey | jq -c ".[1:]") == "[\"pair\",\"--menu\"]" ]]'
check "onboarding: Connect phone runs detached" '[[ $("$cli" onboarding --json | jq -r ".rows[] | select(.id == \"passkey\") | .fix | \"\\(.label) \\(.detached)\"") == "Connect phone true" ]]'
mkdir -p "$HOME/.config/passkey-push"
# pair writes the env file before any phone has connected (and unpair --keep-settings keeps it).
echo "NTFY_TOPIC=pk-test" >"$HOME/.config/passkey-push/env"
check "onboarding: set up, but no phone connected yet" '[[ $(state_of passkey) == todo && $(fix_of passkey | jq -c ".[1:]") == "[\"pair\",\"--menu\"]" ]]'
echo ntfy >"$HOME/.config/passkey-push/connected"
check "onboarding: a phone connected" '[[ $(state_of passkey) == done ]]'
rm -rf "$HOME/.config/passkey-push"
unset OMARCHY_CANVAS_PASSKEY_PUSH
check "onboarding: show_when_empty follows Don't show again" '[[ $("$cli" onboarding --json | jq -r .show_when_empty) == true ]] && "$cli" welcome off && [[ $("$cli" onboarding --json | jq -r .show_when_empty) == false ]] && "$cli" welcome on'
here() { "$cli" onboarding --json | jq -r .tapestry_here; }
check "onboarding: not on a tapestry" '[[ $(HYPR_ACTIVE=$tiled here) == false ]]'
check "onboarding: on a tapestry, windows or not" '[[ $(HYPR_ACTIVE=$busy here) == true && $(HYPR_ACTIVE=$empty here) == true ]]'
printf 'o.workspace_mode({ workspace = "3", mode = "tapestry" })\n' >"$modes/3.lua"
check "onboarding: on a saved tapestry Hyprland still reports as dwindle" '[[ $(HYPR_ACTIVE=$tiled here) == true ]]'
printf 'o.workspace_mode({ workspace = "3", mode = "floating" })\n' >"$modes/3.lua"
check "onboarding: not on a floating workspace Hyprland still reports as tapestry" '[[ $(HYPR_ACTIVE=$busy here) == false ]]'
rm -f "$modes/3.lua"
# The rows for a coding agent started from a tapestry (enabled here): Omarchy's default agent,
# the agent skills' links (in the first row), agent computer use's tools. Dictation has no row.
check "onboarding: no coding agent row, chosen or not: Omarchy asks that" '! has_row agent'
mv "$HOME/.config/omarchy/defaults/agent" "$tmp/agent.kept"
check "  none chosen, still no row" '! has_row agent'
mv "$tmp/agent.kept" "$HOME/.config/omarchy/defaults/agent"
check "onboarding: no dictation row" '! has_row dictation'
rm -rf "$HOME/.claude/skills"
# Up to date apart from the link: the plugin loaded and built for this Hyprland, the copies current.
echo "hyprland-build-aaa" >"$OMARCHY_CANVAS_PLUGIN"
export HYPR_PLUGINS=$loaded_list
check "onboarding: a skill link missing, Refresh runs refresh" '[[ $(state_of tapestry) == todo && $(fix_of tapestry) == "[\"tapestry\",\"refresh\"]" && $(fix_label tapestry) == "Refresh false" ]]'
"$cli" refresh 2>/dev/null
check "onboarding: all of it current, Tapestry is up to date" '[[ $(state_of tapestry) == done ]] && ! has_row skills'
unset HYPR_PLUGINS
: >"$OMARCHY_CANVAS_PLUGIN"
rm -rf "$uv_tools" "$uv_bin" "$HOME/.local/share/deskpilot"
check "onboarding: computer use not ready, Prepare runs refresh in a terminal" \
  '[[ $(HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) state_of computer) == todo && $(fix_of computer | jq -r ".[-1]") == "tapestry refresh" ]]'
check "onboarding: build tools missing, Install names them" \
  '[[ $(OMARCHY_CANVAS_AGENT_NEEDS="uv:uv nonexistent-cc:gcc" fix_of computer | jq -r ".[-1]") == "sudo pacman -S --needed gcc && tapestry refresh" ]]'
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) "$cli" refresh 2>/dev/null
check "onboarding: computer use ready" '[[ $(HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) state_of computer) == done ]]'
check "onboarding: computer use says what it is, done or not" \
  'HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) agent_row computer | jq -e ".subtitle | test(\"hypruse\") and test(\"deskpilot\")" >/dev/null'
hyprland_pc 0.56.2
check "onboarding: Hyprland 0.56, no computer use row" '! has_row computer'
rm -f "$OMARCHY_CANVAS_HYPRLAND_PC"
check "onboarding needs --json" '! "$cli" onboarding >/dev/null 2>&1'

# enable rewrites no plugin file that is already current: the shell reloads every plugin when one
# is written, which would close the welcome window that ran Turn on.
old=946684800
for f in "$welcome_dir/Welcome.qml" "$dock/Dock.qml" "$omnibar/i18n/en.json" "$island/Island.qml" "$glasses_time/GlassesTime.qml"; do touch -d "@$old" "$f"; done
: >"$log"
"$cli" enable --reopen-welcome >/dev/null
check "enable leaves current plugin files alone" \
  '[[ $(stat -c %Y "$welcome_dir/Welcome.qml" "$dock/Dock.qml" "$omnibar/i18n/en.json" "$island/Island.qml" "$glasses_time/GlassesTime.qml" | sort -u) == "$old" ]]'
check "enable --reopen-welcome opens the window again" '[[ $(summons) == 1 ]]'
check "enable rejects other arguments" '! "$cli" enable --bogus >/dev/null 2>&1'

# An upgrade (the post-update hook runs refresh) brings the welcome plugin and Tapestry > Help to
# a user who enabled before they existed, once.
"$cli" enable >/dev/null
rm -rf "$welcome_dir"
grep -vF -e '"tapestry":' -e '"tapestry.help":' "$menu" >"$tmp/m" && cat "$tmp/m" >"$menu"
check "an older enable is set up for the upgrade test" '[[ ! -e $welcome_dir ]] && ! grep -qF "\"tapestry.help\"" "$menu"'
: >"$log"
"$cli" refresh
check "refresh installs the welcome plugin for an enabled user" '[[ -f $welcome_dir/Welcome.qml ]] && grep -qx "omarchy plugin enable tapestry.welcome" "$log"'
check "  asking the shell to rescan before enabling it" \
  '(( $(grep -nx "omarchy-shell -q shell rescanPlugins" "$log" | head -1 | cut -d: -f1) < $(grep -nx "omarchy plugin enable tapestry.welcome" "$log" | head -1 | cut -d: -f1) ))'
check "refresh adds Tapestry > Help" '[[ $(grep -c "\"tapestry.help\":" "$menu") == 1 && $(grep -c "\"tapestry\":" "$menu") == 1 ]]'
cp "$menu" "$tmp/menu-upgraded"
: >"$log"
"$cli" refresh
check "a second refresh changes nothing" 'cmp -s "$menu" "$tmp/menu-upgraded" && ! grep -q "omarchy plugin enable tapestry.welcome" "$log"'
# sleep, logged and instant, for the next checks.
printf '#!/usr/bin/env bash\necho "sleep $*" >>"$CALLS"\n' >"$stubs/sleep"
chmod +x "$stubs/sleep"
# The shell down during the update (it can't enable a plugin): nothing is copied and the menu
# isn't touched, quietly, and the next refresh tries again.
help_rows() { grep -c -e '"tapestry.help":' -e '"tapestry":' "$menu" || true; }
# The Tapestry submenu row stays for the glasses theme rows; only Help waits for the plugin.
rm -rf "$welcome_dir"
grep -vF -e '"tapestry":' -e '"tapestry.help":' "$menu" >"$tmp/m" && cat "$tmp/m" >"$menu"
: >"$log"
SHELL_DOWN=1 "$cli" refresh 2>"$tmp/refresh-err" && refresh_rc=0 || refresh_rc=$?
check "refresh with the shell down copies nothing" '[[ $refresh_rc == 0 && ! -e $welcome_dir ]] && ! grep -q "omarchy plugin enable" "$log"'
check "  says nothing, and adds no Tapestry > Help" '[[ ! -s $tmp/refresh-err && $(help_rows) == 1 ]] && ! grep -qF "\"tapestry.help\":" "$menu"'
# The shell answering but not yet aware of the new folder: enabling is tried again until it is.
: >"$log"
rm -f "$ENABLE_TRIES"
ENABLE_FAILS_FIRST=3 "$cli" refresh 2>"$tmp/refresh-err" && refresh_rc=0 || refresh_rc=$?
check "refresh keeps trying to enable the welcome plugin" \
  '[[ $refresh_rc == 0 && -f $welcome_dir/Welcome.qml && $(grep -c "omarchy plugin enable tapestry.welcome" "$log") == 4 ]] && grep -q "^sleep" "$log"'
check "  then adds Tapestry > Help" '[[ $(help_rows) == 2 && ! -s $tmp/refresh-err ]]'
# A welcome plugin the shell never enabled is taken out again, so the next refresh retries.
rm -rf "$welcome_dir"
grep -vF -e '"tapestry":' -e '"tapestry.help":' "$menu" >"$tmp/m" && cat "$tmp/m" >"$menu"
: >"$log"
OMARCHY_PLUGIN_FAILS=1 "$cli" refresh 2>"$tmp/refresh-err" && refresh_rc=0 || refresh_rc=$?
check "refresh takes out a welcome plugin the shell couldn't enable" '[[ $refresh_rc == 0 && ! -e $welcome_dir ]]'
check "  quietly, after trying a while, and adds no Tapestry > Help" \
  '[[ ! -s $tmp/refresh-err && $(grep -c "omarchy plugin enable tapestry.welcome" "$log") == 10 && $(help_rows) == 1 ]] && ! grep -qF "\"tapestry.help\":" "$menu"'
: >"$log"
"$cli" refresh
check "  and the next refresh installs it" '[[ -f $welcome_dir/Welcome.qml && $(help_rows) == 2 ]] && grep -qx "omarchy plugin enable tapestry.welcome" "$log"'
# New plugin files make the shell reload every plugin, closing the window: the reopen waits for
# that reload first, and only then.
echo stale >"$dock/Dock.qml"
: >"$log"
OMARCHY_CANVAS_WELCOME_SETTLE=0.01 "$cli" enable --reopen-welcome >/dev/null
check "enable --reopen-welcome waits for the reload after copying" \
  '(( $(grep -nx "sleep 0.01" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy-shell shell summon tapestry.welcome" "$log" | head -1 | cut -d: -f1) ))'
: >"$log"
OMARCHY_CANVAS_WELCOME_SETTLE=0.01 "$cli" enable --reopen-welcome >/dev/null
check "  and doesn't wait when nothing was copied" '! grep -qx "sleep 0.01" "$log" && [[ $(summons) == 1 ]]'
rm -f "$stubs/sleep"
rm -rf "$welcome_dir"
: >"$log"
"$cli" bar laptop
check "bar (every screen change) doesn't install it" '[[ ! -e $welcome_dir ]] && ! grep -q "omarchy plugin enable" "$log"'
"$cli" disable >/dev/null
"$cli" refresh
check "refresh installs nothing while tapestry is disabled" '[[ ! -e $welcome_dir ]] && ! grep -qF "\"tapestry.help\"" "$menu"'
"$cli" enable >/dev/null

# The Tapestry menu rows are found by their own ids: a user's row that mentions tapestry stays.
"$cli" disable >/dev/null
check "disable removes the welcome plugin" '[[ ! -e $welcome_dir ]] && grep -qx "omarchy plugin disable tapestry.welcome" "$log"'
check "disable removes the Tapestry menu rows" '[[ -f $menu ]] && ! grep -qF "\"tapestry.help\"" "$menu" && ! grep -qF "\"tapestry\":" "$menu"'
cp "$menu" "$tmp/menu.before-mine"
sed -i '0,/{/s//{\n  "mine": {"icon":"z","label":"tapestry","action":"tapestry welcome"},/' "$menu"
cp "$menu" "$tmp/menu.mine"
"$cli" enable >/dev/null
check "enable adds Tapestry > Help" '[[ $(grep -c "\"tapestry.help\":" "$menu") == 1 && $(grep -c "\"tapestry\":" "$menu") == 1 ]]'
"$cli" disable >/dev/null
check "disable keeps a user's row that mentions tapestry" 'cmp -s "$menu" "$tmp/menu.mine"'
cp "$tmp/menu.before-mine" "$menu"
"$cli" enable >/dev/null

# --- tapestry agent -----------------------------------------------------------------------------
# A fake /proc (OMARCHY_CANVAS_PROC), fake hyprctl, ss and uv, and deskpilot as uv "installs" it.
# Process tree, by pid:
#   1 systemd, 50 systemd --user, 40 Hyprland (detached, under uwsm: parent 50)
#   100 ghostty: three windows (focus 2 on 3, 1 on 5, never on 7) <- 101 zsh <- 102 claude <- 103
#   600 kitty: window 0xe1 on 3 <- 601 zsh <- 602 tmux client, and <- 603
#   700 tmux server (detached: parent 50) <- 701 zsh <- 702 codex <- 703
#   800 T3 launcher and 801 T3 server, connected both ways; 801 <- 802 codex app-server (over
#     stdio: no socket clients) <- 803; 801 <- 805
#   900 a detached nothing <- 901; 350 an app on the scratchpad (special, -98) <- 351
#   450 quickshell (detached, connected to Hyprland) <- 451 <- 452; 40 Hyprland <- 461
unset T3CODE_HOME TAPESTRY_AGENT_WORKSPACE MY_AGENT_HOST
fix="$tmp/agent"
proc="$fix/proc"
abin="$fix/bin"
mkdir -p "$proc" "$abin" "$fix/uv-tools" "$fix/run/hypr/test"
echo 40 >"$fix/run/hypr/test/hyprland.lock"
mkproc() { # mkproc PID PPID COMM [START]: /proc/PID/stat with its start time (field 22)
  mkdir -p "$proc/$1"
  printf '%s (%s) S %s %s %s 0 -1 4194560 0 0 0 0 0 0 0 0 20 0 1 0 %s 0 0\n' "$1" "$3" "$2" "$2" "$2" "${4:-$((1000 + $1))}" >"$proc/$1/stat"
  printf '%s\n' "$3" >"$proc/$1/comm"
}
mkargs() { # mkargs PID ARG...: /proc/PID/cmdline
  local pid=$1
  shift
  printf '%s\0' "$@" >"$proc/$pid/cmdline"
}
mkproc 1 0 systemd
mkproc 50 1 systemd
mkproc 40 50 Hyprland
mkproc 100 50 ghostty
mkproc 101 100 zsh
mkproc 102 101 claude
mkproc 103 102 bash
mkproc 300 50 t3code
mkproc 350 50 scratch
mkproc 351 350 bash
mkproc 400 50 host
mkproc 500 50 steam
mkproc 600 50 kitty
mkproc 601 600 zsh
mkproc 602 601 'tmux: client'
mkproc 603 601 bash
mkproc 700 50 'tmux: server (1)'
mkproc 701 700 zsh
mkproc 702 701 codex
mkproc 703 702 bash
mkproc 800 50 t3code-launcher
mkproc 801 50 t3code-server
mkproc 802 801 codex
mkargs 802 codex app-server
mkproc 803 802 bash
mkproc 805 801 bash
mkproc 900 50 lonely
mkproc 901 900 bash
mkproc 450 50 quickshell
mkproc 451 450 codex
mkproc 452 451 bash
mkproc 461 40 bash
client() { # client ADDRESS PID WORKSPACE FOCUS CLASS [XWAYLAND]
  printf '{"address":"%s","mapped":true,"hidden":false,"at":[100,50],"size":[800,600],"workspace":{"id":%s,"name":"%s"},"class":"%s","pid":%s,"xwayland":%s,"focusHistoryID":%s}' \
    "$1" "$3" "$3" "$5" "$2" "${6:-false}" "$4"
}
clients() { # clients [GHOSTTY_ON_3_FOCUS]
  echo '['
  client 0xa1 100 3 "${1:-2}" com.mitchellh.ghostty; echo ,
  client 0xa2 100 5 1 com.mitchellh.ghostty; echo ,
  client 0xa3 100 7 -1 com.mitchellh.ghostty; echo ,
  client 0xb1 300 5 6 com.t3tools.T3Code; echo ,
  client 0xb2 300 3 -1 com.t3tools.T3Code; echo ,
  client 0xc1 400 3 7 org.example.Host; echo ,
  client 0xd1 500 3 8 steam true; echo ,
  client 0xe1 600 3 3 kitty; echo ,
  client 0x51 350 -98 9 scratch; echo ,
  echo '{"address":"0xf1","mapped":false,"hidden":false,"at":[0,0],"size":[1,1],"workspace":{"id":3,"name":"3"},"class":"kitty","pid":603,"xwayland":false,"focusHistoryID":0}'
  echo ']'
}
clients >"$fix/clients.json"
tapestries='[{"id":3,"tiledLayout":"tapestry"},{"id":5,"tiledLayout":"tapestry"},{"id":7,"tiledLayout":"dwindle"},{"id":-98,"name":"special:scratchpad","tiledLayout":"tapestry"}]'
echo "$tapestries" >"$fix/workspaces.json"
echo '[{"id":0,"activeWorkspace":{"id":3},"specialWorkspace":{"id":0}}]' >"$fix/monitors.json"
cat >"$fix/ss.txt" <<'SS'
u_str ESTAB 0      0      /run/user/1000/tmux-1000/default 9001            * 9002  users:(("tmux: server",pid=700,fd=6))
u_str ESTAB 0      0      * 9002            * 9001  users:(("tmux: client",pid=602,fd=3))
u_str ESTAB 0      0      /run/user/1000/t3/server.sock 9101            * 9102  users:(("t3code-server",pid=801,fd=9))
u_str ESTAB 0      0      * 9102            * 9101  users:(("t3code-launcher",pid=800,fd=4))
u_str ESTAB 0      0      * 9201            * 9202  users:(("ghostty",pid=100,fd=12))
u_str ESTAB 0      0      * 9301            * 9302  users:(("quickshell",pid=450,fd=20))
u_str ESTAB 0      0      /run/user/1000/hypr/test/.socket2.sock 9302            * 9301  users:(("Hyprland",pid=40,fd=31))
u_str ESTAB 0      0      /run/user/1000/hypr/test/.socket2.sock 9401            * 9402  users:(("Hyprland",pid=40,fd=32))
u_str ESTAB 0      0      * 9402            * 9401  users:(("kitty",pid=600,fd=7))
SS

# hypruse: logs its arguments, each in brackets; prints a line and exits $HYPRUSE_RC (0).
cat >"$abin/hypruse" <<'EOF2'
#!/usr/bin/env bash
echo "hypruse$(printf ' [%s]' "$@")" >>"$CALLS"
echo "hypruse ran"
exit "${HYPRUSE_RC:-0}"
EOF2

# hyprctl: the fixtures above; HYPR_DOWN: can't connect. Logged as called, `--` included.
# version -j prints $HYPR_VERSION_JSON (nothing when unset: a version that can't be read).
# tapestry-agent answers $AGENT_REPLY (ok); its cards $CARDS_REPLY ([]), its place $PLACE_REPLY (the
# point asked for, as JSON; for a group, {"id","x","y"}); present and stow $PRESENT_REPLY ({});
# group-close $CLOSE_REPLY ({"closing":[]}); group-create adds a group to $AGENT_FIX/groups.json
# after GROUP_CREATE_DELAY seconds and answers it (GROUP_CREATE_REPLY: that instead).
# tapestry-status lists $AGENT_CLAIMS ([]) as agent_claims, and workspace 3 with groups.json's
# groups ([] without one). deskpilot is loaded once dp-loaded exists (DP_STATUS:
# its status answer); a path first answers with ticket 7 (DP_TWO_TICKETS: wait 7 answers ticket 8;
# DP_PENDING_FOREVER: every wait answers ticket 7 again). GONE_AFTER_ACTION: the window closes on
# the path (a click on Cancel), so tapestry-agent answers "no such window" from then on.
# activewindow -j prints $AGENT_FIX/active.json ({} without one); a dispatched hl.dsp.focus of an
# address writes that window there, as the focused one.
cat >"$abin/hyprctl" <<'EOF2'
#!/usr/bin/env bash
echo "hyprctl $*" >>"$CALLS"
printf '%s\n' "${HYPRLAND_INSTANCE_SIGNATURE-}" >"$AGENT_FIX/signature"
if [[ -n ${HYPR_DOWN:-} ]]; then echo "Couldn't connect to the Hyprland socket"; exit 1; fi
[[ ${1:-} != -- ]] || shift
[[ ${1:-} != -j ]] || shift
case "$1 ${2:-}" in
  "version -j") [[ -z ${HYPR_VERSION_JSON:-} ]] || echo "$HYPR_VERSION_JSON" ;;
  "clients -j") cat "$AGENT_FIX/clients.json" ;;
  "workspaces -j") cat "$AGENT_FIX/workspaces.json" ;;
  "monitors -j") cat "$AGENT_FIX/monitors.json" ;;
  tapestry-status*)
    groups=$(cat "$AGENT_FIX/groups.json" 2>/dev/null || echo '[]')
    printf '{"any_map_open":%s,"workspaces":[{"id":3,"groups":%s}],"agent_claims":%s}\n' "${MAP_OPEN:-false}" "$groups" "${AGENT_CLAIMS:-[]}" ;;
  "tapestry-agent cards") echo "${CARDS_REPLY:-[]}" ;;
  "tapestry-agent group-create")
    if [[ -n ${GROUP_CREATE_REPLY:-} ]]; then echo "$GROUP_CREATE_REPLY"; exit 0; fi
    sleep "${GROUP_CREATE_DELAY:-0}"
    groups=$(cat "$AGENT_FIX/groups.json" 2>/dev/null || echo '[]')
    id=g$(($(jq length <<<"$groups") + 1))
    jq -c --arg id "$id" --arg items "$4" --arg t "${*:5}" '. + [{id: $id, title: $t, parent: "top", members: ($items | split(",")), x: 100, y: 200, w: 1180, h: 740}]' \
      <<<"$groups" >"$AGENT_FIX/groups.json"
    jq -c --arg id "$id" 'first(.[] | select(.id == $id) | {id, title, parent, x, y, w, h})' "$AGENT_FIX/groups.json" ;;
  "tapestry-agent group-close") if [[ -n ${CLOSE_REPLY:-} ]]; then echo "$CLOSE_REPLY"; else echo '{"closing":[]}'; fi ;;
  "tapestry-agent present" | "tapestry-agent stow") if [[ -n ${PRESENT_REPLY:-} ]]; then echo "$PRESENT_REPLY"; else echo '{}'; fi ;;
  "tapestry-agent place")
    if [[ -n ${PLACE_REPLY:-} ]]; then echo "$PLACE_REPLY"
    elif [[ $4 == g* ]]; then printf '{"id":"%s","x":%s,"y":%s}\n' "$4" "$5" "$6"
    else printf '{"x":%s,"y":%s}\n' "$4" "$5"; fi ;;
  "activewindow -j") cat "$AGENT_FIX/active.json" 2>/dev/null || echo '{}' ;;
  tapestry-agent*)
    if [[ -f $AGENT_FIX/dp-acted ]]; then echo "no such window"; else echo "${AGENT_REPLY:-ok}"; fi ;;
  dispatch*)
    if [[ $* =~ hl\.dsp\.focus\(.*address:(0x[0-9a-fA-F]+) ]]; then printf '{"address":"%s"}\n' "${BASH_REMATCH[1]}" >"$AGENT_FIX/active.json"; fi
    echo "${DISPATCH_REPLY:-ok}" ;;
  "deskpilot status")
    if [[ -n ${DP_STATUS:-} ]]; then echo "$DP_STATUS"
    elif [[ -f $AGENT_FIX/dp-loaded ]]; then echo '{"ok":true,"version":"x","path":"/x.so","busy":false,"queued":0}'
    else echo "unknown request"; fi ;;
  "deskpilot path")
    [[ -z ${GONE_AFTER_ACTION:-} ]] || : >"$AGENT_FIX/dp-acted"
    if [[ -n ${DP_PATH_REPLY:-} ]]; then echo "$DP_PATH_REPLY"; else echo '{"ok":true,"pending":7}'; fi ;;
  "deskpilot wait")
    if [[ -n ${DP_PENDING_FOREVER:-} ]]; then echo '{"ok":true,"pending":7}'
    elif [[ -n ${DP_TWO_TICKETS:-} && $3 == 7 ]]; then echo '{"ok":true,"pending":8}'
    else echo '{"ok":true}'; fi ;;
  "deskpilot paste") if [[ -n ${DP_PASTE_REPLY:-} ]]; then echo "$DP_PASTE_REPLY"; else echo '{"ok":true}'; fi ;;
  deskpilot*) echo '{"ok":true}' ;;
  "tapestry-focus-borrow check") [[ -z ${FB_VERDICT:-} ]] || printf '{"verdict":"%s"}\n' "$FB_VERDICT" ;;
  "tapestry-focus-borrow method") [[ -z ${FB_METHOD:-} ]] || printf '{"method":"%s","chord":"%s"}\n' "$FB_METHOD" "${FB_CHORD:-ctrl+v}" ;;
esac
EOF2
# ss: the fixture; SS_FAILS: fails, as a sandbox that blocks its netlink socket makes it.
cat >"$abin/ss" <<'EOF2'
#!/usr/bin/env bash
echo "ss $*" >>"$CALLS"
if [[ -n ${SS_FAILS:-} ]]; then echo "Cannot open netlink socket: Operation not permitted" >&2; exit 1; fi
cat "$AGENT_FIX/ss.txt"
EOF2
# uv: warns on stderr whatever it does, as an old cache makes it; UV_DIR_FAILS: `tool dir` fails.
# Installs a deskpilot whose receipt names the requested commit; UV_FAILS: the install fails.
cat >"$abin/uv" <<'EOF2'
#!/usr/bin/env bash
echo "uv $*" >>"$CALLS"
echo "warning: the uv cache was written by a newer uv" >&2
case "$*" in
  "tool dir" | "tool dir --bin")
    if [[ -n ${UV_DIR_FAILS:-} ]]; then echo "error: no tool directory: permission denied" >&2; exit 2; fi
    if [[ $* == "tool dir" ]]; then echo "$AGENT_FIX/uv-tools"; else echo "$AGENT_FIX/uv-bin"; fi ;;
  "tool install --force "*)
    if [[ -n ${UV_FAILS:-} ]]; then echo "error: Failed to clone the repository" >&2; exit 2; fi
    mkdir -p "$AGENT_FIX/uv-tools/deskpilot" "$AGENT_FIX/uv-bin"
    printf '[tool]\nrequirements = [{ name = "deskpilot", git = "%s" }]\n' "${4#deskpilot @ }" >"$AGENT_FIX/uv-tools/deskpilot/uv-receipt.toml"
    cat >"$AGENT_FIX/uv-bin/deskpilot" <<'DP'
#!/usr/bin/env bash
echo "deskpilot $*" >>"$CALLS"
if [[ $* == "plugin load" ]]; then touch "$AGENT_FIX/dp-loaded"; fi
DP
    chmod +x "$AGENT_FIX/uv-bin/deskpilot" ;;
  *) exit 1 ;;
esac
EOF2
# tapestry-a11y-text: logs its request; answers A11Y_REPLY (skip by default: not a GTK or Qt window).
cat >"$abin/a11y-text" <<'EOF2'
#!/usr/bin/env bash
echo "a11y-text $(jq -c '{address, text, clients: (.clients | length)}')" >>"$CALLS"
if [[ -n ${A11Y_REPLY:-} ]]; then echo "$A11Y_REPLY"; else echo '{"result":"skip","why":"a kitty app, not GTK or Qt"}'; fi
EOF2
chmod +x "$abin"/*
agent() {
  PATH="$abin:$PATH" AGENT_FIX="$fix" OMARCHY_CANVAS_PROC="${PROC_ROOT:-$proc}" XDG_RUNTIME_DIR="${RUN:-$fix/run}" \
    OMARCHY_CANVAS_A11Y_TEXT="${A11Y_HELPER-$abin/a11y-text}" \
    HYPRLAND_INSTANCE_SIGNATURE="${SIG-test}" "$cli" agent "$@"
}
# agent_rc ARGS...: runs it with its output in $out, its errors in $err, its exit code in $rc.
agent_rc() { out=$(agent "$@" 2>"$tmp/agent-err") && rc=0 || rc=$?; err=$(<"$tmp/agent-err"); }
pin=625cde82896bdcb636742826a874614c94167a59
before() { (($(grep -nF -- "$1" "$log" | head -1 | cut -d: -f1) < $(grep -nF -- "$2" "$log" | tail -1 | cut -d: -f1))); }
home_cache="$fix/run/tapestry/agent-home"

TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "agent home: TAPESTRY_AGENT_WORKSPACE wins" '[[ $rc == 0 && $out == 5 ]]'
TAPESTRY_AGENT_WORKSPACE=7 agent_rc home
check "agent home: a workspace that isn't a tapestry exits 4" '[[ $rc == 4 && $err == *"not started from a tapestry"* && -z $out ]]'
TAPESTRY_AGENT_WORKSPACE=03 agent_rc home
check "  a leading zero isn't a workspace id" '[[ $rc == 1 && $err == *"isn'"'"'t a workspace id"* ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc home
check "agent home: the nearest ancestor with a window" '[[ $rc == 0 && $out == 3 ]]'
OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
check "agent home: of its windows, the most recently focused; never focused (-1) ranks last" '[[ $rc == 0 && $out == 5 ]]'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=703 agent_rc home
check "agent home: through a detached tmux server to its client's terminal" '[[ $rc == 0 && $out == 3 ]]'
check "  ss read once" '[[ $(grep -c "^ss " "$log") == 1 ]]'
cp "$fix/ss.txt" "$tmp/ss.saved"
: >"$fix/ss.txt"
rm -rf "$home_cache"
OMARCHY_CANVAS_AGENT_PID=703 agent_rc home
check "  no socket peers: not found (exit 4)" '[[ $rc == 4 && $err == *"not started from a tapestry"* ]]'
cp "$tmp/ss.saved" "$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=452 agent_rc home
check "agent home: a detached process connected to Hyprland doesn't reach Hyprland's clients" '[[ $rc == 4 && -z $out ]]'
OMARCHY_CANVAS_AGENT_PID=461 agent_rc home
check "  nor does one Hyprland started" '[[ $rc == 4 && -z $out ]]'
T3CODE_HOME=$tmp/t3 OMARCHY_CANVAS_AGENT_PID=805 agent_rc home
check "agent home: T3's server and launcher (a cycle) have no window; the built-in T3 row finds its most recent" '[[ $rc == 0 && $out == 5 ]]'
T3CODE_HOME=$tmp/t3 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "  T3's Codex app server, with no socket clients: the same" '[[ $rc == 0 && $out == 5 ]]'
SS_FAILS=1 T3CODE_HOME=$tmp/t3 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "  past its Codex app server, even when ss can't see that server's sockets" '[[ $rc == 0 && $out == 5 ]]'
mkdir -p "$HOME/.config/tapestry"
printf '# my hosts\nMY_AGENT_HOST org.example.Host  # the host app\n' >"$HOME/.config/tapestry/agent-hosts"
MY_AGENT_HOST=1 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "agent home: a row of ~/.config/tapestry/agent-hosts" '[[ $rc == 0 && $out == 3 ]]'
MY_AGENT_HOST='' T3CODE_HOME=$tmp/t3 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "  set, even empty, it comes before the built-in rows" '[[ $rc == 0 && $out == 3 ]]'
OMARCHY_CANVAS_AGENT_PID=351 agent_rc home
check "agent home: a special workspace with the tapestry layout (the scratchpad) isn't a tapestry: exit 4" '[[ $rc == 4 && $err == *"workspace -98"* && -z $out ]]'
OMARCHY_CANVAS_AGENT_PID=901 agent_rc home
check "agent home: no window and no host: exit 4" '[[ $rc == 4 && $err == *"not started from a tapestry"* ]]'
HYPR_DOWN=1 OMARCHY_CANVAS_AGENT_PID=603 agent_rc home
check "agent home: Hyprland unreachable is a sandbox: exit 5" '[[ $rc == 5 && $err == *"run tapestry agent outside your sandbox"* ]]'
mkdir -p "$tmp/private-proc/1"
PROC_ROOT=$tmp/private-proc TAPESTRY_AGENT_WORKSPACE=3 agent_rc home
check "agent home: no window's process in /proc (a private pid namespace) is a sandbox: exit 5" '[[ $rc == 5 && $err == *"outside your sandbox"* ]]'
for verb in "home extra" "window" "open" "cards" "place" "present" "stow" "claim" "release" "click" "type 0xe1" "click 0xe1 x y" "hypruse" "hypruse pointer click"; do
  # shellcheck disable=SC2086
  HYPR_DOWN=1 agent_rc $verb
  check "  sandboxed, 'agent $verb' exits 5 before reading its arguments" '[[ $rc == 5 ]]'
done

# Ghostty runs every window from one process: the home stays the one first found for that tab's
# shell, whichever window the user focuses later.
rm -rf "$home_cache"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
check "agent home is kept per terminal session (pid and start time of the tab's shell)" '[[ $out == 5 && $(<"$home_cache/101-1101") == 5 ]]'
clients 0 >"$fix/clients.json"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
check "  another of the terminal's windows focused since: the same home" '[[ $rc == 0 && $out == 5 ]]'
mkproc 101 100 zsh 5555
OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
check "  a new shell with that pid: found again" '[[ $rc == 0 && $out == 3 && -f $home_cache/101-5555 && ! -e $home_cache/101-1101 ]]'
mkproc 101 100 zsh
echo 5 >"$home_cache/101-1101"
echo '[{"id":3,"tiledLayout":"tapestry"},{"id":5,"tiledLayout":"dwindle"}]' >"$fix/workspaces.json"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
check "  its workspace no longer a tapestry: found again" '[[ $rc == 0 && $out == 3 && $(<"$home_cache/101-1101") == 3 ]]'
echo "$tapestries" >"$fix/workspaces.json"
clients >"$fix/clients.json"
rm -rf "$home_cache"

# Codex's shared app server runs every session's commands, detached from all of them (under its
# daemon, under systemd --user); its clients, each session's terminal UI, are connected to it.
#   2000 codex app-server daemon <- 2001 codex app-server <- 2002 codex-code-mode-host, and
#     <- 2003 bash <- 2004 (the command a session ran)
#   2100 foot: window on 3 <- 2101 zsh <- 2102 codex (a session in /work/a)
#   2200 tmux server (detached) <- 2201 zsh <- 2202 codex (in /work/b), and <- 2203 zsh <- 2204
#     codex (in /work/a); 2210 foot: window on 5 <- 2211 zsh <- 2212 tmux client
#   2300 foot: window on 3 <- 2301 zsh <- 2302 codex (in /work/c)
#   2400 foot: window on 5 <- 2401 zsh <- 2402 codex-code-mode-host and 2403 codex app-server:
#     not clients, though they would reach a window
#   2500 a detached server (not Codex's) <- 2501, connected to 2202
#   2600 foot: window on 5 <- 2601 zsh <- 2602 codex app-server <- 2603 (a command)
#   2700 tmux server (detached, no client attached) <- 2701 zsh <- 2702 codex (in /work/e)
#   100 ghostty <- 2801 zsh <- 2802 codex (in /work/g1), and <- 2803 zsh <- 2804 codex (in /work/g2)
#   2900 foot: window on 5 <- 2901 zsh <- 2902 codex --cd b (in /work)
#   2700 <- 2703 zsh <- 2704 codex (in /work/a, without a window)
#   2220 foot: window on 3 <- 2221 zsh <- 2222 tmux client, and 2230 foot: window on 3, the most
#     recently focused <- 2231 zsh <- 2232 tmux client, attached to 2200 when in $TMUX_CLIENTS;
#     2201 <- 2205 (an agent other than Codex, in pane %1)
#   3200 code: window on 5 <- 3201 code (its extension host) <- 3202 codex app-server (over stdio)
#     <- 3203 bash <- 3204 (a command)
#   3310 foot: window on 3 <- 3311 zsh <- 3300 codex (a launcher, in /home/u/c) <- 3302 codex
#     (its session's terminal UI), and <- 3303 codex app-server <- 3304 bash <- 3305 (a command)
#   As Codex runs it while the session that started the app server lives: 3000 foot: window on 1
#     <- 3001 zsh <- 3002 codex (session A, in /home/u/a) <- 3003 codex app-server <- 3004
#     codex-code-mode-host, and <- 3005 bash <- 3006 (a command); 3002 <- 3007 its daemon. 3100
#     foot: window on 2 <- 3101 zsh <- 3102 codex (session B, in /home/u/b)
mkproc 2000 50 codex
mkargs 2000 /home/u/.local/bin/codex app-server daemon pid-update-loop
mkproc 2001 2000 codex
mkargs 2001 /home/u/.local/bin/codex app-server --listen unix:// --analytics-default-enabled
mkproc 2002 2001 codex-code-mode
mkargs 2002 /home/u/.local/bin/codex-code-mode-host --listen grpc+stdio://
mkproc 2003 2001 bash
mkproc 2004 2003 tapestry
session() { # session PID PPID CWD [ARG...]: a Codex terminal UI
  local pid=$1 ppid=$2 cwd=$3
  shift 3
  mkproc "$pid" "$ppid" codex
  mkargs "$pid" /home/u/.local/bin/codex "$@"
  ln -sfn "$cwd" "$proc/$pid/cwd"
}
mkproc 2100 50 foot
mkproc 2101 2100 zsh
session 2102 2101 /work/a
mkproc 2200 50 'tmux: server'
mkproc 2201 2200 zsh
session 2202 2201 /work/b --yolo
mkproc 2203 2200 zsh
session 2204 2203 /work/a
mkproc 2210 50 foot
mkproc 2211 2210 zsh
mkproc 2212 2211 'tmux: client'
mkproc 2300 50 foot
mkproc 2301 2300 zsh
session 2302 2301 /work/c
mkproc 2400 50 foot
mkproc 2401 2400 zsh
mkproc 2402 2401 codex-code-mode
mkargs 2402 codex-code-mode-host --listen grpc+stdio://
mkproc 2403 2401 codex
mkargs 2403 codex app-server --listen unix://
mkproc 2500 50 lonely
mkproc 2501 2500 bash
mkproc 2600 50 foot
mkproc 2601 2600 zsh
mkproc 2602 2601 codex
mkargs 2602 codex app-server --listen unix://
mkproc 2603 2602 bash
mkproc 2700 50 'tmux: server'
mkproc 2701 2700 zsh
session 2702 2701 /work/e
mkproc 2801 100 zsh
session 2802 2801 /work/g1
mkproc 2803 100 zsh
session 2804 2803 /work/g2
mkproc 2900 50 foot
mkproc 2901 2900 zsh
session 2902 2901 /work --cd b
mkproc 2703 2700 zsh
session 2704 2703 /work/a
mkproc 2220 50 foot
mkproc 2221 2220 zsh
mkproc 2222 2221 'tmux: client'
mkproc 2230 50 foot
mkproc 2231 2230 zsh
mkproc 2232 2231 'tmux: client'
mkproc 2205 2201 bash
mkproc 3200 50 code
mkproc 3201 3200 code
mkproc 3202 3201 codex
mkargs 3202 /home/u/.vscode/extensions/openai.chatgpt/bin/codex app-server --analytics-default-enabled
mkproc 3203 3202 bash
mkproc 3204 3203 tapestry
mkproc 3310 50 foot
mkproc 3311 3310 zsh
session 3300 3311 /home/u/c -a on-request
session 3302 3300 /home/u/c -a on-request
mkproc 3303 3300 codex
mkargs 3303 /home/u/.local/bin/codex app-server --listen unix://
mkproc 3304 3303 bash
mkproc 3305 3304 tapestry
mkproc 3000 50 foot
mkproc 3001 3000 zsh
session 3002 3001 /home/u/a -a on-request
mkproc 3003 3002 codex
mkargs 3003 /home/u/.local/bin/codex app-server --listen unix://
mkproc 3004 3003 codex-code-mode
mkargs 3004 /home/u/.local/bin/codex-code-mode-host --listen grpc+stdio://
mkproc 3005 3003 bash
mkproc 3006 3005 tapestry
mkproc 3007 3002 codex
mkargs 3007 /home/u/.local/bin/codex app-server daemon pid-update-loop
mkproc 3100 50 foot
mkproc 3101 3100 zsh
session 3102 3101 /home/u/b
codex_clients() {
  echo '['
  client 0xa1 100 3 2 com.mitchellh.ghostty; echo ,
  client 0xa2 100 5 1 com.mitchellh.ghostty; echo ,
  client 0xa3 100 7 -1 com.mitchellh.ghostty; echo ,
  client 0x2a 2100 3 4 foot; echo ,
  client 0x2b 2210 5 5 foot; echo ,
  client 0x2c 2300 3 6 foot; echo ,
  client 0x2d 2400 5 7 foot; echo ,
  client 0x2e 2900 5 8 foot; echo ,
  client 0x2f 2600 5 9 foot; echo ,
  client 0x32 2220 3 10 foot; echo ,
  client 0x30 3000 1 11 foot; echo ,
  client 0x31 3100 2 12 foot; echo ,
  client 0x35 2230 3 0 foot; echo ,
  client 0x33 3200 5 13 code; echo ,
  client 0x34 3310 3 14 foot
  echo ']'
}
# codex_ss PID...: the app server ($SERVER, 2001) connected to each of PID; the tmux server 2200
# to its clients ($TMUX_CLIENTS, 2212).
codex_ss() {
  local pid n=0
  for pid in ${TMUX_CLIENTS:-2212}; do
    n=$((n + 1))
    echo "u_str ESTAB 0 0 /run/user/1000/tmux-1000/default 96${n}1 * 96${n}2 users:((\"tmux: server\",pid=2200,fd=6$n))"
    echo "u_str ESTAB 0 0 * 96${n}2 * 96${n}1 users:((\"tmux: client\",pid=$pid,fd=3))"
  done
  n=0
  for pid; do
    n=$((n + 1))
    echo "u_str ESTAB 0 0 /tmp/codex-daemon-1000/abc 97${n}1 * 97${n}2 users:((\"codex\",pid=${SERVER:-2001},fd=1$n))"
    echo "u_str ESTAB 0 0 * 97${n}2 * 97${n}1 users:((\"codex\",pid=$pid,fd=38))"
  done
}
# tmux: logs its arguments and the name it was called by (exe: the server's own binary); answers
# from $AGENT_FIX/tmux-panes ("PANE SERVER_PID SESSION GROUP") and tmux-clients ("PID SESSION
# GROUP"), the group ("-": none) where the format asks for it. TMUX_FAILS: fails; TMUX_HANGS: hangs;
# TMUX_OTHER: another server answers.
cat >"$abin/tmux" <<'EOF2'
#!/usr/bin/env bash
echo "tmux[${0##*/}] $*" >>"$CALLS"
if [[ -n ${TMUX_FAILS:-} ]]; then echo "protocol version mismatch" >&2; exit 1; fi
if [[ -n ${TMUX_HANGS:-} ]]; then exec sleep 10; fi
fmt=${!#}
name() { if [[ $fmt == *session_grouped* && ${2:--} != - ]]; then echo "$2"; else echo "$1"; fi; }
case $3 in
  display-message)
    while read -r pane pid session group; do
      [[ $pane == "$6" ]] || continue
      if [[ -n ${TMUX_OTHER:-} ]]; then pid=9999; fi
      echo "$pid $(name "$session" "$group")"
    done <"$AGENT_FIX/tmux-panes" ;;
  list-clients) while read -r pid session group; do echo "$pid $(name "$session" "$group")"; done <"$AGENT_FIX/tmux-clients" ;;
  *) exit 1 ;;
esac
EOF2
chmod +x "$abin/tmux"
printf '%%1 2200 $1 -\n%%2 2200 $2 -\n' >"$fix/tmux-panes"
mkenv() { # mkenv PID VAR=VALUE...: /proc/PID/environ
  local pid=$1
  shift
  printf '%s\0' "$@" >"$proc/$pid/environ"
}
# sqlite3: logs its arguments; from state_5.sqlite, a thread's cwd ($AGENT_FIX/threads/ID).
cat >"$abin/sqlite3" <<'EOF2'
#!/usr/bin/env bash
echo "sqlite3 $*" >>"$CALLS"
[[ $1 == -readonly && $2 == */state_5.sqlite && $3 =~ id\ =\ \'([^\']*)\' ]] || exit 0
cat "$AGENT_FIX/threads/${BASH_REMATCH[1]}" 2>/dev/null || true
EOF2
chmod +x "$abin/sqlite3"
# A PATH with every command but sqlite3.
nosql="$fix/nosql"
mkdir -p "$nosql"
for f in /usr/bin/* /bin/* "$abin"/*; do
  if [[ ${f##*/} != sqlite3 ]]; then ln -sfn "$f" "$nosql/${f##*/}"; fi
done
mkdir -p "$fix/codex-home" "$fix/threads"
: >"$fix/codex-home/state_4.sqlite"
: >"$fix/codex-home/state_5.sqlite"
thread=0199a7c2-5e1b-7d40-9c1a-3f2e8d6b4a10
in_thread() { echo "$1" >"$fix/threads/$thread"; } # in_thread DIR: the thread's cwd
# codex_rc ARGS...: agent_rc as a command of the thread
codex_rc() { CODEX_HOME=$fix/codex-home CODEX_THREAD_ID=$thread agent_rc "$@"; }
unset CODEX_THREAD_ID CODEX_SESSION_ID CODEX_HOME
cp "$fix/ss.txt" "$tmp/ss.saved"
mkdir -p "$home_cache"
echo 5 >"$home_cache/601-1601"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc home
check "agent home: a kept home where the window's owner has no window any more is found afresh" '[[ $rc == 0 && $out == 3 && $(<"$home_cache/601-1601") == 3 ]]'
rm -rf "$home_cache"
codex_clients >"$fix/clients.json"
echo '[{"id":1,"tiledLayout":"tapestry"},{"id":2,"tiledLayout":"tapestry"},{"id":3,"tiledLayout":"tapestry"},{"id":5,"tiledLayout":"tapestry"},{"id":7,"tiledLayout":"dwindle"}]' >"$fix/workspaces.json"
export OMARCHY_CANVAS_AGENT_PID=2004
rm -rf "$home_cache"

codex_ss 2102 >"$fix/ss.txt"
: >"$log"
agent_rc home
check "agent home: a command Codex's app server ran, through its one session's terminal UI" '[[ $rc == 0 && $out == 3 ]]'
check "  ss read once" '[[ $(grep -c "^ss " "$log") == 1 ]]'
check "  kept for the session's terminal, not for the app server or its daemon" '[[ $(ls "$home_cache") == 2101-3101 ]]'
rm -rf "$home_cache"
codex_ss 2202 >"$fix/ss.txt"
agent_rc home
check "agent home: Codex's terminal UI in tmux: on through the tmux server to its client's terminal" '[[ $rc == 0 && $out == 5 ]]'
SERVER=2602 codex_ss 2102 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=2603 agent_rc home
check "agent home: nothing above Codex's app server is walked: its sessions are" '[[ $rc == 0 && $out == 3 ]]'
mkargs 2602 codex app-server --listen=unix:///run/user/1000/codex.sock
OMARCHY_CANVAS_AGENT_PID=2603 agent_rc home
check "  started with --listen=unix://" '[[ $rc == 0 && $out == 3 ]]'
mkargs 2602 codex app-server daemon pid-update-loop
OMARCHY_CANVAS_AGENT_PID=2603 agent_rc home
check "  its daemon" '[[ $rc == 0 && $out == 3 ]]'
mkargs 2602 codex app-server
OMARCHY_CANVAS_AGENT_PID=2603 agent_rc home
check "  one started otherwise, with a Codex session connected to it" '[[ $rc == 0 && $out == 3 ]]'
codex_ss 2102 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=2603 agent_rc home
check "  without one, it is private: walked past to the window above it" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2602 codex app-server --listen unix://
codex_ss 2102 >"$fix/ss.txt"
mkdir -p "$home_cache"
echo 5 >"$home_cache/2101-3101"
agent_rc home
check "  a kept home where the session's window isn't any more is found afresh" '[[ $rc == 0 && $out == 3 && $(<"$home_cache/2101-3101") == 3 ]]'
rm -rf "$home_cache"

# The app server a child of session A's terminal UI (A on 1 in /home/u/a, B on 2 in /home/u/b),
# both connected to it.
SERVER=3003 codex_ss 3002 3102 3004 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=3006 agent_rc home
check "agent home: the app server under session A's terminal UI, no thread: exit 1, not A's window" \
  '[[ $rc == 1 && $err == *"(on workspaces 1 and 2)"* ]]'
in_thread /home/u/b
OMARCHY_CANVAS_AGENT_PID=3006 codex_rc home
check "  session B's thread: B's workspace" '[[ $rc == 0 && $out == 2 ]]'
check "  kept for B's terminal only" '[[ $(ls "$home_cache") == 3101-4101 && $(<"$home_cache/3101-4101") == 2 ]]'
in_thread /home/u/a
OMARCHY_CANVAS_AGENT_PID=3006 codex_rc home
check "  session A's thread: A's workspace" '[[ $rc == 0 && $out == 1 ]]'
check "  kept for A's terminal; B's untouched" '[[ $(<"$home_cache/3001-4001") == 1 && $(<"$home_cache/3101-4101") == 2 ]]'
rm -rf "$home_cache"

# Sessions on several workspaces: the thread's folder decides.
rm -rf "$home_cache"
codex_ss 2102 2202 >"$fix/ss.txt"
in_thread /work/b
: >"$log"
codex_rc home
check "agent home: Codex sessions on two workspaces: the one in the thread's folder" '[[ $rc == 0 && $out == 5 ]]'
check "  from Codex's newest state database, read-only" 'grep -qF "sqlite3 -readonly $fix/codex-home/state_5.sqlite" "$log" && ! grep -q state_4 "$log"'
rm -rf "$home_cache"
agent_rc home
check "agent home: Codex sessions on two workspaces, no thread: exit 1, which, why and what to do" \
  '[[ $rc == 1 && -z $out && $err == *"several Codex sessions share Codex'"'"'s app server (on workspaces 3 and 5)"* && $err == *"no CODEX_THREAD_ID"* && $err == *"TAPESTRY_AGENT_WORKSPACE=N tapestry agent"* ]]'
CODEX_SESSION_ID=$thread agent_rc home
check "  CODEX_SESSION_ID doesn't stand in for the thread's id" '[[ $rc == 1 && $err == *"no CODEX_THREAD_ID"* ]]'
in_thread /work/elsewhere
codex_rc home
check "  none in the thread's folder: exit 1" '[[ $rc == 1 && $err == *"none runs in this thread'"'"'s folder /work/elsewhere"* && $err == *"different folders"* ]]'
in_thread /work/b/sub
codex_rc home
check "  a subfolder of a session's folder isn't it" '[[ $rc == 1 && $err == *"none runs"* ]]'
in_thread /work/b/
codex_rc home
check "  the thread's folder canonical (a trailing slash)" '[[ $rc == 0 && $out == 5 ]]'
: >"$log"
CODEX_HOME=$fix/codex-home CODEX_THREAD_ID="x' or '1'='1" agent_rc home
check "  a thread id that isn't one never reaches sqlite3" '[[ $rc == 1 && $err == *"isn'"'"'t a thread id"* ]] && ! grep -q sqlite3 "$log"'
out=$(PATH=$nosql AGENT_FIX="$fix" OMARCHY_CANVAS_PROC="$proc" XDG_RUNTIME_DIR="$fix/run" HYPRLAND_INSTANCE_SIGNATURE=test \
  CODEX_HOME=$fix/codex-home CODEX_THREAD_ID=$thread "$cli" agent home 2>"$tmp/agent-err") && rc=0 || rc=$?
err=$(<"$tmp/agent-err")
check "  without sqlite3: exit 1, saying so" '[[ $rc == 1 && $err == *"sqlite3 isn'"'"'t installed"* ]]'
CODEX_HOME=$tmp/no-codex CODEX_THREAD_ID=$thread agent_rc home
check "  without Codex's state database: exit 1, saying so" '[[ $rc == 1 && $err == *"no Codex state database in $tmp/no-codex"* ]]'
codex_ss 2102 2204 >"$fix/ss.txt"
in_thread /work/a
codex_rc home
check "  sessions in the thread's folder on two workspaces: exit 1" \
  '[[ $rc == 1 && $err == *"those in this thread'"'"'s folder /work/a are on workspaces 3 and 5"* ]]'
codex_ss 2102 2902 >"$fix/ss.txt"
in_thread /work/b
codex_rc home
check "  a session started with --cd DIR (relative to its cwd) runs in DIR" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex -C ./x/../b
codex_rc home
check "  or -C DIR" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex --cd=/work/b/
codex_rc home
check "  or --cd=DIR" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex -Cb
codex_rc home
check "  or -CDIR" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex -C=b
codex_rc home
check "  or -C=DIR" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex -C /work/b
in_thread /work
codex_rc home
check "  started with -C DIR, its cwd isn't its folder" '[[ $rc == 1 && $err == *"none runs in this thread'"'"'s folder /work;"* ]]'
mkargs 2902 codex -- -C b
codex_rc home
check "  a -C after -- is the prompt's, not a folder" '[[ $rc == 0 && $out == 5 ]]'
mkargs 2902 codex --cd b
rm -rf "$home_cache"

# Sessions all on one workspace: that one, not kept (which session ran it isn't known).
codex_ss 2102 2302 >"$fix/ss.txt"
agent_rc home
check "agent home: Codex sessions all on one workspace: that one" '[[ $rc == 0 && $out == 3 ]]'
check "  not kept: which session ran it isn't known" '[[ -z $(ls "$home_cache" 2>/dev/null) ]]'
codex_ss 2202 2204 >"$fix/ss.txt"
agent_rc home
check "agent home: two Codex sessions in one tmux server: its client's terminal" '[[ $rc == 0 && $out == 5 ]]'

# A session without a window isn't left out: the thread's folder decides, or exit 1.
codex_ss 2102 2702 >"$fix/ss.txt"
agent_rc home
check "agent home: a Codex session without a window, another on 3, no thread: exit 1" \
  '[[ $rc == 1 && $err == *"(on workspace 3 and without a window)"* ]]'
in_thread /work/a
codex_rc home
check "  the thread's folder is the windowed one's: 3" '[[ $rc == 0 && $out == 3 ]]'
in_thread /work/e
codex_rc home
check "  the thread's folder is the windowless one's: not started from a tapestry (exit 4)" '[[ $rc == 4 && $err == *"in /work/e has no window"* ]]'
codex_ss 2102 2704 >"$fix/ss.txt"
in_thread /work/a
codex_rc home
check "  the thread's folder holds one with a window and one without: exit 1" \
  '[[ $rc == 1 && $err == *"those in this thread'"'"'s folder /work/a are on workspace 3 and without a window"* ]]'
rm -rf "$home_cache"

# Ghostty runs both sessions' windows (on 3 and 5) from one process.
codex_ss 2802 2804 >"$fix/ss.txt"
agent_rc home
check "agent home: two Codex sessions in one Ghostty, no thread: exit 1, not its last focused window" \
  '[[ $rc == 1 && $err == *"in a terminal or multiplexer shared across workspaces"* ]]'
in_thread /work/g2
codex_rc home
check "  the thread's session picked, still no guess at its Ghostty window: exit 1, nothing kept" \
  '[[ $rc == 1 && $err == *"those in this thread'"'"'s folder /work/g2 are in a terminal or multiplexer"* && -z $(ls "$home_cache" 2>/dev/null) ]]'
mkdir -p "$home_cache"
echo 3 >"$home_cache/2801-3801"
echo 3 >"$home_cache/2803-3803"
agent_rc home
check "  each session's kept home: both on 3, though Ghostty's last focused window is on 5" '[[ $rc == 0 && $out == 3 ]]'
echo 5 >"$home_cache/2801-3801"
in_thread /work/g2
codex_rc home
check "  kept on 5 and 3: the thread's session's" '[[ $rc == 0 && $out == 3 ]]'
rm -rf "$home_cache"

# One tmux server attached from terminals on 3 and 5, a session in each of two panes; tmux can't
# say which shows which (no TMUX_PANE in the sessions' environment).
TMUX_CLIENTS="2212 2222" codex_ss 2202 2204 >"$fix/ss.txt"
agent_rc home
check "agent home: two Codex sessions in a tmux server attached on 3 and 5: exit 1" \
  '[[ $rc == 1 && $err == *"in a terminal or multiplexer shared across workspaces"* ]]'
in_thread /work/b
codex_rc home
check "  the thread's session picked: still exit 1, nothing kept" '[[ $rc == 1 && -z $(ls "$home_cache" 2>/dev/null) ]]'
mkdir -p "$home_cache"
echo 5 >"$home_cache/2211-3211"
echo 3 >"$home_cache/2221-3221"
agent_rc home
check "  homes kept for terminals both sessions reach aren't either session's: exit 1" '[[ $rc == 1 ]]'
rm -rf "$home_cache"

# An editor's private app server (over stdio): walked past, to the editor's window.
codex_ss >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=3204 agent_rc home
check "agent home: an editor's private Codex app server is walked past to the editor's window" '[[ $rc == 0 && $out == 5 ]]'

# The session that started the app server talks to it over stdio, not its socket.
SERVER=3003 codex_ss 3102 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=3006 agent_rc home
check "agent home: the session that started the app server counts though not on its socket: exit 1" \
  '[[ $rc == 1 && $err == *"(on workspaces 1 and 2)"* ]]'
in_thread /home/u/a
OMARCHY_CANVAS_AGENT_PID=3006 codex_rc home
check "  its thread: its workspace" '[[ $rc == 0 && $out == 1 ]]'
rm -rf "$home_cache"
SERVER=3303 codex_ss 3102 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=3305 agent_rc home
check "agent home: the server under a launcher: the launcher's terminal UI counts: exit 1" \
  '[[ $rc == 1 && $err == *"(on workspaces 2 and 3)"* ]]'
in_thread /home/u/c
OMARCHY_CANVAS_AGENT_PID=3305 codex_rc home
check "  its thread: its workspace, kept for its terminal" '[[ $rc == 0 && $out == 3 && $(ls "$home_cache") == 3311-4311 ]]'
SERVER=3303 codex_ss 3302 3102 >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=3305 codex_rc home
check "  its terminal UI on the socket as well: the same" '[[ $rc == 0 && $out == 3 ]]'
rm -rf "$home_cache"

# One tmux server (2200), its pane %1 (session $1: 2202, in /work/b; 2205) and %2 (session $2: 2204,
# in /work/a), which tmux says its clients show.
for pid in 2202 2205; do mkenv "$pid" TMUX=/run/user/1000/tmux-1000/default,2200,0 TMUX_PANE=%1 HOME=/home/u; done
mkenv 2204 TMUX=/run/user/1000/tmux-1000/default,2200,0 TMUX_PANE=%2
printf '2212 $1 -\n2222 $2 -\n' >"$fix/tmux-clients"
TMUX_CLIENTS="2212 2222" codex_ss 2202 2204 >"$fix/ss.txt"
in_thread /work/b
: >"$log"
codex_rc home
check "agent home: two Codex sessions in one tmux server, attached on 5 and 3: the thread's on 5" '[[ $rc == 0 && $out == 5 ]]'
check "  asked of the server's socket, about the session's pane" \
  'grep -q "^tmux\[tmux\] -S /run/user/1000/tmux-1000/default display-message -p -t %1 " "$log" && grep -q "list-clients" "$log"'
check "  kept for the terminal showing it" '[[ $(ls "$home_cache") == 2211-3211 ]]'
in_thread /work/a
codex_rc home
check "  the other's thread: its terminal on 3" '[[ $rc == 0 && $out == 3 ]]'
agent_rc home
check "  no thread: exit 1, naming both" '[[ $rc == 1 && $err == *"(on workspaces 3 and 5)"* ]]'
in_thread /work/b
TMUX_FAILS=1 codex_rc home
check "  tmux failing: can't tell which terminal shows it (exit 1)" '[[ $rc == 1 && $err == *"shared across workspaces"* ]]'
ln -s "$abin/tmux" "$proc/2200/exe"
: >"$log"
codex_rc home
check "  with the tmux server's own binary when it can be run" '[[ $rc == 0 && $out == 5 ]] && grep -q "^tmux\[exe\] " "$log" && ! grep -q "^tmux\[tmux\]" "$log"'
rm -f "$proc/2200/exe"
rm -rf "$home_cache"
printf '2212 $1 -\n2222 $1 -\n2232 $2 -\n' >"$fix/tmux-clients"
TMUX_CLIENTS="2212 2222 2232" codex_ss 2202 >"$fix/ss.txt"
agent_rc home
check "agent home: two terminals show the session (on 5 and 3): the more recently focused of those only" '[[ $rc == 0 && $out == 5 ]]'
OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  for an agent other than Codex in that pane too" '[[ $rc == 0 && $out == 5 ]]'
printf '2232 $2 -\n' >"$fix/tmux-clients"
rm -rf "$home_cache"
agent_rc home
check "  no terminal shows the session (switched away from): all of the server's terminals, as before" '[[ $rc == 0 && $out == 3 ]]'
OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  for an agent other than Codex too" '[[ $rc == 0 && $out == 3 ]]'
printf '2212 $1 -\n2222 $1 -\n2232 $2 -\n' >"$fix/tmux-clients"
TMUX_OTHER=1 OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  another tmux server answering on the socket: all of this one's terminals" '[[ $rc == 0 && $out == 3 ]]'
TMUX_FAILS=1 OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  tmux failing: the same" '[[ $rc == 0 && $out == 3 ]]'
started=$SECONDS
TMUX_HANGS=1 OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  tmux not answering: the same, within its two seconds" '[[ $rc == 0 && $out == 3 ]] && ((SECONDS - started < 6))'
printf '%%1 2200 $3 main\n%%2 2200 $2 -\n' >"$fix/tmux-panes"
printf '2212 $1 main\n2222 $3 main\n2232 $2 -\n' >"$fix/tmux-clients"
agent_rc home
check "agent home: grouped tmux sessions (tmux new -t): every terminal showing the group" '[[ $rc == 0 && $out == 5 ]]'
OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  for an agent other than Codex too" '[[ $rc == 0 && $out == 5 ]]'
printf '%%1 2200 $1 -\n%%2 2200 $2 -\n' >"$fix/tmux-panes"
mkproc 2200 50 'tmux: client'
printf '2212 $1 -\n2222 $1 -\n2232 $2 -\n' >"$fix/tmux-clients"
OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  a detached process not named as a tmux server isn't asked" '[[ $rc == 0 && $out == 3 ]]'
mkproc 2200 50 'tmux: server (/'
OMARCHY_CANVAS_AGENT_PID=2205 agent_rc home
check "  its name cut to 15 characters is" '[[ $rc == 0 && $out == 5 ]]'
mkproc 2200 50 'tmux: server'
rm -f "$proc/2202/environ" "$proc/2204/environ" "$proc/2205/environ"
rm -rf "$home_cache"

# What isn't a Codex session, and what can't be seen.
codex_ss 2102 2402 >"$fix/ss.txt"
agent_rc home
check "agent home: a code-mode helper connected to Codex's app server isn't a session" '[[ $rc == 0 && $out == 3 ]]'
codex_ss 2102 2403 >"$fix/ss.txt"
agent_rc home
check "  nor is another app server" '[[ $rc == 0 && $out == 3 ]]'
{ codex_ss; echo 'u_str ESTAB 0 0 /run/lonely.sock 9801 * 9802 users:(("lonely",pid=2500,fd=5))'; echo 'u_str ESTAB 0 0 * 9802 * 9801 users:(("codex",pid=2202,fd=9))'; } >"$fix/ss.txt"
OMARCHY_CANVAS_AGENT_PID=2501 agent_rc home
check "agent home: another detached server is one hop, Codex's client or not: no further (exit 4)" '[[ $rc == 4 && $err == *"not started from a tapestry"* ]]'
codex_ss 2102 >"$fix/ss.txt"
SS_FAILS=1 agent_rc home
check "agent home: past Codex's app server with ss failing: a sandbox (exit 5)" '[[ $rc == 5 && $err == *"outside your sandbox"* && $err == *"Codex'"'"'s app server"* ]]'
codex_ss 2102 | sed 's/ users:.*//' >"$fix/ss.txt"
agent_rc home
check "  or showing no socket's process: exit 5" '[[ $rc == 5 && $err == *"outside your sandbox"* ]]'
unset OMARCHY_CANVAS_AGENT_PID
cp "$tmp/ss.saved" "$fix/ss.txt"
clients >"$fix/clients.json"
echo "$tapestries" >"$fix/workspaces.json"
rm -rf "$home_cache"

# No HYPRLAND_INSTANCE_SIGNATURE (a service-started agent): the newest live Hyprland's, by its
# lock file, which it must have.
run="$tmp/run"
mkdir -p "$run/hypr/old" "$run/hypr/live" "$run/hypr/crashed" "$run/hypr/nolock" "$run/hypr/gone"
for d in old live crashed nolock; do python3 -I -c 'import socket, sys; socket.socket(socket.AF_UNIX).bind(sys.argv[1])' "$run/hypr/$d/.socket.sock"; done
echo 600 >"$run/hypr/old/hyprland.lock"
echo 600 >"$run/hypr/live/hyprland.lock"
echo 99999 >"$run/hypr/crashed/hyprland.lock"
touch -t 202601010000 "$run/hypr/old/hyprland.lock"
touch -t 202602010000 "$run/hypr/live/hyprland.lock"
touch -t 202603010000 "$run/hypr/crashed/hyprland.lock"
# The directories' own times say the opposite.
touch -t 202605010000 "$run/hypr/old"
touch -t 202604010000 "$run/hypr/nolock" "$run/hypr/gone"
touch -t 202501010000 "$run/hypr/live" "$run/hypr/crashed"
SIG='' RUN=$run TAPESTRY_AGENT_WORKSPACE=3 agent_rc home
check "agent: an empty HYPRLAND_INSTANCE_SIGNATURE is the newest live Hyprland's, by its lock file" '[[ $rc == 0 && $(<"$fix/signature") == live ]]'

: >"$log"
# Every verb that claims or acts on a window needs the agent's name: none yet, refused before anything.
for args in "claim 0xe1" "claim --home 0xa2" "claim --pid 4242" "open -- https://example.com" "click 0xe1 1 2" "type 0xe1 x" \
  "hypruse click_ui OK --window 0xe1 --background"; do
  read -r -a words <<<"$args"
  TAPESTRY_AGENT_WORKSPACE=3 agent_rc "${words[@]}"
  check "agent $args without a name: refused, exit 1, saying to attach --name" \
    '[[ $rc == 1 && $err == *"computer use needs a name"* && $err == *"tapestry agent attach --name NAME"* ]] && ! grep -q "tapestry-agent\|deskpilot\|^hypruse\|^chromium" "$log"'
done
TAPESTRY_AGENT_WORKSPACE=3 agent_rc release 0xe1
check "  release needs none" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent release 0xe1" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 TAPESTRY_AGENT_NAME=-codex agent_rc claim 0xe1
check "  a TAPESTRY_AGENT_NAME that isn't a name: refused" '[[ $rc == 1 && $err == *"TAPESTRY_AGENT_NAME=-codex isn'"'"'t a name"* ]]'
# From here on, the window-started agent's name comes inline.
export TAPESTRY_AGENT_NAME=codex
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim 0xe1
check "agent claim asks the plugin, under the agent's name" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 codex" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim 0xe1 mine
check "  a name of its own: usage (the session's is the only one)" '[[ $rc == 1 ]] && ! grep -q "claim 0xe1 mine" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --pid 4242
check "agent claim --pid: the next window the process opens, on the agent's home" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim-pid 4242 codex 3" "$log"'
OMARCHY_CANVAS_AGENT_PID=103 agent_rc claim --pid 4242
check "  the home as found, not only an override; from the agent's own window" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim-pid 4242 codex 5 from 0x[0-9a-f]*" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home 0xA2
move='hyprctl -- dispatch hl.dsp.window.move({ workspace = "3", window = "address:0xa2", follow = false })'
check "agent claim --home: claims, then moves the window home without following it" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xa2 codex" "$log" && grep -qxF "$move" "$log" && before "tapestry-agent claim 0xa2" "dispatch"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home 0xe1
check "  a window already home is claimed, not moved" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 codex" "$log" && ! grep -q dispatch "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home 0x99
check "  no such window: refused before anything is asked" '[[ $rc == 1 && $err == *"no window 0x99"* ]] && ! grep -q "tapestry-agent\|dispatch" "$log"'
: >"$log"
AGENT_REPLY="no" TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home 0xa2
check "  a refused claim doesn't move it" '[[ $rc == 1 ]] && ! grep -q dispatch "$log"'
DISPATCH_REPLY="invalid workspace" TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home 0xa2
check "  a failed move fails, with Hyprland's answer" '[[ $rc == 1 && $err == *"invalid workspace"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim --home
check "  without an address: usage" '[[ $rc == 1 ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc release 0xe1
check "agent release" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent release 0xe1" "$log"'
AGENT_REPLY="no such window" TAPESTRY_AGENT_WORKSPACE=3 agent_rc release 0x99
check "  of a window that closed (its claim went with it): done, quietly" '[[ $rc == 0 && -z $out && -z $err ]]'
AGENT_REPLY="usage: release ADDR" TAPESTRY_AGENT_WORKSPACE=3 agent_rc release 0x99
check "  any other answer still fails" '[[ $rc == 1 && $err == *"usage: release"* ]]'
AGENT_REPLY="no such window" TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim 0x99
check "  a reply other than ok fails, with the reply" '[[ $rc == 1 && $err == *"no such window"* ]]'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=901 agent_rc claim 0xe1
check "  away from a tapestry it refuses first (exit 4)" '[[ $rc == 4 ]] && ! grep -q tapestry-agent "$log"'
HYPR_DOWN=1 agent_rc release 0xe1
check "  and sandboxed (exit 5)" '[[ $rc == 5 ]]'

# agent window: the window the home was found through.
OMARCHY_CANVAS_AGENT_PID=603 agent_rc window
check "agent window: the terminal window the agent was started from" '[[ $rc == 0 && $out == 0xe1 ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc window --json
check "  --json: address, class, workspace and pid" '[[ $rc == 0 && $out == "{\"address\":\"0xe1\",\"class\":\"kitty\",\"workspace\":3,\"pid\":600}" ]]'
rm -rf "$home_cache"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc window
check "  of a terminal's several windows, the most recently focused" '[[ $rc == 0 && $out == 0xa2 ]]'
clients 0 >"$fix/clients.json"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc window
check "  with the home kept for its terminal session: its window on that home, not the one focused since" '[[ $rc == 0 && $out == 0xa2 ]]'
clients >"$fix/clients.json"
rm -rf "$home_cache"
T3CODE_HOME=$tmp/t3 OMARCHY_CANVAS_AGENT_PID=805 agent_rc window
check "  found by the host table: that app's window" '[[ $rc == 0 && $out == 0xb1 ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc window
check "  homed by TAPESTRY_AGENT_WORKSPACE: no window, exit 4" '[[ $rc == 4 && -z $out && $err == *"TAPESTRY_AGENT_WORKSPACE"* ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc window extra
check "  extra arguments: usage" '[[ $rc == 1 ]]'

# agent open: a browser running as process 1000 (its renderer 1001 a child of it), the default by
# xdg-settings. The fake chromium logs its arguments and opens a window (BROWSER_WINDOW_PID: whose,
# "self" by default: the started one's; BROWSER_WINDOW_WS: where, 3; NO_WINDOW: none;
# BROWSER_DELAY: after that many seconds, alive meanwhile, as a cold browser; BROWSER_ADDR=auto: a
# new address per window, 0xd and the count of windows; BROWSER_SHOWN: in the working set, not
# hidden, as a window that opened unmarked) as the running browser would. systemd-run starts it as a transient service (in the background here; systemctl answers its
# MainPID), or fails with SYSTEMD_RUN_FAIL; setsid -f starts it in the background too.
mkproc 1000 50 chromium
mkproc 1001 1000 chromium
mkdir -p "$HOME/.local/share/applications"
printf '[Desktop Entry]\nName=Chromium\nExec=chromium %%U\n' >"$HOME/.local/share/applications/chromium.desktop"
cat >"$abin/xdg-settings" <<'EOF2'
#!/usr/bin/env bash
[[ $* == "get default-web-browser" ]] && echo "${DEFAULT_BROWSER-chromium.desktop}"
EOF2
cat >"$abin/systemctl" <<'EOF2'
#!/usr/bin/env bash
if [[ $* == "--user show --property=MainPID --value "* ]]; then cat "$AGENT_FIX/unit-${*: -1}" 2>/dev/null || echo 0; exit 0; fi
[[ -z ${NO_USER_MANAGER:-} ]]
EOF2
cat >"$abin/systemd-run" <<'EOF2'
#!/usr/bin/env bash
echo "systemd-run $*" >>"$CALLS"
[[ -z ${SYSTEMD_RUN_FAIL:-} ]] || exit 1
unit=""
while [[ $1 != -- ]]; do [[ $1 != --unit=* ]] || unit=${1#--unit=}; shift; done
shift
"$@" </dev/null >/dev/null 2>&1 &
pid=$!
echo $pid >"$AGENT_FIX/unit-$unit.service"
# As the user's service manager does: a service's process that stops itself is resumed at once, so
# SIGSTOP can't hold it.
( for _ in 1 2 3 4 5 6 7 8; do kill -CONT "$pid" 2>/dev/null; sleep 0.05; done ) </dev/null >/dev/null 2>&1 &
EOF2
cat >"$abin/setsid" <<'EOF2'
#!/usr/bin/env bash
echo "setsid $*" >>"$CALLS"
[[ $1 != -f ]] || shift
"$@" </dev/null >/dev/null 2>&1 &
EOF2
browser_stub() { # browser_stub NAME
  cat <<EOF2
#!/usr/bin/env bash
echo "$1 pid=\$\$\$(printf ' [%s]' "\$@")" >>"\$CALLS"
EOF2
  cat <<'EOF2'
sleep "${BROWSER_DELAY:-0}"
[[ -z ${NO_WINDOW:-} ]] || exit 0
pid=${BROWSER_WINDOW_PID:-self}
[[ $pid != self ]] || pid=$$
addr=0xc0
[[ ${BROWSER_ADDR:-} != auto ]] || addr=0xd$(jq length "$AGENT_FIX/clients.json")
jq --argjson pid "$pid" --argjson ws "${BROWSER_WINDOW_WS:-3}" --arg addr "$addr" \
  '. + [{"address":$addr,"mapped":true,"hidden":(env.BROWSER_SHOWN == null),"at":[0,0],"size":[800,600],"workspace":{"id":$ws,"name":"\($ws)"},"class":"chromium","title":"Example","pid":$pid,"xwayland":false,"focusHistoryID":-1}]' \
  "$AGENT_FIX/clients.json" >"$AGENT_FIX/clients.new" && mv "$AGENT_FIX/clients.new" "$AGENT_FIX/clients.json"
EOF2
}
browser_stub chromium >"$abin/chromium"
browser_stub firefox >"$abin/firefox"
browser_stub myapp >"$abin/myapp"
chmod +x "$abin"/*
# open_rc ARGS...: agent_rc open from the kitty on workspace 3, with fresh clients and log. It waits
# up to OPEN_WAIT (15) s for the window: a loaded CI machine can take seconds to start the fakes.
open_rc() {
  clients >"$fix/clients.json"
  : >"$log"
  OMARCHY_CANVAS_AGENT_PID=603 OMARCHY_CANVAS_OPEN_WAIT=${OPEN_WAIT:-15} agent_rc open "$@"
}
BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/flights
check "agent open URL: a new window of the running browser, as the agent's; prints its address" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "^chromium pid=[0-9]* \[--new-window\] \[https://example.com/flights\]$" "$log"'
check "  its main process marked with force for the home, before the browser is asked" \
  'grep -qx "hyprctl -- tapestry-agent claim-pid 1000 codex 3 force from 0xe1" "$log" && before "claim-pid 1000 codex 3 force from 0xe1" "chromium pid="'
check "  the renderer (a child of the browser) isn't marked" '! grep -q "claim-pid 1001" "$log"'
started=$(sed -n 's/^chromium pid=\([0-9]*\) .*/\1/p' "$log")
check "  the started process marked too: a transient user service's MainPID, not a scope in the caller's group" \
  'grep -qx "hyprctl -- tapestry-agent claim-pid $started codex 3 force from 0xe1" "$log" && grep -q "^systemd-run --user --quiet --collect --unit=tapestry-open-[0-9]*-[0-9]* --property=ExitType=cgroup .*--setenv=PATH .*-- [^ ]*sh -c .* [^ ]*/tapestry-open-gate\.[^ ]* chromium --new-window https://example.com/flights$" "$log" && ! grep -q -- "--scope" "$log" && ! grep -q "^setsid" "$log"'
check "  the started process runs only once it is marked, though its service manager resumes a stop" \
  'before "claim-pid $started codex 3 force from 0xe1" "chromium pid=$started"'
check "  claimed under the agent's name (not held: it lapses like any claim), never moved: it opened at home" \
  'grep -qx "hyprctl -- tapestry-agent claim 0xc0 codex from 0xe1" "$log" && ! grep -q "tapestry-agent hold" "$log" && ! grep -q dispatch "$log"'
check "  arrived Map-only: not stowed" '! grep -q "tapestry-agent stow" "$log"'
BROWSER_SHOWN=1 BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/shown
check "  a window that arrived in the working set all the same goes back to the Map" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -qx "hyprctl -- tapestry-agent stow 0xc0" "$log" && before "tapestry-agent claim 0xc0 codex" "tapestry-agent stow 0xc0"'
BROWSER_WINDOW_PID=1000 open_rc --working -- https://example.com/result
check "  --working: brought into the working set (as present), not stowed" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "^hyprctl -- tapestry-agent present 0xc0" "$log" && ! grep -q "tapestry-agent stow" "$log"'
BROWSER_WINDOW_PID=1000 open_rc --map -- https://example.com/scratch
check "  --map: the default, said out loud" '[[ $rc == 0 && $out == 0xc0 ]] && ! grep -q "tapestry-agent present\|tapestry-agent stow" "$log"'
open_rc --working --group Bars -- https://example.com/x
check "  --working with --group: refused, nothing opened" '[[ $rc == 1 && $err == *"--group puts a window in a window group"* ]] && ! grep -q "claim-pid" "$log"'
open_rc --map --working -- https://example.com/x
check "  --map with --working: usage" '[[ $rc == 1 ]] && ! grep -q "claim-pid" "$log"'
# --group G: the window goes into window group G once it is held, G looked up again then.
rm -f "$fix/groups.json"
CARDS_REPLY='[{"address":"0xc0","state":"map","claimed":true,"placed":false,"window_group":"g1","x":0,"y":0,"w":1268.5,"h":968.3}]' \
  BROWSER_WINDOW_PID=1000 open_rc --group Bars --json -- https://example.com/bar
check "  --group with a title no group has: a group of that title made at the top, holding the window" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-create 3 0xc0 Bars" "$log" && before "tapestry-agent claim 0xc0 codex" "group-create" && ! grep -q "tapestry-agent present\|tapestry-agent place" "$log"'
check "  --json: its card, which names the group (window_group)" '[[ $(jq -r .window_group <<<"$out") == g1 ]]'
: >"$log"
BROWSER_WINDOW_PID=1000 open_rc --group bars -- https://example.com/bar2
check "  --group with a title a group has (any case): the window joins it; prints its address" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g1 0xc0" "$log" && ! grep -q group-create "$log"'
BROWSER_WINDOW_PID=1000 open_rc --group g1 -- https://example.com/bar3
check "  --group with a group id: into that group" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g1 0xc0" "$log"'
BROWSER_WINDOW_PID=1000 open_rc --group g7 -- https://example.com/x
check "  a group id the home doesn't have: refused, nothing opened" \
  '[[ $rc == 1 && $err == *"no window group g7 on workspace 3"* ]] && ! grep -q "claim-pid\|^chromium" "$log"'
echo '[{"id":"g1","title":"Bars","parent":"top","members":[],"x":0,"y":0,"w":900,"h":600},{"id":"g2","title":"BARS","parent":"top","members":[],"x":0,"y":0,"w":900,"h":600}]' >"$fix/groups.json"
BROWSER_WINDOW_PID=1000 open_rc --group bars -- https://example.com/x
check "  a title two groups have: refused before anything opens, listing their ids" \
  '[[ $rc == 1 && $err == *"titled \"bars\": g1, g2"* ]] && ! grep -q "claim-pid\|^chromium" "$log"'
BROWSER_WINDOW_PID=1000 open_rc --group "" -- https://example.com/x
check "  an empty --group (an unset variable): refused, nothing opened" '[[ $rc == 1 && $err == *"--group needs a title"* ]] && ! grep -q "claim-pid\|^chromium" "$log"'
BROWSER_WINDOW_PID=1000 open_rc --group "Bars -- late" -- https://example.com/x
check "  a title with -- as a word: refused before anything opens" '[[ $rc == 1 && $err == *"-- as a word"* ]] && ! grep -q "claim-pid\|^chromium" "$log"'
rm -f "$fix/groups.json"
GROUP_CREATE_REPLY="in the working set: 0xc0" BROWSER_WINDOW_PID=1000 open_rc --group Bars -- https://example.com/x
check "  filing that fails after the window opened: exit 1, naming the window and how to file it" \
  '[[ $rc == 1 && $err == *"in the working set: 0xc0"* && $err == *"0xc0 opened Map-only, in no group"* && $err == *"group move G 0xc0"* ]]'
BROWSER_WINDOW_PID=1000 open_rc https://example.com/trains
check "  without --: the same" '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "\[--new-window\] \[https://example.com/trains\]" "$log"'
mv "$proc/1000" "$tmp/proc-1000" && mv "$proc/1001" "$tmp/proc-1001"
open_rc -- file:///tmp/itinerary.html
check "  no browser running: the one it starts is marked, and its window is the one" \
  '[[ $rc == 0 && $out == 0xc0 ]] && [[ $(grep -c "claim-pid" "$log") == 1 ]] && grep -q "\[file:///tmp/itinerary.html\]" "$log"'
BROWSER_DELAY=3 OPEN_WAIT=1 TAPESTRY_AGENT_OPEN_COLD_WAIT_SECONDS=8 open_rc -- https://example.com/cold
check "  a cold browser that maps its window after the warm limit: waited for, up to the cold limit" \
  '[[ $rc == 0 && $out == 0xc0 ]]'
NO_WINDOW=1 OPEN_WAIT=1 TAPESTRY_AGENT_OPEN_COLD_WAIT_SECONDS=2 open_rc -- https://example.com/cold
check "  a cold browser that never maps a window: exit 4, saying how long and that it was cold" \
  '[[ $rc == 4 && -z $out && $err == *"within 2 s"* && $err == *"cold start"* ]]'
mv "$tmp/proc-1000" "$proc/1000" && mv "$tmp/proc-1001" "$proc/1001"
BROWSER_DELAY=3 OPEN_WAIT=1 TAPESTRY_AGENT_OPEN_COLD_WAIT_SECONDS=8 open_rc -- https://example.com/slow
check "  a started process still alive past the warm limit: waited for, up to the cold limit" \
  '[[ $rc == 0 && $out == 0xc0 ]]'
BROWSER_WINDOW_PID=1000 open_rc --app -- https://example.com/bars
check "  --app: a Chromium app window" '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "^chromium pid=[0-9]* \[--app=https://example.com/bars\]$" "$log"'
card='{"address":"0xc0","class":"chromium","title":"Example","pid":1000,"workspace":3,"state":"map","claimed":true,"agent":null,"placed":false,"x":4200.0,"y":0.0,"w":1600.0,"h":1000.0}'
CARDS_REPLY="[$card]" BROWSER_WINDOW_PID=1000 open_rc --json -- https://example.com/x
check "  --json: its card, as cards --json prints it" '[[ $rc == 0 && $out == "$card" ]] && grep -qx "hyprctl -- tapestry-agent cards 3" "$log"'
CARDS_REPLY="[]" BROWSER_WINDOW_PID=1000 open_rc --json -- https://example.com/x
check "  --json with no card for it: fails, saying so" '[[ $rc == 1 && $err == *"0xc0 has no card"* ]]'
BROWSER_WINDOW_PID=1000 BROWSER_WINDOW_WS=7 open_rc -- https://example.com/x
check "  a window that opened elsewhere is claimed and moved home, the user's view left, then held" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -qF "window = \"address:0xc0\", follow = false" "$log" && before "dispatch" "tapestry-agent claim 0xc0 codex"'
BROWSER_WINDOW_PID=4242 OPEN_WAIT=2 open_rc -- https://example.com/x
check "  a new window of another process isn't taken for it: no window, exit 4" '[[ $rc == 4 && -z $out && $err == *"no new window"* ]]'
NO_WINDOW=1 OPEN_WAIT=1 open_rc -- https://example.com/x
check "  no window at all: exit 4, after the warm limit" '[[ $rc == 4 && -z $out && $err == *"within 1 s (it was already running)"* ]]'
NO_USER_MANAGER=1 BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
check "  no user service manager: started under setsid -f, its own session, and marked" \
  '[[ $rc == 0 ]] && ! grep -q "^systemd-run" "$log" && grep -q "^setsid -f [^ ]*sh -c .* chromium --new-window https://example.com/x$" "$log" && started=$(sed -n "s/^chromium pid=\([0-9]*\) .*/\1/p" "$log") && grep -qx "hyprctl -- tapestry-agent claim-pid $started codex 3 force from 0xe1" "$log"'
SYSTEMD_RUN_FAIL=1 BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
check "  a service that won't start: setsid -f instead" '[[ $rc == 0 ]] && grep -q "^systemd-run" "$log" && grep -q "^setsid -f" "$log"'
printf '[Desktop Entry]\nExec=firefox -P default %%u\n' >"$HOME/.local/share/applications/firefox.desktop"
DEFAULT_BROWSER=firefox.desktop open_rc --app -- https://example.com/x
check "  --app with a default browser that isn't Chromium: refused" '[[ $rc == 1 && $err == *"t Chromium"* ]] && ! grep -q "claim-pid\|^firefox" "$log"'
DEFAULT_BROWSER=firefox.desktop open_rc -- https://example.com/x
check "  the default browser is the desktop file's Exec" '[[ $rc == 0 ]] && grep -q "^firefox pid=[0-9]* \[--new-window\] \[https://example.com/x\]$" "$log"'
# A running Firefox: its main process is firefox-bin (a content process under it), not firefox.
mkproc 1100 50 firefox-bin
mkproc 1101 1100 'Isolated Web Co'
DEFAULT_BROWSER=firefox.desktop BROWSER_WINDOW_PID=1100 open_rc -- https://example.com/ff
check "  a running Firefox: its main process, firefox-bin, marked with force before Firefox is asked" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -qx "hyprctl -- tapestry-agent claim-pid 1100 codex 3 force\( from 0x[0-9a-f]*\)\?" "$log" && before "claim-pid 1100 codex 3 force" "firefox pid=" && ! grep -q "claim-pid 1101" "$log"'
NO_WINDOW=1 OPEN_WAIT=1 TAPESTRY_AGENT_OPEN_COLD_WAIT_SECONDS=2 DEFAULT_BROWSER=firefox.desktop open_rc -- https://example.com/ff
check "  and not taken for a cold start" '[[ $rc == 4 && $err == *"within 1 s (it was already running)"* ]]'
rm -rf "$proc/1100" "$proc/1101"
DEFAULT_BROWSER=nothing.desktop BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
check "  a default that can't be read: chromium, google-chrome-stable or firefox on PATH" '[[ $rc == 0 ]] && grep -q "^chromium pid" "$log"'
printf '[Desktop Entry]\nExec=omarchy-launch-browser %%U\n' >"$HOME/.local/share/applications/omarchy-browser.desktop"
printf '#!/usr/bin/env bash\necho "omarchy-launch-browser $*" >>"$CALLS"\n' >"$abin/omarchy-launch-browser"
printf '#!/usr/bin/env bash\necho "${OMARCHY_DEFAULT-firefox.desktop}"\n' >"$abin/omarchy-cmd-default-browser"
chmod +x "$abin/omarchy-launch-browser" "$abin/omarchy-cmd-default-browser"
DEFAULT_BROWSER=omarchy-browser.desktop open_rc -- https://example.com/x
check "  on Omarchy: the browser omarchy-cmd-default-browser names, not omarchy-launch-browser (it focuses)" \
  '[[ $rc == 0 ]] && grep -q "^firefox pid" "$log" && ! grep -q "^omarchy-launch-browser" "$log"'
OMARCHY_DEFAULT=omarchy-browser.desktop DEFAULT_BROWSER=omarchy-browser.desktop BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
check "  only omarchy-browser.desktop named anywhere: chromium, google-chrome-stable or firefox on PATH" \
  '[[ $rc == 0 ]] && grep -q "^chromium pid" "$log" && ! grep -q "^omarchy-launch-browser" "$log"'
rm -f "$abin/omarchy-launch-browser" "$abin/omarchy-cmd-default-browser"
open_rc -- myapp --flag
check "agent open CMD: runs it, marked with force for the home, and prints its window" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "^myapp pid=[0-9]* \[--flag\]$" "$log" && [[ $(grep -c "claim-pid [0-9]* codex 3 force" "$log") == 1 ]]'
open_rc --app -- myapp
check "  --app with a command: refused" '[[ $rc == 1 ]] && ! grep -q "claim-pid" "$log"'
open_rc -- no-such-app
check "  a command that isn't there: refused" '[[ $rc == 1 && $err == *"no command no-such-app"* ]]'
open_rc
check "  nothing to open: usage" '[[ $rc == 1 ]]'
open_rc --bogus https://example.com
check "  an unknown flag: usage" '[[ $rc == 1 ]]'
AGENT_REPLY=no BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
check "  a refused mark fails" '[[ $rc == 1 && $err == *"tapestry-agent claim-pid"* ]]'
# Four opens at once, as an agent's parallel tool calls, of a running browser whose windows all come
# from its main process 1000 and take a moment to map: each its own window.
clients >"$fix/clients.json"
: >"$log"
par=()
for i in 1 2 3 4; do
  BROWSER_WINDOW_PID=1000 BROWSER_ADDR=auto BROWSER_DELAY=0.3 OMARCHY_CANVAS_AGENT_PID=603 \
    agent open -- "https://example.com/option$i" >"$tmp/par-$i" 2>"$tmp/par-$i.err" &
  par+=($!)
done
par_rc=0
for i in "${par[@]}"; do wait "$i" || par_rc=1; done
check "agent open run several at once: one at a time, each printing its own window" \
  '((par_rc == 0)) && [[ $(cat "$tmp"/par-[1-4] | grep -c "^0xd") == 4 && $(cat "$tmp"/par-[1-4] | sort -u | wc -l) == 4 ]]'
check "  each window claimed under the name, once" '[[ $(grep -c "tapestry-agent claim 0xd[0-9a-f]* codex" "$log") == 4 && $(grep "tapestry-agent claim 0xd" "$log" | sort -u | wc -l) == 4 ]]'
exec 7>>"$fix/run/tapestry-agent-open-$UID.lock"
flock 7
OMARCHY_CANVAS_OPEN_LOCK_WAIT=1 BROWSER_WINDOW_PID=1000 open_rc -- https://example.com/x
exec 7>&-
check "  another open holding the lock past the wait: exit 4, nothing started" \
  '[[ $rc == 4 && -z $out && $err == *"another tapestry agent open held"* ]] && ! grep -q "^chromium pid\|claim-pid" "$log"'
clients >"$fix/clients.json"

# agent cards and place: the plugin's JSON, for the home.
two="[$card,{\"address\":\"0xe1\",\"class\":\"kitty\",\"title\":\"zsh: ~/trip plans\",\"pid\":600,\"workspace\":3,\"state\":\"working\",\"claimed\":false,\"agent\":null,\"placed\":false,\"x\":0.0,\"y\":0.0,\"w\":3000.5,\"h\":1875.0}]"
: >"$log"
CARDS_REPLY=$two TAPESTRY_AGENT_WORKSPACE=3 agent_rc cards
check "agent cards: a row per card, ADDR STATE X Y W H TITLE, for the home" \
  '[[ $rc == 0 && $out == $'"'"'0xc0 map 4200.0 0.0 1600.0 1000.0 Example\n0xe1 working 0.0 0.0 3000.5 1875.0 zsh: ~/trip plans'"'"' ]] && grep -qx "hyprctl -- tapestry-agent cards 3" "$log"'
CARDS_REPLY=$two TAPESTRY_AGENT_WORKSPACE=3 agent_rc cards --json
check "  --json: the plugin's array" '[[ $rc == 0 && $out == "$two" ]]'
CARDS_REPLY="[]" TAPESTRY_AGENT_WORKSPACE=3 agent_rc cards
check "  no cards: nothing" '[[ $rc == 0 && -z $out ]]'
CARDS_REPLY="unknown request" TAPESTRY_AGENT_WORKSPACE=3 agent_rc cards
check "  an old plugin: says to update" '[[ $rc == 1 && $err == *"tapestry update"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc cards extra
check "  extra arguments: usage" '[[ $rc == 1 ]]'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xE1 -1200.5 300
check "agent place: asks the plugin, prints where the card went" '[[ $rc == 0 && $out == "-1200.5 300" ]] && grep -qx "hyprctl -- tapestry-agent place 0xe1 -1200.5 300" "$log"'
PLACE_REPLY=$card TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xe1 4000 0 --json
check "  --json: the card" '[[ $rc == 0 && $out == "$card" ]]'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xa2 0 0
check "  a window on another workspace: refused before the plugin is asked" '[[ $rc == 1 && $err == *"workspace 5, not your home 3"* ]] && ! grep -q "tapestry-agent" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0x99 0 0
check "  no such window: refused" '[[ $rc == 1 && $err == *"no window 0x99"* ]]'
PLACE_REPLY="not a Map-only window on a tapestry" TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xe1 0 0
check "  a working-set card: the plugin's refusal, exit 1" '[[ $rc == 1 && $err == *"not a Map-only window"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xe1 1e3 0
check "  X and Y must be plain numbers" '[[ $rc == 1 && $err == *"world units"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place 0xe1 1
check "  missing Y: usage" '[[ $rc == 1 ]]'

# agent present and stow: Map-only windows 0xc1 and 0xc2 on the home, 3, beside kitty's 0xe1.
present_clients() { # present_clients [TERMINAL_HIDDEN]
  clients | jq --argjson th "${1:-false}" '
    map(if .address == "0xe1" then .hidden = $th else . end)
    + [(.[0] | .address = "0xc1" | .pid = 1000 | .workspace = {"id":3,"name":"3"} | .hidden = true),
       (.[0] | .address = "0xc2" | .pid = 1000 | .workspace = {"id":3,"name":"3"} | .hidden = true)]' >"$fix/clients.json"
}
present_clients
: >"$log"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xC1 0xc2
check "agent present: each right of the one before, the first right of the agent's terminal; prints them" \
  '[[ $rc == 0 && $out == $'"'"'0xc1\n0xc2'"'"' ]] && grep -qx "hyprctl -- tapestry-agent present 0xc1 beside 0xe1" "$log" && grep -qx "hyprctl -- tapestry-agent present 0xc2 beside 0xc1" "$log" && before "present 0xc1" "present 0xc2"'
check "  focus left alone" '! grep -q "present.*focus" "$log"'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xc1 --focus --beside 0xc2
check "  --beside and --focus" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent present 0xc1 beside 0xc2 focus" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc present 0xc1
check "  no terminal window (homed by TAPESTRY_AGENT_WORKSPACE): no anchor" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent present 0xc1" "$log"'
present_clients true
: >"$log"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xc1
check "  the terminal put away in the Map: no anchor" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent present 0xc1" "$log"'
present_clients
: >"$log"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xc1 0xa2
check "  a window on another workspace: refused before anything is asked" '[[ $rc == 1 && $err == *"0xa2 is on workspace 5"* ]] && ! grep -q "tapestry-agent present" "$log"'
PRESENT_REPLY="not a window on a tapestry" OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xc1
check "  the plugin's refusal: exit 1, with it" '[[ $rc == 1 && $err == *"not a window on a tapestry"* ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present
check "  nothing to present: usage" '[[ $rc == 1 ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc present 0xc1 --beside
check "  --beside without a window: usage" '[[ $rc == 1 ]]'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=603 agent_rc stow 0xc1 0xC2
check "agent stow: each back to the Map; prints them" \
  '[[ $rc == 0 && $out == $'"'"'0xc1\n0xc2'"'"' ]] && grep -qx "hyprctl -- tapestry-agent stow 0xc1" "$log" && grep -qx "hyprctl -- tapestry-agent stow 0xc2" "$log"'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc stow 0xa2
check "  a window on another workspace: refused" '[[ $rc == 1 && $err == *"not your home 3"* ]]'
OMARCHY_CANVAS_AGENT_PID=603 agent_rc stow
check "  nothing to stow: usage" '[[ $rc == 1 ]]'
clients >"$fix/clients.json"

# deskpilot isn't installed yet, and its plugin isn't loaded.
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 10 20 --button right
check "agent click: deskpilot missing: uv installs it at the pin" \
  'grep -qxF "uv tool install --force deskpilot @ git+https://github.com/alxrod/deskpilot@$pin" "$log" && grep -qF "$pin" "$fix/uv-tools/deskpilot/uv-receipt.toml"'
check "  uv's warnings on stderr aren't part of its paths" '[[ $rc == 0 ]] && [[ -f $fix/dp-loaded ]]'
check "  its plugin not loaded: deskpilot plugin load" 'grep -qx "deskpilot plugin load" "$log" && before "deskpilot plugin load" "hyprctl -- deskpilot path"'
check "  a hidden path at the global point (window at + local) with the button's code" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot path 0xe1 hidden m110,70 d52 p273 r273" "$log"'
check "  waits out the pending action" 'grep -qx "hyprctl -- deskpilot wait 7" "$log"'
check "  marks before and after" \
  'before "hyprctl -- tapestry-agent mark 0xe1 codex 10 20" "hyprctl -- deskpilot path" && before "hyprctl -- deskpilot wait 7" "hyprctl -- tapestry-agent mark 0xe1 codex 10 20"'
check "  shown on a monitor, no Map: the agent cursor glides there first" 'before "hyprctl -- deskpilot cursor 110 70" "hyprctl -- deskpilot path"'
check "  an unclaimed or unnamed window: no agent= name (deskpilot's unnamed mint)" '! grep -q "agent=" "$log"'
: >"$log"
AGENT_CLAIMS='[{"address":"0xe1","agent":"claude","colour":"#5CB8FF"}]' TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 10 20
check "agent click on a named agent's window: its cursor in the agent's colour, with its name" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot cursor agent=claude color=5CB8FF 110 70" "$log"'
check "  and the path names it too" 'grep -qx "hyprctl -- deskpilot path agent=claude color=5CB8FF 0xe1 hidden m110,70 d52 p272 r272" "$log"'
: >"$log"
AGENT_CLAIMS='[{"address":"0xe1","agent":"a name with spaces","colour":"#5CB8FF"}]' TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 10 20
check "  a name deskpilot can't show: the unnamed cursor" '[[ $rc == 0 ]] && ! grep -q "agent=" "$log"'
: >"$log"
MAP_OPEN=true TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xE1 0 599
check "agent click again: installed at the pin and loaded, so neither again" '[[ $rc == 0 ]] && ! grep -q "uv tool install\|plugin load" "$log"'
check "  left by default" 'grep -qx "hyprctl -- deskpilot path 0xe1 hidden m100,649 d52 p272 r272" "$log"'
check "  a Map open: no cursor" '! grep -q "deskpilot cursor" "$log"'
: >"$log"
GONE_AFTER_ACTION=1 TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 5 5
rm -f "$fix/dp-acted"
check "agent click that closes its window (Cancel): done, and says nothing" '[[ $rc == 0 && -z $err ]]'
DP_TWO_TICKETS=1 TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 5 5 --button middle
check "agent click --button middle" '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot path 0xe1 hidden m105,55 d52 p274 r274" "$log"'
check "  a ticket answered with another is waited on again" 'before "hyprctl -- deskpilot wait 7" "hyprctl -- deskpilot wait 8"'
DP_PENDING_FOREVER=1 OMARCHY_CANVAS_DESKPILOT_WAIT=1 TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 5 5
check "  an action that stays pending gives up with a clear error" '[[ $rc == 1 && $err == *"still hadn'"'"'t finished"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 800 10
check "agent click outside the window is refused" '[[ $rc == 1 && $err == *outside* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 010 10
check "  a leading zero isn't a coordinate" '[[ $rc == 1 && $err == *"whole window-local"* ]]'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xd1 5 5
check "agent click on an XWayland window is refused" '[[ $rc == 1 && $err == *XWayland* ]] && ! grep -q "deskpilot path\|tapestry-agent" "$log"'
DP_PATH_REPLY='{"ok":false,"error":"usage: deskpilot path [agent=NAME] <window> ...","code":"refused"}' TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 1 1
check "  a usage: refusal: an incompatible deskpilot build" '[[ $rc == 1 && $err == *"incompatible deskpilot build loaded"* ]]'
DP_PATH_REPLY='{"ok":false,"error":"another window covers the point","code":"covered"}' TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 1 1
check "  another refusal, as deskpilot says it" '[[ $rc == 1 && $err == *"another window covers the point"* ]]'
: >"$log"
DP_STATUS='{"ok":false,"error":"the plugin is stopping","code":"busy"}' TAPESTRY_AGENT_WORKSPACE=3 agent_rc click 0xe1 1 1
check "  deskpilot's status not ok: refused with its answer, nothing sent" '[[ $rc == 1 && $err == *"the plugin is stopping"* ]] && ! grep -q "deskpilot path\|plugin load" "$log"'

: >"$log"
FB_METHOD=keys TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 'hé 😀'
check "agent type, method keys: each character its code point" '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot keys 0xe1 hidden 30 10 none t68 te9 t20 t1f600" "$log"'
check "  marked before and after, with no point" \
  '[[ $(grep -cx "hyprctl -- tapestry-agent mark 0xe1 codex" "$log") == 2 ]] && before "hyprctl -- tapestry-agent mark 0xe1 codex" "hyprctl -- deskpilot keys"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key ctrl+shift+T
check "agent type --key: a chord pressed in order, released in reverse" '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot keys 0xe1 hidden 30 10 none +29 +42 p74 r74 -42 -29" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key ctrl++
check "  ctrl++ ends with the + key" '[[ $rc == 0 ]] && grep -qx "hyprctl -- deskpilot keys 0xe1 hidden 30 10 none +29 p2b r2b -29" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key Return
check "  a named key" 'grep -qx "hyprctl -- deskpilot keys 0xe1 hidden 30 10 none +28 -28" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key ctrl+nope
check "  an unknown key is refused" '[[ $rc == 1 && $err == *"unknown key"* ]]'
: >"$log"
long=$(printf 'a%.0s' $(seq 9000))
FB_METHOD=keys TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "$long"
check "agent type, method keys: a long text is staged ahead, then queued whole by one keys request" \
  '[[ $rc == 0 ]] && txn=$(sed -n "s/^hyprctl -- deskpilot stage \([0-9a-f]*\) .*/\1/p" "$log" | head -1) && [[ -n $txn ]] && grep -q "^hyprctl -- deskpilot keys 0xe1 hidden 30 10 $txn t61" "$log" && ! grep -q "hidden 30 10 none" "$log"'
# A request is "/deskpilot ...": the logged line less "hyprctl -- ", plus the slash.
check "  every character once, each request within 32 KiB" \
  '[[ $(grep "^hyprctl -- deskpilot \(stage\|keys\)" "$log" | tr " " "\n" | grep -cx t61) == 9000 ]] && ! grep "^hyprctl -- deskpilot" "$log" | awk "length(\$0) - 10 > 32768" | grep -q .'

# Text accessibility doesn't take goes by the app's method, paste unless it says otherwise, in one
# piece whatever the length, whoever's app the user is in.
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "$long"
pasted=$(sed -n 's/^hyprctl -- deskpilot paste 0xe1 hidden \([^ ]*\) 30 10 none +29 p76 r76 -29$/\1/p' "$log")
check "agent type: a long text is one paste request with ctrl+v (a plugin without the broker)" \
  '[[ $rc == 0 && -n $pasted && $out == "typed by paste (ctrl+v)" ]] && ! grep -q "deskpilot keys\|deskpilot stage" "$log"'
check "  the text file is gone after" '[[ ! -e $pasted ]]'
check "  marked before and after" '[[ $(grep -cx "hyprctl -- tapestry-agent mark 0xe1 codex" "$log") == 2 ]]'
: >"$log"
FB_VERDICT=go FB_METHOD=paste TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the user not in the app: the paste" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]] && grep -q "deskpilot paste 0xe1" "$log"'
: >"$log"
FB_VERDICT=borrow FB_METHOD=paste TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the user in the app: the same paste (deskpilot borrows the app's focus for it)" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]] && grep -q "deskpilot paste 0xe1" "$log"'
: >"$log"
FB_VERDICT=wait FB_METHOD=paste FB_CHORD=ctrl+shift+v TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the app's chord (ctrl+shift+v)" '[[ $rc == 0 ]] && grep -q "^hyprctl -- deskpilot paste 0xe1 hidden .* none +29 +42 p76 r76 -42 -29$" "$log"'
: >"$log"
FB_VERDICT=borrow FB_METHOD=ime TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  method ime, the user in the app: one ime request carried by a shift tap" '[[ $rc == 0 ]] && grep -q "^hyprctl -- deskpilot ime 0xe1 hidden .* 30 10 none +42 -42$" "$log"'
: >"$log"
FB_VERDICT=go FB_METHOD=ime TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  method ime, the user elsewhere (deskpilot commits only while borrowing): the paste" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]] && ! grep -q "deskpilot ime" "$log"'
: >"$log"
FB_VERDICT=borrow FB_METHOD=keys TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  method keys: typed" '[[ $rc == 0 && $out == "typed by keys (the app'"'"'s method)" ]] && grep -q "^hyprctl -- deskpilot keys 0xe1 hidden 30 10 none t68 t69$" "$log" && ! grep -q "deskpilot paste\|deskpilot ime" "$log"'
: >"$log"
FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 $'two\nlines'
check "  a newline is text in a paste outside a terminal" '[[ $rc == 0 ]] && grep -q "deskpilot paste" "$log" && ! grep -q "deskpilot keys" "$log"'
: >"$log"
: >"$log"
FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 $'\n'
check "  text that is only a line break: keys, which press Return" '[[ $rc == 0 && $out == "typed by keys (only line breaks, so Return)" ]] && grep -q "^hyprctl -- deskpilot keys 0xe1 hidden 30 10 none ta$" "$log" && ! grep -q "deskpilot paste" "$log"'
: >"$log"
DP_PASTE_REPLY='{"ok":false,"error":"the app holds the user'"'"'s clipboard","code":"owns_clipboard"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the paste refused before offering (owns_clipboard): keys" \
  '[[ $rc == 0 && $out == *"typed by keys (the paste was refused"* ]] && grep -q "^hyprctl -- deskpilot keys 0xe1 hidden 30 10 none t68 t69$" "$log"'
: >"$log"
DP_PASTE_REPLY='{"ok":false,"error":"the app holds the user'"'"'s clipboard","code":"owns_clipboard"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 $'a\nb'
check "  ... but keys send a newline as Return: multi-line text is refused" '[[ $rc == 1 && $err == *"one at a time"* ]] && ! grep -q "deskpilot keys" "$log"'
: >"$log"
DP_PASTE_REPLY='{"ok":false,"error":"the user pasted into the app while it was too slow","code":"uncertain"}' FB_VERDICT=borrow TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  a paste withdrawn before the app took it (uncertain): stops, says it may not have landed" \
  '[[ $rc == 1 && $err == *"may not have landed"* && $err == *"too slow"* ]] && ! grep -q "deskpilot keys" "$log"'
: >"$log"
DP_PASTE_REPLY='{"ok":false,"error":"no protocol acknowledgement","code":"refused"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  any other paste refusal may come after the offer: stops, no keys" '[[ $rc == 1 && $err == *"no protocol acknowledgement"* ]] && ! grep -q "deskpilot keys" "$log"'
jq '(.[] | select(.address == "0xe1") | .tags) = ["omarchy-titlebar*","terminal*"]' "$fix/clients.json" >"$fix/clients.tagged" &&
  mv "$fix/clients.tagged" "$fix/clients.json"
: >"$log"
FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "ls"
check "  a window tagged terminal: ctrl+shift+v" '[[ $rc == 0 && $out == "typed by paste (ctrl+shift+v)" ]] && grep -q "^hyprctl -- deskpilot paste 0xe1 hidden .* none +29 +42 p76 r76 -42 -29$" "$log"'
: >"$log"
FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 $'ls\nrm -r x'
check "  multi-line text into a terminal is refused: a pasted newline can run a command" '[[ $rc == 1 && $err == *"terminal"* ]] && ! grep -q "deskpilot paste\|deskpilot keys" "$log"'
clients >"$fix/clients.json"
: >"$log"
FB_VERDICT=borrow FB_METHOD=paste TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key ctrl+t
check "  a chord: no accessibility text" '[[ $rc == 0 ]] && ! grep -q "^a11y-text" "$log"'

# Accessibility text first (GTK and Qt, one field showing), whoever's app the user is in.
: >"$log"
FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi there"
check "agent type: the accessibility helper is asked first, with the window and the clients" \
  'grep -qxF "a11y-text {\"address\":\"0xe1\",\"text\":\"hi there\",\"clients\":10}" "$log" && before "a11y-text" "deskpilot paste"'
check "  it skips (not GTK or Qt): the paste" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]]'
: >"$log"
A11Y_REPLY='{"result":"exact","why":"","toolkit":"GTK"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "$long"
check "  GTK, one field, read back exact: the whole text in one call, nothing else sent" \
  '[[ $rc == 0 && $out == "typed by accessibility (GTK), read back exact" ]] && ! grep -q "deskpilot keys\|deskpilot stage\|deskpilot paste" "$log"'
check "  ... marked before and after all the same" '[[ $(grep -cx "hyprctl -- tapestry-agent mark 0xe1 codex" "$log") == 2 ]]'
: >"$log"
A11Y_REPLY='{"result":"exact","why":"line breaks removed: a one-line field","toolkit":"Qt"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 $'a\nb'
check "  line breaks removed for a one-line field: said so" '[[ $rc == 0 && $out == "typed by accessibility (Qt), read back exact; line breaks removed: a one-line field" ]]'
: >"$log"
A11Y_REPLY='{"result":"exact","why":"","toolkit":"Qt"}' FB_VERDICT=borrow FB_METHOD=paste TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the user in another of the app's windows: accessibility still goes first (it borrows nothing)" \
  '[[ $rc == 0 && $out == "typed by accessibility (Qt), read back exact" ]] && ! grep -q "deskpilot paste" "$log"'
: >"$log"
A11Y_REPLY='{"result":"unchanged","why":"the field didn'"'"'t take the text","toolkit":"Qt"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  nothing landed: on to the paste" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]] && grep -q "deskpilot paste" "$log"'
for verdict in restored stuck; do
  : >"$log"
  A11Y_REPLY='{"result":"'$verdict'","why":"a length limit","toolkit":"GTK"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
  check "  something else landed ($verdict): stops, no paste on top" '[[ $rc == 1 && $err == *"a length limit"* ]] && ! grep -q "deskpilot paste\|deskpilot keys" "$log"'
done
: >"$log"
A11Y_REPLY='Traceback' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  a helper that gives no answer may have sent the text: stops" '[[ $rc == 1 && $err == *"may be in the field"* ]] && ! grep -q "deskpilot paste\|deskpilot keys" "$log"'
: >"$log"
A11Y_HELPER=/nonexistent FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  no helper installed: the paste" '[[ $rc == 0 && $out == "typed by paste (ctrl+v)" ]]'
# hypruse installed by uv runs on uv's Python, the only one that can import it: the helper runs on it.
cp "$abin/hypruse" "$abin/hypruse.real"
cat >"$abin/python3.99" <<'EOF2'
#!/usr/bin/env bash
echo "python3.99 ${1##*/}" >>"$CALLS"
exec bash "$@"
EOF2
chmod +x "$abin/python3.99"
printf '#!%s\n' "$abin/python3.99" >"$abin/hypruse"
cat "$abin/hypruse.real" >>"$abin/hypruse"
: >"$log"
A11Y_REPLY='{"result":"exact","why":"","toolkit":"GTK"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the helper runs on the Python hypruse runs on (uv's for uv's hypruse)" \
  '[[ $rc == 0 && $out == "typed by accessibility (GTK), read back exact" ]] && grep -qx "python3.99 a11y-text" "$log"'
mv "$abin/hypruse.real" "$abin/hypruse"
rm -f "$abin/python3.99"
: >"$log"
A11Y_REPLY='{"result":"exact","why":"","toolkit":"GTK"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  a hypruse that isn't a Python script: the helper runs as it is" '[[ $rc == 0 ]] && grep -q "^a11y-text" "$log" && ! grep -q "^python3.99" "$log"'
jq '(.[] | select(.address == "0xe1") | .focusHistoryID) = 0' "$fix/clients.json" >"$fix/clients.focused" &&
  mv "$fix/clients.focused" "$fix/clients.json"
: >"$log"
A11Y_REPLY='{"result":"exact","why":"","toolkit":"GTK"}' FB_VERDICT=go TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 "hi"
check "  the user's focus in the window itself: no accessibility text (it would land at the user's caret)" \
  '! grep -q "^a11y-text" "$log" && grep -q "deskpilot paste 0xe1" "$log"'
clients >"$fix/clients.json"
: >"$log"
FB_VERDICT=borrow FB_METHOD=paste TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 --key ctrl+t
check "  a chord is always keys" '[[ $rc == 0 ]] && grep -q "^hyprctl -- deskpilot keys 0xe1 hidden 30 10 none +29 p74 r74 -29$" "$log"'

# The receipt names another commit: reinstalled at the pin. uv failing says why.
sed -i.bak "s/$pin/0000000000000000000000000000000000000000/" "$fix/uv-tools/deskpilot/uv-receipt.toml"
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 x
check "agent: deskpilot at another commit is reinstalled at the pin" '[[ $rc == 0 ]] && grep -q "uv tool install --force deskpilot @ .*@$pin" "$log"'
UV_DIR_FAILS=1 TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 x
check "  uv tool dir failing: refused with uv's error" '[[ $rc == 1 && $err == *"permission denied"* ]]'
rm -rf "$fix/uv-tools/deskpilot"
: >"$log"
UV_FAILS=1 TAPESTRY_AGENT_WORKSPACE=3 agent_rc type 0xe1 x
check "  an install that fails is a refusal naming uv's error" '[[ $rc == 1 && $err == *"Failed to clone the repository"* ]] && ! grep -q "deskpilot keys" "$log"'
# No uv at all (only where the system has none to find): the packages to install.
if ! PATH=/usr/bin:/bin command -v uv >/dev/null 2>&1 && [[ -x /usr/bin/jq ]]; then
  mkdir -p "$fix/no-uv"
  ln -sf "$abin/hyprctl" "$abin/ss" "$fix/no-uv/"
  out=$(PATH="$fix/no-uv:/usr/bin:/bin" AGENT_FIX="$fix" OMARCHY_CANVAS_PROC="$proc" XDG_RUNTIME_DIR="$fix/run" \
    HYPRLAND_INSTANCE_SIGNATURE=test TAPESTRY_AGENT_WORKSPACE=3 "$cli" agent type 0xe1 x 2>&1) && rc=0 || rc=$?
  check "  no uv: refused, naming the packages it takes" '[[ $rc == 1 && $out == *"uv, git, gcc, make and pkgconf"* ]]'
fi

# agent hypruse: hypruse's verbs that leave the user's pointer, keyboard and focus alone, under the
# one approval of `tapestry agent`.
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse ui --window 0xe1 --name 'Save as'
check "agent hypruse: an observing verb runs hypruse with its arguments as given" \
  '[[ $rc == 0 && $out == "hypruse ran" ]] && grep -qxF "hypruse [ui] [--window] [0xe1] [--name] [Save as]" "$log"'
for args in "desktop --json" "screenshot --window 0xe1" "zoom --help" "marks" "wait_for --title x" "wait-for --title x"; do
  : >"$log"
  # shellcheck disable=SC2086
  TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse $args
  check "  hypruse $args" '[[ $rc == 0 ]] && grep -qxF "hypruse$(printf " [%s]" $args)" "$log"'
done
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse launch --background -- gimp --new 'a b'
check "agent hypruse launch --background" '[[ $rc == 0 ]] && grep -qxF "hypruse [launch] [--background] [--] [gimp] [--new] [a b]" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse launch -- gimp --background
check "  without --background (an app's own after -- doesn't count): refused, hypruse not run" \
  '[[ $rc == 1 && $err == *"launch only with --background"* ]] && ! grep -q "^hypruse" "$log"'
for args in "--workspace 1" "--workspace=1"; do
  : >"$log"
  # shellcheck disable=SC2086
  TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse launch --background $args -- gimp
  check "  launch --background $args: refused, hypruse not run" '[[ $rc == 1 && $err == *"no --workspace"* ]] && ! grep -q "^hypruse" "$log"'
done
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse launch --background -- gimp --workspace 1
check "  an app's own --workspace after --: runs" '[[ $rc == 0 ]] && grep -qxF "hypruse [launch] [--background] [--] [gimp] [--workspace] [1]" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse click_ui Save --window 0xd1 --background
check "agent hypruse click_ui --background" '[[ $rc == 0 ]] && grep -qxF "hypruse [click_ui] [Save] [--window] [0xd1] [--background]" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse click-ui --mark 4 --background
check "  click-ui --mark N --background: runs" '[[ $rc == 0 ]] && grep -qxF "hypruse [click-ui] [--mark] [4] [--background]" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse click_ui Save --window 0xd1
check "  without --background: refused, hypruse not run" '[[ $rc == 1 && $err == *"click_ui only with --background"* ]] && ! grep -q "^hypruse" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse click_ui Save --background
check "  with no --window or --mark: refused, hypruse not run" '[[ $rc == 1 && $err == *"only on a named window"* ]] && ! grep -q "^hypruse" "$log"'
for args in "pointer click" "keyboard type x" "hypr focus_window 0xe1" "use_bind x" "sequence" "clipboard" "--help" ""; do
  : >"$log"
  # shellcheck disable=SC2086
  TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse $args
  check "agent hypruse ${args:-(no verb)}: refused, naming what runs, hypruse not run" \
    '[[ $rc == 1 && $err == *"runs only desktop, ui"*"tapestry agent click|type"* ]] && ! grep -q "^hypruse" "$log"'
done
HYPRUSE_RC=4 TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse wait_for --title x
check "agent hypruse: hypruse's no result (4) is 6, not 'not started from a tapestry'" '[[ $rc == 6 && $err == *"found no result"* ]]'
for code in 1 2 3; do
  HYPRUSE_RC=$code TAPESTRY_AGENT_WORKSPACE=3 agent_rc hypruse desktop
  check "  hypruse's exit $code passes through" '[[ $rc == "$code" && $out == "hypruse ran" ]]'
done
: >"$log"
OMARCHY_CANVAS_AGENT_PID=901 agent_rc hypruse desktop
check "  away from a tapestry it refuses first (exit 4)" '[[ $rc == 4 ]] && ! grep -q "^hypruse" "$log"'
# No hypruse on PATH and none from uv (only where the system has none to find): refused, saying
# what installs it.
if ! PATH=/usr/bin:/bin command -v hypruse >/dev/null 2>&1 && [[ -x /usr/bin/jq ]]; then
  mkdir -p "$fix/no-hypruse"
  ln -sf "$abin/hyprctl" "$abin/ss" "$fix/no-hypruse/"
  out=$(PATH="$fix/no-hypruse:/usr/bin:/bin" AGENT_FIX="$fix" OMARCHY_CANVAS_PROC="$proc" XDG_RUNTIME_DIR="$fix/run" \
    HYPRLAND_INSTANCE_SIGNATURE=test TAPESTRY_AGENT_WORKSPACE=3 "$cli" agent hypruse desktop 2>&1) && rc=0 || rc=$?
  check "  no hypruse: refused, naming what installs it" '[[ $rc == 1 && $out == *"hypruse isn"*"t installed: "*"tapestry refresh"*" installs it with uv"* ]]'
fi

# Agent computer use needs Hyprland 0.57 (Omarchy 4.6). On 0.56 every verb refuses at once, exit 1,
# with the reason and the fix, before it looks for its home or reads its arguments.
old_hypr=$(hypr_version 0.56.2 v0.56.2)
refused_old() {
  [[ $rc == 1 && -z $out && $err == "tapestry: agent computer use needs Omarchy 4.6 or newer (Hyprland 0.57), and this is Hyprland 0.56.2: run \`omarchy update\`" ]] &&
    ! grep -q "hyprctl clients\|hyprctl workspaces\|tapestry-agent\|deskpilot\|^hypruse\|^uv " "$log"
}
for args in "home" "window" "open https://example.com" "cards" "place 0xe1 1 2" "present 0xe1" "stow 0xe1" "claim 0xe1" "claim --home 0xe1" "claim --pid 4242" "release 0xe1" "click 0xe1 1 1" "type 0xe1 hello" "type 0xe1 --key Return" "hypruse desktop" "hypruse pointer click" "claim"; do
  : >"$log"
  # shellcheck disable=SC2086
  HYPR_VERSION_JSON=$old_hypr TAPESTRY_AGENT_WORKSPACE=3 agent_rc $args
  check "agent $args on Hyprland 0.56: refused (exit 1) at once, nothing else run" 'refused_old'
done
: >"$log"
HYPR_VERSION_JSON=$old_hypr agent_rc frobnicate
check "  an unknown verb is still a usage error" '[[ $rc == 1 && $out == *"tapestry agent home"* ]] && ! grep -q "hyprctl version" "$log"'
hyprland_pc 0.57.2
: >"$log"
HYPR_VERSION_JSON=$old_hypr TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim 0xe1
check "  updated but not restarted (0.57 installed, 0.56 running): says to log out and back in" \
  '[[ $rc == 1 && $err == "tapestry: agent computer use needs Omarchy 4.6 or newer (Hyprland 0.57), and this session still runs Hyprland 0.56.2: log out and back in to start the updated one" ]] && ! grep -q "tapestry-agent" "$log"'
rm -f "$OMARCHY_CANVAS_HYPRLAND_PC"
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "agent home on Hyprland 0.57: works as before" '[[ $rc == 0 && $out == 5 && -z $err ]]'
: >"$log"
HYPR_VERSION_JSON=$(hypr_version 0.57.2 v0.57.2) TAPESTRY_AGENT_WORKSPACE=3 agent_rc claim 0xe1
check "  claim too" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 codex" "$log" && [[ $(grep -c "hyprctl version" "$log") == 1 ]]'
HYPR_VERSION_JSON='{"version":"","tag":"v0.57.0-34-g1a2b3c4"}' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "a git build: its tag (git describe) when the version field is empty: 0.57 works" '[[ $rc == 0 && $out == 5 ]]'
HYPR_VERSION_JSON='{"tag":"v0.56.0-12-gdeadbee"}' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  a 0.56 git build with no version field is refused" '[[ $rc == 1 && $err == *"Omarchy 4.6"*"this is Hyprland 0.56.0-12-gdeadbee"* ]]'
HYPR_VERSION_JSON='{"version":"0.58.0","tag":"unknown"}' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  a newer Hyprland works" '[[ $rc == 0 && $out == 5 ]]'
HYPR_VERSION_JSON='{"version":"1.0.0"}' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  so does a 1.0" '[[ $rc == 0 && $out == 5 ]]'
HYPR_VERSION_JSON='{"version":"unknown","tag":"unknown"}' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "a version and tag with no number: let through (fail open)" '[[ $rc == 0 && $out == 5 ]]'
HYPR_VERSION_JSON='unknown request' TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  an answer that isn't JSON: let through" '[[ $rc == 0 && $out == 5 ]]'
TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  no answer: let through" '[[ $rc == 0 && $out == 5 ]]'
HYPR_DOWN=1 HYPR_VERSION_JSON=$old_hypr TAPESTRY_AGENT_WORKSPACE=5 agent_rc home
check "  Hyprland unreachable (a sandbox): still exit 5, not told to update" '[[ $rc == 5 && $err == *"outside your sandbox"* && $err != *"Omarchy 4.6"* ]]'
unset TAPESTRY_AGENT_NAME


# --- tapestry agent attach / detach ------------------------------------------------------------
# Agents no tapestry window started. T3's server 801 runs 806 claude, which runs each command in a
# fresh shell: 807 zsh <- 808, later 809 zsh <- 810. 811 claude <- 812 bash <- 813: another session
# of that server. 700 tmux server <- 721 zsh (a pane) <- 722, and <- 723 zsh <- 724. 830: started
# by the service manager itself. 802 Codex's app server <- 803 runs the commands of Codex threads.
attach_dir="$fix/run/tapestry/agent-attach"
mkproc 806 801 claude
mkproc 807 806 zsh
mkproc 808 807 tapestry
mkproc 809 806 zsh
mkproc 810 809 tapestry
mkproc 811 801 claude
mkproc 812 811 bash
mkproc 813 812 tapestry
mkproc 721 700 zsh
mkproc 722 721 tapestry
mkproc 723 700 zsh
mkproc 724 723 tapestry
mkproc 830 50 tapestry
cp "$fix/monitors.json" "$tmp/monitors.saved"
rm -rf "$attach_dir"

OMARCHY_CANVAS_AGENT_PID=808 agent_rc home
check "agent home, not started from a tapestry: exit 4 says to run tapestry agent attach" \
  '[[ $rc == 4 && -z $out && $err == *"not started from a tapestry"* && $err == *"run \`tapestry agent attach --name NAME\` first"* ]]'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=808 agent_rc attach
check "agent attach without --name: refused, nothing recorded (a name is never made up)" \
  '[[ $rc == 1 && -z $out && $err == *"attach needs --name NAME"* && ! -e $attach_dir/806-1806 ]]'
OMARCHY_CANVAS_AGENT_PID=808 agent_rc attach --name trip
check "agent attach: the tapestry on screen and the name, as exports to eval" \
  '[[ $rc == 0 && $out == $'"'"'export TAPESTRY_AGENT_WORKSPACE=3\nexport TAPESTRY_AGENT_NAME=trip'"'"' && $err == *"attached workspace 3 (the workspace on screen)"* && $err == *"as trip"* && $err == *"tapestry agent detach"* ]]'
check "  recorded for the session's anchor, the agent (claude, pid and start time), with its name" \
  '[[ $(<"$attach_dir/806-1806") == $'"'"'workspace 3\nname trip\nanchor 806 claude'"'"' ]]'
check "  nothing asked of the plugin" '! grep -q "tapestry-agent" "$log"'
check "  the exports eval" '( eval "$out"; [[ $TAPESTRY_AGENT_WORKSPACE == 3 && $TAPESTRY_AGENT_NAME == trip ]] )'
OMARCHY_CANVAS_AGENT_PID=810 agent_rc home
check "  a later command in a fresh shell finds it without the variable" '[[ $rc == 0 && $out == 3 && -z $err ]]'
OMARCHY_CANVAS_AGENT_PID=813 agent_rc home
check "  another session of the same server doesn't" '[[ $rc == 4 && $err == *"tapestry agent attach"* ]]'
echo '[{"id":0,"focused":false,"activeWorkspace":{"id":3}},{"id":1,"focused":true,"activeWorkspace":{"id":5}}]' >"$fix/monitors.json"
OMARCHY_CANVAS_AGENT_PID=810 agent_rc attach --name trip
check "agent attach again: idempotent, the workspace kept though the screen moved on" \
  '[[ $rc == 0 && $out == *"export TAPESTRY_AGENT_WORKSPACE=3"* && $err == *"attached to workspace 3 already, as trip"* && $(ls "$attach_dir" | wc -l) == 1 ]]'
OMARCHY_CANVAS_AGENT_PID=813 TAPESTRY_AGENT_NAME=research agent_rc attach
check "agent attach: of two monitors, the focused one's tapestry; TAPESTRY_AGENT_NAME names it when --name doesn't" \
  '[[ $rc == 0 && $out == *"_WORKSPACE=5"* && $(<"$attach_dir/811-1811") == *"name research"* ]]'
cp "$tmp/monitors.saved" "$fix/monitors.json"

: >"$log"
OMARCHY_CANVAS_AGENT_PID=810 agent_rc claim 0xe1
check "agent claim, attached: under the session's name" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 trip" "$log"'
: >"$log"
TAPESTRY_AGENT_NAME=mine OMARCHY_CANVAS_AGENT_PID=810 agent_rc claim 0xe1
check "  TAPESTRY_AGENT_NAME inline wins over the session's" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 mine" "$log"'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=810 agent_rc claim --home 0xa2
check "  claim --home: named, and moved to the attached workspace" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xa2 trip" "$log" && grep -qF "workspace = \"3\", window = \"address:0xa2\"" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 OMARCHY_CANVAS_AGENT_PID=810 agent_rc claim 0xe1
check "  with the exported variable (a shell that runs on) too" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 trip" "$log"'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 OMARCHY_CANVAS_AGENT_PID=808 agent_rc claim --pid 4242
check "  claim --pid: the name and the attached workspace" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim-pid 4242 trip 3" "$log"'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=810 agent_rc type 0xe1 --key Return
check "  a key's marks carry the name" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent mark 0xe1 trip" "$log"'

OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name research --workspace 7
check "agent attach --workspace: one that isn't a tapestry: exit 4, nothing changed" \
  '[[ $rc == 4 && $err == *"workspace 7 isn'"'"'t a tapestry"* && $(<"$attach_dir/811-1811") == "workspace 5"* ]]'
: >"$log"
AGENT_CLAIMS='[{"address":"0xd1","agent":"research"},{"address":"0xd2","agent":"other"}]' \
  OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --workspace 3 --name helper.1
check "  a tapestry: the session moves there, under the name given" \
  '[[ $rc == 0 && $out == *"_WORKSPACE=3"* && $(<"$attach_dir/811-1811") == $'"'"'workspace 3\nname helper.1\nanchor 811 claude'"'"' ]]'
check "  its windows take the new name; another agent's keep theirs" \
  '[[ $err == *"renamed from research"* ]] && grep -qx "hyprctl -- tapestry-agent claim 0xd1 helper.1" "$log" && ! grep -q "claim 0xd2" "$log"'
OMARCHY_CANVAS_AGENT_PID=813 agent_rc window
check "  agent window in an attached session: no window, exit 4" '[[ $rc == 4 && -z $out && $err == *"attach"* ]]'
clients >"$fix/clients.json"
: >"$log"
BROWSER_WINDOW_PID=1000 OMARCHY_CANVAS_AGENT_PID=813 OMARCHY_CANVAS_OPEN_WAIT=15 agent_rc open -- https://example.com/x
check "  agent open in an attached session: marked and claimed under the session's name, never held" \
  '[[ $rc == 0 && $out == 0xc0 ]] && grep -q "claim-pid [0-9]* helper.1 3 force" "$log" && grep -qx "hyprctl -- tapestry-agent claim 0xc0 helper.1" "$log" && ! grep -q "hold 0xc0" "$log"'
clients >"$fix/clients.json"
OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name r --workspace x
check "  not a workspace id: refused" '[[ $rc == 1 && $err == *"x isn'"'"'t a workspace id"* ]]'
OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name -x
check "  a name that isn't letters, digits, dots, dashes and underscores: refused" '[[ $rc == 1 && $err == *"--name takes"* ]]'
OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --bogus
check "  an unknown flag: usage" '[[ $rc == 1 && $out == *"tapestry agent attach"* ]]'
TAPESTRY_AGENT_WORKSPACE=5 OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name helper.1
check "  TAPESTRY_AGENT_WORKSPACE set: that one, as if named" '[[ $rc == 0 && $out == *"_WORKSPACE=5"* ]]'

OMARCHY_CANVAS_AGENT_PID=103 agent_rc home
window_home=$out
OMARCHY_CANVAS_AGENT_PID=103 agent_rc attach --name fix-bug
check "agent attach from a tapestry window's agent: the home its window gives it, not the screen's" \
  '[[ $rc == 0 && $window_home == 5 && $out == *"_WORKSPACE=5"* && $err == *"window that started this agent"* && -f $attach_dir/102-1102 ]]'
own_window=$(sed -n 's/^window //p' "$attach_dir/102-1102")
OMARCHY_CANVAS_AGENT_PID=103 agent_rc window
check "  its own window recorded, and still its window once attached (not exit 4)" \
  '[[ $own_window == 0x* && $rc == 0 && $out == "$own_window" ]]'
: >"$log"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc claim 0xe1
check "  its claims say the window it works from, for the name tab's go-to button" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 fix-bug from $own_window" "$log"'
{ grep -v '^window ' "$attach_dir/102-1102"; echo 'window 0xdead'; } >"$tmp/record" && mv "$tmp/record" "$attach_dir/102-1102"
: >"$log"
OMARCHY_CANVAS_AGENT_PID=103 agent_rc window
check "  a recorded window that closed: none (exit 4), and claims say no window" '[[ $rc == 4 ]]'
OMARCHY_CANVAS_AGENT_PID=103 agent_rc claim 0xe1
check "  and its claims name no window" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent claim 0xe1 fix-bug" "$log"'

OMARCHY_CANVAS_AGENT_PID=722 agent_rc attach --workspace 5 --name pane
check "agent attach in a tmux pane: the pane's shell is the session, not the tmux server" \
  '[[ $rc == 0 && -f $attach_dir/721-1721 && ! -e $attach_dir/700-1700 ]]'
OMARCHY_CANVAS_AGENT_PID=722 agent_rc home
check "  its attachment wins over the window it would find" '[[ $rc == 0 && $out == 5 ]]'
OMARCHY_CANVAS_AGENT_PID=724 agent_rc home
check "  another pane of that server finds its own home, not the attachment" '[[ $rc == 0 && $out == 3 ]]'

CODEX_THREAD_ID=thread-1 OMARCHY_CANVAS_AGENT_PID=803 agent_rc attach --workspace 5 --name thread
check "agent attach under Codex's app server: per thread" '[[ $rc == 0 && -f $attach_dir/802-1802@thread-1 ]]'
CODEX_THREAD_ID=thread-1 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "  that thread finds it" '[[ $rc == 0 && $out == 5 ]]'
CODEX_THREAD_ID=thread-2 OMARCHY_CANVAS_AGENT_PID=803 agent_rc home
check "  another thread of the same server doesn't" '[[ $rc == 4 ]]'

OMARCHY_CANVAS_AGENT_PID=830 agent_rc attach --name x
check "agent attach run straight from the service manager: no session to key it on, exit 1" \
  '[[ $rc == 1 && $err == *"can'"'"'t tell which session"* && $err == *"TAPESTRY_AGENT_WORKSPACE=N"* ]]'

# PID reuse: 811 is now another process; a record for a pid that is gone.
mkproc 811 801 claude 7777
echo 'workspace 3' >"$attach_dir/4321-99"
OMARCHY_CANVAS_AGENT_PID=813 agent_rc home
check "agent home: a record of an earlier process with the anchor's pid isn't this session's" '[[ $rc == 4 ]]'
OMARCHY_CANVAS_AGENT_PID=810 agent_rc attach --name trip
check "agent attach drops the records of sessions that ended (pid gone or reused)" \
  '[[ $rc == 0 && ! -e $attach_dir/811-1811 && ! -e $attach_dir/4321-99 && -f $attach_dir/806-1806 ]]'
mkproc 811 801 claude

echo '[{"id":0,"activeWorkspace":{"id":7},"specialWorkspace":{"id":0}}]' >"$fix/monitors.json"
OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name research
check "agent attach, no tapestry on screen: the most recently focused window's tapestry" \
  '[[ $rc == 0 && $out == *"_WORKSPACE=5"* && $err == *"most recently focused window"* ]]'
echo '[{"id":3,"tiledLayout":"dwindle"},{"id":5,"tiledLayout":"scrolling"},{"id":7,"tiledLayout":"dwindle"}]' >"$fix/workspaces.json"
rm -f "$attach_dir/811-1811"
OMARCHY_CANVAS_AGENT_PID=813 agent_rc attach --name research
check "agent attach, no tapestry at all: exit 4, saying how to make one" \
  '[[ $rc == 4 && -z $out && $err == *"no tapestry to attach"* && $err == *"--workspace N"* && ! -e $attach_dir/811-1811 ]]'
OMARCHY_CANVAS_AGENT_PID=810 agent_rc home
check "agent home: an attached workspace that isn't a tapestry any more: exit 4, attach again" \
  '[[ $rc == 4 && $err == *"workspace 3, attached to this session, is gone"* && $err == *"tapestry agent attach"* ]]'
echo "$tapestries" >"$fix/workspaces.json"
cp "$tmp/monitors.saved" "$fix/monitors.json"

: >"$log"
AGENT_CLAIMS='[{"address":"0xe1","agent":"trip","age_s":1.0,"idle_s":1.0},{"address":"0xa2","agent":"other","age_s":1.0,"idle_s":1.0},{"address":"0xc1","agent":"trip","age_s":1.0,"idle_s":1.0}]' \
  OMARCHY_CANVAS_AGENT_PID=810 agent_rc detach
check "agent detach: releases every window claimed under the session's name, forgets it, prints an unset to eval" \
  '[[ $rc == 0 && $out == "unset TAPESTRY_AGENT_WORKSPACE TAPESTRY_AGENT_NAME" && $err == *"released 2"* && ! -e $attach_dir/806-1806 ]] &&
   grep -qx "hyprctl -- tapestry-agent release 0xe1" "$log" && grep -qx "hyprctl -- tapestry-agent release 0xc1" "$log" && ! grep -q "release 0xa2" "$log"'
OMARCHY_CANVAS_AGENT_PID=808 agent_rc home
check "  the session has no home after it" '[[ $rc == 4 && $err == *"tapestry agent attach"* ]]'
OMARCHY_CANVAS_AGENT_PID=808 agent_rc detach
check "  detach again: nothing to do, exit 0" '[[ $rc == 0 && $out == "unset TAPESTRY_AGENT_WORKSPACE TAPESTRY_AGENT_NAME" && $err == *"nothing to detach"* ]]'
: >"$log"
AGENT_CLAIMS='[{"address":"0xe1","agent":"fix-bug"},{"address":"0xc1","agent":"trip"}]' \
  TAPESTRY_AGENT_NAME=fix-bug OMARCHY_CANVAS_AGENT_PID=808 agent_rc detach
check "  with no attachment but TAPESTRY_AGENT_NAME: that name's windows released all the same" \
  '[[ $rc == 0 && $err == *"released 1"* ]] && grep -qx "hyprctl -- tapestry-agent release 0xe1" "$log" && ! grep -q "release 0xc1" "$log"'
OMARCHY_CANVAS_AGENT_PID=808 agent_rc attach --name trip
AGENT_REPLY="refused" AGENT_CLAIMS='[{"address":"0xe1","agent":"trip","age_s":1.0,"idle_s":1.0}]' \
  OMARCHY_CANVAS_AGENT_PID=808 agent_rc detach
check "  a release that fails: exit 1, the session forgotten all the same" '[[ $rc == 1 && $err == *"refused"* && ! -e $attach_dir/806-1806 ]]'
OMARCHY_CANVAS_AGENT_PID=808 agent_rc detach extra
check "  detach takes no arguments" '[[ $rc == 1 ]]'
HYPR_DOWN=1 OMARCHY_CANVAS_AGENT_PID=808 agent_rc attach
check "agent attach sandboxed: exit 5" '[[ $rc == 5 && $err == *"outside your sandbox"* ]]'
HYPR_DOWN=1 OMARCHY_CANVAS_AGENT_PID=808 agent_rc detach
check "agent detach sandboxed: exit 5" '[[ $rc == 5 ]]'
for args in attach detach; do
  : >"$log"
  HYPR_VERSION_JSON=$old_hypr OMARCHY_CANVAS_AGENT_PID=808 agent_rc $args
  check "agent $args on Hyprland 0.56: refused (exit 1) at once" 'refused_old'
done
rm -rf "$attach_dir"

# Window groups: `agent group create|move|rename|close|list` and `place gN X Y`, each one
# `hyprctl tapestry-agent group-*` request with the home put in. The fake's tapestry-status lists
# workspace 3's groups from groups.json; its group-create adds one there.
clients >"$fix/clients.json"
groups_file="$fix/groups.json"
gr() { TAPESTRY_AGENT_WORKSPACE=3 agent_rc group "$@"; }
rm -f "$groups_file"
: >"$log"
gr create Flights 0xE1 0xc1
check "agent group create: one request, the home put in, the items comma-joined, the title last" \
  '[[ $rc == 0 && $out == g1 ]] && grep -qx "hyprctl -- tapestry-agent group-create 3 0xe1,0xc1 Flights" "$log"'
check "  the title looked up first, in tapestry-status" 'grep -qx "hyprctl -j tapestry-status" "$log" && before "tapestry-status" "group-create"'
: >"$log"
gr create "  flights " 0xa1 --json
check "  a title a group has already (any case, spaces around it dropped): the items join it, no second group" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g1 0xa1" "$log" && ! grep -q group-create "$log" &&
    jq -e ".id == \"g1\" and .title == \"Flights\" and .parent == \"top\" and .x == 100 and (has(\"members\") | not)" <<<"$out" >/dev/null'
: >"$log"
gr create "Trip to New York" g1 0xc1 --json
check "  a title of several words is the rest of the request, a group id an item; --json: the new group" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-create 3 g1,0xc1 Trip to New York" "$log" &&
    jq -e ".id == \"g2\" and .title == \"Trip to New York\" and .w == 1180" <<<"$out" >/dev/null'
gr create Flights
check "  a title and no items: usage" '[[ $rc == 1 ]]'
: >"$log"
gr create Hotels 0xa2
check "  a window on another workspace: refused, nothing asked" '[[ $rc == 1 && $err == *"0xa2 is on workspace 5, not your home 3"* ]] && ! grep -q group-create "$log"'
gr list
check "agent group list: ID PARENT X Y W H TITLE per group" \
  '[[ $rc == 0 && $out == $'"'"'g1 top 100 200 1180 740 Flights\ng2 top 100 200 1180 740 Trip to New York'"'"' ]]'
gr list --json
check "  --json: tapestry-status's entries, members included" '[[ $rc == 0 ]] && jq -e "length == 2 and .[0].members == [\"0xe1\", \"0xc1\"]" <<<"$out" >/dev/null'
gr list --all
check "  anything else: usage" '[[ $rc == 1 ]]'

# The resolver: a group id as given, else the one group with that title (any case, whole).
echo '[{"id":"g1","title":"Flights","parent":"top","members":[],"x":0,"y":0,"w":900,"h":600},
  {"id":"g2","title":"flights","parent":"top","members":[],"x":1000,"y":0,"w":900,"h":600},
  {"id":"g3","title":"Hotels","parent":"top","members":["0xe1"],"x":2000,"y":0,"w":900,"h":600},
  {"id":"g4","title":"Hotels near the park","parent":"g3","members":[],"x":0,"y":0,"w":900,"h":600}]' >"$groups_file"
: >"$log"
gr move hotels 0xc1
check "agent group move: a title names its group, whatever its case" '[[ $rc == 0 && $out == g3 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g3 0xc1" "$log"'
: >"$log"
gr move Hotel 0xc1
check "  only a whole title: none matches, exit 1, nothing asked" \
  '[[ $rc == 1 && $err == *"no window group titled \"Hotel\" on workspace 3"* ]] && ! grep -q group-move "$log"'
gr move FLIGHTS 0xc1
check "  a title two groups have: exit 1, listing their ids, nothing asked" \
  '[[ $rc == 1 && $err == *"several window groups on workspace 3 are titled \"FLIGHTS\": g1, g2"* ]] && ! grep -q group-move "$log"'
: >"$log"
gr move g2 0xc1
check "  a group id as given, tapestry-status not read" '[[ $rc == 0 && $out == g2 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g2 0xc1" "$log" && ! grep -q tapestry-status "$log"'
: >"$log"
gr move hotels g4 g1
check "  groups nest: group ids as items" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g3 g4,g1" "$log"'
: >"$log"
gr move top g4 0xc1
check "  top: out to the top level" '[[ $rc == 0 && $out == top ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 top g4,0xc1" "$log"'
AGENT_REPLY="would nest a group in itself" gr move g4 g3
check "  the plugin's refusal: exit 1 with its reason" '[[ $rc == 1 && $err == *"group-move: would nest a group in itself"* ]]'
gr move g3
check "  no items: usage" '[[ $rc == 1 ]]'
: >"$log"
gr rename hotels "Hotels by the park"
check "agent group rename: the new title is the rest of the request" '[[ $rc == 0 && $out == g3 ]] && grep -qx "hyprctl -- tapestry-agent group-rename 3 g3 Hotels by the park" "$log"'
: >"$log"
gr rename g3 "Bars -- late"
check "  a title with -- as a word: refused (hyprctl would drop it), nothing asked" '[[ $rc == 1 && $err == *"can'"'"'t have -- as a word"* ]] && ! grep -q group-rename "$log"'
gr rename g3 "   "
check "  an empty title: refused" '[[ $rc == 1 && $err == *"can'"'"'t be empty"* ]]'
gr rename g3 "$(printf 'x%.0s' {1..65})"
check "  65 characters: refused" '[[ $rc == 1 && $err == *"64 characters at most"* && $err == *"has 65"* ]]'
: >"$log"
gr rename g3 "$(printf 'é%.0s' {1..64})"
check "  64 characters of two bytes each: taken" '[[ $rc == 0 ]] && grep -q "group-rename 3 g3 éé" "$log"'
gr rename g3 $'two\nlines'
check "  a line break: refused" '[[ $rc == 1 && $err == *"one line of text"* ]]'
gr rename g3 $'caf\xe9'
check "  bytes that aren't UTF-8: refused" '[[ $rc == 1 && $err == *"is UTF-8 text"* ]]'
gr rename g3 G7
check "  a title that reads as a group id: refused" '[[ $rc == 1 && $err == *"would read as a group id or the top level"* ]]'
: >"$log"
CLOSE_REPLY='{"closing":["0xe1","0xc1"]}' gr close hotels
check "agent group close: each window it closes, one per line" \
  '[[ $rc == 0 && $out == $'"'"'0xe1\n0xc1'"'"' ]] && grep -qx "hyprctl -- tapestry-agent group-close 3 g3" "$log"'
CLOSE_REPLY='{"closing":["0xe1","0xc1"]}' gr close --json g3
check "  --json: the plugin's answer" '[[ $rc == 0 ]] && jq -e ".closing == [\"0xe1\", \"0xc1\"]" <<<"$out" >/dev/null'
CLOSE_REPLY='in the working set: 0xe1' gr close g3
check "  a group holding a working-set window: refused, exit 1, saying which" '[[ $rc == 1 && $err == *"group-close: in the working set: 0xe1"* ]]'
gr close
check "  no group: usage" '[[ $rc == 1 ]]'
gr frobnicate g3
check "agent group with another sub-verb: usage" '[[ $rc == 1 ]]'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place g3 -2000 150.5
check "agent place gN X Y: the group's card, the home put in; prints where it went" \
  '[[ $rc == 0 && $out == "-2000 150.5" ]] && grep -qx "hyprctl -- tapestry-agent place 3 g3 -2000 150.5" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc place g3 10 20 --json
check "  --json: the group" '[[ $rc == 0 ]] && jq -e ".id == \"g3\" and .x == 10" <<<"$out" >/dev/null'
PLACE_REPLY="no such group" TAPESTRY_AGENT_WORKSPACE=3 agent_rc place g9 10 20
check "  a group the home doesn't have: exit 1, the plugin's reason" '[[ $rc == 1 && $err == *"no such group"* ]]'

# Two creates of one title at once (an agent's parallel calls): the second waits for the first's
# group and joins it, so a title stays one group.
if command -v flock >/dev/null 2>&1; then
  rm -f "$groups_file"
  : >"$log"
  TAPESTRY_AGENT_WORKSPACE=3 GROUP_CREATE_DELAY=1 agent group create Bars 0xe1 >"$tmp/create-1" 2>&1 &
  p1=$!
  TAPESTRY_AGENT_WORKSPACE=3 GROUP_CREATE_DELAY=1 agent group create bars 0xc1 >"$tmp/create-2" 2>&1 &
  p2=$!
  wait "$p1" "$p2"
  check "two creates of one title at once: one group, the other joins it" \
    '[[ $(jq length "$groups_file") == 1 && $(grep -c "group-create" "$log") == 1 && $(grep -c "group-move 3 g1 " "$log") == 1 ]]'
fi
rm -f "$groups_file"

# place --map [--group G] / --working [--beside ADDR], and close: windows of the home between map
# mode, window groups and the working set.
win() { # win ADDR [shown]: a window of the home in hyprctl's clients, Map-only (hidden) unless shown
  jq --arg a "$1" --argjson h "$([[ ${2:-} == shown ]] && echo false || echo true)" '. + [{address: $a, mapped: true, hidden: $h,
    at: [0, 0], size: [800, 600], workspace: {id: 3, name: "3"}, class: "chromium", title: "Review", pid: 4321,
    xwayland: false, focusHistoryID: -1}]' "$fix/clients.json" >"$fix/clients.new" && mv "$fix/clients.new" "$fix/clients.json"
}
pl() { TAPESTRY_AGENT_WORKSPACE=3 agent_rc place "$@"; }
clients >"$fix/clients.json"
win 0xc101
win 0xc110 shown
rm -f "$groups_file"
: >"$log"
pl 0xc101 --map --group Shows
check "agent place --map --group: a Map-only window into a new group of that title; prints its address and nothing else" \
  '[[ $rc == 0 && $out == 0xc101 && -z $err ]] && grep -qx "hyprctl -- tapestry-agent group-create 3 0xc101 Shows" "$log" && ! grep -q "tapestry-agent stow\|tapestry-agent present" "$log"'
: >"$log"
pl 0xc101 --map --group " shows"
check "  the title again (any case): into that group" '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent group-move 3 g1 0xc101" "$log" && ! grep -q group-create "$log"'
: >"$log"
CARDS_REPLY='[{"address":"0xc110","state":"map","window_group":"g1","x":0,"y":0,"w":10,"h":10}]' pl 0xc110 --map --group g1 --json
check "  a window in the working set: stowed first, then into the group; --json: its card" \
  '[[ $rc == 0 && $(jq -r .window_group <<<"$out") == g1 ]] && before "tapestry-agent stow 0xc110" "group-move 3 g1 0xc110"'
echo '[{"id":"g1","title":"Shows","parent":"top","members":[],"x":0,"y":0,"w":900,"h":600},{"id":"g2","title":"shows","parent":"top","members":[],"x":0,"y":0,"w":900,"h":600}]' >"$groups_file"
: >"$log"
pl 0xc110 --map --group Shows
check "  a title two groups have: refused before the window moves" '[[ $rc == 1 && $err == *"g1, g2"* ]] && ! grep -q "tapestry-agent stow\|group-" "$log"'
rm -f "$groups_file"
: >"$log"
pl 0xc110 --map
check "  --map: a window in the working set goes to the Map (stow)" '[[ $rc == 0 && $out == 0xc110 ]] && grep -qx "hyprctl -- tapestry-agent stow 0xc110" "$log" && ! grep -q "group-" "$log"'
: >"$log"
pl 0xc101 --working
check "agent place --working: into the working set (as present)" '[[ $rc == 0 && $out == 0xc101 ]] && grep -q "^hyprctl -- tapestry-agent present 0xc101" "$log"'
pl 0xc101 --working --group Shows
check "  --working with --group: refused" '[[ $rc == 1 && $err == *"--group puts a window in a window group"* ]]'
pl 0xc101 --map --beside 0xc110
check "  --map with --beside: refused" '[[ $rc == 1 && $err == *"--beside places a window in the working set"* ]]'
pl 0xc101 --map 10 20
check "  a mode with X Y: usage" '[[ $rc == 1 ]]'
pl 0xc101
check "  neither a mode nor X Y: usage" '[[ $rc == 1 ]]'
pl 0xbeef --map
check "  a window that isn't there: refused" '[[ $rc == 1 && $err == *"no window 0xbeef"* ]]'
: >"$log"
TAPESTRY_AGENT_WORKSPACE=3 agent_rc close 0xc101 0xC110
check "agent close: each window closed, its address printed" \
  '[[ $rc == 0 && $out == $'"'"'0xc101\n0xc110'"'"' ]] && grep -qF "hyprctl -- dispatch hl.dsp.window.close({ window = \"address:0xc101\" })" "$log" && grep -qF "address:0xc110" "$log"'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc close 0xbeef
check "  a window that isn't on the home: refused, nothing closed" '[[ $rc == 1 && $err == *"no window 0xbeef"* ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc close
check "  nothing to close: usage" '[[ $rc == 1 ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc option --group bars https://example.com/x
check "agent option is gone: usage" '[[ $rc == 1 ]]'
TAPESTRY_AGENT_WORKSPACE=3 agent_rc arrange
check "agent arrange is gone (window groups replace its clusters): usage" '[[ $rc == 1 ]]'
clients >"$fix/clients.json"

# The skills name only real CLI: every `tapestry agent VERB` (and `tapestry agent hypruse VERB`) a
# SKILL.md shows, in a code block or an inline code span, is one cmd_agent (agent_hypruse)
# dispatches and the usage text lists, and every --flag shown with it (before a bare --) is in that
# verb's usage entry (for hypruse's verbs, in agent_hypruse, which checks them). `group`'s
# sub-verbs likewise: each one agent_group dispatches and the usage text lists, its flags in that
# sub-verb's own entry. Verbs another
# change is still adding are named in skill_pending: skipped with a note while bin/tapestry lacks
# them, checked in full (flags too) once it has them. A skill leaves draft with skill_pending empty.
skill_pending=""
# fn_body NAME: the body of bin/tapestry's function NAME.
fn_body() { awk -v f="$1() {" '$0 == f { on = 1; next } on && /^}/ { exit } on' "$cli"; }
# case_words: the words of the case patterns in a function body (`home | claim)` -> home claim).
case_words() { grep -E '^[[:space:]]+[a-z_| -]+\)' | sed -E 's/\).*//; s/\|/ /g' | tr -s ' \t' '\n' | grep -v '^$' || true; }
# The usage text's agent entries: each `#   tapestry agent ...` line with its continuation lines.
agent_usage=$(awk '/^#   tapestry / { on = /^#   tapestry agent / } on' "$cli")
agent_verbs=" $(fn_body cmd_agent | case_words | tr '\n' ' ') "
hypruse_verbs=" $(fn_body agent_hypruse | case_words | tr '\n' ' ') "
hypruse_flags=$(fn_body agent_hypruse | grep -oE -- '--[a-z][a-z0-9-]*' | sort -u)
group_subs=" $(fn_body agent_group | case_words | tr '\n' ' ') "
# usage_flags VERB [SUB]: the --flags in the usage entries that show VERB as a tapestry agent verb
# (the first word of the entry, or of a ` | ` alternative in it), with its continuation lines; with
# SUB, only the entries that show SUB as VERB's sub-verb (the word after it).
usage_flags() {
  awk -v v="$1" -v s="${2:-}" '
    /^#   tapestry agent / {
      keep = 0; entry = $0; sub(/^#   tapestry agent /, "", entry)
      n = split(entry, alt, / [|] /)
      for (i = 1; i <= n; i++) { split(alt[i], w, " "); if (w[1] == v && (s == "" || w[2] == s)) keep = 1 }
    }
    keep' <<<"$agent_usage" | grep -oE -- '--[a-z][a-z0-9-]*' | sort -u || true
}
# skill_commands FILE: each `tapestry agent ...` the file shows, one per line: from code blocks
# (less a trailing # comment) and from inline code spans elsewhere.
skill_commands() {
  awk '
    /^```/ { fence = !fence; next }
    fence { sub(/[[:space:]]#.*/, ""); if ((i = index($0, "tapestry agent")) > 0) print substr($0, i); next }
    { line = $0
      while (match(line, /`[^`]*`/)) {
        span = substr(line, RSTART + 1, RLENGTH - 2); line = substr(line, RSTART + RLENGTH)
        if ((i = index(span, "tapestry agent")) > 0) print substr(span, i)
      } }' "$1"
}
lint_err=""
lint_notes=""
lint_seen=0
for skill_md in "$root"/agents/skills/*/SKILL.md; do
  skill_name=$(basename "$(dirname "$skill_md")")
  while IFS= read -r cmd; do
    read -r -a words <<<"$cmd"
    verb_field=${words[2]:-}
    verb_field=${verb_field%%[^a-z_|-]*} # `eval "$(tapestry agent attach)"`: the verb ends at `)`
    [[ $verb_field =~ ^[a-z] ]] || continue # `tapestry agent` alone, or a placeholder (VERB)
    flags=$(sed -E 's/ -- .*//; s/ --$//' <<<"$cmd" | grep -oE -- '--[a-z][a-z0-9-]*' | sort -u || true)
    IFS='|' read -r -a verbs <<<"$verb_field"
    for verb in "${verbs[@]}"; do
      lint_seen=$((lint_seen + 1))
      if [[ $agent_verbs != *" $verb "* ]] || ! grep -qE "^#   tapestry agent (.*[ |])?$verb([ |]|$)" <<<"$agent_usage"; then
        if [[ $skill_pending == *" $verb "* ]]; then
          [[ $lint_notes == *" $verb "* ]] || lint_notes+=" $verb "
        else
          lint_err+="$skill_name: tapestry agent $verb isn't a verb bin/tapestry dispatches and lists; "
        fi
        continue
      fi
      if [[ $verb == hypruse ]]; then
        sub=${words[3]:-}
        [[ $sub =~ ^[a-z] ]] || continue
        IFS='|' read -r -a subs <<<"$sub"
        for sub in "${subs[@]}"; do
          [[ $hypruse_verbs == *" $sub "* ]] || lint_err+="$skill_name: tapestry agent hypruse $sub isn't allowed by agent_hypruse; "
        done
        for flag in $flags; do
          grep -qxF -- "$flag" <<<"$hypruse_flags" || lint_err+="$skill_name: tapestry agent hypruse ... $flag isn't checked by agent_hypruse; "
        done
      elif [[ $verb == group && ${words[3]:-} =~ ^[a-z] ]]; then
        IFS='|' read -r -a subs <<<"${words[3]}"
        for sub in "${subs[@]}"; do
          if [[ $group_subs != *" $sub "* ]] || ! grep -qE "^#   tapestry agent group $sub( |$)" <<<"$agent_usage"; then
            lint_err+="$skill_name: tapestry agent group $sub isn't a sub-verb agent_group dispatches and the usage lists; "
            continue
          fi
          for flag in $flags; do
            grep -qxF -- "$flag" <<<"$(usage_flags group "$sub")" || lint_err+="$skill_name: tapestry agent group $sub $flag isn't in its usage; "
          done
        done
      else
        for flag in $flags; do
          grep -qxF -- "$flag" <<<"$(usage_flags "$verb")" || lint_err+="$skill_name: tapestry agent $verb $flag isn't in $verb's usage; "
        done
      fi
    done
  done < <(skill_commands "$skill_md")
done
check "the skills show only tapestry agent verbs and flags bin/tapestry has" '[[ $lint_seen -gt 10 && -z $lint_err ]] || { echo "  $lint_err" >&2; false; }'
[[ -z $lint_notes ]] || echo "note: verbs the skills use that bin/tapestry doesn't have yet (skill_pending):$lint_notes"
# The lint finds what it should: a made-up verb and a made-up flag.
printf '```bash\ntapestry agent frobnicate ADDR\ntapestry agent click ADDR 1 2 --twice\n```\n' >"$tmp/bad-skill.md"
bad_cmds=$(skill_commands "$tmp/bad-skill.md")
check "  (the lint's extraction sees both lines of a bad skill)" '[[ $(grep -c . <<<"$bad_cmds") == 2 && $agent_verbs != *" frobnicate "* ]] && ! usage_flags click | grep -qx -- --twice && usage_flags click | grep -qx -- --button'
check "  (group's sub-verbs: the real ones only, each with its own flags)" \
  '[[ $group_subs == *" create "* && $group_subs == *" list "* && $group_subs != *" frobnicate "* ]] &&
    usage_flags group create | grep -qx -- --json && ! usage_flags group move | grep -qx -- --json && ! usage_flags close | grep -qx -- --json'

# tapestry-present states its limits in words an agent can't miss.
# tapestry link: web links go to the user's own browser window, never an agent's. A HOME of its
# own, with Google Chrome as the default browser behind Omarchy's omarchy-browser.desktop, and no
# system data dirs (none of the build machine's desktop files). omarchy-cmd-default-browser
# behaves like Omarchy's: the first installed http handler in hyprland-mimeapps.list, then
# mimeapps.list, that isn't omarchy-browser.desktop. The agent hyprctl stub above answers from
# $lfix: clients.json, active.json, and $AGENT_CLAIMS as the plugin's claims.
lfix="$tmp/link" lhome="$tmp/link/home" lbin="$tmp/link/bin"
lapps="$lhome/.local/share/applications"
lentry="$lapps/omarchy-browser.desktop"
lsaved="$lhome/.local/state/tapestry/link-exec"
mkdir -p "$lapps" "$lbin" "$lfix/share" "$lhome/.config"
printf '[Desktop Entry]\nName=Google Chrome\nExec=google-chrome-stable %%U\nStartupWMClass=google-chrome\n' >"$lapps/google-chrome.desktop"
printf '[Desktop Entry]\nName=Firefox\nExec=firefox %%u\n' >"$lapps/firefox.desktop"
printf '%s\n' '[Desktop Entry]' 'Version=1.0' 'Name=Browser' 'Exec=omarchy-launch-browser %U' 'Type=Application' \
  'MimeType=x-scheme-handler/http;x-scheme-handler/https;' '' '[Desktop Action new]' 'Exec=omarchy-launch-browser --new' >"$tmp/link-entry.orig"
cp "$tmp/link-entry.orig" "$lentry"
printf '%s\n' '[Default Applications]' 'x-scheme-handler/http=omarchy-browser.desktop' 'x-scheme-handler/https=omarchy-browser.desktop' \
  >"$lhome/.config/hyprland-mimeapps.list"
printf '%s\n' '[Default Applications]' 'x-scheme-handler/http=google-chrome.desktop' >"$lhome/.config/mimeapps.list"
# The browsers and Omarchy's launcher log each argument in brackets, and the launcher whether
# TAPESTRY_LINK was set.
for cmd in google-chrome-stable firefox omarchy-launch-browser; do
  {
    echo '#!/usr/bin/env bash'
    echo "line=$cmd"
    echo 'for arg; do line+=" [$arg]"; done'
    [[ $cmd != omarchy-launch-browser ]] || echo 'line+=" link=${TAPESTRY_LINK-}"'
    echo 'echo "$line" >>"$CALLS"'
  } >"$lbin/$cmd"
done
cat >"$lbin/omarchy-cmd-default-browser" <<'EOF2'
#!/usr/bin/env bash
installed() {
  local f="${XDG_DATA_HOME:-$HOME/.local/share}/applications/$1" cmd
  [[ -f $f ]] || return 1
  cmd=$(sed -n 's/^Exec=\([^ ]*\).*/\1/p' "$f" | head -n 1)
  [[ -n $cmd ]] && command -v "$cmd" >/dev/null
}
for list in "$HOME/.config/hyprland-mimeapps.list" "$HOME/.config/mimeapps.list"; do
  [[ -f $list ]] || continue
  IFS=';' read -ra entries <<<"$(sed -n 's/^x-scheme-handler\/http=//p' "$list" | head -n 1)"
  for entry in "${entries[@]}"; do
    if [[ -n $entry && $entry != omarchy-browser.desktop ]] && installed "$entry"; then echo "$entry"; exit 0; fi
  done
done
exit 1
EOF2
chmod +x "$lbin"/*
# link_rc ARGS...: tapestry link in that HOME, with $out, $err and $rc, and a fresh log.
link_rc() {
  : >"$log"
  out=$(HOME="$lhome" XDG_DATA_HOME="" XDG_DATA_DIRS="$lfix/share" XDG_CURRENT_DESKTOP=Hyprland PATH="$lbin:$abin:$PATH" \
    AGENT_FIX="$lfix" HYPRLAND_INSTANCE_SIGNATURE="${SIG-test}" "$cli" link "$@" 2>"$tmp/link-err") && rc=0 || rc=$?
  err=$(<"$tmp/link-err")
}
lclient() { # lclient ADDRESS PID CLASS FOCUS [HIDDEN]
  printf '{"address":"%s","mapped":true,"hidden":%s,"class":"%s","pid":%s,"focusHistoryID":%s}' "$1" "${5:-false}" "$3" "$2" "$4"
}
lclients() { local IFS=,; echo "[$*]" >"$lfix/clients.json"; }
mtimes() { find "$@" -printf '%T@\n' 2>/dev/null; }
link_rc --register
check "link --register: Omarchy's browser entry runs tapestry link; nothing else in it changes" \
  '[[ $rc == 0 ]] && diff <(sed "0,/^Exec=.*/s//Exec=tapestry link %U/" "$tmp/link-entry.orig") "$lentry" >/dev/null'
check "  its own command is saved" '[[ $(<"$lsaved") == "omarchy-launch-browser %U" ]]'
check "  no mimeapps list is touched, so Omarchy still finds the browser" \
  'grep -qx "x-scheme-handler/http=omarchy-browser.desktop" "$lhome/.config/hyprland-mimeapps.list" && [[ $(HOME="$lhome" XDG_DATA_HOME="" PATH="$lbin:$PATH" omarchy-cmd-default-browser) == google-chrome.desktop ]]'
before_mtimes=$(mtimes "$lentry" "$lsaved")
link_rc --register
link_rc --register
check "  registering again (refresh) writes nothing, and never saves tapestry's own command" \
  '[[ $(mtimes "$lentry" "$lsaved") == "$before_mtimes" && $(<"$lsaved") == "omarchy-launch-browser %U" ]]'
sed 's/^Exec=omarchy-launch-browser %U$/Exec=omarchy-launch-browser --flag x %U/' "$tmp/link-entry.orig" >"$tmp/link-entry.args"
cp "$tmp/link-entry.args" "$lentry"
link_rc --register
check "  an entry an Omarchy migration copied over since: taken back, its command (with its arguments) saved" \
  'grep -qx "Exec=tapestry link %U" "$lentry" && [[ $(<"$lsaved") == "omarchy-launch-browser --flag x %U" ]]'
link_rc --unregister
check "link --unregister: the entry exactly as it was, and the saved command gone" \
  '[[ $rc == 0 ]] && cmp -s "$lentry" "$tmp/link-entry.args" && [[ ! -e $lsaved ]]'
link_rc --register
cp "$tmp/link-entry.orig" "$lentry"
link_rc --unregister
check "  an entry Omarchy wrote over since is left as it is" '[[ $rc == 0 ]] && cmp -s "$lentry" "$tmp/link-entry.orig" && [[ ! -e $lsaved ]]'
link_rc --register

# The user's Chrome window 0xb0, the agent's 0xa0 (claimed, focused since), a terminal 0xc0 focused.
lclients "$(lclient 0xa0 1500 google-chrome 1)" "$(lclient 0xb0 1500 google-chrome 3)" "$(lclient 0xc0 600 kitty 0)"
echo '{"address":"0xc0"}' >"$lfix/active.json"
AGENT_CLAIMS='[{"address":"0xa0"}]' link_rc https://example.com/a
check "link URL: the user's own browser window focused, then the link handed to Omarchy's launcher" \
  '[[ $rc == 0 ]] && grep -qF "hyprctl dispatch hl.dsp.focus({ window = \"address:0xb0\" })" "$log" && grep -qx "omarchy-launch-browser \[https://example.com/a\] link=1" "$log" && before "address:0xb0" "omarchy-launch-browser"'
check "  the agent's window, focused more recently, is never touched" '! grep -q 0xa0 "$log"'
echo '{"address":"0xb0"}' >"$lfix/active.json"
AGENT_CLAIMS='[{"address":"0xa0"}]' link_rc https://example.com/b
check "  already focused (an agent may have typed into its window since): refocused, then delivered" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent refocus 0xb0" "$log" && ! grep -q "hl.dsp.focus" "$log" && before "tapestry-agent refocus 0xb0" "omarchy-launch-browser [https://example.com/b]"'
echo '{"address":"0xc0"}' >"$lfix/active.json"
AGENT_CLAIMS='[{"address":"0xa0"}]' link_rc https://example.com/one https://example.com/two
check "  two links: the window chosen once, then both delivered together" \
  '[[ $rc == 0 && $(grep -c "hl.dsp.focus" "$log") == 1 ]] && grep -qx "omarchy-launch-browser \[https://example.com/one\] \[https://example.com/two\] link=1" "$log"'
echo '{"address":"0xc0"}' >"$lfix/active.json"
link_rc 'https://example.com/a b%20c?q=%U'
check "  a URL with spaces and % arrives as it was" '[[ $rc == 0 ]] && grep -qxF "omarchy-launch-browser [https://example.com/a b%20c?q=%U] link=1" "$log"'
echo '{"address":"0xc0"}' >"$lfix/active.json"
AGENT_CLAIMS='unknown request' link_rc https://example.com/noplugin
check "  tapestry-status not answering JSON (no plugin): still focused and delivered" \
  '[[ $rc == 0 ]] && grep -qF "address:0xa0" "$log" && grep -qx "omarchy-launch-browser \[https://example.com/noplugin\] link=1" "$log"'
link_rc
check "  no URL: the browser opens, as from Omarchy's entry; no window chosen" \
  '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser link=1" "$log" && ! grep -q "^hyprctl" "$log"'
TAPESTRY_LINK=1 link_rc https://example.com/loop
check "  TAPESTRY_LINK set (a delivery that came back): straight to the browser, no window chosen" \
  '[[ $rc == 0 ]] && grep -qx "google-chrome-stable \[https://example.com/loop\]" "$log" && ! grep -q "^hyprctl\|^omarchy-launch-browser" "$log"'
lclients "$(lclient 0xb1 1500 google-chrome 1 true)" "$(lclient 0xb2 1500 google-chrome 4)" "$(lclient 0xc0 600 kitty 0)"
echo '{"address":"0xc0"}' >"$lfix/active.json"
link_rc https://example.com/c
check "  a visible window of the user's before one hidden in the Map" \
  '[[ $rc == 0 ]] && grep -qF "address:0xb2" "$log" && ! grep -q 0xb1 "$log" && grep -qx "omarchy-launch-browser \[https://example.com/c\] link=1" "$log"'
lclients "$(lclient 0xb3 1500 google-chrome -1)" "$(lclient 0xb4 1500 google-chrome 5)" "$(lclient 0xc0 600 kitty 0)"
echo '{"address":"0xc0"}' >"$lfix/active.json"
link_rc https://example.com/never
check "  a window never focused (focusHistoryID -1) after one focused long ago" '[[ $rc == 0 ]] && grep -qF "address:0xb4" "$log" && ! grep -q 0xb3 "$log"'
lclients "$(lclient 0xd0 1500 chrome-example.com__-Default 1)" "$(lclient 0xc0 600 kitty 0)"
link_rc https://example.com/app
check "  a Chrome app window (--app) is never picked" \
  '[[ $rc == 0 ]] && ! grep -q "0xd0\|tapestry-agent" "$log" && grep -qx "omarchy-launch-browser \[https://example.com/app\] link=1" "$log"'
lclients "$(lclient 0xa0 1500 google-chrome 1)" "$(lclient 0xc0 600 kitty 0)"
AGENT_CLAIMS='[{"address":"0xa0"}]' link_rc https://example.com/d
for _ in $(seq 30); do grep -q "^google-chrome-stable" "$log" && break; sleep 0.1; done
check "  only the agent's windows: the plugin told the next window is the user's, then a new window, detached" \
  '[[ $rc == 0 ]] && grep -qx "hyprctl -- tapestry-agent user-pid 1500" "$log" && grep -qx "setsid -f google-chrome-stable --new-window https://example.com/d" "$log" && grep -qx "google-chrome-stable \[--new-window\] \[https://example.com/d\]" "$log" && before "user-pid 1500" "setsid -f" && ! grep -q "^omarchy-launch-browser" "$log"'
lclients "$(lclient 0xc0 600 kitty 0)"
link_rc https://example.com/e
check "  no browser window: straight to Omarchy's launcher" \
  '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser \[https://example.com/e\] link=1" "$log" && ! grep -q "hl.dsp.focus\|tapestry-agent" "$log"'
SIG="" link_rc https://example.com/f
check "  outside Hyprland: straight to Omarchy's launcher" '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser \[https://example.com/f\] link=1" "$log" && ! grep -q "^hyprctl" "$log"'
printf '%s\n' '[Default Applications]' 'x-scheme-handler/http=firefox.desktop' >"$lhome/.config/mimeapps.list"
lclients "$(lclient 0xf0 1700 firefox 2)" "$(lclient 0xc0 600 kitty 0)"
link_rc https://example.com/ff
check "  a browser whose entry names no StartupWMClass (Firefox): its windows found by the command's name" \
  '[[ $rc == 0 ]] && grep -qF "address:0xf0" "$log" && grep -qx "omarchy-launch-browser \[https://example.com/ff\] link=1" "$log"'
printf '%s\n' '[Default Applications]' 'x-scheme-handler/http=google-chrome.desktop' >"$lhome/.config/mimeapps.list"
lclients "$(lclient 0xc0 600 kitty 0)"
saved_before=$(<"$lsaved")
printf 'omarchy-launch-browser --one %%u\n' >"$lsaved"
link_rc https://example.com/u1 https://example.com/u2
for _ in $(seq 30); do grep -q "u1" "$log" && break; sleep 0.1; done
check "  a saved command taking one URL (%u), given two: run once for each" \
  '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser \[--one\] \[https://example.com/u1\] link=1" "$log" && grep -qx "omarchy-launch-browser \[--one\] \[https://example.com/u2\] link=1" "$log"'
printf '/usr/bin/tapestry link %%U\n' >"$lsaved"
link_rc https://example.com/self
check "  a saved command that is tapestry's own: Omarchy's launcher instead" \
  '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser \[https://example.com/self\] link=1" "$log"'
printf '%s\n' "$saved_before" >"$lsaved"
sed -i 's|^Exec=tapestry link %U$|Exec=/usr/bin/tapestry link %u|' "$lentry"
before_mtimes=$(mtimes "$lentry" "$lsaved")
link_rc --register
check "  tapestry's Exec by another path or field code (/usr/bin/tapestry link %u) is still tapestry's: nothing written" \
  '[[ $rc == 0 && $(mtimes "$lentry" "$lsaved") == "$before_mtimes" && $(<"$lsaved") == "$saved_before" ]]'
link_rc --unregister
check "  and --unregister gives the entry its own command back" '[[ $rc == 0 ]] && cmp -s "$lentry" "$tmp/link-entry.orig" && [[ ! -e $lsaved ]]'
mv "$lentry" "$tmp/link-entry.real"
ln -s "$tmp/link-entry.real" "$lentry"
cp "$tmp/link-entry.orig" "$tmp/link-entry.real"
link_rc --register
check "  an entry that is a link stays one, and its file runs tapestry link" '[[ -L $lentry ]] && grep -qx "Exec=tapestry link %U" "$tmp/link-entry.real"'
link_rc --unregister
check "  and gets its own command back through the link" '[[ -L $lentry ]] && cmp -s "$tmp/link-entry.real" "$tmp/link-entry.orig"'
rm -f "$lentry"
link_rc --register
check "no omarchy-browser.desktop (links aren't routed through it): register does nothing" '[[ $rc == 0 && ! -e $lentry && ! -e $lsaved ]]'
lclients "$(lclient 0xc0 600 kitty 0)"
link_rc https://example.com/g
check "  and tapestry link still delivers, through Omarchy's launcher" '[[ $rc == 0 ]] && grep -qx "omarchy-launch-browser \[https://example.com/g\] link=1" "$log"'

# Terminal tools: tapestry's line in ~/.bashrc points $BROWSER at tapestry-link.
lrc="$lhome/.bashrc"
printf '%s\n' '[[ $- != *i* ]] && return' 'source "$OMARCHY_PATH/default/bash/rc"' '' 'alias p=python' >"$tmp/link-bashrc.orig"
cp "$tmp/link-bashrc.orig" "$lrc"
link_rc --register
check "link --register: ~/.bashrc ends with tapestry's BROWSER line, the rest as it was" \
  '[[ $rc == 0 ]] && diff <(head -n -1 "$lrc") "$tmp/link-bashrc.orig" >/dev/null && [[ $(grep -c "# tapestry: " "$lrc") == 1 ]]'
bashrc_line=$(tail -n 1 "$lrc")
# shell_browser BROWSER PATH: $BROWSER after tapestry's line runs in bash with that PATH alone.
shell_browser() {
  env BROWSER="$1" PATH="$2" "$BASH" -c "$bashrc_line"$'\n''printf %s "$BROWSER"'
}
printf '#!/bin/sh\n' >"$tmp/tapestry-link"; chmod +x "$tmp/tapestry-link"
check "  the line: Omarchy's BROWSER becomes tapestry-link" '[[ $(shell_browser omarchy-launch-browser "$tmp") == tapestry-link ]]'
check "  a BROWSER of the user's own stays" '[[ $(shell_browser firefox "$tmp") == firefox ]]'
check "  without tapestry-link installed (removed without disable), Omarchy's stays" \
  '[[ $(shell_browser omarchy-launch-browser "$tmp/none") == omarchy-launch-browser ]]'
rm -f "$tmp/tapestry-link"
before_mtimes=$(mtimes "$lrc")
link_rc --register
check "  registering again writes nothing" '[[ $(mtimes "$lrc") == "$before_mtimes" ]]'
{ cat "$tmp/link-bashrc.orig"; echo "export BROWSER=old # tapestry: ${bashrc_line#*# tapestry: }"; echo 'alias q=exit'; } >"$lrc"
link_rc --register
check "  an older line of tapestry's (by its mark) is replaced, not kept beside it" \
  '[[ $(grep -c "# tapestry: " "$lrc") == 1 && $(tail -n 1 "$lrc") == "$bashrc_line" ]] && grep -qx "alias q=exit" "$lrc"'
link_rc --unregister
check "link --unregister: tapestry's line leaves ~/.bashrc; nothing else changes" \
  '[[ $rc == 0 ]] && diff <(cat "$tmp/link-bashrc.orig"; echo "alias q=exit") "$lrc" >/dev/null'
cp "$tmp/link-bashrc.orig" "$lrc"
before_mtimes=$(mtimes "$lrc")
link_rc --unregister
check "  a ~/.bashrc without it isn't written" '[[ $rc == 0 && $(mtimes "$lrc") == "$before_mtimes" ]]'
mv "$lrc" "$tmp/link-bashrc.real"
ln -s "$tmp/link-bashrc.real" "$lrc"
link_rc --register
check "  a ~/.bashrc that is a link stays one, and gets the line" '[[ -L $lrc && $(tail -n 1 "$tmp/link-bashrc.real") == "$bashrc_line" ]]'
link_rc --unregister
check "  and loses it through the link" '[[ -L $lrc ]] && cmp -s "$tmp/link-bashrc.real" "$tmp/link-bashrc.orig"'
rm -f "$lrc"
link_rc --register
check "  no ~/.bashrc: none is made" '[[ $rc == 0 && ! -e $lrc ]]'
# tapestry-link: `tapestry link` by the tapestry beside it.
lclients "$(lclient 0xb0 1500 google-chrome 3)" "$(lclient 0xc0 600 kitty 0)"
echo '{"address":"0xc0"}' >"$lfix/active.json"
: >"$log"
HOME="$lhome" XDG_DATA_HOME="" XDG_DATA_DIRS="$lfix/share" XDG_CURRENT_DESKTOP=Hyprland PATH="$lbin:$abin:$PATH" \
  AGENT_FIX="$lfix" HYPRLAND_INSTANCE_SIGNATURE=test "$root/bin/tapestry-link" https://example.com/gh && rc=0 || rc=$?
check "tapestry-link URL: tapestry link, so the user's own window, then Omarchy's launcher" \
  '[[ $rc == 0 ]] && grep -qF "address:0xb0" "$log" && grep -qx "omarchy-launch-browser \[https://example.com/gh\] link=1" "$log"'

present_md="$root/agents/skills/tapestry-present/SKILL.md"
check "tapestry-present: at most 3 flights, 3 trains, 4 restaurants, 4 bars" \
  'grep -q "| 3 flights |" "$present_md" && grep -q "| 3 trains |" "$present_md" && grep -q "| 4 restaurants |" "$present_md" && grep -q "| 4 bars |" "$present_md" && grep -q "swap, don.t add" "$present_md"'
check "  always stops at the final confirm, never completes a booking" \
  'grep -q "Always stop at the final confirm step" "$present_md" && grep -q "Never complete a real" "$present_md"'
check "  never says booked, reserved or confirmed; says ready to confirm" \
  'grep -q "never say \"booked\"," "$present_md" && grep -q "\"reserved\" or \"confirmed\"" "$present_md" && grep -q "Say \"ready to confirm, I stopped before booking\"" "$present_md"'
check "  loads tapestry-agent first, and never focuses or messages" \
  'grep -q "Load .tapestry-agent. first" "$present_md" && grep -q "hyprctl dispatch focus" "$present_md" && grep -q "Never message anyone" "$present_md"'
check "  its front matter names it" '[[ $(sed -n 2p "$present_md") == "name: tapestry-present" ]]'

exit $fail
