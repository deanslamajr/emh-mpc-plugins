#!/usr/bin/env python3
"""Compare an audio recording (tools/macrec) with what Super Wavetable LFO Turbo sent (swlt.log, Log On).

The question: does the sound follow the plugin's output? The tool measures one feature of the sound every 5 ms and
compares it with the output of one destination (the out= field of its SEND lines, 0 to 1, the same for every format):
  rms       the level in dB (a volume or amplitude parameter, a VCA)
  centroid  the spectral centroid in Hz, weighted by power, below --fmax (a filter cutoff, a brightness parameter)
  f0        the pitch in cents (pitch bend, or a pitch parameter); the sound must be one clear tone
The plugin's output is a step function: each send holds until the next one. The tool tries each delay in
--lag-min .. --lag-max and keeps the one with the largest rank correlation (Spearman) between the feature and the
delayed output. The rank correlation needs no model of the synth, only that the parameter moves the feature one way.
A negative correlation (a negative Depth, or a parameter that darkens as it rises) counts the same.

Times: macrec writes the Mac's wall clock for each buffer; swlt.log maps its times with its HB lines (the device's
clock). The two clocks differ by tens of ms (D1). With --mac (a tools/maclog log of a MIDI track that sends the same
destination to the Mac at the same time) the tool also gives the delay from the MIDI's arrival on the Mac to the
sound, both on the Mac's clock.

--steps: does the sound follow each sent step, or a smooth line? The tool fits a cubic map from the output to the
feature and compares the feature with two models of the output: the steps as sent, and a straight line through the
middle of each hold (a send goes out when the value crosses to the next code, so the middle of a hold is where the
smooth curve has that value). The long holds at the turning points are left out. Noise in the feature adds the same error to both models, so the score is the
difference of the two squared errors, divided by the error that one step adds (step^2 / 12, in feature units):
about +1 when the sound follows the steps, about -1 when it is smooth, about 0 when the recording cannot tell.
"stepped" above +0.5, "smooth" below -0.5, else "undecided". This is only meaningful when the value changes less
often than every few feature windows; the tool prints the median time between changes.

Usage: tools/analyze_audio.py <rec.wav> <swlt.log> [--feature rms|centroid|f0] [--dest N] [--ch N]
                              [--from RT] [--to RT] [--lag-min S] [--lag-max S] [--min-rho R] [--steps] [--mac maclog]
Exit status: 0 when |rho| >= --min-rho (default 0.9), 1 otherwise.
"""
import argparse
import difflib
import os
import re
import statistics
import sys
import wave

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import analyze_swlt  # noqa: E402

HOP_S = 0.005


def load_rec(path, ch):
    w = wave.open(path)
    sr, n, nch = w.getframerate(), w.getnframes(), w.getnchannels()
    if w.getsampwidth() != 2:
        sys.exit(f"{path}: want 16-bit PCM, got {8 * w.getsampwidth()}-bit")
    x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64).reshape(-1, nch) / 32768.0
    if ch is None:
        x = x.mean(axis=1)
    else:
        if not 1 <= ch <= nch:
            sys.exit(f"{path}: has {nch} channels, not {ch}")
        x = x[:, ch - 1]
    side = path + ".txt"
    fr, rt = [], []
    if os.path.exists(side):
        for line in open(side):
            if line.startswith("BUF "):
                d = dict(re.findall(r"(\w+)=(\S+)", line))
                fr.append(int(d["frame"]))
                rt.append(float(d["rt"]))
    if len(fr) < 2:
        sys.exit(f"{side}: needs at least two BUF lines (the real time of the buffers)")
    fr, rt = np.array(fr, float), np.array(rt)
    # rt = rt0 + frame / sr_eff: the buffers' time stamps carry a little jitter; a line through them is the clock
    slope, rt0 = np.polyfit(fr, rt - rt[0], 1)
    rt0 += rt[0]
    jitter = np.max(np.abs(rt - (rt0 + slope * fr)))
    return x, sr, rt0, 1.0 / slope, jitter


