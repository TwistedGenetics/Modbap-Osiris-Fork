#!/usr/bin/env python3
"""Analyses recordings of the Osiris playing the diagnostic WavPak (docs/phase2/HARDWARE_MEASUREMENT.md).

    analyse.py analyse <recording.wav> <steps.csv> <diagnostic folder> <results folder>
    analyse.py selftest <diagnostic folder>

The steps CSV has one row per held setting (header required):
    start_s,end_s,bank,file,test,x_volts,y_volts,note_hz,setting,comment
- start_s, end_s: where the setting is held in the recording (seconds); the first 0.25 s of each is skipped.
- bank, file: the bank (A-D) and the file the module was set to (if known; may be empty for sweeps).
- test: a label; rows of a sweep share one, e.g. "M1-X" (X CV stepped, Y fixed) or "M1-Y".
- x_volts, y_volts: the voltages measured at the Wave X / Wave Y inputs (with the knob position noted in setting).
- note_hz: the oscillator frequency set with V/Oct (tuned on a sine) - used as f0 for every harmonic measurement.

Writes per-step harmonic levels, marker positions and the M1/M2/M3/M4 summaries. Nothing here claims anything
about the module that the recording doesn't show; the summary states the fit quality of every conclusion.

selftest simulates recordings from the pack under known hypotheses (X = file or X = wave; linear, equal-power or
stepped crossfades) and checks that the analysis recovers each one: positive and negative controls for the method.
"""
import csv
import json
import math
import os
import struct
import sys

import numpy as np

N = 32
W = 256


# ----------------------------------------------------------------------------------------------------------------------
# WAV input/output (PCM 16/24/32-bit and 32-bit float; first channel)

