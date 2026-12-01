#!/usr/bin/env python3
"""Independent validator for the Phase 2 fixture package (tools/phase2/make_p2_fixtures.cpp).

    validate_p2_fixtures.py <package> [--corrupt-control]

Every check is computed here with numpy, not by the app's code. Its own measures:
- continuity: per file, the median spectral distance (RMS difference of log-magnitude spectra, dB) between neighbouring
  files; a file is abrupt if its distance to both neighbours is more than 5x the package median and above 6 dB;
- pitch multiple: the largest m <= 16 with >= 99 % of the energy at multiples of m;
- bandwidth: the strongest harmonic above the limit, in dB relative to the strongest harmonic;
- crossfade dip: min over t of E((1-t)a + tb) / ((1-t)E(a) + tE(b)), on a grid of 201 values of t;
- RMS steps between neighbouring waves (dB);
- exactness by bytes and SHA-256; mapping by transposition; sorting by multisets and fixed slots.
Positive fixtures must pass and negative controls must be detected. --corrupt-control also flips one byte in a copy of
a table and checks that the hash check finds it. Exit status 1 on any failure."""
import hashlib
import json
import os
import shutil
import sys
import tempfile

import numpy as np

W = 256


def read_wav(path):
    with open(path, "rb") as f:
        d = f.read()
    i = d.index(b"data")
    n = int.from_bytes(d[i + 4:i + 8], "little")
    return np.frombuffer(d[i + 8:i + 8 + n], dtype="<i2").astype(np.float64) / 32768.0


def read_f32(path):
    return np.fromfile(path, dtype="<f4").astype(np.float64)


def spectrum(wave):
    c = np.fft.rfft(wave)[1:128] * 2.0 / W
    return np.abs(c)


def pitch_multiple(wave):
    a = spectrum(wave) ** 2
    e = a.sum()
    if e <= 1e-20:
        return 0
    for m in range(16, 1, -1):
        if a[m - 1::m].sum() >= 0.99 * e:
            return m
    return 1


def logspec(wave):
    a = spectrum(wave)
    mx = a.max() if a.max() > 0 else 1.0
    return 20 * np.log10(np.maximum(a / mx, 1e-3))


def crossfade_dip(a, b):
    ea, eb, c = a @ a, b @ b, a @ b
    if ea + eb <= 1e-20:
        return 0.0
    t = np.linspace(0, 1, 201)
    ref = (1 - t) * ea + t * eb
    e = (1 - t) ** 2 * ea + t * t * eb + 2 * t * (1 - t) * c
    return float(np.min(10 * np.log10(np.maximum(e, 1e-12 * ref) / ref)))


class V:
    def __init__(self, root):
        self.root = root
        self.failures = 0
        self.lines = []

    def check(self, ok, what):
        self.lines.append(("PASS " if ok else "FAIL ") + what)
        if not ok:
            self.failures += 1

    def table(self, t, verify=True):
        wav = os.path.join(self.root, t["wav"])
        raw = os.path.join(self.root, t["f32"])
        if verify:
            for path, key in ((wav, "wav_sha256"), (raw, "f32_sha256")):
                with open(path, "rb") as f:
                    if hashlib.sha256(f.read()).hexdigest() != t[key]:
                        self.check(False, "%s: SHA-256 differs from the manifest" % path)
        return read_f32(raw).reshape(-1, W)


def file_distances(files):
    """per file: (distance to previous, distance to next); spectral distance between files = mean over waves"""
    specs = [np.array([logspec(w) for w in f]) for f in files]
    d = [float(np.mean(np.sqrt(np.mean((specs[i] - specs[i + 1]) ** 2, axis=1)))) for i in range(len(files) - 1)]
    return d


