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
[[ \$1 == sbs-on ]] && { echo "\${CTL_OUTCOME:-on}"; exit "\${CTL_RC:-0}"; }
echo off
STUB
cat >"$tmp/viewer" <<STUB
#!/usr/bin/env bash
echo "viewer \$*" >>"$log"
eval "\${@: -1}"   # the first-frame command
echo \$\$ >"$tmp/viewer.pid"
[[ -n \${VIEWER_RUN_FOR:-} ]] && exec sleep "\$VIEWER_RUN_FOR"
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

if ((fail)); then
  cat "$tmp/stderr" >&2
  echo "launch_test: failed" >&2
  exit 1
fi
echo "launch_test: ok"
