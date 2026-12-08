#!/usr/bin/env bash
# In the guest: the clipboard and primary selection, every offered type with its bytes' sha256,
# so two dumps compare byte for byte.
for sel in clipboard primary; do
  flag=(); [[ $sel == primary ]] && flag=(--primary)
  types=$(wl-paste "${flag[@]}" --list-types 2>/dev/null)
  echo "== $sel"
  while IFS= read -r t; do
    [[ -n $t ]] || continue
    printf '%s %s\n' "$(timeout 3 wl-paste "${flag[@]}" --no-newline --type "$t" 2>/dev/null | sha256sum | cut -c1-16)" "$t"
  done <<<"$types"
done
