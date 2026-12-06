#!/usr/bin/env bash
# hyprland-watch.yml's publish step: add the plugin packages its builds made to the release.
#
#   ci/hyprland-watch-publish.sh TAG DIST
#
# DIST holds what the builds uploaded (fragment-*.json and packages, from download-artifact). It
# reads the release's manifest.json and install.sh again, after the builds, merges the fragments
# into it with ci/release-manifest.py, uploads the new packages, then manifest.json and SHA256SUMS
# (last, so the manifest never names a package that isn't there yet). Without fragments (every
# build failed) it changes nothing. Needs gh (with GH_TOKEN) and python3.
set -euo pipefail

tag=${1:?usage: ci/hyprland-watch-publish.sh TAG DIST}
dist=${2:?usage: ci/hyprland-watch-publish.sh TAG DIST}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)

fragments=()
if [[ -d $dist ]]; then
  mapfile -t fragments < <(find "$dist" -name 'fragment-*.json' | sort)
fi
if ((${#fragments[@]} == 0)); then
  echo "no builds to add to $tag; the release is unchanged"
  exit 0
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
gh release download "$tag" -p manifest.json -p install.sh -D "$work/base"
python3 "$root/ci/release-manifest.py" --base "$work/base/manifest.json" --out "$work/release" \
  --asset "$work/base/install.sh" "${fragments[@]}"
shopt -s nullglob
packages=("$work/release"/*.pkg.tar.zst)
if ((${#packages[@]})); then
  gh release upload "$tag" --clobber "${packages[@]}"
fi
gh release upload "$tag" --clobber "$work/release/manifest.json" "$work/release/SHA256SUMS"
echo "added ${#packages[@]} package(s) to $tag"
