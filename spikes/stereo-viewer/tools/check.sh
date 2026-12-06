#!/usr/bin/env bash
# Build the viewer, run its tests, and render screenshots, in a Linux arm64 container with Debian's
# SDL3 and Mesa's software renderer under Xvfb. No glasses, no GPU and no Omarchy needed.
#   spikes/stereo-viewer/tools/check.sh        results in spikes/stereo-viewer/screenshots/
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
repo=$(cd -- "$here/../.." && pwd)  # the whole checkout: xreal_ctl.py loads libexec/xreal-ultrawide
image=tapestry-stereo-viewer-check
if ! docker image inspect "$image" >/dev/null 2>&1; then
  docker build --platform linux/arm64 -t "$image" -f "$here/tools/Dockerfile" "$here/tools"
fi
mkdir -p "$here/screenshots"
docker run --rm --platform linux/arm64 -v "$repo:/repo:ro" -v "$here/screenshots:/shots" "$image" bash -euo pipefail -c '
  ln -s /repo/spikes/stereo-viewer /src
  cmake -S /src -B /tmp/build -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build /tmp/build --parallel 4 2>&1 | grep -E "warning|error" || true
  ctest --test-dir /tmp/build --output-on-failure | tail -n 4
  python3 -B -I /src/tests/xreal_ctl_test.py 2>&1 | tail -n 3
  bash /src/tests/launch_test.sh | tail -n 1
  export SDL_VIDEO_DRIVER=x11 LIBGL_ALWAYS_SOFTWARE=1
  shot() { xvfb-run -a -s "-screen 0 4000x1200x24" /tmp/build/stereo-viewer --no-imu "$@" 2>&1 | grep -E "saved|could not|error|GL " ; }
  shot /src/models/knot.glb --preview --screenshot /shots/knot-preview-sbs.png
  shot /src/models/knot.glb --preview --anaglyph --screenshot /shots/knot-preview-anaglyph.png
  shot /src/models/steps.obj --preview --screenshot /shots/steps-preview-sbs.png
  shot --test-card --preview --screenshot /shots/test-card-preview-sbs.png
  shot --test-card --window 3840x1080 --screenshot /shots/test-card-full-3840x1080.png
  shot /src/models/knot.glb --mono --window 1920x1080 --screenshot /shots/knot-mono-1920x1080.png
'
ls -1 "$here/screenshots"
