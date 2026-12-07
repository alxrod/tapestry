#!/usr/bin/env bash
# The launcher against fakes: a scratch sysfs with XREAL glasses on USB, and stand-ins for
# xreal_ctl.py, the viewer, hyprctl and notify-send that only log. Linux (flock); tools/check.sh
# runs it in its container. Conditions are passed to check() as single-quoted strings.
# shellcheck disable=SC2016
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }

mkdir -p "$tmp/sys/bus/usb/devices/3-6" "$tmp/bin" "$tmp/run"
dev="$tmp/sys/bus/usb/devices/3-6"
echo 3318 >"$dev/idVendor"; echo 3 >"$dev/busnum"; echo 6 >"$dev/devnum"
log="$tmp/calls"
cat >"$tmp/bin/hyprctl" <<STUB
#!/usr/bin/env bash
echo "hyprctl \$*" >>"$log"
STUB
cat >"$tmp/bin/notify-send" <<STUB
#!/usr/bin/env bash
echo "notify \$*" >>"$log"
STUB
cat >"$tmp/ctl" <<STUB
#!/usr/bin/env bash
echo "ctl \$1" >>"$log"
if [[ \$1 == sbs-on ]]; then
  [[ -n \${CTL_ON_SLEEP:-} ]] && sleep "\$CTL_ON_SLEEP"
  echo "sbs-on done" >>"$log"
  echo "\${CTL_OUTCOME:-on}"
  exit "\${CTL_RC:-0}"
fi
echo off
exit "\${CTL_OFF_RC:-0}"
STUB
cat >"$tmp/viewer" <<STUB
#!/usr/bin/env bash
echo "viewer \$*" >>"$log"
eval "\${@: -1}"   # the first-frame command
echo \$\$ >"$tmp/viewer.pid"
if [[ -n \${VIEWER_RUN_FOR:-} ]]; then
  # The real viewer ends its loop on SIGTERM/SIGINT/SIGHUP; VIEWER_IGNORE_TERM plays a hung one.
  trap 'echo "viewer TERM" >>"$log"; [[ -n \${VIEWER_IGNORE_TERM:-} ]] || { echo "viewer exit" >>"$log"; exit 0; }' TERM
  end=\$((SECONDS + VIEWER_RUN_FOR))
  while ((SECONDS < end)); do sleep 0.1; done
fi
echo "viewer exit" >>"$log"
exit 0
STUB
chmod +x "$tmp/bin/"* "$tmp/ctl" "$tmp/viewer"
model="$tmp/model.glb"; : >"$model"
export PATH="$tmp/bin:$PATH" XDG_RUNTIME_DIR="$tmp/run" STEREO_VIEWER_SYSFS="$tmp/sys" \
  STEREO_VIEWER_CTL="$tmp/ctl" STEREO_VIEWER_BIN="$tmp/viewer"
launch() { "$here/launch" DP-3 "$model" 2>>"$tmp/stderr"; }

# Side by side on, the viewer on the connector, its first frame unveils; on exit, sbs-off.
launch
check "sbs-on, then the viewer on the glasses' output" \
  'grep -q "^ctl sbs-on" "$log" && grep -q "^viewer $model --output DP-3 --first-frame-cmd hyprctl tapestry-xreal-unveil$" "$log"'
check "the first frame unveils" 'grep -q "^hyprctl tapestry-xreal-unveil" "$log"'
check "the viewer ending puts the glasses back" '[[ $(grep "^ctl" "$log" | tr "\n" " ") == "ctl sbs-on ctl sbs-off " ]]'
check "a stamp for this attach" '[[ -e $tmp/run/omarchy-canvas/stereo-viewer/attach-3-6-3-6 && ! -e $tmp/run/omarchy-canvas/stereo-viewer/pid ]]'

# Again on the same attach (the plugin reloaded, a re-plug): nothing sent, the veil lifted.
: >"$log"
launch
check "once per attach" '! grep -q "^ctl\|^viewer" "$log" && grep -q "^hyprctl tapestry-xreal-unveil" "$log"'

# A new attach, and the glasses refuse: flat, with a notification, and no sbs-off after.
echo 7 >"$dev/devnum"
: >"$log"
CTL_RC=5 CTL_OUTCOME=refused launch
check "refused: the viewer runs flat" 'grep -q "^viewer $model --output DP-3 --mono " "$log"'
check "refused: a notification says so" 'grep -q "^notify .*3D viewer.*refused" "$log"'
check "refused: no sbs-off" '! grep -q "^ctl sbs-off" "$log"'
check "the old attach's stamp is gone" '[[ ! -e $tmp/run/omarchy-canvas/stereo-viewer/attach-3-6-3-6 ]]'

