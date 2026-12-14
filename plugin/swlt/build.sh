#!/usr/bin/env bash
# Build Super Wavetable LFO Turbo for the MPC Live III (Gen2, aarch64) with a copy of the porting kit
# (plugin/prep_kit.sh -> build/kit).
#   plugin/swlt/build.sh         device build -> build/aarch64/super_wavetable_lfo_turbo.so + build/skin/
#   plugin/swlt/build.sh test    offline tests, after a build:
#                                1. the engine core (core/test.sh linux): macOS, Linux arm64 and x86-64
#                                2. the kit's host test with ASan and UBSan, Linux arm64 and x86-64
#                                3. sim_test (a stand-in host, a stand-in for MPC's main thread and a stand-in
#                                   libasound), ASan and UBSan, Linux arm64. Its golden SEND list must equal
#                                   sim_golden.txt (written from 0.4.3); this run's list is build/sim/sim_golden.txt.
#                                   Every sim build has SWLT_SIM_TICK_GATE: the display tick never sees part of a
#                                   burst of names, so the log's wake=names check does not depend on timing.
#                                   Then the fail controls of its page cases (0.5.6): a build without the wake by a
#                                   read must fail P2 and P3b, one without the wake by a set of Trace or Reset P1.
#                                   0.5.7: every destination with D1's Quantize must fail Q1. 0.5.8: a note-off
#                                   that clears nothing must fail T2 (FIRST NOTE). 0.5.9: Level that does nothing
#                                   must fail M2 and M3, Spread that does nothing M4
#                                4. tools/analyze_swlt.py on synthetic logs and on the log that sim_test wrote, and
#                                   its 0.5 model (--model) on sim_model.log, with fail controls
#                                5. tools/check_phase.py and tools/analyze_audio.py (with macrec.c) on synthetic logs
#                                6. test_params.py: the parameter names and flags (param_names.py), params.lock,
#                                   and the built skin's labels and Q-Links; tools/check_subpages.py: the built
#                                   skin's sub-page keys (Route, Dest 1 to 4, LFO and TRIG); tools/check_version.py: the version
#                                7. tools/test_plugin_load.sh: the built .so loads as MPC loads it (no static TLS, and
#                                   dlopen with threads running), linux/arm64
#                                8. tools/test_demo_gen.py: the EMH demo generator, when its base project is there
#                                   ($DEMO_BASE or the path in the test); without it the step says "skipped".
#                                   A tree without tools/test_demo_gen.py skips the step too
#                                9. tools/chrun.sh --selftest: the SEND tally of the chapter check, on a synthetic log
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd ../.. && pwd)"
K="$("$ROOT/plugin/prep_kit.sh")"
case "${1:-build}" in
  build) "$K/tools/build_port.sh" vst.json aarch64 ;;
  test)
    [ -f build/params.h ] || { echo "run build first (it makes build/params.h)" >&2; exit 1; }
    for f in vst.json params.json; do   # a stale params.h tests the old configuration (it happened once with the probe)
      [ build/params.h -nt "$f" ] || { echo "build/params.h is older than $f: run build first" >&2; exit 1; }
    done
    "$ROOT/core/test.sh" linux
    S="-fsanitize=address,undefined -fno-sanitize-recover=undefined -g -O1 -std=gnu11"
    I="-I/b/plugin/swlt/build -I/b/build/kit/wrapper -I/b/core"
    SRC="/b/plugin/swlt/engine.c /b/core/lfo_core.c /b/build/kit/wrapper/vst2_wrap.c"
    for plat in linux/arm64 linux/amd64; do
      echo "== kit host test, ASan+UBSan, $plat"
      docker run --rm --platform $plat -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
        gcc $S $I $SRC /b/build/kit/tools/host_test.c -lm -lpthread -ldl -o ht
        ./ht > ht.out 2>&1 || true
        grep -E \"^(FAIL|warn)\" ht.out || true
        tail -1 ht.out
        grep -q \"^PASSED\" ht.out"
    done
    echo "== sim_test with a stand-in libasound, ASan+UBSan, linux/arm64"
    OUT="$ROOT/build/sim"; rm -rf "$OUT"; mkdir -p "$OUT"
    docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -v "$OUT":/out -w /tmp -e ASAN_OPTIONS=detect_leaks=0 \
      -e SWLT_GOLDEN=/b/plugin/swlt/sim_golden.txt gcc:12-bookworm bash -euc "
      mkdir fake && gcc -shared -fPIC -O1 /b/plugin/swlt/fake_asound.c -o fake/libasound.so.2
      gcc $S $I -DSWLT_SIM_TICK_GATE /b/plugin/swlt/sim_test.c $SRC -lm -lpthread -ldl -o sim
      rc=0; LD_LIBRARY_PATH=/tmp/fake ./sim || rc=\$?; cp /tmp/swlt.log /tmp/sim_golden.txt /tmp/sim_model.log /out/; exit \$rc"
    echo "== sim_test's page cases, fail controls: without the read wake P2 and P3b must fail, without the write wake P1"
    nf=0
    for c in "SWLT_NO_READ_WAKE P2 P3b" "SWLT_NO_WRITE_WAKE P1"; do
      def="${c%% *}"; want="${c#* }"; out="$OUT/control_$def.out"
      if docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
        mkdir fake && gcc -shared -fPIC -O1 /b/plugin/swlt/fake_asound.c -o fake/libasound.so.2
        gcc $S -D$def $I -DSWLT_SIM_TICK_GATE /b/plugin/swlt/sim_test.c $SRC -lm -lpthread -ldl -o sim
        LD_LIBRARY_PATH=/tmp/fake ./sim page" > "$out" 2>&1; then
        echo "FAIL the control $def passes"; exit 1
      fi
      grep "^FAIL" "$out" | cut -c1-200 | sed "s/^/     $def: /"
      for w in $want; do
        grep -qE "^FAIL page $w[ :]" "$out" || { echo "FAIL the control $def does not fail $w"; tail -5 "$out"; exit 1; }
      done
      if grep "^FAIL" "$out" | grep -vqE "^FAIL page (${want// /|})[ :]"; then echo "FAIL the control $def fails another case"; exit 1; fi
      nf=$((nf + 1))
    done
    echo "ok   expected failures: $nf of 2 controls (no read wake: P2 and P3b fail; no write wake: P1 fails), no other case fails"
    echo "== sim_test's 0.5.7 Quantize cases, fail control: if every destination reads destination 1's Quantize, Q1 must fail"
    out="$OUT/control_SWLT_QUANT_D1_ALL.out"
    if docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
      mkdir fake && gcc -shared -fPIC -O1 /b/plugin/swlt/fake_asound.c -o fake/libasound.so.2
      gcc $S -DSWLT_QUANT_D1_ALL $I -DSWLT_SIM_TICK_GATE /b/plugin/swlt/sim_test.c $SRC -lm -lpthread -ldl -o sim
      LD_LIBRARY_PATH=/tmp/fake ./sim quant" > "$out" 2>&1; then
      echo "FAIL the control SWLT_QUANT_D1_ALL passes"; exit 1
    fi
    grep "^FAIL" "$out" | cut -c1-200 | sed "s/^/     SWLT_QUANT_D1_ALL: /"
    grep -qE "^FAIL quant Q1 " "$out" || { echo "FAIL the control SWLT_QUANT_D1_ALL does not fail Q1"; tail -5 "$out"; exit 1; }
    if grep "^FAIL" "$out" | grep -vqE "^FAIL quant Q1 "; then echo "FAIL the control SWLT_QUANT_D1_ALL fails another case"; exit 1; fi
    echo "ok   expected failure: the control SWLT_QUANT_D1_ALL fails quant Q1 only"
    echo "== sim_test's 0.5.8 TRIG cases, fail control: if a note-off clears nothing, FIRST NOTE (T2) must fail"
    out="$OUT/control_SWLT_NO_NOTE_OFF.out"
    if docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
      mkdir fake && gcc -shared -fPIC -O1 /b/plugin/swlt/fake_asound.c -o fake/libasound.so.2
      gcc $S -DSWLT_NO_NOTE_OFF $I -DSWLT_SIM_TICK_GATE /b/plugin/swlt/sim_test.c $SRC -lm -lpthread -ldl -o sim
      LD_LIBRARY_PATH=/tmp/fake ./sim trig" > "$out" 2>&1; then
      echo "FAIL the control SWLT_NO_NOTE_OFF passes"; exit 1
    fi
    grep "^FAIL" "$out" | cut -c1-200 | sed "s/^/     SWLT_NO_NOTE_OFF: /"
    grep -qE "^FAIL trig T2 " "$out" || { echo "FAIL the control SWLT_NO_NOTE_OFF does not fail T2"; tail -5 "$out"; exit 1; }
    if grep "^FAIL" "$out" | grep -vqE "^FAIL trig T2 "; then echo "FAIL the control SWLT_NO_NOTE_OFF fails another case"; exit 1; fi
    echo "ok   expected failure: the control SWLT_NO_NOTE_OFF fails trig T2 only"
    echo "== sim_test's 0.5.9 MASTER cases, fail controls: Level that does nothing must fail M2 and M3, Spread that does nothing M4"
    for c in "SWLT_LEVEL_OFF M2 M3" "SWLT_NO_SPREAD M4"; do
      def="${c%% *}"; want="${c#* }"; out="$OUT/control_$def.out"
      if docker run --rm --platform linux/arm64 -v "$ROOT":/b:ro -w /tmp -e ASAN_OPTIONS=detect_leaks=0 gcc:12-bookworm bash -euc "
        mkdir fake && gcc -shared -fPIC -O1 /b/plugin/swlt/fake_asound.c -o fake/libasound.so.2
        gcc $S -D$def $I -DSWLT_SIM_TICK_GATE /b/plugin/swlt/sim_test.c $SRC -lm -lpthread -ldl -o sim
        LD_LIBRARY_PATH=/tmp/fake ./sim master" > "$out" 2>&1; then
        echo "FAIL the control $def passes"; exit 1
      fi
      grep "^FAIL" "$out" | cut -c1-200 | sed "s/^/     $def: /"
      for w in $want; do
        grep -qE "^FAIL master $w " "$out" || { echo "FAIL the control $def does not fail $w"; tail -5 "$out"; exit 1; }
      done
      if grep "^FAIL" "$out" | grep -vqE "^FAIL master (${want// /|}) "; then echo "FAIL the control $def fails another case"; exit 1; fi
    done
    echo "ok   expected failures: SWLT_LEVEL_OFF fails master M2 and M3 only, SWLT_NO_SPREAD master M4 only"
    echo "== tools/analyze_swlt.py: synthetic logs, then the simulation's real swlt.log"
    python3 "$ROOT/tools/test_analyze_swlt.py"
    python3 -c "
