#!/usr/bin/env bash
# shim-agent.sh: a deterministic stand-in for the demo agent. No model: it makes the same
# `tapestry agent` calls the real agent would for the New Year's in New York prompt, in order, and
# reports each step as pass, skip (the verb isn't in this build yet), blocked (a known product
# gap, such as focus-borrow) or fail. Use it to check the
# beats on a build, and as the fallback for a time-lapse of them.
#
#   shim-agent.sh [--proxy URL] [--pause SECONDS] [--no-booking] [--stow]
#
# Run it where the agent would run: in a terminal on a tapestry workspace (the agent's home), e.g.
# from t3-agent --shim, or with TAPESTRY_AGENT_WORKSPACE=N. Results go to ~/demo-out/shim/.
# Exit 0 when nothing failed (skips are fine), 1 otherwise.
set -uo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
DEMO_HERE=$here
# shellcheck source=tests/demo/sites.env
. "$here/sites.env"
# shellcheck source=tests/demo/lib.sh
. "$here/lib.sh"

proxy=${PROXY:-} pause=${SHIM_PAUSE:-1.5} booking=1 stow=0
while (($#)); do
  case $1 in
    --proxy) proxy=$2; shift 2 ;;
    --pause) pause=$2; shift 2 ;;
    --no-booking) booking=0; shift ;;
    --stow) stow=1; shift ;;
    -h | --help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "shim-agent.sh: unknown option $1" >&2; exit 2 ;;
  esac
done

out=$HOME/demo-out/shim
mkdir -p "$out"
log=$out/steps.tsv
: >"$log"
rm -f "$out/summary"
trip=$HOME/Work/nyc-trip
mkdir -p "$trip"

# ---- the CLI contract: every `tapestry agent` call the shim makes, in one place -----------------
# Shapes from the demo CLI contract (draft of 2026-12-08: window, open, cards, place, present,
# stow); adjust here when they change. Clusters: when `open` takes --cluster (or a cluster verb
# lands) the CLI groups them; otherwise the shim lays the clusters out itself with cards/place.
v_home()    { tapestry agent home; }
v_window()  { tapestry agent window; }                               # prints 0xADDR
v_open()    { # v_open CLUSTER URL: prints the new Map-only window's 0xADDR
  if [[ $OPEN_CLUSTER == 1 ]]; then tapestry agent open --cluster "$1" -- "$2"
  else tapestry agent open -- "$2"; fi
}
v_cards()   { tapestry agent cards --json; }
v_place()   { tapestry agent place "$1" "$2" "$3"; }                 # Map world units, top-left
v_present() { tapestry agent present "$1" ${2:+--beside "$2"}; }     # beside the agent's terminal
v_stow()    { tapestry agent stow "$@"; }
v_click()   { tapestry agent click "$1" "$2" "$3"; }
v_type()    { tapestry agent type "$1" "$2"; }
v_key()     { tapestry agent type "$1" --key "$2"; }
# A verb counts as present when `tapestry agent help` (or `tapestry --help`) names it. On main
# (0.1.4) they are home, claim, release, click, type and hypruse.
VERB_HELP=$( { tapestry agent help 2>&1; tapestry --help 2>&1; } || true)
has_verb() { grep -qE "tapestry agent $1( |\$)" <<<"$VERB_HELP"; }
OPEN_CLUSTER=0
grep -qE 'tapestry agent open.*--cluster' <<<"$VERB_HELP" && OPEN_CLUSTER=1
# Fallback cluster layout (world units: the Map band is 2905 high; a new card is about 1180x740):
# one column pair per cluster, left to right, two cards a row.
CLUSTERS=(flights trains restaurants bars return)
cluster_spot() { # cluster_spot CLUSTER INDEX -> "X Y"
  local c i=$2
  for c in "${!CLUSTERS[@]}"; do [[ ${CLUSTERS[c]} == "$1" ]] && break; done
  echo "$((c * 2700 + (i % 2) * 1260)) $(((i / 2) * 820))"
}
# --------------------------------------------------------------------------------------------------

