#!/usr/bin/env bash
# `passkey-push pair` does every per-user step (the package configures nothing) and
# `passkey-push unpair` undoes them: the env file and its topic, the user services, the Chromium
# flag, the "Connect your phone" panel copied into ~/.config/omarchy/plugins, and the Passkeys row
# in the Omarchy menu. Takes over omarchy-setup's env-file.sh, menu.sh and uninstall.sh tests,
# which ran install.sh and uninstall.sh.
# pair runs with a fake omarchy-shell that opens the panel, so no pairing flow (and no network)
# follows the setup. Where Omarchy is installed, the menu file is also read with the menu's own
# parser (MenuModel.js, via node), read-only.
# shellcheck source-path=SCRIPTDIR source=lib.sh disable=SC2016 # fakes expand their own variables
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

fake omarchy-shell '[[ $1 == shell && $2 == summon ]] && echo ok'
ext=$share/chromium-extension
env_file=$XDG_CONFIG_HOME/passkey-push/env
flags=$XDG_CONFIG_HOME/chromium-flags.conf
menu=$HOME/.config/omarchy/extensions/omarchy-menu.jsonc
panel=$XDG_CONFIG_HOME/omarchy/plugins/alex.passkey-push

# new_home: a fresh, empty HOME.
n=0
new_home() {
  n=$((n + 1))
  export HOME=$work/home$n XDG_CONFIG_HOME=$work/home$n/.config
  env_file=$XDG_CONFIG_HOME/passkey-push/env
  connected=$XDG_CONFIG_HOME/passkey-push/connected
  flags=$XDG_CONFIG_HOME/chromium-flags.conf
  menu=$HOME/.config/omarchy/extensions/omarchy-menu.jsonc
  panel=$XDG_CONFIG_HOME/omarchy/plugins/alex.passkey-push
  mkdir -p "$HOME"
  : >"$FAKE_CALLS"
}
pair() { "$script" pair </dev/null >"$work/out" 2>&1 || { echo "pair failed:"; cat "$work/out"; return 1; }; }
unpair() { "$script" unpair "$@" </dev/null >"$work/out" 2>&1; }
called() { has_line "$1" "$FAKE_CALLS"; }
not_called() { ! grep -qF -- "$1" "$FAKE_CALLS"; }
lacks_re() { ! grep -qE -- "$1" "$2"; } # lacks_re ERE FILE
new_topic_only() { [[ $(cat "$env_file") =~ ^NTFY_TOPIC=pk-[0-9a-f]{24}$ ]]; }
# action ID: the action of menu entry ID, decoded from JSON.
action() {
  python3 -c '
import json, re, sys
text = re.sub(r"(?m)^\s*//[^\n]*(\n|$)", "", open(sys.argv[1]).read())
text = re.sub(r",(\s*[}\]])", r"\1", text)
print(json.loads(text)[sys.argv[2]]["action"])' "$menu" "$1"
}
action_ok() { action "$1" >/dev/null; }
count() { grep -cE -- "$1" "$2" 2>/dev/null || true; } # count ERE FILE

# A first pair --------------------------------------------------------------------------------
new_home
check "first pair succeeds" pair
check "first pair: opens the panel" called "omarchy-shell shell summon alex.passkey-push {}"
check "first pair: a new topic, and nothing else" new_topic_only
check "first pair: not connected until the phone taps" missing "$connected"
check "first pair: the env file is mode 600" eq "$(mode "$env_file")" 600
check "first pair: its folder is mode 700" eq "$(mode "$(dirname "$env_file")")" 700
check "first pair: says how to share another laptop's topic" has "NTFY_TOPIC=<its topic> passkey-push pair" "$work/out"
check "first pair: enables the bridge now" called "systemctl --user enable --now cable-uhid-bridge.service"
check "first pair: enables passkey-push" called "systemctl --user enable passkey-push.service"
check "first pair: restarts it, to read the env file" called "systemctl --user restart passkey-push.service"
check "first pair: the flags file loads the extension" eq "$(cat "$flags")" "--load-extension=$ext"
check "first pair: says to restart Chromium" has "quit Chromium completely and reopen it" "$work/out"
check "first pair: copies the panel, not a link" eq "$(find "$panel" -type l | wc -l) $(find "$panel" -mindepth 1 -printf '%f\n' | sort | tr '\n' ' ')" \
  "0 Card.qml Pairing.qml Panel.qml manifest.json "
