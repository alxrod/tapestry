#!/usr/bin/env bash
# browser.sh: the demo's browser, in the guest's desktop session. The demo, the preflight and the
# warm-up all use one headed Chromium (Omarchy's default browser) with the user's own profile, so
# consent cookies the warm-up accepts are there for the recording.
#
#   browser.sh start [--proxy URL]   start it (restart it when it runs with other settings).
#                                    --proxy socks5://127.0.0.1:1080 sends only this browser's
#                                    traffic, its DNS lookups included, through that proxy; nothing else on
#                                    the machine uses it. PROXY in the environment does the same.
#   browser.sh open URL              open URL in a new window of the running browser (starts it)
#   browser.sh stop                  close it
#   browser.sh status                say whether it runs, and through which proxy
#
# DEMO_BROWSER overrides the binary (default: chromium, else google-chrome-stable).
set -euo pipefail

state_dir=${XDG_STATE_HOME:-$HOME/.local/state}/tapestry-demo
mkdir -p "$state_dir"
state=$state_dir/browser.proxy

browser_bin() {
  if [[ -n ${DEMO_BROWSER:-} ]]; then echo "$DEMO_BROWSER"; return; fi
  local b
  for b in chromium google-chrome-stable chrome; do
    command -v "$b" >/dev/null && { echo "$b"; return; }
  done
  echo "browser.sh: no chromium or google-chrome-stable on PATH (set DEMO_BROWSER)" >&2
  exit 1
}
BIN=$(browser_bin)
PROC=$(basename "$BIN")
[[ $PROC == google-chrome-stable ]] && PROC=chrome

running() { pgrep -x "$PROC" >/dev/null; }

flags() { # flags PROXY
  # Accessibility on, so hypruse (and preflight.sh) can read the page's text.
  local f=(--no-first-run --no-default-browser-check --force-renderer-accessibility)
  if [[ -n $1 ]]; then
    # Chrome sends host names to a socks5 proxy, so lookups happen at the far end too. Not
    # --host-resolver-rules: Chrome shows an "unsupported command-line flag" bar for it.
    f+=("--proxy-server=$1")
  fi
  printf '%s\n' "${f[@]}"
}

start() {
  local proxy=${PROXY:-}
  while (($#)); do
    case $1 in
      --proxy) proxy=$2; shift 2 ;;
      *) echo "browser.sh start: unknown option $1" >&2; exit 2 ;;
    esac
  done
  if running; then
    if [[ $(cat "$state" 2>/dev/null) == "$proxy" ]]; then return 0; fi
    # Chromium takes flags only at its first start: a running one must go for the proxy to change.
    echo "browser.sh: restarting $PROC for proxy '${proxy:-none}'" >&2
    stop
  fi
  local f
  mapfile -t f < <(flags "$proxy")
  printf '%s' "$proxy" >"$state"
  setsid -f "$BIN" "${f[@]}" >"$state_dir/browser.log" 2>&1
  for _ in $(seq 1 40); do running && break; sleep 0.25; done
  running || { echo "browser.sh: $BIN didn't start (log: $state_dir/browser.log)" >&2; exit 1; }
  # The first window comes up with the start page; give it a moment.
  sleep 2
}

stop() {
  running || return 0
  pkill -x "$PROC" || true
  for _ in $(seq 1 40); do running || break; sleep 0.25; done
  pkill -9 -x "$PROC" 2>/dev/null || true
  rm -f "$state"
}

open_url() {
  running || start
  local f
  mapfile -t f < <(flags "$(cat "$state" 2>/dev/null)")
  setsid -f "$BIN" "${f[@]}" --new-window "$1" >>"$state_dir/browser.log" 2>&1
}

case ${1:-} in
  start) shift; start "$@" ;;
  open) [[ -n ${2:-} ]] || { echo "usage: browser.sh open URL" >&2; exit 2; }; open_url "$2" ;;
  stop) stop ;;
  status)
    if running; then echo "running ($BIN), proxy: $(cat "$state" 2>/dev/null || true)"; else echo "not running"; fi ;;
  *) sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2 ;;
esac
