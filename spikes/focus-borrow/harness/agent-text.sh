#!/usr/bin/env bash
# In the guest: N bursts of agent text into ADDR, by METHOD (keys, paste or ime), each of LEN characters,
# with a random pause between. Prints one JSON line per burst like agent-bursts.sh.
#   agent-text.sh ADDR N PAUSE_MS METHOD LEN [CHORD]
set -uo pipefail
addr=$1 n=${2:-10} pause_ms=${3:-1500} method=${4:-keys} len=${5:-25} chord=${6:-ctrl+v}
case $chord in
  ctrl+v) chord_events=(+29 p76 r76 -29) ;;
  ctrl+shift+v) chord_events=(+29 +42 p76 r76 -42 -29) ;;
  *) echo "unknown chord $chord" >&2; exit 2 ;;
esac
for ((i = 1; i <= n; i++)); do
  head="<${method:0:1}$i "
  body=$(printf '%*s' $((len - ${#head} - 1)) '' | tr ' ' 'x')
  text="$head$body>"
  start=$(date +%s%3N)
  if [[ $method == paste ]]; then
    f=$(mktemp); printf '%s' "$text" >"$f"
    reply=$(hyprctl -- deskpilot paste "$addr" hidden "$f" 30 10 none "${chord_events[@]}" 2>&1)
  elif [[ $method == ime ]]; then
    f=$(mktemp); printf '%s' "$text" >"$f"
    reply=$(hyprctl -- deskpilot ime "$addr" hidden "$f" 30 10 none +42 -42 2>&1)
  else
    words=()
    for ((j = 0; j < ${#text}; j++)); do words+=("t$(printf '%x' "'${text:j:1}")"); done
    if ((${#words[@]} > 300)); then
      # A long sequence goes ahead in parts, as tapestry stages it.
      txn=fb$i$RANDOM
      for ((k = 0; k < ${#words[@]}; k += 300)); do hyprctl -- deskpilot stage "$txn" "${words[@]:k:300}" >/dev/null; done
      reply=$(hyprctl -- deskpilot keys "$addr" hidden 30 10 "$txn" 2>&1)
    else
      reply=$(hyprctl -- deskpilot keys "$addr" hidden 30 10 none "${words[@]}" 2>&1)
    fi
  fi
  while ticket=$(jq -er '.pending // empty' <<<"$reply" 2>/dev/null); do
    reply=$(hyprctl -- deskpilot wait "$ticket" 2>&1)
  done
  end=$(date +%s%3N)
  jq -cn --arg text "$text" --argjson start "$start" --argjson end "$end" --arg reply "$reply" \
    '{burst: $text, start: $start, end: $end, reply: ($reply | fromjson? // $reply)}'
  [[ ${f:-} ]] && rm -f "$f"
  sleep "$(awk -v m="$pause_ms" 'BEGIN { srand(); printf "%.3f", (m / 2 + rand() * m) / 1000 }')"
done
