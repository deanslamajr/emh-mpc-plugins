#!/usr/bin/env python3
"""Check the phase in the SEND lines of a swlt.log (Log On) against the clock that it must follow.

  tempo  The phase follows the song position. For each PLAY .. STOP segment, the song position of a send is
         ppq = ppq at PLAY + (f - f at PLAY) / 44100 x BPM / 60, folded into the loop when --loop is given. The phase
         must be frac(ppq / beats + offset). A seek while stopped shows as a PLAY line with another ppq, so it is
         covered. A jump while playing that the tool does not know (a seek, a loop that --loop does not describe, a
         change of tempo) shows as sends off the prediction, and the first one is printed.
  free   The phase moves on with the frame counter at one rate. The tool fits ph = ph0 + hz x f / 44100 to the
         unwrapped phase of the window and gives the rate, the largest residual, and how the value moved: the largest
         step between two sends of the destination and the longest gap between them. With --hz it also compares the
         fitted rate with the expected one.

The value v is not checked here: the offline tests check the wave. Use --from/--to (real time, as analyze_swlt.py) to
pick a window with one setting. A free window that holds a RESET line or a PARAM line of Rate, Sync or Phase fails at
once, with the times of those lines: the fit assumes one rate, so such a window is a test error, not a result.

Usage: tools/check_phase.py tempo <swlt.log> --bpm 95 --beats 8 [--offset DEG] [--loop START:END] [--tol CYCLES]
       tools/check_phase.py free  <swlt.log> [--hz 0.24] [--tol CYCLES]
       common options: [--dest N] [--from RT] [--to RT]
Exit status: 0 when every checked send is within the tolerance (and the rate, with --hz), 1 otherwise.
"""
import argparse
import math
import os
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze_swlt  # noqa: E402

SR = 44100.0


def load(path):
    """SEND lines (with rt, d, f, ph, v) and PLAY/STOP lines (with f, ppq and rt), in file order."""
    sends = analyze_swlt.values(analyze_swlt.load_swlt(path))   # one line per value (lanes write one per channel)
    marks, hb = [], []
    with open(path, errors="replace") as fh:
        for line in fh:
            if line.startswith("RESET ") or (line.startswith("PARAM ") and line.split()[2].split("=")[0] in
                                              ("rate", "sync", "phase")):
                d = analyze_swlt.parse_kv(line)
                marks.append({"kind": "SET", "t": float(d["t"]), "f": None, "ppq": None, "what": line.split()[-1]
                              if line.startswith("PARAM ") else "reset"})
            elif line.startswith(("PLAY ", "STOP ")):
                d = analyze_swlt.parse_kv(line)
                marks.append({"kind": line[:4], "t": float(d["t"]), "f": int(d["f"]), "ppq": float(d["ppq"])})
            elif line.startswith("HB "):
                d = analyze_swlt.parse_kv(line)
                hb.append(float(d["rt"]) - float(d["t"]))
    off = statistics.median(hb)
    for m in marks:
        m["rt"] = m["t"] + off
    return sends, marks


def wrap(x):
    """x folded into -0.5 .. 0.5 (a phase difference in cycles)."""
    return x - math.floor(x + 0.5)


def check_tempo(sends, marks, a):
    lo, hi = None, None
    if a.loop:
        lo, hi = (float(x) for x in a.loop.split(":"))
    segs = []
    cur = None
    for m in marks:
        if m["kind"] == "PLAY":
            cur = {"f0": m["f"], "p0": m["ppq"], "rt0": m["rt"], "f1": None}
            segs.append(cur)
        elif m["kind"] == "STOP" and cur:
            cur["f1"] = m["f"]
            cur = None
    ok, checked, outside = True, 0, 0
    sec_per_cycle = a.beats * 60.0 / a.bpm
    for k, s in enumerate(segs):
        sel = [x for x in sends if x["f"] >= s["f0"] and (s["f1"] is None or x["f"] < s["f1"])]
        if not sel:
            continue
        errs, first_bad = [], None
        for x in sel:
            ppq = s["p0"] + (x["f"] - s["f0"]) / SR * a.bpm / 60.0
            if lo is not None and ppq >= hi:
                ppq = lo + math.fmod(ppq - lo, hi - lo)
            pred = (ppq / a.beats + a.offset / 360.0) % 1.0
            e = wrap(x["ph"] - pred)
            errs.append(abs(e))
            if abs(e) > a.tol and first_bad is None:
                first_bad = (x, ppq, e)
        checked += len(sel)
        worst = max(errs)
        seg_ok = first_bad is None
        ok &= seg_ok
        end = "end of log" if s["f1"] is None else f"{(s['f1'] - s['f0']) / SR:.1f} s"
        print(f"segment {k + 1}: PLAY at rt {s['rt0']:.3f}, ppq {s['p0']:.4f}, {end}, {len(sel)} sends: "
              f"largest error {worst:.6f} cycle ({worst * sec_per_cycle * 1000:.2f} ms) "
              f"{'within' if seg_ok else 'OVER'} {a.tol} cycle")
        if first_bad:
            x, ppq, e = first_bad
            print(f"  first send off the prediction: rt {x['rt']:.3f}, song position {ppq:.4f} beats, ph {x['ph']:.6f}, "
                  f"error {e:+.6f} cycle ({sum(1 for v in errs if v > a.tol)} sends over)")
    inside = {x["f"] for s in segs for x in sends if x["f"] >= s["f0"] and (s["f1"] is None or x["f"] < s["f1"])}
    outside = sum(1 for x in sends if x["f"] not in inside)
    if not segs:
        print("no PLAY line in the window: nothing to check")
        return False
    print(f"checked {checked} sends in {len(segs)} segments; {outside} sends while stopped are not checked")
    return ok and checked > 0


