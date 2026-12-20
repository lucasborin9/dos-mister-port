#!/usr/bin/env bash
# Regenerate patches/ndsrecomp-mister.patch from the live ndsrecomp tree:
# every change under runner/src (new files included) on top of the pinned
# commit plus the recomp's own ndsrecomp-local.patch.
# Run inside WSL after changing ndsrecomp sources.
set -euo pipefail

PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${DOS_SRC:-$HOME/dos-mister/src}"
LIVE="$SRC/ndsrecomp"
LOCAL="$SRC/cdos-nintendods-recomp/patches/ndsrecomp-local.patch"
OUT="$PORT/patches/ndsrecomp-mister.patch"
BASE="e4a7f419"
WT="$(mktemp -d)"
trap 'git -C "$LIVE" worktree remove --force "$WT" >/dev/null 2>&1 || rm -rf "$WT"' EXIT

git -C "$LIVE" worktree add -q --detach "$WT" "$BASE"
git -C "$WT" apply "$LOCAL"
git -C "$WT" -c user.name=regen -c user.email=regen@localhost add -A
git -C "$WT" -c user.name=regen -c user.email=regen@localhost commit -qm base

# Changed and new files under runner/src, and runner/CMakeLists.txt, in the live tree.
mapfile -t files < <(git -C "$LIVE" status --porcelain --untracked-files=all -- runner/src runner/CMakeLists.txt |
                     awk '{print $NF}')
for f in "${files[@]}"; do
  mkdir -p "$WT/$(dirname "$f")"
  cp "$LIVE/$f" "$WT/$f"
done
git -C "$WT" add -A
git -C "$WT" diff --cached > "$OUT"

echo "[regen] $(grep -c '^diff --git' "$OUT") file(s) -> $OUT"
grep '^diff --git' "$OUT" | sed 's/^diff --git a\//  /; s/ b\/.*//'

# Self-check: the new patch applies to base + local patch.
git -C "$WT" reset -q --hard HEAD
git -C "$WT" apply --check "$OUT" && echo "[regen] applies cleanly to base + local patch"
