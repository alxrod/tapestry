#!/usr/bin/env bash
# install.sh writes the ntfy topic to ~/.config/passkey-push/env and keeps every other line
# there (the Bark settings `passkey-push pair` saves, NTFY_SERVER, the user's own), mode 600;
# uninstall.sh removes the file. Runs the real install.sh and uninstall.sh against a temp HOME
# with fake pacman, ldd, systemctl, pgrep, sudo, curl, omarchy and omarchy-shell that only
# record their calls, and fake keys.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
pkg=$(cd "$here/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

passed=0
failed=0
check() { # description, command...
  local what=$1
  shift
  if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
eq() { [[ $1 == "$2" ]]; }
has() { grep -qF -- "$1" "$2" 2>/dev/null; }
missing() { [[ ! -e $1 ]]; }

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
export FAKE_CALLS=$work/calls PATH=$work/bin:$PATH HOME=$work/home
unset XDG_CONFIG_HOME NTFY_TOPIC NTFY_SERVER BARK_KEY BARK_SERVER BARK_ENCRYPTION_KEY
env_file=$HOME/.config/passkey-push/env

install_sh() { "$pkg/install.sh" </dev/null >"$work/out" 2>&1 || { echo "install.sh failed:"; cat "$work/out"; return 1; }; }
mode() { stat -c %a "$1"; }
lacks_re() { ! grep -qE -- "$1" "$2"; } # lacks_re ERE FILE
new_topic_only() { [[ $(cat "$env_file") =~ ^NTFY_TOPIC=pk-[0-9a-f]{24}$ ]]; }
topic_then_bark_line() {
  [[ $(sed -n 1p "$env_file") == NTFY_TOPIC=pk-* && $(sed -n 2p "$env_file") == BARK_KEY=FakeDeviceKey23456789ab &&
    $(wc -l <"$env_file") -eq 2 ]]
}

# A first install makes a topic, and nothing else.
check "first install succeeds" install_sh
check "first install: a new topic" new_topic_only
check "first install: mode 600" eq "$(mode "$env_file")" 600
topic=$(sed -n 's/^NTFY_TOPIC=//p' "$env_file")

# Bark set up since (as pairing saves it), a self-hosted ntfy and a line of the user's own.
cat >>"$env_file" <<'EOF'
NTFY_SERVER=https://ntfy.example.org
# my own note
BARK_KEY=FakeDeviceKey23456789ab
BARK_SERVER=https://bark.example.org
BARK_ENCRYPTION_KEY=fakeencryptionkey234567890abcdef
EOF
cp "$env_file" "$work/env.before"
check "re-install succeeds" install_sh
check "re-install keeps the file as it was, topic and all" cmp -s "$env_file" "$work/env.before"
check "re-install: still mode 600" eq "$(mode "$env_file")" 600

# NTFY_TOPIC from the environment (another laptop's topic) replaces only the topic.
other=pk-faketopic0000000000000000
check "install with NTFY_TOPIC succeeds" env NTFY_TOPIC=$other "$pkg/install.sh" </dev/null >"$work/out" 2>&1
check "the given topic comes first" eq "$(head -n 1 "$env_file")" "NTFY_TOPIC=$other"
check "one topic line" eq "$(grep -c '^NTFY_TOPIC=' "$env_file")" 1
check "every other line kept, in order" eq "$(tail -n +2 "$env_file")" "$(tail -n +2 "$work/env.before")"
check "the old topic is gone" lacks_re "^NTFY_TOPIC=$topic\$" "$env_file"
check "install never prints the Bark keys" lacks_re "FakeDeviceKey|fakeencryptionkey" "$work/out"

# A file with no trailing newline and no topic keeps its line whole.
printf 'BARK_KEY=FakeDeviceKey23456789ab' >"$env_file"
check "install on a Bark-only file succeeds" install_sh
check "it adds a topic and keeps the Bark line whole" topic_then_bark_line

# uninstall.sh removes the file, Bark settings and all.
"$pkg/uninstall.sh" </dev/null >"$work/out" 2>&1
check "uninstall removes the env file" missing "$env_file"
check "uninstall removes its directory" missing "$HOME/.config/passkey-push"
check "uninstall mentions Bark" has "delete Bark" "$work/out"

echo "env file: $passed passed, $failed failed"
((failed == 0))
