#!/usr/bin/env bash
# Tests for `passkey-push pair` against a fake ntfy server and phone (fake-ntfy.py) on
# 127.0.0.1, with a fake topic, a temp HOME and a fake omarchy-shell. Nothing reaches
# ntfy.sh, the real config or the running desktop.
# shellcheck source-path=SCRIPTDIR source=lib.sh disable=SC2016 # fakes expand their own variables
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

port=$(free_port)
state=$work/ntfy
mkdir -p "$state"
python3 "$here/fake-ntfy.py" "$port" "$state" &
pids+=($!)
for _ in {1..50}; do [[ -e $state/ready ]] && break; sleep 0.1; done
[[ -e $state/ready ]] || { echo "fake ntfy server didn't start"; exit 1; }

topic=pk-faketopic0000000000000000
mkdir -p "$XDG_CONFIG_HOME/passkey-push"
export NTFY_TOPIC=$topic NTFY_SERVER=http://127.0.0.1:$port PASSKEY_PUSH_PAIR_TIMEOUT=3
phone() { echo "$1" >"$state/phone"; }
# Which apps the phone tapped a test notification of (tapestry's welcome window reads it).
connected=$XDG_CONFIG_HOME/passkey-push/connected

# Events mode: drive it like the panel does, over a coprocess --------------------------------
start_events() {
  coproc PAIRING { exec "$script" pair --events 2>"$work/events.err"; }
  events_pid=$PAIRING_PID events_out=${PAIRING[0]} events_in=${PAIRING[1]}
}
next_state() { # next_state: print the next line's "state", or "timeout"
  local line
  if IFS= read -r -t 15 -u "$events_out" line; then
    printf '%s\n' "$line" >>"$work/events.log"
    sed -n 's/.*"state":"\([a-z-]*\)".*/\1/p' <<<"$line"
  else
    echo timeout
  fi
}
send() { printf 'send\n' >&"$events_in"; }
stop_events() {
  exec {events_in}>&-
  wait "$events_pid" 2>/dev/null
}

: >"$work/events.log"
phone tap
start_events
check "not connected before a tap" missing "$connected"
check "events: ready first" eq "$(next_state)" ready
check "events: ready carries the topic and server" \
  has "{\"state\":\"ready\",\"topic\":\"$topic\",\"server\":\"$NTFY_SERVER\",\"bark\":\"\"}" "$work/events.log"
send
check "events: sending" eq "$(next_state)" sending
check "events: waiting once sent" eq "$(next_state)" waiting
check "events: a tap connects" eq "$(next_state)" connected
check "events: the tap marks ntfy connected" eq "$(cat "$connected")" ntfy
check "the notification went to the topic" has "\"topic\": \"$topic\"" "$state/published"
check "its tap target is a one-off reply topic" has "\"click\": \"$NTFY_SERVER/pk-pair-" "$state/published"

# No tap: then sending again works in the same session.
phone none
send
check "events: sending (no tap)" eq "$(next_state)" sending
check "events: waiting (no tap)" eq "$(next_state)" waiting
started=$SECONDS
check "events: no tap in time" eq "$(next_state)" no-tap
check "the timeout held despite keepalives" eq "$(((SECONDS - started) <= 6))" 1
phone tap
send
check "events: sending again" eq "$(next_state)" sending
check "events: waiting again" eq "$(next_state)" waiting
check "events: connected after sending again" eq "$(next_state)" connected
check "events: marked connected once" eq "$(cat "$connected")" ntfy
stop_events
check "events: exits when stdin closes" eq "$(kill -0 "$events_pid" 2>/dev/null && echo running || echo gone)" gone

# Killed while waiting (the panel closing): the listener on the reply topic goes too.
phone none
start_events
next_state >/dev/null
send
next_state >/dev/null
check "events: waiting before the kill" eq "$(next_state)" waiting
kill -TERM "$events_pid"
wait "$events_pid" 2>/dev/null
sleep 0.3
check "killing it stops its curl" eq "$(pgrep -f "curl -sN .*127.0.0.1:$port/pk-pair-" || true)" ""

