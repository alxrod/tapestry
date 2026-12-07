#!/usr/bin/env bash
# The built viewer, offscreen (SDL's offscreen driver, no display, no glasses, the IMU off):
# - SIGTERM, SIGINT and SIGHUP end its loop cleanly (exit 0, "stopped by a signal"), so the
#   launcher's sbs-off follows a tidy exit;
# - the framebuffer is the size asked for, in pixels: 3840x1080 for the glasses' size;
# - a --neck-debug head pose moves the eyes the way the capture's axes say.
#   tests/viewer_test.sh BUILD_DIR
set -uo pipefail
build=${1:?usage: viewer_test.sh BUILD_DIR}
viewer=$build/stereo-viewer
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
export SDL_VIDEODRIVER=offscreen

for sig in TERM INT HUP; do
  "$viewer" --test-card --imu-mode off --window 64x36 2>"$tmp/$sig.log" &
  pid=$!
  for _ in $(seq 200); do grep -q "first frame out" "$tmp/$sig.log" && break; sleep 0.05; done
  kill -"$sig" "$pid"
  wait "$pid"
  rc=$?
  check "SIG$sig: a clean exit" '((rc == 0)) && grep -q "stopped by a signal" "$tmp/$sig.log"'
done

"$viewer" --test-card --window 3840x1080 --screenshot "$tmp/card.png" 2>"$tmp/card.log"
check "the 3840x1080 test card is 3840x1080 px" \
  'grep -q "first frame out at 3840x1080 px" "$tmp/card.log" && grep -q "saved .* (3840x1080)" "$tmp/card.log"'

"$viewer" --test-card --neck-debug yaw=30 --screenshot "$tmp/yaw.png" 2>"$tmp/yaw.log"
check "--neck-debug yaw=30 (left): the eyes move 5 cm left" 'grep -q "eyes moved -5.0 +0.0 +1.3 cm" "$tmp/yaw.log"'
check "--neck-debug never opens the motion stream" 'grep -q "imu mode neck (debug pose, no stream)" "$tmp/yaw.log"'

"$viewer" --test-card --frames 1 --ipd 63 --screenshot "$tmp/mm.png" 2>/dev/null
check "--ipd in mm (v1's unit) still works" '[[ -s $tmp/mm.png ]]'
"$viewer" --test-card --ipd 0.2 --screenshot "$tmp/bad.png" 2>/dev/null
check "--ipd out of range is refused" '(($? == 2)) && [[ ! -e $tmp/bad.png ]]'

if ((fail)); then
  cat "$tmp"/*.log >&2
  echo "viewer_test: failed" >&2
  exit 1
fi
echo "viewer_test: ok"