check "first pair: the panel's files are the package's" diff -r "$share/plugin" "$panel"
check "first pair: rescans and enables the panel" eq "$(grep -cE 'omarchy-shell -q shell rescanPlugins|omarchy plugin enable alex.passkey-push' "$FAKE_CALLS")" 2
check "first pair: the menu has only our row" \
  eq "$(sed 's/:.*//' "$menu" | tr -d ' ' | tr '\n' '~')" '{~//passkey-push~"passkeys"~}~'
check "first pair: the row pairs from the menu" eq "$(action passkeys)" "passkey-push pair --menu"
topic=$(sed -n 's/^NTFY_TOPIC=//p' "$env_file")

# Pairing again changes nothing that is in place, and keeps every line of the env file.
cat >>"$env_file" <<'EOF'
NTFY_SERVER=https://ntfy.example.org
# my own note
BARK_KEY=FakeDeviceKey23456789ab
BARK_SERVER=https://bark.example.org
BARK_ENCRYPTION_KEY=fakeencryptionkey234567890abcdef
EOF
cp "$env_file" "$work/env.before"
cp "$flags" "$work/flags.before"
cp "$menu" "$work/menu.before"
: >"$FAKE_CALLS"
check "pair again succeeds" pair
check "pair again: the env file as it was, topic and all" same "$env_file" "$work/env.before"
check "pair again: still mode 600" eq "$(mode "$env_file")" 600
check "pair again: no new topic message" lacks "NTFY_TOPIC=<its topic>" "$work/out"
check "pair again: the flags file as it was" same "$flags" "$work/flags.before"
check "pair again: no restart-Chromium message" lacks "quit Chromium" "$work/out"
check "pair again: the menu as it was" same "$menu" "$work/menu.before"
check "pair again: no plugin rescan for an unchanged panel" not_called rescanPlugins
check "pair again: the panel is enabled again all the same" called "omarchy plugin enable alex.passkey-push"
check "pair again: never prints the Bark keys" lacks_re "FakeDeviceKey|fakeencryptionkey" "$work/out"

# A newer package: pair brings the copied panel up to date.
echo "// newer" >>"$share/plugin/Card.qml"
: >"$FAKE_CALLS"
pair
check "after an upgrade: pair re-copies the panel" same "$share/plugin/Card.qml" "$panel/Card.qml"
check "after an upgrade: and rescans" called "omarchy-shell -q shell rescanPlugins"

# NTFY_TOPIC from the environment (another laptop's) replaces only the topic.
other=pk-faketopic0000000000000000
printf 'ntfy\nbark\n' >"$connected"
# A topic from the environment keeps pairing in the terminal, which has no input here.
NTFY_TOPIC=$other "$script" pair </dev/null >"$work/out" 2>&1
check "pair with NTFY_TOPIC: sets up, then pairs in the terminal" has "Which app should get the sign-in notifications" "$work/out"
check "the given topic comes first" eq "$(head -n 1 "$env_file")" "NTFY_TOPIC=$other"
check "one topic line" eq "$(grep -c '^NTFY_TOPIC=' "$env_file")" 1
check "every other line kept, in order" eq "$(tail -n +2 "$env_file")" "$(tail -n +2 "$work/env.before")"
check "the old topic is gone" lacks_re "^NTFY_TOPIC=$topic\$" "$env_file"
check "a new topic: ntfy no longer counts as connected, Bark still does" eq "$(cat "$connected")" bark
cp "$env_file" "$work/env.before"
check "pairing again without NTFY_TOPIC keeps the given one" pair
check "and the file as it was" same "$env_file" "$work/env.before"
check "the same topic: still connected" eq "$(cat "$connected")" bark
printf 'ntfy\n' >"$connected"
NTFY_TOPIC=pk-faketopic1111111111111111 "$script" pair </dev/null >"$work/out" 2>&1
check "a new topic, with only ntfy connected: not connected at all" missing "$connected"
NTFY_TOPIC=$other "$script" pair </dev/null >"$work/out" 2>&1

# A file with no trailing newline and no topic keeps its line whole.
printf 'BARK_KEY=FakeDeviceKey23456789ab' >"$env_file"
check "pair on a Bark-only file succeeds" pair
check "it adds a topic and keeps the Bark line whole" \
  eq "$(sed -n 1p "$env_file" | cut -c1-14)~$(sed -n 2p "$env_file")~$(wc -l <"$env_file")" "NTFY_TOPIC=pk-~BARK_KEY=FakeDeviceKey23456789ab~2"

