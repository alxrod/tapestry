# Sourced by each passkey-push test: a sealed run.
#   - HOME and XDG_CONFIG_HOME are a scratch folder ($work/home), removed at exit, and no
#     desktop session variables are left (Wayland, D-Bus, Hyprland).
#   - Fakes come first on PATH for everything that would reach the user's services, the desktop
#     or the shell: systemctl, journalctl, omarchy, omarchy-shell, notify-send, hyprctl, the
#     terminal launcher, sudo and pacman. Each records its call in $FAKE_CALLS. Tests replace
#     some with fakes that answer.
#   - curl, openssl, od and tr are recorders that pass through to the real tool, so tests can
#     check no topic or key is ever in a command line. curl reaches only 127.0.0.1 (the fake
#     ntfy and Bark servers): anything else goes to a proxy on a closed loopback port.
#   - PASSKEY_PUSH_SHARE is $share, a copy of what the package installs to /usr/share/passkey-push
#     (plugin/, chromium-extension/), which tests may change.
# Defines $here, $repo, $src (passkey-push/ in the repo), $script, $work, $share, $pids (killed
# at exit), check() and the small predicates the tests share.
# shellcheck shell=bash disable=SC2034,SC2016
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/../.." && pwd)
src=$repo/passkey-push
script=$src/passkey-push
work=$(mktemp -d)
pids=()
cleanup() {
  ((${#pids[@]} == 0)) || kill "${pids[@]}" 2>/dev/null
  chmod -R u+w "$work" 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

export HOME=$work/home XDG_CONFIG_HOME=$work/home/.config
unset XDG_STATE_HOME XDG_DATA_HOME XDG_RUNTIME_DIR DBUS_SESSION_BUS_ADDRESS WAYLAND_DISPLAY DISPLAY \
  HYPRLAND_INSTANCE_SIGNATURE OMARCHY_PATH
unset NTFY_TOPIC NTFY_SERVER BARK_KEY BARK_SERVER BARK_ENCRYPTION_KEY PASSKEY_PUSH_PAIR_TIMEOUT
export LC_ALL=C
mkdir -p "$HOME" "$work/bin"

share=$work/share
mkdir -p "$share"
cp -r "$src/plugin" "$src/chromium-extension" "$share/"
chmod -R u+w "$share"
export PASSKEY_PUSH_SHARE=$share

# Loopback only. curl honours these, also for URLs it reads from a config file (-K).
blackhole=http://127.0.0.1:9
export http_proxy=$blackhole https_proxy=$blackhole HTTPS_PROXY=$blackhole ALL_PROXY=$blackhole \
  all_proxy=$blackhole no_proxy=127.0.0.1,localhost NO_PROXY=127.0.0.1,localhost

export FAKE_CALLS=$work/calls
: >"$FAKE_CALLS"
fake() { # fake NAME [BODY]: a command that records its call in $FAKE_CALLS, then runs BODY
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$FAKE_CALLS"\n%s\n' "$1" "${2:-}" >"$work/bin/$1"
  chmod +x "$work/bin/$1"
}
sealed_commands=(systemctl journalctl omarchy omarchy-shell notify-send hyprctl sudo pacman
  omarchy-launch-floating-terminal-with-presentation)
for cmd in "${sealed_commands[@]}"; do fake "$cmd"; done
for tool in curl openssl od tr; do
  real=$(command -v "$tool") || { echo "$tool is needed to run the tests"; exit 1; }
  printf '#!/usr/bin/env bash\nprintf "%%s\\n" "%s $*" >>"%s"\nexec %q "$@"\n' "$tool" "$work/argv" "$real" >"$work/bin/$tool"
  chmod +x "$work/bin/$tool"
done
export PATH=$work/bin:$PATH

# sealed: every command that could reach the real session resolves to a fake here.
sealed() {
  local cmd
  for cmd in "${sealed_commands[@]}" curl; do
    [[ $(command -v "$cmd") == "$work/"* ]] || { echo "not sealed: $cmd is $(command -v "$cmd")"; return 1; }
  done
  [[ $HOME == "$work/"* && $XDG_CONFIG_HOME == "$work/"* ]]
}
sealed || exit 1

passed=0
failed=0
check() { # description, command...
  local what=$1
  shift
  if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
eq() { [[ $1 == "$2" ]]; }
has() { grep -qF -- "$1" "$2" 2>/dev/null; } # has TEXT FILE
has_line() { grep -qxF -- "$1" "$2" 2>/dev/null; }
lacks() { ! grep -qF -- "$1" "$2" 2>/dev/null; }
same() { cmp -s "$1" "$2"; }
missing() { [[ ! -e $1 ]]; }
lines() { if [[ -e $1 ]]; then wc -l <"$1"; else echo 0; fi; }
mode() { stat -c %a "$1"; }
free_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }
# last FILE EXPR: EXPR (Python, over the last JSON line as r) of FILE.
last() { python3 -c 'import json,sys; r=json.loads(open(sys.argv[1]).read().splitlines()[-1]); print(eval(sys.argv[2]))' "$1" "$2"; }

# finish NAME: the summary line, and the exit status.
finish() {
  check "still sealed at the end" sealed
  echo "$1: $passed passed, $failed failed"
  ((failed == 0))
}
