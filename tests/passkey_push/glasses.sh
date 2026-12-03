#!/usr/bin/env bash
# Tests for the watcher on XREAL glasses: which screen shows comes from tapestry's screen file
# (glasses, laptop, or none). On the glasses the QR window stays hidden and a notification takes
# its place, updated with the push's result, closed when the window ends, with a "Cancel sign-in"
# button that closes the hidden window; dismissing it cancels nothing, and the laptop taking
# over brings the window back. A notification the server silences at once (Do Not Disturb), or
# can't show, brings the window back in its place; one dismissed later doesn't. On the laptop nothing changes. Sealed (see lib.sh): hyprctl is a
# fake compositor holding one QR window, notify-send a fake notification server
# (fake-notify-send.py), and the pushes go to fake-ntfy.py on 127.0.0.1.
# shellcheck source-path=SCRIPTDIR source=lib.sh
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

ntfy_port=$(free_port)
dead=$(free_port)
mkdir -p "$work/ntfy" "$work/hypr" "$work/notify"
python3 "$here/fake-ntfy.py" "$ntfy_port" "$work/ntfy" &
pids+=($!)
for _ in {1..50}; do [[ -e $work/ntfy/ready ]] && break; sleep 0.1; done
[[ -e $work/ntfy/ready ]] || { echo "fake ntfy didn't start"; exit 1; }

topic=pk-faketopic0000000000000000
screen=$HOME/.local/state/tapestry/screen
mkdir -p "$(dirname "$screen")"
export FAKE_NOTIFY=$work/notify FAKE_HYPR=$work/hypr
notifications=$work/notify/notifications
address=0x5a17

# Fakes. systemctl names the current fake bridge as the bridge's main process; journalctl logs
# one sign-in. hyprctl knows one window, the QR window in $FAKE_HYPR/window, on the workspace
# named in $FAKE_HYPR/workspace ("special:passkey-push" as tapestry.lua's rule opens it); the
# active workspace is 3. Closing the window ends it with the bridge's cancel, unless
# $FAKE_HYPR/stalls says it is hidden and not drawing: then it ends once it is moved to 3.
fake systemctl "[[ \$* == '--user show -p MainPID --value cable-uhid-bridge.service' ]] && cat '$work/bridge-pid'"
fake journalctl 'echo "caBLE QR code received for example.com"'
fake notify-send "exec python3 '$here/fake-notify-send.py' \"\$@\""
# shellcheck disable=SC2016 # expands when the fake runs
fake hyprctl '
window=$(cat "$FAKE_HYPR/window" 2>/dev/null)
case $1 in
  clients)
    if [[ -n $window ]] && kill -0 "$window" 2>/dev/null; then
      printf "[{\"address\":\"0x5a17\",\"pid\":%s,\"class\":\"cable-uhid-bridge\",\"workspace\":{\"name\":\"%s\"}}]\n" \
        "$window" "$(cat "$FAKE_HYPR/workspace")"
    else
      echo "[]"
    fi ;;
  activeworkspace) echo "{\"id\":3,\"name\":\"3\"}" ;;
  dispatch)
    case $2 in
      *window.close*)
        if [[ -e $FAKE_HYPR/stalls ]]; then touch "$FAKE_HYPR/close-pending"; else kill "$window"; fi ;;
      *window.move*special:passkey-push*) echo special:passkey-push >"$FAKE_HYPR/workspace" ;;
      *window.move*\"3\"*)
        echo 3 >"$FAKE_HYPR/workspace"
        [[ ! -e $FAKE_HYPR/close-pending ]] || kill "$window" ;;
    esac ;;
esac'

# start_bridge: a fake bridge whose child carries the QR window's arguments, as
# cable-uhid-bridge's does. Sets $window; the window starts on WORKSPACE.
start_bridge() {
  local bridge
  rm -f "$work/hypr/stalls" "$work/hypr/close-pending"
  echo "${1:-special:passkey-push}" >"$work/hypr/workspace"
  bash -c 'python3 -c "import time; time.sleep(300)" --ui --rp example.com --url FIDO:/0123456789 & wait' >/dev/null 2>&1 &
  bridge=$!
  pids+=("$bridge")
  window=""
  for _ in {1..50}; do window=$(pgrep -P "$bridge") && break; sleep 0.1; done
  pids+=("$window")
  echo "$bridge" >"$work/bridge-pid"
  echo "$window" >"$work/hypr/window"
}

