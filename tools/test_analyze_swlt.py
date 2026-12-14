#!/usr/bin/env python3
"""Offline test of tools/analyze_swlt.py with synthetic logs. Controls: an exact pass-through must pass; a dropped LSB
and a swapped pair must fail; extra MPC messages (CC 64 at Stop) must be reported and must not fail the run.
Four destinations (0.1.1, d= in the SEND line): an exact pass-through passes and is counted by destination; a route
that drops one destination fails on that destination only; a route that moves every message to channel 1 fails, and
the report says that the values arrived with another channel. The probe's HOST lines work as an observer.
Lanes (0.4.0, lane= in the SEND line): one value on two channels passes, is counted as one value change, and a lost
message on one lane fails.
The 0.5 model (--model, 0.4.4): a synthetic log with a note and a loop jump passes; without its JUMP line or its note's
TRIG line, with another Rate, values off by two steps, or the other Min/Max mode, it fails.
The stop (0.4.5): sends while stopped are checked at the standing position (a held send and a RESET at the stop); the
old rule's sends (the phase from ppq 0) and the log less the RESET's TRIG line fail.
The PAGE lines of 0.5.5 (" wake=..." at the end of a shown line) are skipped."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
OFF = 1789000000.0     # real time = t + OFF


def swlt_log(sends):
    lines = ["# swlt 0.1.0 instance 0x1 pid 1 utc=x mono=0.000", "ALSA  out port 130:0 \"x\" \"Out\""]
    t = 10.0
    for k, (fmt, ch, cc, n, v, *d) in enumerate(sends):
        dd = f" d={d[0]}" if d else ""
        f = d[2] if len(d) > 2 else k * 441                 # d = (destination, lane, frame) for a lane test
        ln = f" lane={d[1]}" if len(d) > 1 else ""
        lines.append(f"SEND  t={t:.3f} f={f}{dd} fmt={fmt} ch={ch}{ln} cc={cc} nrpn={n[0]}/{n[1]} v={v} out=0.5 ph=0.1")
        if k % 20 == 0:
            lines.append(f"HB    t={t:.3f} rt={t + OFF:.3f} frames={k * 441}")
        t += 0.02
    return "\n".join(lines) + "\n"


def expand(fmt, ch, cc, n, v, *d):
    st = 0xB0 | (ch - 1)
    return {"7b": [(st, cc, v)], "14b": [(st, cc, v >> 7), (st, cc + 32, v & 127)],
            "NRPN": [(st, 99, n[0]), (st, 98, n[1]), (st, 6, v >> 7), (st, 38, v & 127)],
            "PB": [(0xE0 | (ch - 1), v & 127, v >> 7)]}[fmt]


def mac_log(sends, edit=None):
    msgs = []
    t = 10.0 + OFF + 0.010
    for s in sends:
        for m in expand(*s):
            msgs.append([t, m])
        t += 0.02
    if edit:
        msgs = edit(msgs)
    return "".join(f"MAC rt={rt:.6f} src=0 name=\"MPC\" len=3 {' '.join(f'{x:02X}' for x in m)}\n" for rt, m in msgs)


def probe_log(sends):
    """The probe's In port as a second observer, always exact here; its clock is 5 s off the plugin's monotonic t."""
    lines, t = [f"HB    t=5.000 rt={5.0 + 5.0 + OFF:.3f} utc=x blocks=0 frames=0"], 10.0 + 0.009 - 5.0
    for s in sends:
        for st, d1, d2 in expand(*s):
            if st & 0xF0 == 0xB0:
                lines.append(f"RX    t={t:.3f} type=10 ch={(st & 15) + 1} param={d1} value={d2} from=130:0")
            else:
                lines.append(f"RX    t={t:.3f} type=13 ch={(st & 15) + 1} param=0 value={(d2 << 7 | d1) - 8192} from=130:0")
        t += 0.02
    return "\n".join(lines) + "\n"


def host_log(sends):
    """The probe on a plugin track that a MIDI track sends to: HOST lines with the raw bytes."""
    lines, t = [f"HB    t=5.000 rt={5.0 + 5.0 + OFF:.3f} utc=x blocks=0 frames=0"], 10.0 + 0.011 - 5.0
    for s in sends:
        for m in expand(*s):
            lines.append(f"HOST  t={t:.3f} f=0 len=3 {' '.join(f'{x:02X}' for x in m)}")
        t += 0.02
    return "\n".join(lines) + "\n"


def run(sends, edit=None, args=(), host=False):
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, "swlt.log"), os.path.join(d, "mac.txt")
        open(a, "w").write(swlt_log(sends))
        open(b, "w").write(mac_log(sends, edit))
        c = os.path.join(d, "lfoprobe.log")
        open(c, "w").write(host_log(sends) if host else probe_log(sends))
        obs = ["--mac", b, "--host" if host else "--probe", c]
        p = subprocess.run([sys.executable, os.path.join(HERE, "analyze_swlt.py"), a, *obs, *args],
                           capture_output=True, text=True)
        return p.returncode, p.stdout


sends = ([("7b", 1, 1, (0, 0), v) for v in (0, 1, 64, 127)] +
         [("14b", 3, 1, (0, 0), v) for v in (0, 127, 128, 8192, 16383)] +
         [("NRPN", 3, 1, (3, 7), v) for v in (1, 8191, 16383)] +
         [("PB", 16, 1, (0, 0), v) for v in (0, 8192, 16383)])
fails = 0


def check(name, cond, out):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    if not cond:
        fails += 1
        print(out)


rc, out = run(sends)
check("exact pass-through passes on both observers", rc == 0 and out.count("matched 29 of 29") == 2 and out.count("extra 0") == 2, out)
rc, out = run(sends, lambda m: m[:7] + m[8:])        # m[7]: the LSB of the 14-bit value 127
check("a dropped LSB on the Mac fails, counted once", rc == 1 and "missing 1," in out and out.count("missing 0,") == 1, out)
rc, out = run(sends, lambda m: m[:5] + [m[6], m[5]] + m[7:])
check("a swapped MSB/LSB pair fails", rc == 1, out)
rc, out = run(sends, lambda m: m[:10] + [[m[10][0], (0xB0, 64, 0)]] + m[10:])
check("an extra CC 64 is reported and does not fail", rc == 0 and "extra 1" in out and "B0 40 x1" in out, out)
rc, out = run(sends, args=("--to", str(10.0 + OFF + 0.02 * 12.5)))  # the last PB sends are outside the window
check("sends outside --to count as edge, not extra", rc == 0 and out.count("extra 0 (and 2 at the window edges") == 2, out)

# four destinations, interleaved in the order 1 to 4 as the engine sends them: 7-bit CC 1 ch 1, 14-bit CC 2 ch 2,
# NRPN 3/7 ch 3, pitch bend ch 16
four = []
for k in range(10):
    four += [("7b", 1, 1, (0, 0), 10 + k, 1), ("14b", 2, 2, (0, 0), 1000 + k, 2), ("NRPN", 3, 1, (3, 7), 9000 + k, 3),
             ("PB", 16, 1, (0, 0), 8192 + k, 4)]
n4 = sum(len(expand(*x)) for x in four)            # 10 x (1 + 2 + 4 + 1) = 80
rc, out = run(four)
check("four destinations pass and are counted by destination",
      rc == 0 and out.count(f"matched {n4} of {n4}") == 2 and "sends by destination: d1 10, d2 10, d3 10, d4 10" in out
      and out.count("d3 matched 40 of 40, missing 0") == 2, out)
check("the peak message rate is reported", f"peak {n4} messages in 1 s" in out, out)
rc, out = run(four, lambda m: [x for x in m if x[1][0] != 0xEF])       # the route drops pitch bend on channel 16
check("a dropped destination fails on that destination only",
      rc == 1 and "d4 matched 0 of 10, missing 10" in out and "d1 matched 10 of 10, missing 0" in out, out)
rc, out = run(four, lambda m: [[rt, (b[0] & 0xF0,) + tuple(b[1:])] for rt, b in m])   # every message moved to channel 1
check("a route that changes the channel fails, and the report says the values arrived",
      rc == 1 and "the route changed the channel" in out, out)
rc, out = run(four, args=("--dest", "3"))
check("--dest 3 compares one destination", rc == 0 and "plugin log: 10 sends (NRPN 10)" in out, out)
rc, out = run(four, host=True)
check("the probe's HOST lines work as an observer", rc == 0 and "probe plugin track (HOST)" in out
      and out.count(f"matched {n4} of {n4}") == 2, out)

# lanes: D1 (7-bit CC 1) on lanes A (ch 1) and B (ch 2), one value on both channels in one frame; D2 (14-bit CC 2) on
# its own channel 5
lanes = []
for k in range(10):
    lanes += [("7b", 1, 1, (0, 0), 20 + k, 1, "A", k * 441), ("7b", 2, 1, (0, 0), 20 + k, 1, "B", k * 441),
              ("14b", 5, 2, (0, 0), 500 + k, 2, "-", k * 441)]
nl = sum(len(expand(*x)) for x in lanes)           # 10 x (1 + 1 + 2) = 40
rc, out = run(lanes)
check("lanes: one value on two channels passes, 20 value changes in 30 lines, lines counted by lane",
      rc == 0 and out.count(f"matched {nl} of {nl}") == 2 and "20 value changes in 30 SEND lines" in out
      and "lines by lane: - 10, A 10, B 10" in out, out)
rc, out = run(lanes, lambda m: [x for x in m if x[1][0] != 0xB1])      # the route drops channel 2 (lane B)
check("lanes: a lost lane fails on its destination", rc == 1 and "d1 matched 10 of 20, missing 10" in out, out)
sys.path.insert(0, HERE)
import analyze_swlt  # noqa: E402
with tempfile.TemporaryDirectory() as d:
    p = os.path.join(d, "swlt.log")
    open(p, "w").write(swlt_log(lanes))
    al = analyze_swlt.load_swlt(p)
vs = analyze_swlt.values(al)
one = analyze_swlt.values([x for x in al if x["lane"] != "B"])
check("values(): one line per value of a destination (%d of %d lines, want 20 of 30), the first lane's; the same "
      "without lane B" % (len(vs), len(al)),
      len(al) == 30 and len(vs) == 20 and all(x["lane"] in ("A", "-") for x in vs) and len(one) == 20, "")

# the 0.5 model (--model): a synthetic TEMPO log at 120 BPM, a cycle of 1 beat, D1 7-bit at Rate x2, own Phase 90.
# PLAY at beat 0, a note (TRIG, Retrig) at beat 0.76, a loop jump back to beat 0.3 (JUMP, then a TRIG with start 0).
# The phase of each send is written here from the song position, apart from the tool; the value from dest_value().


def model_log(drop=None, v_off=0):
    lines, f, ppq, start = [], 0, 0.0, 0.0
    marks = {0: [f"PLAY  t=1.000 f=0 ppq=0.0000", "TRIG  t=1.000 f=0 src=play mode=retrig sync=tempo ppq=0.0000 start=0.0000"],
             16758: ["TRIG  t=1.380 f=16758 src=note mode=retrig sync=tempo ppq=0.7600 start=0.7600"],
             44100: ["JUMP  t=2.000 f=44100 ppq=0.3000 from=2.0000 play=1",
                     "TRIG  t=2.000 f=44100 src=jump mode=retrig sync=tempo ppq=0.3000 start=0.0000"]}
    for f in range(0, 88200, 441):
        for m in marks.get(f, []):
            if drop is None or drop not in m:
                lines.append(m)
        ppq = f / 44100 * 2 if f < 44100 else 0.3 + (f - 44100) / 44100 * 2
        start = 0.76 if 16758 <= f < 44100 else 0.0
        dph = ((ppq - start) * 2 + 0.25) % 1.0
        v = analyze_swlt.rounded(analyze_swlt.dest_value(dph, 0.0, curve=50, mn=20, mx=80, mode="scale"), "7b") + v_off
        lines.append(f"SEND  t={1 + f / 44100:.3f} f={f} d=1 fmt=7b ch=1 lane=A cc=1 nrpn=0/0 v={v} out=0.5 ph=0 lsb=0 "
                     f"dph={dph:.6f} pos=0.000000")
    return "\n".join(lines) + "\n"


def model_run(log, st):
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "swlt.log")
        open(p, "w").write(log)
        return analyze_swlt.check_model(p, 1, 120.0, 1.0, st, out=lambda *_: None)


ST = {"rate": "x2", "dphase": 90.0, "curve": 50.0, "min": 20.0, "max": 80.0, "mode": "scale"}
n, pb, vb, _ = model_run(model_log(), ST)
check("model: the TRIG and JUMP lines move the cycle start and the song position (%d sends, %d phase and %d value "
      "misses, want 200 and 0 and 0)" % (n, len(pb), len(vb)), n == 200 and not pb and not vb, "")
_, pb, _, _ = model_run(model_log(drop="JUMP"), ST)
check("model fail control: the log less its JUMP line is off the phase (%d sends)" % len(pb), len(pb) > 50, "")
_, pb, _, _ = model_run(model_log(drop="src=note"), ST)
check("model fail control: the log less the note's TRIG line is off the phase (%d sends)" % len(pb), len(pb) > 50, "")
_, pb, _, _ = model_run(model_log(), dict(ST, rate="x1"))
check("model fail control: Rate x1 in the model is off the phase (%d sends)" % len(pb), len(pb) > 50, "")
_, _, vb, _ = model_run(model_log(v_off=2), ST)
_, _, vc, _ = model_run(model_log(), dict(ST, mode="clip"))
check("model fail control: values 2 steps off fail (%d sends), CLIP in the model fails (%d)" % (len(vb), len(vc)),
      len(vb) == 200 and len(vc) > 20, "")

# the stop (0.4.5): play from beat 0, STOP at f=48510 (beat 2.2; MPC reports ppq 0), one send of the standing value (a
# value the Max Rate gate held), a RESET at the stop (TRIG, start 2.2) and its one send, then the resume at beat 2.2
# (PLAY and a TRIG with start 0). old=True writes the stopped sends as 0.4.4 made them, from ppq 0.


def stop_log(old=False, drop=None):
    lines = []
    marks = {0: ["PLAY  t=1.000 f=0 ppq=0.0000", "TRIG  t=1.000 f=0 src=play mode=free sync=tempo ppq=0.0000 start=0.0000"],
             48510: ["STOP  t=2.100 f=48510 ppq=0.0000 stand=2.2000"],
             60000: ["TRIG  t=2.360 f=60000 src=param mode=free sync=tempo ppq=2.2000 start=2.2000"],
             70000: ["PLAY  t=2.587 f=70000 ppq=2.2000",
                     "TRIG  t=2.587 f=70000 src=play mode=free sync=tempo ppq=2.2000 start=0.0000"]}
    sends = [f for f in range(0, 48510, 441)] + [48510, 60000] + [f for f in range(70000, 110000, 441)]
    for f in sorted(set(sends) | set(marks)):
        for m in marks.get(f, []):
            if drop is None or drop not in m:
                lines.append(m)
        if f not in sends:
            continue
        if f < 48510:
            ppq, start = f / 44100 * 2, 0.0
        elif f < 70000:
            ppq, start = (0.0 if old else 2.2), (0.0 if f < 60000 else 2.2)
        else:
            ppq, start = 2.2 + (f - 70000) / 44100 * 2, 0.0
        dph = ((ppq - start) * 2 + 0.25) % 1.0
        v = analyze_swlt.rounded(analyze_swlt.dest_value(dph, 0.0, curve=50, mn=20, mx=80, mode="scale"), "7b")
        lines.append(f"SEND  t={1 + f / 44100:.3f} f={f} d=1 fmt=7b ch=1 lane=A cc=1 nrpn=0/0 v={v} out=0.5 ph=0 lsb=0 "
                     f"dph={dph:.6f} pos=0.000000")
    return "\n".join(lines) + "\n"


n, pb, vb, sk = model_run(stop_log(), ST)
check("model, the stop: the two sends while stopped are checked at the standing position 2.2, the RESET's at its cycle "
      "start (%d sends, %d phase and %d value misses, %d left out; want 203, 0, 0, 0)" % (n, len(pb), len(vb), sk),
      n == 203 and not pb and not vb and sk == 0, "")
_, pb, _, _ = model_run(stop_log(old=True), ST)
check("model fail control: the stopped sends of the old rule (the phase from ppq 0) are off the phase (%d of 2)" % len(pb),
      len(pb) == 2, "")
_, pb, _, _ = model_run(stop_log(drop="src=param"), ST)
check("model fail control: the log less the RESET's TRIG line is off the phase (%d)" % len(pb), len(pb) == 1, "")
# swlt 0.5.5: a PAGE line of a shown page ends with " wake=names|read|write". A log with PAGE lines of both forms between
# its SEND lines loads the same sends as without them.
plain = swlt_log(lanes).splitlines()
paged = plain[:5] + ["PAGE  t=10.050 hidden names=0 changed=1.51", "PAGE  t=10.060 shown names=0 changed=0.00 wake=read",
                     "PAGE  t=10.070 shown names=1770 changed=0.00 wake=names",
                     "PAGE  t=10.080 shown names=3 changed=0.00 wake=write"] + plain[5:]
with tempfile.TemporaryDirectory() as d:
    a, b = os.path.join(d, "a.log"), os.path.join(d, "b.log")
    open(a, "w").write("\n".join(plain) + "\n")
    open(b, "w").write("\n".join(paged) + "\n")
    la, lb = analyze_swlt.load_swlt(a), analyze_swlt.load_swlt(b)
check("0.5.5 PAGE lines with wake= are skipped: %d sends with them, %d without (want the same, 30)" % (len(lb), len(la)),
      len(la) == 30 and la == lb, "")
print("PASSED" if not fails else "FAILED")
sys.exit(1 if fails else 0)
