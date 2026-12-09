#!/usr/bin/env bash
# agent-setup.sh: make the demo VM's agent ready, so the omnibar's Ask row starts it with no
# first-run prompts. Run it in the guest's desktop session (tests/demo/demo-vm run NAME
# agent-setup.sh). Safe to run again. AGENT.md explains the choices.
#
#   agent-setup.sh [--provider codex|claude] [--t3-version V]
#
# 1. T3 Code's `t3` (the self-contained Linux build of the pinned version, checked against the
#    release's SHA256SUMS) in ~/.local/bin.
# 2. The provider's CLI that T3 runs the thread on (Omarchy's own installer). Signing it in is
#    the owner's step (AGENT.md): nothing here copies or creates a credential.
# 3. t3-agent as Omarchy's default agent: Omarchy's agent list is a closed one, so a launcher
#    named after one of its entries (DEMO_AGENT_ID, default mcode) runs t3-agent, and
#    ~/.config/omarchy/defaults/agent names it.
# 4. ~/Work/nyc-trip trusted, onboarding marked done, for both providers; its AGENTS.md holds
#    the pinned links (reference, not a list to open) and the stop-before-confirm rule.
# 5. The skills folders, then `tapestry refresh`, which links tapestry's skills into them.
# 6. deskpilot installed at tapestry's pin and its plugin loaded; hypruse (AUR), `hypruse doctor`.
# 7. Omarchy's idle off (stay-awake), so the screen doesn't lock or screensave mid-recording.
# 8. The demo browser prewarmed (DEMO_PREWARM=0 skips it, to test a cold start).
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
provider=${DEMO_PROVIDER:-codex} t3_version=${T3_VERSION:-0.1.13}
agent_id=${DEMO_AGENT_ID:-mcode}
while (($#)); do
  case $1 in
    --provider) provider=$2; shift 2 ;;
    --t3-version) t3_version=$2; shift 2 ;;
    *) echo "agent-setup.sh: unknown option $1" >&2; exit 2 ;;
  esac
done
[[ $provider == codex || $provider == claude ]] || { echo "agent-setup.sh: --provider codex|claude" >&2; exit 2; }
trip=$HOME/Work/nyc-trip
bin=$HOME/.local/bin
mkdir -p "$bin" "$trip"
say() { echo "agent-setup: $*"; }
sudo_() { if sudo -n true 2>/dev/null; then sudo "$@"; else printf '%s\n' "${GUEST_PASSWORD:-omarchy}" | sudo -S -p '' "$@"; fi; }

# 1. t3
arch=$(uname -m)
case $arch in x86_64) key=linux-x64 ;; aarch64) key=linux-arm64 ;; *) echo "no t3 build for $arch" >&2; exit 1 ;; esac
t3dir=$HOME/.local/share/t3/$t3_version
if [[ ! -x $t3dir/t3 ]]; then
  base=https://github.com/pingdotgg/t3code/releases/download/v$t3_version
  archive=t3-$t3_version-$key.tar.gz
  tmp=$(mktemp -d)
  curl -fsSL -o "$tmp/$archive" "$base/$archive"
  curl -fsSL "$base/SHA256SUMS" | grep " \*\?$archive\$" | sed 's/ \*/  /' | (cd "$tmp" && sha256sum -c --quiet)
  mkdir -p "$t3dir"
  # The archive holds one folder, t3-VERSION-KEY/, with the t3 executable and its files.
  tar -xzf "$tmp/$archive" -C "$t3dir" --strip-components=1
  rm -rf "$tmp"
fi
ln -sfn "$t3dir/t3" "$bin/t3"
say "t3 $("$bin/t3" --version 2>/dev/null | tail -n 1)"

# 2. The provider's CLI.
case $provider in
  codex) pcmd=codex ;;
  claude) pcmd=claude ;;
esac
if ! command -v "$pcmd" >/dev/null; then
  omarchy-install-ai-cli "$provider" >/tmp/agent-setup-install.log 2>&1 ||
    { tail -n 20 /tmp/agent-setup-install.log >&2; echo "agent-setup: couldn't install $pcmd" >&2; exit 1; }
fi
say "$pcmd $("$pcmd" --version 2>/dev/null | head -n 1)"

# 3. The default agent: a launcher under an id omarchy-agent knows, running t3-agent.
install -m 0755 "$here/t3-agent" "$bin/t3-agent"
cat >"$bin/$agent_id" <<EOF
#!/usr/bin/env bash
# Written by tapestry's tests/demo/agent-setup.sh: Omarchy's default agent "$agent_id" runs the demo's
# T3 Code agent. omarchy-agent passes the prompt after "--".
[[ \${1:-} == -- ]] && shift
exec "$bin/t3-agent" --provider $provider "\$@"
EOF
chmod 0755 "$bin/$agent_id"
mkdir -p "$HOME/.config/omarchy/defaults"
printf '%s\n' "$agent_id" >"$HOME/.config/omarchy/defaults/agent"
printf '%s\n' "$provider" >"$HOME/.config/omarchy/defaults/demo-t3-provider"
omarchy-agent --check || { echo "agent-setup: omarchy-agent --check refuses the default agent" >&2; exit 1; }
say "default agent: $(omarchy-default-agent) -> $bin/$agent_id -> t3-agent ($provider)"

# 4. Trust and onboarding, so no first-run screens appear.
mkdir -p "$HOME/.codex"
touch "$HOME/.codex/config.toml"
if ! grep -qF "[projects.\"$trip\"]" "$HOME/.codex/config.toml"; then
  printf '\n[projects."%s"]\ntrust_level = "trusted"\n' "$trip" >>"$HOME/.codex/config.toml"
