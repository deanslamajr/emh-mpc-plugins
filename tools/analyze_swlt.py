#!/usr/bin/env python3
"""Compare what Super Wavetable LFO Turbo sent (its swlt.log, Log On) with what an observer received.

Each SEND line becomes the MIDI messages that it must produce:
  7b    Bn cc v
  14b   Bn cc msb, Bn cc+32 lsb
  NRPN  Bn 63 nrpn_msb, Bn 62 nrpn_lsb, Bn 06 msb, Bn 26 lsb
  PB    En lsb msb
The Mac messages inside the time window of the SEND lines are then aligned with them in order (difflib). A Mac
message with no match is "extra" (MPC adds some: CC 64 = 0 at Stop, CC 7, CC 120 and 123). An expected message that
never arrives is "missing". Times: the log's monotonic t is mapped to real time with its HB lines (rt=). The Mac and
the device clocks differ (about 72 ms in round 2), so the delays are relative.

Observers: --mac, a log from tools/maclog (a track's output on USB MIDI); --probe, an lfoprobe.log whose In port
gets a track's output (RX lines; the probe's HB lines map its times); --host, an lfoprobe.log of a probe on a plugin
track that a MIDI track sends to (HOST lines: what MPC hands a plugin on its track, the path to an internal synth).
Each observer is compared on its own.

With several destinations (the d= field of 0.1.1), the report also counts each destination. With the channel matrix
(0.4.0, the lane= field), one value of a destination goes to each of its lanes' channels: one SEND line per channel, all
with the same f=. Each line is compared as it is; values() keeps one line per value for the tools that look at the
values (check_phase.py, analyze_audio.py), and the report counts the value changes and the lines of each lane. When messages are missing,
the alignment runs again with the MIDI channel ignored: if that one matches, the route changed the channel (a track's
output channel, for example), and the values themselves arrived. The report also gives the most messages that the
plugin sent in one second, against what a DIN MIDI cable carries.

The 0.5 model (--model, stage 1): the log of 0.4.4 has TRIG lines (a trigger: its source, Trigger Mode, sync, the song
position and the new cycle start) and JUMP lines (a jump while playing, a locate while stopped), and each SEND line has
the destination's own phase (dph=) and Position (pos=). With --model the tool checks one destination's SEND lines in
TEMPO sync against a model of its chain: the song position of each send (from the PLAY and JUMP lines and the frame
counter at --bpm), the cycle start of the last TRIG line, a cycle of --beats beats, the destination's Rate ratio,
Phase and own Phase (its phase must be within --tol cycles of dph=), then the value at that dph: the Basic table at
Position (morph + own Position), Depth and Center, Curve, Min and Max with CLIP or SCALE (within one step of v=).
The stop (0.4.5): while stopped the song position stands where play stopped (the PLAY or JUMP anchor moved on by the
frames up to the STOP line), or where a locate while stopped (JUMP play=0) put it, whatever ppq the host reports (MPC
reports 0). Sends while stopped are checked at that standing position, so a RESET at a stop is in the model. Sends
in FREE sync (a PARAM sync=1 line until sync=0), and while stopped before the first STOP or locate, are left out. The
model covers Trigger Mode Free and Retrig; Hold, One-shot and Half, Quantize and Freeze are not in it.

Usage: tools/analyze_swlt.py <swlt.log> [--mac maclog.txt] [--probe lfoprobe.log] [--host lfoprobe.log]
                             [--from RT] [--to RT] [--dest N]
       tools/analyze_swlt.py <swlt.log> --model rate=x2,phase=0,dphase=90,pos=50,curve=50,min=20,max=80,mode=scale
                             --dest N --bpm 120 [--beats 1] [--tol 0.01]
Exit status: 0 when no expected message is missing and the order holds for every observer (and with --model, every
send of the destination is within the model's tolerance), 1 otherwise.
"""
import argparse
import difflib
import math
import re
import statistics
import sys

KV = re.compile(r"(\w+)=(\S+)")


def parse_kv(line):
    return dict(KV.findall(line))


def load_swlt(path):
    sends, hb = [], []
    with open(path, errors="replace") as f:
        for line in f:
            if line.startswith("SEND "):
                d = parse_kv(line)
                n = d["nrpn"].split("/")
                sends.append({"t": float(d["t"]), "fmt": d["fmt"], "ch": int(d["ch"]), "cc": int(d["cc"]),
                              "nmsb": int(n[0]), "nlsb": int(n[1]), "v": int(d["v"]),
                              "d": int(d.get("d", 1)), "f": int(d.get("f", 0)), "out": float(d.get("out", "nan")),
                              "ph": float(d.get("ph", "nan")), "lsb": int(d["lsb"]) if "lsb" in d else None,
                              "lane": d.get("lane", "-")})
            elif line.startswith("HB "):
                d = parse_kv(line)
                hb.append(float(d["rt"]) - float(d["t"]))
    if not hb:
        sys.exit("no HB lines in the log: cannot map its times to real time")
    off = statistics.median(hb)
    for s in sends:
        s["rt"] = s["t"] + off
    return sends


