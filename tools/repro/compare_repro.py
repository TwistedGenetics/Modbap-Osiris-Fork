#!/usr/bin/env python3
"""Measures how far apart two runs of tools/repro/repro_tables are (independent review response 02, D4).

Usage: compare_repro.py <a.bin> <a-manifest.txt> <b.bin> <b-manifest.txt> [--label-a X] [--label-b Y] [--target-lsb N]

For each table it measures, on the samples as exported (16-bit, scaled by 32767, rounded, clipped):
  - maximum error, in 16-bit steps
  - RMS error, in 16-bit steps
  - spectral error: the largest difference in any harmonic's level (1-127), in dB relative to full scale
  - samples outside the target (default +-1 step)
and summarises them per recipe, separately for clean tables and for vintage tables (S950, SP-1200, Crush). Vintage
quantisation turns a rounding-sized difference that sits on a level boundary into a whole 12-bit or 8-bit level (16 or
256 steps of 16-bit), so those are reported as level flips and the target applies to clean tables only. With
--target-lsb, exits with 1 if any clean-table sample is outside the target. Needs numpy.
"""
import argparse
import math
import sys
from collections import OrderedDict

import numpy as np

N = 256


def load(binary, manifest):
    names, counts = [], []
    with open(manifest) as f:
        for line in f:
            name, waves, _hash = line.split()
            names.append(name)
            counts.append(int(waves))
    data = np.fromfile(binary, dtype=np.float32)
    if data.size != sum(counts) * N:
        sys.exit("%s: %d samples, manifest says %d" % (binary, data.size, sum(counts) * N))
    tables, pos = OrderedDict(), 0
    for name, waves in zip(names, counts):
        tables[name] = data[pos:pos + waves * N].reshape(waves, N)
        pos += waves * N
    return tables


def to16(x):
    return np.clip(np.round(x.astype(np.float64) * 32767.0), -32768, 32767)


def db(x):
    return 20.0 * math.log10(x) if x > 0 else float("-inf")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a_bin")
    ap.add_argument("a_manifest")
    ap.add_argument("b_bin")
    ap.add_argument("b_manifest")
    ap.add_argument("--label-a", default="A")
    ap.add_argument("--label-b", default="B")
    ap.add_argument("--target-lsb", type=int, default=None)
    ap.add_argument("--details", type=int, default=3, help="clean tables outside the target to diagnose in detail")
    ap.add_argument("--explain-vintage", type=int, default=0,
                    help="OS-019: explain up to N vintage waves whose differences aren't whole quantisation levels")
    args = ap.parse_args()
    a = load(args.a_bin, args.a_manifest)
    b = load(args.b_bin, args.b_manifest)
    if list(a.keys()) != list(b.keys()):
        sys.exit("the two runs don't contain the same tables")

    clean = [n for n in a if not is_vintage(n)]
    vintage = [n for n in a if is_vintage(n)]
    target = args.target_lsb if args.target_lsb is not None else 1
    outside = report(a, b, clean, target, "%s vs %s, clean tables" % (args.label_a, args.label_b))
    details(a, b, clean, target, args.details)
    if vintage:
        print()
        report(a, b, vintage, target, "%s vs %s, vintage tables (quantised on purpose)" % (args.label_a, args.label_b))
        level_check(a, b, vintage, target)
        if args.explain_vintage:
            explain_vintage(a, b, vintage, target, args.explain_vintage)
    if args.target_lsb is not None and outside > 0:
        print("TARGET MISSED: %d clean-table samples differ by more than %d step(s)" % (outside, target))
        sys.exit(1)
    if args.target_lsb is not None:
        print("Target met: every clean-table sample within +-%d step(s)" % target)


