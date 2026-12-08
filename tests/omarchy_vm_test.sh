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
for f in "$tool/omarchy-vm" "$tool/host/omvm-host" "$tool/server/bootstrap.sh" "$tool/template/setup.sh"; do
  check "bash -n ${f#"$root/"}" 'bash -n "$f"'
done
if command -v shellcheck >/dev/null; then
  check "shellcheck" 'shellcheck "$tool/omarchy-vm" "$tool/host/omvm-host" "$tool/server/bootstrap.sh" "$tool/template/setup.sh"'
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
  ssh)
    case $* in
      *'cat > "$HOME/vm/source.json"'*) cat >"$FAKE_DIR/source.json" ;;
      *'cat "$HOME/vm/source.json"'*) cat "$FAKE_DIR/source.json" ;;
      *'cat > "$HOME/bin/omvm-host"'*) cat >"$FAKE_DIR/omvm-host" ;;
      *omvm-host*install*) cat >"$FAKE_DIR/src.tar.gz" ;;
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
mkdir -p "$src/packaging" && echo "pkgver=1" >"$src/packaging/PKGBUILD"
git -C "$src" add -A && git -C "$src" commit -qm base
echo "new file, not yet added" >"$src/untracked.txt"

vm() {
  PATH=$bin:$PATH HOME=$scratch/home FAKE_LOG=$log FAKE_DIR=$scratch OMARCHY_VM_HOME=$scratch/home/omvm \
    OMARCHY_VM_CODER_URL=https://coder.invalid OMARCHY_VM_CODER_TOKEN=fake "$tool/omarchy-vm" "$@"
}

check "bad workspace names are refused" '! vm up Bad_Name 2>/dev/null'
vm up tap-test --channel stable --on-demand --checkout "$src" 2>"$scratch/up.err"
check "up creates the workspace with the chosen size and pricing" \
  'grep -q "^create tap-test --template omarchy-vm --parameter instance_type=c7i-flex.xlarge --parameter market=on-demand --yes" "$log"'
check "up copies omvm-host to the machine" 'cmp -s "$scratch/omvm-host" "$tool/host/omvm-host"'
check "up fetches the chosen channel, then boots, then installs" \
  '[[ $(grep -oE "omvm-host\" (fetch stable|boot|install)" "$log" | tr "\n" ,) == "omvm-host\" fetch stable,omvm-host\" boot,omvm-host\" install," ]]'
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

: >"$log"
vm down tap-test 2>/dev/null
check "down deletes the workspace" 'grep -qx "delete tap-test --yes" "$log"'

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
