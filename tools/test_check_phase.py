#!/usr/bin/env python3
"""Offline test of tools/check_phase.py with synthetic logs. Each pass case has a fail control on the same path:
  tempo: exact sends pass (with a seek while stopped and a loop); a plugin 10 ms late fails; a jump while playing that
         --loop does not describe fails; the wrong tempo fails.
  free:  an exact rate passes and the rate is found; a float phase accumulator (the stall that CLAUDE.md forbids)
         fails; the wrong expected rate fails; a window with a Rate change fails as a test error."""
import math
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SR = 44100.0
OFF = 1789000000.0


def log(lines_f):
    """lines_f: a list of (frame, kind, fields). The monotonic t is frame / SR + 100; HB lines map it to real time."""
    out = ["# swlt 0.1.1 instance 0x1 pid 1 utc=x mono=0.000", "ALSA  out port 130:0 \"x\" \"Out\""]
    last_hb = -1
    for f, kind, fields in lines_f:
        t = f / SR + 100.0
        if int(t) != last_hb:
            out.append(f"HB    t={t:.3f} rt={t + OFF:.3f} frames={f}")
            last_hb = int(t)
        if kind == "SEND":
            out.append(f"SEND  t={t:.3f} f={f} d=1 fmt=7b ch=1 cc=1 nrpn=0/0 v={fields['v']} out=0.5 ph={fields['ph']:.6f}")
        elif kind in ("PLAY", "STOP"):
            out.append(f"{kind}  t={t:.3f} f={f} ppq={fields['ppq']:.4f}")
        elif kind == "PARAM":
            out.append(f"PARAM t={t:.3f} {fields}")
    return "\n".join(out) + "\n"


def tempo_case(bpm=120.0, beats=4.0, p0=16.0, loop=(0.0, 30.0), late_s=0.0, jump_at=None, seconds=20.0):
    """Sends every 20 ms while playing from song position p0, in a loop; the plugin's phase is the song position's."""
    ev, f0 = [], 1000 * 128
    ev.append((f0 - 44100, "SEND", {"v": 1, "ph": 0.3}))          # a send while stopped: not checked
    ev.append((f0, "PLAY", {"ppq": p0}))
    n = int(seconds / 0.02)
    for k in range(n):
        f = f0 + k * 882
        el = (f - f0) / SR - late_s
        ppq = p0 + el * bpm / 60.0
        if jump_at is not None and k >= jump_at:
            ppq += 2.0                                               # an unknown jump of 2 beats
        if ppq >= loop[1]:
            ppq = loop[0] + math.fmod(ppq - loop[0], loop[1] - loop[0])
        ev.append((f, "SEND", {"v": k % 128, "ph": (ppq / beats) % 1.0}))
    ev.append((f0 + n * 882, "STOP", {"ppq": 0.0}))
    return log(ev)


def free_case(hz=0.01, seconds=200.0, accum=False, param_at=None):
    ev, f0, ph_acc = [], 5000 * 128, 0.37
    n = int(seconds / 0.02)
    inc = hz * 882 / SR
    for k in range(n):
        f = f0 + k * 882
        if accum:
            # the plugin of a float accumulator: float32 phase += increment per 128-frame block
            import struct
            for _ in range(882 // 128 if k else 0):
                ph_acc = struct.unpack("f", struct.pack("f", ph_acc + hz * 128 / SR))[0] % 1.0
            ph = ph_acc
        else:
            ph = (0.37 + (f - f0) * hz / SR) % 1.0
        if param_at is not None and k == param_at:
            ev.append((f, "PARAM", "rate=600"))
        ev.append((f, "SEND", {"v": int(64 + 63 * math.sin(2 * math.pi * ph)), "ph": ph}))
    return log(ev)


def run(text, *args):
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "swlt.log")
        open(p, "w").write(text)
        r = subprocess.run([sys.executable, os.path.join(HERE, "check_phase.py"), args[0], p, *args[1:]],
                           capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr


fails = 0


def check(name, cond, out):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    if not cond:
        fails += 1
        print(out)


T = ("--bpm", "120", "--beats", "4", "--loop", "0:30")
rc, out = run(tempo_case(), "tempo", *T)
check("tempo: exact sends after a seek to beat 16, through the loop end, pass", rc == 0 and "1 sends while stopped" in out, out)
rc, out = run(tempo_case(late_s=0.010), "tempo", *T)
check("tempo: a plugin 10 ms behind the song position fails", rc == 1 and "OVER" in out, out)
rc, out = run(tempo_case(jump_at=500), "tempo", *T)
check("tempo: a jump while playing fails, and the first send off is printed",
      rc == 1 and "first send off the prediction" in out and "(500 sends over)" in out, out)
rc, out = run(tempo_case(), "tempo", "--bpm", "121", "--beats", "4", "--loop", "0:30")
check("tempo: the wrong tempo fails", rc == 1, out)
rc, out = run(tempo_case(), "tempo", "--bpm", "120", "--beats", "4")
check("tempo: without --loop the loop jump fails (a loop of 30 beats is not a whole number of 4-beat cycles)", rc == 1, out)

rc, out = run(free_case(), "free", "--hz", "0.01")
check("free: an exact rate passes, and the fitted rate is the rate", rc == 0 and "fitted rate 0.01 Hz" in out, out)
rc, out = run(free_case(hz=1e-4, seconds=600, accum=True), "free", "--hz", "1e-4")
check("free: a float32 accumulator at a long period fails", rc == 1, out)
rc, out = run(free_case(), "free", "--hz", "0.0102")
check("free: the wrong expected rate fails", rc == 1 and "OVER" in out, out)
rc, out = run(free_case(param_at=100), "free")
check("free: a window with a Rate change fails as a test error", rc == 1 and "pick a window after them" in out, out)
print("PASSED" if not fails else "FAILED")
sys.exit(1 if fails else 0)
