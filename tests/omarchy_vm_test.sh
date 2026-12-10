#!/usr/bin/env bash
# tools/omarchy-vm, sealed: a fake `coder` and `curl` first on PATH, a scratch HOME and a scratch
# git checkout. Nothing reaches AWS, a Coder server or a VM. Needs bash 4+, git, jq, tar, gzip and
# shasum; shellcheck runs when it is installed.
set -uo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
tool=$root/tools/omarchy-vm
passed=0 failed=0
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAIL: $*"; }
check() { if eval "$2"; then ok; else bad "$1"; fi; }

scratch=$(mktemp -d)
trap '[[ -n ${OMARCHY_VM_TEST_KEEP:-} ]] && echo "kept $scratch" || rm -rf "$scratch"' EXIT

# --- lint and static checks --------------------------------------------------------------------
for f in "$tool/omarchy-vm" "$tool/host/omvm-host" "$tool/host/omvm-gate" "$tool/server/bootstrap.sh" "$tool/template/setup.sh" "$tool/template/agent-start" "$tool/capacity/probe"; do
  check "bash -n ${f#"$root/"}" 'bash -n "$f"'
done
if command -v shellcheck >/dev/null; then
  check "shellcheck" 'shellcheck "$tool/omarchy-vm" "$tool/host/omvm-host" "$tool/host/omvm-gate" "$tool/server/bootstrap.sh" "$tool/template/setup.sh" "$tool/template/agent-start" "$tool/capacity/probe"'
else
  echo "(skipped shellcheck: not installed)"
fi
check "stack.json is JSON" 'jq -e .Resources.Server "$tool/server/stack.json" >/dev/null'
check "terraform fmt" '! command -v terraform >/dev/null || terraform fmt -check "$tool/template" >/dev/null'

# The server's IAM role may launch exactly the instance types the template offers.
iam_types=$(jq -r '.Resources.ServerRole.Properties.Policies[].PolicyDocument.Statement[]
  | select(.Sid == "LaunchOnlyTaggedTestMachines") | .Condition.StringEquals["ec2:InstanceType"][]' "$tool/server/stack.json" | sort | tr '\n' ' ')
tf_types=$(sed -n '/data "coder_parameter" "instance_type"/,/^}/s/^ *value *= *"\(.*\)"$/\1/p' "$tool/template/main.tf" | sort | tr '\n' ' ')
check "IAM instance types ($iam_types) match the template's ($tf_types)" '[[ -n $iam_types && $iam_types == "$tf_types" ]]'

# This repo is public: nothing that names an AWS account or a live Coder server.
public=("$tool" "$root/docs/omarchy-vm.md" "$root/.agents/skills/omarchy-vm")
leaks=$(grep -rnE '(^|[^0-9a-zA-Z])[0-9]{12}([^0-9a-zA-Z]|$)|[a-z0-9]+\.[a-z0-9-]+\.try\.coder\.app|arn:aws[a-z-]*:[a-z0-9-]*:[a-z0-9-]*:[0-9]{12}' \
  "${public[@]}" 2>/dev/null | grep -v '\.terraform\.lock\.hcl:' || true)
check "no AWS account IDs or Coder tunnel addresses: $leaks" '[[ -z $leaks ]]'

# --- input encoding (omvm-host, QMP printed instead of sent) ---------------------------------------
host() { OMVM_QMP_PRINT=1 "$tool/host/omvm-host" "$@"; }
out=$(host key super+shift+e)
check "super+shift+e is meta_l shift e" '[[ $out == *'"'"'"meta_l"},{"type":"qcode","data":"shift"},{"type":"qcode","data":"e"}'"'"'* ]]'
out=$(host type 'A b!' | jq -c '[.arguments.keys[].data]' | tr '\n' ' ')
check "typing 'A b!' shifts A and !" '[[ $out == '"'"'["shift","a"] ["spc"] ["b"] ["shift","1"] '"'"' ]]'
out=$(host mouse click 1919 1199 right | head -n 1 | jq -c '[.arguments.events[].data.value]')
check "the bottom-right pixel is the tablet's maximum" '[[ $out == "[32767,32767]" ]]'
out=$(host mouse drag 0 0 100 100 | wc -l | tr -d ' ')
check "a drag is press, 26 moves, release" '[[ $out == 28 ]]'
out=$(host mouse drag 0 0 100 100 right | jq -r 'select(.arguments.events[0].type == "btn") | .arguments.events[0].data.button' | sort -u)
check "a right drag presses and releases the right button" '[[ $out == right ]]'
check "a drag refuses an unknown button" '! host mouse drag 0 0 1 1 thumb 2>/dev/null'
check "unknown keys are refused" '! host key super+nokey 2>/dev/null'
check "untypable characters are refused" '! host type "é" 2>/dev/null'
out=$(printf '# a comment\n\n  key esc\nsleep 0\ntype hi\n' | host play | wc -l | tr -d ' ')
check "play runs key and type steps and skips comments" '[[ $out == 3 ]]'
check "play refuses unknown steps" '! printf "jump 3\n" | host play 2>/dev/null'

# --- the CLI against a fake Coder ----------------------------------------------------------------
bin=$scratch/bin log=$scratch/coder.log
mkdir -p "$bin" "$scratch/home"
cat >"$bin/coder" <<'EOF'
#!/usr/bin/env bash
printf '%s\n' "$*" >>"$FAKE_LOG"
case $1 in
  templates)
    case $2 in
      versions) echo '[{"TemplateVersion":{"name":"tmpl-000000000000"},"active":true}]' ;;
      list) echo '[{"Template":{"name":"omarchy-vm","id":"t-1"}}]' ;;
    esac ;;
  list)
    [[ ! -f $FAKE_DIR/list-fails ]] || { echo "Error: the server didn't answer" >&2; exit 1; }
    if [[ -f $FAKE_DIR/list.json ]]; then cat "$FAKE_DIR/list.json"; else echo '[]'; fi ;;
  ssh)
    case $* in
      # The gate machine: its readiness check, then everything else runs for real in a scratch HOME
      # with a fake docker and an x86_64 uname first on PATH.
      *'/etc/omarchy-vm/purpose'*) exit "${FAKE_READY_RC:-0}" ;;
      *'/var/lib/omarchy-vm/ready'*) [[ ! -f $FAKE_DIR/not-ready ]] ;;
      *omvm-host*shutdown*) : ;;
      *'omvm-host" ready'*) [[ ! -f $FAKE_DIR/setup-fails-once ]] || { rm -f "$FAKE_DIR/setup-fails-once"; exit 1; } ;;
      *gate/bin/omvm-gate* | *git-receive-pack*)
        cmd=$(printf '%s' "$4" | sed "s#/home/coder#$FAKE_DIR/vmhome#g")
        HOME=$FAKE_DIR/vmhome PATH=$FAKE_DIR/vmbin:$PATH bash -c "$cmd" ;;
      *'cat > "$HOME/vm/source.json"'*) cat >"$FAKE_DIR/source.json" ;;
      *'cat "$HOME/vm/source.json"'*) cat "$FAKE_DIR/source.json" ;;
      *'cat > "$HOME/bin/omvm-host"'*) cat >"$FAKE_DIR/omvm-host" ;;
      *'cat > "$HOME/vm/timings.json"'*) cat >"$FAKE_DIR/timings.json" ;;
      *omvm-host*install*) cat >"$FAKE_DIR/src.tar.gz" ;;
      *omvm-host*probe*) cat >"$FAKE_DIR/capacity.tar.gz" ;;
      *omvm-host*record\ stop*) echo /home/coder/vm/videos/x.mp4 ;;
      *omvm-host*receipt*) printf '{"video":{"sha256":"%s"}}' "$(shasum -a 256 "$FAKE_DIR/video" | cut -d' ' -f1)" ;;
      *'cat /home/coder/vm/videos/x.mp4'*) cat "$FAKE_DIR/video" ;;
    esac ;;
  rename)
    # Reads the confirmation (the old name) on stdin, like the real CLI.
    read -r confirm || true
    [[ $confirm == "$2" ]] || { echo "confirmation mismatch" >&2; exit 1; }
    [[ -f $FAKE_DIR/rename-fails ]] && grep -qx "$2" "$FAKE_DIR/rename-fails" && { echo "Resource not found" >&2; exit 1; }
    # rename-race holds "OLD OTHER": another agent's rename of OLD to OTHER lands just after this
    # one, and both return success (coder renames by id, with no check on the old name).
    new=$3
    # list-fails-after-rename: every list after this rename fails (the server went away).
    [[ ! -f $FAKE_DIR/list-fails-after-rename ]] || { rm -f "$FAKE_DIR/list-fails-after-rename"; touch "$FAKE_DIR/list-fails"; }
    if [[ -f $FAKE_DIR/rename-race ]]; then
      read -r race_old race_new <"$FAKE_DIR/rename-race"
      [[ $race_old == "$2" ]] && new=$race_new
    fi
    if [[ -f $FAKE_DIR/list.json ]]; then
      jq --arg o "$2" --arg n "$new" 'map(if .name == $o then .name = $n else . end)' "$FAKE_DIR/list.json" >"$FAKE_DIR/list.tmp" &&
        mv "$FAKE_DIR/list.tmp" "$FAKE_DIR/list.json"
    fi ;;
  start | stop | update)
    [[ $1 != stop && -f $FAKE_DIR/start-fails ]] && { echo "Error: build failed" >&2; exit 1; }
    if [[ -f $FAKE_DIR/list.json ]]; then
      st=$([[ $1 != stop ]] && echo running || echo stopped)
      jq --arg n "$2" --arg s "$st" 'map(if .name == $n then .latest_build.status = $s else . end)' "$FAKE_DIR/list.json" >"$FAKE_DIR/list.tmp" &&
        mv "$FAKE_DIR/list.tmp" "$FAKE_DIR/list.json"
    fi ;;
