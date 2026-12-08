#!/usr/bin/env bash
# A live panel for the demo recording: the freeze setting, the text method, deskpilot's borrow
# counts and durations, and the agent's page as it fills, read every 300 ms. The table at the
# bottom is what the spike measured on this VM (25 and 500 characters, user idle).
while :; do
  freeze=$(hyprctl getoption plugin:tapestry:focus_borrow_freeze | awk '/int:/ {print $2}')
  rules=$(hyprctl getoption plugin:tapestry:focus_borrow | sed -n 's/^str: //p')
  dp=$(hyprctl -- deskpilot borrowstats)
  agent=$(curl -s http://127.0.0.1:8000/log | jq -r 'select(.src=="agent" and .type=="state") | .value' | tail -1)
  active=$(hyprctl activewindow -j | jq -r .title)
  printf '\033[H\033[2J'
  printf 'freeze (snapshot of your window): %s\n' "$([[ $freeze == 1 ]] && echo ON || echo OFF)"
  printf 'text method: %s\n\n' "$([[ $rules == *method:paste* ]] && echo paste || echo keys)"
  jq -r '"key/paste borrows: \(.borrows)   preempted: \(.preempts)\nlast borrow: \((.borrow_ms[-1] // 0) * 10 | floor / 10) ms\nclick borrows: \(.pointer_borrows)   last: \((.pointer_borrow_ms[-1] // 0) * 100 | floor / 100) ms\nwaiting: \(.waiting)"' <<<"$dp"
  printf '\nHyprland active window: %s\n\nagent page (hidden, same Chrome process):\n%s\n' "$active" "$(fold -w 60 <<<"${agent: -180}")"
  cat <<'TABLE'

borrow, measured (p50 ms)   25 chars   500 chars
  keys, ack every key         171          -
  keys, ack every 32           77        937
  paste (one chord)            10         16
  ime commit (--enable-wayland-ime) 43    34
  click (one turn)            0.05
+ snapshot ~5, snapshot held ~70 after
TABLE
  sleep 0.3
done
