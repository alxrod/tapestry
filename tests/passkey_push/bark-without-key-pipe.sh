#!/usr/bin/env bash
# Tests for a system whose openssl enc has no -skeyuri (OpenSSL 3.x, Omarchy stable): there
# passkey-push doesn't use Bark and never puts a key in a command line instead (-K), and ntfy
# keeps working. Covers the watcher's pushes, `passkey-push test`, and `passkey-push pair` in
# the panel's (--events) and the terminal's flows. lib.sh's openssl refuses -skeyuri
# (FAKE_OPENSSL=without) whatever the host has, so this needs no OpenSSL 3 host.
# Nothing reaches ntfy.sh, api.day.app, the real config or the running services.
# shellcheck source-path=SCRIPTDIR source=lib.sh
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
export FAKE_OPENSSL=without

ntfy_port=$(free_port)
bark_port=$(free_port)
mkdir -p "$work/ntfy" "$work/bark"
python3 "$here/fake-ntfy.py" "$ntfy_port" "$work/ntfy" &
pids+=($!)
python3 "$here/fake-bark.py" "$bark_port" "$work/bark" &
pids+=($!)
for _ in {1..50}; do [[ -e $work/ntfy/ready && -e $work/bark/ready ]] && break; sleep 0.1; done
[[ -e $work/ntfy/ready && -e $work/bark/ready ]] || { echo "fake servers didn't start"; exit 1; }

topic=pk-faketopic0000000000000000
device_key=FakeDeviceKey23456789ab
encryption_key=fakeencryptionkey234567890abcdef
echo "$device_key" >"$work/bark/device-key"
echo "$encryption_key" >"$work/bark/encryption-key"
mkdir -p "$XDG_CONFIG_HOME/passkey-push"
export PASSKEY_PUSH_PAIR_TIMEOUT=3

bash -c 'python3 -c "import time; time.sleep(300)" --ui --rp example.com --url FIDO:/0123456789 & wait' >/dev/null 2>&1 &
bridge=$!
pids+=("$bridge")
fake systemctl "[[ \$* == '--user show -p MainPID --value cable-uhid-bridge.service' ]] && echo $bridge"
fake journalctl 'echo "caBLE QR code received for example.com"'

ntfy_env=("NTFY_TOPIC=$topic" "NTFY_SERVER=http://127.0.0.1:$ntfy_port")
bark_env=("BARK_KEY=$device_key" "BARK_SERVER=http://127.0.0.1:$bark_port")
run() { # run ENV... -- ARGS...: the script with only ENV set up, output in $work/out
  local -a envs=()
  while [[ $1 != -- ]]; do envs+=("$1"); shift; done
  shift
  env "${envs[@]}" "$script" "$@" >"$work/out" 2>&1
  status=$?
  cat "$work/out" >>"$work/all-output"
}
reason="Bark needs OpenSSL 4, which comes with Omarchy 4.6. Until then, notifications go through ntfy only."

# Pushes: ntfy gets it, Bark says why it didn't --------------------------------------------------
before_bark=$(lines "$work/bark/pushes")
before_ntfy=$(lines "$work/ntfy/published")
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "both: ntfy still got it" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
check "both: says it was sent via ntfy" has "sent link for example.com via ntfy" "$work/out"
check "both: says why Bark was skipped" has "Bark failed: $reason" "$work/out"
check "both: says pushes go through ntfy only" has "notifications go through ntfy only" "$work/out"
check "both: nothing to Bark" eq "$(lines "$work/bark/pushes")" "$before_bark"
check "both: the probe saw openssl enc" has "openssl enc -help" "$work/argv"

run "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark only: no app got the link" has "no app got the link for example.com" "$work/out"
check "Bark only: says why" has "Bark failed: $reason" "$work/out"
check "Bark only: the watcher started with no app" has "pushing to no app" "$work/out"
check "Bark only: nothing to Bark" eq "$(lines "$work/bark/pushes")" "$before_bark"

# A Bark setup with no encryption key is no way around it: no cleartext push either --------------
before_ntfy=$(lines "$work/ntfy/published")
run "${ntfy_env[@]}" "${bark_env[@]}" -- watch
check "no encryption key: says Bark is off at startup" has "passkey-push: $reason" "$work/out"
check "no encryption key: doesn't say it pushes to Bark" lacks "Bark at http" "$work/out"
check "no encryption key: ntfy still got it" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
check "no encryption key: says why Bark was skipped" has "Bark failed: $reason" "$work/out"
check "no encryption key: nothing to Bark, not even in the clear" eq "$(lines "$work/bark/pushes")" "$before_bark"
run "${ntfy_env[@]}" "${bark_env[@]}" -- test
check "test, no encryption key: Bark refused" has "Bark: sending the test notification failed: $reason" "$work/out"
check "test, no encryption key: nothing to Bark" eq "$(lines "$work/bark/pushes")" "$before_bark"
run "${bark_env[@]}" -- watch
check "Bark only, no encryption key: no app got the link" has "no app got the link for example.com" "$work/out"

