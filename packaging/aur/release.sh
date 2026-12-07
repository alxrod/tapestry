#!/usr/bin/env bash
# Write the AUR recipe for omarchy-tapestry (+ passkey-push) from packaging/PKGBUILD, for the
# release tag v<pkgver>: the same PKGBUILD with the tag's GitHub tarball as its source and that
# tarball's sha256, plus the .install files and .SRCINFO. With --publish, also push the recipes
# to the AUR. Publishing is a required part of every release, once the tag's release.yml is green:
#   1. packaging/aur/release.sh            write packaging/aur/omarchy-tapestry for v<pkgver>
#   2. commit packaging/aur (a PR, merged)
#   3. packaging/aur/release.sh --publish  write it again, check it matches the commit, push
#      omarchy-tapestry and cable-uhid-bridge to ssh://aur@aur.archlinux.org/<pkgbase>.git (a
#      folder the AUR already has is skipped), and check the AUR lists the new versions
# Usage: packaging/aur/release.sh [--publish]. Needs makepkg (Arch/Omarchy); --publish needs an
# SSH key on the AUR account that maintains the packages.
# Test before tagging: git archive --prefix=tapestry-<pkgver>/ -o /tmp/t.tar.gz HEAD &&
#   RELEASE_TARBALL=/tmp/t.tar.gz packaging/aur/release.sh   (then copy the tarball next to the PKGBUILD)
# RELEASE_TARBALL never publishes: --publish refuses it.
set -euo pipefail
publish=0
case ${1-} in
  '') ;;
  --publish) publish=1 ;;
  *) echo "usage: release.sh [--publish]" >&2; exit 2 ;;
esac
if ((publish)) && [[ -n ${RELEASE_TARBALL:-} ]]; then
  echo "release.sh: --publish uses the published tag's tarball; unset RELEASE_TARBALL" >&2
  exit 2
fi
command -v makepkg >/dev/null || { echo "release.sh: needs makepkg (run it on Arch/Omarchy)" >&2; exit 1; }
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
src="$here/.."
out="$here/omarchy-tapestry"
pkgver=$(sed -n 's/^pkgver=//p' "$src/PKGBUILD")
url=$(sed -n "s/^url='\(.*\)'$/\1/p" "$src/PKGBUILD")
tarball="$url/archive/v$pkgver.tar.gz"
tmp=$(mktemp)
work=$(mktemp -d)
trap 'rm -rf "$tmp" "$work"' EXIT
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
((publish)) || exit 0

# The AUR gets only what is committed here, so the recipes are reviewed before they ship.
repo=$(git -C "$here" rev-parse --show-toplevel)
if ! git -C "$repo" diff --quiet HEAD -- "$here" ||
  [[ -n $(git -C "$repo" ls-files --others --exclude-standard -- "$here") ]]; then
  git -C "$repo" status --short -- "$here" >&2
  echo "release.sh: packaging/aur differs from the commit; commit it (step 2), then --publish" >&2
  exit 1
fi
# AUR_GIT_BASE: a stand-in remote (file://...) to test publishing without the AUR.
aur=${AUR_GIT_BASE:-ssh://aur@aur.archlinux.org}
dirs=("$here/omarchy-tapestry" "$here/cable-uhid-bridge")
# Check every folder before pushing any, so a stale one doesn't leave a release half published.
for dir in "${dirs[@]}"; do
  (cd "$dir" && makepkg --printsrcinfo | cmp -s - .SRCINFO) ||
    { echo "release.sh: $(basename "$dir")/.SRCINFO is stale: makepkg --printsrcinfo > .SRCINFO, commit" >&2; exit 1; }
done
names=()
for dir in "${dirs[@]}"; do
  pkgbase=$(basename "$dir")
  version="$(sed -n 's/^\tpkgver = //p' "$dir/.SRCINFO")-$(sed -n 's/^\tpkgrel = //p' "$dir/.SRCINFO")"
  mapfile -t -O "${#names[@]}" names < <(sed -n "s/^pkgname = \(.*\)/\1=$version/p" "$dir/.SRCINFO")
  clone="$work/$pkgbase"
  git clone -q "$aur/$pkgbase.git" "$clone"
  git -C "$clone" rm -rq --ignore-unmatch -- .
  cp -a "$dir/." "$clone/"
  git -C "$clone" add -A
  if git -C "$clone" diff --cached --quiet; then
    echo "$pkgbase $version: the AUR already has this recipe"
    continue
  fi
  git -C "$clone" commit -qm "$pkgbase $version"
  git -C "$clone" push -q origin HEAD:master
  echo "pushed $pkgbase $version to $aur/$pkgbase.git"
done
[[ $aur == ssh://aur@aur.archlinux.org ]] || exit 0

# Check the AUR lists each package at the version just pushed.
query=$(printf '&arg[]=%s' "${names[@]%%=*}")
for try in 1 2 3 4 5 6; do
  live=$(curl -fsS "https://aur.archlinux.org/rpc/v5/info?${query#&}" |
    jq -r '.results[] | "\(.Name)=\(.Version)"' | sort) || live=
  [[ $live == "$(printf '%s\n' "${names[@]}" | sort)" ]] && break
  ((try < 6)) || { printf 'release.sh: the AUR lists:\n%s\nexpected:\n%s\n' "$live" "$(printf '%s\n' "${names[@]}")" >&2; exit 1; }
  sleep 10
done
printf 'the AUR lists %s\n' "${names[@]}"
printf 'https://aur.archlinux.org/packages/%s\n' "${names[@]%%=*}"
