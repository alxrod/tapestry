#!/usr/bin/env bash
# warmup.sh: one pass over the demo's sites in the demo browser before recording, so the cookies
# the recording needs are in its profile: consent banners accepted (Google's "Accept all" and the
# like), each site's first-visit interstitials behind it. Run it in the guest's desktop session.
#
#   warmup.sh [--proxy URL] [--wait SECONDS] [ID...]
#
# Use the same --proxy the recording will use: cookies a site sets for one address may not carry
# to another. Accepting goes through hypruse (`click_ui` by the button's name); a page that shows
# a captcha, or a consent button hypruse can't find, is listed with the commands for a human to
# solve it from the driver: `omarchy-vm shot NAME` to see it, `omarchy-vm mouse NAME click X Y`.
# The windows are left open for that; `browser.sh stop` closes them all.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
DEMO_HERE=$here
# shellcheck source=tests/demo/sites.env
. "$here/sites.env"
# shellcheck source=tests/demo/lib.sh
. "$here/lib.sh"

proxy=${PROXY:-} wait_s=10 only=()
while (($#)); do
  case $1 in
    --proxy) proxy=$2; shift 2 ;;
    --wait) wait_s=$2; shift 2 ;;
    -h | --help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) only+=("$1"); shift ;;
  esac
done
# Google's own consent covers every Google page, so google.com comes first.
((${#only[@]})) || only=(google "${SITES[@]}")
# shellcheck disable=SC2034 # read through ${!url_var}
SITE_google_URL='https://www.google.com/?hl=en'

"$here/browser.sh" start ${proxy:+--proxy "$proxy"}
ACCEPT=("Accept all" "Accept All" "Accept all cookies" "Accept All Cookies" "Accept" "I agree" "Agree" "Allow all" "Allow all cookies" "Got it" "OK")

accept_consent() { # accept_consent ADDR: press the first accept button hypruse finds
  local name
  command -v hypruse >/dev/null || return 1
  for name in "${ACCEPT[@]}"; do
    if timeout 20 hypruse click_ui "$name" --window "$1" >/dev/null 2>&1; then
      echo "$name"
      return 0
    fi
  done
  return 1
}

human=()
for id in "${only[@]}"; do
  url_var=SITE_${id}_URL
  url=${!url_var:?unknown site $id}
  addr=$(open_window "$url")
  if [[ -z $addr ]]; then echo "$id: no window"; human+=("$id: no window opened"); continue; fi
  sleep "$wait_s"
  verdict=$(classify "$(tr '[:upper:]' '[:lower:]' <<<"$(window_title "$addr") $(page_text "$addr")")")
  case $verdict in
    consent)
      if pressed=$(accept_consent "$addr"); then
        sleep 3
        after=$(classify "$(tr '[:upper:]' '[:lower:]' <<<"$(window_title "$addr") $(page_text "$addr")")")
        echo "$id: consent: pressed \"$pressed\", now $after"
        [[ $after == ok ]] || human+=("$id ($addr): still $after after \"$pressed\"")
      else
        echo "$id: consent: no accept button found"
        human+=("$id ($addr): consent page, press its accept button")
      fi ;;
    ok) echo "$id: ok" ;;
    *) echo "$id: $verdict"; human+=("$id ($addr): $verdict") ;;
  esac
done

if ((${#human[@]})); then
  echo
  echo "Needs a human (windows left open; from the driver: omarchy-vm shot NAME, then"
  echo "omarchy-vm mouse NAME click X Y / omarchy-vm type NAME TEXT):"
  printf '  %s\n' "${human[@]}"
  exit 1
fi
echo "warmup: every site ok in the demo browser's profile"