# passkey-push test ------------------------------------------------------------------------------
before_ntfy=$(lines "$work/ntfy/published")
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- test
check "test: fails, as Bark couldn't be tested" eq "$status" 1
check "test: through ntfy" has "ntfy: test notification sent." "$work/out"
check "test: ntfy got it" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
check "test: says Bark needs OpenSSL 4" has "Bark: sending the test notification failed: $reason" "$work/out"
check "test: nothing to Bark" eq "$(lines "$work/bark/pushes")" "$before_bark"

# Pairing in the panel: Bark is refused at the key, before the encryption key is shown -----------
: >"$work/events.log"
coproc PAIRING { exec env "${ntfy_env[@]}" "$script" pair --events 2>"$work/events.err"; }
events_pid=$PAIRING_PID events_out=${PAIRING[0]} events_in=${PAIRING[1]}
read -r -t 15 -u "$events_out" line; echo "$line" >>"$work/events.log"
printf 'bark-key %s\n' "$device_key" >&"$events_in"
read -r -t 15 -u "$events_out" line; echo "$line" >>"$work/events.log"
check "events: ready says Bark is unavailable, and why" has "\"barkUnavailable\":\"$reason" "$work/events.log"
check "events: Bark is refused, with the reason" eq "$(tail -n 1 "$work/events.log" | python3 -c 'import json,sys; r=json.load(sys.stdin); print(r["state"], r["message"])')" "invalid-key $reason"
check "events: no encryption key shown" lacks bark-ready "$work/events.log"
cat "$work/events.log" >>"$work/all-output"
exec {events_in}>&-
wait "$events_pid" 2>/dev/null

# Pairing in the terminal: ntfy only, with the reason --------------------------------------------
echo tap >"$work/ntfy/phone"
env_file=$XDG_CONFIG_HOME/passkey-push/env
printf 'NTFY_TOPIC=%s\nNTFY_SERVER=http://127.0.0.1:%s\n' "$topic" "$ntfy_port" >"$env_file"
chmod 600 "$env_file"
"$script" pair --terminal <<<$'\n' >"$work/term.out" 2>&1
check "terminal: a tap connects through ntfy" eq "$?" 0
cat "$work/term.out" >>"$work/all-output"
check "terminal: says Bark needs OpenSSL 4" has "$reason" "$work/term.out"
check "terminal: says it uses ntfy only" has "notifications go through ntfy only" "$work/term.out"
check "terminal: doesn't point at Bark" lacks "choose Bark" "$work/term.out"
check "terminal: doesn't offer Bark" lacks "1. Bark" "$work/term.out"
check "terminal: goes on with ntfy" has "enter this topic exactly" "$work/term.out"

# With only Bark set up there is no ntfy topic to pair, and nothing points at Bark ---------------
rm -f "$env_file"
env "${bark_env[@]}" "$script" pair --terminal </dev/null >"$work/term.out" 2>&1
check "terminal, Bark only: fails" eq "$?" 1
cat "$work/term.out" >>"$work/all-output"
check "terminal, Bark only: says there's no ntfy topic" has "No ntfy topic is set up" "$work/term.out"
check "terminal, Bark only: doesn't point at Bark" lacks "choose Bark" "$work/term.out"
: >"$work/events.log"
coproc PAIRING { exec env "${bark_env[@]}" "$script" pair --events 2>"$work/events.err"; }
events_pid=$PAIRING_PID events_out=${PAIRING[0]} events_in=${PAIRING[1]}
read -r -t 15 -u "$events_out" line; echo "$line" >>"$work/events.log"
printf 'send\n' >&"$events_in"
read -r -t 15 -u "$events_out" line; echo "$line" >>"$work/events.log"
check "events, Bark only: ready, unavailable" has "\"barkUnavailable\":\"$reason" "$work/events.log"
check "events, Bark only: sending says there's no topic" has "Run passkey-push pair to make one." "$work/events.log"
check "events, Bark only: doesn't point at Bark" lacks "or use Bark" "$work/events.log"
cat "$work/events.log" >>"$work/all-output"
exec {events_in}>&-
wait "$events_pid" 2>/dev/null

# No key was ever in a command line, and -K never ran --------------------------------------------
check "recorded the command lines" has "openssl" "$work/argv"
check "no openssl run was given -K" eq "$(grep '^openssl ' "$work/argv" | grep -c -- ' -K ')" 0
check "no openssl run was given -skeyuri" lacks "-skeyuri file" "$work/argv"
for secret in "$topic" "$device_key" "$encryption_key"; do
  check "no command line has ${secret:0:6}…" lacks "$secret" "$work/argv"
  [[ $secret == "$topic" ]] || check "no output has ${secret:0:6}…" lacks "$secret" "$work/all-output"
done

finish bark-without-key-pipe