# watch ENV...: the watcher in the background, its output in $work/out. Marks where this sign-in's
# calls and notifications start.
watch() {
  calls_from=$(($(lines "$FAKE_CALLS") + 1))
  shown_from=$(($(lines "$notifications") + 1))
  : >"$work/notify/events"
  env NTFY_TOPIC=$topic "$@" "$script" watch >"$work/out" 2>&1 &
  watcher=$!
}
ntfy_ok=("NTFY_SERVER=http://127.0.0.1:$ntfy_port")

calls() { tail -n +"$calls_from" "$FAKE_CALLS"; }
dispatched() { calls | grep -F "hyprctl dispatch $1" >/dev/null; }
shown() { tail -n +"$shown_from" "$notifications" 2>/dev/null; } # this sign-in's notifications
shown_count() { shown | wc -l; }
nth() { shown | sed -n "$1p" | python3 -c 'import json,sys; print(eval(sys.argv[1], {}, json.load(sys.stdin)))' "$2"; }
until_true() { # until_true SECONDS COMMAND...: wait for COMMAND to succeed
  local end=$((SECONDS + $1))
  shift
  until "$@"; do ((SECONDS < end)) || return 1; sleep 0.1; done
}
watcher_done() { ! kill -0 "$watcher" 2>/dev/null; }
at_least() { (($(shown_count) >= $1)); }
alive() { kill -0 "$1" 2>/dev/null; }
gone() { ! alive "$1"; }
banner_id() { nth 1 id; }
shown_again() { dispatched "hl.dsp.window.move({ workspace = \"3\", follow = false, window = \"address:$address\" })"; }

# Laptop, and no screen file: as before -------------------------------------------------------
for mode in laptop none; do
  if [[ $mode == laptop ]]; then echo laptop >"$screen"; else rm -f "$screen"; fi
  start_bridge 1
  before_ntfy=$(lines "$work/ntfy/published")
  watch "${ntfy_ok[@]}"
  check "$mode: the watcher doesn't wait for the window" until_true 10 watcher_done
  check "$mode: sent" has "passkey-push: sent link for example.com via ntfy" "$work/out"
  check "$mode: ntfy got the link" eq "$(last "$work/ntfy/published" 'r["click"]')" "FIDO:/0123456789"
  check "$mode: one push" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
  check "$mode: no notification on the laptop" eq "$(calls | grep -c '^notify-send')" 0
  check "$mode: the window left alone" eq "$(calls | grep -c '^hyprctl dispatch')" 0
  check "$mode: the window still open" alive "$window"
  kill "$window"
done

# Glasses: the rule hid the window, the push goes out ------------------------------------------
echo glasses >"$screen"
start_bridge
before_ntfy=$(lines "$work/ntfy/published")
watch "${ntfy_ok[@]}"
check "glasses: the watcher tells tapestry.lua at start" has \
  "hyprctl eval if tapestry_screen_changed then tapestry_screen_changed() end" "$FAKE_CALLS"
