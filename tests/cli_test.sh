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

export HOME="$tmp/home" XDG_STATE_HOME="" XDG_CONFIG_HOME=""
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

# hyprctl: workspace 3 is active; eval succeeds and is logged.
cat >"$stubs/hyprctl" <<'EOF'
#!/usr/bin/env bash
echo "hyprctl $*" >>"$CALLS"
case "$1" in
  activeworkspace) if [[ -n ${HYPR_ACTIVE:-} ]]; then echo "$HYPR_ACTIVE"; else echo '{"id":3,"tiledLayout":"dwindle"}'; fi ;;
  workspaces) if [[ -n ${HYPR_WORKSPACES:-} ]]; then echo "$HYPR_WORKSPACES"; else echo '[{"id":3,"windows":2,"tiledLayout":"dwindle"},{"id":5,"windows":0,"tiledLayout":"dwindle"}]'; fi ;;
  clients) echo '[]' ;;
  getoption) echo '{"str":"dwindle"}' ;;
  plugin) echo "${HYPR_PLUGINS:-[]}" ;;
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
check "menu keeps user entries and adds tapestry" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry personal personal.notes tapestry tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'
"$cli" enable >/dev/null
check "enabling twice adds one row" '[[ $(grep -c "appearance.workspace-layout.tapestry" "$menu") == 1 && $(grep -c "trigger.toggle.xreal-wear-on" "$menu") == 1 ]]'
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

# A user with no menu file gets a valid one.
rm -f "$menu"
"$cli" enable >/dev/null
check "fresh menu file parses" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry tapestry tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'

# wear: a flag tapestry.lua reads, applied with a reload; off by default.
wear_flag="$HOME/.local/state/tapestry/wear-switch-on"
check "wear detection is off by default" '[[ $("$cli" wear) == off ]]'
: >"$log"
"$cli" wear on >/dev/null
check "wear on sets the flag and reloads" '[[ -f $wear_flag && $("$cli" wear) == on ]] && grep -q "omarchy-restart-hyprctl" "$log"'
check "status shows wear detection on" '"$cli" status | grep -qx "wear detection: on"'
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
features=Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard
hooks=renderWindow damageSurface damageWindow recheckSolitary invalidateMonitorGeometries setPositionGlobal renderLayer
EOF
HYPR_PLUGINS=$loaded_list "$cli" status >"$tmp/status-no-hooks"
check "status lists the features off and why" 'grep -qx "disabled (no hooks on this CPU): Map, glasses island, aspect lock in fullscreen, rounded corners, monitor hotplug crash guard" "$tmp/status-no-hooks"'
check "status keeps its other lines" '[[ $(grep -v "^disabled" "$tmp/status-no-hooks") == "$(cat "$tmp/status-all-hooks")" ]]'
check "the disabled line matches neither the enabled nor the loaded grep" '[[ $(grep -c "enabled[^a-z]*yes" "$tmp/status-no-hooks") == 1 && $(grep -c "loaded" "$tmp/status-no-hooks") == 1 ]]'
"$cli" status >"$tmp/status-unloaded"
check "status ignores the file while the plugin isn't loaded" '! grep -q "^disabled" "$tmp/status-unloaded"'
rm -f "$disabled_file"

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
  '[[ $(parse_menu "$old_menu") == "appearance.workspace-layout.tapestry personal tapestry tapestry.help trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" && $(grep -c "xreal-wear-on" "$old_menu") == 1 ]]'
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

# A stopped watcher isn't started (try-restart), and the summary says when it takes effect.
PASSKEY_ACTIVE=no "$cli" dev "$ck_a" >"$tmp/dev-out"
check "dev with the watcher stopped leaves it stopped" '! grep -q "systemctl --user restart\|systemctl --user start" "$log" && grep -q "(when it next starts)" "$tmp/dev-out"'

# disable turns dev mode off first, and enable afterwards is the packaged one.
: >"$log"
"$cli" disable >/dev/null
check "disable turns dev mode off" '[[ ! -e $dev_state && ! -e $dev_bin && ! -e $dropin && ! -e $stub ]]'
check "  and puts the watcher back on the package" 'grep -q "systemctl --user try-restart passkey-push.service" "$log"'
"$cli" enable >/dev/null
check "enable after disable writes the packaged stub" 'cmp -s "$stub" "$tmp/stub.enabled"'
"$cli" disable >/dev/null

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

