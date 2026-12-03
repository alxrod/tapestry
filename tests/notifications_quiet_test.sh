#!/usr/bin/env bash
# The notifications plugin's change to Omarchy's quiet rule, against the real thing: tapestry's
# shell/notifications/Service.qml, subclassing the installed Omarchy one, run by quickshell on a
# headless sway of its own (its layer surfaces need a compositor) and a private session bus
# (dbus-run-session), with a scratch HOME and runtime dir. It never meets the desktop's
# notification server, shell, compositor or saved notifications.
# Do Not Disturb starts on, from the scratch quiet.json.
#
# A notification the server shows stays up while `notify-send --wait` waits on it; one quiet
# keeps off the screen is closed at once, so notify-send returns. Checks: passkey-push gets through
# Do Not Disturb, another app doesn't, Omarchy's own exception (bare notify-send, critical) still
# does; swapped for Omarchy's own plugin (as `tapestry disable` does), passkey-push is silenced
# again, so the change goes with the plugin; and with Do Not Disturb off everything shows.
#
# Run by hand, like passkey_push/render-panel.sh: needs quickshell, sway, dbus-run-session, gdbus,
# notify-send and an Omarchy install ($OMARCHY_PATH, or /usr/share/omarchy). Skipped without them.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/.." && pwd)
omarchy=${OMARCHY_PATH:-/usr/share/omarchy}

if [[ -z ${NOTIFICATIONS_TEST_BUS:-} ]]; then
  for tool in quickshell sway dbus-run-session notify-send gdbus; do
    if ! command -v "$tool" >/dev/null; then
      echo "(skipped: needs $tool)"
      echo "notifications: 0 passed, 0 failed"
      exit 0
    fi
  done
  if [[ ! -f $omarchy/shell/plugins/notifications/Service.qml ]]; then
    echo "(skipped: needs an Omarchy install at $omarchy)"
    echo "notifications: 0 passed, 0 failed"
    exit 0
  fi
  # Again, inside a private session bus of its own.
  exec env NOTIFICATIONS_TEST_BUS=1 dbus-run-session -- bash "${BASH_SOURCE[0]}" "$@"
fi

