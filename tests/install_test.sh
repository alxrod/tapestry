#!/usr/bin/env bash
# Tests install.sh and `tapestry update`, sealed:
#   - HOME is a scratch folder; TAPESTRY_ROOT is a scratch / holding Hyprland, the plugin and
#     /usr/share/omarchy; nothing outside $work is written.
#   - Fakes come first on PATH for sudo, pacman, readelf, makepkg, git, yay, hyprctl, tapestry,
#     notify-send and the omarchy-* commands; each records its call in $CALLS. The fake pacman
#     keeps its "installed" packages in $work/pkgdb and writes the plugin file a package carries.
#   - The release is a folder of fake packages and a manifest.json, served by python's
#     http.server on 127.0.0.1; curl reaches nothing else (proxies point at a closed port).
# Usage: tests/install_test.sh
# Conditions are passed to check() as single-quoted strings and evaluated there.
# shellcheck disable=SC2016,SC2034,SC2119,SC2120,SC2329
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
installer=$root/install.sh
cli=$root/bin/tapestry
work=$(mktemp -d)
server_pid=""
cleanup() {
  [[ -z $server_pid ]] || kill "$server_pid" 2>/dev/null || true
  rm -rf "$work"
}
trap cleanup EXIT

export HOME=$work/home
unset XDG_STATE_HOME XDG_CONFIG_HOME XDG_CACHE_HOME OMARCHY_PATH HYPRLAND_INSTANCE_SIGNATURE \
  WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS TAPESTRY_RELEASE_URL INSTALL_BASE_URL
export LC_ALL=C TMPDIR=$work/tmp
mkdir -p "$HOME" "$TMPDIR" "$work/bin" "$work/pkgdb"
blackhole=http://127.0.0.1:9
export http_proxy=$blackhole https_proxy=$blackhole HTTPS_PROXY=$blackhole ALL_PROXY=$blackhole \
  all_proxy=$blackhole no_proxy=127.0.0.1 NO_PROXY=127.0.0.1

# The machine: Omarchy on x86_64 with Hyprland 0.57.2 (build $id_a).
export TAPESTRY_ROOT=$work/root TAPESTRY_ARCH=x86_64
sysroot=$TAPESTRY_ROOT
mkdir -p "$sysroot/usr/bin" "$sysroot/usr/share/omarchy" "$sysroot/usr/lib/omarchy-tapestry"
: >"$sysroot/usr/bin/Hyprland"
chmod +x "$sysroot/usr/bin/Hyprland"
plugin_so=$sysroot/usr/lib/omarchy-tapestry/omarchy-tapestry.so
id_a=aaaaaaaaaaaa1111111111111111111111111111
id_b=bbbbbbbbbbbb2222222222222222222222222222
id_c=cccccccccccc3333333333333333333333333333
export FAKE_BUILD_ID=$work/build-id FAKE_PKGDB=$work/pkgdb FAKE_ROOT=$sysroot CALLS=$work/calls \
  FAKE_PROVIDES=$work/provides
: >"$CALLS"

fake() { # NAME [BODY]: records "NAME args" in $CALLS, then runs BODY
  printf '#!/usr/bin/env bash\necho "%s $*" >>"$CALLS"\n%s\n' "$1" "${2:-}" >"$work/bin/$1"
  chmod +x "$work/bin/$1"
}
fake sudo 'while [[ ${1:-} == -* ]]; do shift; done; (($#)) || exit 0; exec "$@"'
fake readelf 'echo "    Build ID: $(cat "$FAKE_BUILD_ID")"'
# pacman -Q NAME, -U FILE... (a fake package is name=, version=, build_id=, depends= lines), -S
# (logged), -Qip FILE (its depends), -T DEP... (unsatisfied unless listed in $FAKE_PROVIDES).
fake pacman '
[[ -z ${PACMAN_FAILS:-} || $1 != -U ]] || exit 1
case $1 in
  -Q) [[ -f $FAKE_PKGDB/$2 ]] || exit 1; echo "$2 $(cat "$FAKE_PKGDB/$2")" ;;
  -Qip) echo "Depends On      : $(sed -n "s/^depends=//p" "$2")" ;;
  -T) shift; bad=0; for d in "$@"; do grep -qxF "$d" "$FAKE_PROVIDES" || { echo "$d"; bad=127; }; done; exit "$bad" ;;
  -U)
    for f in "$@"; do
      [[ $f == *.pkg.tar.zst ]] || continue
      name=$(sed -n "s/^name=//p" "$f"); version=$(sed -n "s/^version=//p" "$f")
      echo "$version" >"$FAKE_PKGDB/$name"
      if [[ $name == omarchy-tapestry ]]; then
        echo "plugin built for hyprland $(sed -n "s/^build_id=//p" "$f")" >"$FAKE_ROOT/usr/lib/omarchy-tapestry/omarchy-tapestry.so"
      fi
    done ;;