SR = 44100.0
RATIOS = {"x1/4": (1, 4), "x1/3": (1, 3), "x1/2": (1, 2), "x2/3": (2, 3), "x1": (1, 1), "x3/2": (3, 2), "x2": (2, 1),
          "x3": (3, 1), "x4": (4, 1)}
MODEL_KEYS = {"rate": "x1", "phase": 0.0, "dphase": 0.0, "morph": 0.0, "pos": 0.0, "depth": 100.0, "center": 50.0,
              "curve": 0.0, "min": 0.0, "max": 100.0, "mode": "clip"}


def basic(phase, pos):
    """The Basic table (sine, triangle, saw, square) read as core/lfo_core.c lfo_read() does: linear within a frame of
    2048 samples, and between the two frames around Position."""
    shapes = (lambda x: math.sin(2 * math.pi * x),
              lambda x: 4 * x if x < 0.25 else 2 - 4 * x if x < 0.75 else 4 * x - 4,
              lambda x: 2 * x if x < 0.5 else 2 * x - 2,
              lambda x: 1.0 if x < 0.5 else -1.0)
    L = 2048

    def frame(k, ph):
        x = ph * L
        i0 = int(x)
        fr = x - i0
        if i0 >= L:
            i0, fr = 0, 0.0
        i1 = 0 if i0 + 1 == L else i0 + 1
        a, b = shapes[k](i0 / L), shapes[k](i1 / L)
        return a + (b - a) * fr

    phase -= math.floor(phase)
    m = min(max(pos, 0.0), 1.0) * 3
    k0 = min(int(m), 3)
    fm = m - k0
    a = frame(k0, phase)
    return a if fm <= 0 or k0 + 1 > 3 else a + (frame(k0 + 1, phase) - a) * fm


def dest_value(phase, pos, depth=100.0, center=50.0, curve=0.0, mn=0.0, mx=100.0, mode="clip", wave=basic):
    """A destination's value 0 .. 1 (0.5 stage 1): the table at its phase and Position, Depth and Center, Curve (the law
    of the Curves table, k = 8 x Curve / 100), then Min and Max: CLIP clamps, SCALE maps 0 .. 1 into them. Min above
    Max: the lower is the floor in both modes."""
    v = min(max(center / 100 + 0.5 * depth / 100 * wave(phase, pos), 0.0), 1.0)
    k = 8 * curve / 100
    if k:
        v = math.expm1(k * v) / math.expm1(k)
    lo, hi = sorted((mn / 100, mx / 100))
    return lo + v * (hi - lo) if mode == "scale" else min(max(v, lo), hi)


def rounded(v, fmt):
    """The value that the format sends for v (lround of the engine): 7-bit 0 .. 127, else 0 .. 16383."""
    return int(math.floor(v * (127 if fmt == "7b" else 16383) + 0.5))