def details(a, b, names, target, limit):
    """Where a clean table misses the target: per-wave float differences, and the harmonics that differ most"""
    shown = 0
    for name in names:
        qa, qb = to16(a[name]), to16(b[name])
        if not (np.abs(qa - qb) > target).any() or shown >= limit:
            continue
        shown += 1
        diff = np.abs(a[name].astype(np.float64) - b[name].astype(np.float64)) * 32767.0
        print()
        print("Detail: %s" % name)
        print("  per-wave max float difference, in 16-bit steps:")
        print("  " + " ".join("%.2f" % x for x in diff.max(axis=1)))
        w = int(np.argmax(diff.max(axis=1)))
        fa = np.fft.rfft(a[name][w].astype(np.float64))
        fb = np.fft.rfft(b[name][w].astype(np.float64))
        delta = np.abs(fa - fb)[1:128] / (N / 2) * 32767.0
        top = np.argsort(-delta)[:6] + 1
        print("  wave %d: peak %.6f vs %.6f; harmonics differing most (k: level A, level B, phase A, phase B, |difference| in steps):"
              % (w, np.abs(a[name][w]).max(), np.abs(b[name][w]).max()))
        for k in top:
            print("    %3d: %.6f %.6f %+.6f %+.6f %.2f" % (k, abs(fa[k]) / (N / 2), abs(fb[k]) / (N / 2), np.angle(fa[k]),
                                                   np.angle(fb[k]), delta[k - 1]))


def level_size(wave):
    """A vintage wave's quantisation level in 16-bit steps: the largest common divisor of the gaps between its distinct
    values (a wave may never use two neighbouring levels, so its smallest gap can be several levels)"""
    values = np.unique(wave.astype(np.float64) * 32767.0)
    gaps = np.diff(values)
    gaps = gaps[gaps > 1e-3]
    if gaps.size == 0:
        return None
    smallest = gaps.min()
    for m in range(1, 17):
        step = smallest / m
        ratios = gaps / step
        if np.all(np.abs(ratios - np.round(ratios)) < 0.1):  # a tenth of a level; float levels wobble slightly after DC removal
            return float(step)
    return None


def level_check(a, b, names, target):
    """Vintage differences beyond the target should be whole quantisation levels (review response 03, M1-3). Each wave's
    level size is measured from its own samples: the smallest gap between its distinct 16-bit values."""
    whole = other = 0
    most_levels = 0
    worst = None
    for name in names:
        qa, qb = to16(a[name]), to16(b[name])
        for w in range(qa.shape[0]):
            d = qa[w] - qb[w]
            big = np.abs(d) > target
            if not big.any():
                continue
            step = level_size(a[name][w])
            if step is None:
                other += int(big.sum())
                continue
            for x in d[big]:
                levels = round(abs(x) / step)
                if levels >= 1 and abs(abs(x) - levels * step) <= 1.5 + 0.02 * levels * step:
                    whole += 1
                    most_levels = max(most_levels, levels)
                else:
                    other += 1
                    worst = (name, w, float(x), step)
    print("Vintage differences beyond +-%d step(s): %d are whole quantisation levels (at most %d level%s), %d are not" % (
        target, whole, most_levels, "" if most_levels == 1 else "s", other))
    if worst:
        print("  example not a whole level: %s wave %d, difference %.0f steps, level size %.1f steps" % worst)