pass=0 skip=0 fail=0 blocked=0
step() { # step NAME VERB COMMAND...: run it unless VERB is missing; record the result
  local name=$1 verb=$2 rc
  shift 2
  if [[ -n $verb ]] && ! has_verb "$verb"; then
    printf 'SKIP\t%s\ttapestry agent %s is not in this build\n' "$name" "$verb" | tee -a "$log"
    skip=$((skip + 1)); return 3
  fi
  "$@" >"$out/$name.out" 2>&1
  rc=$?
  if ((rc != 0)) && grep -q "keyboard focus is in this window's app" "$out/$name.out"; then
    # The user's focus is in the browser the agent's window belongs to: borrowing focus for the
    # agent's keys is a product change still to land, so it is a known gap, not a harness failure.
    printf 'BLOCKED\t%s\tneeds focus-borrow (the user is focused in the same app): %s\n' "$name" \
      "$(head -c 160 "$out/$name.out" | tr '\n' ' ')" | tee -a "$log"
    blocked=$((blocked + 1))
  elif ((rc == 0)); then
    printf 'PASS\t%s\t%s\n' "$name" "$(head -c 160 "$out/$name.out" | tr '\n' ' ')" | tee -a "$log"
    pass=$((pass + 1))
  else
    printf 'FAIL\t%s\texit %d: %s\n' "$name" "$rc" "$(head -c 200 "$out/$name.out" | tr '\n' ' ')" | tee -a "$log"
    fail=$((fail + 1))
  fi
  sleep "$pause"
  return "$rc"
}
first_addr() { grep -oE '0x[0-9a-f]{6,}' "$out/$1.out" | head -n 1; }
# agent_open NAME CLUSTER URL: open URL as the agent's window; sets OPENED to its address. On a
# build without `agent open`, the demo browser opens it and `agent claim --home` makes it the
# agent's (on main that claims it and moves it home; it doesn't make it Map-only).
OPENED=""
agent_open() {
  OPENED=""
  if step "open-$1" open v_open "$2" "$3"; then
    OPENED=$(first_addr "open-$1")
  elif ! has_verb open; then
    OPENED=$(open_window "$3")
    if [[ -n $OPENED ]]; then step "claim-$1" claim tapestry agent claim --home "$OPENED" "$1" || true
    else printf 'FAIL\topen-%s\tthe browser opened no window\n' "$1" | tee -a "$log"; fail=$((fail + 1)); fi
  fi
}
newest_window() { # newest_window TITLE_REGEX: the most recently mapped window whose title matches
  hyprctl clients -j | jq -r --arg r "$1" '[.[] | select(.title | test($r; "i"))] | max_by(.address | ltrimstr("0x") | explode | length) // empty | .address' 2>/dev/null
}

# The browser starts on its own with the first `agent open`; only a proxy needs it started first,
# with the proxy's flags.
[[ -n $proxy ]] && "$here/browser.sh" start --proxy "$proxy"

# 1. Where am I?
step home "" v_home || { echo "shim: not on a tapestry (exit 4) or sandboxed (5); nothing else can run" >&2; exit 1; }
home=$(cat "$out/home.out")

# 2. The agent's own terminal, kept in the working set in working mode.
step window window v_window
term=$(first_addr window)
[[ -n $term ]] || term=$(hyprctl activewindow -j | jq -r '.address // empty')

# 3. Research: option pages as Map-only windows, one cluster per category.
declare -A cl_count=()
for id in flights_dec30 flights_dec31 amtrak restaurants_uws bars_ev return_jan3 return_jan4; do
  url_var=SITE_${id}_URL cl_var=SITE_${id}_CLUSTER
  cl=${!cl_var}
  agent_open "$id" "$cl" "${!url_var}"
  addr=$OPENED
  if [[ -n $addr && $OPEN_CLUSTER == 0 ]]; then
    n=${cl_count[$cl]:-0}
    read -r px py < <(cluster_spot "$cl" "$n")
    cl_count[$cl]=$((n + 1))
    step "place-$id" place v_place "$addr" "$px" "$py"
  fi
