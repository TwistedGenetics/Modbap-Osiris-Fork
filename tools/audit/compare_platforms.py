#!/usr/bin/env python3
"""Compares the generator's 2048-point table dumps from two platforms (for example the Mac CI runner and Linux).

Usage: compare_platforms.py <tables_A.bin> <tables_B.bin> [label A] [label B]

Both files come from tools/audit/dump_tables (run_audit.sh leaves one at build/audit/tables_2048.bin; the Mac CI run
pushes tables_2048_macos.bin.gz to ci-results/<branch>). Reports, per recipe, the largest float difference and how many
tables would export different 16-bit samples. Needs numpy.
"""
import sys

import numpy as np

NAMES = "Sub Reese Neuro Wobble Hoover Stab Acid Warm Glassy Evolving Talking Bell Pluck Sync Fold Choir Strings".split()


def to16(x):
    # As the exporter writes them: scaled by 32767, rounded, clipped
    return np.clip(np.round(x * 32767.0), -32768, 32767).astype(np.int32)


def main():
    a = np.fromfile(sys.argv[1], dtype=np.float32).reshape(17, 10, 2, 32, 256)
    b = np.fromfile(sys.argv[2], dtype=np.float32).reshape(17, 10, 2, 32, 256)
    la = sys.argv[3] if len(sys.argv) > 3 else "A"
    lb = sys.argv[4] if len(sys.argv) > 4 else "B"
    print("%s vs %s: 17 recipes x 10 seeds x 2 settings = 340 tables" % (la, lb))
    print("%-9s %12s %14s %24s" % ("recipe", "max |diff|", "max 16-bit LSBs", "tables differing in 16-bit"))
    total = 0
    for i, name in enumerate(NAMES):
        diff = np.abs(a[i] - b[i]).max()
        lsb = np.abs(to16(a[i]) - to16(b[i])).max(axis=(2, 3))
        differing = int((lsb > 0).sum())
        total += differing
        print("%-9s %12.2e %14d %18d/20" % (name, diff, int(lsb.max()), differing))
    print("tables whose exported 16-bit samples differ: %d of 340" % total)


if __name__ == "__main__":
    main()
