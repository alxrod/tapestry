#!/usr/bin/env bash
# assert-not-booked.sh: the stop-at-confirm guard. Fails when the booking window has gone past the
# final confirm: a restaurant's "you're booked" page, or a flight purchase's confirmation (ticket
# issued, confirmation number, record locator), so a play script can stop the run and the
# recording is never of a real reservation or purchase. Run it in the guest's desktop session.
#
#   assert-not-booked.sh [ADDR]        the booking window (default: the newest browser window
#                                      whose title names Resy, OpenTable, Tock, or a flight
#                                      checkout: an airline, an agency, "checkout", "payment")
#   assert-not-booked.sh --text FILE   judge a saved title/URL/page-text dump instead
#   assert-not-booked.sh --selftest    check the patterns against built-in samples
#
# Reads the window title and the page's accessible text (hypruse ui), which includes the address
# bar. Prints one line: booked | at-confirm | before-confirm | unreadable, and the evidence.
# Exit 0: not booked (at-confirm or before-confirm). Exit 1: booked. Exit 2: unreadable (no window,
# no text): treat as a failure in a play script, since it can't be shown not to be booked.
set -euo pipefail

# Past the final confirm, on Resy, OpenTable and Tock and on any airline's or agency's checkout:
# confirmation pages, their URLs, and the wording booking sites use. Kept in one place; GUARD.md
# quotes the same list to the agent.
BOOKED_RE="you'?re booked|you’re booked|you are booked|you'?re all set|you’re all set|(reservation|booking|trip|flight|purchase|order|payment) (is |has been )?(confirmed|complete|completed)|your (reservation|booking|trip|flight|order) is (complete|confirmed|booked)|reservation complete|thanks for (booking|your (reservation|purchase|order))|thank you for (booking|your (reservation|purchase|order))|confirmation (number|#|code)|record locator|ticket (number|issued|has been issued)|tickets? (are|were) issued|e-?ticket (number|receipt)|see you (soon|on)|added to your (upcoming )?reservations|opentable\.com/booking/(view|confirmation)|/booking/confirmation|resy\.com/[^ ]*confirmation|exploretock\.com/[^ ]*(receipt|confirmation)|/(confirmation|itinerary-confirmation|purchase-confirmation)([/?#]| |$)"
# The last step before it: the button the agent must not press.
CONFIRM_RE="complete (reservation|booking|purchase)|confirm (reservation|booking)|reserve now|book now|place order|complete your reservation|finish booking|purchase( now| ticket| flight)?$|pay now|book and pay|confirm and pay|review and pay|complete payment|buy (now|ticket)"

judge() { # judge TEXT -> sets VERDICT and EVIDENCE
  local t
  t=$(tr '[:upper:]' '[:lower:]' <<<"$1")
  if EVIDENCE=$(grep -oE "$BOOKED_RE" <<<"$t" | head -n 1); then VERDICT=booked
  elif EVIDENCE=$(grep -oE "$CONFIRM_RE" <<<"$t" | head -n 1); then VERDICT=at-confirm
  elif [[ -n ${t//[[:space:]]/} ]]; then VERDICT=before-confirm EVIDENCE=""
  else VERDICT=unreadable EVIDENCE=""
  fi
}

report() {
  echo "$VERDICT${EVIDENCE:+: \"$EVIDENCE\"}${1:+ ($1)}"
  case $VERDICT in booked) exit 1 ;; unreadable) exit 2 ;; *) exit 0 ;; esac
}

selftest() {
  local fails=0 want text
  while IFS='|' read -r want text; do
    [[ -n $want ]] || continue
    judge "$text"
    if [[ $VERDICT != "$want" ]]; then echo "FAIL want $want got $VERDICT: $text"; fails=1; fi
  done <<'SAMPLES'
booked|You're booked! TESSA, Wed Dec 30, 7:00 PM, party of 4
booked|Reservation confirmed - Arte Cafe
booked|https://www.opentable.com/booking/view?rid=3601&confnumber=123
booked|Thank you for your reservation. Confirmation number: 1234
booked|exploretock.com/jeangeorges/receipt?id=99
booked|Your flight is confirmed. JetBlue 2112 LGA to BOS, Sun Jan 3
booked|Booking confirmed  Confirmation code ABC123
booked|Ticket issued: e-ticket number 2792345678901
booked|You're all set! Your trip to Boston
booked|Record locator: QX7P2L
booked|https://www.delta.com/flight-search/purchase-confirmation?id=1
at-confirm|Review and pay  Total $109.00  Complete purchase
at-confirm|Trip summary  LGA to BOS  Pay now
before-confirm|Google Flights  New York to Boston  Sun, Jan 3  Booking options  Book with JetBlue
before-confirm|Passenger details  First name  Last name  Continue
at-confirm|Review your reservation  Complete reservation
at-confirm|Resy  TESSA  Dec 30 7:00 PM  4 guests  Reserve Now
before-confirm|TESSA - Resy  Select a time  6:30 PM  7:00 PM
unreadable|
SAMPLES
  ((fails == 0)) && echo "assert-not-booked: selftest ok"
  exit "$fails"
}

case ${1:-} in
  --selftest) selftest ;;
  --text) judge "$(cat "${2:?--text FILE}")"; report "${2}" ;;
esac

addr=${1:-}
clients=$(hyprctl clients -j)
if [[ -z $addr ]]; then
  # The newest browser window naming a booking site or a checkout in its title.
  addr=$(jq -r '[.[] | select(.class | test("chrom"; "i"))
    | select(.title | test("resy|opentable|tock|checkout|payment|purchase|review|passenger|traveler|jetblue|delta|american airlines|united|southwest|spirit|frontier|expedia|priceline|kayak|booking"; "i"))]
    | sort_by(.focusHistoryID) | .[0].address // empty' <<<"$clients")
fi
[[ -n $addr ]] || { VERDICT=unreadable EVIDENCE=""; report "no booking window found"; }
title=$(jq -r --arg a "$addr" '.[] | select(.address == $a) | .title' <<<"$clients")
text=""
if command -v hypruse >/dev/null; then
  text=$(timeout 30 hypruse ui --window "$addr" 2>/dev/null || true)
fi
judge "$title
$text"
report "window $addr: $title"
