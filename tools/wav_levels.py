#!/usr/bin/env python3
"""The level of each channel of a WAV file (tools/macrec), to find which inputs carry a sound.

For each channel: the RMS level and the peak in dBFS, and whether it is above --floor (default -70 dBFS RMS). With
--from/--to (seconds from the start of the file) only that part counts, for example the seconds of a known sound.
A recording of all 24 inputs of the MPC's USB audio while a known sound plays shows which inputs carry it.

Usage: tools/wav_levels.py <rec.wav> [--from S] [--to S] [--floor DB]
Exit status: 0 when at least one channel is above the floor, 1 when all are below it.
"""
import argparse
import sys
import wave

import numpy as np


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wav")
    ap.add_argument("--from", dest="t0", type=float, default=0.0)
    ap.add_argument("--to", dest="t1", type=float)
    ap.add_argument("--floor", type=float, default=-70.0)
    a = ap.parse_args()
    w = wave.open(a.wav)
    sr, n, nch = w.getframerate(), w.getnframes(), w.getnchannels()
    if w.getsampwidth() != 2:
        sys.exit(f"{a.wav}: want 16-bit PCM")
    x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64).reshape(-1, nch) / 32768.0
    i0 = int(a.t0 * sr)
    i1 = n if a.t1 is None else int(a.t1 * sr)
    x = x[i0:i1]
    if not len(x):
        sys.exit("no samples in the window")
    print(f"{a.wav}: {nch} channels, {len(x) / sr:.1f} s at {sr} Hz in the window")
    above = []
    for c in range(nch):
        rms = 20 * np.log10(np.sqrt(np.mean(x[:, c] ** 2)) + 1e-12)
        peak = 20 * np.log10(np.max(np.abs(x[:, c])) + 1e-12)
        on = rms > a.floor
        if on:
            above.append(c + 1)
        print(f"  channel {c + 1:2d}: RMS {rms:7.1f} dBFS, peak {peak:7.1f} dBFS{'  <- signal' if on else ''}")
    print("RESULT: " + (f"signal on channels {', '.join(map(str, above))}" if above else f"no channel above {a.floor} dBFS"))
    return 0 if above else 1


if __name__ == "__main__":
    sys.exit(main())
