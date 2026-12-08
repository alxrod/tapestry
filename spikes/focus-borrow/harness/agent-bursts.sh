#!/usr/bin/env bash
# In the guest: N bursts of hidden keys into the agent's window ADDR through deskpilot, as
# `tapestry agent type` sends them (hold 30 ms, gap 10 ms), each a short numbered phrase, with a
# random pause between. Prints one JSON line per burst: its text, start and end (ms since the
# epoch) and deskpilot's reply.
set -uo pipefail
addr=$1 n=${2:-20} pause_ms=${3:-1500}
for ((i = 1; i <= n; i++)); do
  text="<a$i quick agent burst> "
  words=()
  for ((j = 0; j < ${#text}; j++)); do words+=("t$(printf '%x' "'${text:j:1}")"); done
  start=$(date +%s%3N)
  reply=$(hyprctl -- deskpilot keys "$addr" hidden 30 10 none "${words[@]}" 2>&1)
  while ticket=$(jq -er '.pending // empty' <<<"$reply" 2>/dev/null); do
    reply=$(hyprctl -- deskpilot wait "$ticket" 2>&1)
  done
  end=$(date +%s%3N)
  jq -cn --arg text "$text" --argjson start "$start" --argjson end "$end" --arg reply "$reply" \
    '{burst: $text, start: $start, end: $end, reply: ($reply | fromjson? // $reply)}'
  sleep "$(awk -v m="$pause_ms" 'BEGIN { srand(); printf "%.3f", (m / 2 + rand() * m) / 1000 }')"
done
