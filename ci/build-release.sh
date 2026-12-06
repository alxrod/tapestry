#!/usr/bin/env bash
# Build release packages for one Omarchy channel and CPU, for install.sh to download.
#
#   ci/build-release.sh [--bridge] [--passkey] [--tarball FILE] <channel> <arch> <outdir>
#
#   channel   stable, rc or edge
#   arch      x86_64 or aarch64
#   outdir    gets the packages and fragment-<channel>-<arch>.json
#   --bridge  also build cable-uhid-bridge (it doesn't depend on Hyprland: once per CPU). The
#             release builds it on stable, against OpenSSL 4; this checks it needs OpenSSL 4, says
#             so in its package, and needs no symbol newer than stable's openssl
#   --passkey also keep passkey-push (arch any: once per release)
#   --tarball build this source tarball (git archive or GitHub's tag tarball) instead of the checkout
#
# On the host it builds (or reuses) the channel's image, ci/build.Dockerfile for x86_64 or
# ci/build-aarch64.Dockerfile for aarch64, and runs itself in it with the repo at /src (read-only)
# and outdir at /out. FRESH_IMAGE=1 rebuilds the image. Inside, it updates the image to what the
# channel serves now, builds with makepkg, and names the plugin package after the Hyprland build
# it loads into: omarchy-tapestry-<ver>-<rel>-<arch>-hypr<first 12 of the build ID>.pkg.tar.zst.
#
# The fragment lists each package with its sha256 and size, and the plugin's arch, channel,
# Hyprland version, Hyprland package sha256 (from the repo database, which hyprland-watch
# compares) and full build ID. ci/release-manifest.py merges fragments into manifest.json.
set -euo pipefail

bridge=0 passkey=0 tarball=""
while [[ ${1:-} == --* ]]; do
  case $1 in
    --bridge) bridge=1 ;;
    --passkey) passkey=1 ;;
    --tarball) tarball=$2; shift ;;
    *) echo "build-release.sh: unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
(($# == 3)) || { sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
channel=$1 arch=$2 outdir=$3
case $channel in stable | rc | edge) ;; *) echo "build-release.sh: unknown channel $channel" >&2; exit 2 ;; esac
case $arch in
  x86_64) platform=linux/amd64 dockerfile=build.Dockerfile image=omarchy-canvas-build:$channel ;;
  aarch64) platform=linux/arm64 dockerfile=build-aarch64.Dockerfile image=omarchy-canvas-build-aarch64:$channel ;;
  *) echo "build-release.sh: unknown arch $arch (x86_64 or aarch64)" >&2; exit 2 ;;
esac

# ---- host: the image, then this script inside it
if [[ ! -f /etc/omarchy-canvas-build-channel ]]; then
  root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
  command -v docker >/dev/null || { echo "build-release.sh: needs docker" >&2; exit 1; }
  if [[ ${FRESH_IMAGE:-} == 1 ]] || ! docker image inspect "$image" >/dev/null 2>&1; then
    docker build --pull --platform "$platform" --build-arg OMARCHY_CHANNEL="$channel" \
      -t "$image" -f "$root/ci/$dockerfile" "$root/ci"
  fi
  mkdir -p "$outdir"
  outdir=$(cd -- "$outdir" && pwd)
  mounts=(-v "$root:/src:ro" -v "$outdir:/out")
  inner=()
  ((bridge)) && inner+=(--bridge)
  ((passkey)) && inner+=(--passkey)
  if [[ -n $tarball ]]; then
    mounts+=(-v "$(realpath -- "$tarball"):/src.tar.gz:ro")
    inner+=(--tarball /src.tar.gz)
  fi
  # ${inner[@]+...}: macOS's bash 3.2 calls an empty array unset.
  exec docker run --rm --platform "$platform" ${CI_JOBS:+-e CI_JOBS="$CI_JOBS"} "${mounts[@]}" "$image" \
    bash /src/ci/build-release.sh ${inner[@]+"${inner[@]}"} "$channel" "$arch" /out
fi

# ---- container
[[ $(cat /etc/omarchy-canvas-build-channel) == "$channel" ]] ||
  { echo "build-release.sh: this image is for channel $(cat /etc/omarchy-canvas-build-channel), not $channel" >&2; exit 1; }
[[ $(uname -m) == "$arch" ]] || { echo "build-release.sh: this image is $(uname -m), not $arch" >&2; exit 1; }
mkdir -p "$outdir"
jobs=${CI_JOBS:-$(( $(awk '/MemTotal/ {print int($2 / 1572864)}' /proc/meminfo) ))}
(( jobs >= 1 )) || jobs=1
(( jobs <= $(nproc) )) || jobs=$(nproc)