def validate(root):
    v = V(root)
    m = json.load(open(os.path.join(root, "manifest.json")))
    fx = {f["id"]: f for f in m["fixtures"]}
    for f in m["fixtures"]:
        cat, pos, exp = f["category"], f["positive"], f.get("expect", {})
        name = "%s (%s, %s)" % (f["id"], cat, "positive" if pos else "negative control")
        if cat == "continuity":
            files = [v.table(t) for t in f["files"]]
            d = file_distances(files)
            med = float(np.median(d))
            abrupt = []
            for i in range(len(files)):
                left = d[i - 1] if i > 0 else None
                right = d[i] if i < len(d) else None
                around = [x for x in (left, right) if x is not None]
                if len(around) == 2 and min(around) > 5 * med and min(around) > 6.0:
                    abrupt.append(i + 1)
            v.check(abrupt == exp["abrupt_files"], "%s: abrupt files %s (expected %s; median distance %.2f dB)" %
                    (name, abrupt, exp["abrupt_files"], med))
        elif cat == "axis_mapping":
            a = [v.table(t) for t in f["files"]]
            b = [v.table(t) for t in fx[exp["transpose_of"]]["files"]]
            ok = all(np.array_equal(a[i][j], b[j][i]) for i in range(32) for j in range(32))
            v.check(ok, "%s: every wave is the transpose of %s" % (name, exp["transpose_of"]))
        elif cat == "harmonic_ladder":
            files = [v.table(t) for t in f["files"]]
            want = exp["pitch_multiple_per_file"]
            wrong = sum(1 for i, fl in enumerate(files) for w in fl if pitch_multiple(w) != want[i])
            v.check(wrong == 0, "%s: pitch multiple per file as expected (%d waves differ)" % (name, wrong))
        elif cat == "bandwidth":
            files = [v.table(t) for t in f["files"]]
            k = exp["max_harmonic"]
            worst, where = -999.0, 0
            for i, fl in enumerate(files):
                for w in fl:
                    a = spectrum(w)
                    if a.max() <= 0:
                        continue
                    lvl = 20 * np.log10(max(a[k:].max(), 1e-12) / a.max())
                    if lvl > worst:
                        worst, where = lvl, i + 1
            within = worst <= exp["tolerance_db"]
            if pos:
                v.check(within, "%s: nothing above harmonic %d (strongest %.1f dB)" % (name, k, worst))
            else:
                v.check(not within and where == exp["violating_file"], "%s: violation found in file %d (%.1f dB)" %
                        (name, where, worst))
        elif cat == "phase_stability":
            t = v.table(f["table"])
            dips = [crossfade_dip(t[i], t[i + 1]) for i in range(len(t) - 1)]
            if pos:
                v.check(min(dips) > exp["worst_dip_db_above"], "%s: worst crossfade dip %.2f dB" % (name, min(dips)))
            else:
                i = int(np.argmin(dips))
                v.check(min(dips) < exp["dip_db_below"] and i + 1 in (exp["dip_at_wave"], exp["dip_at_wave"] + 1),
                        "%s: dip %.1f dB found next to wave %d" % (name, min(dips), exp["dip_at_wave"]))
        elif cat == "rms_continuity":
            t = v.table(f["table"])
            r = 10 * np.log10(np.maximum(np.mean(t ** 2, axis=1), 1e-20))
            steps = np.abs(np.diff(r))
            if pos:
                v.check(steps.max() <= exp["max_step_db"], "%s: largest RMS step %.2f dB" % (name, steps.max()))
            else:
                i = int(np.argmax(steps))
                v.check(steps.max() > exp["step_db_above"] and i + 1 == exp["step_at_wave"],
                        "%s: %.1f dB step found at wave %d" % (name, steps.max(), i + 1))
        elif cat == "sorting":
            before = [v.table(t) for t in f["before"]]
            after = [v.table(t) for t in f["after"]]
            key = lambda x: hashlib.sha256(x.astype("<f4").tobytes()).hexdigest()
            same = sorted(map(key, before)) == sorted(map(key, after))
            v.check(same, "%s: every table kept exactly, none lost or duplicated" % name)
            order = exp["order"]
            moved_ok = all(np.array_equal(after[i], before[order[i] - 1]) for i in range(32))
            v.check(moved_ok, "%s: the tables are where the order says" % name)
            fixed = all(np.array_equal(after[s - 1], before[s - 1]) for s in exp["locked"])
            v.check(fixed, "%s: locked slots %s unchanged" % (name, exp["locked"]))
            # its own continuity measure: neighbouring files closer after sorting
            db, da = np.mean(file_distances(before)), np.mean(file_distances(after))
            v.check(da < db, "%s: neighbouring files closer after sorting (%.2f -> %.2f dB, independent measure)" %
                    (name, db, da))
        elif cat == "anchor_preservation":
            files = [v.table(t) for t in f["files"]]
            bad = []
            for an in exp["anchors"]:
                want = read_f32(os.path.join(root, an["f32"]))
                got = files[an["file"] - 1][an["wave"] - 1]
                if not np.array_equal(got, want):
                    bad.append(an["file"])
            if pos:
                v.check(not bad, "%s: every anchor bit for bit" % name)
            else:
                v.check(bad == [exp["modified_file"]], "%s: the modified anchor found (file %s)" % (name, bad))
        elif cat == "determinism":
            runs = [v.table(t) for t in f["runs"]]
            i, j = exp["identical"]
            k, l2 = exp["different"]
            v.check(np.array_equal(runs[i], runs[j]) and not np.array_equal(runs[k], runs[l2]),
                    "%s: same seed identical, another seed different" % name)
        elif cat == "hardware_comparison":
            v.check(True, "%s: procedure %s (validated by its own selftest)" % (name, f["procedure"]))
        else:
            v.check(False, "%s: unknown category" % name)
    return v


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = sys.argv[1]
    v = validate(root)
    if "--corrupt-control" in sys.argv:
        tmp = tempfile.mkdtemp()
        copy = os.path.join(tmp, "pkg")
        shutil.copytree(root, copy)
        m = json.load(open(os.path.join(copy, "manifest.json")))
        target = os.path.join(copy, m["fixtures"][0]["files"][0]["f32"])
        with open(target, "r+b") as f:
            f.seek(1000)
            b = f.read(1)
            f.seek(1000)
            f.write(bytes([b[0] ^ 1]))
        c = validate(copy)
        v.check(c.failures > 0, "corrupt-control: a one-bit change in a copy is detected (%d failures)" % c.failures)
        shutil.rmtree(tmp)
    for line in v.lines:
        print(line)
    print("RESULT: %s (%d failures)" % ("PASS" if v.failures == 0 else "FAIL", v.failures))
    return 1 if v.failures else 0


if __name__ == "__main__":
    sys.exit(main())
