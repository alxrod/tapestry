#!/usr/bin/env bash
# Validate and render the agent plan: architecture, critical-path flows, register.
set -euo pipefail
cd "$(dirname "$0")"
skills="${RSTACK_SKILLS:-$HOME/git/rstack/plugins/rstack/skills}"
out=../out/agent; mkdir -p "$out"
for spec in arch flow-typing flow-route; do
  python3 "$skills/system-diagram/scripts/system_diagram.py" build "$spec.json" --out-mmd "$out/$spec.mmd" --out-html "$out/$spec.html"
done
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --out "$out/register.html"
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --summary
