#!/usr/bin/env bash
# Every passkey-push test, sealed (see lib.sh): a scratch HOME, fakes for systemctl, journalctl,
# omarchy, omarchy-shell, notify-send and the rest, and curl kept to the fake ntfy and Bark
# servers on 127.0.0.1. Nothing reaches ntfy.sh, api.day.app, the user's config or services, or
# the running desktop. Needs bash, python3, curl, openssl, procps (pgrep) and jq.
# render-panel.sh (needs quickshell and an Omarchy install) is run by hand, not from here.
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 1

# Which -skeyuri the Bark tests run against: the host's own, or lib.sh's emulation of it.
if [[ $(openssl enc -help 2>&1) == *-skeyuri* ]]; then
  echo "openssl enc -skeyuri: real"
else
  echo "openssl enc -skeyuri: emulated (this host's openssl lacks it; Bark tests run through lib.sh's fake)"
fi

status=0
total_passed=0
total_failed=0
for test in watch glasses pair pair-bark bark-without-key-pipe setup; do
  out=$(bash "$test.sh" 2>&1)
  ((status |= $?))
  grep -v '^(skipped' <<<"$out" | grep -v ': [0-9]* passed, [0-9]* failed$' || true
  summary=$(tail -n 1 <<<"$out")
  echo "$summary"
  [[ $summary =~ :\ ([0-9]+)\ passed,\ ([0-9]+)\ failed$ ]] || { echo "$test.sh ended early"; status=1; continue; }
  total_passed=$((total_passed + BASH_REMATCH[1]))
  total_failed=$((total_failed + BASH_REMATCH[2]))
done
echo "passkey-push: $total_passed passed, $total_failed failed"
exit "$status"
