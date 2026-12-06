#!/usr/bin/env bash
# Which Hyprland builds that Omarchy serves now have no plugin in the release? Prints a JSON array
# for a GitHub Actions matrix, one {channel, arch, runner, hyprland} per build to make; [] when the
# release covers every one. Notes go to stderr.
#
#   ci/hyprland-watch.sh MANIFEST
#
# For each channel and CPU it reads Hyprland's version and package sha256 from the repository
# database pacman would install it from: [omarchy] (pkgs.omarchy.org/<channel>/<arch>/omarchy.db)
# first, as on an Omarchy install, else [extra] on the channel's snapshot mirror. The manifest
# covers it when it has an omarchy-tapestry entry for that CPU with the same hyprland_pkg_sha256.
# Two channels serving the same package are built once.
#
# A channel serving a Hyprland older than the manifest's min_hyprland is skipped: the release
# doesn't support it, so its build would fail.
#
# CHANNELS (default "stable rc edge") and ARCHES ("x86_64 aarch64") narrow it; OMARCHY_PKGS_URL and
# OMARCHY_MIRROR_URL (<url>/<channel>/<arch>/<repo>.db) point it at a copy, for tests.
set -euo pipefail

manifest=${1:?usage: ci/hyprland-watch.sh MANIFEST}
pkgs_url=${OMARCHY_PKGS_URL:-https://pkgs.omarchy.org}
min=$(jq -r '.min_hyprland // empty' "$manifest")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

mirror_db() { # CHANNEL ARCH REPO: the snapshot mirror's database URL
  if [[ -n ${OMARCHY_MIRROR_URL:-} ]]; then
    echo "$OMARCHY_MIRROR_URL/$1/$2/$3.db"
    return
  fi
  local host
  case $1 in edge) host=mirror ;; *) host=$1-mirror ;; esac
  if [[ $2 == aarch64 ]]; then
    echo "https://arm-$host.omarchy.org/aarch64/$3/$3.db"
  else
    echo "https://$host.omarchy.org/$3/os/x86_64/$3.db"
  fi
}

# "VERSION SHA256" of hyprland in a repo database (zstd or gzip), or nothing.
db_hyprland() { # URL
  local db="$tmp/db"
  curl -fsSL --retry 2 -o "$db" "$1" || return 0
  {
    if zstd -t -q "$db" 2>/dev/null; then zstd -dcq "$db"; else gzip -dc "$db"; fi
  } | tar -xOf - | awk '
    function flush() { if (name == "hyprland") { print version, sha; found = 1; exit } name = version = sha = "" }
    $0 == "%FILENAME%" { flush(); next }
    $0 == "%NAME%" { getline; name = $0; next }
    $0 == "%VERSION%" { getline; version = $0; next }
    $0 == "%SHA256SUM%" { getline; sha = $0; next }
    END { if (!found) flush() }' || true # awk stops reading at hyprland: tar's SIGPIPE is fine
}

out=()
seen=" "
for arch in ${ARCHES:-x86_64 aarch64}; do
  runner=ubuntu-latest
  [[ $arch == aarch64 ]] && runner=ubuntu-24.04-arm
  for channel in ${CHANNELS:-stable rc edge}; do
    served=$(db_hyprland "$pkgs_url/$channel/$arch/omarchy.db")
    [[ -n $served ]] || served=$(db_hyprland "$(mirror_db "$channel" "$arch" extra)")
    if [[ -z $served ]]; then
      echo "$channel $arch: can't tell which Hyprland is served; skipped" >&2
      continue
    fi
    read -r version sha <<<"$served"
    have=${version%-*} have=${have#*:}
    # sort -V, not pacman's vercmp (not on the runner): it orders pre-releases differently
    # (0.56.0rc1 after 0.56.0, vercmp before). Acceptable: the worst case is one failing build.
    if [[ -n $min && $(printf '%s\n' "$min" "$have" | sort -V | head -n1) != "$min" ]]; then
      echo "$channel $arch: hyprland $version is older than $min; skipped" >&2
      continue
    fi
    if jq -e --arg arch "$arch" --arg sha "$sha" --arg version "$version" '
        any(.packages[]?; .name == "omarchy-tapestry" and .arch == $arch and
          (if (.hyprland_pkg_sha256 // "") != "" then .hyprland_pkg_sha256 == $sha
           else .hyprland_version == $version end))' "$manifest" >/dev/null; then
      echo "$channel $arch: hyprland $version is covered" >&2
      continue
    fi
    if [[ $seen == *" $arch:$sha "* ]]; then
      echo "$channel $arch: hyprland $version is the same package as another channel's; built once" >&2
      continue
    fi
    seen+="$arch:$sha "
    echo "$channel $arch: hyprland $version has no plugin; build it" >&2
    out+=("$(jq -cn --arg channel "$channel" --arg arch "$arch" --arg runner "$runner" --arg hyprland "$version" \
      '{channel: $channel, arch: $arch, runner: $runner, hyprland: $hyprland}')")
  done
done
if ((${#out[@]})); then printf '%s\n' "${out[@]}" | jq -cs .; else echo '[]'; fi
