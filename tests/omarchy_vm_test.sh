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
  templates) [[ $2 == versions ]] && echo '[{"TemplateVersion":{"name":"tmpl-000000000000"},"active":true}]' ;;
  list) if [[ -f $FAKE_DIR/list.json ]]; then cat "$FAKE_DIR/list.json"; else echo '[]'; fi ;;
  ssh)
    case $* in
      # The gate machine: its readiness check, then everything else runs for real in a scratch HOME
      # with a fake docker and an x86_64 uname first on PATH.
      *'/etc/omarchy-vm/purpose'*) exit "${FAKE_READY_RC:-0}" ;;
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
esac
EOF
printf '#!/usr/bin/env bash\nexit 0\n' >"$bin/curl"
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
    OMARCHY_VM_CODER_URL=https://coder.invalid OMARCHY_VM_CODER_TOKEN=fake "$tool/omarchy-vm" "$@"
}

check "bad workspace names are refused" '! vm up Bad_Name 2>/dev/null'
vm up tap-test --channel stable --on-demand --checkout "$src" 2>"$scratch/up.err"
check "up creates the workspace with the chosen size and pricing, for a test (coder prompts for it otherwise)" \
  'grep -q "^create tap-test --template omarchy-vm --parameter instance_type=c7i-flex.xlarge --parameter market=on-demand --parameter purpose=test --yes" "$log"'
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
esac
EOF
chmod +x "$bin/aws"
ovm=$scratch/home/ovm
mkdir -p "$ovm" && printf 'REGION=us-east-2\nSTACK=omarchy-vm\n' >"$ovm/config"
vmaws() {
  PATH=$bin:$PATH HOME=$scratch/home FAKE_AWS_LOG=$awslog OMARCHY_VM_HOME=$ovm \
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

echo "omarchy-vm: $passed passed, $failed failed"
((failed == 0))