esac
EOF
# Logs its arguments and the config it reads on stdin (-K-); a GET of a template answers with a
# template's JSON, read-only fields included.
cat >"$bin/curl" <<'EOF'
#!/usr/bin/env bash
printf 'curl %s\n' "$*" >>"$FAKE_LOG"
[[ " $* " != *" -K- "* ]] || sed 's/^/curl-config /' >>"$FAKE_LOG"
case $* in *-X\ PATCH*) ;; */api/v2/templates/*) echo '{"id":"t-1","created_at":"2026-01-01T00:00:00Z","name":"omarchy-vm","allow_user_autostart":true,"max_port_share_level":"owner","activity_bump_ms":null,"allow_workspace_renames":false}' ;; esac
exit 0
EOF
chmod +x "$bin/coder" "$bin/curl"
printf 'not really a video' >"$scratch/video"

src=$scratch/src
git init -q "$src" && git -C "$src" config user.email t@example.com && git -C "$src" config user.name t
mkdir -p "$src/packaging" "$src/ci" "$src/tests" && echo "pkgver=1" >"$src/packaging/PKGBUILD"
echo "FROM scratch" >"$src/ci/build.Dockerfile"
echo 'echo "linux checks"' >"$src/ci/linux-check-container.sh"
echo 'echo "omarchy-vm: 1 passed, 0 failed"' >"$src/tests/omarchy_vm_test.sh"
git -C "$src" add -A && git -C "$src" commit -qm base
echo "new file, not yet added" >"$src/untracked.txt"

vm() {
  PATH=$bin:$PATH HOME=$scratch/home FAKE_LOG=$log FAKE_DIR=$scratch OMARCHY_VM_HOME=$scratch/home/omvm \
    OMARCHY_VM_CODER_URL=https://coder.invalid OMARCHY_VM_CODER_TOKEN=fake OMARCHY_VM_CLAIM_SETTLE_S=0 "$tool/omarchy-vm" "$@"
}

check "bad workspace names are refused" '! vm up Bad_Name 2>/dev/null'
vm up tap-test --channel stable --checkout "$src" 2>"$scratch/up.err"
check "up creates the workspace with the chosen size and pricing, for a test (coder prompts for it otherwise)" \
  'grep -q "^create tap-test --template omarchy-vm --parameter instance_type=c7i-flex.xlarge --parameter market=on-demand --parameter purpose=test --yes" "$log"'
check "boot gives the guest a cache disk outside the run overlay, and install builds with ccache on it" \
  'grep -q "serial=omvmcache" "$tool/host/omvm-host" && grep -q "CMAKE_CXX_COMPILER_LAUNCHER=ccache" "$tool/host/omvm-host" && grep -q "ccache_hits" "$tool/host/omvm-host"'
check "up copies omvm-host to the machine" 'cmp -s "$scratch/omvm-host" "$tool/host/omvm-host"'
check "up waits for the machine, fetches the chosen channel, then boots, then installs" \
  '[[ $(grep -oE "omvm-host\" (ready|fetch stable|boot|install)" "$log" | tr "\n" ,) == "omvm-host\" ready,omvm-host\" fetch stable,omvm-host\" boot,omvm-host\" install," ]]'
check "up keeps each phase's seconds on the machine, in order, with the total" \
  'jq -e "keys_unsorted == [\"create\",\"host_setup\",\"fetch\",\"boot\",\"install\",\"total\"] and all(.[]; type == \"number\")" "$scratch/timings.json" >/dev/null'
check "up prints the phases" 'grep -q "phases: create [0-9]*s, host_setup" "$scratch/up.err"'
: >"$log"
vm up tap-prompt --checkout "$src" 2>/dev/null </dev/null
check "a test machine is created with its purpose spelled out, so coder never stops to ask" \
  'grep -q "^create tap-prompt .*--parameter purpose=test --yes" "$log"'
check "the source tarball includes untracked files" 'tar -tzf "$scratch/src.tar.gz" | grep -qx untracked.txt'
check "the source record names the commit and the uncommitted changes" \
  'jq -e --arg head "$(git -C "$src" rev-parse HEAD)" ".commit == \$head and .uncommitted_changes == true and (.tree | length) == 40" "$scratch/source.json" >/dev/null'
check "up warns when the server's template differs from the checkout's" 'grep -q "template push" "$scratch/up.err"'

: >"$log"
vm template push 2>/dev/null
cap=$(sed -n '/^variable "max_running"/,/^}/s/^ *default *= *\([0-9]*\).*/\1/p' "$tool/template/main.tf")
check "template push sets max_running to main.tf's default ($cap), not the previous version's value" \
  '[[ -n $cap ]] && grep -q "^templates push omarchy-vm .*--variable max_running=$cap\$" "$log"'

