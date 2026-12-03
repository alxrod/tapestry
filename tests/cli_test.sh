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
  activeworkspace) echo '{"id":3,"tiledLayout":"dwindle"}' ;;
  workspaces) echo '[{"id":3,"windows":2,"tiledLayout":"dwindle"},{"id":5,"windows":0,"tiledLayout":"dwindle"}]' ;;
  clients) echo '[]' ;;
  getoption) echo '{"str":"dwindle"}' ;;
  plugin) echo "${HYPR_PLUGINS:-[]}" ;;
  eval|reload) ;;
esac
EOF
for cmd in omarchy-restart-hyprctl omarchy-shell omarchy-notification-send; do
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$CALLS"\n' "$cmd" >"$stubs/$cmd"
done
printf '#!/usr/bin/env bash\necho "$1"\n' >"$stubs/omarchy-i18n"
# omarchy plugin enable|disable: logged; fails while $OMARCHY_PLUGIN_FAILS is set.
# omarchy theme set: logged, and recorded as the current theme like the real one.
cat >"$stubs/omarchy" <<'EOF'
#!/usr/bin/env bash
echo "omarchy $*" >>"$CALLS"
if [[ $1 == theme && $2 == set ]]; then
  echo "$3" >"$HOME/.local/state/omarchy/current/theme.name"
  exit 0
fi
[[ -z ${OMARCHY_PLUGIN_FAILS:-} ]]
EOF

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
check "menu keeps user entries and adds tapestry" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry personal personal.notes trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'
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
check "fresh menu file parses" '[[ $(parse_menu "$menu") == "appearance.workspace-layout.tapestry trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" ]]'

# wear: a flag tapestry.lua reads, applied with a reload; on by default.
wear_flag="$HOME/.local/state/tapestry/wear-switch-off"
check "wear detection is on by default" '[[ $("$cli" wear) == on ]]'
: >"$log"
"$cli" wear off >/dev/null
check "wear off sets the flag and reloads" '[[ -f $wear_flag && $("$cli" wear) == off ]] && grep -q "omarchy-restart-hyprctl" "$log"'
check "status shows wear detection off" '"$cli" status | grep -qx "wear detection: off"'
"$cli" wear on >/dev/null
check "wear on clears the flag" '[[ ! -e $wear_flag && $("$cli" wear) == on ]]'
check "wear rejects other values" '! "$cli" wear maybe >/dev/null 2>&1'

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
check "the theme switches before the bar" '[[ $(grep -n "omarchy theme set" "$log" | head -1 | cut -d: -f1) -le 1 ]]'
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
check "migration: wear detection stays off" '[[ -f $old_state/tapestry/wear-switch-off && $(HOME=$old_home "$cli" wear) == off ]]'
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
  '[[ $(parse_menu "$old_menu") == "appearance.workspace-layout.tapestry personal trigger.toggle.xreal-wear-off trigger.toggle.xreal-wear-on" && $(grep -c "xreal-wear-on" "$old_menu") == 1 ]]'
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
check "migration: the missing ones move over" '[[ -f $old_state/tapestry/wear-switch-off && $(<"$old_state/tapestry/theme-before") == tokyo-night ]]'
check "migration: only what couldn't move stays behind" '[[ $(ls "$old_state/omarchy-canvas") == glasses-time.tsv ]]'
check "migration: new glasses settings win over the old ones" 'grep -q "0.40" "$old_home/.config/hypr/tapestry-glasses.lua"'

# A shell that can't disable the old plugins keeps them, and enable fails so it is run again.
make_old_install
OMARCHY_PLUGIN_FAILS=1 HOME=$old_home "$cli" enable >/dev/null 2>&1 && failed_rc=0 || failed_rc=$?
check "migration: an old plugin that can't be disabled stays" '[[ -f $old_plugins/omarchy-canvas.dock/manifest.json && -f $old_plugins/omarchy-canvas.island/manifest.json ]]'
check "migration: and enable fails, to be run again" '[[ $failed_rc == 1 ]]'
HOME=$old_home "$cli" enable >/dev/null
check "migration: the next enable finishes it" '[[ -z $(find "$old_plugins" -maxdepth 1 -name "omarchy-canvas.*") ]]'

exit $fail
