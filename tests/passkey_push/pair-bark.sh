#!/usr/bin/env bash
# Tests for `passkey-push pair` in Bark mode, the panel's (--events) and the terminal's,
# against fake-bark.py (Bark's server and the iPhone) and fake-ntfy.py (the reply topic the
# tap check listens on) on 127.0.0.1, with fake keys, a temp HOME and a fake systemctl. A tap
# must save the Bark settings, keeping the rest of the env file, and restart the watcher; no
# tap or a bad key must save nothing. No key may reach an output it isn't meant for, or any
# command line. Nothing reaches ntfy.sh, api.day.app, the real config or the running services.
# shellcheck source-path=SCRIPTDIR source=lib.sh
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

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
bark=http://127.0.0.1:$bark_port
echo "$device_key" >"$work/bark/device-key"
phone() { echo "$1" >"$work/bark/phone"; }

mkdir -p "$work/home/.config/passkey-push"
export PASSKEY_PUSH_PAIR_TIMEOUT=3
env_file=$XDG_CONFIG_HOME/passkey-push/env
connected=$XDG_CONFIG_HOME/passkey-push/connected

# fresh_env: the env file pair writes, plus lines of the user's own.
fresh_env() {
  printf '%s\n' "NTFY_TOPIC=$topic" "# my own note" "NTFY_SERVER=http://127.0.0.1:$ntfy_port" "OTHER_SETTING=1" >"$env_file"
  chmod 600 "$env_file"
  cp "$env_file" "$work/env.before"
  rm -f "$connected"
  : >"$FAKE_CALLS"
}
# restarts: how often passkey-push.service was restarted since fresh_env. The terminal flow
# (pair --terminal) restarts it once while setting up, and again when it saves Bark settings.
restarts() { grep -c "^systemctl --user restart passkey-push.service$" "$FAKE_CALLS"; }
restarted() { (($(restarts) > 0)); }
not_restarted() { (($(restarts) == 0)); }
key_like() { [[ $1 =~ ^[abcdefghjkmnpqrstuvwxyz23456789]{32}$ ]]; }

# Events mode, as the panel drives it -------------------------------------------------------
start_events() {
  : >"$work/events.log"
  coproc PAIRING { exec "$script" pair --events 2>"$work/events.err"; }
  events_pid=$PAIRING_PID events_out=${PAIRING[0]} events_in=${PAIRING[1]}
}
next_state() { # print the next line's "state", or "timeout"
  local line
  if IFS= read -r -t 15 -u "$events_out" line; then
    printf '%s\n' "$line" >>"$work/events.log"
    printf '%s\n' "$line" >>"$work/all-output"
    sed -n 's/.*"state":"\([a-z-]*\)".*/\1/p' <<<"$line"
  else
    echo timeout
  fi
}
say() { printf '%s\n' "$1" >&"$events_in"; }
stop_events() {
  exec {events_in}>&-
  wait "$events_pid" 2>/dev/null
}
# shown FIELD: FIELD of the last line in the events log.
shown() { last "$work/events.log" "r.get('$1')"; }

fresh_env
start_events
check "events: ready" eq "$(next_state)" ready
check "events: ready says Bark isn't set up yet" has '"bark":""' "$work/events.log"
say "bark-key not a key!"
check "events: a bad key is rejected" eq "$(next_state)" invalid-key
check "events: the rejection says what a key looks like" has "isn’t a Bark device key" "$work/events.log"
say "bark-send"
check "events: no sending before a key" eq "$(next_state)" invalid-key
say "bark-key  $bark/$device_key/Hello%20there  "
check "events: a Bark URL is taken" eq "$(next_state)" bark-ready
encryption_key=$(shown encryptionKey)
check "events: an encryption key to show, 32 characters without look-alikes" key_like "$encryption_key"
check "events: the algorithm to pick" eq "$(shown algorithm) $(shown mode)" "AES256 CBC"
check "events: the device key is never sent back" lacks "$device_key" "$work/events.log"
echo "$encryption_key" >"$work/bark/encryption-key"

# No tap: nothing saved, nothing restarted, and sending again works.
phone none
say "bark-send"
check "events (no tap): sending" eq "$(next_state)" sending
check "events (no tap): waiting" eq "$(next_state)" waiting
check "events (no tap): no-tap" eq "$(next_state)" no-tap
check "events (no tap): the test went through Bark, encrypted, as it should" \
  eq "$(last "$work/bark/pushes" 'r["encrypted"], r["problems"]')" "(True, [])"