work=$(mktemp -d)   # short: the compositor's socket path must fit a unix socket's
shell_pid=""
sway_pid=""
cleanup() {
  [[ -z $shell_pid ]] || kill "$shell_pid" 2>/dev/null
  [[ -z $sway_pid ]] || kill "$sway_pid" 2>/dev/null
  wait 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

mkdir -p "$work/config" "$work/home/.local/state/omarchy/notifications" "$work/run"
chmod 700 "$work/run"
echo '{"dnd":true}' >"$work/home/.local/state/omarchy/notifications/quiet.json"
for item in "$omarchy"/shell/*; do
  [[ $(basename "$item") == "shell.qml" ]] || ln -s "$item" "$work/config/$(basename "$item")"
done
cat >"$work/config/shell.qml" <<EOF
import QtQuick
import Quickshell
import Quickshell.Io

// tapestry's plugin, or Omarchy's own in its place, one at a time, as the shell swaps them.
ShellRoot {
  Loader { id: tapestry; source: "file://$repo/shell/notifications/Service.qml" }
  Loader { id: omarchy; active: false; source: "file://$omarchy/shell/plugins/notifications/Service.qml" }
  IpcHandler {
    target: "test"
    function useOmarchy(): string { tapestry.active = false; omarchy.active = true; return "ok" }
    function useTapestry(): string { omarchy.active = false; tapestry.active = true; return "ok" }
  }
}
EOF

export HOME=$work/home XDG_STATE_HOME=$work/home/.local/state XDG_RUNTIME_DIR=$work/run
export XDG_CONFIG_HOME=$work/home/.config QT_FORCE_STDERR_LOGGING=1
unset WAYLAND_DISPLAY HYPRLAND_INSTANCE_SIGNATURE SWAYSOCK DISPLAY
printf 'output HEADLESS-1 resolution 1920x1080\nswaybg_command -\n' >"$work/sway.conf"
WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
  sway -c "$work/sway.conf" >"$work/sway.log" 2>&1 </dev/null &
sway_pid=$!
for _ in {1..50}; do
  socket=$(find "$work/run" -maxdepth 1 -type s -name 'wayland-*' -printf '%f\n' -quit)
  [[ -n $socket ]] && break
  sleep 0.1
done
if [[ -z $socket ]]; then
  echo "FAIL: the headless sway didn't start"
  tail -n 20 "$work/sway.log"
  echo "notifications: 0 passed, 1 failed"
  exit 1
fi
export WAYLAND_DISPLAY=$socket QT_QPA_PLATFORM=wayland
quickshell -p "$work/config" --no-color >"$work/log" 2>&1 </dev/null &
shell_pid=$!

ipc() { quickshell ipc -p "$work/config" call notifications "$@" 2>/dev/null; }
for _ in {1..100}; do
  [[ $(ipc isDnd) == on ]] && break
  sleep 0.1
done

passed=0
failed=0
check() { # check NAME COMMAND...
  if "${@:2}"; then
    passed=$((passed + 1))
  else
    failed=$((failed + 1))
    echo "FAIL: $1"
  fi
}

# shows ARGS...: notify-send ARGS --wait is still waiting a second later, so the card is up.
# It is closed then, so the next check starts from an empty deck.
shows() {
  timeout 1.5 notify-send --wait "$@" >/dev/null 2>&1
  local status=$?
  ipc dismissAll >/dev/null
  ((status == 124))
}
silenced() { ! shows "$@"; }

if [[ $(ipc isDnd) != on ]]; then
  echo "FAIL: the plugin didn't load with Do Not Disturb on"
  sed -n '1,40p' "$work/log"
  echo "notifications: 0 passed, 1 failed"
  exit 1
fi

check "do not disturb: passkey-push gets through" shows -a passkey-push -u critical -- "Passkey: example.com" "Pushing…"
check "do not disturb: passkey-push gets through at normal urgency too" shows -a passkey-push -- "Passkey: example.com" "Check your phone."
check "do not disturb: passkey-push with a Cancel button gets through" shows -a passkey-push -u critical \
  -A "cancel=Cancel sign-in" -- "Passkey: example.com" "Pushing…"
check "do not disturb: another app is silenced" silenced -a some-chat -u critical -- "Hello" "there"
check "do not disturb: a name like passkey-push isn't enough" silenced -a passkey-push-x -- "Hello" "there"
check "do not disturb: Omarchy's own exception stays" shows -u critical -- "Alert" "critical"
check "do not disturb: a bare normal notify-send is silenced" silenced -- "Note" "normal"

# swap TO: the other plugin in place, back up with Do Not Disturb (still saved on) once it serves.
swap() {
  quickshell ipc -p "$work/config" call test "$1" >/dev/null 2>&1
  local _
  for _ in {1..100}; do
    [[ $(ipc isDnd) == on ]] && gdbus call --session --dest org.freedesktop.Notifications \
      --object-path /org/freedesktop/Notifications \
      --method org.freedesktop.Notifications.GetServerInformation >/dev/null 2>&1 && return 0
    sleep 0.1
  done
  return 1
}

check "swapped for Omarchy's own: it serves" swap useOmarchy
check "Omarchy's own: passkey-push is silenced again (the wrap is gone)" silenced -a passkey-push -- "Passkey: example.com" "Pushing…"
check "Omarchy's own: its exception stays" shows -u critical -- "Alert" "critical"
check "tapestry's again: it serves" swap useTapestry
check "tapestry's again: passkey-push gets through" shows -a passkey-push -- "Passkey: example.com" "Pushing…"
check "tapestry's again: another app is still silenced" silenced -a some-chat -- "Hello" "there"

ipc setDnd off >/dev/null
check "do not disturb off: it reads off" test "$(ipc isDnd)" = off
check "do not disturb off: another app shows" shows -a some-chat -- "Hello" "there"
check "do not disturb off: passkey-push shows" shows -a passkey-push -- "Passkey: example.com" "Pushing…"

if ((failed)); then
  echo "--- quickshell log"
  grep -v '^ *$' "$work/log" | tail -n 40
fi
echo "notifications: $passed passed, $failed failed"
((failed == 0))
