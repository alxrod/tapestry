#!/usr/bin/env bash
# Write the AUR recipe for omarchy-tapestry (+ passkey-push) from packaging/PKGBUILD, for the
# release tag v<pkgver>: the same PKGBUILD with the tag's GitHub tarball as its source and that
# tarball's sha256, plus the .install files and .SRCINFO. Run after pushing the tag (the repo must
# be public for the AUR to download it). Usage: packaging/aur/release.sh
# Test before tagging: git archive --prefix=tapestry-<pkgver>/ -o /tmp/t.tar.gz HEAD &&
#   RELEASE_TARBALL=/tmp/t.tar.gz packaging/aur/release.sh   (then copy the tarball next to the PKGBUILD)
set -euo pipefail
command -v makepkg >/dev/null || { echo "release.sh: needs makepkg (run it on Arch/Omarchy)" >&2; exit 1; }
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
src="$here/.."
out="$here/omarchy-tapestry"
pkgver=$(sed -n 's/^pkgver=//p' "$src/PKGBUILD")
url=$(sed -n "s/^url='\(.*\)'$/\1/p" "$src/PKGBUILD")
tarball="$url/archive/v$pkgver.tar.gz"
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
# RELEASE_TARBALL: a local stand-in (e.g. from git archive) to test the recipe before tagging.
if [[ -n ${RELEASE_TARBALL:-} ]]; then
  cp "$RELEASE_TARBALL" "$tmp"
else
  curl -fsSL -o "$tmp" "$tarball" || { echo "release.sh: can't download $tarball (tagged and public?)" >&2; exit 1; }
fi
sum=$(sha256sum "$tmp" | cut -d' ' -f1)
mkdir -p "$out"
sed -e "s|^source=()$|source=(\"tapestry-\$pkgver.tar.gz::\$url/archive/v\$pkgver.tar.gz\")|" \
  -e "s|^sha256sums=()$|sha256sums=('$sum')|" "$src/PKGBUILD" >"$out/PKGBUILD"
cp "$src/omarchy-tapestry.install" "$src/passkey-push.install" "$out/"
(cd "$out" && makepkg --printsrcinfo >.SRCINFO)
echo "wrote $out for v$pkgver (sha256 $sum)"