import sys; sys.path.insert(0, '$ROOT/tools'); import analyze_swlt as a
s = a.load_swlt('$OUT/swlt.log'); m = [x for e in s for x in a.expand(e)]
assert s and all(len(x) == 3 for x in m), 'no sends parsed'
print(f'ok   the real log parses: {len(s)} sends, {len(m)} expected messages')"
    echo "== tools/analyze_swlt.py --model on sim_model.log: a second model of the 0.5 chain, and its fail controls"
    M="--bpm 120 --model rate=x2,phase=30,dphase=90,morph=30,pos=40,curve=50,min=20,max=80"
    A="$ROOT/tools/analyze_swlt.py $OUT/sim_model.log"
    python3 $A --dest 1 $M,mode=scale | tail -1
    python3 $A --dest 2 $M,mode=clip | tail -1
    for c in "--dest 1 $M,mode=clip" "--dest 2 $M,mode=clip,curve=25" "--dest 1 ${M/x2/x1},mode=scale"; do
      if python3 $A $c > /dev/null; then echo "FAIL the model control passes: $c"; exit 1; fi
    done
    echo "ok   the model's controls fail: D1 as CLIP, D2 with Curve +25, D1 at Rate x1"
    echo "== tools/check_phase.py: synthetic logs"
    python3 "$ROOT/tools/test_check_phase.py"
    echo "== tools/analyze_audio.py and macrec.c: synthetic recordings"
    python3 "$ROOT/tools/test_analyze_audio.py"
    echo "== test_params.py: the parameter names and flags, params.lock, the built skin"
    python3 test_params.py
    echo "== tools/check_subpages.py: the sub-page keys of the built skin (4 row keys on Route, a ROUTE key on each Dest, 5 page keys on each LFO sub-page)"
    python3 "$ROOT/tools/check_subpages.py" --selftest --keys 37 "build/skin/EMH - VST - Super Wavetable LFO Turbo/Plugin Skins/TUI.json"
    python3 "$ROOT/tools/check_version.py" .   # vst.json version = engine.c VERSION = version.xml
    echo "== the built .so loads as MPC loads it: no static TLS, dlopen with threads running (2026-12-01), linux/arm64"
    "$ROOT/tools/test_plugin_load.sh" build/aarch64/super_wavetable_lfo_turbo.so
    echo "== tools/test_demo_gen.py: the demo generator (lanes only, indexes 0 .. 598)"
    if [ ! -f "$ROOT/tools/test_demo_gen.py" ]; then   # a tree without the demo generator (the public repository)
      echo "skipped: no demo generator in this tree"
    else
      DB="${DEMO_BASE:-$(python3 -c "import sys; sys.path.insert(0, '$ROOT/tools'); import test_demo_gen as t; print(t.DEFAULT_BASE)")}"
      if [ -f "$DB" ]; then
        python3 "$ROOT/tools/test_demo_gen.py" "$DB" > "$ROOT/build/test_demo_gen.out" 2>&1 || { tail -20 "$ROOT/build/test_demo_gen.out"; exit 1; }
        grep -E "^Checks:" "$ROOT/build/test_demo_gen.out"
      else
        echo "skipped: no base project at $DB (set DEMO_BASE)"
      fi
    fi
    echo "== tools/chrun.sh --selftest: the chapter check's SEND tally reads only the log bytes of its run"
    zsh "$ROOT/tools/chrun.sh" --selftest ;;
  *) echo "usage: $0 [build|test]" >&2; exit 2 ;;
esac
