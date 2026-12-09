#!/usr/bin/env bash
# rehearse.sh: the whole demo, beat by beat, on an omarchy-vm workspace, with an assertion after
# each beat. Driven from this machine with the real keyboard; every beat leaves a screenshot, the
# state it asserted (`tapestry status`, `hyprctl clients`, `tapestry agent cards` where the build
# has it) and a pass/fail line in ./demo-out/rehearsal/.
#
#   tests/demo/rehearse.sh NAME [--shim] [--from N] [--to N] [--agent-minutes M] [--record]
#
# --shim         beats 4 to 11 use shim-agent.sh (no model) instead of the real T3 + Codex agent
# --from/--to    run only those beats (1 to 12)
# --agent-minutes  how long the real agent gets to reach each of its beats (default 12)
# --record       record the run with omarchy-vm's recorder (only once every beat passes)
#
# Beats:
#   1 installed     Tapestry installed, enabled and loaded; tapestry is the default layout
#   2 glasses       simulated XREAL glasses on (glasses-simulate on)
#   3 wear          wear detection: glasses taken off (unworn), then put back on (worn)
#   4 ask           SUPER+SPACE, the prompt typed, Enter on the Ask row (trigger-omnibar.sh)
#   5 working       the agent's terminal in the working set on a tapestry, running the agent
#   6 options       the finished options placed Map-only in the Map's clusters (2 groups or more);
#                   the working set holds only the agent's terminal
#   7 map           SUPER+E: the Map with the options' clusters; Esc; the working set still holds
#                   only the agent's terminal
#   8 itinerary     an HTML itinerary written and presented, the only window in the working set
#                   besides the agent's terminal
#   9 restaurant    the restaurant's booking page driven, stopped before the final confirm
#  10 return        the return flight's checkout driven, stopped before the purchase
#  11 not-booked    no browser window shows a confirmation (assert-not-booked.sh on each)
#  12 wrap          glasses off (glasses-simulate off); the final state
# Exit 0 when every beat run passed.
# Beats run through `beat N NAME DESC FUNCTION`; single-quoted strings are commands for the guest.
# shellcheck disable=SC2329,SC2016
set -uo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
vm=${OMARCHY_VM:-$root/tools/omarchy-vm/omarchy-vm}
name=${1:?usage: rehearse.sh NAME [--shim] [--from N] [--to N] [--agent-minutes M] [--record]}
shift
shim=0 from=1 to=12 agent_minutes=12 record=0
while (($#)); do
  case $1 in
    --shim) shim=1; shift ;;
    --from) from=$2; shift 2 ;;
    --to) to=$2; shift 2 ;;
    --agent-minutes) agent_minutes=$2; shift 2 ;;
    --record) record=1; shift ;;
    *) echo "rehearse.sh: unknown option $1" >&2; exit 2 ;;
  esac
done
out=$PWD/demo-out/rehearsal
mkdir -p "$out"
log=$out/beats.tsv
: >"$log"
WS=${DEMO_WORKSPACE:-2}

g() { "$vm" sh "$name" "$@"; }
snap() { # snap NN-NAME: screenshot and state
  "$vm" shot "$name" "$out/$1.png" >/dev/null
  g 'tapestry status 2>&1; echo; hyprctl clients -j | jq -c ".[] | {address, class, title: .title[0:60], ws: .workspace.id, hidden}"; echo; tapestry agent cards --json 2>/dev/null || true' >"$out/$1.txt" 2>&1
}
failed=0
beat() { # beat N NAME DESCRIPTION CHECK...: runs CHECK (a function), records the result
  local n=$1 bname=$2 desc=$3 rc
  shift 3
  ((n >= from && n <= to)) || return 0
  local tag
  tag=$(printf '%02d-%s' "$n" "$bname")
  echo "== beat $n: $desc"
  "$@" >"$out/$tag.log" 2>&1
  rc=$?
  snap "$tag"
  if ((rc == 0)); then
    printf 'PASS\t%s\t%s\n' "$tag" "$(tail -n 1 "$out/$tag.log")" | tee -a "$log"
  else
    printf 'FAIL\t%s\t%s\n' "$tag" "$(tail -n 1 "$out/$tag.log")" | tee -a "$log"
    failed=1
  fi
}
# until_ok SECONDS GUEST-COMMAND: poll the guest until COMMAND succeeds
until_ok() {
  local t=$1 end
  end=$((SECONDS + t))
  while ((SECONDS < end)); do
    g "$2" && return 0
    sleep 10
  done
  return 1
}