out=$(vm record tap-test stop --out "$scratch/evidence" 2>/dev/null)
check "record stop saves the video and a receipt" '[[ -s ${out%%$'"'"'\n'"'"'*} && -s "$scratch/evidence/$(basename "${out##*$'"'"'\n'"'"'}")" ]]'
receipt=$(ls "$scratch"/evidence/*.json 2>/dev/null | head -n 1)
check "the receipt carries the workspace and the source" \
  '[[ -n $receipt ]] && jq -e ".workspace == \"tap-test\" and .source.uncommitted_changes == true" "$receipt" >/dev/null'

vm capacity tap-test open 16 --real 2>/dev/null
check "capacity runs the probe with its arguments" 'grep -q "omvm-host\" probe open 16 --real" "$log"'
check "capacity sends the probe and its heavy page" \
  '[[ $(tar -tzf "$scratch/capacity.tar.gz" | sed "s|^\./||" | grep -xE "probe|heavy.html" | sort | tr "\n" " ") == "heavy.html probe " ]]'
check "the probe stays executable" '[[ -x $tool/capacity/probe ]]'
out=$(XDG_RUNTIME_DIR=$scratch "$tool/capacity/probe" 2>&1)
check "the probe's usage lists its verbs" '[[ $out == *"probe measure"* ]]'
check "the probe refuses a hidden frame rate that isn't a whole number" \
  '! XDG_RUNTIME_DIR=$scratch "$tool/capacity/probe" hidden-fps 0.5 2>/dev/null'


: >"$log"
vm down tap-test 2>/dev/null
check "down deletes the workspace" 'grep -qx "delete tap-test --yes" "$log"'

# --- the pool ----------------------------------------------------------------------------------
# A workspace as `coder list -o json` shows it; $4 is the agent's status, $5 the build's age.
ws_json() {
  jq -n --arg n "$1" --arg s "$2" --arg m "$3" --arg a "${4:-connected}" --arg t "${5:-2026-01-01T00:00:00Z}" '
    {id: "id-\($n)", name: $n, template_name: "omarchy-vm",
     latest_build: {status: $s, created_at: $t,
       resources: [{type: "aws_instance", name: "vm",
         metadata: [{key: "instance", value: "i-1 (c7i-flex.xlarge, \($m))"}, {key: "purpose", value: "test"}, {key: "market", value: $m}, {key: "instance_type", value: "c7i-flex.xlarge"}],
         agents: [{status: $a}]}]}}'
}
now=$(date -u +%Y-%m-%dT%H:%M:%SZ)

: >"$log"
{ ws_json pool-1 stopped on-demand disconnected; ws_json pool-2 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-warm --checkout "$src" 2>"$scratch/warm.err"
check "up claims a stopped pool machine by renaming it, then starts it" \
  'grep -qx "rename pool-1 tap-warm" "$log" && grep -q "^start tap-warm" "$log" && ! grep -q "^create " "$log"'
check "a claimed up reports claim and start instead of create" \
  'jq -e "has(\"claim\") and has(\"start\") and (has(\"create\") | not)" "$scratch/timings.json" >/dev/null'

: >"$log"
echo pool-1 >"$scratch/rename-fails"
{ ws_json pool-1 stopped on-demand disconnected; ws_json pool-2 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-race --checkout "$src" 2>/dev/null
rm -f "$scratch/rename-fails"
check "when another agent took pool-1 first, up claims the next one" 'grep -qx "rename pool-2 tap-race" "$log"'

: >"$log"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s '(.[0].latest_build.resources[0].metadata[3].value) = "c7i.xlarge"' >"$scratch/list.json"
vm up tap-big --checkout "$src" 2>/dev/null
check "a pool machine of another instance type is not claimed" '! grep -q "^rename" "$log" && grep -q "^create tap-big " "$log"'

: >"$log"
echo '[]' >"$scratch/list.json"
vm up tap-cold --checkout "$src" 2>/dev/null
check "with no pool machine, up creates an on-demand machine" \
  'grep -q "^create tap-cold .*--parameter market=on-demand --parameter purpose=test --yes" "$log"'
check "a created up reports create, not claim" \
  'jq -e "keys_unsorted == [\"create\",\"host_setup\",\"fetch\",\"boot\",\"install\",\"total\"]" "$scratch/timings.json" >/dev/null'

: >"$log"
vm up tap-spot --spot --checkout "$src" 2>/dev/null
check "--spot creates a spot machine and never claims" 'grep -q "^create tap-spot .*--parameter market=spot " "$log" && ! grep -q "^rename" "$log"'
check "--on-demand is refused with a pointer to the new default" '! vm up tap-x --on-demand 2>"$scratch/od.err" && grep -q "default now" "$scratch/od.err"'

: >"$log"
{ ws_json tap-done running on-demand; ws_json pool-1 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm down tap-done 2>/dev/null
check "down parks a persistent machine: guest shut down, stopped, renamed to the lowest free pool-N" \
  'grep -q "omvm-host\" shutdown" "$log" && grep -q "^stop tap-done" "$log" && grep -qx "rename tap-done pool-2" "$log" && ! grep -q "^delete" "$log"'

: >"$log"
{ ws_json tap-done running on-demand; ws_json pool-1 stopped on-demand; ws_json pool-2 stopped on-demand; ws_json pool-3 stopped on-demand; } | jq -s . >"$scratch/list.json"
vm down tap-done 2>/dev/null
check "down deletes instead when the pool is full" 'grep -qx "delete tap-done --yes" "$log" && ! grep -q "^rename" "$log"'

: >"$log"
touch "$scratch/not-ready"
{ ws_json tap-half running on-demand; ws_json pool-1 stopped on-demand; } | jq -s . >"$scratch/list.json"
vm down tap-half 2>/dev/null
rm -f "$scratch/not-ready"
check "down deletes a machine whose setup never finished instead of parking it" 'grep -qx "delete tap-half --yes" "$log" && ! grep -q "^rename" "$log"'

: >"$log"
ws_json tap-spot running spot | jq -s . >"$scratch/list.json"
vm down tap-spot 2>/dev/null
check "down deletes a spot machine" 'grep -qx "delete tap-spot --yes" "$log"'

: >"$log"
{ ws_json pool-2 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm down pool-2 2>/dev/null
check "down of a pool machine deletes it (the pool shrinks)" 'grep -qx "delete pool-2 --yes" "$log" && ! grep -qE "^(rename|stop) " "$log"'

: >"$log"
jq -n '[{name: "tap-old", latest_build: {status: "running", resources: [{type: "aws_instance", agents: [{status: "connected"}]}]}}]' >"$scratch/list.json"
vm down tap-old 2>/dev/null
check "down deletes a machine from an older template (no metadata) without touching it first" \
  '[[ $(grep -vE "^(list|curl) " "$log") == "delete tap-old --yes" ]]'

: >"$log"
echo tap-stuck >"$scratch/rename-fails"
{ ws_json tap-stuck running on-demand; } | jq -s . >"$scratch/list.json"
vm down tap-stuck 2>/dev/null
rm -f "$scratch/rename-fails"
check "down deletes a machine it couldn't rename into the pool" 'grep -qx "delete tap-stuck --yes" "$log"'

: >"$log"
echo "pool-1 tap-other" >"$scratch/rename-race"
{ ws_json pool-1 stopped on-demand disconnected; ws_json pool-2 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-mine --checkout "$src" 2>"$scratch/race.err"
rm -f "$scratch/rename-race"
check "a claim another agent's rename overwrote is lost: up doesn't start it and claims the next" \
  'grep -qx "rename pool-1 tap-mine" "$log" && grep -qx "rename pool-2 tap-mine" "$log" && ! grep -qE "^(start|stop|delete) tap-other" "$log" && grep -q "^start tap-mine" "$log"'

: >"$log"
{ ws_json pool-1 stopped on-demand disconnected; ws_json pool-2 stopped on-demand disconnected; } |
  jq -s '(.[0].latest_build.resources[0].metadata[1].value) = "gate"' >"$scratch/list.json"
vm up tap-nogate --checkout "$src" 2>/dev/null
check "a stopped gate machine named pool-N is never claimed" '! grep -q "^rename pool-1" "$log" && grep -qx "rename pool-2 tap-nogate" "$log"'

: >"$log"
touch "$scratch/start-fails"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-nostart --checkout "$src" 2>/dev/null
rc=$?
rm -f "$scratch/start-fails"
check "a claimed machine that won't start goes back to the pool, and up fails" \
  '[[ $rc != 0 ]] && grep -qx "rename pool-1 tap-nostart" "$log" && grep -qx "rename tap-nostart pool-1" "$log" && ! grep -q "^create " "$log"'

: >"$log"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s '.[0].outdated = true' >"$scratch/list.json"
vm up tap-outdated --checkout "$src" 2>"$scratch/outdated.err"
check "a claimed machine on an older template version is updated to the active one, not just started" \
  'grep -qx "update tap-outdated" "$log" && ! grep -q "^start tap-outdated" "$log" && grep -q "updating pool machine tap-outdated" "$scratch/outdated.err"'
: >"$log"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s '.[0].outdated = false' >"$scratch/list.json"
vm up tap-current --checkout "$src" 2>/dev/null
check "a claimed machine on the active version is only started" 'grep -q "^start tap-current" "$log" && ! grep -q "^update " "$log"'
: >"$log"
touch "$scratch/start-fails"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s '.[0].outdated = true' >"$scratch/list.json"
vm up tap-noupdate --checkout "$src" 2>/dev/null
rc=$?
rm -f "$scratch/start-fails"
check "a claimed machine whose update fails goes back to the pool, and up fails" \
  '[[ $rc != 0 ]] && grep -qx "update tap-noupdate" "$log" && grep -qx "rename tap-noupdate pool-1" "$log" && ! grep -q "^create " "$log"'

: >"$log"
{ ws_json tap-off running on-demand disconnected; ws_json pool-1 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm down tap-off 2>/dev/null
check "down parks a machine whose agent is gone without asking it anything (no ready check, no shutdown)" \
  'grep -qx "rename tap-off pool-2" "$log" && ! grep -q "^ssh " "$log" && ! grep -q "^delete" "$log"'

: >"$log"
ws_json tap-unlisted running on-demand | jq -s . >"$scratch/list.json"
touch "$scratch/list-fails"
vm down tap-unlisted 2>/dev/null
rm -f "$scratch/list-fails"
check "down deletes when the workspaces can't be listed" 'grep -qx "delete tap-unlisted --yes" "$log"'

: >"$log"
{ ws_json my-claimed stopped on-demand none 2026-01-01T00:00:00Z; ws_json my-failed failed on-demand none 2026-01-01T00:00:00Z;
  ws_json tap-live running on-demand connected 2026-01-01T00:00:00Z; ws_json pool-7 stopped on-demand disconnected 2026-01-01T00:00:00Z;
  ws_json pool-8 running on-demand disconnected 2026-01-01T00:00:00Z; } |
  jq -s '[.[] | if (.name | startswith("pool-")) then .latest_build.resources[0].metadata[3].value = "c7i.xlarge" else . end]' >"$scratch/list.json"
vm up tap-new2 --checkout "$src" 2>/dev/null
check "up parks an old failed test machine whatever its name" \
  'grep -q "^stop my-failed" "$log" && grep -qx "rename my-failed pool-1" "$log"'
check "a stopped machine outside the pool (another agent's claim between its rename and its start) is never reclaimed" \
  '! grep -q "my-claimed" "$log"'
check "an old build whose agent is still connected is never reclaimed, nor is a stopped pool machine" \
  '! grep -q "tap-live" "$log" && ! grep -qE "^(stop|delete|rename) pool-7" "$log"'
check "a pool machine left running (old build, agent gone) is stopped and keeps its name" \
  'grep -q "^stop pool-8" "$log" && ! grep -qE "^(rename|delete) pool-8" "$log"'
vm list >/dev/null 2>"$scratch/list.err"
check "list flags a stopped machine outside the pool and says how to put it back" \
  'grep -q "stopped outside the pool: my-claimed.*omarchy-vm down my-claimed" "$scratch/list.err" && ! grep -q "outside the pool: pool-" "$scratch/list.err"'

: >"$log"
touch "$scratch/list-fails-after-rename"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-blind --checkout "$src" 2>/dev/null
rm -f "$scratch/list-fails" "$scratch/list-fails-after-rename"
check "a claim it can't confirm (the server stops listing) is renamed back to its pool name" \
  'grep -qx "rename pool-1 tap-blind" "$log" && grep -qx "rename tap-blind pool-1" "$log" && ! grep -q "^start tap-blind" "$log"'

: >"$log"
{ ws_json tap-gone running on-demand disconnected 2026-01-01T00:00:00Z; ws_json pool-1 stopped on-demand; ws_json pool-2 stopped on-demand; ws_json pool-3 stopped on-demand; } |
  jq -s '[.[] | .latest_build.resources[0].metadata[3].value = (if .name == "tap-gone" then "c7i-flex.xlarge" else "c7i.xlarge" end)]' >"$scratch/list.json"
vm up tap-full --checkout "$src" 2>/dev/null
check "reclaim deletes an abandoned machine when the pool is full" \
  'grep -qx "delete tap-gone --yes" "$log" && ! grep -q "^rename tap-gone" "$log" && grep -q "^create tap-full " "$log"'

: >"$log"
{ ws_json tap-gone running on-demand disconnected 2026-01-01T00:00:00Z; ws_json tap-busy running on-demand disconnected "$now"; ws_json tap-gate running on-demand disconnected 2026-01-01T00:00:00Z; } |
  jq -s '(.[2].latest_build.resources[0].metadata[1].value) = "gate"' >"$scratch/list.json"
vm up tap-new --checkout "$src" 2>/dev/null
check "up parks an abandoned test machine (agent gone, build older than 4 h) before claiming" \
  'grep -q "^stop tap-gone" "$log" && grep -qx "rename tap-gone pool-1" "$log"'
check "a machine whose build is recent, or a gate machine, is never reclaimed" \
  '! grep -q "tap-busy" "$log" && ! grep -q "tap-gate" "$log"'
check "the reclaimed machine is then claimed" 'grep -qx "rename pool-1 tap-new" "$log"'

: >"$log"
touch "$scratch/setup-fails-once"
{ ws_json pool-1 stopped on-demand disconnected; } | jq -s . >"$scratch/list.json"
vm up tap-redo --checkout "$src" 2>/dev/null
check "a claimed machine whose setup doesn't finish is deleted and replaced by a fresh one" \
  'grep -qx "rename pool-1 tap-redo" "$log" && grep -qx "delete tap-redo --yes" "$log" && grep -q "^create tap-redo .*market=on-demand" "$log"'
rm -f "$scratch/list.json"

: >"$log"
vm template push 2>/dev/null
check "template push lets workspaces be renamed (the pool's claim), keeping the template's other settings" \
  'grep "^curl .*-X PATCH .*/api/v2/templates/t-1" "$log" | grep -q "allow_workspace_renames\":true" &&
   grep "^curl .*-X PATCH" "$log" | grep -q "allow_user_autostart\":true" &&
   grep "^curl .*-X PATCH" "$log" | grep -q "max_port_share_level\":\"owner\"" &&
   ! grep "^curl .*-X PATCH" "$log" | grep -qE "\"(id|created_at)\""'
check "the template calls carry the token in curl's config on stdin, not in its arguments, with a time limit" \
  '! grep "^curl " "$log" | grep -q "Session-Token" && grep -q "^curl-config .*Coder-Session-Token: fake" "$log" &&
   [[ $(grep -c "^curl .*--max-time 30 .*/api/v2/templates/t-1" "$log") == 2 ]]'
# fetch keeps the two images used last: prune_images, taken from omvm-host, on a scratch $VM.
prune_dir=$scratch/prune
for i in a b c d e; do mkdir -p "$prune_dir/images/$i"; done
touch -t 202601010101 "$prune_dir/images/a/.used"; touch -t 202601020101 "$prune_dir/images/b/.used"
touch -t 202601030101 "$prune_dir/images/c/.used"
prune() { (VM=$prune_dir; eval "$(sed -n '/^prune_images() {/,/^}/p' "$tool/host/omvm-host")"; prune_images "$prune_dir/images/$1") 2>&1; }
prune_out=$(prune a)
check "fetch keeps the image it uses and the one used before it, and removes the rest ($prune_out)" \
  '[[ $(cd "$prune_dir/images" && ls | tr "\n" " ") == "a c " ]]'
rm -rf "$prune_dir" && mkdir -p "$prune_dir/images/only"
prune_out=$(prune only)
check "with a single image, fetch removes nothing ($prune_out)" '[[ -f $prune_dir/images/only/.used ]]'
check "boot clears the videos earlier runs left (record stop has copied them out)" \
  'sed -n "/^cmd_boot() {/,/^}/p" "$tool/host/omvm-host" | grep -q "rm -rf .*\$VM/videos"'

# --- the merge gate ----------------------------------------------------------------------------------
# omvm-gate runs for real here, in a scratch HOME standing in for the machine, with a fake docker.
mkdir -p "$scratch/vmbin" "$scratch/vmhome"
cat >"$scratch/vmbin/uname" <<'EOF'
#!/usr/bin/env bash
if [[ ${1:-} == -m ]]; then echo "${FAKE_ARCH:-x86_64}"; else /usr/bin/uname "$@"; fi
EOF
cat >"$scratch/vmbin/nproc" <<'EOF'
#!/usr/bin/env bash
echo 4
EOF
cat >"$scratch/vmbin/docker" <<'EOF'
#!/usr/bin/env bash
echo "docker $*" >>"$FAKE_DIR/docker.log"
case $1 in
  info) ;;
  version) echo 28.0.0-fake ;;
  image)
    case $* in
      ls*) echo 4.1GB ;;
      *Labels*) [[ -f $FAKE_DIR/image-label-${!#//:/-} ]] && cat "$FAKE_DIR/image-label-${!#//:/-}" || exit 1 ;;
      *) echo 3000000000 ;;
    esac ;;
  build)
    for a in "$@"; do
      [[ $a == tapestry.dockerfile=* ]] && label=${a#*=}
      [[ ${prev:-} == -t ]] && tag=$a
      prev=$a
    done
    echo "$label" >"$FAKE_DIR/image-label-${tag//:/-}"; echo "built the image" ;;
  run)
    case $* in *omarchy_vm_test*) echo "omarchy-vm: 1 passed, ${FAKE_VMTEST_FAIL:-0} failed"; exit "${FAKE_VMTEST_FAIL:-0}" ;; esac
    while (($#)); do [[ $1 == -v && $2 == *:/out ]] && out=${2%:/out}; shift; done
    echo "== compile plugin + CTest"; echo "fake compile" >"$out/compile.log"
    echo "== CLI scripts"; echo "fake cli"
    [[ ${FAKE_RUN_RC:-0} == 0 ]] || { echo "unresolved symbols: fake"; exit "$FAKE_RUN_RC"; }
    echo "linux checks passed" ;;
  system) echo "TYPE TOTAL"; echo "Images 1"; echo "Containers 0" ;;
esac
EOF
chmod +x "$scratch/vmbin/"*
gate_ws() { # NAME STATUS [AGENT]: a one-workspace list
  jq -n --arg n "$1" --arg s "$2" --arg a "${3:-connected}" '[{name: $n, latest_build: {status: $s, resources: [{agents: [{status: $a}]}]}}]' >"$scratch/list.json"
}
gate() { FAKE_DIR=$scratch OMARCHY_VM_GATE_POLL=0.2 vm gate "$@"; }
gate_forbidden() { ! grep -qE '^(delete|stop) ' "$log"; }  # a gate never ends a machine

for bad in "Bad_Name" "--bogus" "--channel nope" "--type c7i.xlarge;x" "--ref" "a b"; do
  # shellcheck disable=SC2086
  check "gate refuses: $bad" '! gate $bad 2>"$scratch/gate.err" && [[ -s $scratch/gate.err ]]'
done
check "gate refuses a non-numeric CI_JOBS" '! CI_JOBS=lots gate 2>/dev/null'
: >"$log"
check "gate without --up and without a machine says how to create one, and creates nothing" \
  '! gate 2>"$scratch/gate.err" && grep -q "omarchy-vm gate tap-gate --up" "$scratch/gate.err" && ! grep -q "^create " "$log"'
gate_ws tap-gate stopped
check "gate without --up on a stopped machine says how to start it, and starts nothing" \
  '! gate 2>"$scratch/gate.err" && grep -q "stopped" "$scratch/gate.err" && grep -q "omarchy-vm gate tap-gate --up starts it" "$scratch/gate.err" && ! grep -qE "^(start|restart|create) " "$log"'
gate_ws tap-gate running disconnected
check "gate without --up on a machine that lost its instance says so, and restarts nothing" \
  '! gate 2>"$scratch/gate.err" && grep -q "is gone" "$scratch/gate.err" && ! grep -qE "^(start|restart|create) " "$log"'
gate_ws tap-gate running
check "gate on a test machine (no gate purpose) is refused" \
  '! FAKE_READY_RC=3 gate --checkout "$src" 2>"$scratch/gate.err" && grep -q "not a gate machine" "$scratch/gate.err"'
check "gate refuses a directory that isn't a git checkout" '! gate --checkout "$scratch" 2>/dev/null'

# A pass: the machine is up, the checkout has uncommitted and untracked changes.
: >"$log"; rm -f "$scratch/docker.log" "$scratch"/image-label-*
gate_ws tap-gate running
CI_JOBS=3 gate --checkout "$src" --out "$scratch/gate1" >"$scratch/gate1.out" 2>"$scratch/gate1.err"
rc=$?
check "a gate that passes exits 0 and says GATE PASS" '[[ $rc == 0 ]] && grep -q "^GATE PASS" "$scratch/gate1.out"'
check "the summary lists every step with its status and time" \
  'for s in machine sync image plan-docs omarchy-vm-test linux-checks; do grep -qE "^$s +PASS +[0-9]+m[0-9]{2}s" "$scratch/gate1.out" || exit 1; done; grep -qE "^ship +PASS" "$scratch/gate1.out" && grep -qE "^total" "$scratch/gate1.out"'
check "the container's own sections are timed under linux-checks" 'grep -qE "^  compile plugin" "$scratch/gate1.out" && [[ -s $scratch/gate1/substeps.tsv ]]'
check "the transcript, the summary and the container's /out come back" \
  '[[ -s $scratch/gate1/transcript.log && -s $scratch/gate1/summary.txt && $(cat "$scratch/gate1/out/compile.log") == "fake compile" ]]'
check "the image is built natively: no --platform anywhere, the channel as a build argument" \
  '! grep -q -- "--platform" "$scratch/docker.log" "$log" && grep -q "^docker build .*--build-arg OMARCHY_CHANNEL=stable .*-t omarchy-canvas-build:stable" "$scratch/docker.log"'
check "the container gets /src read-only, /out, the compile cache and CI_JOBS" \
  'grep -q "^docker run .*:/src:ro .*:/out .*:/ccache .*-e CI_JOBS=3 .*omarchy-canvas-build:stable bash /src/ci/linux-check-container.sh" "$scratch/docker.log"'
check "the pushed commit holds the untracked file, and the machine checked it out" \
  '[[ -f $scratch/vmhome/gate/src/untracked.txt ]] && git --git-dir="$scratch/vmhome/gate/repo.git" for-each-ref --format="%(refname)" refs/gate/runs | grep -q .'
check "the pushed commit sits on the checkout's HEAD" \
  '[[ $(git --git-dir="$scratch/vmhome/gate/repo.git" rev-parse "$(git --git-dir="$scratch/vmhome/gate/repo.git" for-each-ref --format="%(refname)" refs/gate/runs | head -n 1)^") == "$(git -C "$src" rev-parse HEAD)" ]]'
check "no credentials or tarball: only the omvm-gate script and a git push cross to the machine" '! grep -qE "AWS_|TOKEN|src.tar" "$log"'
check "the gate never stops or deletes a machine" 'gate_forbidden'

# Again: the image is cached, so it is not built twice.
CI_JOBS=3 gate --checkout "$src" --out "$scratch/gate2" >"$scratch/gate2.out" 2>&1
check "the second gate reuses the image (one build in all)" '[[ $(grep -c "^docker build" "$scratch/docker.log") == 1 ]] && grep -qE "^image +PASS .*cached" "$scratch/gate2.out"'
check "--fresh-image rebuilds it with --pull --no-cache" \
  'CI_JOBS=3 gate --checkout "$src" --out "$scratch/gate3" --fresh-image >/dev/null 2>&1; grep -q "^docker build --pull --no-cache" "$scratch/docker.log"'
mkdir -p "$scratch/vmhome/gate/ccache-stable" && touch "$scratch/vmhome/gate/ccache-stable/marker"
check "--clean empties the compile cache first" \
  'CI_JOBS=3 gate --checkout "$src" --out "$scratch/gate4" --clean >/dev/null 2>&1; [[ ! -e $scratch/vmhome/gate/ccache-stable/marker ]]'
check "--channel rc builds and runs the rc image" \
  'gate --checkout "$src" --out "$scratch/gate5" --channel rc >/dev/null 2>&1; grep -q "OMARCHY_CHANNEL=rc" "$scratch/docker.log" && grep -q "omarchy-canvas-build:rc bash /src/ci/linux-check-container.sh" "$scratch/docker.log"'

# --ref names a commit, whatever the working tree holds.
git -C "$src" tag older
echo "second commit" >"$src/second.txt" && git -C "$src" add second.txt && git -C "$src" commit -qm second
check "--ref checks that commit, not the working tree" \
  'gate --checkout "$src" --out "$scratch/gate6" --ref older >/dev/null 2>&1 && [[ ! -e $scratch/vmhome/gate/src/second.txt && ! -e $scratch/vmhome/gate/src/untracked.txt && -e $scratch/vmhome/gate/src/packaging/PKGBUILD ]]'
check "--ref that is no commit is refused" '! gate --checkout "$src" --ref no-such-ref 2>/dev/null'

# A failure: the container fails, the other steps still run, and the exit code and report say so.
FAKE_RUN_RC=1 CI_JOBS=3 gate --checkout "$src" --out "$scratch/gate7" >"$scratch/gate7.out" 2>"$scratch/gate7.err"
rc=$?
check "a failing container fails the gate: exit 1, GATE FAIL, the step marked FAIL, the others still run" \
  '[[ $rc == 1 ]] && grep -q "^GATE FAIL" "$scratch/gate7.err" && grep -qE "^linux-checks +FAIL" "$scratch/gate7.out" && grep -qE "^omarchy-vm-test +PASS" "$scratch/gate7.out" && grep -q "unresolved symbols" "$scratch/gate7/transcript.log"'
check "the run's exit file says 1" '[[ $(cat "$scratch/gate7/exit") == 1 ]]'
check "a failing sealed-test step fails the gate too, and the container checks still run" \
  '! FAKE_VMTEST_FAIL=1 gate --checkout "$src" --out "$scratch/gate8" >"$scratch/gate8.out" 2>&1 && grep -qE "^omarchy-vm-test +FAIL" "$scratch/gate8.out" && grep -qE "^linux-checks +PASS" "$scratch/gate8.out"'
mkdir -p "$src/plan" && echo scratch >"$src/plan/x.md" && git -C "$src" add -f plan/x.md && git -C "$src" commit -qm "plan doc"
check "a tracked plan document fails the gate" '! gate --checkout "$src" --out "$scratch/gate9" >"$scratch/gate9.out" 2>&1 && grep -qE "^plan-docs +FAIL" "$scratch/gate9.out"'
git -C "$src" rm -qf plan/x.md && git -C "$src" commit -qm "no plan doc"
check "an arm64 machine is refused, never emulated" \
  '! FAKE_ARCH=arm64 gate --checkout "$src" --out "$scratch/gate10" >"$scratch/gate10.out" 2>&1 && grep -qE "^machine +FAIL" "$scratch/gate10.out" && ! grep -q -- "--platform" "$scratch/docker.log"'

# --prepare stops after the image.
: >"$scratch/docker.log"; rm -f "$scratch"/image-label-*
check "--prepare builds the image and runs no checks" \
  'gate --checkout "$src" --out "$scratch/gate11" --prepare >"$scratch/gate11.out" 2>&1 && grep -q "^docker build" "$scratch/docker.log" && ! grep -q "^docker run" "$scratch/docker.log" && ! grep -q "^plan-docs" "$scratch/gate11.out"'

# --up is the only way a machine is made or started, on-demand, and the 8-machine cap holds.
: >"$log"; echo '[]' >"$scratch/list.json"
gate --up --checkout "$src" --out "$scratch/gate12" >/dev/null 2>&1
check "--up creates the missing machine on-demand with the gate purpose" \
  'grep -qx "create tap-gate --template omarchy-vm --parameter instance_type=c7i.xlarge --parameter market=on-demand --parameter purpose=gate --yes" "$log"'
check "--up reports the time to bring the machine up in the summary" 'grep -qE "^machine-up" "$scratch/gate12/summary.txt"'
: >"$log"; gate_ws tap-gate stopped
gate --up --checkout "$src" --out "$scratch/gate13" >/dev/null 2>&1
check "--up starts a stopped machine" 'grep -qx "start tap-gate --yes" "$log" && ! grep -q "^create " "$log"'
: >"$log"; gate_ws tap-gate running disconnected
gate --up --checkout "$src" --out "$scratch/gate14" >/dev/null 2>&1
check "--up restarts a machine whose instance is gone" 'grep -qx "restart tap-gate --yes" "$log"'
: >"$log"; echo '[]' >"$scratch/list.json"
gate --up my-gate --type c7i-flex.xlarge --checkout "$src" --out "$scratch/gate15" >/dev/null 2>&1
check "another name and --type are honored" 'grep -q "^create my-gate .*instance_type=c7i-flex.xlarge .*purpose=gate" "$log"'
: >"$log"
jq -n '[range(8) | {name: "tap-\(.)", latest_build: {status: "running", resources: []}}]' >"$scratch/list.json"
check "at the 8-machine cap --up refuses to create one" '! gate --up --checkout "$src" 2>"$scratch/gate.err" && grep -q "8 of 8" "$scratch/gate.err" && ! grep -q "^create " "$log"'
jq -n '[{name: "tap-gate", latest_build: {status: "running", resources: [{agents: [{status: "connected"}]}]}}] + [range(7) | {name: "tap-\(.)", latest_build: {status: "running", resources: []}}]' >"$scratch/list.json"
check "a gate on a machine that is already up runs at the cap" 'gate --checkout "$src" --out "$scratch/gate16" >/dev/null 2>&1'
check "no gate run deleted or stopped a machine" 'gate_forbidden'

check "the template offers the gate purpose, with its own lifetime and no sudo for the coder user" \
  'grep -q "value = \"gate\"" "$tool/template/main.tf" && grep -q "gate_max_hours" "$tool/template/main.tf" && grep -q "sudo = null" "$tool/template/main.tf"'
check "an on-demand test machine persists across a stop: its instance isn't counted by start_count" \
  'grep -q "persistent *= *!local.gate && data.coder_parameter.market.value == \"on-demand\"" "$tool/template/main.tf" &&
   grep -q "count *= *local.persistent ? 1 : data.coder_workspace.me.start_count" "$tool/template/main.tf"'
check "its power follows the workspace through aws_ec2_instance_state" \
  'grep -q "resource \"aws_ec2_instance_state\" \"vm\"" "$tool/template/main.tf" &&
   grep -q "state *= *local.starting ? \"running\" : \"stopped\"" "$tool/template/main.tf"'
check "the agent reads its init script from the current user data on every start (a pooled machine survives a new server address)" \
  'grep -q "ExecStart=/usr/local/sbin/omarchy-vm-agent" "$tool/template/agent.service" && grep -q "latest/user-data" "$tool/template/agent-start" && ! grep -q "ignore_changes.*user_data" "$tool/template/main.tf"'
check "the power state is re-driven after a user-data change (the provider starts the instance when it applies one)" \
  'grep -q "replace_triggered_by *= *\[aws_instance.vm\[0\].user_data_base64\]" "$tool/template/main.tf"'
check "a persistent machine stops, not terminates, when it powers itself off" \
  'grep -q "instance_initiated_shutdown_behavior = local.persistent ? \"stop\"" "$tool/template/main.tf"'
check "tags are set at launch only (a rename changes the workspace name; the server role can only tag at launch)" \
  '[[ $(grep -c "ignore_changes *= *\[.*tags" "$tool/template/main.tf") -ge 2 ]]'
check "the machine reports its purpose and market as metadata, kept while it is stopped (pool code reads them)" \
  'grep -q "key *= *\"purpose\"" "$tool/template/main.tf" && grep -q "key *= *\"market\"" "$tool/template/main.tf" &&
   [[ $(grep -c "count *= *local.persistent ? 1 : data.coder_workspace.me.start_count" "$tool/template/main.tf") -ge 3 ]]'
check "test machines boot the newest available baked image of this stack when there is one" \
  'grep -q "data \"aws_ami_ids\" \"baked\"" "$tool/template/main.tf" &&
   sed -n "/data \"aws_ami_ids\" \"baked\"/,/^}/p" "$tool/template/main.tf" | grep -q "OmarchyVmRole" &&
   sed -n "/data \"aws_ami_ids\" \"baked\"/,/^}/p" "$tool/template/main.tf" | grep -q "values *= *\[\"available\"\]" &&
   grep -q "ami *= *local.ami" "$tool/template/main.tf"'
check "gate machines keep booting stock Ubuntu" \
  'grep -q "ami *= *!local.gate && length(data.aws_ami_ids.baked.ids) > 0" "$tool/template/main.tf"'
check "setup skips apt when the baked image already has the packages" \
  'grep -q "dpkg -s" "$tool/template/setup.sh"'
check "a machine from a baked image clears the baked ready mark only while its setup hasn't run on this instance" \
  'grep -qF "[\"sh\", \"-c\", \"test -e /var/lib/cloud/instance/sem/config_scripts_user || rm -f /var/lib/omarchy-vm/ready\"]" "$tool/template/main.tf" &&
   ! grep -q "cloud-init-per.*omarchy-vm/ready" "$tool/template/main.tf"'
check "linux-check-container.sh keeps working without the gate's variables (both are optional)" \
  'grep -q "\${CCACHE_DIR:-}" "$root/ci/linux-check-container.sh" && grep -q "\${CI_OUT_OWNER:-}" "$root/ci/linux-check-container.sh"'

# --- the two AWS identities (a fake `aws`) --------------------------------------------------------
# The operator user may do only what everyday commands need, and nothing that launches, terminates
# or deletes.
ops=$(jq -r '[.Resources.OperatorPolicy.Properties.PolicyDocument.Statement[].Action] | flatten | sort | join(" ")' "$tool/server/stack.json")
check "the operator policy allows only reads and starting or stopping the server: $ops" \
  '[[ $ops == "cloudformation:DescribeStacks ec2:DescribeInstances ec2:StartInstances ec2:StopInstances servicequotas:GetServiceQuota ssm:GetParameter" ]]'
check "the operator may start and stop only the server instance" \
  '[[ $(jq -r ".Resources.OperatorPolicy.Properties.PolicyDocument.Statement[] | select(.Sid == \"StartAndStopOnlyTheServer\") | .Resource[\"Fn::Sub\"]" "$tool/server/stack.json") == *":instance/\${Server}" ]]'

awslog=$scratch/aws.log
cat >"$bin/aws" <<'EOF'
#!/usr/bin/env bash
printf '%s|%s|%s|%s\n' "${AWS_CONFIG_FILE-unset}" "${AWS_PROFILE-unset}" "${AWS_ACCESS_KEY_ID-unset}" "$*" >>"$FAKE_AWS_LOG"
case $* in
  *describe-stacks*OperatorUser*) echo omarchy-vm-Operator-TEST ;;
  *list-access-keys*) printf 'AKIAOLDKEYONE\tAKIAOLDKEYTWO\n' ;;
  *create-access-key*) printf 'AKIANEWKEY\tnew-secret\n' ;;
  *get-parameter*) echo value ;;
  *create-image*) echo ami-new ;;
  # ami-state: the new image's states, one per poll (notfound: AWS doesn't know it yet); then available.
  *describe-images*--image-ids\ ami-new*)
    st=available
    if [[ -s $FAKE_DIR/ami-state ]]; then
      st=$(head -n 1 "$FAKE_DIR/ami-state") && tail -n +2 "$FAKE_DIR/ami-state" >"$FAKE_DIR/ami-state.tmp" && mv "$FAKE_DIR/ami-state.tmp" "$FAKE_DIR/ami-state"
    fi
    [[ $st != notfound ]] || { echo "An error occurred (InvalidAMIID.NotFound) when calling the DescribeImages operation" >&2; exit 254; }
    echo "$st" ;;
  *describe-images*--image-ids\ ami-old*) echo snap-old ;;
  *describe-images*) echo ami-old ;;
  *delete-snapshot*|*deregister-image*) [[ ! -f $FAKE_DIR/ec2-delete-fails ]] || { echo "An error occurred (InvalidSnapshot.InUse)" >&2; exit 254; } ;;