def check_free(sends, marks, a):
    sets = [m for m in marks if m["kind"] == "SET" and sends[0]["rt"] <= m["rt"] <= sends[-1]["rt"]]
    if sets:
        print(f"{len(sets)} changes of Rate, Sync, Phase or Reset inside the window, the first at rt {sets[0]['rt']:.3f} "
              f"({sets[0]['what']}), the last at rt {sets[-1]['rt']:.3f} ({sets[-1]['what']}): pick a window after them")
        return False
    if len(sends) < 3:
        print("fewer than 3 sends in the window")
        return False
    # unwrap the phase: consecutive sends are much less than half a cycle apart at the rates this check is for
    ph, base, prev = [], 0.0, sends[0]["ph"]
    for x in sends:
        d = x["ph"] - prev
        if d < -0.5:
            base += 1.0
        elif d > 0.5:
            base -= 1.0
        prev = x["ph"]
        ph.append(base + x["ph"])
    f = [(x["f"] - sends[0]["f"]) / SR for x in sends]
    n = len(f)
    mf, mp = sum(f) / n, sum(ph) / n
    sxx = sum((t - mf) ** 2 for t in f)
    hz = sum((t - mf) * (p - mp) for t, p in zip(f, ph)) / sxx if sxx > 0 else 0.0
    ph0 = mp - hz * mf
    res = [abs(p - (ph0 + hz * t)) for t, p in zip(f, ph)]
    span = f[-1]
    cycles = abs(hz) * span
    steps = [abs(b["v"] - a_["v"]) for a_, b in zip(sends, sends[1:])]
    gaps = [(b["f"] - a_["f"]) / SR for a_, b in zip(sends, sends[1:])]
    fmt = sends[0]["fmt"]
    print(f"{n} sends ({fmt}) over {span:.1f} s, {cycles:.3f} cycles: fitted rate {hz:.6g} Hz "
          f"(a cycle of {1 / hz if hz else float('inf'):.4g} s), largest residual {max(res):.2e} cycle")
    print(f"  value steps between sends: largest {max(steps)}, median {statistics.median(steps)}; "
          f"longest gap {max(gaps):.3f} s, median {statistics.median(gaps):.3f} s")
    ok = max(res) <= a.tol
    if a.hz is not None:
        rel = abs(hz - a.hz) / a.hz
        rate_ok = rel <= a.rate_tol
        print(f"  expected {a.hz:.6g} Hz: off by {rel * 100:.3f} % ({'within' if rate_ok else 'OVER'} "
              f"{a.rate_tol * 100:.3f} %)")
        ok &= rate_ok
    print(f"  residual {'within' if max(res) <= a.tol else 'OVER'} {a.tol} cycle")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["tempo", "free"])
    ap.add_argument("swlt")
    ap.add_argument("--dest", type=int, default=1)
    ap.add_argument("--from", dest="t0", type=float)
    ap.add_argument("--to", dest="t1", type=float)
    ap.add_argument("--tol", type=float, default=0.001, help="the largest phase error, in cycles (default 0.001)")
    ap.add_argument("--bpm", type=float)
    ap.add_argument("--beats", type=float, help="tempo: the cycle length in beats (Rate 1/8 = 8 beats)")
    ap.add_argument("--offset", type=float, default=0.0, help="tempo: the Phase knob in degrees")
    ap.add_argument("--loop", help="tempo: the loop as START:END in beats (a 2-bar loop from the start in 4/4: 0:8)")
    ap.add_argument("--hz", type=float, help="free: the expected rate")
    ap.add_argument("--rate-tol", type=float, default=0.005, help="free: the largest relative rate error (default 0.5 %%)")
    a = ap.parse_args()
    sends, marks = load(a.swlt)
    sends = [s for s in sends if s["d"] == a.dest]
    if a.t0 is not None:
        sends = [s for s in sends if s["rt"] >= a.t0]
        marks = [m for m in marks if m["rt"] >= a.t0]
    if a.t1 is not None:
        sends = [s for s in sends if s["rt"] <= a.t1]
        marks = [m for m in marks if m["rt"] <= a.t1]
    if not sends:
        sys.exit("no SEND lines of that destination in the window")
    if a.mode == "tempo":
        if a.bpm is None or a.beats is None:
            ap.error("tempo needs --bpm and --beats")
        ok = check_tempo(sends, marks, a)
    else:
        ok = check_free(sends, marks, a)
    print("RESULT: " + ("pass" if ok else "fail"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