# What the channel serves now, not what it served when the image was built.
pacman -Syu --noconfirm >/tmp/pacman-syu.log 2>&1 || { tail -n 30 /tmp/pacman-syu.log; exit 1; }

useradd -m builder >/dev/null 2>&1 || true
work=/tmp/release
rm -rf "$work" && mkdir -p "$work"
if [[ -n $tarball ]]; then
  bsdtar -xf "$tarball" -C "$work"
  src=$(find "$work" -mindepth 1 -maxdepth 1 -type d | head -n1)
else
  # The checkout without builds, packages or outdirs (out/ by convention) left in it.
  src=$work/tapestry
  mkdir -p "$src"
  tar -C /src --exclude=./.git --exclude=./out --exclude='./build-*' --exclude=./packaging/src \
    --exclude=./packaging/pkg --exclude='*.pkg.tar.*' -cf - . | tar -C "$src" -xf -
fi
[[ -f $src/packaging/PKGBUILD ]] || { echo "build-release.sh: no packaging/PKGBUILD in the source" >&2; exit 1; }
chown -R builder "$work"

pkgver=$(sed -n 's/^pkgver=//p' "$src/packaging/PKGBUILD")
pkgrel=$(sed -n 's/^pkgrel=//p' "$src/packaging/PKGBUILD")
version=$pkgver-$pkgrel
hypr_version=$(pacman -Q hyprland | cut -d' ' -f2)
build_id=$(readelf -nW /usr/bin/Hyprland | sed -n 's/.*Build ID: *//p' | head -n1)
[[ $build_id =~ ^[0-9a-f]{16,}$ ]] || { echo "build-release.sh: can't read Hyprland's build ID" >&2; exit 1; }
# The package's sha256 in the repo database it came from: what hyprland-watch compares.
hypr_repo=$(pacman -Si hyprland | sed -n 's/^Repository *: //p' | head -n1)
hypr_sha=$(bsdtar -xOf "/var/lib/pacman/sync/$hypr_repo.db" "hyprland-$hypr_version/desc" 2>/dev/null |
  awk '/^%SHA256SUM%$/ { getline; print; exit }') || hypr_sha=""
echo "channel $channel, $arch: hyprland $hypr_version from [$hypr_repo], build $build_id; tapestry $version"

entry() { # NAME VERSION ARCH FILE [EXTRA-JSON]
  local extra=${5:-}
  [[ -n $extra ]] || extra='{}'
  jq -cn --arg name "$1" --arg version "$2" --arg arch "$3" --arg file "$(basename "$4")" \
    --arg sha "$(sha256sum "$4" | cut -d' ' -f1)" --argjson size "$(stat -c %s "$4")" \
    --argjson extra "$extra" \
    '{name: $name, version: $version, arch: $arch, file: $file, sha256: $sha, size: $size} + $extra'
}
entries=()

echo "== omarchy-tapestry + passkey-push"
su builder -c "cd '$src/packaging' && CMAKE_BUILD_PARALLEL_LEVEL=$jobs makepkg -f --noconfirm" >"$outdir/makepkg-$channel-$arch.log" 2>&1 || {
  tail -n 60 "$outdir/makepkg-$channel-$arch.log"
  exit 1
}
built=$src/packaging/omarchy-tapestry-$version-$arch.pkg.tar.zst
# The build ID is compiled in as a string; a package without it would never load.
# grep -q would close the pipe early and, under pipefail, fail on bsdtar's broken pipe.
bsdtar -xOf "$built" usr/lib/omarchy-tapestry/omarchy-tapestry.so | grep -aF "$build_id" >/dev/null ||
  { echo "build-release.sh: the plugin doesn't carry Hyprland's build ID $build_id" >&2; exit 1; }
plugin=$outdir/omarchy-tapestry-$version-$arch-hypr${build_id:0:12}.pkg.tar.zst
cp "$built" "$plugin"
entries+=("$(entry omarchy-tapestry "$version" "$arch" "$plugin" "$(jq -cn --arg c "$channel" \
  --arg hv "$hypr_version" --arg hs "$hypr_sha" --arg id "$build_id" \
  '{channels: [$c], hyprland_version: $hv, hyprland_pkg_sha256: $hs, hyprland_build_id: $id}')")")