check "glasses: a notification shows" until_true 10 at_least 1
check "glasses: it names the site" eq "$(nth 1 summary)" "Passkey: example.com"
check "glasses: it says the push is on its way" eq "$(nth 1 body)" "Pushing a notification to your phone…"
check "glasses: it stays up until the sign-in ends" eq "$(nth 1 urgency)" critical
check "glasses: it has Cancel sign-in" eq "$(nth 1 actions)" "['cancel=Cancel sign-in']"
check "glasses: updated in place when the push is out" until_true 10 at_least 2
check "glasses: the update replaces it" eq "$(nth 2 replace)" "$(banner_id)"
check "glasses: the update says to check the phone" eq "$(nth 2 body)" "Check your phone."
check "glasses: and keeps Cancel sign-in" eq "$(nth 2 actions)" "['cancel=Cancel sign-in']"
check "glasses: the push went out" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
check "glasses: ntfy got the link" eq "$(last "$work/ntfy/published" 'r["click"]')" "FIDO:/0123456789"
until_true 5 has "sent link for example.com via ntfy" "$work/out"
check "glasses: logged as sent" has "passkey-push: sent link for example.com via ntfy" "$work/out"
sleep 0.5
check "glasses: hidden by the rule, so not moved" eq "$(calls | grep -c 'window.move')" 0
check "glasses: the window isn't closed" alive "$window"
check "glasses: the watcher waits for the sign-in" alive "$watcher"
kill "$window"
check "glasses: the window ending ends the watcher's wait" until_true 10 watcher_done
check "glasses: the notification says the sign-in ended" eq "$(nth 3 body) $(nth 3 replace) $(nth 3 urgency)" \
  "Sign-in ended. $(banner_id) low"
check "glasses: briefly, with no button" eq "$(nth 3 actions)" "[]"
check "glasses: then it closes" has_line "closed $(banner_id)" "$work/notify/events"
check "glasses: three notifications, all the same one" eq "$(shown_count)" 3

# Glasses without the rule: the watcher hides the window itself --------------------------------
start_bridge 1
watch "${ntfy_ok[@]}"
moved() { dispatched "hl.dsp.window.move({ workspace = \"special:passkey-push\", follow = false, window = \"address:$address\" })"; }
check "no rule: the window is moved to the hidden workspace" until_true 10 moved
check "no rule: not closed" alive "$window"
check "no rule: not focused" eq "$(calls | grep -c 'hl.dsp.focus')" 0
kill "$window"
check "no rule: done when the window ends" until_true 10 watcher_done

# Glasses, the push failing: the notification says why -------------------------------------------
start_bridge
watch NTFY_SERVER="http://127.0.0.1:$dead"
check "push failing: the notification is updated" until_true 15 at_least 2
check "push failing: it says why" eq "$(nth 2 body)" \
  "Couldn't push to your phone. ntfy: publishing to http://127.0.0.1:$dead failed."
check "push failing: Cancel sign-in stays" eq "$(nth 2 actions)" "['cancel=Cancel sign-in']"
check "push failing: logged" until_true 5 has "no app got the link for example.com" "$work/out"
kill "$window"
check "push failing: done when the window ends" until_true 10 watcher_done

# Cancel sign-in: closes the hidden window, which the bridge counts as a cancel ------------------
start_bridge
watch "${ntfy_ok[@]}"
until_true 10 at_least 2
echo cancel >"$work/notify/$(banner_id)"
check "cancel: the window ends" until_true 10 gone "$window"
check "cancel: by closing it, as its own Cancel button does" \
  dispatched "hl.dsp.window.close({ window = \"address:$address\" })"
check "cancel: not killed" eq "$(calls | grep -c 'window.kill')" 0
check "cancel: logged" until_true 5 has "passkey-push: cancelling the sign-in for example.com" "$work/out"
check "cancel: the watcher is done" until_true 10 watcher_done
check "cancel: no notification comes back" eq "$(shown_count)" 2

# A hidden window that isn't drawing acts on the close only once shown --------------------------
start_bridge
touch "$work/hypr/stalls"
watch "${ntfy_ok[@]}"
until_true 10 at_least 2
echo cancel >"$work/notify/$(banner_id)"
check "cancel, not drawing: closed first" until_true 5 dispatched "hl.dsp.window.close"
check "cancel, not drawing: still there" alive "$window"
check "cancel, not drawing: then shown, so it closes" until_true 10 gone "$window"
check "cancel, not drawing: shown on the workspace in front" \
  dispatched "hl.dsp.window.move({ workspace = \"3\", follow = false, window = \"address:$address\" })"
check "cancel, not drawing: the watcher is done" until_true 10 watcher_done

