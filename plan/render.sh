#!/usr/bin/env bash
# Validate and render the architecture diagram and requirements register.
set -euo pipefail
cd "$(dirname "$0")"
skills="${RSTACK_SKILLS:-$HOME/git/rstack/plugins/rstack/skills}"
mkdir -p out
python3 "$skills/system-diagram/scripts/system_diagram.py" build arch.json --out-mmd out/arch.mmd --out-html out/arch.html
python3 "$skills/system-diagram/scripts/system_diagram.py" build flow-pick.json --out-mmd out/flow-pick.mmd --out-html out/flow-pick.html
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --out out/register.html
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --summary
