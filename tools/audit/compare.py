#!/usr/bin/env python3
"""Compares table dumps made by dump_tables at different oversampling lengths, and counts spectral-morph phase ties.

Usage: compare.py <dir with tables_2048.bin, tables_8192.bin, tables_16384.bin, tables_65536.bin>

Each dump is 17 recipes x 10 seeds (53..530) x 2 settings (defaults; brightness, movement, grit = 1 and 8 keyframes)
x 32 waves x 256 float32 samples, in that order (see dump_tables.cpp). Needs numpy.
"""
import os
import sys

import numpy as np

NAMES = "Sub Reese Neuro Wobble Hoover Stab Acid Warm Glassy Evolving Talking Bell Pluck Sync Fold Choir Strings".split()
# Default keyframe counts and morph modes from gen::defaults() at commit 87e70ad
KEYS = dict(Sub=3, Reese=4, Neuro=6, Wobble=5, Hoover=4, Stab=4, Acid=6, Warm=4, Glassy=5, Evolving=6, Talking=6,
            Bell=4, Pluck=4, Sync=5, Fold=5, Choir=5, Strings=4)
SPECTRAL = {"Sub", "Reese", "Neuro", "Wobble", "Talking"}


def load(path):
    return np.fromfile(path, dtype=np.float32).reshape(17, 10, 2, 32, 256)


def levels(tables):
    # Harmonic levels of every wave, scaled so a full-scale sine has level 1
    return np.abs(np.fft.rfft(tables, axis=-1)) / 128.0


def main():
    d = sys.argv[1]
    t = {n: load(os.path.join(d, "tables_%d.bin" % n)) for n in (2048, 8192, 16384, 65536)}
    lv = {n: levels(x) for n, x in t.items()}
    ref = lv[65536]

    print("Oversampling: worst harmonic-level error against the 65536-point build")
    print("(levels relative to a full-scale sine; tables peak at 0.95; one 16-bit step is 3.1e-5)")
    print("%-9s %10s %10s %10s" % ("recipe", "2048", "8192", "16384"))
    for i, name in enumerate(NAMES):
        print("%-9s %10.1e %10.1e %10.1e" % (name, *(np.abs(lv[n][i] - ref[i]).max() for n in (2048, 8192, 16384))))

    print()
    print("Where the 2048 vs 65536 difference sits (Neuro, seed 53, defaults): per-wave worst level error")
    w = np.abs(lv[2048][2, 0, 0] - ref[2, 0, 0]).max(axis=-1)
    k = KEYS["Neuro"]
    keyframes = [round(i * 31 / (k - 1)) for i in range(k)]
    print("keyframe waves (0-based):", keyframes)
    print("worst error on keyframe waves: %.1e   on in-between waves: %.1e" % (
        max(w[j] for j in keyframes), max(w[j] for j in range(32) if j not in keyframes)))

    print()
    print("Spectral-morph phase ties: harmonics (above 1e-3 of the frame's largest) whose phase differs by pi")
    print("within 1e-3 rad between neighbouring keyframes; 10 tables per recipe at defaults")
    x = t[2048]
    for i, name in enumerate(NAMES):
        k = KEYS[name]
        pos = [round(j * 31 / (k - 1)) for j in range(k)]
        ties = 0
        tables = 0
        for s in range(10):
            f = np.fft.rfft(x[i, s, 0], axis=-1)
            n = 0
            for a, b in zip(pos, pos[1:]):
                fa, fb = f[a, 1:128], f[b, 1:128]
                big = (np.abs(fa) > 1e-3 * np.abs(fa).max()) & (np.abs(fb) > 1e-3 * np.abs(fb).max())
                with np.errstate(divide="ignore", invalid="ignore"):
                    dph = np.angle(fb / fa)
                n += int(np.sum(big & (np.abs(np.abs(dph) - np.pi) < 1e-3)))
            ties += n
            tables += n > 0
        print("%-9s %-9s tables with a tie %2d/10   ties %d" % (
            name, "spectral" if name in SPECTRAL else "crossfade", tables, ties))


if __name__ == "__main__":
    main()