# Dismissing the notification cancels nothing, and shows nothing ---------------------------------
# By hand, so well after it showed: sooner than SILENCED_WITHIN_MS counts as silenced (below).
start_bridge
watch "${ntfy_ok[@]}"
until_true 10 at_least 2
sleep 1.2
echo dismiss >"$work/notify/$(banner_id)"
sleep 1.5
check "dismissed: the window isn't closed" alive "$window"
check "dismissed: no close sent" eq "$(calls | grep -c 'window.close')" 0
check "dismissed: the window stays hidden" eq "$(calls | grep -c 'window.move')" 0
check "dismissed: not focused" eq "$(calls | grep -c 'hl.dsp.focus')" 0
check "dismissed: not taken for silenced" lacks "silenced" "$work/out"
check "dismissed: the watcher waits on" alive "$watcher"
kill "$window"
check "dismissed: done when the window ends" until_true 10 watcher_done
check "dismissed: the notification doesn't come back" eq "$(shown_count)" 2

# The server silences the notification at once (Do Not Disturb): the window comes back instead --
start_bridge
touch "$work/notify/silence"
watch "${ntfy_ok[@]}"
check "silenced: the notification was tried" until_true 10 at_least 1
check "silenced: and closed at once by the server" until_true 5 has_line "closed $(banner_id) reason 2" "$work/notify/events"
check "silenced: the window is shown on the workspace in front" until_true 10 shown_again
check "silenced: and focused" until_true 5 dispatched "hl.dsp.focus({ window = \"address:$address\" })"
check "silenced: logged" until_true 5 has \
  "passkey-push: the notification for example.com was silenced (Do Not Disturb or a fullscreen window?); showing the QR window" "$work/out"
check "silenced: the push still goes out" until_true 10 has "passkey-push: sent link for example.com via ntfy" "$work/out"
sleep 0.5
check "silenced: shown once" eq "$(calls | grep -c 'window.move')" 1
check "silenced: not closed" eq "$(calls | grep -c 'window.close')" 0
check "silenced: the sign-in goes on" alive "$window"
check "silenced: the watcher waits on" alive "$watcher"
check "silenced: no update tried" eq "$(shown_count)" 1
kill "$window"
check "silenced: done when the window ends" until_true 10 watcher_done
check "silenced: nothing tried at the end" eq "$(shown_count)" 1
rm -f "$work/notify/silence"

# No notification server at all: the same ---------------------------------------------------------
start_bridge
touch "$work/notify/broken"
watch "${ntfy_ok[@]}"
check "no server: the window is shown on the workspace in front" until_true 10 shown_again
check "no server: logged" until_true 5 has "passkey-push: the notification for example.com was silenced" "$work/out"
check "no server: the sign-in goes on" alive "$window"
kill "$window"
check "no server: done when the window ends" until_true 10 watcher_done
rm -f "$work/notify/broken"

# The laptop takes over while the window is hidden: it comes back ------------------------------
start_bridge
watch "${ntfy_ok[@]}"
until_true 10 at_least 2
echo laptop >"$screen"
check "laptop takes over: the window is shown on the workspace in front" until_true 10 shown_again
check "laptop takes over: and focused" until_true 5 dispatched "hl.dsp.focus({ window = \"address:$address\" })"
check "laptop takes over: the notification says where the QR code went" until_true 5 at_least 3
check "laptop takes over: briefly" eq "$(nth 3 body) $(nth 3 urgency)" "The QR code is on the laptop screen. low"
check "laptop takes over: then closes" until_true 5 has_line "closed $(banner_id)" "$work/notify/events"
check "laptop takes over: the watcher is done" until_true 10 watcher_done
check "laptop takes over: the sign-in goes on" alive "$window"
check "laptop takes over: not closed" eq "$(calls | grep -c 'window.close')" 0
kill "$window"

# No secret anywhere ---------------------------------------------------------------------------
check "the topic is in no command line" lacks "$topic" "$FAKE_CALLS"
check "the topic is in no notification" lacks "$topic" "$notifications"
check "the topic is in no output" lacks "$topic" "$work/out"

finish glasses