# The user services can't be reached (no user session): pairing goes on, with a warning.
fake systemctl 'exit 1'
: >"$FAKE_CALLS"
check "pair without user services still succeeds" pair
check "and says so" has "couldn't start passkey-push.service" "$work/out"
check "and still opens the panel" called "omarchy-shell shell summon alex.passkey-push {}"
fake systemctl

# unpair ---------------------------------------------------------------------------------------
echo ntfy >"$connected"
: >"$FAKE_CALLS"
unpair
check "unpair: disables passkey-push" called "systemctl --user disable --now passkey-push.service"
check "unpair: disables the bridge" called "systemctl --user disable --now cable-uhid-bridge.service"
check "unpair: disables the panel plugin" called "omarchy plugin disable alex.passkey-push"
check "unpair: removes the panel" missing "$panel"
check "unpair: rescans plugins" called "omarchy-shell -q shell rescanPlugins"
check "unpair: removes the flags file it was the only line of" missing "$flags"
check "unpair: removes the menu file it was the only row of" missing "$menu"
check "unpair: and the menu's empty folder" missing "$(dirname "$menu")"
check "unpair: removes the env file" missing "$env_file"
check "unpair: and its folder" missing "$(dirname "$env_file")"
check "unpair: says to unsubscribe on the phone" has "delete Bark" "$work/out"
check "unpair: no longer connected" missing "$connected"
check "a second unpair is harmless" unpair
check "unpair with an unknown option fails" eq "$(unpair --everything; echo $?)" 2

# unpair --keep-settings keeps the env file for pairing again.
new_home
pair
cp "$env_file" "$work/env.before"
echo ntfy >"$connected"
unpair --keep-settings
check "unpair --keep-settings: no longer connected (the watcher is off)" missing "$connected"
check "unpair --keep-settings: keeps the env file" same "$env_file" "$work/env.before"
check "unpair --keep-settings: says so" has "Kept $env_file" "$work/out"
check "unpair --keep-settings: still turns the rest off" missing "$panel"
pair
check "pairing again after --keep-settings reuses the topic" same "$env_file" "$work/env.before"

# Chromium flags ------------------------------------------------------------------------------
new_home
mkdir -p "$XDG_CONFIG_HOME"
printf -- '--ozone-platform=wayland\n--load-extension=/opt/other-extension' >"$flags"
pair
check "flags: joins an existing --load-extension list" \
  eq "$(cat "$flags")" "$(printf -- '--ozone-platform=wayland\n--load-extension=/opt/other-extension,%s' "$ext")"
pair
check "flags: once" eq "$(grep -o "$ext" "$flags" | wc -l)" 1
unpair
check "flags: unpair leaves the rest of the list" eq "$(cat "$flags")" "$(printf -- '--ozone-platform=wayland\n--load-extension=/opt/other-extension')"

new_home
mkdir -p "$XDG_CONFIG_HOME"
printf -- '--load-extension=%s,/opt/other-extension\n' "$ext" >"$flags"
unpair
check "flags: unpair takes ours from the front of a list" eq "$(cat "$flags")" "--load-extension=/opt/other-extension"

new_home
mkdir -p "$XDG_CONFIG_HOME" "$work/dotfiles$n"
printf -- '--ozone-platform=wayland' >"$work/dotfiles$n/chromium-flags.conf"
ln -s "$work/dotfiles$n/chromium-flags.conf" "$flags"
pair
check "flags: a flags file without a final newline gets ours on a line of its own" \
  eq "$(cat "$flags")" "$(printf -- '--ozone-platform=wayland\n--load-extension=%s' "$ext")"
check "flags: a symlinked flags file stays a symlink" test -L "$flags"
unpair
check "flags: unpair leaves the user's flags" eq "$(cat "$flags")" "--ozone-platform=wayland"
check "flags: and the symlink" test -L "$flags"

# Installed, the extension, the panel and the binary are the package's own paths.
new_home
(unset PASSKEY_PUSH_SHARE; "$script" pair </dev/null >"$work/out" 2>&1)
check "the packaged extension path is /usr/share/passkey-push" \
  eq "$(cat "$flags")" "--load-extension=/usr/share/passkey-push/chromium-extension"

