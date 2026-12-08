#!/usr/bin/env bash
# preflight.sh: does every pinned demo site (sites.env) load in the demo's real browser from here?
# Run it in the guest's desktop session (tests/demo/demo-vm preflight NAME does, from the driver).
#
#   preflight.sh [--proxy URL] [--wait SECONDS] [--keep] [ID...]
#
# For each site it opens the URL in a new window of the headed demo browser (browser.sh), waits,
# screenshots the screen, reads the window title and the page's accessible text (hypruse, when it
# is installed), and classifies the page: ok, consent, captcha, unusual-traffic, access-denied,
# login-wall or not-loaded. A curl from the same machine (through the same proxy, when one is
# given) is the second signal. It prints a table and writes it, with the screenshots, to
# ~/demo-out/preflight (preflight-proxy with --proxy). --keep leaves the windows open.
# Exit 0 when every site is ok or only shows a consent page (warmup.sh accepts those), else 1.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
DEMO_HERE=$here
# shellcheck source=tests/demo/sites.env
. "$here/sites.env"
# shellcheck source=tests/demo/lib.sh
. "$here/lib.sh"

proxy=${PROXY:-} wait_s=12 keep=0 only=()
while (($#)); do
  case $1 in
    --proxy) proxy=$2; shift 2 ;;
    --wait) wait_s=$2; shift 2 ;;
    --keep) keep=1; shift ;;
    -h | --help) sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) only+=("$1"); shift ;;
  esac
done
((${#only[@]})) || only=("${SITES[@]}")

out=$HOME/demo-out/preflight${proxy:+-proxy}
rm -rf "$out"
mkdir -p "$out"
UA='Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36'
curl_route=()
[[ -n $proxy ]] && curl_route=(--proxy "${proxy/socks5:/socks5h:}")

"$here/browser.sh" start ${proxy:+--proxy "$proxy"}

ipecho() { # the address the browser and curl leave from
  # A local page that puts the browser's address in its title (ipify answers cross-origin), so
  # the title says it without hypruse.
  local page=$out/ipecho.html addr title=""
  cat >"$page" <<'HTML'
<!doctype html><title>ip: ...</title><body style="font:48px system-ui;padding:2em">
<script>fetch("https://api.ipify.org?format=json").then(r => r.json())
  .then(j => { document.title = "ip: " + j.ip; document.body.textContent = "browser leaves from " + j.ip })
  .catch(e => { document.title = "ip: error"; document.body.textContent = String(e) })</script>
HTML
  addr=$(open_window "file://$page")
  for _ in $(seq 1 30); do
    sleep 0.5
    [[ -n $addr ]] && title=$(window_title "$addr")
    [[ $title == "ip: ..."* || -z $title ]] || break
  done
  grim "$out/00-ipecho.png" 2>/dev/null || true
  [[ -n $addr && $keep == 0 ]] && close_window "$addr"
  title=${title#ip: }
  echo "egress: browser ${title%% - *} | curl (direct) $(curl -fsS --max-time 10 https://api.ipify.org || echo '?')${proxy:+ | curl (proxy) $(curl -fsS --max-time 15 "${curl_route[@]}" https://api.ipify.org || echo '?')}"
}

table=$out/table.md
{
  echo "# preflight $(date -u +%Y-%m-%dT%H:%M:%SZ) route: ${proxy:-direct}"
  ipecho
  echo
  echo "| site | url | http | browser | title | screenshot |"
  echo "|---|---|---|---|---|---|"
} | tee "$table"

bad=0 n=0
for id in "${only[@]}"; do
  n=$((n + 1))
  url_var=SITE_${id}_URL
  url=${!url_var:?unknown site $id}
  http=$(curl -sS -o /dev/null -L --max-time 20 -A "$UA" -H 'Accept-Language: en-US,en;q=0.9' "${curl_route[@]}" \
    -w '%{http_code}' "$url" 2>/dev/null || echo ERR)
  addr=$(open_window "$url")
  sleep "$wait_s"
  shot=$(printf '%02d-%s.png' "$n" "$id")
  grim "$out/$shot" 2>/dev/null || shot="(grim failed)"
  title="" text=""
  if [[ -n $addr ]]; then
    title=$(hyprctl clients -j | jq -r --arg a "$addr" '.[] | select(.address == $a) | .title')
    if command -v hypruse >/dev/null; then
      timeout 30 hypruse ui --window "$addr" >"$out/${shot%.png}.txt" 2>&1 || true
      text=$(head -c 20000 "$out/${shot%.png}.txt")
    fi
  fi
  verdict=$(classify "$(tr '[:upper:]' '[:lower:]' <<<"$title $text")")
  [[ -n $addr ]] || verdict=no-window
  case $verdict in ok | consent) ;; *) bad=1 ;; esac
  [[ -n $addr && $keep == 0 ]] && close_window "$addr"
  printf '| %s | %s | %s | %s | %s | %s |\n' "$id" "$url" "$http" "$verdict" "${title//|//}" "$shot" | tee -a "$table"
done
echo
echo "preflight: table and screenshots in $out (verdicts come from the title and page text; look at the screenshots)"
exit "$bad"
