#!/usr/bin/env bash
# install.sh adds the Passkeys submenu to the Omarchy menu and uninstall.sh removes it,
# leaving the user's entries and mac-remote's row alone. Runs the real install.sh and
# uninstall.sh against a temp HOME with fake pacman, ldd, systemctl, pgrep, sudo, omarchy,
# omarchy-shell and hyprctl that only record their calls. Where Omarchy is installed, the
# result is also read with the menu's own parser (MenuModel.js, via node), read-only.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
pkg=$(cd "$here/.." && pwd)
repo=$(cd "$pkg/.." && pwd)
work=$(mktemp -d)
trap 'chmod -R u+w "$work" 2>/dev/null; rm -rf "$work"' EXIT

passed=0
failed=0
check() { # description, command...
  local what=$1
  shift
  if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
eq() { [[ $1 == "$2" ]]; }
has() { grep -qF -- "$1" "$2" 2>/dev/null; } # has TEXT FILE
lacks() { ! grep -qF -- "$1" "$2" 2>/dev/null; }
same() { cmp -s "$1" "$2"; }
missing() { [[ ! -e $1 ]]; }
count() { grep -cE -- "$1" "$2" 2>/dev/null || true; } # count ERE FILE

# Fakes ------------------------------------------------------------------------------------
mkdir -p "$work/bin"
fake() { # fake NAME BODY: a command that records its call, then runs BODY
  # shellcheck disable=SC2016 # the fake expands these, not this script
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$FAKE_CALLS"\n%s\n' "$1" "${2:-}" >"$work/bin/$1"
  chmod +x "$work/bin/$1"
}
fake pacman '[[ $* == "-Q cable-uhid-bridge-bin" ]] && { echo "cable-uhid-bridge-bin 0.1.1-1"; exit 0; }; exit 1'
fake ldd 'printf "\tlibc.so.6 => /usr/lib/libc.so.6\n"'
fake pgrep 'exit 1'
fake sudo 'exit 1'
fake curl 'exit 1'
for f in systemctl omarchy omarchy-shell hyprctl; do fake "$f"; done
# The terminal helper only records what it would run (one argument, as the menu passes it).
# shellcheck disable=SC2016
fake omarchy-launch-floating-terminal-with-presentation 'printf "%s\n" "$#" "$1" >"$FAKE_TERMINAL"'
export FAKE_CALLS=$work/calls FAKE_TERMINAL=$work/terminal
export PATH=$work/bin:$PATH NTFY_TOPIC=pk-faketopic0000000000000000
unset XDG_CONFIG_HOME

mark='  // passkey-push: added by install.sh'
ours='passkey-push'
mac_mark=$(sed -n "s/^menu_mark='\(.*\)'\$/\1/p" "$repo/mac-remote/install.sh")
mac_row=$(sed -n "s/^menu_row='\(.*\)'\$/\1/p" "$repo/mac-remote/install.sh")

# new_home: a fresh HOME, and a copy of passkey-push/ at $src to install from.
n=0
new_home() {
  n=$((n + 1))
  export HOME=$work/home$n
  mkdir -p "$HOME"
  src=$work/clones$n/passkey-push
  mkdir -p "$src"
  cp -r "$pkg"/. "$src/"
  menu=$HOME/.config/omarchy/extensions/omarchy-menu.jsonc
  : >"$FAKE_CALLS"
}
install_sh() { "$src/install.sh" </dev/null >"$work/out" 2>&1 || { echo "install.sh failed:"; cat "$work/out"; return 1; }; }
uninstall_sh() { "$src/uninstall.sh" </dev/null >"$work/out" 2>&1; }

# action ID: the action of menu entry ID, decoded from JSON.
action() {
  python3 -c '
import json, re, sys
text = re.sub(r"(?m)^\s*//[^\n]*(\n|$)", "", open(sys.argv[1]).read())
text = re.sub(r",(\s*[}\]])", r"\1", text)
print(json.loads(text)[sys.argv[2]]["action"])' "$menu" "$1"
}
action_ok() { action "$1" >/dev/null; }
# runs_install ACTION CLONE: running ACTION the way the menu and the helper do hands bash -c a
# command whose only word is CLONE/install.sh.
runs_install() {
  local -a words
  rm -f "$FAKE_TERMINAL"
  bash -c "$1" || return 1
  [[ $(sed -n 1p "$FAKE_TERMINAL") == 1 ]] || return 1
  eval "words=($(sed -n 2p "$FAKE_TERMINAL"))"
  [[ ${#words[@]} -eq 1 && ${words[0]} == "$2/install.sh" ]]
}

# A lived-in menu that already has mac-remote's row --------------------------------------------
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

check "install succeeds" install_sh
check "it never needed sudo" lacks "sudo " "$FAKE_CALLS"
check "the mark is added" has "$mark" "$menu"
check "the Passkeys submenu is added" has '"passkeys": {"icon":"","label":"Passkeys","description":"Phone sign-in"' "$menu"
check "Connect phone runs pair --menu" \
  has '"passkeys.connect": {"icon":"","label":"Connect phone",' "$menu"
check "Connect phone's action" eq "$(action passkeys.connect)" "passkey-push pair --menu"
check "Install / update is added" has '"passkeys.install": {"icon":"","label":"Install / update",' "$menu"
check "Install / update opens a terminal on this clone's install.sh" runs_install "$(action passkeys.install)" "$src"
check "our rows go right after the opening brace" \
  eq "$(sed -n '2,6p' "$menu" | sed 's/:.*//' | tr -d ' ' | tr '\n' '~')" '{~//passkey-push~"passkeys"~"passkeys.connect"~"passkeys.install"~'
check "the user's entries and mac-remote's row are kept as they were" \
  eq "$(grep -vF -e "$mark" -e "$ours" "$menu")" "$(cat "$work/menu.orig")"
cp "$menu" "$work/menu.installed"

check "a second install succeeds" install_sh
check "a second install changes nothing" same "$menu" "$work/menu.installed"
check "a second install keeps one of each row" eq "$(count '"passkeys(\.[a-z]+)?":' "$menu")" 3

# The menu's own parser sees a submenu with two actions, and mac-remote's row still there.
model=${OMARCHY_PATH:-/usr/share/omarchy}/shell/plugins/menu/MenuModel.js
if command -v node >/dev/null && [[ -r $model ]]; then
  parsed=$(node -e '
    const m = require(process.argv[1]); const fs = require("fs");
    const merged = m.mergeMenuSources(m.parseMenuJsonc(fs.readFileSync(process.argv[2], "utf8")),
      m.parseMenuJsonc(fs.readFileSync(process.argv[3], "utf8")), "Go");
    const it = merged.items, row = id => it[id] ? [id, it[id].parent, it[id].kind, it[id].label].join(":") : id + ":missing";
    console.log([row("passkeys"), row("passkeys.connect"), row("passkeys.install"), row("remote"),
      m.childCount(it, merged.itemOrder, "passkeys")].join(" "));
  ' "$model" "${OMARCHY_PATH:-/usr/share/omarchy}/default/omarchy/omarchy-menu.jsonc" "$menu")
  check "the menu parses it as a Passkeys submenu with two actions, beside Remote" eq "$parsed" \
    "passkeys:root:menu:Passkeys passkeys.connect:passkeys:action:Connect phone passkeys.install:passkeys:action:Install / update remote:root:action:Remote 2"
else
  echo "(skipped the MenuModel.js check: no node or no Omarchy install)"
fi

# The clone moved: the action follows it, and there is still one of each row.
moved=$work/moved/passkey-push
mkdir -p "$moved"
cp -r "$src"/. "$moved/"
src=$moved
check "install from the moved clone succeeds" install_sh
check "Install / update now runs the moved clone" runs_install "$(action passkeys.install)" "$moved"
check "the old path is gone" eq "$(count "clones$n/" "$menu")" 0
check "still one of each row after a move" eq "$(count '"passkeys(\.[a-z]+)?":' "$menu")" 3
check "still one mark after a move" eq "$(count 'passkey-push: added by install.sh' "$menu")" 1

# mac-remote's uninstall leaves our rows, and ours leaves its row.
cp "$menu" "$work/menu.both"
mac=$work/mac-remote
mkdir -p "$mac"
cp "$repo/mac-remote/uninstall.sh" "$mac/"
"$mac/uninstall.sh" >/dev/null 2>&1
check "mac-remote's uninstall removes only its own row" \
  eq "$(cat "$menu")" "$(grep -vF -e "$mac_mark" -e "$mac_row" "$work/menu.both")"
cp "$work/menu.both" "$menu"
check "uninstall succeeds" uninstall_sh
check "uninstall restores the menu as it was" same "$menu" "$work/menu.orig"
check "uninstall says so" has "Removed Passkeys from the Omarchy menu" "$work/out"
check "a second uninstall is harmless" uninstall_sh
check "a second uninstall changes nothing" same "$menu" "$work/menu.orig"

# No menu file: created with our rows, and removed again by uninstall ------------------------
new_home
check "install without a menu file succeeds" install_sh
check "the menu file is created with only our rows" \
  eq "$(sed 's/:.*//' "$menu" | tr -d ' ' | tr '\n' '~')" '{~//passkey-push~"passkeys"~"passkeys.connect"~"passkeys.install"~}~'
uninstall_sh
check "uninstall removes the menu file it created" missing "$menu"
check "and its empty folder" missing "$(dirname "$menu")"

# mac-remote added its row to our file: uninstall keeps the file for it ----------------------
new_home
install_sh
{ head -n1 "$menu"; printf '%s\n' "$mac_mark" "$mac_row"; tail -n +2 "$menu"; } >"$work/menu.new"
cat "$work/menu.new" >"$menu"
uninstall_sh
check "uninstall keeps a file that still has mac-remote's row" eq "$(cat "$menu")" "$(printf '{\n%s\n%s\n}' "$mac_mark" "$mac_row")"

# A clone path that needs quoting ------------------------------------------------------------
new_home
odd="$work/it's a \"clone\" \$HOME/passkey-push"
mkdir -p "$odd"
cp -r "$pkg"/. "$odd/"
src=$odd
check "install from a path with spaces and quotes succeeds" install_sh
check "the menu file is still valid JSON" action_ok passkeys.install
check "Install / update runs that exact path" runs_install "$(action passkeys.install)" "$odd"

# The user's own "passkeys" entry is left alone, also by uninstall ---------------------------
new_home
mkdir -p "$(dirname "$menu")"
printf '{\n  "passkeys": {"label": "Mine", "action": "true"},\n}\n' >"$menu"
cp "$menu" "$work/menu.orig"
check "install with the user's own passkeys entry succeeds" install_sh
check "the user's passkeys entry is untouched" same "$menu" "$work/menu.orig"
check "and install says why" has 'already has its own "passkeys" entry' "$work/out"
uninstall_sh
check "uninstall leaves the user's passkeys entry" same "$menu" "$work/menu.orig"

# Our rows mentioned elsewhere (a comment, a value) don't count as ours ----------------------
new_home
mkdir -p "$(dirname "$menu")"
printf '{\n  // "passkeys" by passkey-push\n  "x": {"label": "passkeys", "action": "passkey-push test"},\n}\n' >"$menu"
cp "$menu" "$work/menu.orig"
check "install next to look-alike lines succeeds" install_sh
check "the look-alike lines stay" eq "$(sed '2,5d' "$menu")" "$(cat "$work/menu.orig")"
uninstall_sh
check "uninstall leaves the look-alike lines" same "$menu" "$work/menu.orig"

# The opening brace may share its line with the first entry ----------------------------------
new_home
mkdir -p "$(dirname "$menu")"
printf '{"a": {"label": "A", "action": "true"}}\n' >"$menu"
check "install on a one-line menu succeeds" install_sh
check "a one-line menu keeps its entry after our rows" eq "$(tail -n1 "$menu")" '"a": {"label": "A", "action": "true"}}'
check "a one-line menu still parses" action_ok passkeys.connect
uninstall_sh
check "uninstall leaves the one-line menu's content" eq "$(tr -d '\n' <"$menu")" '{"a": {"label": "A", "action": "true"}}'

# A menu file without any brace gets a warning, not a broken file ----------------------------
new_home
mkdir -p "$(dirname "$menu")"
echo '// only a comment' >"$menu"
check "install on a menu without a brace succeeds" install_sh
check "a menu without a brace is left as it was" eq "$(cat "$menu")" '// only a comment'
check "a menu without a brace is reported" has "no opening" "$work/out"

# Uninstall that can't write leaves the menu file as it was ----------------------------------
new_home
install_sh
cp "$menu" "$work/menu.installed"
chmod a-w "$menu" "$(dirname "$menu")"
uninstall_sh
chmod u+w "$menu" "$(dirname "$menu")"
check "read-only uninstall: menu unchanged" same "$menu" "$work/menu.installed"
check "read-only uninstall: says what to remove" has "Remove its passkey-push lines yourself" "$work/out"
check "read-only uninstall: no temp file left" eq "$(find "$(dirname "$menu")" -name 'omarchy-menu.jsonc.*' | wc -l)" 0

echo "menu: $passed passed, $failed failed"
((failed == 0))
