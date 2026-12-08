#!/usr/bin/env bash
# On the omarchy-vm workspace machine: the scripted user. Types CHUNKS words on the VM's virtual
# keyboard (QMP, so Hyprland and deskpilot see a real keyboard), with pauses of 0.3-2.5 s between
# them, so the agent sometimes finds the user idle and sometimes is cut off mid-burst. Prints the
# typed text, so it can be checked against what the user's page ended with.
set -euo pipefail
chunks=${1:-30}
host=${OMVM_HOST:-$HOME/bin/omvm-host}
typed=""
for ((i = 1; i <= chunks; i++)); do
  word="u$i-typed "
  "$host" type "$word"
  typed+=$word
  sleep "$(awk -v s="$RANDOM" 'BEGIN { srand(s); printf "%.2f", 0.3 + rand() * 2.2 }')"
done
printf '%s' "$typed"