def explain_vintage(a, b, names, target, limit):
    """OS-019: for every vintage wave with a difference beyond the target that isn't a whole quantisation level, which
    of these it is:
      grid   - the classifier couldn't find the wave's quantisation grid (level_size gave None), so nothing was judged
      gain   - the two waves differ by an overall gain (the per-wave peak normalisation after quantisation scaled them
               differently, e.g. because the peak sample landed on a different level): b = s a, with the residual within
               the target once the gain is taken out
      levels+offset - whole levels once one offset shared by the whole wave is taken out (the DC removal after
               quantisation moves every sample when some cross a level)
      other  - neither
    """
    counts = OrderedDict([("grid", 0), ("gain", 0), ("levels+offset", 0), ("other", 0)])
    shown = 0
    for name in names:
        qa, qb = to16(a[name]), to16(b[name])
        for w in range(qa.shape[0]):
            d = qa[w] - qb[w]
            big = np.abs(d) > target
            if not big.any():
                continue
            step = level_size(a[name][w])
            if step is not None:
                levels = np.round(np.abs(d[big]) / step)
                if np.all((levels >= 1) & (np.abs(np.abs(d[big]) - levels * step) <= 1.5 + 0.02 * levels * step)):
                    continue  # whole levels: not part of OS-019
            x, y = a[name][w].astype(np.float64), b[name][w].astype(np.float64)
            s = float(np.dot(x, y) / max(np.dot(x, x), 1e-30))
            residual = np.abs(np.round(y * 32767.0) - np.round(s * x * 32767.0))
            # A shared offset: after quantisation the wave's mean is taken out and it is normalised again, so when samples
            # cross a level every sample of the wave also moves by the same small amount
            offset_ok = False
            if step is not None:
                c = float(np.median(d))
                r = np.abs(d - c)
                lv = np.round(r / step)
                offset_ok = bool(np.all(np.abs(r - lv * step) <= 1.5 + 0.02 * lv * step))
            if step is None:
                kind = "grid"
            elif abs(s - 1.0) > 1e-6 and residual.max() <= target + 1:
                kind = "gain"
            elif offset_ok:
                kind = "levels+offset"
            else:
                kind = "other"
            counts[kind] += int(big.sum())
            if shown < limit:
                shown += 1
                print("  OS-019 %s wave %d: %s; %d samples beyond +-%d, largest %d steps; level %s; gain b/a %.7f "
                      "(%.1f ppm); after the gain the largest difference is %d steps; peaks %.6f / %.6f"
                      % (name, w, kind, int(big.sum()), target, int(np.abs(d).max()),
                         "n/a" if step is None else "%.2f steps" % step, s, (s - 1.0) * 1e6, int(residual.max()),
                         np.abs(x).max(), np.abs(y).max()))
    print("OS-019 vintage differences that aren't whole levels, by cause: " +
          ", ".join("%s %d" % kv for kv in counts.items()))


def is_vintage(name):
    return name.rsplit("/", 1)[-1] in ("s950", "sp1200", "crush")


def report(a, b, names, target, title):
    per_recipe = OrderedDict()
    worst_tables = []
    total_samples = total_outside = identical = 0
    for name in names:
        qa, qb = to16(a[name]), to16(b[name])
        err = np.abs(qa - qb)
        max_err = float(err.max())
        rms_err = float(math.sqrt(np.mean((qa - qb) ** 2)))
        la = np.abs(np.fft.rfft(a[name].astype(np.float64), axis=-1))[:, 1:128] / (N / 2)
        lb = np.abs(np.fft.rfft(b[name].astype(np.float64), axis=-1))[:, 1:128] / (N / 2)
        spec = float(np.abs(la - lb).max())
        n_out = int((err > target).sum())
        total_samples += err.size
        total_outside += n_out
        identical += max_err == 0
        recipe = name.split("/")[0]
        r = per_recipe.setdefault(recipe, dict(tables=0, identical=0, max=0.0, rms=0.0, spec=0.0, outside=0, bad=0))
        r["tables"] += 1
        r["identical"] += max_err == 0
        r["max"] = max(r["max"], max_err)
        r["rms"] = max(r["rms"], rms_err)
        r["spec"] = max(r["spec"], spec)
        r["outside"] += n_out
        r["bad"] += n_out > 0
        worst_tables.append((max_err, name, rms_err, spec, n_out))

    print("%s: %d tables, %d samples" % (title, len(names), total_samples))
    print("Errors on the exported 16-bit samples; spectral error = largest harmonic-level difference, dB re full scale")
    print("%-9s %7s %9s %9s %10s %11s %12s %13s" % ("recipe", "tables", "identical", "max LSB", "RMS LSB",
                                                     "spectral dB", "samples >%d" % target, "tables >%d" % target))
    for recipe, r in per_recipe.items():
        print("%-9s %7d %9d %9d %10.3f %11.1f %12d %13d" % (recipe, r["tables"], r["identical"], r["max"], r["rms"],
                                                             db(r["spec"]), r["outside"], r["bad"]))
    print("total: %d of %d tables identical; %d samples outside +-%d step(s) in %d tables" % (
        identical, len(names), total_outside, target, sum(r["bad"] for r in per_recipe.values())))
    worst_tables.sort(reverse=True)
    print("largest differences:")
    for max_err, name, rms_err, spec, outside in worst_tables[:8]:
        print("  %-34s max %6d LSB  RMS %8.3f LSB  spectral %6.1f dB  outside %d" % (name, max_err, rms_err, db(spec), outside))
    return total_outside


if __name__ == "__main__":
    main()