# Unreachable server: an error, and the session stays usable.
dead=$(free_port)
: >"$work/events.log"
NTFY_SERVER=http://127.0.0.1:$dead start_events
check "events (unreachable): ready" eq "$(next_state)" ready
send
check "events (unreachable): sending" eq "$(next_state)" sending
check "events (unreachable): error" eq "$(next_state)" error
check "events (unreachable): says which server" has "Couldn't reach http://127.0.0.1:$dead" "$work/events.log"
send
check "events (unreachable): can try again" eq "$(next_state)" sending
check "events (unreachable): error again" eq "$(next_state)" error
stop_events

# A topic ntfy wouldn't take is an error before anything is sent.
: >"$work/events.log"
NTFY_TOPIC='bad topic"x' start_events
check "events (bad topic): error" eq "$(next_state)" error
check "events (bad topic): no topic echoed" lacks 'bad topic' "$work/events.log"
stop_events

check "the panel's side (--events) never touches the services, even when ntfy connects" lacks "systemctl" "$FAKE_CALLS"

# Terminal flow: pair sets up first, then walks through it ----------------------------------------------------------------------------
phone tap
rm -f "$connected"
"$script" pair --terminal <<<$'2\n\n' >"$work/term.out" 2>&1
check "terminal: a tap connects" eq "$?" 0
check "terminal: the tap marks ntfy connected" eq "$(cat "$connected")" ntfy
check "terminal: offers Bark and ntfy" has "1. Bark" "$work/term.out"
check "terminal: says connected" has "Connected." "$work/term.out"
check "terminal: shows the topic" has "$topic" "$work/term.out"
check "terminal: saved the topic it was given" has_line "NTFY_TOPIC=$topic" "$XDG_CONFIG_HOME/passkey-push/env"
check "terminal: restarted the watcher once set up" has "systemctl --user restart passkey-push.service" "$FAKE_CALLS"
phone none
rm -f "$connected"
printf '2\n\n\n' | "$script" pair --terminal >"$work/term.out" 2>&1
check "terminal: no tap gives the checklist" has "No tap arrived" "$work/term.out"
check "terminal: no tap, not connected" missing "$connected"
NTFY_SERVER=http://127.0.0.1:$dead "$script" pair --terminal <<<$'2\n\n' >"$work/term.out" 2>&1
check "terminal (unreachable): fails" eq "$?" 1
check "terminal (unreachable): says so" has "Couldn't reach" "$work/term.out"

# Choosing the panel or the terminal --------------------------------------------------------
# A fake omarchy-shell answers summon with $FAKE_SUMMON and records the call.
fake omarchy-shell '[[ $1 == shell && $2 == summon ]] && echo "$FAKE_SUMMON"'
printf 'NTFY_TOPIC=%s\nNTFY_SERVER=%s\n' "$topic" "$NTFY_SERVER" >"$XDG_CONFIG_HOME/passkey-push/env"
pair_default() { (unset NTFY_TOPIC NTFY_SERVER; "$script" pair "$@" <<<$'2\n\n' >"$work/pair.out" 2>&1); }

: >"$FAKE_CALLS"
FAKE_SUMMON=ok pair_default
check "pair: opens the panel when the shell has it" has "omarchy-shell shell summon alex.passkey-push {}" "$FAKE_CALLS"
check "pair: says where it opened" has 'Opened "Connect your phone" on your screen.' "$work/pair.out"
check "pair: no terminal flow then" lacks "enter this topic exactly" "$work/pair.out"
phone tap
FAKE_SUMMON=unknown pair_default
check "pair: falls back to the terminal without the plugin" has "Connected." "$work/pair.out"
: >"$FAKE_CALLS"
FAKE_SUMMON=ok pair_default --terminal
check "pair --terminal: never summons" lacks "summon" "$FAKE_CALLS"
check "pair --terminal: runs the terminal flow" has "Connected." "$work/pair.out"
: >"$FAKE_CALLS"
(FAKE_SUMMON=ok "$script" pair <<<$'2\n\n' >"$work/pair.out" 2>&1)
check "pair: a topic from the environment stays in the terminal" lacks "summon" "$FAKE_CALLS"

