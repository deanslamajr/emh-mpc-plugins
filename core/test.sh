#!/usr/bin/env bash
# Offline tests for the LFO engine.
#   core/test.sh          on this machine (cc with ASan and UBSan)
#   core/test.sh linux    also in Linux containers, arm64 (the device's architecture) and x86-64, with ASan and UBSan
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd .. && pwd)"
S="-fsanitize=address,undefined -fno-sanitize-recover=undefined -g -O1 -std=gnu11 -Wall -Wextra -Werror"
OUT="$ROOT/build/core"
mkdir -p "$OUT"
echo "== core tests, $(uname -s) $(uname -m), ASan+UBSan"
cc $S lfo_core.c test_core.c -lm -lpthread -o "$OUT/test_core"
"$OUT/test_core"
if [ "${1:-}" = linux ]; then
  for plat in linux/arm64 linux/amd64; do
    echo "== core tests, $plat, ASan+UBSan"
    docker run --rm --platform $plat -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
      gcc $S /b/core/lfo_core.c /b/core/test_core.c -lm -lpthread -o t && ./t | tail -1"
  done
fi
