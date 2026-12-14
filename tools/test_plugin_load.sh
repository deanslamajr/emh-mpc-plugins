#!/usr/bin/env bash
# Offline: does a BUILT plugin load the way MPC loads it? (run by plugin/<name>/build.sh test, after a build)
#   tools/test_plugin_load.sh plugin/<name>/build/aarch64/<plugin>.so
# 1. tools/check_static_tls.py: the file has no initial-exec TLS (DF_STATIC_TLS or R_AARCH64_TLS_TPREL64).
# 2. tools/dlopen_test.c on linux/arm64: threads run, then dlopen, VSTPluginMain, the reads of opcodes 7 and 8 from a
#    thread named "MPC 3 Main" and from another thread, effClose.
# Control first: tools/tls_control.c (32 KB of initial-exec TLS, the defect of 2026-12-01) must fail both checks.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$1" ] || { echo "no file $1: run build first" >&2; exit 1; }
SO="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
case "$SO" in "$ROOT"/*) REL="${SO#"$ROOT"/}" ;; *) echo "$1 is not inside $ROOT" >&2; exit 2 ;; esac
OUT="$ROOT/build/tlsctl"; rm -rf "$OUT"; mkdir -p "$OUT"
docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -v "$OUT":/out -w /tmp gcc:12-bookworm bash -euc "
  gcc -O1 -Wall -Wextra -std=gnu11 /b/tools/dlopen_test.c -ldl -lpthread -o dl
  gcc -O1 -shared -fPIC /b/tools/tls_control.c -o /out/control.so
  if ./dl /out/control.so > ctl.out 2>&1; then echo 'FAIL control: the 32 KB initial-exec TLS .so loaded, so the dlopen test cannot see the defect'; exit 1; fi
  grep -q 'cannot allocate memory in static TLS block' ctl.out || { echo 'FAIL control: dlopen failed for another reason:'; cat ctl.out; exit 1; }
  echo 'ok   control: dlopen_test fails the 32 KB initial-exec TLS .so (cannot allocate memory in static TLS block)'
  cp dl /out/"
if python3 "$ROOT/tools/check_static_tls.py" "$OUT/control.so" > /dev/null; then
  echo "FAIL control: check_static_tls.py passed the 32 KB initial-exec TLS .so"; exit 1
fi
echo "ok   control: check_static_tls.py fails the 32 KB initial-exec TLS .so"
rc=0   # both checks of the plugin run, also when the first fails
python3 "$ROOT/tools/check_static_tls.py" "$SO" || rc=1
docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -w /tmp gcc:12-bookworm /b/build/tlsctl/dl "/b/$REL" || rc=1
exit $rc