check "events (no tap): its link is the tap check's reply topic" \
  has "http://127.0.0.1:$ntfy_port/pk-pair-" <(last "$work/bark/pushes" 'r["url"]')
check "events (no tap): nothing saved" same "$env_file" "$work/env.before"
check "events (no tap): nothing restarted" not_restarted
check "events (no tap): not connected" missing "$connected"

# A tap: saved, keeping every other line, and the watcher restarted.
phone tap
say "bark-send"
check "events (tap): sending" eq "$(next_state)" sending
check "events (tap): waiting" eq "$(next_state)" waiting
check "events (tap): connected" eq "$(next_state)" connected
check "events (tap): says the watcher restarted" eq "$(shown restarted)" 1
check "events (tap): saved the device key" has_line "BARK_KEY=$device_key" "$env_file"
check "events (tap): saved the server, from the URL" has_line "BARK_SERVER=$bark" "$env_file"
check "events (tap): saved the encryption key shown" has_line "BARK_ENCRYPTION_KEY=$encryption_key" "$env_file"
check "events (tap): kept the other lines, in order" \
  eq "$(grep -v '^BARK_' "$env_file")" "$(cat "$work/env.before")"
check "events (tap): still mode 600" eq "$(mode "$env_file")" 600
check "events (tap): restarted passkey-push.service" restarted
check "events (tap): marks Bark connected" eq "$(cat "$connected")" bark
stop_events
check "events: exits when stdin closes" eq "$(kill -0 "$events_pid" 2>/dev/null && echo running || echo gone)" gone

# Pairing again (a new phone, say) reuses that encryption key and replaces the Bark lines.
cp "$env_file" "$work/env.before"
start_events
check "events (again): ready says Bark is set up" eq "$(next_state) $(shown bark)" "ready set-up"
say "bark-key $device_key"
next_state >/dev/null
check "events (again): shows the same encryption key" eq "$(shown encryptionKey)" "$encryption_key"
say "bark-send"
next_state >/dev/null
next_state >/dev/null
check "events (again): connected" eq "$(next_state)" connected
check "events (again): one line per Bark setting" eq "$(grep -c '^BARK_' "$env_file")" 3
check "events (again): the same settings" same "$env_file" "$work/env.before"
stop_events

# A key Bark doesn't know: back to the key, nothing saved, and the key not repeated.
fresh_env
start_events
next_state >/dev/null
# As a URL, so it goes to the fake Bark server (the env file names none).
say "bark-key $bark/UnknownDeviceKey23456789"
check "events (unknown key): accepted as a key" eq "$(next_state)" bark-ready
shown encryptionKey >"$work/bark/encryption-key"
say "bark-send"
check "events (unknown key): sending" eq "$(next_state)" sending
check "events (unknown key): back to the key" eq "$(next_state)" invalid-key
check "events (unknown key): says Bark doesn't know it" has "Bark doesn't know this device key" "$work/events.log"
check "events (unknown key): doesn't repeat it" lacks UnknownDeviceKey "$work/events.log"
check "events (unknown key): nothing saved" same "$env_file" "$work/env.before"
check "events (unknown key): nothing restarted" not_restarted
check "events (unknown key): not connected" missing "$connected"
stop_events

# Bark pairing needs no ntfy topic: only the env file (here with the ntfy server for the
# tap check, which would otherwise be ntfy.sh).
printf 'OTHER_SETTING=1\nNTFY_SERVER=http://127.0.0.1:%s\n' "$ntfy_port" >"$env_file"
start_events
check "events (no topic): ready, with no topic" eq "$(next_state) [$(shown topic)]" "ready []"
say send
check "events (no topic): ntfy says there's no topic" eq "$(next_state)" error
check "events (no topic): and what to do" has "No ntfy topic is set up" "$work/events.log"
say "bark-key $bark/$device_key/"
next_state >/dev/null
shown encryptionKey >"$work/bark/encryption-key"
say "bark-send"
next_state >/dev/null
next_state >/dev/null
check "events (no topic): Bark connects" eq "$(next_state)" connected
check "events (no topic): and is saved" has_line "BARK_KEY=$device_key" "$env_file"
check "events (no topic): keeping the other line" has_line "OTHER_SETTING=1" "$env_file"
stop_events

