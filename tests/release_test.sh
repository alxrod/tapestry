#!/usr/bin/env bash
# Tests the release pipeline's scripts that run without a build: ci/release-manifest.py (fragments
# into manifest.json and SHA256SUMS) and ci/hyprland-watch.sh (which served Hyprland builds the
# manifest lacks), against fixture repo databases served by python's http.server on 127.0.0.1.
# Usage: tests/release_test.sh
# Conditions are passed to check() as single-quoted strings and evaluated there.
# shellcheck disable=SC2016,SC2034,SC2329
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
merge=$root/ci/release-manifest.py
watch=$root/ci/hyprland-watch.sh
publish=$root/ci/hyprland-watch-publish.sh
work=$(mktemp -d)
server_pid=""
cleanup() {
  [[ -z $server_pid ]] || kill "$server_pid" 2>/dev/null || true
  rm -rf "$work"
}
trap cleanup EXIT
export LC_ALL=C
blackhole=http://127.0.0.1:9
export http_proxy=$blackhole https_proxy=$blackhole HTTPS_PROXY=$blackhole ALL_PROXY=$blackhole \
  all_proxy=$blackhole no_proxy=127.0.0.1 NO_PROXY=127.0.0.1

fail=0 count=0
check() { count=$((count + 1)); if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }

id_a=aaaaaaaaaaaa1111111111111111111111111111
id_b=bbbbbbbbbbbb2222222222222222222222222222
# fragment DIR CHANNEL ARCH BUILD_ID HYPR_SHA [passkey] [bridge]: what ci/build-release.sh writes.
fragment() {
  local dir=$1 channel=$2 arch=$3 id=$4 hsha=$5 e=() f
  mkdir -p "$dir"
  add() { # FILE NAME VERSION ARCH [EXTRA]
    echo "$1 built in $channel" >"$dir/$1"
    e+=("$(jq -cn --arg file "$1" --arg name "$2" --arg version "$3" --arg arch "$4" \
      --arg sha "$(sha256sum "$dir/$1" | cut -d' ' -f1)" --argjson size "$(stat -c %s "$dir/$1")" \
      --argjson extra "${5:-null}" \
      '{name: $name, version: $version, arch: $arch, file: $file, sha256: $sha, size: $size} + ($extra // {})')")
  }
  f=omarchy-tapestry-0.3.0-1-$arch-hypr${id:0:12}.pkg.tar.zst
  add "$f" omarchy-tapestry 0.3.0-1 "$arch" "$(jq -cn --arg c "$channel" --arg id "$id" --arg hs "$hsha" \
    '{channels: [$c], hyprland_version: "0.57.2-12", hyprland_pkg_sha256: $hs, hyprland_build_id: $id}')"
  [[ ${6:-} != passkey ]] || add passkey-push-0.3.0-1-any.pkg.tar.zst passkey-push 0.3.0-1 any
  [[ ${7:-} != bridge ]] || add "cable-uhid-bridge-0.1.1-1-$arch.pkg.tar.zst" cable-uhid-bridge 0.1.1-1 "$arch"
  printf '%s\n' "${e[@]}" | jq -s --arg c "$channel" --arg a "$arch" '{channel: $c, arch: $a, packages: .}' \
    >"$dir/fragment-$channel-$arch.json"
}
sha_x=$(printf x | sha256sum | cut -d' ' -f1)
sha_y=$(printf y | sha256sum | cut -d' ' -f1)
sha_z=$(printf z | sha256sum | cut -d' ' -f1)
fragment "$work/dist/x86_64-edge" edge x86_64 "$id_a" "$sha_x"
fragment "$work/dist/x86_64-rc" rc x86_64 "$id_a" "$sha_x" passkey bridge
fragment "$work/dist/aarch64-rc" rc aarch64 "$id_a" "$sha_z" "" bridge
echo '#!/usr/bin/env bash' >"$work/install.sh"