def check_model(path, dest, bpm, beats, settings, tol=0.01, out=print):
    """The SEND lines of destination `dest` against the model (see the top). Returns (checked, phase misses, value
    misses, skipped), each miss a (send, want) pair."""
    st = dict(MODEL_KEYS)
    st.update(settings)
    p, q = RATIOS[st["rate"]]
    events, seen = [], set()                    # the marks and the destination's sends, in file order
    with open(path, errors="replace") as fh:
        for line in fh:
            kind = line[:5].strip()
            if kind in ("PLAY", "STOP", "JUMP", "TRIG"):
                d = parse_kv(line)
                e = {"kind": kind, "f": int(d["f"]), "ppq": float(d["ppq"])}
                if kind == "JUMP":
                    e["play"] = int(d["play"])
                if kind == "TRIG":
                    e.update({"sync": d["sync"], "start": float(d["start"])})
                events.append(e)
            elif line.startswith("PARAM ") and re.search(r" sync=\d", line):
                events.append({"kind": "SYNC", "value": int(parse_kv(line)["sync"])})
            elif kind == "SEND":
                d = parse_kv(line)
                key = (int(d.get("d", 1)), int(d["f"]))
                if key[0] != dest or key in seen or "dph" not in d:
                    continue                    # lanes: one line per channel of one value; keep the first
                seen.add(key)
                events.append({"kind": "SEND", "f": key[1], "fmt": d["fmt"], "v": int(d["v"]), "dph": float(d["dph"]),
                               "pos": float(d["pos"])})
    playing, free, anchor, start, stand = False, False, None, 0.0, None
    checked, ph_bad, v_bad, skipped = 0, [], [], 0
    for e in events:
        k = e["kind"]
        if k == "PLAY" or (k == "JUMP" and e["play"]):
            playing, anchor = True, (e["f"], e["ppq"])
        elif k == "STOP":                       # the standing position: where play stopped
            if playing and anchor is not None:
                stand = anchor[1] + (e["f"] - anchor[0]) / SR * bpm / 60.0
            playing = False
        elif k == "JUMP":                       # a locate while stopped: the position stands where it moved to
            playing, stand = False, e["ppq"]
        elif k == "SYNC":
            free = e["value"] == 1
        elif k == "TRIG":
            if e["sync"] == "tempo":
                start = e["start"]
        else:
            if free or (playing and anchor is None) or (not playing and stand is None):
                skipped += 1
                continue
            ppq = anchor[1] + (e["f"] - anchor[0]) / SR * bpm / 60.0 if playing else stand
            ph = ((ppq - start) / beats * p / q + (st["phase"] + st["dphase"]) / 360.0) % 1.0
            dd = abs(ph - e["dph"]) % 1.0
            checked += 1
            if min(dd, 1 - dd) > tol:
                ph_bad.append((e, ph))
            pos = min(max(st["morph"] / 100 + st["pos"] / 100, 0.0), 1.0)
            want = rounded(dest_value(e["dph"], pos, st["depth"], st["center"], st["curve"], st["min"], st["max"],
                                      st["mode"]), e["fmt"])
            if abs(want - e["v"]) > 1:
                v_bad.append((e, want))
    out(f"model of d{dest} ({', '.join(f'{k}={v}' for k, v in st.items())}), {bpm} BPM, a cycle of {beats} beats: "
        f"{checked} sends checked, {len(ph_bad)} off the phase by more than {tol} cycle, {len(v_bad)} off the value by "
        f"more than one step, {skipped} left out (FREE sync, or stopped before the first STOP)")
    for e, want in ph_bad[:5]:
        out(f"  phase off at f={e['f']}: dph {e['dph']:.6f}, model {want:.6f}")
    for e, want in v_bad[:5]:
        out(f"  value off at f={e['f']}: v {e['v']}, model {want}")
    return checked, ph_bad, v_bad, skipped


def values(sends):
    """One SEND line per value change: the first line of each (destination, frame). With lanes (0.4.0) a destination
    writes one line per channel for one value, all with the same f=; without lanes this keeps every line."""
    seen, out = set(), []
    for s in sends:
        if (s["d"], s["f"]) not in seen:
            seen.add((s["d"], s["f"]))
            out.append(s)
    return out


def expand(s):
    st = 0xB0 | (s["ch"] - 1)
    v = s["v"]
    if s["fmt"] == "7b":
        return [(st, s["cc"], v)]
    if s["fmt"] == "14b":
        return [(st, s["cc"], v >> 7), (st, s["cc"] + 32 if s.get("lsb") is None else s["lsb"], v & 127)]
    if s["fmt"] == "NRPN":
        return [(st, 99, s["nmsb"]), (st, 98, s["nlsb"]), (st, 6, v >> 7), (st, 38, v & 127)]
    if s["fmt"] == "PB":
        return [(0xE0 | (s["ch"] - 1), v & 127, v >> 7)]
    raise ValueError("unknown format " + s["fmt"])


def load_mac(path):
    out = []
    with open(path, errors="replace") as f:
        for line in f:
            if not line.startswith("MAC "):
                continue
            d = parse_kv(line)
            parts = line.split()
            # the bytes are the hex fields after len=
            i = next(k for k, p in enumerate(parts) if p.startswith("len="))
            b = tuple(int(x, 16) for x in parts[i + 1:])
            if len(b) == 3:
                out.append((float(d["rt"]), b))
    return out


def load_probe(path):
    """RX lines of an lfoprobe.log as MIDI bytes, with real times from its HB lines."""
    rx, hb = [], []
    with open(path, errors="replace") as f:
        for line in f:
            if line.startswith("RX "):
                d = parse_kv(line)
                rx.append((float(d["t"]), int(d["type"]), int(d["ch"]), int(d["param"]), int(d["value"])))
            elif line.startswith("HB ") and "rt=" in line:
                d = parse_kv(line)
                hb.append(float(d["rt"]) - float(d["t"]))
    if not hb:
        sys.exit(f"{path}: no HB lines with rt=: cannot map its times to real time")
    off = statistics.median(hb)
    out = []
    for t, typ, ch, param, value in rx:
        if typ == 10:
            out.append((t + off, (0xB0 | (ch - 1), param, value)))
        elif typ == 13:
            v = value + 8192
            out.append((t + off, (0xE0 | (ch - 1), v & 127, v >> 7)))
    return out