esac'
# makepkg in a folder the fake git cloned: .srcinfo for --printsrcinfo, .fakepkgs (file name
# version per line) for --packagelist and for the build, which makes those fake packages.
fake makepkg '
case ${1:-} in
  --printsrcinfo) cat .srcinfo ;;
  --packagelist) while read -r f _; do echo "$PWD/$f"; done <.fakepkgs ;;
  *) while read -r f n v; do printf "name=%s\nversion=%s\nbuild_id=%s\n" "$n" "$v" "$(cat "$FAKE_BUILD_ID")" >"$f"; done <.fakepkgs ;;
esac'
fake git '
dir=${!#}
mkdir -p "$dir/packaging/aur/cable-uhid-bridge"
printf "pkgbase = omarchy-tapestry\n\tmakedepends = cmake\n\tmakedepends = hyprland\n\tdepends = cairo\n\tdepends = openssl\npkgname = omarchy-tapestry\n\tdepends = passkey-push\npkgname = passkey-push\n\tdepends = cable-uhid-bridge\n" >"$dir/packaging/.srcinfo"
printf "omarchy-tapestry-0.3.0-1-x86_64.pkg.tar.zst omarchy-tapestry 0.3.0-1\npasskey-push-0.3.0-1-any.pkg.tar.zst passkey-push 0.3.0-1\n" >"$dir/packaging/.fakepkgs"
printf "pkgbase = cable-uhid-bridge\n\tmakedepends = rust\n\tdepends = bluez\n\tdepends = libssl.so=3-64\n" >"$dir/packaging/aur/cable-uhid-bridge/.srcinfo"
printf "cable-uhid-bridge-0.1.1-1-x86_64.pkg.tar.zst cable-uhid-bridge 0.1.1-1\n" >"$dir/packaging/aur/cable-uhid-bridge/.fakepkgs"'
fake yay '[[ ${1:-} != -Qmq ]] || cat "$FAKE_YAY_FOREIGN" 2>/dev/null'
for cmd in notify-send omarchy-notification-send omarchy-version omarchy-restart-hyprctl \
  omarchy-shell omarchy; do
  fake "$cmd"
done
# hyprctl: no session (prints nothing) unless $FAKE_LOADED names the tapestry plugin version the
# session runs. tapestry (enable, from install.sh): exits $FAKE_ENABLE_RC.
fake hyprctl '[[ ${1:-} == plugin && -n ${FAKE_LOADED:-} ]] || exit 0
printf "[{\"name\":\"tapestry\",\"author\":\"Omarchy\",\"handle\":\"7f00\",\"version\":\"%s\",\"description\":\"\"}]\n" "$FAKE_LOADED"'
fake tapestry 'exit "${FAKE_ENABLE_RC:-0}"'
export PATH=$work/bin:$PATH FAKE_YAY_FOREIGN=$work/yay-foreign

sealed() {
  local cmd
  for cmd in sudo pacman readelf makepkg git yay hyprctl tapestry notify-send omarchy-notification-send omarchy; do
    [[ $(command -v "$cmd") == "$work/bin/$cmd" ]] || { echo "not sealed: $cmd is $(command -v "$cmd")"; return 1; }
  done
}
sealed || exit 1

# ---- the release: fake packages and a manifest, served on loopback
srv=$work/srv
pkg() { # DIR FILE NAME VERSION [BUILD_ID]
  mkdir -p "$1"
  printf 'name=%s\nversion=%s\nbuild_id=%s\n' "$3" "$4" "${5:-}" >"$1/$2"
}
entry() { # DIR FILE NAME VERSION ARCH [BUILD_ID]
  jq -cn --arg file "$2" --arg name "$3" --arg version "$4" --arg arch "$5" --arg id "${6:-}" \
    --arg sha "$(sha256sum "$1/$2" | cut -d' ' -f1)" --argjson size "$(stat -c %s "$1/$2")" '
    {name: $name, version: $version, arch: $arch, file: $file, sha256: $sha, size: $size}
    + if $id != "" then {channels: ["rc"], hyprland_version: "0.57.2-12", hyprland_pkg_sha256: "",
        hyprland_build_id: $id} else {} end'
}
# make_release DIR VERSION TAG [no-aarch64-bridge]: plugins for x86_64 (Hyprland builds A and
# B) and aarch64 (A), passkey-push, the bridge for each CPU.
make_release() {
  local dir=$1 v=$2 tag=$3 e=()
  local f
  for spec in "x86_64 $id_a" "x86_64 $id_b" "aarch64 $id_a"; do
    read -r arch id <<<"$spec"
    f=omarchy-tapestry-$v-$arch-hypr${id:0:12}.pkg.tar.zst
    pkg "$dir" "$f" omarchy-tapestry "$v" "$id"
    e+=("$(entry "$dir" "$f" omarchy-tapestry "$v" "$arch" "$id")")
  done
  pkg "$dir" "passkey-push-$v-any.pkg.tar.zst" passkey-push "$v"
  e+=("$(entry "$dir" "passkey-push-$v-any.pkg.tar.zst" passkey-push "$v" any)")
  for arch in x86_64 aarch64; do
    [[ ${4:-} == no-aarch64-bridge && $arch == aarch64 ]] && continue
    pkg "$dir" "cable-uhid-bridge-0.1.1-1-$arch.pkg.tar.zst" cable-uhid-bridge 0.1.1-1
    echo "depends=dbus  openssl  libssl.so=4-64  libcrypto.so=4-64" >>"$dir/cable-uhid-bridge-0.1.1-1-$arch.pkg.tar.zst"
    e+=("$(entry "$dir" "cable-uhid-bridge-0.1.1-1-$arch.pkg.tar.zst" cable-uhid-bridge 0.1.1-1 "$arch")")
  done
  cp "$installer" "$dir/install.sh"
  printf '%s\n' "${e[@]}" | jq -s --arg v "$v" --arg tag "$tag" \
    '{format: 1, name: "tapestry", tag: $tag, version: $v, min_hyprland: "0.56.0",
      created: "2026-12-02T00:00:00Z", updated: "2026-12-02T00:00:00Z", packages: .}' >"$dir/manifest.json"
}
make_release "$srv/latest" 0.3.0-1 v0.3.0
make_release "$srv/no-arm-bridge" 0.3.0-1 v0.3.0 no-aarch64-bridge
mkdir -p "$srv/empty"