if ((passkey)); then
  cp "$src/packaging/passkey-push-$version-any.pkg.tar.zst" "$outdir/"
  entries+=("$(entry passkey-push "$version" any "$outdir/passkey-push-$version-any.pkg.tar.zst")")
fi

if ((bridge)); then
  echo "== cable-uhid-bridge"
  bdir=$src/packaging/aur/cable-uhid-bridge
  mapfile -t deps < <(su builder -c "cd '$bdir' && makepkg --printsrcinfo" |
    sed -n 's/^[[:space:]]*\(make\|check\)\{0,1\}depends = //p' | sed '/\.so=/!s/[<>=].*//' | sort -u)
  pacman -S --needed --noconfirm "${deps[@]}" >/dev/null
  su builder -c "cd '$bdir' && makepkg -f --noconfirm" >"$outdir/makepkg-bridge-$arch.log" 2>&1 || {
    tail -n 60 "$outdir/makepkg-bridge-$arch.log"
    exit 1
  }
  bver=$(sed -n 's/^pkgver=//p' "$bdir/PKGBUILD")-$(sed -n 's/^pkgrel=//p' "$bdir/PKGBUILD")
  # Built on stable, it links stable's OpenSSL 4, which rc and edge serve too (the same or newer),
  # and its package says so (package() depends on the sonames it links). It must ask for no symbol
  # version newer than stable's openssl (4.1.1 when this was written). Raise the ceiling with it.
  ceiling=4.1
  bpkg=$bdir/cable-uhid-bridge-$bver-$arch.pkg.tar.zst
  bsdtar -xOf "$bpkg" usr/bin/cable-uhid-bridge >/tmp/bridge-bin
  # None of these can pass vacuously: the binary must link OpenSSL 4, its package must declare
  # exactly that, and it must carry OpenSSL 4 symbol versions.
  needed=$(readelf -dW /tmp/bridge-bin | sed -n 's/.*(NEEDED).*\[\(lib\(ssl\|crypto\)\.so\.[0-9]*\)\]$/\1/p' | sort | tr '\n' ' ')
  [[ $needed == "libcrypto.so.4 libssl.so.4 " ]] ||
    { echo "build-release.sh: cable-uhid-bridge needs ${needed:-no OpenSSL}, not libssl.so.4 and libcrypto.so.4" >&2; exit 1; }
  declared=$(bsdtar -xOf "$bpkg" .PKGINFO | sed -n 's/^depend = \(lib\(ssl\|crypto\)\.so\b.*\)/\1/p' | sort | tr '\n' ' ')
  [[ $declared == "libcrypto.so=4-64 libssl.so=4-64 " ]] ||
    { echo "build-release.sh: cable-uhid-bridge's package declares ${declared:-no OpenSSL soname}, not libssl.so=4-64 and libcrypto.so=4-64 for what it links" >&2; exit 1; }
  versions=$(readelf -VW /tmp/bridge-bin | grep -o 'OPENSSL_[0-9][0-9.]*' | sort -u || true)
  grep '^OPENSSL_4\.' <<<"$versions" >/dev/null ||
    { echo "build-release.sh: found no OpenSSL 4 symbol versions in cable-uhid-bridge" >&2; exit 1; }
  newer=$(awk -F'[_.]' -v max="${ceiling#4.}" '$2 != 4 || $3 > max' <<<"$versions")
  if [[ -n $newer ]]; then
    echo "build-release.sh: cable-uhid-bridge needs OpenSSL symbols other than 4.0 to $ceiling: $newer" >&2
    exit 1
  fi
  echo "cable-uhid-bridge needs ${needed}with OpenSSL $(tr '\n' ' ' <<<"$versions")(ceiling $ceiling); its package declares $declared"
  cp "$bdir/cable-uhid-bridge-$bver-$arch.pkg.tar.zst" "$outdir/"
  entries+=("$(entry cable-uhid-bridge "$bver" "$arch" "$outdir/cable-uhid-bridge-$bver-$arch.pkg.tar.zst")")
fi

printf '%s\n' "${entries[@]}" | jq -s --arg channel "$channel" --arg arch "$arch" --arg version "$version" \
  --arg hv "$hypr_version" --arg id "$build_id" \
  '{channel: $channel, arch: $arch, version: $version, hyprland_version: $hv, hyprland_build_id: $id, packages: .}' \
  >"$outdir/fragment-$channel-$arch.json"
# The files are root's in here; the host's user should be able to clean them up.
chmod a+rw "$outdir"/* 2>/dev/null || true
echo
cat "$outdir/fragment-$channel-$arch.json"
