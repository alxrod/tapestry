#!/usr/bin/env bash
# Tests for the watcher (`passkey-push watch`) and `passkey-push test`, through ntfy, Bark or
# both, against fake-ntfy.py and fake-bark.py on 127.0.0.1 with fake topics and keys. A fake
# journalctl logs one sign-in and a fake bridge process holds its QR window's arguments.
# Every curl, openssl, od and tr the script runs is recorded, to check that no topic or key
# is ever in a command line. Nothing reaches ntfy.sh, api.day.app or the running services.
set -uo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
script=$(cd "$here/.." && pwd)/passkey-push
work=$(mktemp -d)
pids=()
cleanup() {
  ((${#pids[@]} == 0)) || kill "${pids[@]}" 2>/dev/null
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
lines() { if [[ -e $1 ]]; then wc -l <"$1"; else echo 0; fi; }
free_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }
# last FILE EXPR: EXPR (Python, over the last JSON line as r) of FILE.
last() { python3 -c 'import json,sys; r=json.loads(open(sys.argv[1]).read().splitlines()[-1]); print(eval(sys.argv[2]))' "$1" "$2"; }

# Fake servers ------------------------------------------------------------------------------
ntfy_port=$(free_port)
bark_port=$(free_port)
dead=$(free_port)
mkdir -p "$work/ntfy" "$work/bark"
python3 "$here/fake-ntfy.py" "$ntfy_port" "$work/ntfy" &
pids+=($!)
python3 "$here/fake-bark.py" "$bark_port" "$work/bark" &
pids+=($!)
for _ in {1..50}; do [[ -e $work/ntfy/ready && -e $work/bark/ready ]] && break; sleep 0.1; done
[[ -e $work/ntfy/ready && -e $work/bark/ready ]] || { echo "fake servers didn't start"; exit 1; }

topic=pk-faketopic0000000000000000
device_key=FakeDeviceKey23456789ab
encryption_key=fakeencryptionkey234567890abcdef   # 32 characters: AES256
echo "$device_key" >"$work/bark/device-key"

# A fake bridge: its child carries the QR window's arguments, as cable-uhid-bridge's does.
bash -c 'python3 -c "import time; time.sleep(300)" --ui --rp example.com --url FIDO:/0123456789 & wait' >/dev/null 2>&1 &
bridge=$!
pids+=("$bridge")
for _ in {1..50}; do window=$(pgrep -P "$bridge") && break; sleep 0.1; done
pids+=("$window")

# Fakes and recorders ---------------------------------------------------------------------
mkdir -p "$work/bin" "$work/home"
cat >"$work/bin/systemctl" <<EOF
#!/usr/bin/env bash
if [[ \$* == "--user show -p MainPID --value cable-uhid-bridge.service" ]]; then echo $bridge; exit 0; fi
echo "systemctl \$*" >>"$work/systemctl"
EOF
cat >"$work/bin/journalctl" <<'EOF'
#!/usr/bin/env bash
echo "caBLE QR code received for example.com"
EOF
for tool in curl openssl od tr; do
  real=$(command -v "$tool")
  printf '#!/usr/bin/env bash\nprintf "%%s\\n" "%s $*" >>"%s"\nexec %q "$@"\n' "$tool" "$work/argv" "$real" >"$work/bin/$tool"
done
chmod +x "$work/bin"/*
export PATH=$work/bin:$PATH HOME=$work/home XDG_CONFIG_HOME=$work/home/.config
unset NTFY_TOPIC NTFY_SERVER BARK_KEY BARK_SERVER BARK_ENCRYPTION_KEY

ntfy_env=("NTFY_TOPIC=$topic" "NTFY_SERVER=http://127.0.0.1:$ntfy_port")
bark_env=("BARK_KEY=$device_key" "BARK_SERVER=http://127.0.0.1:$bark_port")
encrypt() { # encrypt KEY: Bark set up to decrypt with KEY; no argument for none
  if (($#)); then echo "$1" >"$work/bark/encryption-key"; else rm -f "$work/bark/encryption-key"; fi
}
run() { # run ENV... -- ARGS...: the script with only ENV set up, output in $work/out
  local -a envs=()
  while [[ $1 != -- ]]; do envs+=("$1"); shift; done
  shift
  env "${envs[@]}" "$script" "$@" >"$work/out" 2>&1
  status=$?
  cat "$work/out" >>"$work/all-output"
}

# ntfy only ----------------------------------------------------------------------------------
before_bark=$(lines "$work/bark/pushes")
run "${ntfy_env[@]}" -- watch
check "ntfy only: says what it pushes to" has "pushing to ntfy at http://127.0.0.1:$ntfy_port" "$work/out"
check "ntfy only: sent" has "passkey-push: sent link for example.com via ntfy" "$work/out"
check "ntfy only: the link is the tap target" eq "$(last "$work/ntfy/published" 'r["click"]')" "FIDO:/0123456789"
check "ntfy only: the title names the site" eq "$(last "$work/ntfy/published" 'r["title"]')" "Passkey: example.com"
check "ntfy only: to the topic" eq "$(last "$work/ntfy/published" 'r["topic"]')" "$topic"
check "ntfy only: nothing to Bark" eq "$(lines "$work/bark/pushes")" "$before_bark"

# Bark only, encrypted ------------------------------------------------------------------------
encrypt "$encryption_key"
before_ntfy=$(lines "$work/ntfy/published")
run "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark only: says what it pushes to" has "pushing to Bark at http://127.0.0.1:$bark_port (encrypted)" "$work/out"
check "Bark only: sent" has "passkey-push: sent link for example.com via Bark" "$work/out"
check "Bark only: encrypted" eq "$(last "$work/bark/pushes" 'r["encrypted"]')" True
check "Bark only: decrypts to the link" eq "$(last "$work/bark/pushes" 'r["url"]')" "FIDO:/0123456789"
check "Bark only: decrypts to the title" eq "$(last "$work/bark/pushes" 'r["title"]')" "Passkey: example.com"
check "Bark only: same body as ntfy" eq "$(last "$work/bark/pushes" 'r["body"]')" "Tap to continue with Face ID"
check "Bark only: time sensitive, grouped, not archived, nothing outside the ciphertext" \
  eq "$(last "$work/bark/pushes" 'r["problems"]')" "[]"
check "Bark only: nothing to ntfy" eq "$(lines "$work/ntfy/published")" "$before_ntfy"
iv1=$(last "$work/bark/pushes" 'r["iv"]')
run "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark: a new IV for each push" test "$iv1" != "$(last "$work/bark/pushes" 'r["iv"]')"

# AES128 with a 16-character key, as Bark's Encryption Settings also offer.
encrypt fakekey234567890
run "${bark_env[@]}" BARK_ENCRYPTION_KEY=fakekey234567890 -- watch
check "Bark, 16-character key: decrypts as AES128" eq "$(last "$work/bark/pushes" 'r["url"]') $(last "$work/bark/pushes" 'r["problems"]')" "FIDO:/0123456789 []"

# A key of the wrong length: nothing is sent, and certainly not in the clear.
encrypt
before_bark=$(lines "$work/bark/pushes")
run "${bark_env[@]}" BARK_ENCRYPTION_KEY=fakekeyoftwentychar -- watch
check "Bark, bad encryption key: says so" has "Bark failed: BARK_ENCRYPTION_KEY must be 16, 24 or 32" "$work/out"
check "Bark, bad encryption key: nothing sent" eq "$(lines "$work/bark/pushes")" "$before_bark"
check "Bark, bad encryption key: no app got it" has "no app got the link for example.com" "$work/out"

# Bark only, without encryption.
run "${bark_env[@]}" -- watch
check "Bark, not encrypted: says so at start" has "(not encrypted)" "$work/out"
check "Bark, not encrypted: sent in the clear" eq "$(last "$work/bark/pushes" 'r["encrypted"]')" False
check "Bark, not encrypted: as it should be" eq "$(last "$work/bark/pushes" 'r["url"]') $(last "$work/bark/pushes" 'r["problems"]')" "FIDO:/0123456789 []"

# Both ---------------------------------------------------------------------------------------
encrypt "$encryption_key"
before_ntfy=$(lines "$work/ntfy/published")
before_bark=$(lines "$work/bark/pushes")
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "both: says both at start" has "pushing to ntfy at http://127.0.0.1:$ntfy_port and Bark at" "$work/out"
check "both: sent through both" has "passkey-push: sent link for example.com via ntfy, Bark" "$work/out"
check "both: ntfy got it" eq "$(lines "$work/ntfy/published")" "$((before_ntfy + 1))"
check "both: Bark got it" eq "$(lines "$work/bark/pushes")" "$((before_bark + 1))"
check "both: Bark's is right" eq "$(last "$work/bark/pushes" 'r["url"]') $(last "$work/bark/pushes" 'r["problems"]')" "FIDO:/0123456789 []"

# One failing --------------------------------------------------------------------------------
echo 500 >"$work/bark/status"
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark failing: ntfy still sent" has "passkey-push: sent link for example.com via ntfy" "$work/out"
check "Bark failing: logged by name" has "passkey-push: Bark failed: Bark answered with HTTP status 500." "$work/out"
rm -f "$work/bark/status"

run "${ntfy_env[@]}" BARK_KEY=WrongDeviceKey23456789a BARK_SERVER="http://127.0.0.1:$bark_port" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark, unknown device key: says so" has "Bark failed: Bark doesn't know this device key." "$work/out"
check "Bark, unknown device key: ntfy still sent" has "via ntfy" "$work/out"
check "Bark, unknown device key: Bark's message, which repeats the key, isn't logged" lacks WrongDeviceKey "$work/out"

run NTFY_TOPIC=$topic NTFY_SERVER="http://127.0.0.1:$dead" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "ntfy failing: Bark still sent" has "passkey-push: sent link for example.com via Bark" "$work/out"
check "ntfy failing: logged by name" has "passkey-push: ntfy failed:" "$work/out"

run "${ntfy_env[@]}" BARK_KEY=$device_key BARK_SERVER="http://127.0.0.1:$dead" BARK_ENCRYPTION_KEY=$encryption_key -- watch
check "Bark unreachable: says so" has "Bark failed: Couldn't reach http://127.0.0.1:$dead." "$work/out"

# Nothing set up -----------------------------------------------------------------------------
run -- watch
check "nothing set up: fails" eq "$status" 1
check "nothing set up: says what to set" has "no phone app is set up: neither NTFY_TOPIC nor BARK_KEY is set" "$work/out"
run -- test
check "nothing set up: test fails too" eq "$status" 1

# From the config file, as the panel and a terminal run it --------------------------------------
mkdir -p "$XDG_CONFIG_HOME/passkey-push"
printf 'BARK_KEY=%s\nBARK_SERVER=%s\nBARK_ENCRYPTION_KEY=%s\n' "$device_key" "http://127.0.0.1:$bark_port" "$encryption_key" \
  >"$XDG_CONFIG_HOME/passkey-push/env"
run -- watch
check "Bark only, from the config file: sent" has "sent link for example.com via Bark" "$work/out"
rm -f "$XDG_CONFIG_HOME/passkey-push/env"

# passkey-push test --------------------------------------------------------------------------
before_ntfy=$(lines "$work/ntfy/published")
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- test
check "test: succeeds" eq "$status" 0
check "test: through ntfy" has "ntfy: test notification sent." "$work/out"
check "test: through Bark" has "Bark: test notification sent." "$work/out"
check "test: ntfy got it" eq "$(last "$work/ntfy/published" 'r["click"]')" "https://webauthn.io"
check "test: Bark got it" eq "$(last "$work/bark/pushes" 'r["url"]') $(last "$work/bark/pushes" 'r["problems"]')" "https://webauthn.io []"
echo 500 >"$work/bark/status"
run "${ntfy_env[@]}" "${bark_env[@]}" BARK_ENCRYPTION_KEY=$encryption_key -- test
check "test, Bark failing: fails" eq "$status" 1
check "test, Bark failing: still through ntfy" has "ntfy: test notification sent." "$work/out"
check "test, Bark failing: says Bark failed" has "Bark: sending the test notification failed: Bark answered with HTTP status 500." "$work/out"
rm -f "$work/bark/status"

# No secret in any output or command line ----------------------------------------------------
check "recorded the command lines" has "openssl enc" "$work/argv"
check "openssl reads the key from a pipe" has "-skeyuri file:/dev/fd/3" "$work/argv"
for secret in "$topic" "$device_key" "$encryption_key" fakekey234567890 WrongDeviceKey; do
  check "no command line has ${secret:0:6}…" lacks "$secret" "$work/argv"
  check "no output has ${secret:0:6}…" lacks "$secret" "$work/all-output"
done

echo "watch: $passed passed, $failed failed"
((failed == 0))