# ---- a new release
rc=0
python3 "$merge" --out "$work/release" --tag v0.3.0 --version 0.3.0-1 --min-hyprland 0.56.0 \
  --asset "$work/install.sh" "$work"/dist/*/fragment-*.json >"$work/out" 2>&1 || rc=$?
m=$work/release/manifest.json
check "merge: succeeds" '[[ $rc == 0 ]]'
check "merge: format 1, tag, version, min_hyprland, times" 'jq -e ".format == 1 and .tag == \"v0.3.0\" and .version == \"0.3.0-1\" and .min_hyprland == \"0.56.0\" and (.created | test(\"Z$\")) and (.updated | test(\"Z$\"))" "$m" >/dev/null'
check "merge: one entry per file" '[[ $(jq ".packages | length" "$m") == 5 ]]'
check "merge: two channels with the same Hyprland build share one plugin entry" '[[ $(jq -c "[.packages[] | select(.name == \"omarchy-tapestry\" and .arch == \"x86_64\") | .channels]" "$m") == "[[\"edge\",\"rc\"]]" ]]'
check "merge: the plugin entry has what install.sh and hyprland-watch read" 'jq -e "[.packages[] | select(.name == \"omarchy-tapestry\")] | all(.version and .arch and .file and (.sha256 | length == 64) and .size and .hyprland_build_id and .hyprland_version and .hyprland_pkg_sha256)" "$m" >/dev/null'
check "merge: the kept package is the first fragment's" '[[ $(cat "$work/release/omarchy-tapestry-0.3.0-1-x86_64-hypr${id_a:0:12}.pkg.tar.zst") == *edge ]]'
check "merge: every package is in the output folder" '[[ $(find "$work/release" -name "*.pkg.tar.zst" | wc -l) == 5 ]]'
check "merge: SHA256SUMS checks out, install.sh included" '(cd "$work/release" && cp "$work/install.sh" . && sha256sum -c --quiet SHA256SUMS) && [[ $(wc -l <"$work/release/SHA256SUMS") == 6 ]]'

rc=0
python3 "$merge" --out "$work/bad" --tag v0.4.0 --version 0.4.0-1 "$work"/dist/x86_64-rc/fragment-*.json >"$work/out" 2>&1 || rc=$?
check "merge: a fragment of another version is refused" '[[ $rc != 0 ]] && grep -q "the release is 0.4.0-1" "$work/out"'
echo changed >>"$work/dist/aarch64-rc/cable-uhid-bridge-0.1.1-1-aarch64.pkg.tar.zst"
rc=0
python3 "$merge" --out "$work/bad2" --tag v0.3.0 --version 0.3.0-1 "$work"/dist/aarch64-rc/fragment-*.json >"$work/out" 2>&1 || rc=$?
check "merge: a package that isn't the fragment's sha256 is refused" '[[ $rc != 0 ]] && grep -q "sha256" "$work/out"'

# ---- hyprland-watch adds a build to the release
fragment "$work/dist2/aarch64-rc" rc aarch64 "$id_b" "$sha_y"
created=$(jq -r .created "$m")
rc=0
python3 "$merge" --base "$m" --out "$work/release2" --asset "$work/install.sh" \
  "$work"/dist2/*/fragment-*.json >"$work/out" 2>&1 || rc=$?
m2=$work/release2/manifest.json
check "watch merge: succeeds, keeps the older entries" '[[ $rc == 0 && $(jq ".packages | length" "$m2") == 6 ]]'
check "watch merge: only the new package is in the output folder" '[[ $(find "$work/release2" -name "*.pkg.tar.zst") == *hypr${id_b:0:12}.pkg.tar.zst ]]'
check "watch merge: created stays, SHA256SUMS lists everything" '[[ $(jq -r .created "$m2") == "$created" && $(wc -l <"$work/release2/SHA256SUMS") == 7 ]]'

