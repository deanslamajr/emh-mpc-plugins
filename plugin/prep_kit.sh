#!/usr/bin/env bash
# Make build/kit: a copy of the Open MPC porting kit's tools/ and wrapper/. The kit checkout itself is not changed.
# MPC_VST points at it (default: ../mpc-vst-plugins next to this repo). Patches in plugin/kit-patches/*.patch, if any,
# are applied to the copy. Tested against kit commit 346b8682: the build stops at another commit, or with local changes
# in the kit's tools/ or wrapper/, because the patches and the checks were made for that one. To try another kit on
# purpose, set KIT_ANY=1, then run the offline tests and the device check before a release.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MPC_VST="${MPC_VST:-$(cd "$ROOT/.." && pwd)/mpc-vst-plugins}"
KIT_TESTED=346b8682
if [ "${KIT_ANY:-0}" != 1 ]; then
  at="$(git -C "$MPC_VST" rev-parse --short=8 HEAD 2>/dev/null || echo none)"
  [ "$at" = "$KIT_TESTED" ] || { echo "prep_kit: the kit at $MPC_VST is at $at, tested is $KIT_TESTED (KIT_ANY=1 to try it)" >&2; exit 1; }
  [ -z "$(git -C "$MPC_VST" status --porcelain -- tools wrapper)" ] || { echo "prep_kit: the kit has local changes in tools/ or wrapper/ (KIT_ANY=1 to try them)" >&2; exit 1; }
fi
K="$ROOT/build/kit"
rm -rf "$K"; mkdir -p "$K"
rsync -a --exclude '__pycache__' "$MPC_VST/tools" "$MPC_VST/wrapper" "$K/"
shopt -s nullglob
for p in "$ROOT"/plugin/kit-patches/*.patch; do (cd "$K" && patch -s -p0 < "$p"); done
echo "$K"
