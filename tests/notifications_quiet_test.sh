#!/usr/bin/env bash
# The notifications plugin's change to Omarchy's quiet rule, against the real thing: tapestry's
# shell/notifications/Service.qml, subclassing the installed Omarchy one, run by quickshell on a
# headless sway of its own (its layer surfaces need a compositor) and a private session bus
# (dbus-run-session), with a scratch HOME and runtime dir. It never meets the desktop's
# notification server, shell, compositor or saved notifications.
# Do Not Disturb starts on, from the scratch quiet.json.
#
# It runs twice, once per way the plugin's files can be loaded:
# - "omarchy shell", as the desktop does: quickshell's config root is (a copy of) Omarchy's shell
#   directory, the entry file carries shell.qml's `//@ pragma` lines (OmarchyLoadPatch loads
#   Omarchy's files under qs:// URLs), and the plugin, outside the root as under
#   ~/.config/omarchy/plugins, is made with Qt.createComponent on its file:// URL, as
#   omarchy-shell's ensureService does. Its imports name the copy, as the installed plugin's name
#   /usr/share/omarchy/shell.
# - "file urls": a config root of its own and no pragma, so every file loads as file://.
# A fix that holds for only one of them fails the other.
#
# A notification the server shows stays up while `notify-send --wait` waits on it; one quiet
# keeps off the screen is closed at once, so notify-send returns. Checks: passkey-push gets through
# Do Not Disturb, another app doesn't, Omarchy's own exception (bare notify-send, critical) still
# does; swapped for Omarchy's own plugin (as `tapestry disable` does), passkey-push is silenced
# again, so the change goes with the plugin; and with Do Not Disturb off everything shows.
#
# Run by hand, like passkey_push/render-panel.sh: needs quickshell, sway, dbus-run-session, gdbus,
# notify-send and an Omarchy install ($OMARCHY_PATH, or /usr/share/omarchy). Skipped without them.
# NOTIFICATIONS_TEST_SERVICE checks another Service.qml in place of the checkout's.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd "$here/.." && pwd)
omarchy=${OMARCHY_PATH:-/usr/share/omarchy}
service=${NOTIFICATIONS_TEST_SERVICE:-$repo/shell/notifications/Service.qml}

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
stop() {
  [[ -z $shell_pid ]] || kill "$shell_pid" 2>/dev/null
  [[ -z $sway_pid ]] || kill "$sway_pid" 2>/dev/null
  wait 2>/dev/null
  shell_pid="" sway_pid=""
}
cleanup() {
  stop
  rm -rf "$work"
}
trap cleanup EXIT

passed=0
failed=0
layout=""
check() { # check NAME COMMAND...
  if "${@:2}"; then
    passed=$((passed + 1))
  else
    failed=$((failed + 1))
    echo "FAIL: $layout: $1"
  fi
}

# entry ROOT PLUGIN_URL OMARCHY_URL [PRAGMAS]: the test shell's entry file, in ROOT. It holds one
# notification service at a time, tapestry's or Omarchy's own, and swaps them as the shell does:
# the old one goes, then the other is made from its entry point's file:// URL.
entry() {
  cat >"$1/tapestry-quiet-test.qml" <<EOF
${4:-}
import QtQuick
import Quickshell
import Quickshell.Io

ShellRoot {
  id: root
  property var service: null
  property string next: ""

  function load(url) {
    var comp = Qt.createComponent(url, Component.PreferSynchronous)
    if (comp.status !== Component.Ready) {
      console.warn("tapestry-quiet-test: " + url + ": " + comp.errorString())
      comp.destroy()
      return
    }
    service = comp.createObject(null)
    comp.destroy()
  }
  function swap(url) {
    if (service) service.destroy()
    service = null
    next = url
    later.restart()
    return "ok"
  }
  Timer { id: later; interval: 200; onTriggered: root.load(root.next) }
  Component.onCompleted: load("$2")

  IpcHandler {
    target: "test"
    function useOmarchy(): string { return root.swap("$3") }
    function useTapestry(): string { return root.swap("$2") }
  }
}
EOF
}

ipc() { quickshell ipc -p "$entry_file" call notifications "$@" 2>/dev/null; }

