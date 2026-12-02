#!/usr/bin/env bash
# Runs inside the ci/build.Dockerfile image with the repo at /src (read-only) and results at /out.
set -euo pipefail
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

step() { echo; echo "== $*"; }

step "compile plugin + CTest (GCC, Hyprland headers)"
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DOMARCHY_CANVAS_BUILD_PLUGIN=ON >/out/compile.log 2>&1
cmake --build /tmp/build --parallel "$jobs" -- -k 0 >>/out/compile.log 2>&1 || {
  grep -E "error:|FAILED" /out/compile.log | head -n 60
  exit 1
}
ctest --test-dir /tmp/build --output-on-failure --no-tests=error | tail -n 3
cp /tmp/build/omarchy-canvas.so /out/
sha256sum /out/omarchy-canvas.so | tee -a /out/build-env.txt

step "every symbol the plugin imports is exported by Hyprland or a linked library"
nm -D --undefined-only /tmp/build/omarchy-canvas.so | awk '{print $2}' | sed 's/@.*//' | sort -u >/tmp/need
{
  nm -D --defined-only /usr/bin/Hyprland | awk '{print $3}'
  for lib in $(ldd /tmp/build/omarchy-canvas.so | awk '/=>/ {print $3}'); do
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

step "canvas.lua config passes"
touch /tmp/fake-plugin.so
OMARCHY_CANVAS_PLUGIN=/tmp/fake-plugin.so lua /src/tests/canvas_lua_test.lua /src/lua/canvas.lua

step "CLI scripts"
shellcheck -s bash /src/bin/omarchy-canvas /src/bin/omarchy-canvas-layout-toggle /src/tests/cli_test.sh /src/ci/*.sh
bash /src/tests/cli_test.sh ${OMARCHY_BIN:+"$OMARCHY_BIN"} | tail -n 1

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
canvas_pkg=$(ls /tmp/pkgsrc/packaging/omarchy-canvas-*.pkg.tar.zst)
passkey_pkg=$(ls /tmp/pkgsrc/packaging/passkey-push-*-any.pkg.tar.zst)
cp "$canvas_pkg" "$passkey_pkg" /out/
check_contents "$canvas_pkg" 'usr/bin/omarchy-canvas
usr/bin/omarchy-canvas-layout-toggle
usr/lib/omarchy-canvas/omarchy-canvas.so
usr/lib/omarchy-canvas/xreal-ultrawide
usr/lib/omarchy-canvas/xreal-wear
usr/share/licenses/omarchy-canvas/LICENSE
usr/share/omarchy-canvas/canvas-glasses.lua
usr/share/omarchy-canvas/canvas.lua
usr/share/omarchy-canvas/dock/Dock.qml
usr/share/omarchy-canvas/dock/manifest.json
usr/share/omarchy-canvas/glasses-time/GlassesTime.qml
usr/share/omarchy-canvas/glasses-time/i18n/en.json
usr/share/omarchy-canvas/glasses-time/manifest.json
usr/share/omarchy-canvas/island/Island.qml
usr/share/omarchy-canvas/island/manifest.json
usr/share/omarchy-canvas/notifications/Service.qml
usr/share/omarchy-canvas/notifications/manifest.json
usr/share/omarchy-canvas/omnibar/BarWidget.qml
usr/share/omarchy-canvas/omnibar/MenuSwitch.qml
usr/share/omarchy-canvas/omnibar/Omnibar.qml
usr/share/omarchy-canvas/omnibar/glow-bridge.py
usr/share/omarchy-canvas/omnibar/i18n/en.json
usr/share/omarchy-canvas/omnibar/manifest.json'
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
bsdtar -xOf "$passkey_pkg" .PKGINFO | grep -Ex 'arch = any'
bsdtar -xOf "$passkey_pkg" .PKGINFO | grep -Ex 'depend = cable-uhid-bridge'
namcap "$canvas_pkg" | grep -v 'LicenseRef' || true
namcap "$passkey_pkg" | grep -v 'LicenseRef' || true

echo
echo "linux checks passed"
