#!/usr/bin/env python3
"""Reference WavPak analysis (Phase 2, P2-7; spec section 13). Statistics only: no samples are stored or copied.

    reference_analysis.py analyse <wavpak folder> <out folder>
        Reads <folder>/Osiris/A..D (or A..D directly). Writes <out>/reference.json (per bank and per file:
        spectral distribution, fundamental energy, relative-phase spread, wave-axis progression, file-axis continuity,
        RMS variation, harmonic relationships) and <out>/suggested.xyprofile: an OSIRIS INTELLIGENCE profile whose
        base values are set from the statistics (Designer: Load Profile File). Neither file contains audio.

    reference_analysis.py check <reference folder> <generated folder> [--threshold 0.999]
        Near-copy refusal: every generated wave is compared with every reference wave (magnitude spectra first, then
        the best circular alignment). Any pair at or above the threshold is reported and the exit status is 1, so a
        generated product can't carry a reference table (or a shifted copy of one) without authorisation.

Use only WavPaks you are entitled to analyse. Nothing here redistributes their content."""
import json
import os
import re
import sys

import numpy as np

W = 256


def read_wav(path):
    with open(path, "rb") as f:
        d = f.read()
    pos, fmt, data = 12, None, None
    while pos + 8 <= len(d):
        cid, size = d[pos:pos + 4], int.from_bytes(d[pos + 4:pos + 8], "little")
        body = d[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            fmt = (int.from_bytes(body[0:2], "little"), int.from_bytes(body[2:4], "little"),
                   int.from_bytes(body[14:16], "little"))
        elif cid == b"data":
            data = body
        pos += 8 + size + (size & 1)
    tag, ch, bits = fmt
    if tag == 3:
        x = np.frombuffer(data[:len(data) // 4 * 4], dtype="<f4").astype(np.float64)
    elif bits == 16:
        x = np.frombuffer(data[:len(data) // 2 * 2], dtype="<i2").astype(np.float64) / 32768.0
    elif bits == 24:
        b = np.frombuffer(data[:len(data) // 3 * 3], dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        x = np.where(v >= 1 << 23, v - (1 << 24), v).astype(np.float64) / 8388608.0
    else:
        x = np.frombuffer(data[:len(data) // 4 * 4], dtype="<i4").astype(np.float64) / 2147483648.0
    x = x.reshape(-1, ch)[:, 0]
    n = len(x) // W
    return x[:n * W].reshape(n, W)


def bank_files(root):
    base = os.path.join(root, "Osiris") if os.path.isdir(os.path.join(root, "Osiris")) else root
    banks = {}
    for b in "ABCD":
        d = os.path.join(base, b)
        if not os.path.isdir(d):
            continue
        files = [f for f in os.listdir(d) if f.lower().endswith(".wav") and not f.startswith("._")]
        def slot(name):
            m = re.search(r"_(\d+)\.wav$", name, re.I)
            return int(m.group(1)) if m else 999
        files.sort(key=lambda f: (slot(f), f))
        banks[b] = [os.path.join(d, f) for f in files]
    return banks


def spec(waves):
    c = np.fft.rfft(waves, axis=-1)[..., 1:128] * 2.0 / W
    return np.abs(c), np.angle(c)


def logspec(a):
    mx = np.maximum(a.max(axis=-1, keepdims=True), 1e-12)
    return 20 * np.log10(np.maximum(a / mx, 1e-3))


def file_stats(waves):
    a, ph = spec(waves)
    e = (a ** 2).sum(axis=1)
    k = np.arange(1, 128)
    with np.errstate(invalid="ignore", divide="ignore"):
        cen = np.where(e > 0, (a ** 2 @ k) / e, 0)
        fund = np.where(e > 0, a[:, 0] ** 2 / e, 0)
    rms = 10 * np.log10(np.maximum(np.mean(waves ** 2, axis=1), 1e-20))
    # relative phase of harmonics 2..8 against the fundamental, where both are within 40 dB of the strongest
    rel = []
    for i in range(len(waves)):
        if a[i].max() <= 0 or a[i, 0] < 0.01 * a[i].max():
            continue
        for h in range(2, 9):
            if a[i, h - 1] >= 0.01 * a[i].max():
                rel.append(float(np.angle(np.exp(1j * (ph[i, h - 1] - h * ph[i, 0])))))
    ls = logspec(a)
    steps = np.sqrt(np.mean(np.diff(ls, axis=0) ** 2, axis=1)) if len(waves) > 1 else np.zeros(1)
    pitch = []
    for i in range(len(waves)):
        p2 = a[i] ** 2
        m = 1
        for mm in range(16, 1, -1):
            if p2.sum() > 0 and p2[mm - 1::mm].sum() >= 0.99 * p2.sum():
                m = mm
                break
        pitch.append(m)
    return {
        "waves": int(len(waves)),
        "centroid_mean": float(np.mean(cen)), "centroid_first": float(cen[0]), "centroid_last": float(cen[-1]),
        "fundamental_share_mean": float(np.mean(fund)),
        "rms_db_mean": float(np.mean(rms)), "rms_db_range": float(np.ptp(rms)),
        "wave_axis_step_median_db": float(np.median(steps)), "wave_axis_step_max_db": float(np.max(steps)),
        "relative_phase_spread": float(np.std(rel)) if rel else None,
        "pitch_multiples": {str(m): pitch.count(m) for m in sorted(set(pitch))},
    }, a


def analyse(root, out):
    os.makedirs(out, exist_ok=True)
    banks = bank_files(root)
    report = {"source": os.path.basename(os.path.abspath(root)), "contains_audio": False, "banks": {}}
    all_mean = []
    for b, files in banks.items():
        fs, mags = [], []
        for path in files:
            waves = read_wav(path)
            st, a = file_stats(waves)
            st["file"] = os.path.basename(path)
            fs.append(st)
            mags.append(a)
            all_mean.append((a ** 2).mean(axis=0))
        # file-axis continuity: neighbouring files, wave by wave (resampled to the shorter)
        cont = []
        for i in range(len(mags) - 1):
            n = min(len(mags[i]), len(mags[i + 1]))
            cont.append(float(np.mean(np.sqrt(np.mean((logspec(mags[i][:n]) - logspec(mags[i + 1][:n])) ** 2, axis=1)))))
        report["banks"][b] = {
            "files": fs,
            "file_axis_step_median_db": float(np.median(cont)) if cont else None,
            "file_axis_step_max_db": float(np.max(cont)) if cont else None,
            "wave_axis_step_median_db": float(np.median([f["wave_axis_step_median_db"] for f in fs])) if fs else None,
            "rms_db_range_median": float(np.median([f["rms_db_range"] for f in fs])) if fs else None,
        }
    # suggested profile: tilt from the average spectrum's slope (dB per octave), bandwidth from the 99.9 % energy
    # harmonic, brightness from the 85 % roll-off harmonic
    p = np.mean(all_mean, axis=0) if all_mean else np.ones(127)
    k = np.arange(1, 128)
    keep = p > p.max() * 1e-6
    slope = float(np.polyfit(np.log2(k[keep]), 10 * np.log10(p[keep]), 1)[0]) if keep.sum() > 2 else 0.0
    cum = np.cumsum(p) / p.sum()
    roll = int(np.searchsorted(cum, 0.85) + 1)
    bw = int(min(127, np.searchsorted(cum, 0.999) + 1))
    tilt = float(np.clip(slope + 6.0, -12, 6))  # relative to a saw's -6 dB/oct
    bright = float(np.clip((np.log2(max(roll, 2)) - 1) / 6, 0, 1))
    report["suggested"] = {"tilt_db_per_octave": tilt, "brightness": bright, "bandwidth": bw,
                           "spectral_slope_db_per_octave": slope, "rolloff_harmonic": roll}
    with open(os.path.join(out, "reference.json"), "w") as f:
        json.dump(report, f, indent=1)
    prof = ["xy-profile 1", "name Reference: %s" % report["source"],
            "base tilt %.4f" % tilt, "base brightness %.4f" % bright, "base rolloff 0", "base shape 2",
            "axis x 0 4", "assign x brightness %.4f %.4f 0 3 4 0 1 0.5" % (max(0, bright - 0.3), min(1, bright + 0.2)),
            "axis y 0 4", "assign y movement 0 0.5 0 3 4 0 1 0.5",
            "bandwidth %d" % bw, "transition 4 0 4 4 1 1 1 8", "end"]
    with open(os.path.join(out, "suggested.xyprofile"), "w") as f:
        f.write("\n".join(prof) + "\n")
    print("analysed %d banks; tilt %.2f dB/oct, brightness %.2f, bandwidth %d -> %s" % (len(banks), tilt, bright, bw, out))
    return report


def all_waves(root):
    out, names = [], []
    for b, files in bank_files(root).items():
        for path in files:
            w = read_wav(path)
            for i in range(len(w)):
                out.append(w[i])
                names.append("%s wave %d" % (os.path.basename(path), i + 1))
    return np.array(out), names


def check(ref_root, gen_root, threshold=0.999):
    R, rn = all_waves(ref_root)
    G, gn = all_waves(gen_root)
    ra, _ = spec(R)
    ga, _ = spec(G)
    rn_ = ra / np.maximum(np.linalg.norm(ra, axis=1, keepdims=True), 1e-12)
    gn_ = ga / np.maximum(np.linalg.norm(ga, axis=1, keepdims=True), 1e-12)
    # only distinctive reference waves count: at least 6 harmonics within 40 dB of the strongest. A sine, or a sine with
    # a marker or two, is common property and matches anything simple.
    distinctive = (ra >= 0.01 * np.maximum(ra.max(axis=1, keepdims=True), 1e-12)).sum(axis=1) >= 6
    rn_ = rn_ * distinctive[:, None]
    found = []
    RF = np.fft.rfft(R - R.mean(axis=1, keepdims=True), axis=1)
    Rn = np.linalg.norm(R - R.mean(axis=1, keepdims=True), axis=1)
    for i in range(0, len(G), 256):
        sim = gn_[i:i + 256] @ rn_.T  # magnitude-spectrum cosine: shift-invariant, a fast first filter
        for gi, ri in zip(*np.nonzero(sim >= threshold)):
            g = G[i + gi] - G[i + gi].mean()
            gnorm = np.linalg.norm(g)
            if gnorm <= 0 or Rn[ri] <= 0:
                continue
            xc = np.fft.irfft(np.conj(RF[ri]) * np.fft.rfft(g), W)
            c = float(xc.max() / (gnorm * Rn[ri]))
            if c >= threshold:
                found.append((gn[i + gi], rn[ri], c))
    for g, r, c in found[:20]:
        print("NEAR COPY: %s matches reference %s (correlation %.5f)" % (g, r, c))
    print("%d generated waves checked against %d reference waves (%d distinctive): %d near copies (threshold %.4f)" %
          (len(G), len(R), int(distinctive.sum()), len(found), threshold))
    return found


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "analyse":
        analyse(sys.argv[2], sys.argv[3])
    elif len(sys.argv) >= 4 and sys.argv[1] == "check":
        t = float(sys.argv[sys.argv.index("--threshold") + 1]) if "--threshold" in sys.argv else 0.999
        sys.exit(1 if check(sys.argv[2], sys.argv[3], t) else 0)
    else:
        print(__doc__)
        sys.exit(2)
