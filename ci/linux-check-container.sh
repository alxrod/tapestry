#!/usr/bin/env bash
# Runs inside the ci/build.Dockerfile image with the repo at /src (read-only) and results at /out.
set -euo pipefail

{
  echo "omarchy channel: $(cat /etc/omarchy-canvas-build-channel 2>/dev/null || echo unknown)"
  echo "hyprland: $(pacman -Q hyprland)"
  echo "compiler: $(c++ --version | head -n1)"
  echo "hyprland_build_id: $(readelf -nW /usr/bin/Hyprland | sed -n 's/.*Build ID: //p')"
} | tee /out/build-env.txt

step() { echo; echo "== $*"; }

step "compile plugin + CTest (GCC, Hyprland headers)"
cmake -S /src -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DOMARCHY_CANVAS_BUILD_PLUGIN=ON >/out/compile.log 2>&1
cmake --build /tmp/build -- -k 0 >>/out/compile.log 2>&1 || {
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

step "makepkg + namcap + installed file list"
useradd -m builder >/dev/null 2>&1 || true
rm -rf /tmp/pkgsrc && cp -r /src /tmp/pkgsrc && rm -rf /tmp/pkgsrc/build-*
chown -R builder /tmp/pkgsrc
su builder -c "cd /tmp/pkgsrc/packaging && makepkg -f --noconfirm >/tmp/makepkg.log 2>&1" || {
  tail -n 40 /tmp/makepkg.log
  exit 1
}
pkg=$(ls /tmp/pkgsrc/packaging/omarchy-canvas-*.pkg.tar.zst)
cp "$pkg" /out/
expected='usr/bin/omarchy-canvas
usr/bin/omarchy-canvas-layout-toggle
usr/lib/omarchy-canvas/omarchy-canvas.so
usr/lib/omarchy-canvas/xreal-ultrawide
usr/lib/omarchy-canvas/xreal-wear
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
usr/share/omarchy-canvas/omnibar/manifest.json
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/01-starship-launch-mono.webp
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/02-cherry-blossom-white.webp
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/03-pastel-clouds.webp
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/04-elegant-blue-wave.webp
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/05-abstract-wave.webp
usr/share/omarchy-canvas/themes/canvas-lupine/backgrounds/06-omarchy.webp
usr/share/omarchy-canvas/themes/canvas-lupine/colors.toml
usr/share/omarchy-canvas/themes/canvas-lupine/preview.png'
actual=$(bsdtar -tf "$pkg" | grep -v '/$' | grep -v '^\.' | sort)
if [[ $actual != "$expected" ]]; then
  echo "unexpected package contents:"; echo "$actual"
  exit 1
fi
echo "package contents ok: $(basename "$pkg")"
# Unversioned on purpose: an exact version would block every Hyprland upgrade (see PKGBUILD).
bsdtar -xOf "$pkg" .PKGINFO | grep -Ex 'depend = hyprland'
namcap "$pkg" | grep -v 'LicenseRef' || true

echo
echo "linux checks passed"