def load_probe_host(path):
    """HOST lines of an lfoprobe.log (MIDI that MPC handed the probe on its plugin track), with real times."""
    host, hb = [], []
    with open(path, errors="replace") as f:
        for line in f:
            if line.startswith("HOST "):
                d = parse_kv(line)
                parts = line.split()
                i = next(k for k, p in enumerate(parts) if p.startswith("len="))
                b = tuple(int(x, 16) for x in parts[i + 1:i + 4])
                if int(d["len"]) == 3:
                    host.append((float(d["t"]), b))
            elif line.startswith("HB ") and "rt=" in line:
                d = parse_kv(line)
                hb.append(float(d["rt"]) - float(d["t"]))
    if not hb:
        sys.exit(f"{path}: no HB lines with rt=: cannot map its times to real time")
    off = statistics.median(hb)
    return [(t + off, b) for t, b in host]


def no_channel(m):
    return (m[0] & 0xF0,) + tuple(m[1:])


def peak_rate(exp):
    """The most expected messages inside any 1 s window, and where it starts."""
    times = [rt for rt, _, _ in exp]
    best, at, j = 0, times[0] if times else 0.0, 0
    for i, t in enumerate(times):
        while times[j] < t - 1.0:
            j += 1
        if i - j + 1 > best:
            best, at = i - j + 1, times[j]
    return best, at