port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
python3 -m http.server --bind 127.0.0.1 --directory "$srv" "$port" >"$work/server.log" 2>&1 &
server_pid=$!
for _ in $(seq 50); do
  curl -fsS -o /dev/null "http://127.0.0.1:$port/latest/manifest.json" 2>/dev/null && break
  sleep 0.1
done
export TAPESTRY_RELEASE_URL=http://127.0.0.1:$port/latest

fail=0 count=0
check() { count=$((count + 1)); if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
# A machine with nothing of Tapestry installed, running Hyprland 0.57.2 build A, with OpenSSL 4.
reset() {
  rm -rf "$work/pkgdb"/* "$HOME/.local/state/tapestry" "$HOME/.cache/tapestry" "$plugin_so" "$FAKE_YAY_FOREIGN"
  echo 0.57.2-12 >"$work/pkgdb/hyprland"
  printf 'libssl.so=4-64\nlibcrypto.so=4-64\n' >"$FAKE_PROVIDES"
  echo "$id_a" >"$FAKE_BUILD_ID"
  : >"$CALLS"
}
installs() { grep '^pacman -U' "$CALLS" || true; }
sudo_installs() { grep -c '^sudo pacman -U' "$CALLS" || true; }
marker() { cat "$HOME/.local/state/tapestry/install-source" 2>/dev/null || true; }
run() { # ARGS...: install.sh as downloaded, output in $work/out, status in $rc
  rc=0
  bash "$installer" "$@" >"$work/out" 2>&1 || rc=$?
}

# ---- install: piped from curl, prebuilt for this CPU and Hyprland
reset
rc=0
curl -fsSL "$TAPESTRY_RELEASE_URL/install.sh" | bash >"$work/out" 2>&1 || rc=$?
check "piped from curl: succeeds" '[[ $rc == 0 ]]'
check "picks the x86_64 plugin built for this Hyprland" 'installs | grep -q "omarchy-tapestry-0.3.0-1-x86_64-hypr${id_a:0:12}.pkg.tar.zst"'
check "and not another Hyprland's or CPU's" '! installs | grep -qE "hypr${id_b:0:12}|aarch64"'
check "one sudo pacman -U with all three files" '[[ $(sudo_installs) == 1 ]] && installs | grep -q "cable-uhid-bridge-0.1.1-1-x86_64.pkg.tar.zst" && installs | grep -q "passkey-push-0.3.0-1-any.pkg.tar.zst"'
check "with --needed, and --ask 4 to replace omarchy-canvas" 'installs | grep -q -- "-U --noconfirm --ask 4 --needed "'
check "nothing is built" '! grep -qE "^(makepkg|git)" "$CALLS"'
check "then tapestry enable, as the user" 'grep -qx "tapestry enable" "$CALLS" && ! grep -q "^sudo tapestry" "$CALLS"'
check "and records that it was prebuilt" '[[ $(marker) == prebuilt ]]'
check "the plugin installed is for this Hyprland" 'grep -q "$id_a" "$plugin_so"'
check "Hyprland 0.57: what agent computer use needs, from Arch's repositories, before enable" \
  'grep -qx "sudo pacman -S --needed --noconfirm uv git gcc make pkgconf" "$CALLS" &&
    (( $(grep -n "^sudo pacman -S --needed --noconfirm uv" "$CALLS" | cut -d: -f1) < $(grep -n "^tapestry enable" "$CALLS" | cut -d: -f1) ))'
check "  explicitly installed (not --asdeps), and nothing from an AUR helper" '! grep -q "^sudo pacman -S .*--asdeps.* uv" "$CALLS" && ! grep -q "^yay" "$CALLS"'
reset
echo 0.9.0-1 >"$work/pkgdb/uv"
echo 2.50-1 >"$work/pkgdb/git"
run
check "  only those not installed" '[[ $rc == 0 ]] && grep -qx "sudo pacman -S --needed --noconfirm gcc make pkgconf" "$CALLS"'
reset
for p in uv git gcc make pkgconf; do echo 1-1 >"$work/pkgdb/$p"; done
run
check "  all installed: no pacman -S" '[[ $rc == 0 ]] && ! grep -q "^sudo pacman -S" "$CALLS"'

# ---- install: the downloaded script, on aarch64
reset
TAPESTRY_ARCH=aarch64 run
check "downloaded and run: succeeds" '[[ $rc == 0 ]]'
check "aarch64 gets the aarch64 plugin and bridge" 'installs | grep -q "omarchy-tapestry-0.3.0-1-aarch64-hypr${id_a:0:12}" && installs | grep -q "cable-uhid-bridge-0.1.1-1-aarch64" && ! installs | grep -q x86_64'
check "--no-enable leaves enabling to the user" 'TAPESTRY_ARCH=aarch64 run --no-enable; [[ $rc == 0 ]] && [[ $(grep -c "^tapestry enable" "$CALLS") == 1 ]]'
check "running it again installs nothing more" '[[ $(sudo_installs) == 1 ]] && grep -q "already installed" "$work/out"'
check "install: enable says the session runs an older plugin (exit 3): installed, log out to load it, exit 3" \
  'reset; FAKE_ENABLE_RC=3 run; [[ $rc == 3 ]] && grep -q "installed and enabled 0.3.0-1; it loads once you log out and back in" "$work/out" && ! grep -q "didn.t finish" "$work/out"'
check "install: enable failing otherwise: says to run it again" \
  'reset; FAKE_ENABLE_RC=1 run; [[ $rc == 1 ]] && grep -q "didn.t finish" "$work/out"'

# ---- a package that doesn't match its sha256 stops everything
reset
good=$srv/latest/passkey-push-0.3.0-1-any.pkg.tar.zst
cp "$good" "$work/good.pkg"
echo tampered >>"$good"
run
cp "$work/good.pkg" "$good"
check "sha256 mismatch: fails" '[[ $rc != 0 ]]'
check "sha256 mismatch: says which file" 'grep -q "passkey-push-0.3.0-1-any.pkg.tar.zst doesn.t match the sha256" "$work/out"'
check "sha256 mismatch: nothing installed, nothing enabled" '[[ -z $(installs) ]] && ! grep -q "^tapestry enable" "$CALLS"'

# ---- pacman failing stops it there
reset
PACMAN_FAILS=1 run
check "pacman -U fails: the installer fails, records nothing, enables nothing" '[[ $rc != 0 && -z $(marker) ]] && ! grep -q "^tapestry enable" "$CALLS" && grep -q "pacman couldn.t install" "$work/out"'

# ---- no prebuilt for this Hyprland: build the release tag from source
reset
echo "$id_c" >"$FAKE_BUILD_ID"
run
check "no match: succeeds, saying why it builds" '[[ $rc == 0 ]] && grep -q "no package built for this Hyprland" "$work/out"'
check "no match: clones the release tag into the cache" 'grep -q "^git clone --quiet --depth 1 --branch v0.3.0 https://github.com/alxrod/tapestry.git $HOME/.cache/tapestry/src/tapestry-v0.3.0" "$CALLS"'
check "no match: one pacman -S for what the build needs" '[[ $(grep -c "^sudo pacman -S --needed --noconfirm --asdeps" "$CALLS") == 1 ]] && grep -qx "sudo pacman -S --needed --noconfirm --asdeps cairo cmake hyprland openssl" "$CALLS"'
check "no match: builds packaging/" 'grep -qx "makepkg -f --noconfirm" "$CALLS"'
check "no match: the bridge comes prebuilt, not built" '[[ $(grep -c "^makepkg -f" "$CALLS") == 1 ]] && installs | grep -q "tapestry-install\.[^ ]*/cable-uhid-bridge-0.1.1-1-x86_64.pkg.tar.zst"'
check "no match: one pacman -U with what was built" '[[ $(sudo_installs) == 1 ]] && installs | grep -q "tapestry-v0.3.0/packaging/omarchy-tapestry-0.3.0-1-x86_64.pkg.tar.zst" && installs | grep -q "packaging/passkey-push-0.3.0-1-any.pkg.tar.zst"'
check "no match: the plugin is built for this Hyprland" 'grep -q "$id_c" "$plugin_so"'
check "no match: records a source build, then enables" '[[ $(marker) == source ]] && grep -qx "tapestry enable" "$CALLS"'

reset
echo "$id_c" >"$FAKE_BUILD_ID"
echo 0.56.2-4 >"$work/pkgdb/hyprland"
printf 'libssl.so=3-64\nlibcrypto.so=3-64\n' >"$FAKE_PROVIDES"
run
check "Omarchy 4.5 (no OpenSSL 4): says the prebuilt bridge can't be used" '[[ $rc == 0 ]] && grep -q "prebuilt cable-uhid-bridge needs libssl.so=4-64 libcrypto.so=4-64, which this system doesn.t have" "$work/out"'
check "Omarchy 4.5 (no OpenSSL 4): builds the bridge instead, and installs that" '[[ $(grep -c "^makepkg -f" "$CALLS") == 2 ]] && grep -q "^sudo pacman -S .*rust" "$CALLS" && installs | grep -q "aur/cable-uhid-bridge/cable-uhid-bridge-0.1.1-1-x86_64.pkg.tar.zst" && ! installs | grep -q "tapestry-install\.[^ ]*/cable-uhid-bridge"'

reset
echo "$id_c" >"$FAKE_BUILD_ID"
TAPESTRY_ARCH=aarch64 TAPESTRY_RELEASE_URL=http://127.0.0.1:$port/no-arm-bridge run
check "no prebuilt bridge either: builds it too, before the plugin" '[[ $rc == 0 && $(grep -c "^makepkg -f" "$CALLS") == 2 ]] && grep -q "^sudo pacman -S .*rust" "$CALLS"'
check "no prebuilt bridge either: a soname dependency keeps its version (libssl.so=3-64, not OpenSSL 4)" 'grep -qE "^sudo pacman -S .*( |^)libssl\.so=3-64( |$)" "$CALLS"'
check "--source builds even when a prebuilt matches" 'reset; run --source; [[ $rc == 0 ]] && grep -q "^git clone" "$CALLS" && [[ $(marker) == source ]]'

# ---- systems it refuses
reset
mv "$sysroot/usr/share/omarchy" "$sysroot/usr/share/not-omarchy"
run
mv "$sysroot/usr/share/not-omarchy" "$sysroot/usr/share/omarchy"
check "not Omarchy: refused with the reason" '[[ $rc != 0 ]] && grep -q "this isn.t Omarchy" "$work/out" && ! grep -q "^sudo" "$CALLS"'
reset
echo 0.55.1-2 >"$work/pkgdb/hyprland"
run
check "Hyprland too old: refused, pointing at omarchy update" '[[ $rc != 0 ]] && grep -q "Hyprland 0.55.1 is older than the 0.56.0" "$work/out" && grep -q "omarchy update" "$work/out" && ! grep -q "omarchy-channel-set" "$work/out" && ! grep -q "^sudo" "$CALLS"'
reset
echo 0.56.2-4 >"$work/pkgdb/hyprland"
run
check "Hyprland 0.56.2 (Omarchy stable): new enough, installs" '[[ $rc == 0 && $(sudo_installs) == 1 ]]'
check "  no agent computer use there, so nothing installed for it" '! grep -q "^sudo pacman -S" "$CALLS"'
reset
TAPESTRY_ARCH=armv7l run
check "another CPU: refused" '[[ $rc != 0 ]] && grep -q "no Tapestry packages for armv7l" "$work/out"'
reset
TAPESTRY_RELEASE_URL=http://127.0.0.1:$port/empty run
check "no manifest: fails without installing" '[[ $rc != 0 ]] && grep -q "manifest.json" "$work/out" && [[ -z $(installs) ]]'

# ---- tapestry update --if-needed (the post-update hook), through the CLI
export OMARCHY_CANVAS_INSTALLER=$installer OMARCHY_CANVAS_PLUGIN=$plugin_so \
  OMARCHY_CANVAS_HYPRLAND=$sysroot/usr/bin/Hyprland OMARCHY_CANVAS_YAY=yay
installed() { # VERSION PASSKEY_VERSION BUILD_ID [MARKER]: an installed Tapestry
  echo "$1" >"$work/pkgdb/omarchy-tapestry"
  echo "$2" >"$work/pkgdb/passkey-push"
  echo 0.1.1-1 >"$work/pkgdb/cable-uhid-bridge"
  echo "plugin built for hyprland $3" >"$plugin_so"
  if [[ -n ${4:-} ]]; then
    mkdir -p "$HOME/.local/state/tapestry"
    echo "$4" >"$HOME/.local/state/tapestry/install-source"
  fi
}
update() { rc=0; "$cli" update --if-needed >"$work/out" 2>&1 || rc=$?; }
notified() { grep -q '^omarchy-notification-send' "$CALLS"; }

reset; installed 0.3.0-1 0.3.0-1 "$id_a" prebuilt
update
check "update, nothing to do: succeeds quietly" '[[ $rc == 0 && ! -s $work/out ]]'
check "update, nothing to do: installs nothing, no notification" '[[ -z $(installs) ]] && ! notified'

reset; installed 0.2.0-1 0.2.0-1 "$id_a" prebuilt
update
check "update, newer release: succeeds" '[[ $rc == 0 ]]'
check "update, newer release: one pacman -U with the new plugin and passkey-push" '[[ $(sudo_installs) == 1 ]] && installs | grep -q "omarchy-tapestry-0.3.0-1-x86_64-hypr${id_a:0:12}" && installs | grep -q "passkey-push-0.3.0-1"'
check "update, newer release: the bridge, already at its version, is left" '! installs | grep -q cable-uhid-bridge'
check "update, newer release: notifies" 'grep -q "^omarchy-notification-send .*Tapestry updated to 0.3.0-1" "$CALLS"'
check "update, newer release: enable isn't run again" '! grep -q "^tapestry enable" "$CALLS"'
check "update, newer release, no session to ask: no word about the loaded plugin" '! grep -q "NOT FINISHED" "$work/out"'

# The session still runs the plugin from before the update: Hyprland keeps a loaded plugin, so
# the update isn't finished until a new login, and says so (exit 3: `omarchy update` prints "Hook
# failed" under it and goes on).
reset; installed 0.2.0-1 0.2.0-1 "$id_a" prebuilt
FAKE_LOADED=0.2.0 update
check "update, newer release, session runs the old plugin: installs it" '[[ $(sudo_installs) == 1 ]] && installs | grep -q "omarchy-tapestry-0.3.0-1"'
check "  then exits 3" '[[ $rc == 3 ]]'
check "  saying the update isn't finished, and how to finish it" 'grep -q "THE UPDATE IS NOT FINISHED: Hyprland is still running Tapestry 0.2.0." "$work/out" && grep -q "0.3.0-1 is installed, and loads only in a new session." "$work/out" && grep -q "Log out and back in to finish it:" "$work/out"'
check "  with a critical notification" 'grep -q "^omarchy-notification-send -u critical .*Tapestry update not finished" "$CALLS"'
reset; installed 0.3.0-1 0.3.0-1 "$id_a" prebuilt
FAKE_LOADED=0.2.0 update
check "update, nothing to install but the session still runs an older plugin: exits 3, says so" '[[ $rc == 3 && -z $(installs) ]] && grep -q "THE UPDATE IS NOT FINISHED" "$work/out"'
FAKE_LOADED=0.3.0 update
check "update, nothing to install, the session runs the installed plugin: quiet" '[[ $rc == 0 && ! -s $work/out ]]'
# The post-update hook, as omarchy-hook runs it: a failing hook doesn't stop the update.
hook_file=$work/60-tapestry
printf 'command -v tapestry >/dev/null || exit 0\n"$TAPESTRY_CLI" update --if-needed\n' >"$hook_file"
rc=0
FAKE_LOADED=0.2.0 TAPESTRY_CLI=$cli bash -c 'bash "$1" || echo "Hook failed: $1"; echo "after the hook"' _ "$hook_file" >"$work/out" 2>&1 || rc=$?
check "the post-update hook over a stale plugin: Omarchy's 'Hook failed', and the update goes on" '[[ $rc == 0 ]] && grep -q "Hook failed: $hook_file" "$work/out" && grep -q "after the hook" "$work/out"'

reset; installed 0.3.0-1 0.3.0-1 "$id_a" prebuilt
echo "$id_b" >"$FAKE_BUILD_ID"
update
check "update, Hyprland changed: succeeds" '[[ $rc == 0 ]]'
check "update, Hyprland changed: reinstalls only the plugin built for it, without --needed" '[[ $(sudo_installs) == 1 ]] && installs | grep -q "hypr${id_b:0:12}" && ! installs | grep -qE "passkey-push|cable-uhid-bridge|--needed"'
check "update, Hyprland changed: notifies" 'notified && grep -q "$id_b" "$plugin_so"'

reset; installed 0.3.0-1 0.3.0-1 "$id_a" prebuilt
echo "$id_c" >"$FAKE_BUILD_ID"
update
check "update, Hyprland changed and no prebuilt: builds from source" '[[ $rc == 0 ]] && grep -q "^git clone" "$CALLS" && grep -q "$id_c" "$plugin_so" && [[ $(marker) == source ]]'

reset; installed 0.3.0-1 0.3.0-1 "$id_a" source
update
check "update, source install with nothing to do: nothing" '[[ $rc == 0 && -z $(installs) ]] && ! grep -q "^git" "$CALLS"'

reset; installed 0.2.0-1 0.2.0-1 "$id_a"
echo omarchy-tapestry >"$FAKE_YAY_FOREIGN"
echo "$id_b" >"$FAKE_BUILD_ID"
update
check "update, AUR install: Hyprland changed rebuilds with yay" '[[ $rc == 0 ]] && grep -qx "yay -S --rebuild --noconfirm --answerdiff None --answerclean None omarchy-tapestry" "$CALLS"'
check "update, AUR install: no download, no pacman -U" '[[ -z $(installs) ]] && [[ $(marker) == "" ]]'
check "update, AUR install: notifies" 'notified'

reset; installed 0.2.0-1 0.2.0-1 "$id_a"
echo omarchy-tapestry >"$FAKE_YAY_FOREIGN"
update
check "update, AUR install, same Hyprland: leaves it to yay" '[[ $rc == 0 && -z $(installs) ]] && ! grep -q "^yay -S" "$CALLS"'

reset; installed 0.2.0-1 0.2.0-1 "$id_a"
echo "$id_b" >"$FAKE_BUILD_ID"
update
check "update, built by hand: says what to run and fails" '[[ $rc == 1 ]] && grep -q "makepkg -si" "$work/out" && [[ -z $(installs) ]] && ! grep -q "^yay -S" "$CALLS"'

reset; installed 0.3.0-1 0.3.0-1 "$id_a" prebuilt
rc=0; "$cli" rebuild >"$work/out" 2>&1 || rc=$?
check "rebuild is update's old name: says it is up to date" '[[ $rc == 0 ]] && grep -q "up to date" "$work/out"'

echo "$count checks, $([[ $fail == 0 ]] && echo "all passed" || echo "some FAILED")"
exit "$fail"
