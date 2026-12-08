#!/usr/bin/env bash
# trigger-omnibar.sh: the demo's opening beat, driven from this machine with a real keyboard:
# SUPER+SPACE opens the omnibar, the prompt is typed (it is dictated in the real demo), Enter runs
# the Ask row, and the default agent's terminal must appear in the working set running the prompt.
#
#   tests/demo/trigger-omnibar.sh NAME [--prompt-file FILE] [--ask-downs N] [--timeout S]
#                                      [--workspace N]   (the demo's tapestry; default 2)
#
# The prompt is typed in pieces (TRIGGER_CHUNK characters, default 24, TRIGGER_CHUNK_PAUSE seconds
# apart, default 0.8): typed in one go, keys are dropped and repeated.
# --ask-downs N presses Down N times before Enter, to land on the Ask row while the omnibar ranks
# another row first for this text (the Ask-first ranking is a separate change; until it is on
# main, check omnibar-before-enter.png and set N). Screenshots and the result go to
# ./demo-out/trigger. Exit 0 when a new terminal runs the agent with the prompt, else 1.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
vm=${OMARCHY_VM:-$root/tools/omarchy-vm/omarchy-vm}

name=${1:?usage: trigger-omnibar.sh NAME [--prompt-file FILE] [--ask-downs N] [--timeout S]}
shift
prompt_file=$here/prompt.txt downs=0 timeout=30 ws=${DEMO_WORKSPACE:-2} chunk=${TRIGGER_CHUNK:-24} chunk_pause=${TRIGGER_CHUNK_PAUSE:-0.8}
while (($#)); do
  case $1 in
    --prompt-file) prompt_file=$2; shift 2 ;;
    --ask-downs) downs=$2; shift 2 ;;
    --timeout) timeout=$2; shift 2 ;;
    --workspace) ws=$2; shift 2 ;;
    *) echo "trigger-omnibar.sh: unknown option $1" >&2; exit 2 ;;
  esac
done
prompt=$(tr -d '\n' <"$prompt_file")
out=$PWD/demo-out/trigger
mkdir -p "$out"

# A screen that idled off, or locked, first: wake and unlock it (demo-vm unlock).
"$here/demo-vm" unlock "$name"
# The omnibar is the tapestry's menu: on any other layout SUPER+SPACE opens Omarchy's own menu,
# which has no Ask row. Go to the demo's workspace and make it a tapestry with the user's own key,
# SUPER+L (it cycles dwindle, scrolling, floating, tapestry); `tapestry disable && enable` leaves
# open workspaces on dwindle.
"$vm" key "$name" "super+$ws"
sleep 1
is_tapestry() { "$vm" sh "$name" "hyprctl activeworkspace -j | jq -e '.id == $ws and .tiledLayout == \"tapestry\"' >/dev/null"; }
for ((i = 0; i < 4; i++)); do
  is_tapestry && break
  "$vm" key "$name" super+l
  sleep 1
done
is_tapestry || {
  echo "trigger: FAIL: workspace $ws isn't a tapestry after SUPER+L x4" >&2
  exit 1
}
before=$("$vm" sh "$name" "hyprctl clients -j | jq -r '.[].address'")
# A menu left open would be toggled shut by SUPER+SPACE: close it first.
"$vm" key "$name" esc
sleep 0.5
"$vm" key "$name" super+space
sleep 1.5
# In pieces, a pause after each: typed in one go, the virtual keyboard outruns the omnibar, which
# re-ranks its rows as the text changes, and long text comes out with keys dropped and repeated.
rest=$prompt
while [[ -n $rest ]]; do
  piece=${rest:0:$chunk}
  # End a piece at a space where there is one, so a pause never splits a word.
  if ((${#rest} > chunk)) && [[ $piece == *" "* ]]; then piece="${piece% *} "; fi
  "$vm" type "$name" "$piece"
  rest=${rest:${#piece}}
  sleep "$chunk_pause"
done
# The omnibar ranks rows as you type (Jev's answer comes after a debounce): let it settle.
sleep 3
for ((i = 0; i < downs; i++)); do "$vm" key "$name" down; sleep 0.3; done
"$vm" shot "$name" "$out/omnibar-before-enter.png" >/dev/null
"$vm" key "$name" return

# A distinctive phrase of the prompt, to find the agent's process by its command line.
needle=${TRIGGER_NEEDLE:-'cousin in NYC'}
found=""
for ((t = 0; t < timeout; t++)); do
  sleep 1
  after=$("$vm" sh "$name" "hyprctl clients -j | jq -r '.[].address'") || continue
  found=$(comm -13 <(sort <<<"$before") <(sort <<<"$after") | tr '\n' ' ')
  [[ -n ${found// /} ]] && break
done
sleep 2
"$vm" shot "$name" "$out/after-enter.png" >/dev/null
{
  echo "new windows: $found"
  for a in $found; do
    "$vm" sh "$name" "hyprctl clients -j | jq -c --arg a $a '.[] | select(.address == \$a) | {address, class, title, pid, workspace: .workspace.id, hidden}'"
  done
  echo "agent process:"
  "$vm" sh "$name" "pgrep -af $(printf '%q' "$needle") | grep -v pgrep" || echo "  (none with the prompt in its command line)"
  echo "tapestry status:"
  "$vm" sh "$name" 'tapestry status' || true
  echo "workspace of the active window:"
  "$vm" sh "$name" "hyprctl activewindow -j | jq -c '{address, class, title, workspace: .workspace.id, hidden}'"
} | tee "$out/result.txt"

if [[ -z ${found// /} ]]; then
  echo "trigger: FAIL: no new window within ${timeout}s (see $out/after-enter.png)" >&2
  exit 1
fi
if ! grep -q "$needle" "$out/result.txt"; then
  echo "trigger: FAIL: a window opened but no process runs the prompt (see $out/after-enter.png)" >&2
  exit 1
fi
# The prompt must arrive exactly as typed: the agent's command line ends with it.
if ! grep -qF -- "-- $prompt" "$out/result.txt"; then
  echo "trigger: FAIL: the agent got a different prompt than the one typed (keys dropped or repeated; see $out/result.txt)" >&2
  exit 1
fi
echo "trigger: ok: the agent's terminal opened with the prompt ($out)"