# check-extension (pgrep finds no Chromium) -----------------------------------------------------
fake pgrep 'exit 1'
new_home
pair
check "check-extension after pair: Chromium loads it at its next start" \
  eq "$("$script" check-extension 2>&1; echo "status $?")" "$(printf "Chromium isn't running. It will load the extension the next time it starts.\nstatus 0")"
unpair
"$script" check-extension >"$work/out" 2>&1
check "check-extension after unpair: fails" eq "$?" 1
check "check-extension after unpair: says to pair" has "Run passkey-push pair" "$work/out"
rm -f "$work/bin/pgrep"

# Without Omarchy: no panel and no menu row, the rest as usual ------------------------------------
# A PATH of only the tools pair uses, linked one by one: Omarchy's own commands are in /usr/bin
# on an Omarchy machine, so a PATH with /usr/bin in it would find the real ones.
mkdir -p "$work/sys" "$work/nomarchy"
for t in bash env sed grep mkdir chmod od tr mktemp cmp cat rm mv tail dirname cp sleep readlink rmdir seq awk; do
  ln -s "$(command -v "$t")" "$work/sys/$t"
done
for t in systemctl omarchy-shell; do cp "$work/bin/$t" "$work/nomarchy/"; done
new_home
(PATH=$work/nomarchy:$work/sys "$script" pair --terminal </dev/null >"$work/out" 2>&1)
check "without omarchy: still sets up the env file" new_topic_only
check "without omarchy: and the services" called "systemctl --user enable --now cable-uhid-bridge.service"
check "without omarchy: and the flag" eq "$(cat "$flags")" "--load-extension=$ext"
check "without omarchy: no panel" missing "$panel"
check "without omarchy: no menu row" missing "$menu"

# The Omarchy menu ------------------------------------------------------------------------------
mark='  // passkey-push: added by `passkey-push pair`, removed by `passkey-push unpair`'
ours='passkey-push'
# mac-remote's row, as omarchy-setup's mac-remote/install.sh writes it.
mac_mark='  // mac-remote: added by install.sh'
mac_row='  "remote": {"icon":"\uf179","label":"Remote","description":"Connect to a Mac","action":"mac-connect pick"},'

# A lived-in menu with mac-remote's row.
new_home
mkdir -p "$(dirname "$menu")"
{
  echo '// my menu entries'
  echo '{'
  echo "$mac_mark"
  echo "$mac_row"
  echo '  // a comment'
  echo '  "trigger": {"label": "Mine", "action": "true"},'
  echo '}'
} >"$menu"
cp "$menu" "$work/menu.orig"
pair
check "menu: the mark is added" has "$mark" "$menu"
check "menu: the Passkeys row is added" has '"passkeys": {"icon":"\uf084","label":"Passkeys",' "$menu"
check "menu: it hides once the package is gone" has '"when":"[[ -x /usr/bin/passkey-push ]]"' "$menu"
check "menu: our rows go right after the opening brace" \
  eq "$(sed -n '2,4p' "$menu" | sed 's/:.*//' | tr -d ' ' | tr '\n' '~')" '{~//passkey-push~"passkeys"~'
check "menu: the user's entries and mac-remote's row are kept as they were" \
  eq "$(grep -vF -e "$mark" -e "$ours" "$menu")" "$(cat "$work/menu.orig")"
cp "$menu" "$work/menu.paired"
pair
check "menu: a second pair changes nothing" same "$menu" "$work/menu.paired"

