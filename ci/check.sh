#!/usr/bin/env bash
# Every check for tapestry. CI runs exactly this.
#   ci/check.sh            host checks, then Linux checks in a linux/amd64 Arch container per
#                          Omarchy channel: stable, then rc
#   ci/check.sh --host     host checks only (no Docker)
# Set OMARCHY_SRC to an Omarchy checkout to run the CLI test against Omarchy's real
# omarchy-hyprland-workspace-layout-{current,default} instead of stand-ins.
# Each channel's image (omarchy-canvas-build:<channel>, the one ci/build-release.sh uses) mirrors an
# Omarchy install on it: Omarchy's own Arch snapshot mirror and package server. Stable and rc ship
# different Hyprland and OpenSSL majors, so a change is checked against both, which takes about
# twice the container time of one. OMARCHY_CHANNELS (default "stable rc") picks others, e.g. "edge".
# Every channel runs even when one fails; the failures are listed at the end. FRESH_IMAGE=1
# rebuilds each image from scratch (--pull --no-cache), e.g. when a channel moves to a new
# Hyprland. Results go to build-linux/<channel>/.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

if [[ -n ${OMARCHY_CHANNEL+set} ]]; then
  echo "check.sh: OMARCHY_CHANNEL is gone; use OMARCHY_CHANNELS (default \"stable rc\")" >&2
  exit 2
fi
read -ra channels <<<"${OMARCHY_CHANNELS:-stable rc}"
((${#channels[@]})) || { echo "check.sh: OMARCHY_CHANNELS names no channel" >&2; exit 2; }
for channel in "${channels[@]}"; do
  case $channel in stable | rc | edge) ;; *) echo "check.sh: unknown channel $channel (stable, rc or edge)" >&2; exit 2 ;; esac
done

omarchy_bin=""
if [[ -n ${OMARCHY_SRC:-} ]]; then
  omarchy_bin="$OMARCHY_SRC/bin"
fi

echo "== host: no plan documents in this public repo"
if [[ -n $(git -C "$root" ls-files -- plan shell/omnibar/plan 2>/dev/null) ]]; then
  echo "plan/ and shell/omnibar/plan/ are local design scratch, never committed (AGENTS.md)" >&2
  exit 1
fi
echo "== host: canvas-core + plugin-core CTest"
cmake -S . -B build-portable -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build-portable --parallel 8 >/dev/null
ctest --test-dir build-portable --output-on-failure --no-tests=error | tail -n 3

echo "== host: CLI scripts"
bash tests/cli_test.sh ${omarchy_bin:+"$omarchy_bin"} | tail -n 1

echo "== host: omnibar ranking, agent check and strings (node)"
node tests/omnibar_test.js

echo "== host: omarchy-vm (sealed: fake coder, no AWS)"
bash tests/omarchy_vm_test.sh | grep -E '^(FAIL|omarchy-vm:)'

echo "== host: welcome tour logic"
node tests/welcome_tour_test.mjs | { grep -v '^ok ' || true; }

[[ ${1:-} == "--host" ]] && exit 0

failed=()
for channel in "${channels[@]}"; do
  echo
  echo "== linux ($channel channel)"
  image=omarchy-canvas-build:$channel
  if [[ ${FRESH_IMAGE:-} == 1 ]] || ! docker image inspect "$image" >/dev/null 2>&1; then
    docker build --pull --no-cache --platform linux/amd64 --build-arg OMARCHY_CHANNEL="$channel" \
      -t "$image" -f ci/build.Dockerfile ci || { failed+=("$channel"); continue; }
  fi
  mkdir -p "build-linux/$channel"
  mounts=(-v "$root:/src:ro" -v "$root/build-linux/$channel:/out")
  if [[ -n $omarchy_bin ]]; then
    mounts+=(-v "$omarchy_bin:/omarchy-bin:ro" -e OMARCHY_BIN=/omarchy-bin)
  fi
  docker run --rm --platform linux/amd64 "${mounts[@]}" "$image" bash /src/ci/linux-check-container.sh ||
    failed+=("$channel")
done
if ((${#failed[@]})); then
  echo "check.sh: linux checks failed on: ${failed[*]}" >&2
  exit 1
fi
