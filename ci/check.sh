#!/usr/bin/env bash
# Every check for tapestry. CI runs exactly this.
#   ci/check.sh            host checks, then Linux checks in a linux/amd64 Arch container per
#                          Omarchy channel: stable, then rc
#   ci/check.sh --host     host checks only (no Docker)
# Set OMARCHY_SRC to an Omarchy checkout to run the CLI test against Omarchy's real
# omarchy-hyprland-workspace-layout-{current,default} instead of stand-ins.
# Each channel's image (omarchy-canvas-build:<channel>, the one ci/build-release.sh uses) mirrors an
# Omarchy install on it: Omarchy's own Arch snapshot mirror and package server. Stable and rc ship
# different Hyprland and OpenSSL majors, so a change is checked against both. OMARCHY_CHANNELS
# (default "stable rc") picks others, e.g. "edge". Rebuild an image with
# `docker image rm omarchy-canvas-build:<channel>` when that channel moves to a new Hyprland.
# Results go to build-linux/<channel>/.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

omarchy_bin=""
if [[ -n ${OMARCHY_SRC:-} ]]; then
  omarchy_bin="$OMARCHY_SRC/bin"
fi

echo "== host: no plan documents in this public repo"
if [[ -n $(git -C "$root" ls-files -- plan shell/omnibar/plan 2>/dev/null) ]]; then
  echo "plan/ and shell/omnibar/plan/ belong in the private repo alxrod/tapestry-plan (AGENTS.md)" >&2
  exit 1
fi
echo "== host: canvas-core + plugin-core CTest"
cmake -S . -B build-portable -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build-portable --parallel 8 >/dev/null
ctest --test-dir build-portable --output-on-failure --no-tests=error | tail -n 3

echo "== host: CLI scripts"
bash tests/cli_test.sh ${omarchy_bin:+"$omarchy_bin"} | tail -n 1

[[ ${1:-} == "--host" ]] && exit 0

for channel in ${OMARCHY_CHANNELS:-stable rc}; do
  echo
  echo "== linux ($channel channel)"
  case $channel in stable | rc | edge) ;; *) echo "check.sh: unknown channel $channel" >&2; exit 2 ;; esac
  image=omarchy-canvas-build:$channel
  if ! docker image inspect "$image" >/dev/null 2>&1; then
    docker build --platform linux/amd64 --build-arg OMARCHY_CHANNEL="$channel" \
      -t "$image" -f ci/build.Dockerfile ci
  fi
  mkdir -p "build-linux/$channel"
  mounts=(-v "$root:/src:ro" -v "$root/build-linux/$channel:/out")
  if [[ -n $omarchy_bin ]]; then
    mounts+=(-v "$omarchy_bin:/omarchy-bin:ro" -e OMARCHY_BIN=/omarchy-bin)
  fi
  docker run --rm --platform linux/amd64 "${mounts[@]}" "$image" bash /src/ci/linux-check-container.sh
done