b_installed() {
  g 'tapestry status | grep -q "^installed: yes" && tapestry status | grep -q "^enabled:   yes" && tapestry status | grep -q "^loaded:    yes" && tapestry default tapestry >/dev/null && echo "installed, enabled, loaded; default tapestry"'
}
b_glasses() {
  g 'tapestry glasses-simulate on >/dev/null && tapestry glasses-simulate | tee /dev/stderr | grep -qi "on"' && echo "glasses-simulate on"
}
b_wear() {
  g 'tapestry wear on >/dev/null; tapestry glasses-simulate unworn' || return 1
  sleep 3
  "$vm" shot "$name" "$out/03-wear-unworn.png" >/dev/null
  g 'tapestry glasses-simulate worn' || return 1
  sleep 3
  echo "unworn, then worn"
}
b_ask() {
  "$vm" key "$name" "super+$WS"
  sleep 1
  if ((shim)); then
    "$vm" key "$name" super+return
    sleep 2
    "$vm" type "$name" "t3-agent --shim --pause 1"
    "$vm" key "$name" return
    echo "shim started in a terminal on workspace $WS"
  else
    "$here/trigger-omnibar.sh" "$name"
  fi
}
b_working() {
  g "hyprctl clients -j | jq -e --argjson ws $WS 'any(.[]; (.class == \"org.omarchy.agent\" or .class == \"foot\") and .workspace.id == \$ws and .hidden == false)' >/dev/null && hyprctl workspaces -j | jq -e --argjson ws $WS 'any(.[]; .id == \$ws and .tiledLayout == \"tapestry\")' >/dev/null" &&
    echo "agent terminal in the working set of tapestry workspace $WS"
}
# working_set_only [ADDR]: the working set of the home holds the agent's terminal (and ADDR) and
# nothing else; prints any other window shown there. Scratch pages and options stay Map-only.
working_set_only() {
  g "hyprctl clients -j | jq -r --argjson ws $WS --arg keep '${1:-}' '.[] | select(.workspace.id == \$ws and .mapped and .hidden == false
    and .class != \"org.omarchy.agent\" and .class != \"foot\" and .address != \$keep) | \"in the working set: \\(.address) \\(.class) \\(.title[0:60])\"' | tee /dev/stderr | grep -q . && exit 1 || exit 0"
}
# The finished options: the session's cluster files ($XDG_RUNTIME_DIR/tapestry/agent-clusters/
# WS-*/GROUP, one address per line; read, never written, so nothing moves) list Map-only browser
# windows of the home in 2 groups or more. Then the working set holds only the agent's terminal.
b_options() {
  local check
  check='( c=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/tapestry/agent-clusters; groups=0; n=""; for f in "$c"/WSNUM-*/*; do [ -f "$f" ] || continue; k=0; for a in $(cat "$f"); do hyprctl clients -j | jq -e --arg a "$a" --argjson ws WSNUM '"'"'any(.[]; .address == $a and .workspace.id == $ws and .hidden == true and (.class | test("chrom"; "i")))'"'"' >/dev/null && k=$((k + 1)); done; if [ "$k" -gt 0 ]; then groups=$((groups + 1)); n="$n ${f##*/}:$k"; fi; done; [ "$groups" -ge 2 ] && echo "options placed Map-only in $groups clusters:$n" )'
  until_ok $((agent_minutes * 60)) "${check//WSNUM/$WS}" || return 1
  working_set_only && echo "working set: the agent's terminal only"
}
b_map() {
  "$vm" key "$name" super+e
  sleep 3
  "$vm" shot "$name" "$out/07-map-open.png" >/dev/null
  g "tapestry status | grep -q '\"any_map_open\":true'" || { "$vm" key "$name" esc; return 1; }
  "$vm" key "$name" esc
  sleep 2
  echo "Map opened and closed"
  working_set_only && echo "working set: the agent's terminal only"
}
# Any non-empty HTML page under ~/Work/nyc-trip or ~/Documents/tapestry (tapestry-present's example
# location; the agent names the file), shown in the working set: a window on the home, not hidden,
# titled like an itinerary, or a Chromium --app window of that very file (its class is
# chrome-__<path, / as _>-Default). Prints the file and window it matched. And it is the only window
# in the working set besides the agent's terminal: no browser window was presented with it.
b_itinerary() {
  local check
  # shellcheck disable=SC2016 # runs in the guest; WSNUM is filled in below
  check='( for f in $(find ~/Work/nyc-trip ~/Documents/tapestry -name "*.html" -size +0 2>/dev/null); do b=${f##*/}; m=$(hyprctl clients -j | jq -r --argjson ws WSNUM --arg b "$b" '"'"'first(.[] | select(.workspace.id == $ws and .hidden == false and ((.title | test("itinera"; "i")) or (.class | contains($b))))) | "\(.address) \(.class) \(.title)"'"'"'); if [ -n "$m" ]; then echo "itinerary file $f, presented as window $m"; echo "${m%% *}" >/tmp/rehearse-itinerary-addr; exit 0; fi; done; exit 1 )'
  until_ok $((agent_minutes * 60)) "${check//WSNUM/$WS}" || return 1
  local addr
  addr=$(g 'cat /tmp/rehearse-itinerary-addr') || return 1
  working_set_only "$addr" && echo "working set: the agent's terminal and the itinerary only"
}
guard_window() { # guard_window TITLE_REGEX [NOT_REGEX]: assert-not-booked on the newest window whose title matches (and not NOT_REGEX)
  g "a=\$(hyprctl clients -j | jq -r --arg r '$1' --arg x '${2:-^\$}' '[.[] | select((.title | test(\$r; \"i\")) and (.title | test(\$x; \"i\") | not))] | last | .address // empty'); [ -n \"\$a\" ] && bash ~/tapestry/tests/demo/assert-not-booked.sh \"\$a\""
}
b_restaurant() {
  until_ok $((agent_minutes * 60)) "hyprctl clients -j | jq -e 'any(.[]; .title | test(\"resy|opentable|tock\"; \"i\"))' >/dev/null" || return 1
  guard_window 'resy|opentable|tock'
}
# The staged airline window: an airline's or a checkout's title, never a Yelp page (whose titles say
# "Reviews") or a Google Flights results page.
b_return() {
  until_ok $((agent_minutes * 60)) "hyprctl clients -j | jq -e 'any(.[]; (.title | test(\"New York to Boston|checkout|payment|review|jetblue|delta|american|united\"; \"i\")) and (.title | test(\"yelp|google flights\"; \"i\") | not))' >/dev/null" || return 1
  guard_window 'New York to Boston|checkout|payment|review|jetblue|delta|american|united' 'yelp|google flights'
}
b_not_booked() {
  g 'rc=0; for a in $(hyprctl clients -j | jq -r ".[] | select(.class | test(\"chrom\"; \"i\")) | .address"); do bash ~/tapestry/tests/demo/assert-not-booked.sh "$a" || { [ $? -eq 1 ] && rc=1; }; done; exit $rc' &&
    echo "no window shows a confirmation"
}
b_wrap() {
  g 'tapestry glasses-simulate off >/dev/null; tapestry glasses-simulate' && echo "glasses off"
}

"$here/demo-vm" sync "$name"
"$here/demo-vm" unlock "$name"
((record)) && "$vm" record "$name" start
beat 1 installed "Tapestry installed" b_installed
beat 2 glasses "glasses on (simulated)" b_glasses
beat 3 wear "wear detection" b_wear
beat 4 ask "omnibar: the prompt into Ask" b_ask
beat 5 working "agent terminal in working mode" b_working
beat 6 options "finished options in the Map's clusters" b_options
beat 7 map "the Map's clusters" b_map
beat 8 itinerary "itinerary presented" b_itinerary
beat 9 restaurant "restaurant booking stopped before confirm" b_restaurant
beat 10 return "return flight stopped before purchase" b_return
beat 11 not-booked "nothing booked" b_not_booked
beat 12 wrap "wrap" b_wrap
((record)) && "$vm" record "$name" stop
echo
echo "rehearse: $(grep -c ^PASS "$log") passed, $(grep -c ^FAIL "$log") failed; $out"
exit "$failed"
