#!/usr/bin/env bash
# Tests for `passkey-push pair` against a fake ntfy server and phone (fake-ntfy.py) on
# 127.0.0.1, with a fake topic, a temp HOME and a fake omarchy-shell. Nothing reaches
# ntfy.sh, the real config or the running desktop.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
script=$(cd "$here/.." && pwd)/passkey-push
work=$(mktemp -d)
server_pid=""
cleanup() {
  [[ -z $server_pid ]] || kill "$server_pid" 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

passed=0
failed=0
check() { # description, command...
  local what=$1
  shift
  if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
eq() { [[ $1 == "$2" ]]; }
has() { grep -qF -- "$1" "$2" 2>/dev/null; } # has TEXT FILE
lacks() { ! grep -qF -- "$1" "$2" 2>/dev/null; }
missing_file() { [[ ! -e $1 ]]; }

# free_port: a TCP port nothing listens on right now.
free_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }

port=$(free_port)
state=$work/ntfy
mkdir -p "$state"
python3 "$here/fake-ntfy.py" "$port" "$state" &
server_pid=$!
for _ in {1..50}; do [[ -e $state/ready ]] && break; sleep 0.1; done
[[ -e $state/ready ]] || { echo "fake ntfy server didn't start"; exit 1; }

topic=pk-faketopic0000000000000000
export HOME=$work/home XDG_CONFIG_HOME=$work/home/.config
mkdir -p "$XDG_CONFIG_HOME/passkey-push" "$work/bin"
# Never the real services: a fake systemctl that only records.
printf '#!/usr/bin/env bash\necho "systemctl $*" >>"%s"\n' "$work/systemctl" >"$work/bin/systemctl"
chmod +x "$work/bin/systemctl"
export PATH=$work/bin:$PATH
unset BARK_KEY BARK_SERVER BARK_ENCRYPTION_KEY
export NTFY_TOPIC=$topic NTFY_SERVER=http://127.0.0.1:$port PASSKEY_PUSH_PAIR_TIMEOUT=3
phone() { echo "$1" >"$state/phone"; }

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
check "events: ready first" eq "$(next_state)" ready
check "events: ready carries the topic and server" \
  has "{\"state\":\"ready\",\"topic\":\"$topic\",\"server\":\"$NTFY_SERVER\",\"bark\":\"\"}" "$work/events.log"
send
check "events: sending" eq "$(next_state)" sending
check "events: waiting once sent" eq "$(next_state)" waiting
check "events: a tap connects" eq "$(next_state)" connected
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

# Terminal flow ----------------------------------------------------------------------------
phone tap
check "terminal: a tap connects" "$script" pair --terminal <<<$'2\n\n' >"$work/term.out" 2>&1
check "terminal: offers Bark and ntfy" has "1. Bark" "$work/term.out"
check "terminal: says connected" has "Connected." "$work/term.out"
check "terminal: shows the topic" has "$topic" "$work/term.out"
phone none
printf '2\n\n\n' | "$script" pair --terminal >"$work/term.out" 2>&1
check "terminal: no tap gives the checklist" has "No tap arrived" "$work/term.out"
NTFY_SERVER=http://127.0.0.1:$dead "$script" pair --terminal <<<$'2\n\n' >"$work/term.out" 2>&1
check "terminal (unreachable): fails" eq "$?" 1
check "terminal (unreachable): says so" has "Couldn't reach" "$work/term.out"

# Choosing the panel or the terminal --------------------------------------------------------
# A fake omarchy-shell answers summon with $FAKE_SUMMON and records the call.
cat >"$work/bin/omarchy-shell" <<'EOF'
#!/usr/bin/env bash
echo "$*" >>"$FAKE_CALLS"
echo "$FAKE_SUMMON"
EOF
chmod +x "$work/bin/omarchy-shell"
export FAKE_CALLS=$work/calls
printf 'NTFY_TOPIC=%s\nNTFY_SERVER=%s\n' "$topic" "$NTFY_SERVER" >"$XDG_CONFIG_HOME/passkey-push/env"
pair_default() { (unset NTFY_TOPIC NTFY_SERVER; PATH=$work/bin:$PATH "$script" pair "$@" <<<$'2\n\n' >"$work/pair.out" 2>&1); }

: >"$FAKE_CALLS"
FAKE_SUMMON=ok pair_default
check "pair: opens the panel when the shell has it" has "shell summon alex.passkey-push {}" "$FAKE_CALLS"
check "pair: says where it opened" has 'Opened "Connect your phone" on your screen.' "$work/pair.out"
check "pair: no terminal flow then" lacks "enter this topic exactly" "$work/pair.out"
phone tap
FAKE_SUMMON=unknown pair_default
check "pair: falls back to the terminal without the plugin" has "Connected." "$work/pair.out"
: >"$FAKE_CALLS"
FAKE_SUMMON=ok pair_default --terminal
check "pair --terminal: never summons" eq "$(wc -l <"$FAKE_CALLS")" 0
check "pair --terminal: runs the terminal flow" has "Connected." "$work/pair.out"
: >"$FAKE_CALLS"
(PATH=$work/bin:$PATH FAKE_SUMMON=ok "$script" pair <<<$'2\n\n' >"$work/pair.out" 2>&1)
check "pair: a topic from the environment stays in the terminal" eq "$(wc -l <"$FAKE_CALLS")" 0

# From the Omarchy menu (pair --menu): the panel, or the terminal flow in a new terminal -----
# The fake terminal helper records its arguments; it is on PATH only when $work/term is.
mkdir -p "$work/term"
cat >"$work/term/omarchy-launch-floating-terminal-with-presentation" <<'EOF'
#!/usr/bin/env bash
printf '%s\n' "$#" "$1" >"$FAKE_TERMINAL"
EOF
chmod +x "$work/term/omarchy-launch-floating-terminal-with-presentation"
export FAKE_TERMINAL=$work/terminal
pair_menu() { (unset NTFY_TOPIC NTFY_SERVER; PATH=$work/term:$work/bin:$PATH "$script" pair --menu </dev/null >"$work/pair.out" 2>&1); }
# opened_terminal: the helper got one argument that bash -c runs as "<this script> pair --terminal".
opened_terminal() {
  local -a words
  [[ -e $FAKE_TERMINAL && $(sed -n 1p "$FAKE_TERMINAL") == 1 ]] || return 1
  eval "words=($(sed -n 2p "$FAKE_TERMINAL"))"
  [[ ${words[*]} == "$(readlink -f "$script") pair --terminal" ]]
}

: >"$FAKE_CALLS"; rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=ok pair_menu
check "pair --menu: opens the panel" has "shell summon alex.passkey-push {}" "$FAKE_CALLS"
check "pair --menu: no terminal when the panel opened" missing_file "$FAKE_TERMINAL"
rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=unknown pair_menu
check "pair --menu: without the panel, opens a terminal" opened_terminal
check "pair --menu: launching the terminal succeeds" eq "$(pair_menu; echo $?)" 0
phone tap
(unset NTFY_TOPIC NTFY_SERVER; bash -c "$(sed -n 2p "$FAKE_TERMINAL")" <<<$'2\n\n' >"$work/pair.out" 2>&1)
check "pair --menu: the terminal's command runs the pairing" has "Connected." "$work/pair.out"

mv "$XDG_CONFIG_HOME/passkey-push/env" "$work/env.saved"
: >"$FAKE_CALLS"; rm -f "$FAKE_TERMINAL"
FAKE_SUMMON=ok pair_menu
check "pair --menu (not set up): no panel" eq "$(wc -l <"$FAKE_CALLS")" 0
check "pair --menu (not set up): still opens a terminal, to show why" opened_terminal
(unset NTFY_TOPIC NTFY_SERVER; bash -c "$(sed -n 2p "$FAKE_TERMINAL")" >"$work/pair.out" 2>&1)
check "pair --menu (not set up): which then fails" eq "$?" 1
check "pair --menu (not set up): and says to run install.sh" has "run install.sh" "$work/pair.out"
mv "$work/env.saved" "$XDG_CONFIG_HOME/passkey-push/env"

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
check "pair --menu (no panel, no terminal helper): opened nothing" missing_file "$FAKE_TERMINAL"

check "ntfy pairing never restarts the service" eq "$(cat "$work/systemctl" 2>/dev/null)" ""

echo "pair: $passed passed, $failed failed"
((failed == 0))