# onboarding --json: the checklist rows, in order, and their fixes.
state_of() { "$cli" onboarding --json | jq -r --arg id "$1" '.rows[] | select(.id == $id) | .state'; }
fix_of() { "$cli" onboarding --json | jq -c --arg id "$1" '.rows[] | select(.id == $id) | .fix.argv'; }
check "onboarding: the rows, in order" '[[ $("$cli" onboarding --json | jq -r "[.rows[].id] | join(\" \")") == "enabled hyprland shell map default wear passkey" ]]'
check "onboarding: not loaded, Turn on" '[[ $(state_of enabled) == todo && $(fix_of enabled) == "[\"tapestry\",\"enable\",\"--reopen-welcome\"]" ]]'
check "onboarding: Turn on runs detached" '[[ $("$cli" onboarding --json | jq -r ".rows[] | select(.id == \"enabled\") | .fix | \"\\(.label) \\(.detached)\"") == "Turn on true" ]]'
export HYPR_PLUGINS=$loaded_list
check "onboarding: loaded, done" '[[ $(state_of enabled) == done ]]'
unset HYPR_PLUGINS
echo "hyprland-build-aaa" >"$OMARCHY_CANVAS_PLUGIN"
echo aaa >"$FAKE_BUILD_ID"
check "onboarding: built for this Hyprland" '[[ $(state_of hyprland) == done ]]'
echo bbb >"$FAKE_BUILD_ID"
check "onboarding: Hyprland changed, Update in a terminal" '[[ $(state_of hyprland) == todo && $(fix_of hyprland) == "[\"omarchy-launch-floating-terminal-with-presentation\",\"tapestry update\"]" ]]'
check "onboarding: Update runs detached" '[[ $("$cli" onboarding --json | jq -r ".rows[] | select(.id == \"hyprland\") | .fix.detached") == true ]]'
: >"$FAKE_BUILD_ID"
check "onboarding: no build ID, unavailable" '[[ $(state_of hyprland) == unavailable ]] && "$cli" onboarding --json | jq -e ".rows[] | select(.id == \"hyprland\") | .detail | test(\"build ID\")" >/dev/null'
check "onboarding: no plugin installed, says so" 'OMARCHY_CANVAS_PLUGIN="$tmp/missing.so" "$cli" onboarding --json | jq -e ".rows[] | select(.id == \"hyprland\") | .state == \"unavailable\" and .detail == \"The tapestry plugin isn\u0027t installed\"" >/dev/null'
echo aaa >"$FAKE_BUILD_ID"
: >"$OMARCHY_CANVAS_PLUGIN"
check "onboarding: shell copies current" '[[ $(state_of shell) == done ]]'
echo stale >"$welcome_dir/Welcome.qml"
check "onboarding: a stale copy, Refresh" '[[ $(state_of shell) == todo && $(fix_of shell) == "[\"tapestry\",\"refresh\",\"--restart-shell\"]" ]]'
check "onboarding: Refresh runs detached" '[[ $("$cli" onboarding --json | jq -r ".rows[] | select(.id == \"shell\") | .fix.detached") == true ]]'
check "onboarding: checking changes nothing" '[[ $(<"$welcome_dir/Welcome.qml") == stale ]]'
"$cli" refresh
check "refresh brings the welcome copy up to date" 'cmp -s "$welcome_dir/Welcome.qml" "$OMARCHY_CANVAS_WELCOME/Welcome.qml"'
: >"$log"
"$cli" refresh --restart-shell && restart_rc=0 || restart_rc=$?
check "refresh --restart-shell restarts the shell, then reopens the window" \
  '[[ $restart_rc == 0 ]] && (( $(grep -n "^omarchy restart shell$" "$log" | head -1 | cut -d: -f1) < $(grep -n "omarchy-shell shell summon tapestry.welcome" "$log" | head -1 | cut -d: -f1) ))'
start=$SECONDS
SHELL_DOWN=1 OMARCHY_CANVAS_WELCOME_TRIES=1 "$cli" refresh --restart-shell 2>/dev/null && restart_rc=0 || restart_rc=$?
check "refresh --restart-shell fails when the shell doesn't come back" '[[ $restart_rc != 0 ]] && (( SECONDS - start < 3 ))'
check "onboarding: Map needs the plugin loaded, with no fix of its own" \
  '"$cli" onboarding --json | jq -e ".rows[] | select(.id == \"map\") | .state == \"unavailable\" and .detail == \"Turn Tapestry on first\" and (has(\"fix\") | not)" >/dev/null'
export HYPR_PLUGINS=$loaded_list
check "onboarding: Map available" '[[ $(state_of map) == done ]]'
mkdir -p "$(dirname "$disabled_file")"
printf 'reason=no hooks on this CPU\nfeatures=Map, rounded corners\n' >"$disabled_file"
check "onboarding: Map off on this CPU" '[[ $(state_of map) == unavailable ]] && "$cli" onboarding --json | jq -e ".rows[] | select(.id == \"map\") | .detail | test(\"Map, rounded corners\")" >/dev/null'
rm -f "$disabled_file"
unset HYPR_PLUGINS
if [[ $(omarchy-hyprland-workspace-layout-default) == tapestry ]]; then
  check "onboarding: tapestry is the default" '[[ $(state_of default) == done ]]'
else
  check "onboarding: tapestry as the default is optional" '[[ $(state_of default) == optional && $(fix_of default) == "[\"tapestry\",\"default\",\"tapestry\"]" ]]'
fi
wear_toggle() { "$cli" onboarding --json | jq -c '.rows[] | select(.id == "wear") | .toggle'; }
check "onboarding: wear is a switch, off" '[[ $(wear_toggle) == "{\"on\":false,\"on_argv\":[\"tapestry\",\"wear\",\"on\"],\"off_argv\":[\"tapestry\",\"wear\",\"off\"]}" ]]'
"$cli" wear on >/dev/null
check "onboarding: wear on" '[[ $(wear_toggle | jq -r .on) == true ]]'
"$cli" wear off >/dev/null
export OMARCHY_CANVAS_PASSKEY_PUSH=no-such-passkey-push
check "onboarding: no passkey-push, unavailable" '[[ $(state_of passkey) == unavailable ]]'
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
rm -rf "$welcome_dir"
grep -vF -e '"tapestry":' -e '"tapestry.help":' "$menu" >"$tmp/m" && cat "$tmp/m" >"$menu"
: >"$log"
SHELL_DOWN=1 "$cli" refresh 2>"$tmp/refresh-err" && refresh_rc=0 || refresh_rc=$?
check "refresh with the shell down copies nothing" '[[ $refresh_rc == 0 && ! -e $welcome_dir ]] && ! grep -q "omarchy plugin enable" "$log"'
check "  says nothing, and adds no Tapestry > Help" '[[ ! -s $tmp/refresh-err && $(help_rows) == 0 ]]'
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
  '[[ ! -s $tmp/refresh-err && $(grep -c "omarchy plugin enable tapestry.welcome" "$log") == 10 && $(help_rows) == 0 ]]'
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

exit $fail
