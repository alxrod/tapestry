#!/usr/bin/env bash
# Validate and render the AUR package plan into plan/out/package (gitignored).
set -euo pipefail
cd "$(dirname "$0")"
skills="${RSTACK_SKILLS:-$HOME/git/rstack/plugins/rstack/skills}"
out=../out/package; mkdir -p "$out"
for spec in arch flow-install flow-glasses flow-pair; do
  python3 "$skills/system-diagram/scripts/system_diagram.py" build "$spec.json" --out-mmd "$out/$spec.mmd" --out-html "$out/$spec.html" >/dev/null
done
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --out "$out/register.html" >/dev/null
python3 "$skills/state-requirements/scripts/render_register.py" register.json --arch arch.json --summary
