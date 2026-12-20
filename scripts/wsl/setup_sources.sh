#!/usr/bin/env bash
# Clone the upstream sources into ~/dos-mister/src at the commits the recomp
# pins, and apply the recomp's local patch to ndsrecomp.
# Run inside WSL (Ubuntu). Safe to re-run.
set -euo pipefail

SRC="${DOS_SRC:-$HOME/dos-mister/src}"
mkdir -p "$SRC"
cd "$SRC"

clone() { # repo dir [commit]
  local repo="$1" dir="$2" commit="${3:-}"
  if [[ ! -d "$dir/.git" ]]; then
    git clone -q "https://github.com/$repo.git" "$dir"
  fi
  if [[ -n "$commit" ]]; then
    git -C "$dir" checkout -q "$commit"
  fi
  echo "[src] $dir @ $(git -C "$dir" rev-parse --short HEAD)"
}

# Upstream recomp: tracked at its default branch for now (pin when we fork it).
clone Neguchads/cdos-nintendods-recomp cdos-nintendods-recomp
# Pinned by the recomp (README.en.md, tools/rbs.py).
clone RetroPortingToolKit/ndsrecomp ndsrecomp e4a7f419
git -C ndsrecomp submodule update --init --recursive  # arm-recomp-core, freebios
# Dear ImGui v1.92.9b, which the recomp expects in runner/third_party/imgui (README.en.md).
if [[ ! -f ndsrecomp/runner/third_party/imgui/imgui.cpp ]]; then
  git clone -q --depth 1 --branch v1.92.9b https://github.com/ocornut/imgui.git ndsrecomp/runner/third_party/imgui
fi
clone RetroPortingToolKit/recomp-ui recomp-ui f3f99a96
# Reference for the MiSTer framebuffer core, wrapper and audio path.
clone kimchiman52/3s-mister-arm 3s-mister-arm

PATCH="$SRC/cdos-nintendods-recomp/patches/ndsrecomp-local.patch"
if git -C ndsrecomp apply --reverse --check "$PATCH" 2>/dev/null; then
  echo "[src] ndsrecomp-local.patch already applied"
else
  git -C ndsrecomp apply "$PATCH"
  echo "[src] ndsrecomp-local.patch applied"
fi

# Our own fixes on top (Linux/GCC 15 build, later armhf/MiSTer changes).
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OURS="$PORT/patches/ndsrecomp-mister.patch"
if git -C ndsrecomp apply --reverse --check "$OURS" 2>/dev/null; then
  echo "[src] ndsrecomp-mister.patch already applied"
else
  git -C ndsrecomp apply "$OURS"
  echo "[src] ndsrecomp-mister.patch applied"
fi