# The menu's own parser sees an action row beside mac-remote's.
model=${OMARCHY_PATH:-/usr/share/omarchy}/shell/plugins/menu/MenuModel.js
if command -v node >/dev/null && [[ -r $model ]]; then
  parsed=$(node -e '
    const m = require(process.argv[1]); const fs = require("fs");
    const merged = m.mergeMenuSources(m.parseMenuJsonc(fs.readFileSync(process.argv[2], "utf8")),
      m.parseMenuJsonc(fs.readFileSync(process.argv[3], "utf8")), "Go");
    const it = merged.items, row = id => it[id] ? [id, it[id].parent, it[id].kind, it[id].label, it[id].action].join(":") : id + ":missing";
    console.log([row("passkeys"), row("remote")].join(" "));
  ' "$model" "${OMARCHY_PATH:-/usr/share/omarchy}/default/omarchy/omarchy-menu.jsonc" "$menu")
  check "menu: the menu parses it as a Passkeys action, beside Remote" eq "$parsed" \
    "passkeys:root:action:Passkeys:passkey-push pair --menu remote:root:action:Remote:mac-connect pick"
else
  echo "(skipped the MenuModel.js check: no node or no Omarchy install)"
fi

unpair
check "menu: unpair restores the menu as it was" same "$menu" "$work/menu.orig"

# omarchy-setup's Passkeys submenu (install.sh's rows) becomes the one row.
new_home
mkdir -p "$(dirname "$menu")"
cat >"$menu" <<'EOF'
{
  // passkey-push: added by install.sh
  "passkeys": {"icon":"x","label":"Passkeys","description":"Phone sign-in","searchTerms":["passkey-push"]},
  "passkeys.connect": {"icon":"x","label":"Connect phone","description":"Get passkey sign-ins on your phone","action":"passkey-push pair --menu"},
  "passkeys.install": {"icon":"x","label":"Install / update","description":"Re-run passkey-push install.sh","action":"omarchy-launch-floating-terminal-with-presentation '/x/install.sh'"},
  "mine": {"label": "Mine", "action": "true"},
}
EOF
pair
check "menu: omarchy-setup's submenu goes" eq "$(count 'passkeys\.|added by install' "$menu")" 0
check "menu: replaced by one row" eq "$(count '"passkeys":' "$menu")" 1
check "menu: the user's row stays" has '"mine": {"label": "Mine", "action": "true"},' "$menu"
check "menu: still parses" action_ok passkeys

# The user's own "passkeys" entry is left alone, also by unpair.
new_home
mkdir -p "$(dirname "$menu")"
printf '{\n  "passkeys": {"label": "Mine", "action": "true"},\n}\n' >"$menu"
cp "$menu" "$work/menu.orig"
pair
check "menu: the user's passkeys entry is untouched" same "$menu" "$work/menu.orig"
check "menu: and pair says why" has 'already has its own "passkeys" entry' "$work/out"
unpair
check "menu: unpair leaves the user's passkeys entry" same "$menu" "$work/menu.orig"

# Our rows mentioned elsewhere (a comment, a value) don't count as ours.
new_home
mkdir -p "$(dirname "$menu")"
printf '{\n  // "passkeys" by passkey-push\n  "x": {"label": "passkeys", "action": "passkey-push test"},\n}\n' >"$menu"
cp "$menu" "$work/menu.orig"
pair
check "menu: look-alike lines stay" eq "$(sed '2,3d' "$menu")" "$(cat "$work/menu.orig")"
unpair
check "menu: unpair leaves the look-alike lines" same "$menu" "$work/menu.orig"

# The opening brace may share its line with the first entry.
new_home
mkdir -p "$(dirname "$menu")"
printf '{"a": {"label": "A", "action": "true"}}\n' >"$menu"
pair
check "menu: a one-line menu keeps its entry after our row" eq "$(tail -n1 "$menu")" '"a": {"label": "A", "action": "true"}}'
check "menu: a one-line menu still parses" action_ok passkeys
unpair
check "menu: unpair leaves the one-line menu's content" eq "$(tr -d '\n' <"$menu")" '{"a": {"label": "A", "action": "true"}}'

# A menu file without any brace gets a warning, not a broken file.
new_home
mkdir -p "$(dirname "$menu")"
echo '// only a comment' >"$menu"
check "menu: pair on a menu without a brace succeeds" pair
check "menu: which is left as it was" eq "$(cat "$menu")" '// only a comment'
check "menu: and reported" has "no opening" "$work/out"
check "menu: and no temp file left" eq "$(find "$(dirname "$menu")" -name 'omarchy-menu.jsonc.*' | wc -l)" 0

# The package ------------------------------------------------------------------------------------
# Except XDG's state directory, where tapestry says which screen shows.
check "no packaged file points into ~/.local" eq "$(grep -rnF '.local' "$src" | grep -vF '.local/state' || true)" ""
check "the service runs the packaged binary" has_line "ExecStart=/usr/bin/passkey-push watch" "$src/passkey-push.service"
check "the panel runs the packaged binary" has '["/usr/bin/passkey-push", "pair", "--events"]' "$src/plugin/Pairing.qml"
desktop=$src/passkey-push-pair.desktop
check "the launcher entry's name" has_line "Name=Connect phone for passkeys" "$desktop"
check "the launcher entry pairs" has_line "Exec=passkey-push pair --menu" "$desktop"
if command -v desktop-file-validate >/dev/null; then
  check "the launcher entry is valid" desktop-file-validate "$desktop"
fi

finish setup