# Terminal flow ----------------------------------------------------------------------------
# The phone needs to know the encryption key before the test is sent, so the terminal runs
# use one already in the env file (and so check that pairing reuses it).
term_key=abcdefghjkmnpqrstuvwxyz234567892
echo "$term_key" >"$work/bark/encryption-key"
term_env() {
  fresh_env
  printf 'BARK_SERVER=%s\nBARK_ENCRYPTION_KEY=%s\n' "$bark" "$term_key" >>"$env_file"
  cp "$env_file" "$work/env.before"
}
terminal() { # terminal INPUT
  "$script" pair --terminal <<<"$1" >"$work/term.out" 2>&1
  status=$?
  cat "$work/term.out" >>"$work/all-output"
}

term_env
phone tap
terminal $'1\n'"$device_key"$'\n\n'
check "terminal: a tap connects" eq "$status" 0
check "terminal: says connected" has "Connected. Bark received the notification and opened its link." "$work/term.out"
check "terminal: says where it saved" has "Saved the Bark settings to $env_file." "$work/term.out"
check "terminal: says it restarted the watcher" has "Restarted passkey-push" "$work/term.out"
check "terminal: shows the encryption key in use" has "       $term_key" "$work/term.out"
check "terminal: and what to pick" has "Choose Algorithm AES256 and Mode CBC" "$work/term.out"
check "terminal: never prints the device key" lacks "$device_key" "$work/term.out"
check "terminal: never prints the ntfy topic in Bark mode" lacks "$topic" "$work/term.out"
check "terminal: saved the key" has_line "BARK_KEY=$device_key" "$env_file"
check "terminal: kept the server, once" eq "$(grep -c '^BARK_SERVER=' "$env_file") $(grep '^BARK_SERVER=' "$env_file")" "1 BARK_SERVER=$bark"
check "terminal: kept the other lines" eq "$(grep -v '^BARK_' "$env_file")" "$(grep -v '^BARK_' "$work/env.before")"
check "terminal: mode 600" eq "$(mode "$env_file")" 600
check "terminal: restarted the watcher to use them, after setting up" eq "$(restarts)" 2
check "terminal: marks Bark connected" eq "$(cat "$connected")" bark

term_env
phone none
terminal $'1\n'"$device_key"$'\n\n'
check "terminal (no tap): fails" eq "$status" 1
check "terminal (no tap): gives the checklist" has "No tap arrived" "$work/term.out"
check "terminal (no tap): names Bark's decryption failure" has 'If it says "Decryption Failed"' "$work/term.out"
check "terminal (no tap): nothing saved" same "$env_file" "$work/env.before"
check "terminal (no tap): only setup restarted the watcher" eq "$(restarts)" 1
check "terminal (no tap): not connected" missing "$connected"

term_env
before=$(lines "$work/bark/pushes")
terminal $'1\nnot a key!\n'
check "terminal (bad key): fails" eq "$status" 1
check "terminal (bad key): says it isn't a key" has "That isn't a Bark device key" "$work/term.out"
check "terminal (bad key): nothing sent" eq "$(lines "$work/bark/pushes")" "$before"
check "terminal (bad key): nothing saved" same "$env_file" "$work/env.before"

# A key Bark doesn't know: asks again, and the right one then connects.
term_env
phone tap
terminal $'1\nUnknownDeviceKey23456789\n\n'"$device_key"$'\n'
check "terminal (unknown key): says Bark doesn't know it" has "Bark doesn't know this device key" "$work/term.out"
check "terminal (unknown key): then connects with the right one" has "Connected." "$work/term.out"
check "terminal (unknown key): saves the right one" has_line "BARK_KEY=$device_key" "$env_file"

# No secret in any command line, and no device key in any output ----------------------------
check "recorded the command lines" has "openssl enc" "$work/argv"
for secret in "$topic" "$device_key" "$encryption_key" "$term_key" UnknownDeviceKey; do
  check "no command line has ${secret:0:6}…" lacks "$secret" "$work/argv"
done
for secret in "$device_key" UnknownDeviceKey; do
  check "no output has ${secret:0:6}…" lacks "$secret" "$work/all-output"
done

finish "pair (Bark)"