esac
EOF
chmod +x "$bin/aws"
ovm=$scratch/home/ovm
mkdir -p "$ovm" && printf 'REGION=us-east-2\nSTACK=omarchy-vm\n' >"$ovm/config"
vmaws() {
  PATH=$bin:$PATH HOME=$scratch/home FAKE_AWS_LOG=$awslog FAKE_DIR=$scratch OMARCHY_VM_HOME=$ovm \
    AWS_PROFILE=everyday AWS_ACCESS_KEY_ID=AKIAFROMENV "$tool/omarchy-vm" "$@"
}

: >"$awslog"
check "server down without --profile is refused before any AWS call" '! vmaws server down 2>/dev/null && [[ ! -s $awslog ]]'
check "everyday commands refuse to run without the operator key" '! vmaws server password 2>"$scratch/pw.err" && grep -q rotate-key "$scratch/pw.err"'

vmaws server rotate-key --profile admin 2>/dev/null
check "rotate-key runs as the named admin profile, then tries the new key as the operator" \
  '[[ -s $awslog ]] && ! grep -v "^unset|everyday|AKIAFROMENV|--profile admin --region us-east-2 " "$awslog" | grep -vx "$ovm/aws-operator|unset|unset|--profile omarchy-vm --region us-east-2 sts get-caller-identity" | grep -q .'