fi
claude_json=$HOME/.claude.json
[[ -s $claude_json ]] || echo '{}' >"$claude_json"
jq --arg p "$trip" '.hasCompletedOnboarding = true
  | .projects[$p] = ((.projects[$p] // {}) + {hasTrustDialogAccepted: true, hasCompletedProjectOnboarding: true})' \
  "$claude_json" >"$claude_json.tmp" && mv "$claude_json.tmp" "$claude_json"
say "trusted $trip (codex, claude)"

# 4b. The trip folder's AGENTS.md, which Codex (and Claude Code, as CLAUDE.md) reads at the start
# of a thread there: the pinned search links from sites.env, as reference links that carry the
# route, date and party size (the tapestry skills, not these notes, say how to open pages and what
# to show the user), and the stop-before-confirm rule (GUARD.md).
# shellcheck source=tests/demo/sites.env
. "$here/sites.env"
{
  echo "# New Year's in New York: notes for the agent"
  echo
  echo "These pinned searches are reference links that carry the route, date and party size. Use"
  echo "one when you need that page rather than filling in a site's own search form; don't open all"
  echo "of them. How to open pages and what to show the user is in the tapestry skills."
  echo
  for id in "${SITES[@]}"; do
    url_var=SITE_${id}_URL cl_var=SITE_${id}_CLUSTER note_var=SITE_${id}_NOTE
    note=${!note_var:-}
    printf -- '- %s (%s): %s%s\n' "$id" "${!cl_var}" "${!url_var}" "${note:+ ($note)}"
  done
  echo
  sed -n '/^## Text for the agent/,/^## Check/p' "$here/GUARD.md" | sed '1d;$d' | sed 's/^> \{0,1\}//'
} >"$trip/AGENTS.md"
ln -sf AGENTS.md "$trip/CLAUDE.md"
say "wrote $trip/AGENTS.md (pinned links, stop before confirm)"

# 5. Skills: tapestry links its skills into each agent folder that exists.
mkdir -p "$HOME/.claude/skills" "$HOME/.codex/skills" "$HOME/.agents/skills"
tapestry refresh >/tmp/agent-setup-refresh.log 2>&1 || { cat /tmp/agent-setup-refresh.log >&2; exit 1; }
for d in "$HOME/.claude/skills" "$HOME/.codex/skills" "$HOME/.agents/skills"; do
  say "skills in $d: $(find "$d" -maxdepth 1 -mindepth 1 -printf '%f ' 2>/dev/null)"
done
[[ -e $HOME/.claude/skills/tapestry-agent || -e $HOME/.agents/skills/tapestry-agent ]] ||
  { echo "agent-setup: tapestry-agent isn't linked (tapestry status says why)" >&2; exit 1; }

# 6. deskpilot (what `tapestry agent click|type` installs on first use) and hypruse.
sudo_ pacman -S --needed --noconfirm uv git gcc make pkgconf >/tmp/agent-setup-pacman.log 2>&1 ||
  { tail -n 20 /tmp/agent-setup-pacman.log >&2; exit 1; }
pin=$(sed -n 's/^DESKPILOT_PIN=//p' "$(command -v tapestry)")
if ! grep -qsF "$pin" "$(uv tool dir)/deskpilot/uv-receipt.toml"; then
  uv tool install --force "deskpilot @ git+https://github.com/alxrod/deskpilot@$pin" >/tmp/agent-setup-deskpilot.log 2>&1 ||
    { tail -n 20 /tmp/agent-setup-deskpilot.log >&2; exit 1; }
fi
dp=$(uv tool dir --bin)/deskpilot
if [[ $(hyprctl -- deskpilot status 2>&1) == "unknown request" ]]; then
  "$dp" plugin load >/tmp/agent-setup-deskpilot-load.log 2>&1 || { tail -n 20 /tmp/agent-setup-deskpilot-load.log >&2; exit 1; }
fi
say "deskpilot $pin: $(hyprctl -- deskpilot status 2>&1 | head -c 120)"
# hypruse comes from the AUR (`hypruse`), which tapestry's skill and these scripts read pages with.
if ! command -v hypruse >/dev/null; then
  printf '%s\n' "${GUEST_PASSWORD:-omarchy}" | yay -S --needed --noconfirm --sudoflags -S hypruse >/tmp/agent-setup-hypruse-install.log 2>&1 ||
    say "couldn't install hypruse from the AUR: $(tail -n 3 /tmp/agent-setup-hypruse-install.log | tr '\n' ' ')"
fi
if command -v hypruse >/dev/null; then
  hypruse doctor >/tmp/agent-setup-hypruse.log 2>&1 || true
  say "hypruse doctor: $(tail -n 3 /tmp/agent-setup-hypruse.log | tr '\n' ' ')"
else
  say "hypruse isn't installed (preflight and the guard read pages with it)"
fi
# 8. The demo browser's profile warm (DEMO_PREWARM=0 skips it): its first window after a fresh
# start comes slowly, and t3-agent prewarms again before each prompt.
bash "$here/browser.sh" prewarm 2>&1 | sed 's/^/agent-setup: /' || true

# 7. No idle lock or screen-off during rehearsals and the recording (this session only).
# Omarchy 4.6's idle (lock and screensaver) is the shell's idle service; stay-awake turns it off.
omarchy-toggle-idle stay-awake >/dev/null 2>&1 || true
pkill -x hypridle 2>/dev/null || true
say "idle: $(omarchy-toggle-idle status 2>/dev/null || echo '?') (no lock screen or screensaver while recording)"
say "done. Sign the provider in before the demo (AGENT.md): $pcmd login"
