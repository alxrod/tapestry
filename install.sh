#!/usr/bin/env bash
# Install Tapestry (omarchy-tapestry, passkey-push and cable-uhid-bridge) on Omarchy.
#
#   curl -fsSL https://github.com/alxrod/tapestry/releases/latest/download/install.sh | bash
#   curl -fsSLO https://github.com/alxrod/tapestry/releases/latest/download/install.sh
#   less install.sh && bash install.sh
#
# It reads this machine's CPU and Hyprland's ELF build ID, downloads the latest release's
# manifest.json, and installs the packages built for exactly that Hyprland, checking each one's
# sha256 against the manifest, with one `sudo pacman -U`. Then it runs `tapestry enable`.
# Where Hyprland is 0.57 or newer (agent computer use), it also installs, from Arch's own
# repositories, what that needs and isn't there: uv, git, gcc, make and pkgconf. `tapestry enable`
# then installs hypruse and deskpilot per user with uv and builds deskpilot's Hyprland plugin, so an
# agent's first click doesn't wait for it. Nothing comes from the AUR.
# When no package was built for this Hyprland (an unusual channel, or the hours right after a
# Hyprland update), it builds the release from source with makepkg instead.
#
# Options:
#   --source      build from source even when a prebuilt package matches
#   --no-enable   don't run `tapestry enable` afterwards
#   --update      update an installed Tapestry: what `tapestry update` (and the post-update hook
#                 that `tapestry enable` adds) runs; with --if-needed, only when a newer release
#                 is out or Hyprland changed under the installed plugin
#
# There are no signatures: the packages are checked against the sha256 in manifest.json, which
# comes from the same GitHub release over HTTPS (SHA256SUMS lists the same sums).
#
# Overrides, for tests and mirrors: TAPESTRY_RELEASE_URL (or INSTALL_BASE_URL), the folder that
# holds manifest.json and the packages; TAPESTRY_REPO_URL, the git repository built from source;
# TAPESTRY_ROOT, prefixed to /usr paths; TAPESTRY_ARCH, the CPU.

# Everything is in functions, called on the last line: piped into bash, the whole script is read
# before any of it runs, so nothing that reads stdin can swallow the rest of it.

set -euo pipefail

