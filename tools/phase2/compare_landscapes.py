#!/usr/bin/env python3
"""Cross-platform comparison of the Phase 2 preset landscapes (build/landscape_test <folder> writes landscapes.pcm:
every preset's 32 x 32 x 256 landscape as the exporter's 16-bit PCM, in preset order).

    compare_landscapes.py <a/landscapes.pcm> <b/landscapes.pcm> <a/presets.txt> [--target-lsb 1]

Reports, per preset, how many samples differ and the largest difference in PCM steps. Exit status 1 if any preset
differs by more than the target (default 1 step, the Phase 1 rule)."""
import sys

import numpy as np


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    target = 1
    if "--target-lsb" in sys.argv:
        target = int(sys.argv[sys.argv.index("--target-lsb") + 1])
        args = [a for a in args if a != str(target)]
    a = np.fromfile(args[0], dtype="<i2").astype(np.int32)
    b = np.fromfile(args[1], dtype="<i2").astype(np.int32)
    names = [line.split("\t")[0] for line in open(args[2]) if line.strip() and not line.startswith(" ")]
    per = 32 * 32 * 256
    if len(a) != len(b) or len(a) != per * len(names):
        print("size mismatch: %d, %d samples for %d presets" % (len(a), len(b), len(names)))
        return 1
    worst = 0
    for i, n in enumerate(names):
        d = np.abs(a[i * per:(i + 1) * per] - b[i * per:(i + 1) * per])
        worst = max(worst, int(d.max()))
        print("%-22s differing samples %7d of %d, largest difference %d PCM steps" % (n, int((d > 0).sum()), per,
                                                                                    int(d.max())))
    print("largest difference over every preset: %d PCM steps (target <= %d): %s" % (worst, target,
                                                                                     "PASS" if worst <= target else "FAIL"))
    return 0 if worst <= target else 1


if __name__ == "__main__":
    sys.exit(main())
