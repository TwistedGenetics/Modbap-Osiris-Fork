#!/usr/bin/env python3
"""Independent validator for the Osiris WavPak fixture package (Milestone 6, item 18).

    python3 validate_fixtures.py <package folder> [--compare <other package folder>] [--json <report.json>]

Written separately from the C++ generator (numpy only), from the definitions in FIXTURES.md. For every fixture it:
- checks the files against their SHA-256;
- parses the WAV itself (RIFF chunks) and checks the format;
- recomputes every measurement from the 16-bit PCM and compares it with the manifest within the stated tolerances;
- runs the detectors and checks it finds exactly the defects the manifest lists (positives: none; negative controls:
  the defect each was built to have);
- checks the export rule between the .f32 and the WAV.
Then the pairs (exact and near duplicates, version 1 against 2, preservation) and the packs (Osiris folder layout,
numbering, duplicates). With --compare, a package generated on another platform is checked against this one within the
cross-platform tolerances (version 2: within +-1 step; version 1: same platform only).

Exit status 0 only if every check passes. A DSP-Lab implementation should reproduce these results independently.
"""

import hashlib
import json
import os
import struct
import sys

import numpy as np

N = 256


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        h.update(f.read())
    return h.hexdigest()


def read_wav(path):
    """(rate, channels, bits, frames, first channel as int16-scale ints) from a PCM WAV"""
    data = open(path, 'rb').read()
    if data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        raise ValueError('not a RIFF/WAVE file')
    pos, fmt, pcm = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack('<I', data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b'fmt ':
            fmt = struct.unpack('<HHIIHH', body[:16])
        elif cid == b'data':
            pcm = body
        pos += 8 + size + (size & 1)
    if fmt is None or pcm is None:
        raise ValueError('missing fmt or data chunk')
    tag, channels, rate, _, align, bits = fmt
    if tag != 1:
        raise ValueError('not integer PCM')
    frames = len(pcm) // align
    width = bits // 8
    raw = np.frombuffer(pcm[:frames * align], dtype=np.uint8).reshape(frames, channels, width)[:, 0, :]
    if width == 2:
        x = raw[:, 0].astype(np.int32) | (raw[:, 1].astype(np.int32) << 8)
        x = np.where(x >= 32768, x - 65536, x)
    elif width == 3:
        x = raw[:, 0].astype(np.int32) | (raw[:, 1].astype(np.int32) << 8) | (raw[:, 2].astype(np.int32) << 16)
        x = np.where(x >= 1 << 23, x - (1 << 24), x) >> 8  # to the 16-bit scale for measurement
    else:
        raise ValueError('unsupported bit depth %d' % bits)
    return rate, channels, bits, frames, x.astype(np.int64)


def to_pcm(f32):
    """The exporter's rule (libsndfile 1.2.2, 16-bit): lrintf(x * 2^31) >> 16 in float32, clipped; NaN gives 0"""
    x = np.asarray(f32, dtype=np.float32)
    scaled = (x * np.float32(2.0 ** 31)).astype(np.float32)
    out = np.zeros(len(x), dtype=np.int64)
    finite = np.isfinite(scaled)
    hi = finite & (scaled.astype(np.float64) >= 2147483647.0)
    lo = finite & (scaled.astype(np.float64) <= -2147483648.0)
    mid = finite & ~hi & ~lo
    out[mid] = np.rint(scaled[mid].astype(np.float64)).astype(np.int64) >> 16
    out[hi] = 32767
    out[lo] = -32768
    out[np.isposinf(scaled)] = 32767
    out[np.isneginf(scaled)] = -32768
    return out


def db20(v):
    return 20.0 * np.log10(v) if v > 0 else -400.0


def measure(pcm, limit):
    y = pcm.astype(np.float64) / 32768.0
    waves = len(y) // N
    m = {}
    m['peak'] = float(np.max(np.abs(y))) if len(y) else 0.0
    m['rms_dbfs'] = db20(np.sqrt(np.mean(y * y))) if len(y) else -400.0
    m['full_scale_samples'] = int(np.sum((pcm == 32767) | (pcm == -32768)))
    w = y[:waves * N].reshape(waves, N)
    means = w.mean(axis=1)
    m['dc_dbfs_max'] = max([db20(abs(v)) for v in means] + [-400.0])
    m['silent_waves'] = int(np.sum(np.max(np.abs(w), axis=1) < 1e-4))
    X = np.fft.rfft(w, axis=1)[:, 1:128]
    mags = 2.0 / N * np.abs(X)
    E = mags ** 2
    tot = E.sum(axis=1)
    ok = tot > 0
    share = np.where(ok, E[:, 0] / np.where(ok, tot, 1), 0.0)
    k = np.arange(1, 128)
    m['fund_share_min'] = float(share[ok].min()) if ok.any() else 0.0
    m['fund_share_mean'] = float(share[ok].mean()) if ok.any() else 0.0
    m['centroid_mean'] = float(((E * k).sum(axis=1)[ok] / tot[ok]).mean()) if ok.any() else 0.0
    if limit < 127 and ok.any():
        above = E[:, limit:].sum(axis=1)
        vals = [10.0 * np.log10(a / t) if a > 0 else -200.0 for a, t in zip(above[ok], tot[ok])]
        m['above_limit_db'] = float(max(vals))
    else:
        m['above_limit_db'] = -200.0
    rms = np.sqrt(np.mean(w * w, axis=1))
    steps = [abs(db20(rms[i + 1] / rms[i])) for i in range(waves - 1) if rms[i] > 1e-4 and rms[i + 1] > 1e-4]
    m['level_step_max_db'] = float(max(steps)) if steps else 0.0
    stepmax = np.max(np.abs(np.diff(w, axis=1)), axis=1)
    m['wrap_step_ratio_max'] = float(np.max(np.abs(w[:, 0] - w[:, -1]) / np.maximum(1e-12, stepmax))) if waves else 0.0
    phase = np.arctan2(X[:, 0].imag, X[:, 0].real)
    jumps = []
    for i in range(waves - 1):
        if share[i] > 0.1 and share[i + 1] > 0.1:
            d = abs(phase[i + 1] - phase[i])
            jumps.append(min(d, 2 * np.pi - d))
    m['fund_phase_jump_max'] = float(max(jumps)) if jumps else 0.0
    m['_mags'] = mags
    return m


def detect(fx, fmt, m, f32, pcm16):
    d = []
    if fmt['sample_rate'] != 44100:
        d.append('wrong_sample_rate')
    if fmt['channels'] != 1:
        d.append('wrong_channels')
    if fmt['bits'] != 16:
        d.append('wrong_bit_depth')
    if fmt['frames'] != 32 * N:
        d.append('wrong_length')
    finite = bool(np.all(np.isfinite(f32)))
    if not finite:
        d.append('non_finite')
    if fmt['bits'] == 16 and fmt['channels'] == 1 and finite and fmt['frames'] == len(f32):
        if not np.array_equal(to_pcm(f32), pcm16):
            d.append('pcm_rule')
    c = fx['checks']
    if m['full_scale_samples'] > 0:
        d.append('clipping')
    if m['dc_dbfs_max'] > -60.0:
        d.append('dc_offset')
    if m['silent_waves'] > 0:
        d.append('silent_waves')
    if m['wrap_step_ratio_max'] > 4.0:
        d.append('loop_discontinuity')
    if c['band_limited'] and c['declared_bandwidth'] < 127 and m['above_limit_db'] > -60.0:
        d.append('energy_above_bandwidth')
    if c['phase_stable'] and m['fund_phase_jump_max'] > 0.5:
        d.append('fundamental_phase_jump')
    if c['level_checked'] and m['level_step_max_db'] > 12.0:
        d.append('level_step')
    return sorted(d)


def spectral_distance(a, b):
    na = np.linalg.norm(a, axis=1, keepdims=True)
    nb = np.linalg.norm(b, axis=1, keepdims=True)
    a = np.where(na > 0, a / np.where(na > 0, na, 1), 0)
    b = np.where(nb > 0, b / np.where(nb > 0, nb, 1), 0)
    return float(np.mean(np.linalg.norm(a - b, axis=1)))


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 2
    root = args[0]
    other = args[args.index('--compare') + 1] if '--compare' in args else None
    out_json = args[args.index('--json') + 1] if '--json' in args else None
    man = json.load(open(os.path.join(root, 'manifest.json')))
    tol = man['tolerances']
    failures, results, cache = [], [], {}

    def fail(msg):
        failures.append(msg)

    for fx in man['fixtures']:
        fid = fx['id']
        wav = os.path.join(root, fx['files']['wav'])
        f32p = os.path.join(root, fx['files']['f32'])
        if sha256(wav) != fx['files']['wav_sha256']:
            fail('%s: WAV hash differs' % fid)
        if sha256(f32p) != fx['files']['f32_sha256']:
            fail('%s: f32 hash differs' % fid)
        rate, ch, bits, frames, pcm = read_wav(wav)
        fmt = {'sample_rate': rate, 'channels': ch, 'bits': bits, 'frames': frames}
        for key in fmt:
            if fmt[key] != fx['format'][key]:
                fail('%s: format %s is %s, manifest says %s' % (fid, key, fmt[key], fx['format'][key]))
        f32 = np.fromfile(f32p, dtype='<f4')
        # Measurements on the full table's PCM (a short file is measured as the waves it holds)
        m = measure(pcm, fx['checks']['declared_bandwidth'])
        cache[fid] = (pcm, m)
        for key, want in fx['expected'].items():
            got = m[key]
            t = tol.get(key, 0)
            if want is None or abs(got - want) > t:
                fail('%s: %s = %.12g, manifest %.12g (tolerance %g)' % (fid, key, got, want if want is not None else float('nan'), t))
        found = detect(fx, fmt, m, f32, pcm if bits == 16 and ch == 1 else None)
        want = sorted(fx['defects'])
        if found != want:
            fail('%s: detectors found %s, manifest lists %s' % (fid, found, want))
        results.append({'id': fid, 'positive': fx['positive'], 'defects_found': found})

    for p in man['pairs']:
        (pa, ma), (pb, mb) = cache[p['a']], cache[p['b']]
        same = bool(np.array_equal(pa, pb))
        maxd = int(np.max(np.abs(pa - pb))) if len(pa) == len(pb) else -1
        sd = spectral_distance(ma['_mags'], mb['_mags'])
        e = p['expected']
        if same != e['pcm_identical'] or maxd != e['max_abs_diff_lsb'] or abs(sd - e['spectral_distance']) > 1e-6:
            fail('pair %s / %s: identical %s, max diff %d, distance %.6g against %s' % (p['a'], p['b'], same, maxd, sd, e))
        v = e.get('verdict')
        if v == 'duplicate' and not same or v == 'not_duplicate' and same or v == 'pcm_identical' and not same:
            fail('pair %s / %s: verdict %s not met' % (p['a'], p['b'], v))
    # Near-duplicate verdicts: each "near" pair closer than its recipe's "distinct" pair
    near = [p for p in man['pairs'] if p['kind'] == 'near_duplicate']
    for p in near:
        if p['expected'].get('verdict') == 'near':
            twin = [q for q in near if q['a'] == p['a'] and q['expected'].get('verdict') == 'distinct']
            if twin and not p['expected']['spectral_distance'] < twin[0]['expected']['spectral_distance']:
                fail('near pair %s not closer than its distinct pair' % p['b'])

    for pk in man['packs']:
        base = os.path.join(root, pk['root'])
        defects = []
        hashes = {}
        for b in 'ABCD':
            files = sorted(f for f in os.listdir(os.path.join(base, b)) if f.endswith('.wav'))
            nums = sorted(int(f.rsplit('_', 1)[1][:-4]) for f in files)
            if len(files) != 32 or nums != list(range(1, 33)):
                defects.append('pack_missing_file')
            for f in files:
                _, _, _, _, pcm = read_wav(os.path.join(base, b, f))
                h = hashlib.sha256(pcm.astype('<i2').tobytes()).hexdigest()
                if h in hashes:
                    defects.append('pack_exact_duplicate')
                hashes[h] = f
        defects = sorted(set(defects))
        if defects != sorted(pk['expected_defects']):
            fail('pack %s: found %s, manifest lists %s' % (pk['id'], defects, pk['expected_defects']))

    xp = None
    if other:
        om = json.load(open(os.path.join(other, 'manifest.json')))
        xt = man['cross_platform_tolerances']
        ofx = {f['id']: f for f in om['fixtures']}
        stable = differ = compared = 0
        worst = 0
        for fx in man['fixtures']:
            o = ofx.get(fx['id'])
            if not o or not fx['checks']['platform_stable'] or not fx['positive']:
                continue
            _, _, _, _, pa = read_wav(os.path.join(root, fx['files']['wav']))
            _, _, _, _, pb = read_wav(os.path.join(other, o['files']['wav']))
            compared += 1
            d = int(np.max(np.abs(pa - pb))) if len(pa) == len(pb) else 99999
            worst = max(worst, d)
            stable += d == 0
            if d > xt['max_abs_diff_lsb']:
                differ += 1
                fail('cross-platform %s: %d steps apart (tolerance %d)' % (fx['id'], d, xt['max_abs_diff_lsb']))
        xp = {'compared': compared, 'identical': stable, 'beyond_tolerance': differ, 'max_abs_diff_lsb': worst,
              'other_platform': om.get('generated_on')}

    negatives = [r for r in results if not r['positive']]
    summary = {
        'package': root, 'generated_on': man.get('generated_on'), 'fixtures': len(results),
        'negative_controls': len(negatives), 'negative_controls_detected': sum(1 for r in negatives if r['defects_found']),
        'pairs': len(man['pairs']), 'packs': len(man['packs']), 'failures': failures, 'cross_platform': xp,
    }
    print('fixtures %d (negative controls %d, all detected: %s), pairs %d, packs %d' % (
        summary['fixtures'], summary['negative_controls'],
        summary['negative_controls_detected'] == summary['negative_controls'], summary['pairs'], summary['packs']))
    if xp:
        print('cross-platform against %s: %d fixtures compared, %d identical, largest difference %d steps, %d beyond tolerance'
              % (xp['other_platform'], xp['compared'], xp['identical'], xp['max_abs_diff_lsb'], xp['beyond_tolerance']))
    for f in failures[:40]:
        print('FAIL', f)
    print('RESULT: %s (%d failures)' % ('PASS' if not failures else 'FAIL', len(failures)))
    if out_json:
        json.dump(summary, open(out_json, 'w'), indent=1)
    return 0 if not failures else 1


if __name__ == '__main__':
    sys.exit(main())
