#!/usr/bin/env python3
"""Perceptual score for Unfurl (docs/SCORECARD.md row 14; README.md here).

ViSQOL compares a degraded signal with a reference. For a tone shaper the dry signal is not
the ideal output (the tonal change is the point), so a score against it would only measure
how much changed. The reference here is instead the dry signal through ONE FIXED linear-phase
EQ whose magnitude is the long-term change Unfurl made to that very source (the power ratio
of output to input, bin by bin, lightly smoothed). Both then share the same long-term
balance, so what ViSQOL still sees is what adapting over time added: pumping, smeared
transients, modulation, distortion, pre-ringing. A processor that ends at the same balance
with a static EQ scores the ceiling.

    unfurl_measure --render <folder>          # WAV pairs (tools/measure)
    python3 perceptual.py <folder> [--out figures.md]
    python3 perceptual.py --selftest <folder> # checks the method on the dry files there

Needs numpy, scipy, soundfile and visqol-python (Apache-2.0; NOTICE.md), optionally numba
for speed. Never install its fftw extra (pyFFTW is GPL). Never score another product's
output with this (clean-room rules, docs/PLAN.md).
"""

import argparse
import glob
import os
import sys

import numpy as np
import soundfile as sf
from scipy import signal as sps

RATE = 48000
FIR_TAPS = 8192          # 5.9 Hz resolution at 48 kHz: finer than any curve Unfurl draws
SMOOTH_OCTAVES = 1.0 / 12.0
TRIM_SECONDS = 0.25      # dropped at both ends: the reference filter's start-up
LIMIT_DB = 30.0          # the fixed EQ never goes beyond this (bins with no energy)

SETTINGS = {
    "default": "the defaults (Amount 50%, Medium, Normal), as earlier betas and old sessions play",
    "newinstance": "a new instance's settings, Amount 50%",
    "newinstance100": "a new instance's settings, Amount 100%",
    "fast": "the defaults with Speed Fast",
    "fastnewinstance": "a new instance's settings with Speed Fast",
    "fastfine": "a new instance's settings with Speed Fast and Fine -33%",
    "faststeady": "the defaults with Speed Fast and Steady",
    "lowlat": "the defaults in Low latency",
    "high": "the defaults in High",
    "minphase": "the defaults with Phase Minimum",
    "squash6": "the defaults with Squash 6 dB",
    "steady": "the defaults with Steady",
    "longterm": "the defaults with Long-term match, Full reach, Precise and Band fit",
    "clean": "the defaults with Clean",
}
REAL = ["real_vocal", "real_drums", "real_bass", "real_mix"]
SYNTHETIC = ["vocal", "drums", "bass", "mix"]


def read(path):
    x, rate = sf.read(path, dtype="float64")
    if rate != RATE:
        raise ValueError(f"{path}: {rate} Hz, expected {RATE}")
    return x if x.ndim == 1 else x.mean(axis=1)