check "rotate-key deletes every old key, then makes one" \
  '[[ $(grep -oE "(delete|create)-access-key( --user-name omarchy-vm-Operator-TEST)?( --access-key-id [A-Z]+)?" "$awslog" | tr "\n" ,) == "delete-access-key --user-name omarchy-vm-Operator-TEST --access-key-id AKIAOLDKEYONE,delete-access-key --user-name omarchy-vm-Operator-TEST --access-key-id AKIAOLDKEYTWO,create-access-key --user-name omarchy-vm-Operator-TEST," ]]'
check "the operator key is saved mode 0600" \
  '[[ $(stat -c %a "$ovm/aws-operator" 2>/dev/null || stat -f %Lp "$ovm/aws-operator") == 600 ]] && grep -qx "aws_access_key_id = AKIANEWKEY" "$ovm/aws-operator"'

: >"$awslog"
vmaws server password >/dev/null 2>&1
check "everyday commands run as the operator key and ignore the user's AWS profile and environment" \
  '[[ -s $awslog ]] && ! grep -v "^$ovm/aws-operator|unset|unset|--profile omarchy-vm --region us-east-2 " "$awslog" | grep -q .'

# image bake: admin profile, the coder fake for the machine, one log for both so order shows.
bakelog=$scratch/bake.log
vmbake() {
  PATH=$bin:$PATH HOME=$scratch/home FAKE_LOG=$bakelog FAKE_AWS_LOG=$bakelog FAKE_DIR=$scratch OMARCHY_VM_HOME=$ovm \
    OMARCHY_VM_CODER_URL=https://coder.invalid OMARCHY_VM_CODER_TOKEN=fake OMARCHY_VM_BAKE_POLL_S=0 "$tool/omarchy-vm" "$@"
}
{ ws_json tap-bake running on-demand; ws_json tap-spot running spot; ws_json tap-parked stopped on-demand disconnected; ws_json tap-off running on-demand disconnected; } | jq -s . >"$scratch/list.json"
: >"$bakelog"
check "image bake needs the admin profile" '! vmbake image bake tap-bake 2>&1 | grep -q "^omarchy-vm: baking" && ! grep -q "ec2 " "$bakelog"'
check "image bake refuses a spot machine" '! vmbake image bake tap-spot --profile admin 2>/dev/null && ! grep -q create-image "$bakelog"'
check "image bake refuses a machine whose agent is gone" '! vmbake image bake tap-off --profile admin 2>/dev/null && ! grep -q "ssh tap-off" "$bakelog" && ! grep -q create-image "$bakelog"'
check "image bake refuses a stopped machine" '! vmbake image bake tap-parked --profile admin 2>/dev/null && ! grep -q create-image "$bakelog"'
: >"$bakelog"
vmbake image bake tap-bake --profile admin 2>"$scratch/bake.err"
line() { grep -n -m1 -- "$1" "$bakelog" | cut -d: -f1; }
check "image bake shuts the guest down, clears the run's state, then images the instance as the admin profile" \
  '[[ -n $(line "omvm-host\" shutdown") && -n $(line "/run\"") && -n $(line create-image) ]] &&
   (($(line "omvm-host\" shutdown") < $(line "/run\"") && $(line "/run\"") < $(line create-image))) &&
   grep "create-image" "$bakelog" | grep -q "^unset|unset|unset|--profile admin --region us-east-2 ec2 create-image --instance-id i-1 "'