# ---- hyprland-watch.sh against fixture databases
srv=$work/srv
db() { # FILE COMPRESSOR NAME VERSION SHA...: a repo database with these packages
  local out=$1 comp=$2 d
  shift 2
  d=$(mktemp -d)
  while (($#)); do
    mkdir -p "$d/$1-$2"
    printf '%%FILENAME%%\n%s-%s-x.pkg.tar.zst\n\n%%NAME%%\n%s\n\n%%VERSION%%\n%s\n\n%%SHA256SUM%%\n%s\n\n' "$1" "$2" "$1" "$2" "$3" >"$d/$1-$2/desc"
    shift 3
  done
  mkdir -p "$(dirname "$out")"
  tar -C "$d" -cf - . | "$comp" -c >"$out"
  rm -rf "$d"
}
# x86_64: Hyprland from [omarchy] (zstd), the same package on rc and edge. aarch64 rc: no Hyprland
# in [omarchy], so it comes from the mirror's [extra] (gzip).
db "$srv/pkgs/rc/x86_64/omarchy.db" zstd aether 1-1 "$sha_y" hyprland 0.57.2-12 "$sha_x" walker 2-1 "$sha_y"
db "$srv/pkgs/edge/x86_64/omarchy.db" zstd hyprland 0.57.2-12 "$sha_x"
db "$srv/pkgs/rc/aarch64/omarchy.db" zstd aether 1-1 "$sha_x"
db "$srv/mirror/rc/aarch64/extra.db" gzip hyprland 0.57.2-11 "$sha_y"
# stable x86_64: Hyprland 0.56.2, the minimum's minor. "old": a Hyprland older than the minimum.
db "$srv/pkgs/stable/x86_64/omarchy.db" zstd hyprland 0.56.2-4 "$sha_z"
db "$srv/pkgs/old/x86_64/omarchy.db" zstd hyprland 0.55.1-1 "$sha_y"
port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
python3 -m http.server --bind 127.0.0.1 --directory "$srv" "$port" >"$work/server.log" 2>&1 &
server_pid=$!
for _ in $(seq 50); do
  curl -fsS -o /dev/null "http://127.0.0.1:$port/pkgs/rc/x86_64/omarchy.db" 2>/dev/null && break
  sleep 0.1
done
export OMARCHY_PKGS_URL=http://127.0.0.1:$port/pkgs OMARCHY_MIRROR_URL=http://127.0.0.1:$port/mirror
empty=$work/empty.json
echo '{"format": 1, "packages": []}' >"$empty"
watch_run() { CHANNELS=$1 ARCHES=$2 bash "$watch" "$3" 2>"$work/watch.err"; }

check "watch: an empty manifest needs a build per CPU, the shared x86_64 package built once" \
  '[[ $(watch_run "rc edge" "x86_64 aarch64" "$empty") == "[{\"channel\":\"rc\",\"arch\":\"x86_64\",\"runner\":\"ubuntu-latest\",\"hyprland\":\"0.57.2-12\"},{\"channel\":\"rc\",\"arch\":\"aarch64\",\"runner\":\"ubuntu-24.04-arm\",\"hyprland\":\"0.57.2-11\"}]" ]]'
check "watch: says why edge x86_64 isn't built again" 'grep -q "edge x86_64: .* built once" "$work/watch.err"'
check "watch: the release covers x86_64 (same package sha256); aarch64's mirror Hyprland isn't" \
  '[[ $(watch_run "rc edge" "x86_64 aarch64" "$m") == "[{\"channel\":\"rc\",\"arch\":\"aarch64\",\"runner\":\"ubuntu-24.04-arm\",\"hyprland\":\"0.57.2-11\"}]" ]]'
check "watch: after that build is added, nothing to do" '[[ $(watch_run "rc" "aarch64" "$m2") == "[]" ]]'
check "watch: an unreachable channel is skipped, not fatal" '[[ $(watch_run "nowhere" "x86_64" "$m") == "[]" ]] && grep -q "nowhere x86_64: .*skipped" "$work/watch.err"'
check "watch: stable is a default channel, and its Hyprland 0.56.2 is new enough to build for" \
  '[[ $(watch_run "" "x86_64" "$m") == "[{\"channel\":\"stable\",\"arch\":\"x86_64\",\"runner\":\"ubuntu-latest\",\"hyprland\":\"0.56.2-4\"}]" ]] && grep -q "rc x86_64: .* covered" "$work/watch.err"'
check "watch: a channel older than min_hyprland is skipped, the others still checked" \
  '[[ $(watch_run "old rc" "x86_64 aarch64" "$m") == "[{\"channel\":\"rc\",\"arch\":\"aarch64\",\"runner\":\"ubuntu-24.04-arm\",\"hyprland\":\"0.57.2-11\"}]" ]] && grep -q "old x86_64: hyprland 0.55.1-1 is older than 0.56.0; skipped" "$work/watch.err"'
check "watch: a manifest without min_hyprland skips nothing" \
  '[[ $(watch_run "old" "x86_64" "$empty") == "[{\"channel\":\"old\",\"arch\":\"x86_64\",\"runner\":\"ubuntu-latest\",\"hyprland\":\"0.55.1-1\"}]" ]]'

# ---- hyprland-watch-publish.sh with a fake gh: the release is $m and its install.sh
mkdir -p "$work/gh-bin" "$work/gh-release"
cp "$m" "$work/gh-release/manifest.json"
cp "$work/install.sh" "$work/gh-release/install.sh"
cat >"$work/gh-bin/gh" <<'GH'
#!/usr/bin/env bash
# gh release download TAG -p A -p B -D DIR | gh release upload TAG --clobber FILE...
echo "gh $*" >>"$GH_CALLS"
[[ $1 == release ]] || exit 1
case $2 in
  download)
    shift 3
    pats=() dir=.
    while (($#)); do
      case $1 in -p) pats+=("$2"); shift 2 ;; -D) dir=$2; shift 2 ;; *) shift ;; esac
    done
    mkdir -p "$dir"
    for p in "${pats[@]}"; do cp "$GH_RELEASE/$p" "$dir/"; done ;;
  upload)
    shift 3
    [[ $1 == --clobber ]] && shift
    cp "$@" "$GH_RELEASE/" ;;
  *) exit 1 ;;