def long_term_gain_db(dry, out):
    """The long-term change from dry to out, in dB on the FIR's frequency grid: Welch power
    spectra (the FIR's resolution), their ratio smoothed over 1/12 octave, limited to
    +-LIMIT_DB, and held flat where the dry signal has essentially nothing."""
    f, pd = sps.welch(dry, RATE, window="hann", nperseg=FIR_TAPS, noverlap=FIR_TAPS * 3 // 4)
    _, po = sps.welch(out, RATE, window="hann", nperseg=FIR_TAPS, noverlap=FIR_TAPS * 3 // 4)
    tiny = 1e-30
    smoothed_d = np.empty_like(pd)
    smoothed_o = np.empty_like(po)
    half = 2.0 ** (SMOOTH_OCTAVES / 2.0)
    for i, fc in enumerate(f):
        lo, hi = (0, 1) if fc <= 0 else (np.searchsorted(f, fc / half), np.searchsorted(f, fc * half, side="right"))
        hi = max(hi, lo + 1)
        smoothed_d[i] = pd[lo:hi].mean()
        smoothed_o[i] = po[lo:hi].mean()
    gain = 10.0 * np.log10((smoothed_o + tiny) / (smoothed_d + tiny))
    # Where the dry signal is more than 90 dB under its strongest bin the ratio is noise:
    # there the fixed EQ keeps the gain of the nearest bin that has energy.
    live = smoothed_d > smoothed_d.max() * 1e-9
    if live.any():
        idx = np.where(live)[0]
        gain = np.interp(np.arange(len(gain)), idx, gain[idx])
    return np.clip(gain, -LIMIT_DB, LIMIT_DB)


def fixed_eq(x, gain_db):
    """x through a linear-phase FIR with this magnitude (frequency sampling, Hann window),
    delay removed."""
    magnitude = 10.0 ** (gain_db / 20.0)
    h = np.fft.irfft(magnitude, n=FIR_TAPS)
    h = np.roll(h, FIR_TAPS // 2) * np.hanning(FIR_TAPS)
    y = sps.fftconvolve(x, h)
    return y[FIR_TAPS // 2 : FIR_TAPS // 2 + len(x)]


def reference_for(dry, out):
    return fixed_eq(dry, long_term_gain_db(dry, out))


def trim(x):
    n = int(TRIM_SECONDS * RATE)
    return x[n:-n]


class Scorer:
    def __init__(self):
        from visqol import VisqolApi  # imported here so --help works without it

        self.api = VisqolApi()
        self.api.create(mode="audio")

    def __call__(self, reference, degraded):
        n = min(len(reference), len(degraded))
        return float(self.api.measure_from_arrays(trim(reference[:n]), trim(degraded[:n]), RATE).moslqo)


def modulated(x, depth_db, rate_hz):
    """x with a sinusoidal gain wobble, depth_db peak to peak: a pumping anchor."""
    t = np.arange(len(x)) / RATE
    return x * 10.0 ** (depth_db / 40.0 * np.sin(2.0 * np.pi * rate_hz * t))


def selftest(folder, scorer):
    """The method's own checks, on the dry files in folder: a known fixed EQ (minimum phase,
    so not the reference's own filter) scores within 0.05 of the ceiling, and pumping
    anchors score below it, more pumping lower."""
    failures = []
    lines = []
    b, a = sps.iirpeak(1000.0, 1.0, fs=RATE)  # a bump, then a tilt: a fixed EQ Unfurl might end at
    for name in ["real_vocal", "real_mix"]:
        path = os.path.join(folder, name + ".dry.wav")
        if not os.path.exists(path):
            continue
        dry = read(path)
        static = dry + 1.0 * sps.lfilter(b, a, dry)
        static = sps.lfilter(*sps.butter(1, 3000.0, "high", fs=RATE), static) * 0.5 + static * 0.5
        ceiling = scorer(static, static)
        eq = scorer(reference_for(dry, static), static)
        light = scorer(static, modulated(static, 1.0, 2.0))
        heavy = scorer(static, modulated(static, 6.0, 2.0))
        lines.append(f"{name}: ceiling {ceiling:.3f}, fixed EQ {eq:.3f}, 1 dB wobble {light:.3f}, 6 dB wobble {heavy:.3f}")
        if eq < ceiling - 0.05:
            failures.append(f"{name}: a fixed EQ scored {eq:.3f}, ceiling {ceiling:.3f}")
        if not (heavy < light < ceiling):
            failures.append(f"{name}: wobble anchors not ordered ({light:.3f}, {heavy:.3f})")
    return lines, failures


def figure(rows, fid, what, value, unit="MOS-LQO"):
    rows.append((fid, what, value, unit))


def measure(folder, scorer):
    rows = []
    settings = [s for s in SETTINGS if glob.glob(os.path.join(folder, f"*.{s}.wav"))]
    groups = {"real": REAL, "synthetic": SYNTHETIC}
    # Anchors, so the scale can be read: the dry real vocal and mix (through a fixed EQ, as
    # Unfurl's references are) with a 2 Hz gain wobble of 1 and 6 dB peak to peak, and 3 dB
    # at 8 Hz. Each is scored against the same signal without the wobble.
    for source in ["real_vocal", "real_mix"]:
        path = os.path.join(folder, source + ".dry.wav")
        if not os.path.exists(path):
            continue
        dry = read(path)
        for depth, rate in [(1.0, 2.0), (6.0, 2.0), (3.0, 8.0)]:
            figure(rows, f"perceptual.anchor.{source}.wobble{depth:g}db{rate:g}hz", f"Anchor: {source.replace('_', ' ')} with a {depth:g} dB {rate:g} Hz gain wobble against itself without it", scorer(dry, modulated(dry, depth, rate)))
    for group, sources in groups.items():
        present = [s for s in sources if os.path.exists(os.path.join(folder, s + ".dry.wav"))]
        if not present:
            continue
        per_setting = {s: [] for s in settings}
        for source in present:
            dry = read(os.path.join(folder, source + ".dry.wav"))
            ceiling = scorer(dry, dry)
            figure(rows, f"perceptual.{source}.ceiling", f"ViSQOL of {source.replace('_', ' ')} against itself (the scale's top)", ceiling)
            for setting in settings:
                out = read(os.path.join(folder, f"{source}.{setting}.wav"))
                score = scorer(reference_for(dry, out), out)
                per_setting[setting].append(score)
                figure(rows, f"perceptual.{source}.{setting}", f"ViSQOL, {source.replace('_', ' ')}, {SETTINGS[setting]}, against the dry signal through a fixed EQ with the same long-term change", score)
                if setting in ("default", "newinstance"):
                    figure(rows, f"perceptual.{source}.{setting}.vsdry", f"ViSQOL against the dry signal itself (counts the intended change too), {source.replace('_', ' ')}, {SETTINGS[setting]}", scorer(dry, out))
        for setting in settings:
            values = per_setting[setting]
            figure(rows, f"perceptual.{group}.mean.{setting}", f"ViSQOL, mean over the {group} sources, {SETTINGS[setting]}", float(np.mean(values)))
            figure(rows, f"perceptual.{group}.min.{setting}", f"ViSQOL, lowest of the {group} sources, {SETTINGS[setting]}", float(np.min(values)))
    return rows


def to_markdown(rows):
    out = ["| Figure | What | Value | Unit |", "|---|---|---|---|"]
    out += [f"| `{i}` | {w} | {v:.3f} | {u} |" for i, w, v, u in rows]
    return "\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", help="the folder unfurl_measure --render wrote")
    parser.add_argument("--out", help="also write the table here")
    parser.add_argument("--selftest", action="store_true", help="check the method and exit")
    args = parser.parse_args()

    scorer = Scorer()
    if args.selftest:
        lines, failures = selftest(args.folder, scorer)
        print("\n".join(lines))
        if not lines:
            failures.append("no real_vocal or real_mix dry file found")
        for f in failures:
            print("FAIL:", f, file=sys.stderr)
        return 1 if failures else 0

    table = to_markdown(measure(args.folder, scorer))
    if args.out:
        with open(args.out, "w") as f:
            f.write(table)
    print(table, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
