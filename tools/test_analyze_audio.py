#!/usr/bin/env python3
"""Offline test of tools/analyze_audio.py with synthetic recordings. A model of the plugin's sender (a sine LFO, a
value sent when it changed, at most 50 a second) writes swlt.log; a model synth turns the held output into sound,
70 ms later on the Mac's clock (30 ms of synth and a 40 ms clock offset). Each pass case has a fail control:
  rms       a level that follows the output passes, with the delay found; a steady level fails; a level that follows
            another LFO fails. With --mac, the delay from the MIDI's arrival on the Mac (45 ms) to the sound is 25 ms.
  centroid  a filter cutoff that follows the output passes.
  f0        a pitch that follows the output (pitch bend, 14-bit) passes.
  --steps   a level that follows each 7-bit step is "stepped"; a synth that smooths the steps is "smooth".
  macrec    the WAV and the time stamps that tools/macrec.c writes (its --selftest) load (macOS only).
  levels    tools/wav_levels.py finds the one channel of 24 that carries a tone; with all 24 silent it fails."""
import math
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
SR = 44100
OFF = 1789000000.0          # the plugin's real time = its t + OFF
SYNTH, CLOCK = 0.030, 0.040  # the synth's delay, and the Mac clock ahead of the device's


def sender(hz, seconds, bits=7, depth=1.0, ph0=0.0, rate=50, d=1):
    """the plugin's sends of one destination: (t, v, out), the out of a quantized value"""
    q = 127 if bits == 7 else 16383
    sends, last_v, last_t = [], None, -1.0
    for b in range(int(seconds * SR / 128)):
        t = b * 128 / SR
        out = min(1, max(0, 0.5 + 0.5 * depth * math.sin(2 * math.pi * (ph0 + hz * t))))
        v = round(out * q)
        if v == last_v or (last_v is not None and t - last_t < 1.0 / rate):
            continue
        sends.append((t, v, v / q))
        last_v, last_t = v, t
    return sends


def swlt_log(sends, fmt="7b"):
    lines = ["# swlt 0.1.1 instance 0x1 pid 1 utc=x mono=0.000", 'ALSA  out port 130:0 "x" "Out"']
    hb = 0
    for t, v, out in sends:
        while hb <= t:
            lines.append(f"HB    t={10 + hb:.3f} rt={10 + hb + OFF:.3f} frames={int(hb * SR)}")
            hb += 1
        lines.append(f"SEND  t={10 + t:.3f} f={int(t * SR)} d=1 fmt={fmt} ch=1 cc=1 nrpn=0/0 v={v} out={out:.6f} ph=0")
    return "\n".join(lines) + "\n"


def mac_log(sends):
    """the same destination on a second MIDI track to the Mac: 7-bit CC 1, 5 ms of USB, on the Mac's clock"""
    return "".join(f"MAC rt={10 + t + OFF + 0.005 + CLOCK:.6f} src=0 name=\"MPC\" len=3 B0 01 {v:02X}\n" for t, v, _ in sends)


def held_out(sends, t):
    st = np.array([s[0] for s in sends])
    sv = np.array([s[2] for s in sends])
    i = np.clip(np.searchsorted(st, t, side="right") - 1, 0, None)
    return sv[i]


def write_rec(path, x):
    """a 16-bit WAV and the macrec time stamps: buffers of 1024 frames, the Mac's clock, 0.2 ms of jitter"""
    y = np.clip(np.round(x * 32767), -32768, 32767).astype("<i2")
    w = wave.open(path, "wb")
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR); w.writeframes(y.tobytes()); w.close()
    rng = np.random.default_rng(1)
    t0 = 10 + OFF + CLOCK                      # the recording starts at the plugin's t = 0 (Mac clock: + CLOCK)
    with open(path + ".txt", "w") as f:
        f.write(f'# macrec device="test" uid="test" sr={SR} device_channels=1 channels=1 rt={t0:.6f}\n')
        for k in range(0, len(y), 1024):
            f.write(f"BUF rt={t0 + k / SR + rng.uniform(0, 0.0002):.6f} frame={k} n={min(1024, len(y) - k)}\n")


def synth(sends, seconds, kind, smooth=False, hz_smooth=None):
    t = np.arange(int(seconds * SR)) / SR
    src = t - SYNTH                                   # the sound at t follows the output at t - 30 ms
    if smooth:
        out = 0.5 + 0.5 * hz_smooth[1] * np.sin(2 * np.pi * hz_smooth[0] * src)   # the synth smooths the steps away
    else:
        out = held_out(sends, src)
    rng = np.random.default_rng(2)
    noise = 0.002 * rng.standard_normal(len(t))
    if kind == "rms":
        return (0.05 + 0.5 * out) * np.sign(np.sin(2 * np.pi * 110 * t)) * 0.5 + noise
    if kind == "steady":
        return 0.3 * np.sign(np.sin(2 * np.pi * 110 * t)) + noise
    if kind == "centroid":
        fc = 200 * 20 ** out                          # 200 Hz .. 4 kHz
        x = sum(np.sin(2 * np.pi * 110 * k * t) / k / np.sqrt(1 + (110 * k / fc) ** 4) for k in range(1, 40))
        return 0.3 * x + noise
    if kind == "f0":
        f = 220 * 2 ** ((out - 0.5) * 4 / 12)          # +-2 semitones
        return 0.5 * np.sin(2 * np.pi * np.cumsum(f) / SR) + noise
    raise ValueError(kind)