# Stopped by the plugin (the unplug): the viewer goes, sbs-off runs, the pid file goes.
echo 8 >"$dev/devnum"
: >"$log"
VIEWER_RUN_FOR=30 "$here/launch" DP-3 "$model" 2>>"$tmp/stderr" &
for _ in $(seq 50); do [[ -s $tmp/run/omarchy-canvas/stereo-viewer/pid ]] && grep -q "^viewer" "$log" && break; sleep 0.1; done
kill -TERM "$(cat "$tmp/run/omarchy-canvas/stereo-viewer/pid")"
wait || true
check "stopped: sbs-off after the viewer" '[[ $(grep "^ctl" "$log" | tr "\n" " ") == "ctl sbs-on ctl sbs-off " ]]'
check "stopped: no viewer left" '! kill -0 "$(cat "$tmp/viewer.pid")" 2>/dev/null'

# Nothing built, or no glasses on USB: the veil lifts and nothing is sent.
echo 9 >"$dev/devnum"
: >"$log"
STEREO_VIEWER_BIN="$tmp/missing" launch || true
check "no viewer built: notified, unveiled, nothing sent" \
  'grep -q "^notify" "$log" && grep -q "^hyprctl tapestry-xreal-unveil" "$log" && ! grep -q "^ctl" "$log"'
rm -rf "$dev"
: >"$log"
launch
check "no glasses: unveiled, nothing sent" '! grep -q "^ctl" "$log" && grep -q "^hyprctl tapestry-xreal-unveil" "$log"'

# --- v2: every way out runs sbs-off, after the viewer is gone ----------------------------------
rundir=$tmp/run/omarchy-canvas/stereo-viewer
mkdir -p "$dev"
echo 3318 >"$dev/idVendor"; echo 3 >"$dev/busnum"; echo 10 >"$dev/devnum"
# Start the launcher in the background (by hand: --again, extra viewer args) and wait for the viewer.
start() {
  rm -f "$tmp/viewer.pid"
  : >"$log"
  env --default-signal=INT "$here/launch" --again DP-3 "$model" -- --spin 0 2>>"$tmp/stderr" &
  lpid=$!
  for _ in $(seq 100); do [[ -s $tmp/viewer.pid ]] && break; sleep 0.05; done
}
# The calls in order, on one line.
calls() { grep -E "^(ctl sbs-o|viewer (TERM|exit))" "$log" | tr "\n" " "; }
# Wait (up to 10 s) for a line in the log.
await() { for _ in $(seq 200); do grep -q "$1" "$log" && return 0; sleep 0.05; done; return 1; }
viewer_gone() { ! kill -0 "$(cat "$tmp/viewer.pid")" 2>/dev/null; }

# By hand, again on the same attach, with extra viewer arguments.
VIEWER_RUN_FOR=30 start
check "--again runs on an attach that already ran, with the extra viewer arguments" \
  'grep -q "^viewer $model --output DP-3 --spin 0 --first-frame-cmd hyprctl tapestry-xreal-unveil$" "$log"'
# SIGINT (Ctrl-C) to the launcher: the viewer stops first, then sbs-off.
kill -INT "$lpid" || true; wait "$lpid" || true
check "SIGINT: the viewer stops, then sbs-off" '[[ $(calls) == "ctl sbs-on viewer TERM viewer exit ctl sbs-off " ]]'
check "SIGINT: no viewer, no pid files, no marker" 'viewer_gone && [[ ! -e $rundir/pid && ! -e $rundir/viewer-pid && ! -e $rundir/sbs-active ]]'

# SIGHUP (the terminal closed).
VIEWER_RUN_FOR=30 start
kill -HUP "$lpid" || true; wait "$lpid" || true
check "SIGHUP: the viewer stops, then sbs-off" '[[ $(calls) == *"viewer exit ctl sbs-off "* ]] && viewer_gone'

# `timeout` (SIGTERM to the launcher).
rm -f "$tmp/viewer.pid"; : >"$log"
VIEWER_RUN_FOR=30 timeout 2 "$here/launch" --again DP-3 "$model" 2>>"$tmp/stderr" || true
check "timeout: the viewer stops, then sbs-off" '[[ $(calls) == *"viewer exit ctl sbs-off "* ]] && viewer_gone'

