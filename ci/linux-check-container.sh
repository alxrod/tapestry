#!/usr/bin/env bash
# Runs inside the ci/build.Dockerfile image with the repo at /src (read-only) and results at /out.
set -euo pipefail
# CI_OUT_OWNER (uid:gid) hands /out back to the caller, who couldn't delete root's files otherwise.
[[ -z ${CI_OUT_OWNER:-} ]] || trap 'chown -R "$CI_OUT_OWNER" /out' EXIT
# Parallel compiles, capped by memory: under emulation each -O3 -g compile of the plugin takes
# over 1 GB, and an 8 GB Docker VM ran out with ninja's default (cores + 2). CI_JOBS overrides.
jobs=${CI_JOBS:-$(( $(awk '/MemTotal/ {print int($2 / 1572864)}' /proc/meminfo) ))}
(( jobs >= 1 )) || jobs=1
(( jobs <= $(nproc) )) || jobs=$(nproc)

{
  echo "omarchy channel: $(cat /etc/omarchy-canvas-build-channel 2>/dev/null || echo unknown)"
  echo "hyprland: $(pacman -Q hyprland)"
  echo "compiler: $(c++ --version | head -n1)"
  echo "parallel compiles: $jobs"
  echo "hyprland_build_id: $(readelf -nW /usr/bin/Hyprland | sed -n 's/.*Build ID: //p')"
} | tee /out/build-env.txt

# CCACHE_DIR (a directory kept between runs) makes unchanged files hit the cache, here and in the
# makepkg build below. The cache is keyed by the preprocessed source, the flags and the compiler,
# so a change can't be missed; linking, CTest and every check after the compile run each time.
if [[ -n ${CCACHE_DIR:-} ]] && command -v ccache >/dev/null; then
  export CCACHE_UMASK=000 CCACHE_MAXSIZE=${CCACHE_MAXSIZE:-3G}
  export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
  mkdir -p "$CCACHE_DIR" && chmod 777 "$CCACHE_DIR"
  ccache -z >/dev/null
  echo "compile cache: ccache $(ccache --version | head -n1 | awk '{print $3}') in $CCACHE_DIR" | tee -a /out/build-env.txt
fi

step() { echo; echo "== $*"; }

step "compile plugin + CTest (GCC, Hyprland headers)"
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DOMARCHY_CANVAS_BUILD_PLUGIN=ON >/out/compile.log 2>&1
cmake --build /tmp/build --parallel "$jobs" -- -k 0 >>/out/compile.log 2>&1 || {
  grep -E "error:|FAILED" /out/compile.log | head -n 60
  exit 1
}
ctest --test-dir /tmp/build --output-on-failure --no-tests=error | tail -n 3
if [[ -n ${CCACHE_DIR:-} ]] && command -v ccache >/dev/null; then { ccache -s | grep -E 'Hits|Misses|Cache size' | sed 's/^ */compile cache: /'; } || true; fi
cp /tmp/build/omarchy-tapestry.so /out/
sha256sum /out/omarchy-tapestry.so | tee -a /out/build-env.txt

step "the plugin reports the PKGBUILD's pkgver to Hyprland (tapestry update compares the two)"
pkgver=$(sed -n 's/^pkgver=//p' /src/packaging/PKGBUILD)
# grep without -q: one that stops early would fail the pipe under pipefail.
strings -a /tmp/build/omarchy-tapestry.so | grep -xF "$pkgver" >/dev/null || {
  echo "omarchy-tapestry.so doesn't carry pkgver $pkgver"
  exit 1
}
echo "reports $pkgver"