esac
GH
chmod +x "$work/gh-bin/gh"
publish_run() { # DIST
  rc=0
  PATH=$work/gh-bin:$PATH GH_CALLS=$work/gh-calls GH_RELEASE=$work/gh-release bash "$publish" v0.3.0 "$1" \
    >"$work/out" 2>&1 || rc=$?
}
: >"$work/gh-calls"
mkdir -p "$work/dist-none"
publish_run "$work/dist-none"
check "publish: no builds (every leg failed) changes nothing" \
  '[[ $rc == 0 && ! -s $work/gh-calls ]] && cmp -s "$m" "$work/gh-release/manifest.json" && grep -q "unchanged" "$work/out"'
publish_run "$work/dist-missing"
check "publish: no download folder at all changes nothing either" '[[ $rc == 0 && ! -s $work/gh-calls ]]'
publish_run "$work/dist2"
check "publish: adds the new package, then the manifest and SHA256SUMS" \
  '[[ $rc == 0 ]] && grep -n "upload" "$work/gh-calls" | head -n1 | grep -q "hypr${id_b:0:12}.pkg.tar.zst" && tail -n1 "$work/gh-calls" | grep -q "manifest.json .*SHA256SUMS"'
check "publish: the uploaded manifest keeps the older entries and lists the new build" \
  '[[ $(jq ".packages | length" "$work/gh-release/manifest.json") == 6 ]] && jq -e --arg id "$id_b" "any(.packages[]; .hyprland_build_id == \$id)" "$work/gh-release/manifest.json" >/dev/null'

echo "$count checks, $([[ $fail == 0 ]] && echo "all passed" || echo "some FAILED")"
exit "$fail"