# The viewer killed outright (SIGKILL): the launcher's wait returns, sbs-off runs.
VIEWER_RUN_FOR=30 start
kill -KILL "$(cat "$tmp/viewer.pid")" || true; wait "$lpid" || true
check "viewer SIGKILLed: sbs-off still runs" '[[ $(grep -c "^ctl sbs-off" "$log") == 1 ]] && viewer_gone'

# A viewer that ignores SIGTERM gets SIGKILL, and sbs-off still follows.
STEREO_VIEWER_STOP_WAIT=5 VIEWER_IGNORE_TERM=1 VIEWER_RUN_FOR=30 start
kill -TERM "$lpid" || true; wait "$lpid" || true
check "a hung viewer: SIGKILL after the wait, then sbs-off" \
  'viewer_gone && grep -q "ignored SIGTERM: SIGKILL" "$tmp/stderr" && [[ $(calls) == *"viewer TERM ctl sbs-off "* ]]'

# The launcher itself SIGKILLed: no trap runs, the guard stops the viewer and runs sbs-off.
VIEWER_RUN_FOR=30 start
kill -KILL "$lpid" || true; wait "$lpid" 2>/dev/null || true
await "^ctl sbs-off" || true
check "launcher SIGKILLed: the guard runs sbs-off" 'grep -q "^ctl sbs-off" "$log" && grep -q "the guard runs sbs-off" "$tmp/stderr"'
check "launcher SIGKILLed: the guard stopped the viewer first" '[[ $(calls) == *"viewer exit ctl sbs-off "* ]] && viewer_gone'
for _ in $(seq 100); do [[ -e $rundir/sbs-active ]] || break; sleep 0.05; done
check "launcher SIGKILLed: the marker is gone" '[[ ! -e $rundir/sbs-active ]]'

# A normal exit leaves no guard behind to run sbs-off a second time.
: >"$log"
"$here/launch" --again DP-3 "$model" 2>>"$tmp/stderr"
sleep 0.6
check "a normal exit: sbs-off once" '[[ $(grep -c "^ctl sbs-off" "$log") == 1 ]]'

# Stopped while sbs-on is still running: sbs-on finishes, then sbs-off undoes it.
rm -f "$tmp/viewer.pid"; : >"$log"
CTL_ON_SLEEP=1 "$here/launch" --again DP-3 "$model" 2>>"$tmp/stderr" &
lpid=$!
await "^ctl sbs-on$"
kill -TERM "$lpid" || true; wait "$lpid" || true
check "stopped during sbs-on: sbs-off follows, no viewer" \
  '[[ $(grep -E "^(ctl|sbs-on done)" "$log" | tr "\n" " ") == "ctl sbs-on sbs-on done ctl sbs-off " ]] && ! grep -q "^viewer" "$log"'

# sbs-off restored the ultrawide flag (exit 0): no re-plug notice.
: >"$log"
CTL_OFF_RC=0 "$here/launch" --again DP-3 "$model" 2>>"$tmp/stderr"
check "ultrawide restored: sbs-off ran, no re-plug notice" \
  'grep -q "^ctl sbs-off" "$log" && ! grep -q "^notify" "$log"'

# The restore failed (refused, or still 0 after the wait: exit 7): a notification says to re-plug.
: >"$log"
CTL_OFF_RC=7 "$here/launch" --again DP-3 "$model" 2>>"$tmp/stderr"
check "ultrawide restore failed: a notification says to re-plug" 'grep -q "^notify .*ultrawide.*re-plug" "$log"'

# The same through the guard (the launcher SIGKILLed): restored, no notice; failed, the notice.
for off_rc in 0 7; do
  CTL_OFF_RC=$off_rc VIEWER_RUN_FOR=30 start
  kill -KILL "$lpid" || true; wait "$lpid" 2>/dev/null || true
  await "^ctl sbs-off" || true
  for _ in $(seq 100); do [[ -e $rundir/sbs-active ]] || break; sleep 0.05; done
  if ((off_rc)); then
    check "guard, restore failed: the re-plug notice" 'grep -q "^notify .*ultrawide.*re-plug" "$log"'
  else
    check "guard, restored: no re-plug notice" 'grep -q "^ctl sbs-off" "$log" && ! grep -q "^notify" "$log"'
  fi
done

if ((fail)); then
  echo "--- calls" >&2; cat "$log" >&2
  echo "--- launcher stderr" >&2
  cat "$tmp/stderr" >&2
  echo "launch_test: failed" >&2
  exit 1
fi
echo "launch_test: ok"