check "the bake clears run state, timings, the source record and videos, but keeps the images and the cache disk" \
  'prep=$(grep "rm -rf" "$bakelog") && [[ $prep == *v/run* && $prep == *v/state* && $prep == *v/timings.json* && $prep == *v/source.json* && $prep == *v/videos* && $prep != *images* && $prep != *cache.qcow2* ]]'
check "the image and its snapshots carry the stack's tag and the base role" \
  'grep create-image "$bakelog" | grep -q "ResourceType=image,Tags=\[{Key=TapestryOmarchyVm,Value=omarchy-vm},{Key=OmarchyVmRole,Value=base}\]" &&
   grep create-image "$bakelog" | grep -q "ResourceType=snapshot,Tags=\[{Key=TapestryOmarchyVm,Value=omarchy-vm},{Key=OmarchyVmRole,Value=base}\]"'
check "older baked images and their snapshots go only after the new one is available" \
  '[[ -n $(line "image-ids ami-new") && -n $(line "deregister-image --image-id ami-old") && -n $(line "delete-snapshot --snapshot-id snap-old") ]] &&
   (($(line "image-ids ami-new") < $(line "deregister-image --image-id ami-old"))) &&
   ! grep -q "deregister-image --image-id ami-new" "$bakelog"'
check "the bake says the source machine's guest is off and what to do with it" \
  'grep -q "omarchy-vm down tap-bake" "$scratch/bake.err" && grep -q "lifetime timer" "$scratch/bake.err"'