# From the Omarchy menu (pair --menu): the panel, or the terminal flow in a new terminal -----
# The fake terminal helper records its arguments.
fake omarchy-launch-floating-terminal-with-presentation 'printf "%s\n" "$#" "$1" >"$FAKE_TERMINAL"'
export FAKE_TERMINAL=$work/terminal
pair_menu() { (unset NTFY_TOPIC NTFY_SERVER; "$script" pair --menu </dev/null >"$work/pair.out" 2>&1); }
# opened_terminal: the helper got one argument that bash -c runs as "<this script> pair --terminal".
opened_terminal() {
  local -a words
  [[ -e $FAKE_TERMINAL && $(sed -n 1p "$FAKE_TERMINAL") == 1 ]] || return 1
  eval "words=($(sed -n 2p "$FAKE_TERMINAL"))"
  [[ ${words[*]} == "$(readlink -f "$script") pair --terminal" ]]
}

: >"$FAKE_CALLS"; rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=ok pair_menu
check "pair --menu: opens the panel" has "omarchy-shell shell summon alex.passkey-push {}" "$FAKE_CALLS"
check "pair --menu: no terminal when the panel opened" missing "$FAKE_TERMINAL"
rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=unknown pair_menu
check "pair --menu: without the panel, opens a terminal" opened_terminal
check "pair --menu: launching the terminal succeeds" eq "$(pair_menu; echo $?)" 0
phone tap
(unset NTFY_TOPIC NTFY_SERVER; bash -c "$(sed -n 2p "$FAKE_TERMINAL")" <<<$'2\n\n' >"$work/pair.out" 2>&1)
check "pair --menu: the terminal's command runs the pairing" has "Connected." "$work/pair.out"

# A user who never paired: pair --menu (the launcher entry) sets everything up first, then
# opens the panel.
mv "$XDG_CONFIG_HOME/passkey-push/env" "$work/env.saved"
: >"$FAKE_CALLS"; rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=ok pair_menu
check "pair --menu (never paired): makes the env file, with a new topic" \
  grep -qxE 'NTFY_TOPIC=pk-[0-9a-f]{24}' "$XDG_CONFIG_HOME/passkey-push/env"
check "pair --menu (never paired): enables the services" has "systemctl --user enable --now cable-uhid-bridge.service" "$FAKE_CALLS"
check "pair --menu (never paired): installs the panel" has "omarchy plugin enable alex.passkey-push" "$FAKE_CALLS"
check "pair --menu (never paired): then opens it" has "omarchy-shell shell summon alex.passkey-push {}" "$FAKE_CALLS"
check "pair --menu (never paired): no terminal" missing "$FAKE_TERMINAL"
mv "$work/env.saved" "$XDG_CONFIG_HOME/passkey-push/env"

# A topic ntfy wouldn't take stops pairing before anything is set up.
cp "$XDG_CONFIG_HOME/passkey-push/env" "$work/env.saved"
: >"$FAKE_CALLS"
NTFY_TOPIC=pk-short "$script" pair --terminal <<<$'2\n\n' >"$work/pair.out" 2>&1
check "pair (short topic): fails" eq "$?" 1
check "pair (short topic): says what a topic is" has "must be 16-64 letters" "$work/pair.out"
check "pair (short topic): sets nothing up" lacks "systemctl" "$FAKE_CALLS"
check "pair (short topic): the env file is as it was" same "$XDG_CONFIG_HOME/passkey-push/env" "$work/env.saved"

# A PATH with only what that path needs, as the real helper and notify-send are in /usr/bin.
mkdir -p "$work/min"
for t in bash readlink; do ln -s "$(command -v "$t")" "$work/min/$t"; done
cp "$work/bin/omarchy-shell" "$work/min/"
# shellcheck disable=SC2016 # the fake expands these, not this script
printf '#!/usr/bin/env bash\necho "notify-send $*" >>"$FAKE_CALLS"\n' >"$work/min/notify-send"
chmod +x "$work/min/notify-send"
: >"$FAKE_CALLS"; rm -f "$FAKE_TERMINAL"
(unset NTFY_TOPIC NTFY_SERVER; PATH=$work/min FAKE_SUMMON=unknown "$script" pair --menu </dev/null >"$work/pair.out" 2>&1)
check "pair --menu (no panel, no terminal helper): fails" eq "$?" 1
check "pair --menu (no panel, no terminal helper): says what to run" has "run 'passkey-push pair' in a terminal" "$work/pair.out"
check "pair --menu (no panel, no terminal helper): and notifies, as there's no terminal" has "notify-send passkey-push" "$FAKE_CALLS"
check "pair --menu (no panel, no terminal helper): opened nothing" missing "$FAKE_TERMINAL"

finish pair