def compare(name, exp, obs, sends):
    """Align the expected messages with one observer's messages; print the report; return True if none is missing."""
    w0, w1 = sends[0]["rt"] - 1.0, sends[-1]["rt"] + 1.0
    obs = [(rt, b) for rt, b in obs if w0 <= rt <= w1]
    # an alignment of the two sequences (difflib, no autojunk): "equal" runs match in order, a "delete" is missing, an
    # "insert" is extra, a "replace" is both. One lost message then counts as one.
    sm = difflib.SequenceMatcher(None, [m for _, m, _ in exp], [b for _, b in obs], autojunk=False)
    ops = sm.get_opcodes()
    eq = [(j1, j2) for op, _, _, j1, j2 in ops if op == "equal"]
    first, last = (eq[0][0], eq[-1][1]) if eq else (0, 0)
    matched, missing, extra, edge, delays = 0, [], [], 0, []
    for op, i1, i2, j1, j2 in ops:
        if op == "equal":
            matched += i2 - i1
            delays.extend(obs[j1 + k][0] - exp[i1 + k][0] for k in range(i2 - i1))
        if op in ("delete", "replace"):
            missing.extend(exp[i1:i2])
        if op in ("insert", "replace"):
            # an observer message before the first match or after the last one is in the 1 s margin of the window:
            # a send outside --from/--to, or one after the plugin log was copied. It is counted apart.
            for j in range(j1, j2):
                if eq and first <= j < last:
                    extra.append(obs[j])
                else:
                    edge += 1
    print(f"{name}: {len(obs)} messages in the window")
    print(f"  matched {matched} of {len(exp)} in order, missing {len(missing)}, extra {len(extra)}"
          + (f" (and {edge} at the window edges, outside the sends)" if edge else ""))
    dests = sorted({s["d"] for s in sends})
    if len(dests) > 1:
        per = {d: [0, 0, 0] for d in dests}          # expected, matched, missing
        for _, _, s in exp:
            per[s["d"]][0] += 1
        for op, i1, i2, _, _ in ops:
            for _, _, s in exp[i1:i2]:
                if op == "equal":
                    per[s["d"]][1] += 1
                elif op in ("delete", "replace"):
                    per[s["d"]][2] += 1
        print("  by destination: " + "; ".join(f"d{d} matched {m} of {e}, missing {x}" for d, (e, m, x) in per.items()))
    if missing:
        sm2 = difflib.SequenceMatcher(None, [no_channel(m) for _, m, _ in exp], [no_channel(b) for _, b in obs], autojunk=False)
        m2 = sum(i2 - i1 for op, i1, i2, _, _ in sm2.get_opcodes() if op == "equal")
        print(f"  with the MIDI channel ignored: matched {m2} of {len(exp)}"
              + (" (the values arrived; the route changed the channel)" if m2 == len(exp) else ""))
    if delays:
        print(f"  delay observer - plugin (relative, clocks differ): median {statistics.median(delays) * 1000:.1f} ms, "
              f"min {min(delays) * 1000:.1f}, max {max(delays) * 1000:.1f}")
    for rt, m, s in missing[:10]:
        print(f"  missing at {rt:.3f}: {' '.join(f'{x:02X}' for x in m)} (send {s['fmt']} v={s['v']})")
    kinds = {}
    for rt, b in extra:
        key = f"{b[0]:02X} {b[1]:02X}" if b[0] & 0xF0 == 0xB0 else f"{b[0]:02X}"
        kinds[key] = kinds.get(key, 0) + 1
    if kinds:
        print("  extra by kind (status, controller): " + ", ".join(f"{k} x{v}" for k, v in sorted(kinds.items())))
    return not missing


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("swlt")
    ap.add_argument("--mac")
    ap.add_argument("--probe")
    ap.add_argument("--host", help="an lfoprobe.log whose HOST lines are the MIDI on the probe's plugin track")
    ap.add_argument("--from", dest="t0", type=float)
    ap.add_argument("--to", dest="t1", type=float)
    ap.add_argument("--dest", type=int, help="only the sends of this destination (1 to 4)")
    ap.add_argument("--model", help="check --dest against the 0.5 model: key=value,... of " + ", ".join(MODEL_KEYS))
    ap.add_argument("--bpm", type=float, help="--model: the tempo")
    ap.add_argument("--beats", type=float, default=1.0, help="--model: the LFO cycle in beats (default 1)")
    ap.add_argument("--tol", type=float, default=0.01, help="--model: the phase tolerance in cycles (default 0.01)")
    a = ap.parse_args()
    if a.model is not None:
        if a.dest is None or a.bpm is None:
            ap.error("--model needs --dest and --bpm")
        st = {}
        for kv in filter(None, a.model.split(",")):
            k, v = kv.split("=", 1)
            if k not in MODEL_KEYS:
                ap.error(f"--model: unknown key {k}")
            st[k] = v if k in ("rate", "mode") else float(v)
        checked, pb, vb, _ = check_model(a.swlt, a.dest, a.bpm, a.beats, st, a.tol)
        ok = checked > 0 and not pb and not vb
        print("RESULT: " + ("every send of the destination is within the model" if ok else "sends off the model"))
        if not a.mac and not a.probe and not a.host:
            return 0 if ok else 1
        model_ok = ok
    else:
        model_ok = True
    if not a.mac and not a.probe and not a.host:
        ap.error("give at least one observer: --mac, --probe or --host")

    sends = load_swlt(a.swlt)
    if a.t0 is not None:
        sends = [s for s in sends if s["rt"] >= a.t0]
    if a.t1 is not None:
        sends = [s for s in sends if s["rt"] <= a.t1]
    if a.dest is not None:
        sends = [s for s in sends if s["d"] == a.dest]
    if not sends:
        sys.exit("no SEND lines in the window")
    exp = [(s["rt"], m, s) for s in sends for m in expand(s)]
    fmts = {}
    for s in sends:
        fmts[s["fmt"]] = fmts.get(s["fmt"], 0) + 1
    print(f"plugin log: {len(sends)} sends ({', '.join(f'{k} {v}' for k, v in sorted(fmts.items()))}), "
          f"{len(exp)} expected messages, real time {sends[0]['rt']:.3f} .. {sends[-1]['rt']:.3f}")
    lanes = {}
    for s in sends:
        lanes[s["lane"]] = lanes.get(s["lane"], 0) + 1
    if set(lanes) != {"-"}:
        print(f"  {len(values(sends))} value changes in {len(sends)} SEND lines (one line per channel of a value); "
              "lines by lane: " + ", ".join(f"{k} {v}" for k, v in sorted(lanes.items())))
    dests = {}
    for s in sends:
        dests[s["d"]] = dests.get(s["d"], 0) + 1
    if len(dests) > 1:
        print("  sends by destination: " + ", ".join(f"d{k} {v}" for k, v in sorted(dests.items())))
    pk, at = peak_rate(exp)
    print(f"  peak {pk} messages in 1 s (from {at:.3f}); a DIN MIDI cable carries about 1040 three-byte messages a second")
    ok = model_ok
    if a.mac:
        ok &= compare("Mac (maclog)", exp, load_mac(a.mac), sends)
    if a.probe:
        ok &= compare("probe In port (RX)", exp, load_probe(a.probe), sends)
    if a.host:
        ok &= compare("probe plugin track (HOST)", exp, load_probe_host(a.host), sends)
    print("RESULT: " + ("every sent message arrived, in order, at every observer" if ok else "messages missing or out of order"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