done
step cards cards v_cards

# 4. The itinerary: an HTML page that reloads itself as the agent rewrites it.
cat >"$trip/itinerary.html" <<'HTML'
<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta http-equiv="refresh" content="5">
<title>NYC New Year's itinerary</title>
<style>body{font:16px/1.5 system-ui;margin:2rem auto;max-width:44rem;padding:0 1rem}
h1{font-size:1.6rem}section{border-top:1px solid #ccc;padding:.6rem 0}.muted{color:#666}</style>
</head><body>
<h1>New Year's in New York</h1>
<p class="muted">Draft from the demo shim: fixed text, no live prices.</p>
<section><h2>Getting there</h2><p>Dec 30: Boston (BOS) to New York, by flight or Amtrak from South Station to Penn Station, whichever is cheaper.</p></section>
<section><h2>Dinner for 4, Upper West Side</h2><p>Dec 31, 7:00 PM, near your cousin's apartment. Booking prepared, not confirmed.</p></section>
<section><h2>Ball drop</h2><p>A bar in the East Village, then downtown for midnight.</p></section>
</body></html>
HTML
step itinerary-file "" test -s "$trip/itinerary.html"
agent_open itinerary itinerary "file://$trip/itinerary.html"
itin=$OPENED
[[ -n $itin ]] || itin=$(newest_window "itinerary")
if [[ -n $itin ]]; then
  step present present v_present "$itin" "$term"
else
  printf 'SKIP\tpresent\tno itinerary window to present\n' | tee -a "$log"; skip=$((skip + 1))
fi

# 5. Booking: open the restaurant's page, act in it through deskpilot, stop before confirm.
if ((booking)); then
  b_url_var=SITE_${BOOKING_SITE}_URL
  agent_open booking restaurants "${!b_url_var}"
  book=$OPENED
  sleep 6   # let the booking page load before acting in it
  [[ -n $book ]] || book=$(newest_window "resy|opentable|tock")
  if [[ -n $book ]]; then
    # Harmless input that proves the path (focus-borrow, no pointer or focus change): a Tab and
    # a click in the page's top-left margin. Filling the real form is the agent's job.
    step booking-key type v_key "$book" Tab
    step booking-click click v_click "$book" 40 200
    step guard "" bash "$here/assert-not-booked.sh" "$book"
  else
    printf 'SKIP\tbooking\tno booking window\n' | tee -a "$log"; skip=$((skip + 1))
  fi
fi

# 6. The return flight: from the return search (a Map-only option already), the agent follows one
# economical flight to its checkout and stops before paying. The shim proves the path with the
# same harmless input as above and the guard; choosing the flight and filling the checkout is the
# agent's job.
if ((booking)); then
  r_url_var=SITE_${RETURN_BOOKING_SITE}_URL
  agent_open return-booking return "${!r_url_var}"
  rbook=$OPENED
  sleep 6
  if [[ -n $rbook ]]; then
    step return-key type v_key "$rbook" Tab
    step return-click click v_click "$rbook" 40 200
    step return-guard "" bash "$here/assert-not-booked.sh" "$rbook"
  else
    printf 'SKIP\treturn-booking\tno return-flight window\n' | tee -a "$log"; skip=$((skip + 1))
  fi
fi

((stow)) && [[ -n ${itin:-} ]] && step stow stow v_stow "$itin"

echo "$pass passed, $skip skipped, $blocked blocked, $fail failed" >"$out/summary"
echo
echo "shim: $pass passed, $skip skipped, $blocked blocked, $fail failed (home workspace $home); steps in $log"
((fail == 0))