# start ROOT STATE: sway and quickshell on ROOT's entry file, with a fresh HOME and runtime dir in
# STATE, back once the service reads Do Not Disturb on (from the scratch quiet.json).
start() {
  local root=$1 state=$2 socket="" _
  mkdir -p "$state/home/.local/state/omarchy/notifications" "$state/run"
  chmod 700 "$state/run"
  echo '{"dnd":true}' >"$state/home/.local/state/omarchy/notifications/quiet.json"
  export HOME=$state/home XDG_STATE_HOME=$state/home/.local/state XDG_RUNTIME_DIR=$state/run
  export XDG_CONFIG_HOME=$state/home/.config QT_FORCE_STDERR_LOGGING=1
  unset WAYLAND_DISPLAY HYPRLAND_INSTANCE_SIGNATURE SWAYSOCK DISPLAY QT_QPA_PLATFORM
  printf 'output HEADLESS-1 resolution 1920x1080\nswaybg_command -\n' >"$state/sway.conf"
  WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
    sway -c "$state/sway.conf" >"$state/sway.log" 2>&1 </dev/null &
  sway_pid=$!
  for _ in {1..50}; do
    socket=$(find "$state/run" -maxdepth 1 -type s -name 'wayland-*' -printf '%f\n' -quit)
    [[ -n $socket ]] && break
    sleep 0.1
  done
  if [[ -z $socket ]]; then
    echo "FAIL: $layout: the headless sway didn't start"
    tail -n 20 "$state/sway.log"
    return 1
  fi
  export WAYLAND_DISPLAY=$socket QT_QPA_PLATFORM=wayland
  entry_file=$root/tapestry-quiet-test.qml
  quickshell -p "$entry_file" --no-color >"$state/log" 2>&1 </dev/null &
  shell_pid=$!
  for _ in {1..100}; do
    [[ $(ipc isDnd) == on ]] && return 0
    sleep 0.1
  done
  echo "FAIL: $layout: the plugin didn't load with Do Not Disturb on"
  return 1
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

# swap TO: the other plugin in place, back up with Do Not Disturb (still saved on) once it serves.
swap() {
  quickshell ipc -p "$entry_file" call test "$1" >/dev/null 2>&1
  sleep 0.3
  local _
  for _ in {1..100}; do
    [[ $(ipc isDnd) == on ]] && gdbus call --session --dest org.freedesktop.Notifications \
      --object-path /org/freedesktop/Notifications \
      --method org.freedesktop.Notifications.GetServerInformation >/dev/null 2>&1 && return 0
    sleep 0.1
  done
  return 1
}

cases() {
  check "do not disturb: passkey-push gets through" shows -a passkey-push -u critical -- "Passkey: example.com" "Pushing…"
  check "do not disturb: passkey-push gets through at normal urgency too" shows -a passkey-push -- "Passkey: example.com" "Check your phone."
  check "do not disturb: passkey-push with a Cancel button gets through" shows -a passkey-push -u critical \
    -A "cancel=Cancel sign-in" -- "Passkey: example.com" "Pushing…"
  check "do not disturb: another app is silenced" silenced -a some-chat -u critical -- "Hello" "there"
  check "do not disturb: a name like passkey-push isn't enough" silenced -a passkey-push-x -- "Hello" "there"
  check "do not disturb: Omarchy's own exception stays" shows -u critical -- "Alert" "critical"
  check "do not disturb: a bare normal notify-send is silenced" silenced -- "Note" "normal"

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
}

# run LAYOUT ROOT STATE PLUGIN_URL OMARCHY_URL [PRAGMAS]
run() {
  layout=$1
  local before=$failed
  entry "$2" "$4" "$5" "${6:-}"
  if start "$2" "$3"; then
    cases
  else
    failed=$((failed + 1))
  fi
  if ((failed > before)); then
    echo "--- $layout: quickshell log"
    grep -v '^ *$' "$3/log" | grep -v 'quickshell.qmlscanner' | tail -n 40
  fi
  stop
}

# As the desktop: Omarchy's shell directory as the config root (a copy, to add the entry file),
# with shell.qml's pragmas, and the plugin outside it.
mkdir -p "$work/omarchy" "$work/plugin/tapestry.notifications"
cp -r "$omarchy/shell" "$work/omarchy/shell"
plugin=$work/plugin/tapestry.notifications/Service.qml
sed "s#/usr/share/omarchy/shell#$work/omarchy/shell#g" "$service" >"$plugin"
run "omarchy shell" "$work/omarchy/shell" "$work/a" "file://$plugin" \
  "file://$work/omarchy/shell/plugins/notifications/Service.qml" \
  "$(grep '^//@ pragma' "$omarchy/shell/shell.qml")"

# Everything as file:// URLs: a config root of its own (Omarchy's shell linked into it, for
# qs.Commons), no pragma, the plugin and Omarchy's files where they are.
mkdir -p "$work/config"
for item in "$omarchy"/shell/*; do
  [[ $(basename "$item") == "shell.qml" ]] || ln -s "$item" "$work/config/$(basename "$item")"
done
run "file urls" "$work/config" "$work/b" "file://$service" \
  "file://$omarchy/shell/plugins/notifications/Service.qml"

echo "notifications: $passed passed, $failed failed"
((failed == 0))