step "every symbol the plugin imports is exported by Hyprland or a linked library"
nm -D --undefined-only /tmp/build/omarchy-tapestry.so | awk '{print $2}' | sed 's/@.*//' | sort -u >/tmp/need
{
  nm -D --defined-only /usr/bin/Hyprland | awk '{print $3}'
  for lib in $(ldd /tmp/build/omarchy-tapestry.so | awk '/=>/ {print $3}'); do
    nm -D --defined-only "$lib" 2>/dev/null | awk '{print $3}'
  done
} | sed 's/@.*//' | sort -u >/tmp/have
# Weak symbols glibc's crt files reference in every shared object.
comm -23 /tmp/need /tmp/have | grep -vxE '_ITM_(de)?registerTMCloneTable|__gmon_start__' >/tmp/missing || true
if [[ -s /tmp/missing ]]; then
  echo "unresolved symbols:"; c++filt </tmp/missing | head -n 40
  exit 1
fi
echo "$(wc -l </tmp/need) imported symbols, all resolved"

step "tapestry.lua config passes"
touch /tmp/fake-plugin.so
OMARCHY_CANVAS_PLUGIN=/tmp/fake-plugin.so lua /src/tests/tapestry_lua_test.lua /src/lua/tapestry.lua

step "CLI scripts"
shellcheck -s bash /src/bin/tapestry /src/bin/tapestry-layout-toggle /src/tests/cli_test.sh /src/ci/*.sh
bash /src/tests/cli_test.sh ${OMARCHY_BIN:+"$OMARCHY_BIN"} | tail -n 1

step "install.sh, tapestry update and the release scripts (sealed: scratch HOME and /, fake pacman and sudo, release on loopback)"
shellcheck -x -s bash /src/install.sh /src/tests/install_test.sh /src/tests/release_test.sh
python3 -m py_compile /src/ci/release-manifest.py 2>/dev/null || python3 -I -c 'import ast, sys; ast.parse(open(sys.argv[1]).read())' /src/ci/release-manifest.py
# As a user: install.sh refuses root.
useradd -m builder >/dev/null 2>&1 || true
su builder -c 'bash /src/tests/install_test.sh' | tail -n 1
su builder -c 'bash /src/tests/release_test.sh' | tail -n 1

step "passkey-push (sealed: scratch HOME, fake services and shell, fake ntfy and Bark on loopback)"
shellcheck -x -s bash /src/passkey-push/passkey-push /src/tests/passkey_push/*.sh
bash /src/tests/passkey_push/run.sh

step "makepkg + namcap + installed file list"
useradd -m builder >/dev/null 2>&1 || true
rm -rf /tmp/pkgsrc && cp -r /src /tmp/pkgsrc && rm -rf /tmp/pkgsrc/build-*
chown -R builder /tmp/pkgsrc
su builder -c "cd /tmp/pkgsrc/packaging && CMAKE_BUILD_PARALLEL_LEVEL=$jobs makepkg -f --noconfirm >/tmp/makepkg.log 2>&1" || {
  tail -n 40 /tmp/makepkg.log
  exit 1
}
# check_contents PACKAGE EXPECTED: the package's files, sorted with LC_ALL=C, are EXPECTED.
check_contents() {
  local actual
  actual=$(bsdtar -tf "$1" | grep -v '/$' | grep -v '^\.' | LC_ALL=C sort)
  if [[ $actual != "$2" ]]; then
    echo "unexpected contents in $(basename "$1"):"; diff <(echo "$2") <(echo "$actual") || true
    exit 1
  fi
  echo "package contents ok: $(basename "$1")"
}
canvas_pkg=$(ls /tmp/pkgsrc/packaging/omarchy-tapestry-*.pkg.tar.zst)
passkey_pkg=$(ls /tmp/pkgsrc/packaging/passkey-push-*-any.pkg.tar.zst)
cp "$canvas_pkg" "$passkey_pkg" /out/
check_contents "$canvas_pkg" 'usr/bin/tapestry
usr/bin/tapestry-layout-toggle
usr/lib/omarchy-tapestry/install.sh
usr/lib/omarchy-tapestry/omarchy-tapestry.so
usr/lib/omarchy-tapestry/tapestry-arrange
usr/lib/omarchy-tapestry/xreal-ultrawide
usr/lib/omarchy-tapestry/xreal-wear
usr/share/licenses/omarchy-tapestry/LICENSE
usr/share/licenses/omarchy-tapestry/NOTICE
usr/share/omarchy-tapestry/dock/Dock.qml
usr/share/omarchy-tapestry/dock/manifest.json
usr/share/omarchy-tapestry/feedback-bar/BarWidget.qml
usr/share/omarchy-tapestry/feedback-bar/i18n/en.json
usr/share/omarchy-tapestry/feedback-bar/manifest.json
usr/share/omarchy-tapestry/feedback/Card.qml
usr/share/omarchy-tapestry/feedback/Panel.qml
usr/share/omarchy-tapestry/feedback/Service.qml
usr/share/omarchy-tapestry/feedback/i18n/en.json
usr/share/omarchy-tapestry/feedback/manifest.json
usr/share/omarchy-tapestry/feedback/tapestry-feedback.py
usr/share/omarchy-tapestry/glasses-time/GlassesTime.qml
usr/share/omarchy-tapestry/glasses-time/i18n/en.json
usr/share/omarchy-tapestry/glasses-time/manifest.json
usr/share/omarchy-tapestry/island/Island.qml
usr/share/omarchy-tapestry/island/manifest.json
usr/share/omarchy-tapestry/notifications/Service.qml
usr/share/omarchy-tapestry/notifications/manifest.json
usr/share/omarchy-tapestry/omnibar/BarWidget.qml
usr/share/omarchy-tapestry/omnibar/MenuSwitch.qml
usr/share/omarchy-tapestry/omnibar/Omnibar.qml
usr/share/omarchy-tapestry/omnibar/glow-bridge.py
usr/share/omarchy-tapestry/omnibar/i18n/en.json
usr/share/omarchy-tapestry/omnibar/manifest.json
usr/share/omarchy-tapestry/skills/tapestry-agent/SKILL.md
usr/share/omarchy-tapestry/skills/tapestry-present/SKILL.md
usr/share/omarchy-tapestry/tapestry-glasses.lua
usr/share/omarchy-tapestry/tapestry.lua'
check_contents "$passkey_pkg" 'usr/bin/passkey-push
usr/lib/systemd/user/passkey-push.service
usr/share/applications/passkey-push-pair.desktop
usr/share/licenses/passkey-push/LICENSE
usr/share/passkey-push/chromium-extension/manifest.json
usr/share/passkey-push/chromium-extension/route-to-usb-key.js
usr/share/passkey-push/plugin/Card.qml
usr/share/passkey-push/plugin/Pairing.qml
usr/share/passkey-push/plugin/Panel.qml
usr/share/passkey-push/plugin/manifest.json'
# Unversioned on purpose: an exact version would block every Hyprland upgrade (see PKGBUILD).
bsdtar -xOf "$canvas_pkg" .PKGINFO | grep -Ex 'depend = hyprland'
bsdtar -xOf "$canvas_pkg" .PKGINFO | grep -Ex 'depend = passkey-push'
# The package's old name, so pacman swaps it instead of installing both.
bsdtar -xOf "$canvas_pkg" .PKGINFO | grep -Ex 'conflict = omarchy-canvas'
bsdtar -xOf "$canvas_pkg" .PKGINFO | grep -Ex 'replaces = omarchy-canvas'
bsdtar -xOf "$passkey_pkg" .PKGINFO | grep -Ex 'arch = any'
bsdtar -xOf "$passkey_pkg" .PKGINFO | grep -Ex 'depend = cable-uhid-bridge'
namcap "$canvas_pkg" | grep -v 'LicenseRef' || true
namcap "$passkey_pkg" | grep -v 'LicenseRef' || true

if [[ -n ${CCACHE_DIR:-} ]] && command -v ccache >/dev/null; then
  echo "compile cache, whole run (the plugin builds twice: here and in makepkg):"
  { ccache -s | grep -E 'Hits|Misses|Cache size' | sed 's/^ */  /'; } || true
fi
echo
echo "linux checks passed"