def features(x, sr, kind, fmax=8000.0):
    hop = int(round(HOP_S * sr))
    win = 4096 if kind == "f0" else 1024
    if len(x) < win:
        sys.exit("the recording is shorter than one analysis window")
    n = 1 + (len(x) - win) // hop
    idx = np.arange(win)[None, :] + hop * np.arange(n)[:, None]
    fr = x[idx] * np.hanning(win)[None, :]
    centre = (hop * np.arange(n) + win / 2) / sr                        # seconds from the first sample
    if kind == "rms":
        return centre, 10 * np.log10(np.mean(fr ** 2, axis=1) + 1e-12)
    spec = np.abs(np.fft.rfft(fr, axis=1))
    freqs = np.fft.rfftfreq(win, 1.0 / sr)
    if kind == "centroid":
        # power weighting and a top frequency: with magnitudes up to sr/2, the noise floor of thousands of bins
        # outweighs the harmonics of a dark sound (offline test, 2026-11-21)
        band = (freqs >= 20) & (freqs <= fmax)
        s = spec[:, band] ** 2
        return centre, (s * freqs[band][None, :]).sum(axis=1) / (s.sum(axis=1) + 1e-12)
    # f0: the autocorrelation peak between 40 Hz and 2 kHz, with a parabola through the peak; in cents against 440 Hz
    ac = np.fft.irfft(np.abs(np.fft.rfft(fr, 2 * win, axis=1)) ** 2, axis=1)[:, :win]
    lo, hi = int(sr / 2000), int(sr / 40)
    seg = ac[:, lo:hi]
    k = np.argmax(seg, axis=1)
    k = np.clip(k, 1, seg.shape[1] - 2)
    r = np.arange(len(k))
    a, b, c = seg[r, k - 1], seg[r, k], seg[r, k + 1]
    den = a - 2 * b + c
    off = np.where(np.abs(den) > 1e-12, 0.5 * (a - c) / den, 0.0)
    period = (k + lo + off) / sr
    return centre, 1200 * np.log2(1.0 / period / 440.0)


def ranks(v):
    o = np.argsort(v, kind="mergesort")
    r = np.empty(len(v))
    r[o] = np.arange(len(v))
    # ties: the mean rank of each run of equal values (the output is a step function, so it has many ties)
    sv = v[o]
    starts = np.flatnonzero(np.r_[True, sv[1:] != sv[:-1]])
    ends = np.r_[starts[1:], len(sv)]
    for s, e in zip(starts, ends):
        if e - s > 1:
            r[o[s:e]] = (s + e - 1) / 2.0
    return r


def corr(a, b):
    a, b = a - a.mean(), b - b.mean()
    d = np.sqrt((a * a).sum() * (b * b).sum())
    return float((a * b).sum() / d) if d > 0 else 0.0


def held(st, sv, t):
    """the step function of the sends (times st, values sv) at the times t; nan before the first send"""
    i = np.searchsorted(st, t, side="right") - 1
    out = np.where(i >= 0, sv[np.clip(i, 0, None)], np.nan)
    return out