def read_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError(path + ": not a WAV file")
    pos, fmt, raw = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
            if fmt[0] == 0xFFFE and len(body) >= 26:  # WAVE_FORMAT_EXTENSIBLE: the sub-format's first two bytes
                fmt = (struct.unpack("<H", body[24:26])[0],) + fmt[1:]
        elif cid == b"data":
            raw = body
        pos += 8 + size + (size & 1)
    if fmt is None or raw is None:
        raise ValueError(path + ": no fmt or data chunk")
    tag, ch, rate, _, _, bits = fmt
    if tag == 3 and bits == 32:
        x = np.frombuffer(raw[:len(raw) // 4 * 4], dtype="<f4").astype(np.float64)
    elif tag == 1 and bits == 16:
        x = np.frombuffer(raw[:len(raw) // 2 * 2], dtype="<i2").astype(np.float64) / 32768.0
    elif tag == 1 and bits == 24:
        b = np.frombuffer(raw[:len(raw) // 3 * 3], dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        v = np.where(v >= 1 << 23, v - (1 << 24), v)
        x = v.astype(np.float64) / 8388608.0
    elif tag == 1 and bits == 32:
        x = np.frombuffer(raw[:len(raw) // 4 * 4], dtype="<i4").astype(np.float64) / 2147483648.0
    else:
        raise ValueError(path + ": unsupported format %d/%d bits" % (tag, bits))
    return x.reshape(-1, ch)[:, 0], rate


def write_wav_float(path, x, rate):
    data = np.asarray(x, dtype="<f4").tobytes()
    head = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 3, 1, rate,
                                                                                     rate * 4, 4, 32)
    with open(path, "wb") as f:
        f.write(head + b"data" + struct.pack("<I", len(data)) + data)


def read_table(path):
    x, _ = read_wav(path)
    return x[:N * W].reshape(N, W)


# ----------------------------------------------------------------------------------------------------------------------
# Measurement

def spectrum(segment, rate):
    win = np.hanning(len(segment))
    n = 1 << int(math.ceil(math.log2(max(len(segment), 1 << 16)) + 1))
    mag = np.abs(np.fft.rfft(segment * win, n)) * 2.0 / np.sum(win)
    return mag, rate / n


def harmonic_levels(mag, df, f0, hmax):
    """Linear amplitude of harmonics 1..hmax (peak within +-0.5 % or +-2 bins of h f0); 0 above Nyquist"""
    out = np.zeros(hmax + 1)
    nyq = df * (len(mag) - 1)
    for h in range(1, hmax + 1):
        f = h * f0
        if f >= nyq * 0.98:
            break
        tol = max(2.0, 0.005 * f / df)
        lo, hi = int(max(0, f / df - tol)), int(min(len(mag) - 1, f / df + tol + 1))
        out[h] = mag[lo:hi + 1].max()
    return out


def refine_f0(mag, df, note):
    """The strongest peak within +-3 % of a harmonic 1..8 of the note, divided by that harmonic"""
    best, bestf = 0.0, note
    for h in range(1, 9):
        f = h * note
        lo, hi = int(f * 0.97 / df), int(f * 1.03 / df) + 1
        if hi >= len(mag):
            break
        i = lo + int(np.argmax(mag[lo:hi + 1]))
        if mag[i] > best:
            # parabolic interpolation of the peak
            if 0 < i < len(mag) - 1:
                a, b, c = mag[i - 1], mag[i], mag[i + 1]
                d = 0.5 * (a - c) / (a - 2 * b + c) if (a - 2 * b + c) != 0 else 0.0
            else:
                d = 0.0
            best, bestf = mag[i], (i + d) * df / h
    return bestf


def inharmonic_ratio(mag, df, f0):
    """Energy more than 1.5 % away from every harmonic of f0, relative to the total (aliasing, images, noise)"""
    f = np.arange(len(mag)) * df
    h = np.maximum(1.0, np.round(f / f0))
    near = np.abs(f - h * f0) <= 0.015 * h * f0
    e = mag ** 2
    tot = e[f > 0.5 * f0].sum()
    return float(e[(~near) & (f > 0.5 * f0)].sum() / tot) if tot > 0 else 0.0


def marker_position(levels, first, count):
    """Neighbouring pair of the strongest markers in a family (harmonics first..first+count-1): index (0-based),
    the linear-amplitude fraction and the equal-power fraction toward the next, and both levels"""
    a = levels[first:first + count]
    i = int(np.argmax(a))
    # the stronger neighbour decides the pair
    left = a[i - 1] if i > 0 else -1.0
    right = a[i + 1] if i < count - 1 else -1.0
    j = i - 1 if left > right else i
    j = max(0, min(count - 2, j))
    p, q = a[j], a[j + 1]
    lin = q / (p + q) if p + q > 0 else 0.0
    ep = 2.0 / math.pi * math.atan2(q, p)
    return {"index": j, "lin": lin, "ep": ep, "a": float(p), "b": float(q), "peak": i, "max": float(a[i])}


def db(x, ref=1.0):
    return 20.0 * math.log10(max(x, 1e-12) / ref)


def analyse(recording, steps_csv, diag, out):
    x, rate = read_wav(recording)
    with open(os.path.join(diag, "manifest.json")) as f:
        manifest = json.load(f)
    os.makedirs(out, exist_ok=True)
    rows = list(csv.DictReader(open(steps_csv)))
    results = []
    for r in rows:
        s0, s1 = float(r["start_s"]) + 0.25, float(r["end_s"]) - 0.05
        seg = x[int(s0 * rate):int(s1 * rate)]
        if len(seg) < rate * 0.1:
            continue
        mag, df = spectrum(seg, rate)
        note = float(r.get("note_hz") or 110.0)
        f0 = refine_f0(mag, df, note)
        lv = harmonic_levels(mag, df, f0, 127)
        rms = float(np.sqrt(np.mean(seg ** 2)))
        res = dict(r)
        res.update({"f0": f0, "rms_db": db(rms), "inharmonic": inharmonic_ratio(mag, df, f0)})
        strongest = lv.max() if lv.max() > 0 else 1.0
        res["levels_db"] = [db(v, strongest) for v in lv[1:65]]
        fm = marker_position(lv, 2, N)
        wm = marker_position(lv, 40, N)
        res["file_pos"] = fm["index"] + fm["lin"]
        res["file_pos_ep"] = fm["index"] + fm["ep"]
        res["wave_pos"] = wm["index"] + wm["lin"]
        res["wave_pos_ep"] = wm["index"] + wm["ep"]
        res["file_pair"] = (fm["a"], fm["b"])
        res["wave_pair"] = (wm["a"], wm["b"])
        e = lv ** 2
        tot = e[1:].sum()
        res["pitch_multiple"] = 1
        for m in range(8, 1, -1):
            if tot > 0 and e[m::m].sum() >= 0.95 * tot:
                res["pitch_multiple"] = m
                break
        results.append(res)

    with open(os.path.join(out, "steps.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["start_s", "test", "bank", "file", "x_volts", "y_volts", "f0", "rms_db", "inharmonic",
                    "file_pos_linear", "file_pos_equal_power", "wave_pos_linear", "wave_pos_equal_power",
                    "pitch_multiple"] + ["h%d_db" % h for h in range(1, 65)])
        for r in results:
            w.writerow([r["start_s"], r["test"], r["bank"], r.get("file", ""), r["x_volts"], r["y_volts"],
                        "%.4f" % r["f0"], "%.2f" % r["rms_db"], "%.3g" % r["inharmonic"], "%.3f" % r["file_pos"],
                        "%.3f" % r["file_pos_ep"], "%.3f" % r["wave_pos"], "%.3f" % r["wave_pos_ep"],
                        r["pitch_multiple"]] + ["%.2f" % v for v in r["levels_db"]])
    summary = summarise(results)
    with open(os.path.join(out, "summary.json"), "w") as f:
        json.dump(summary, f, indent=2)
    with open(os.path.join(out, "summary.txt"), "w") as f:
        f.write("\n".join(summary["lines"]) + "\n")
    print("\n".join(summary["lines"]))
    return summary


def fit(v, p):
    v, p = np.asarray(v, float), np.asarray(p, float)
    if len(v) < 3 or np.ptp(v) == 0:
        return None
    a, b = np.polyfit(v, p, 1)
    pred = a * v + b
    ss = np.sum((p - p.mean()) ** 2)
    r2 = 1 - np.sum((p - pred) ** 2) / ss if ss > 0 else 0.0
    return {"slope": float(a), "intercept": float(b), "r2": float(r2)}


def crossfade_law(pairs):
    """Which law keeps the pair's sum constant: linear amplitude (a + b) or equal power (a^2 + b^2); 'stepped' if the
    weaker marker is always 40 dB or more below the stronger. Only in-between steps (both markers present) count."""
    if not pairs:
        return "unknown", {}
    weak = [min(a, b) / max(a, b) if max(a, b) > 0 else 0 for a, b in pairs]
    if max(weak) < 0.01:
        return "stepped", {"max_weaker_marker_db": db(max(weak) or 1e-12)}
    mid = [(a, b) for (a, b), w in zip(pairs, weak) if w > 0.1]
    if len(mid) < 3:
        return "unknown (too few in-between steps)", {"in_between_steps": len(mid)}
    lin = np.array([a + b for a, b in mid])
    ep = np.array([math.hypot(a, b) for a, b in mid])
    cl, ce = float(np.std(lin) / np.mean(lin)), float(np.std(ep) / np.mean(ep))
    return ("linear (amplitude)" if cl < ce else "equal power"), {"cv_linear": cl, "cv_equal_power": ce,
                                                                 "in_between_steps": len(mid)}


def summarise(results):
    lines, s = [], {}
    for axis in ("X", "Y"):
        rows = [r for r in results if r["test"] == "M1-" + axis]
        if not rows:
            continue
        volts = [float(r[axis.lower() + "_volts"]) for r in rows]
        ff, fw = fit(volts, [r["file_pos"] for r in rows]), fit(volts, [r["wave_pos"] for r in rows])
        varies_file = np.ptp([r["file_pos"] for r in rows])
        varies_wave = np.ptp([r["wave_pos"] for r in rows])
        selects = "file" if varies_file > varies_wave else "wave"
        key = "file_pos" if selects == "file" else "wave_pos"
        pairs = [r["file_pair" if selects == "file" else "wave_pair"] for r in rows]
        law, law_detail = crossfade_law(pairs)
        pos = [r[key] for r in rows]
        order = np.argsort(volts)
        vs, ps = np.array(volts)[order], np.array(pos)[order]
        jumps = [i for i in range(1, len(ps)) if ps[i] - ps[i - 1] < -16]  # position falls by > half: a wrap
        ends = {"lowest_volts_position": float(ps[0]), "highest_volts_position": float(ps[-1]),
                "wraps": len(jumps) > 0}
        lin_fit = fit(vs, ps)
        s[axis] = {"selects": selects, "position_range": float(max(varies_file, varies_wave)),
                   "fit_file": ff, "fit_wave": fw, "fit": lin_fit, "crossfade": law, "crossfade_detail": law_detail,
                   "ends": ends, "steps": len(rows)}
        lines.append("%s CV sweep (%d steps): moves the %s (position range %.1f of 31)" %
                     (axis, len(rows), selects, s[axis]["position_range"]))
        if lin_fit:
            lines.append("  position = %.3f x volts + %.2f (R^2 %.4f)" % (lin_fit["slope"], lin_fit["intercept"],
                                                                         lin_fit["r2"]))
        lines.append("  crossfade law: %s %s" % (law, json.dumps({k: round(v, 4) if isinstance(v, float) else v
                                                                  for k, v in law_detail.items()})))
        lines.append("  ends: %.2f at the lowest voltage, %.2f at the highest; %s" % (
            ends["lowest_volts_position"], ends["highest_volts_position"],
            "wraps past the end" if ends["wraps"] else "no wrap seen"))
    if "X" in s and "Y" in s:
        ok = s["X"]["selects"] != s["Y"]["selects"]
        s["orientation"] = ("X = %s, Y = %s" % (s["X"]["selects"], s["Y"]["selects"])) if ok else "inconsistent"
        lines.append("Orientation: " + s["orientation"])
    for t in sorted(set(r["test"] for r in results if r["test"].startswith("M3"))):
        rows = [r for r in results if r["test"] == t]
        ref = [r for r in rows if r.get("setting", "") == "reference"]
        mids = [r for r in rows if r.get("setting", "") == "midpoint"]
        if ref and mids:
            dip = min(r["rms_db"] for r in mids) - ref[0]["rms_db"]
            s.setdefault("M3", {})[t] = dip
            lines.append("%s: level at the midpoint %.1f dB re the reference" % (t, dip))
    ladder = [r for r in results if r["test"].startswith("ladder")]
    if ladder:
        s["ladder"] = [{"setting": r.get("setting", ""), "pitch_multiple": r["pitch_multiple"]} for r in ladder]
        lines.append("Ladder: " + ", ".join("%s -> x%d" % (r.get("setting", "?"), r["pitch_multiple"])
                                            for r in ladder))
    m4 = [r for r in results if r["test"].startswith("M4")]
    for r in m4:
        lines.append("M4 %s at %.1f Hz: inharmonic energy %.2g (%.1f dB)" % (r.get("setting", ""), r["f0"],
                                                                             r["inharmonic"],
                                                                             10 * math.log10(max(r["inharmonic"],
                                                                                                 1e-12))))
    s["lines"] = lines
    return s


# ----------------------------------------------------------------------------------------------------------------------
# Self-test: simulated module under known hypotheses

def table_spectra(tables):
    """Complex harmonic coefficients of every wave (the waves are periodic and band-limited)"""
    return {k: np.fft.rfft(v, axis=-1) for k, v in tables.items()}


def simulate(diag, hypothesis, steps, rate=96000, f0=110.0):
    """A recording of bank A as a module following `hypothesis` would play it:
    position = clamp((v + 5) / 10 * 31), X picks file or wave, neighbours mixed by the law, played band-limited."""
    tables = np.array([read_table(os.path.join(diag, "Osiris", "A", "Osiris_A_DIAG_%d.wav" % (f + 1)))
                       for f in range(N)])  # [file][wave][sample]
    spec = np.fft.rfft(tables, axis=-1)  # [file][wave][bin]
    out, t = [], 0.0
    rows = []
    for test, xv, yv in steps:
        px = min(max((xv + 5.0) / 10.0 * 31.0, 0.0), 31.0)
        py = min(max((yv + 5.0) / 10.0 * 31.0, 0.0), 31.0)
        pf, pw = (px, py) if hypothesis["x_selects"] == "file" else (py, px)

        def weights(p):
            i = min(int(math.floor(p)), N - 2)
            fr = p - i
            if hypothesis["law"] == "stepped":
                return [(int(round(p)), 1.0)]
            if hypothesis["law"] == "equal power":
                return [(i, math.cos(fr * math.pi / 2)), (i + 1, math.sin(fr * math.pi / 2))]
            return [(i, 1.0 - fr), (i + 1, fr)]

        c = np.zeros(spec.shape[-1], complex)
        for fi, wf in weights(pf):
            for wi, ww in weights(pw):
                c += wf * ww * spec[fi, wi]
        dur = 1.0
        n = np.arange(int(dur * rate))
        ph = 2 * np.pi * f0 * n / rate
        y = np.zeros(len(n))
        for k in range(1, 128):
            if abs(c[k]) > 1e-9 and k * f0 < rate / 2:
                y += 2 * abs(c[k]) / W * np.cos(k * ph + np.angle(c[k]))
        y += np.random.RandomState(len(rows)).normal(0, 1e-4, len(y))  # a little noise floor
        out.append(y)
        rows.append({"start_s": "%.3f" % t, "end_s": "%.3f" % (t + dur), "bank": "A", "file": "", "test": test,
                     "x_volts": "%.3f" % xv, "y_volts": "%.3f" % yv, "note_hz": "%.1f" % f0, "setting": "",
                     "comment": "simulated"})
        t += dur
    return np.concatenate(out), rows


def selftest(diag):
    import tempfile
    sweep = [("M1-X", v, 0.3) for v in np.arange(-5.0, 5.01, 0.37)] + \
            [("M1-Y", -1.1, v) for v in np.arange(-5.0, 5.01, 0.37)]
    cases = [
        ({"x_selects": "file", "law": "linear (amplitude)"}, "X = file, Y = wave", "linear (amplitude)"),
        ({"x_selects": "wave", "law": "linear (amplitude)"}, "X = wave, Y = file", "linear (amplitude)"),
        ({"x_selects": "file", "law": "equal power"}, "X = file, Y = wave", "equal power"),
        ({"x_selects": "wave", "law": "stepped"}, "X = wave, Y = file", "stepped"),
    ]
    failures = 0
    for hyp, want_orient, want_law in cases:
        rec, rows = simulate(diag, hyp, sweep)
        d = tempfile.mkdtemp()
        write_wav_float(os.path.join(d, "rec.wav"), rec, 96000)
        with open(os.path.join(d, "steps.csv"), "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
        import io
        import contextlib
        with contextlib.redirect_stdout(io.StringIO()):
            s = analyse(os.path.join(d, "rec.wav"), os.path.join(d, "steps.csv"), diag, os.path.join(d, "out"))
        got_law = s["X"]["crossfade"]
        fitx = s["X"]["fit"]
        ok = s.get("orientation") == want_orient and got_law == want_law and s["Y"]["crossfade"] == want_law
        if want_law != "stepped":
            # in-range positions follow the simulated law: 3.1 positions per volt, 15.5 at 0 V (clamped ends excluded
            # from the fit by the sweep's range being exactly +-5 V)
            ok = ok and abs(fitx["slope"] - 3.1) < 0.05 and abs(fitx["intercept"] - 15.5) < 0.1
        print("selftest %-45s -> %-22s %-20s slope %.3f intercept %.3f %s" % (
            json.dumps(hyp), s.get("orientation"), got_law, fitx["slope"], fitx["intercept"], "ok" if ok else "FAIL"))
        failures += 0 if ok else 1
    print("selftest: %d of %d cases recovered" % (len(cases) - failures, len(cases)))
    return failures


if __name__ == "__main__":
    if len(sys.argv) >= 6 and sys.argv[1] == "analyse":
        analyse(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5])
    elif len(sys.argv) >= 3 and sys.argv[1] == "selftest":
        sys.exit(1 if selftest(sys.argv[2]) else 0)
    else:
        print(__doc__)
        sys.exit(2)