fails = 0


def check(name, cond, out):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    if not cond:
        fails += 1
        print(out)


def run(d, sends, x, *args, fmt="7b", mac=False):
    open(os.path.join(d, "swlt.log"), "w").write(swlt_log(sends, fmt))
    write_rec(os.path.join(d, "rec.wav"), x)
    extra = []
    if mac:
        open(os.path.join(d, "mac.txt"), "w").write(mac_log(sends))
        extra = ["--mac", os.path.join(d, "mac.txt")]
    r = subprocess.run([sys.executable, os.path.join(HERE, "analyze_audio.py"), os.path.join(d, "rec.wav"),
                        os.path.join(d, "swlt.log"), *args, *extra], capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def delay_ms(out):
    for line in out.splitlines():
        if line.startswith("best delay"):
            return float(line.split()[2].replace("ms", ""))
    return None


with tempfile.TemporaryDirectory() as d:
    S = 12.0
    s = sender(0.5, S)
    rc, out = run(d, s, synth(s, S, "rms"), "--feature", "rms", mac=True)
    lag = delay_ms(out)
    check("rms: a level that follows the output passes, delay 70 ms found", rc == 0 and lag is not None and abs(lag - 70) <= 5, out)
    check("rms: with --mac, the sound follows the MIDI on the Mac by 25 ms",
          "on the Mac by +25 ms" in out or "on the Mac by +24 ms" in out or "on the Mac by +26 ms" in out, out)
    rc, out = run(d, s, synth(s, S, "steady"), "--feature", "rms")
    check("rms control: a steady level fails", rc == 1, out)
    other = sender(0.37, S, ph0=0.3)
    rc, out = run(d, s, synth(other, S, "rms"), "--feature", "rms")
    check("rms control: a level that follows another LFO fails", rc == 1, out)
    rc, out = run(d, s, synth(s, S, "centroid"), "--feature", "centroid")
    check("centroid: a cutoff that follows the output passes", rc == 0, out)
    p = sender(0.5, S, bits=14)
    rc, out = run(d, p, synth(p, S, "f0"), "--feature", "f0", fmt="PB")
    check("f0: a pitch that follows the output passes", rc == 0 and abs(delay_ms(out) - 70) <= 5, out)
    # slow 7-bit: 0.05 Hz with Depth 20 %: about 25 codes in each half cycle, a change every 0.4 s or so
    S2 = 30.0
    slow = sender(0.05, S2, depth=0.2)
    rc, out = run(d, slow, synth(slow, S2, "rms"), "--feature", "rms", "--steps", "--min-rho", "0.8")
    check("steps: a level that follows each 7-bit step is stepped", rc == 0 and ", stepped" in out, out)
    rc, out = run(d, slow, synth(slow, S2, "rms", smooth=True, hz_smooth=(0.05, 0.2)), "--feature", "rms", "--steps",
                  "--min-rho", "0.8")
    check("steps control: a synth that smooths the steps is smooth", rc == 0 and ", smooth" in out, out)

    # wav_levels: 24 channels, a tone on channels 3 and 4 only (the MPC's main out on two USB inputs, say)
    lv = os.path.join(d, "levels.wav")
    t = np.arange(SR) / SR
    x24 = np.zeros((SR, 24))
    x24[:, 2] = x24[:, 3] = 0.3 * np.sin(2 * np.pi * 440 * t)
    x24 += 1e-5 * np.random.default_rng(3).standard_normal(x24.shape)
    for name, data in (("tone", x24), ("silent", x24 * np.r_[[1, 1, 0, 0], np.ones(20)][None, :])):
        w = wave.open(lv, "wb")
        w.setnchannels(24); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes(np.round(data * 32767).astype("<i2").tobytes()); w.close()
        r = subprocess.run([sys.executable, os.path.join(HERE, "wav_levels.py"), lv], capture_output=True, text=True)
        if name == "tone":
            check("levels: the tone is found on channels 3 and 4 of 24", r.returncode == 0 and "signal on channels 3, 4" in r.stdout, r.stdout)
        else:
            check("levels control: with the tone removed, no channel is above the floor", r.returncode == 1, r.stdout)

    cc = shutil.which("clang") if platform.system() == "Darwin" else None
    if cc:
        exe = os.path.join(d, "macrec")
        b = subprocess.run([cc, "-O2", "-o", exe, os.path.join(HERE, "macrec.c"), "-framework", "AudioToolbox",
                            "-framework", "CoreAudio", "-framework", "CoreFoundation"], capture_output=True, text=True)
        w = os.path.join(d, "self.wav")
        r = subprocess.run([exe, "--selftest", w], capture_output=True, text=True) if b.returncode == 0 else b
        sys.path.insert(0, HERE)
        import analyze_audio
        ok = False
        if r.returncode == 0:
            x, sr, rt0, sr_eff, jit = analyze_audio.load_rec(w, 1)
            spec = np.abs(np.fft.rfft(x))
            ok = sr == 44100 and len(x) == 44100 and abs(np.argmax(spec) - 1000) <= 1 and abs(sr_eff - 4410 / 0.1 * 1) < 1
        check("macrec: its WAV and time stamps load (1 s, 1 kHz, 44100 Hz)", ok, b.stderr + r.stderr if not ok else "")
    else:
        print("skip macrec: needs clang on macOS")
print("PASSED" if not fails else "FAILED")
sys.exit(1 if fails else 0)