def mac_offset(sends, mac_path):
    """the median delay from the plugin's time of a send to its arrival at the Mac (device clock to Mac clock)"""
    exp = [(s["rt"], m) for s in sends for m in analyze_swlt.expand(s)]
    obs = [(rt, b) for rt, b in analyze_swlt.load_mac(mac_path) if exp[0][0] - 1 <= rt <= exp[-1][0] + 1]
    sm = difflib.SequenceMatcher(None, [m for _, m in exp], [b for _, b in obs], autojunk=False)
    d = [obs[j + k][0] - exp[i + k][0] for i, j, n in sm.get_matching_blocks() for k in range(n)]
    if not d:
        sys.exit(f"{mac_path}: no message of the destination matches")
    return statistics.median(d), len(d), len(exp)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wav")
    ap.add_argument("swlt")
    ap.add_argument("--feature", choices=["rms", "centroid", "f0"], default="rms")
    ap.add_argument("--dest", type=int, default=1)
    ap.add_argument("--ch", type=int, help="the channel of the WAV file (default: the mean of all)")
    ap.add_argument("--from", dest="t0", type=float)
    ap.add_argument("--to", dest="t1", type=float)
    ap.add_argument("--lag-min", type=float, default=-0.3)
    ap.add_argument("--lag-max", type=float, default=0.5)
    ap.add_argument("--min-rho", type=float, default=0.9)
    ap.add_argument("--fmax", type=float, default=8000.0, help="centroid: the top frequency (default 8000 Hz)")
    ap.add_argument("--steps", action="store_true")
    ap.add_argument("--mac", help="a tools/maclog log of the same destination: gives the delay MIDI on the Mac to sound")
    a = ap.parse_args()

    x, sr, rt0, sr_eff, jitter = load_rec(a.wav, a.ch)
    tf, feat = features(x, sr, a.feature, a.fmax)
    tf = rt0 + tf * sr / sr_eff
    print(f"recording: {len(x) / sr:.1f} s at {sr} Hz (the time stamps give {sr_eff:.2f} Hz, "
          f"{(sr_eff / sr - 1) * 1e6:+.0f} ppm; jitter {jitter * 1000:.2f} ms), real time {tf[0]:.3f} .. {tf[-1]:.3f}")
    lines = [s for s in analyze_swlt.load_swlt(a.swlt) if s["d"] == a.dest]
    sends = analyze_swlt.values(lines)                    # one per value: lanes (0.4.0) write one line per channel
    if not sends:
        sys.exit(f"no SEND lines of destination {a.dest}")
    st = np.array([s["rt"] for s in sends])
    sv = np.array([s["out"] for s in sends])
    lo = max(tf[0], st[0] + max(a.lag_max, 0)) if a.t0 is None else a.t0
    hi = min(tf[-1], st[-1] + 0.5) if a.t1 is None else a.t1
    keep = (tf >= lo) & (tf <= hi)
    tf, feat = tf[keep], feat[keep]
    if len(tf) < 100:
        sys.exit(f"the recording and the sends overlap for only {len(tf)} feature windows: check the times")
    inwin = [s for s in sends if lo - 1 <= s["rt"] <= hi]
    fmts = sorted({s["fmt"] for s in inwin})
    print(f"destination {a.dest}: {len(inwin)} sends ({', '.join(fmts)}) in the window {lo:.3f} .. {hi:.3f} "
          f"({hi - lo:.1f} s); output {sv.min():.3f} .. {sv.max():.3f}")
    p5, p95 = np.percentile(feat, [5, 95])
    unit = {"rms": "dB", "centroid": "Hz", "f0": "cents"}[a.feature]
    print(f"feature {a.feature}: 5th to 95th percentile {p5:.1f} .. {p95:.1f} {unit} (span {p95 - p5:.1f})")

    rf = ranks(feat)
    best = (0.0, 0.0)
    for lag in np.arange(a.lag_min, a.lag_max + 1e-9, 0.005):
        v = held(st, sv, tf - lag)
        ok = ~np.isnan(v)
        if ok.sum() < 0.9 * len(v):
            continue
        r = corr(ranks(v[ok]), rf[ok])
        if abs(r) > abs(best[0]):
            best = (r, lag)
    rho, lag = best
    v = held(st, sv, tf - lag)
    ok = ~np.isnan(v)
    print(f"best delay {lag * 1000:+.0f} ms (plugin's clock to the Mac's): rank correlation {rho:+.3f}, "
          f"linear {corr(v[ok], feat[ok]):+.3f}")
    if a.mac:
        off, nm, ne = mac_offset([s for s in lines if lo - 1 <= s["rt"] <= hi], a.mac)
        print(f"  MIDI at the Mac: {nm} of {ne} messages matched, {off * 1000:+.1f} ms after the plugin's time; "
              f"so the sound follows the MIDI's arrival on the Mac by {(lag - off) * 1000:+.0f} ms")
    passed = abs(rho) >= a.min_rho
    if a.steps:
        ch_t = st[1:][np.diff(sv) != 0]
        gaps = np.diff(ch_t[(ch_t >= lo) & (ch_t <= hi)])
        med = float(np.median(gaps)) if len(gaps) else float("nan")
        coef = np.polyfit(v[ok], feat[ok], 3)
        step_model = np.polyval(coef, v[ok])
        # the smooth model: each hold's value at the middle of the hold, linear in between
        mid = np.r_[(st[:-1] + st[1:]) / 2, st[-1]]
        lin = np.interp(tf[ok] - lag, mid, sv)
        line_model = np.polyval(coef, lin)
        # leave out the long holds at the turning points of the wave: there the line through the middles cuts the
        # peak, and the steps and a smooth curve do not differ anyway
        hold = np.diff(np.r_[st, st[-1] + 1e9])
        i = np.clip(np.searchsorted(st, tf[ok] - lag, side="right") - 1, 0, None)
        m = hold[i] <= 3 * np.median(hold[:-1])
        e_step = float(np.mean((feat[ok][m] - step_model[m]) ** 2))
        e_line = float(np.mean((feat[ok][m] - line_model[m]) ** 2))
        slope = np.polyval(np.polyder(coef), v[ok])[m]
        steps = np.abs(np.diff(sv))
        q = float(np.median(steps[steps > 0])) if (steps > 0).any() else 0.0
        q2 = float(np.mean((slope * q) ** 2) / 12.0)
        score = (e_line - e_step) / q2 if q2 > 0 else 0.0
        verdict = "stepped" if score > 0.5 else "smooth" if score < -0.5 else "undecided"
        print(f"steps: the value changes every {med * 1000:.0f} ms (median), by {q:.5f} of the range; one step adds "
              f"{np.sqrt(q2):.4f} {unit} of error; error against the steps {np.sqrt(e_step):.4f} {unit}, against a "
              f"smooth line {np.sqrt(e_line):.4f} {unit}: score {score:+.2f}, {verdict}")
        if med < 4 * 1024 / sr:
            print("  the changes come faster than 4 feature windows: the steps check says little here")
    print("RESULT: " + (f"the sound follows destination {a.dest} (|rho| >= {a.min_rho})" if passed
                        else f"no match (|rho| < {a.min_rho})"))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