RELEASE_URL=${TAPESTRY_RELEASE_URL:-${INSTALL_BASE_URL:-https://github.com/alxrod/tapestry/releases/latest/download}}
RELEASE_URL=${RELEASE_URL%/}
REPO_URL=${TAPESTRY_REPO_URL:-https://github.com/alxrod/tapestry.git}
ROOT=${TAPESTRY_ROOT:-}
HYPRLAND_BIN=$ROOT/usr/bin/Hyprland
PLUGIN=$ROOT/usr/lib/omarchy-tapestry/omarchy-tapestry.so
# The oldest Hyprland the plugin builds against (CMakeLists.txt); a manifest may raise it.
MIN_HYPRLAND=0.56.0
MANIFEST_FORMAT=1
STATE_DIR=${XDG_STATE_HOME:-$HOME/.local/state}/tapestry
# How this machine got Tapestry, for `tapestry update`: prebuilt or source. (No file: the AUR,
# or a package built by hand.)
INSTALL_SOURCE=$STATE_DIR/install-source
CACHE_DIR=${XDG_CACHE_HOME:-$HOME/.cache}/tapestry

say() { printf 'tapestry: %s\n' "$*"; }
warn() { printf 'tapestry: %s\n' "$*" >&2; }
die() {
  printf 'tapestry: %s\n' "$*" >&2
  exit 1
}

usage() {
  sed -n '2,/^$/p' "${BASH_SOURCE[0]:-/dev/null}" 2>/dev/null | sed 's/^# \{0,1\}//'
  echo "Usage: install.sh [--source] [--no-enable] [--update [--if-needed]]"
}

# vercmp is pacman's; sort -V stands in where it isn't (it orders 0.57.2 and 0.57.10 the same).
version_cmp() { # A B: prints -1, 0 or 1
  if command -v vercmp >/dev/null 2>&1; then
    vercmp "$1" "$2"
  elif [[ $1 == "$2" ]]; then
    echo 0
  elif [[ $(printf '%s\n%s\n' "$1" "$2" | sort -V | head -n1) == "$1" ]]; then
    echo -1
  else
    echo 1
  fi
}

installed_version() { # PACKAGE: its installed version-pkgrel, or nothing
  pacman -Q "$1" 2>/dev/null | awk 'NR == 1 { print $2 }'
}

hyprland_build_id() {
  readelf -n "$HYPRLAND_BIN" 2>/dev/null | sed -n 's/.*Build ID: *//p' | head -n1
}

# The installed plugin keeps the build ID of the Hyprland it was compiled against as a string.
plugin_matches() { # BUILD_ID
  [[ -f $PLUGIN ]] && grep -aqF "$1" "$PLUGIN"
}

is_omarchy() {
  [[ -n ${OMARCHY_PATH:-} && -d $OMARCHY_PATH ]] || [[ -d $ROOT/usr/share/omarchy ]] ||
    [[ -d $HOME/.local/share/omarchy ]]
}

# Refuses, with the reason, anything the packages can't work on.
check_system() {
  ((EUID != 0)) || die "run this as your own user, not root: it asks for sudo when it installs, and enables Tapestry for you"
  command -v pacman >/dev/null 2>&1 || die "this isn't Arch Linux (no pacman). Tapestry is an add-on for Omarchy: https://omarchy.org"
  is_omarchy || die "this isn't Omarchy (no /usr/share/omarchy). Tapestry is an add-on for Omarchy: https://omarchy.org"
  case $ARCH in
    x86_64 | aarch64) ;;
    *) die "there are no Tapestry packages for $ARCH; it runs on x86_64 and aarch64" ;;
  esac
  [[ -x $HYPRLAND_BIN ]] || die "Hyprland isn't installed ($HYPRLAND_BIN)"
  local tool
  for tool in curl jq sha256sum readelf; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is needed (sudo pacman -S ${tool/sha256sum/coreutils})"
  done
  BUILD_ID=$(hyprland_build_id)
  [[ $BUILD_ID =~ ^[0-9a-f]{16,}$ ]] || die "can't read Hyprland's build ID from $HYPRLAND_BIN (readelf -n)"
  HYPRLAND_VERSION=$(installed_version hyprland)
  [[ -n $HYPRLAND_VERSION ]] || die "pacman doesn't list hyprland as installed"
}

# Hyprland's version without its pkgrel, against the oldest the plugin supports.
check_hyprland_version() {
  local need=$MIN_HYPRLAND have=${HYPRLAND_VERSION%-*}
  have=${have#*:}
  if [[ -n ${MANIFEST:-} ]]; then
    need=$(jq -r --arg d "$MIN_HYPRLAND" '.min_hyprland // $d' "$MANIFEST")
  fi
  if [[ $(version_cmp "$have" "$need") == -1 ]]; then
    die "Hyprland $have is older than the $need Tapestry needs; update Omarchy with 'omarchy update' and run this again"
  fi
}

fetch() { # URL FILE
  curl -fsSL --retry 2 --connect-timeout 15 -o "$2" "$1"
}

# The release's manifest.json, in $MANIFEST. Fails (returns 1) when it can't be read.
load_manifest() {
  MANIFEST=$WORK/manifest.json
  if ! fetch "$RELEASE_URL/manifest.json" "$MANIFEST"; then
    warn "couldn't download $RELEASE_URL/manifest.json"
    return 1
  fi
  local format
  format=$(jq -r '.format // empty' "$MANIFEST" 2>/dev/null) || format=""
  if [[ $format != "$MANIFEST_FORMAT" ]]; then
    warn "$RELEASE_URL/manifest.json isn't a manifest this installer reads (format '${format:-none}'); download the latest install.sh"
    return 1
  fi
  RELEASE_VERSION=$(jq -r '.version' "$MANIFEST")
  RELEASE_TAG=$(jq -r '.tag' "$MANIFEST")
}

# The manifest entry (one line of JSON) for a package: the plugin for this CPU and Hyprland
# build, passkey-push (any CPU) or the bridge for this CPU. Nothing when there is none.
manifest_entry() { # NAME
  jq -c --arg name "$1" --arg arch "$ARCH" --arg id "$BUILD_ID" '
    [.packages[]? | select(.name == $name)
      | if $name == "omarchy-tapestry" then select(.arch == $arch and .hyprland_build_id == $id)
        elif $name == "passkey-push" then select(.arch == "any")
        else select(.arch == $arch) end]
    | first // empty' "$MANIFEST"
}

# Downloads an entry's file into $WORK and checks its sha256; sets DOWNLOADED to its path. (Not
# in $(...): die has to end the script, not a subshell.)
download_verified() { # ENTRY
  local file sha url path actual
  file=$(jq -r '.file' <<<"$1")
  sha=$(jq -r '.sha256' <<<"$1")
  # Only a plain package file name: it becomes a path here and a URL below.
  [[ $file =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*\.pkg\.tar\.zst$ ]] || die "the manifest names an unexpected file: $file"
  [[ $sha =~ ^[0-9a-f]{64}$ ]] || die "the manifest has no sha256 for $file"
  url="$RELEASE_URL/$file"
  path="$WORK/$file"
  fetch "$url" "$path" || die "couldn't download $url"
  actual=$(sha256sum "$path" | cut -d' ' -f1)
  if [[ $actual != "$sha" ]]; then
    rm -f "$path"
    die "$file doesn't match the sha256 in the manifest (expected $sha, got $actual); nothing was installed"
  fi
  DOWNLOADED=$path
}

# One `sudo pacman -U` for every file passed. --ask 4 answers yes to "remove the conflicting
# package" for an installed omarchy-canvas, the package's old name. --needed only when no
# package goes back on at the version that is already installed, which it would skip.
pacman_install() { # REINSTALL(0|1) FILE...
  local reinstall=$1
  shift
  local args=(-U --noconfirm --ask 4)
  ((reinstall)) || args+=(--needed)
  say "installing $(printf '%s ' "${@##*/}")"
  sudo pacman "${args[@]}" "$@" </dev/null || die "pacman couldn't install them; nothing else was changed"
}

write_install_source() { # prebuilt|source
  mkdir -p "$STATE_DIR"
  printf '%s\n' "$1" >"$INSTALL_SOURCE"
}

# Prebuilt when the release has the plugin built for this CPU and Hyprland, else from source.
install_release() {
  if ((!FORCE_SOURCE)) && [[ -n $(manifest_entry omarchy-tapestry) ]]; then
    install_prebuilt
  else
    ((FORCE_SOURCE)) ||
      say "the $RELEASE_TAG release has no package built for this Hyprland ($HYPRLAND_VERSION, build ${BUILD_ID:0:12}, $ARCH)"
    install_from_source
  fi
}

# The prebuilt set for this CPU and Hyprland: installs what isn't already installed at the
# release's version (and the plugin, when the installed one is for another Hyprland).
install_prebuilt() {
  local plugin passkey bridge
  plugin=$(manifest_entry omarchy-tapestry)
  passkey=$(manifest_entry passkey-push)
  bridge=$(manifest_entry cable-uhid-bridge)
  [[ -n $passkey ]] || die "the manifest has no passkey-push package"
  [[ -n $bridge ]] || die "the manifest has no cable-uhid-bridge package for $ARCH"

  # Everything is downloaded and checked before anything is installed.
  local entry name version files=() reinstall=0
  for entry in "$bridge" "$passkey" "$plugin"; do
    name=$(jq -r '.name' <<<"$entry")
    version=$(jq -r '.version' <<<"$entry")
    if [[ $(installed_version "$name") == "$version" ]]; then
      # Same version, other Hyprland: the plugin goes back on.
      if [[ $name != omarchy-tapestry ]] || plugin_matches "$BUILD_ID"; then
        continue
      fi
      reinstall=1
    fi
    download_verified "$entry"
    files+=("$DOWNLOADED")
  done
  if ((${#files[@]} == 0)); then
    say "already installed: $RELEASE_VERSION, built for this Hyprland"
  else
    pacman_install "$reinstall" "${files[@]}"
  fi
  write_install_source prebuilt
}

# The library sonames a package file depends on that nothing installed provides (libssl.so=4-64 on
# Omarchy 4.5, which has OpenSSL 3.6). Nothing when it has none or all are there.
missing_sonames() { # FILE
  local deps
  mapfile -t deps < <(pacman -Qip "$1" | sed -n 's/^Depends On *: //p' | tr -s ' ' '\n' | grep '\.so=' || true)
  ((${#deps[@]} == 0)) || pacman -T "${deps[@]}" || true
}

# makepkg --printsrcinfo's dependencies that come from the repositories, without versions except
# a soname's (libssl.so=3-64 asks for that OpenSSL, where plain libssl.so would take any).
srcinfo_deps() { # DIR
  (cd "$1" && makepkg --printsrcinfo) |
    sed -n 's/^[[:space:]]*\(make\|check\)\{0,1\}depends = //p' |
    sed '/\.so=/!s/[<>=].*//' | grep -vxE 'omarchy-tapestry|passkey-push|cable-uhid-bridge' || true
}

# Keeps sudo's timestamp fresh through a long build, so it asks once.
sudo_keepalive() {
  sudo -v
  (while kill -0 "$$" 2>/dev/null; do
    sleep 50
    sudo -n -v 2>/dev/null || exit 0
  done) &
  KEEPALIVE=$!
}

# The release tag, built here: clone it, install what the builds need with one pacman -S, build
# the plugin and passkey-push (and the bridge, unless it is installed or the release has it built
# for this CPU against libraries this system has), then install them with one pacman -U.
install_from_source() {
  local tag=${RELEASE_TAG:-}
  [[ -n $tag && $tag != null ]] || die "don't know which release to build (no manifest)"
  command -v makepkg >/dev/null 2>&1 || die "makepkg is needed to build from source (sudo pacman -S base-devel)"
  command -v git >/dev/null 2>&1 || die "git is needed to build from source"
  say "building $tag from source for this Hyprland ($HYPRLAND_VERSION); this takes a few minutes"

  local src="$CACHE_DIR/src/tapestry-$tag"
  rm -rf "$src"
  mkdir -p "$CACHE_DIR/src"
  git clone --quiet --depth 1 --branch "$tag" "$REPO_URL" "$src" </dev/null || die "couldn't clone $tag from $REPO_URL"

  local bridge_dir="$src/packaging/aur/cable-uhid-bridge" bridge_entry="" bridge_file="" build_bridge=0 missing
  bridge_entry=$(manifest_entry cable-uhid-bridge)
  if [[ -n $bridge_entry ]]; then
    if [[ $(installed_version cable-uhid-bridge) != "$(jq -r '.version' <<<"$bridge_entry")" ]]; then
      download_verified "$bridge_entry"
      # The release builds the bridge against OpenSSL 4; without it (Omarchy 4.5), build it here.
      missing=$(missing_sonames "$DOWNLOADED")
      if [[ -z $missing ]]; then
        bridge_file=$DOWNLOADED
      else
        say "the prebuilt cable-uhid-bridge needs ${missing//$'\n'/ }, which this system doesn't have; building it"
        build_bridge=1
      fi
    fi
  elif [[ -z $(installed_version cable-uhid-bridge) ]]; then
    build_bridge=1
  fi

  local deps=()
  mapfile -t deps < <({
    srcinfo_deps "$src/packaging"
    ((build_bridge)) && srcinfo_deps "$bridge_dir"
  } | sort -u)
  sudo_keepalive
  if ((${#deps[@]})); then
    say "installing what the build needs: ${deps[*]}"
    sudo pacman -S --needed --noconfirm --asdeps "${deps[@]}" </dev/null || die "pacman couldn't install what the build needs"
  fi

  local files=() list
  if ((build_bridge)); then
    say "building cable-uhid-bridge"
    (cd "$bridge_dir" && makepkg -f --noconfirm </dev/null) || die "the cable-uhid-bridge build failed"
    mapfile -t list < <(cd "$bridge_dir" && makepkg --packagelist)
    files+=("${list[@]}")
  fi
  [[ -z $bridge_file ]] || files+=("$bridge_file")
  say "building omarchy-tapestry and passkey-push"
  (cd "$src/packaging" && makepkg -f --noconfirm </dev/null) || die "the omarchy-tapestry build failed"
  mapfile -t list < <(cd "$src/packaging" && makepkg --packagelist)
  files+=("${list[@]}")
  # Same version as the installed one goes back on, so no --needed.
  pacman_install 1 "${files[@]}"
  write_install_source source
}

# What agent computer use needs from Arch's repositories (`tapestry enable` installs hypruse and
# deskpilot with uv, from git, and builds deskpilot's plugin with gcc, make and pkgconf): those not
# installed, with one `sudo pacman -S --needed`. Explicitly installed, not --asdeps: nothing
# depends on them, and `pacman -Qdtq` would list them for removal. Only where Hyprland has agent
# computer use (0.57); never fatal, since Tapestry works without it: `tapestry status` says what
# is missing.
AGENT_PACKAGES=(uv git gcc make pkgconf)
install_agent_packages() {
  local have=${HYPRLAND_VERSION#*:} pkg missing=()
  have=${have%-*}
  [[ $(version_cmp "$have" 0.57.0) != -1 ]] || return 0
  for pkg in "${AGENT_PACKAGES[@]}"; do
    pacman -Q "$pkg" >/dev/null 2>&1 || missing+=("$pkg")
  done
  ((${#missing[@]})) || return 0
  say "installing what agents' computer use needs: ${missing[*]}"
  sudo pacman -S --needed --noconfirm "${missing[@]}" </dev/null ||
    warn "pacman couldn't install ${missing[*]}; agents can't click or type until it does (sudo pacman -S --needed ${missing[*]}, then tapestry refresh)"
}

notify() { # MESSAGE
  if command -v omarchy-notification-send >/dev/null 2>&1; then
    omarchy-notification-send -g 󰹑 "$1" >/dev/null 2>&1 && return 0
  fi
  notify-send -a Tapestry "Tapestry" "$1" >/dev/null 2>&1 || true
}

cmd_install() {
  check_system
  load_manifest || die "can't install without the release's manifest.json"
  check_hyprland_version
  install_release
  install_agent_packages
  ((ENABLE)) || {
    say "installed. Run 'tapestry enable' to turn it on."
    return 0
  }
  # As this user: loads the plugin into the running Hyprland, so there is no logging out, unless
  # this session already runs an older one, which Hyprland keeps until the next login (enable
  # exits 3 and says so).
  local rc=0
  tapestry enable </dev/null || rc=$?
  case $rc in
    0) say "installed and enabled $RELEASE_VERSION" ;;
    3)
      warn "installed and enabled $RELEASE_VERSION; it loads once you log out and back in"
      return 3
      ;;
    *)
      warn "installed, but 'tapestry enable' didn't finish; run it again from your desktop"
      return 1
      ;;
  esac
}

# What `tapestry update` runs: installs the latest release when it is newer than the installed
# one, or when Hyprland changed under the installed plugin; prebuilt when one matches.
cmd_update() {
  check_system
  local installed
  installed=$(installed_version omarchy-tapestry)
  [[ -n $installed ]] || die "omarchy-tapestry isn't installed; install it with install.sh"
  local stale=0
  plugin_matches "$BUILD_ID" || stale=1
  if ! load_manifest; then
    if ((stale)); then
      die "Hyprland changed and the plugin won't load into it, but the release can't be read; run 'tapestry update' once online"
    fi
    ((IF_NEEDED)) || return 1
    return 0
  fi
  local newer=0
  [[ $(version_cmp "$RELEASE_VERSION" "$installed") == 1 ]] && newer=1
  if ((!newer && !stale)); then
    ((IF_NEEDED)) || say "up to date: $installed, built for this Hyprland"
    return 0
  fi
  check_hyprland_version
  if ((newer)); then
    say "updating $installed to $RELEASE_VERSION"
  else
    say "Hyprland changed ($HYPRLAND_VERSION); installing the plugin built for it"
  fi
  install_release
  if ((newer)); then
    notify "Tapestry updated to $RELEASE_VERSION. Log out and back in to load it."
  else
    notify "Tapestry updated for Hyprland $HYPRLAND_VERSION. It loads with the new Hyprland."
  fi
}

main() {
  ARCH=${TAPESTRY_ARCH:-$(uname -m)}
  FORCE_SOURCE=0 ENABLE=1 UPDATE=0 IF_NEEDED=0 KEEPALIVE=""
  while (($#)); do
    case $1 in
      --source) FORCE_SOURCE=1 ;;
      --no-enable) ENABLE=0 ;;
      --update) UPDATE=1 ;;
      --if-needed) IF_NEEDED=1 ;;
      -h | --help) usage; return 0 ;;
      *) usage >&2; return 2 ;;
    esac
    shift
  done
  WORK=$(mktemp -d "${TMPDIR:-/tmp}/tapestry-install.XXXXXX")
  trap 'rm -rf "$WORK"; [[ -z $KEEPALIVE ]] || kill "$KEEPALIVE" 2>/dev/null || true' EXIT
  if ((UPDATE)); then
    cmd_update
  else
    cmd_install
  fi
}

main "$@"