check "the bake removes only available older images (another bake's pending image stays)" \
  'grep "describe-images --owners self" "$bakelog" | grep -q "Name=state,Values=available"'
: >"$bakelog"
printf "notfound\nNone\npending\n" >"$scratch/ami-state"
check "the bake waits through AWS not knowing the new image yet, then pending, then available" \
  'vmbake image bake tap-bake --profile admin 2>/dev/null && [[ $(grep -c "image-ids ami-new --query Images\[0\].State" "$bakelog") == 4 ]] &&
   grep -q "deregister-image --image-id ami-old" "$bakelog"'
: >"$bakelog"
echo failed >"$scratch/ami-state"
check "a failed image stops the bake before anything older is removed" \
  '! vmbake image bake tap-bake --profile admin 2>/dev/null && ! grep -q deregister-image "$bakelog"'
rm -f "$scratch/ami-state"

: >"$awslog"
vmaws server down --profile admin >/dev/null 2>&1
check "server down removes the stack's baked images and their snapshots" \
  'grep -q "deregister-image --image-id ami-old" "$awslog" && grep -q "delete-snapshot --snapshot-id snap-old" "$awslog"'
printf 'REGION=us-east-2\nSTACK=omarchy-vm\n' >"$ovm/config" && : >"$awslog" && touch "$scratch/ec2-delete-fails"
vmaws server down --profile admin >/dev/null 2>&1
rm -f "$scratch/ec2-delete-fails"
check "a baked image or snapshot that won't delete doesn't stop server down" 'grep -q "cloudformation delete-stack" "$awslog"'

echo "omarchy-vm: $passed passed, $failed failed"
((failed == 0))
