# Osiris WavPak validation fixtures (Milestone 6, item 18)

This is an independent, reproducible package of test tables for an external validation system, such as Twisted Genetics DSP-Lab. The package is generated, not hand-made: the same command gives byte-identical files on the same platform.

## Reproduce

```
make build/make_fixtures                      # no UI, audio or file libraries needed
./build/make_fixtures <folder> --platform <label>
python3 tools/fixtures/validate_fixtures.py <folder>                        # needs numpy
python3 tools/fixtures/validate_fixtures.py <folder> --compare <other folder>  # cross-platform
```

CI runs all four commands:
- It generates the package on Apple Silicon (macOS, Apple clang) and Linux x86-64 (gcc).
- It validates each package.
- It compares the two packages.
- It corrupts a copy of one file and requires the validator to fail on it.

## Contents

| Folder | What |
| --- | --- |
| `manifest.json` | Machine-readable: every fixture, pair and pack, with tolerances and detector definitions |
| `wav/<category>/` | The exported tables, as the app's SD card exporter writes them: 16-bit PCM, mono, 44.1 kHz, 32 × 256 = 8,192 frames |
| `f32/<category>/` | The generator's float output before export (little-endian float32), for checking the export rule |
| `packs/<id>/Osiris/A-D/` | Complete WavPaks in the Osiris card layout |

| Category | Fixtures |
| --- | --- |
| `recipe` | All 17 synthesis recipes, generator version 2, two seeds each |
| `v1` | All 17 recipes, version 1 (build 11 behaviour); pairs against version 2 |
| `bandwidth` | Harmonic bandwidth profiles 16, 32, 64 and 127 (Reese, Hoover, Glassy) |
| `normalisation` | The five normalisation modes (Neuro, Evolving) |
| `fundamental` | Fundamental energy floor 0, 0.3, 0.6 |
| `sync` | Hard sync in closed form, three brightnesses and a 32-harmonic limit |
| `nonlinear` | Grit 0, 0.5, 1 (Fold, Neuro), and the mutation's nonlinear operation |
| `vintage` | S950, SP-1200 and Crush (Reese, Hoover). These alias on purpose and are not band-limited. |
| `source` | The source table the mutation fixtures start from (generated, so it is reproducible) |
| `mutation` | Subtle, Moderate and Aggressive presets; each operation alone; protected harmonics with RMS gain; a one-wave source |
| `preservation` | Preservation 0, 0.5 and 1. At 1 the source comes back bit for bit (a pair checks it). |
| `hybrid` | Hybrid synthesis towards Reese and Choir, at 0.3 and 0.8 |
| `duplicate` | An exact copy; a copy that differs by less than one step (same PCM, so a duplicate); one sample 3 steps off (not a duplicate) |
| `near` | Same recipe and seed with the sliders nudged by 0.02 (near), and another seed (distinct), for three recipes |
| `pcm` | Float values chosen to test the export rule: full-scale sweeps, exact steps, half steps, ±1 and beyond, values near zero |
| `pack` | Every table of the three packs |
| `negative` | Deliberately broken tables (below) |

Every fixture records the following:
- its source, every parameter and its seeds;
- the algorithm versions: generator, WavPak engine, and the export rule;
- its checks: the declared bandwidth, and whether it is band-limited, phase-stable, level-checked and platform-stable;
- the expected measurements;
- the defects a validator must find (none for valid fixtures);
- extra engine measurements, for information only.

The tolerances are in the manifest's top level.

## Measurements

All measurements are computed from the WAV's PCM, so any implementation reading the file can reproduce them:

```
y = pcm / 32768
wave w = y[256w .. 256w+255]
X_k(w) = 2/256 · |DFT_k|,   k = 1..127
E_k = X_k²
```

| Name | Definition |
| --- | --- |
| `peak` | max \|y\| |
| `rms_dbfs` | 20 log10 √(mean y²) over the file; −400 for silence |
| `dc_dbfs_max` | max over waves of 20 log10 \|mean(wave)\|; −400 for an exact zero |
| `full_scale_samples` | samples equal to 32767 or −32768 |
| `silent_waves` | waves whose peak is below 10⁻⁴ (−80 dBFS) |
| `fund_share_min`, `fund_share_mean` | E_1 / Σ E_k, over waves with energy |
| `centroid_mean` | mean over waves of Σ k·E_k / Σ E_k |
| `above_limit_db` | for a declared bandwidth L < 127: max over waves of 10 log10(Σ_{k>L} E_k / Σ E_k), floor −200 |
| `level_step_max_db` | max \|20 log10(rms_{w+1}/rms_w)\| over neighbouring waves, both above 10⁻⁴ RMS |
| `wrap_step_ratio_max` | max over waves of \|y_0 − y_255\| / max_n \|y_{n+1} − y_n\| (the loop point against the wave's own steepest step) |
| `fund_phase_jump_max` | max wrapped change in arg X_1 between neighbouring waves where both have fund share > 0.1 |
| Pairs: `spectral_distance` | mean over waves of the L2 distance between the energy-normalised vectors X_1..X_127 |
| Pairs: `max_abs_diff_lsb`, `pcm_identical` | on the PCM |

The export rule is libsndfile 1.2.2's `f2les_clip_array`, which is what the app's exporter uses: `lrintf(x · 2³¹) >> 16` in float32. A value at or above 2³¹ − 1 gives 32767, at or below −2³¹ gives −32768, and NaN gives 0. This floors at 16 bits, so it is half a step below rounding (issue M4-3).

## Detectors

These are what a validator must find. Every positive fixture is free of them; every negative control has exactly the defects listed.

| Defect | Rule |
| --- | --- |
| `wrong_sample_rate`, `wrong_channels`, `wrong_bit_depth`, `wrong_length` | Format other than 44,100 Hz, 1 channel, 16 bits, 8,192 frames |
| `non_finite` | The .f32 holds NaN or infinity |
| `pcm_rule` | The WAV's samples differ from the export rule applied to the .f32 |
| `clipping` | Any full-scale sample |
| `dc_offset` | `dc_dbfs_max` > −60 |
| `silent_waves` | Any silent wave |
| `loop_discontinuity` | `wrap_step_ratio_max` > 4 |
| `energy_above_bandwidth` | Band-limited, declared bandwidth < 127, and `above_limit_db` > −60 |
| `fundamental_phase_jump` | Phase-stable (bass recipes with the spectral morph) and `fund_phase_jump_max` > 0.5 rad |
| `level_step` | Level-checked and `level_step_max_db` > 12 |
| `pack_missing_file` | A pack bank folder without exactly 32 files numbered 1 to 32 |
| `pack_exact_duplicate` | Two files in a pack with identical PCM |

The thresholds are this package's, chosen to separate the controls clearly; they are not claims about audibility. Each negative control is built to break one thing, but some faults necessarily bring others with them (clipping an asymmetric wave also leaves DC), and the manifest lists everything each control has.

## Negative controls

| Control | Built by | Defects |
| --- | --- | --- |
| `dc-offset` | Reese × 0.9 + 0.01 | dc_offset |
| `clipping` | Hoover × 1.6, hard clipped | clipping, dc_offset |
| `silent-waves` | Warm with waves 11–14 zeroed | silent_waves |
| `loop-discontinuity` | Sub with wave 17 replaced by 1.3 cycles of a sine | loop_discontinuity, fundamental_phase_jump, dc_offset |
| `phase-jump` | Sub with wave 17 inverted | fundamental_phase_jump |
| `level-step` | Neuro with wave 21 at −20 dB | level_step |
| `above-bandwidth` | A full-band Hoover labelled bandwidth 32 | energy_above_bandwidth |
| `non-finite` | NaN and +Inf in the float table | non_finite, clipping, dc_offset |
| `pcm-rounded` | Exported with rounding instead of the floor | pcm_rule |
| `wrong-length`, `wrong-rate`, `stereo`, `24-bit` | Format faults | one each |
| pack `broken` | D32 missing, C6 a copy of C5 | pack_missing_file, pack_exact_duplicate |

## Cross-platform tolerances

Version 2 is reproducible across platforms within ±1 sixteen-bit step on clean tables (ALGORITHMS.md §15). Version 1 uses float maths with the platform's library and is reproducible on the same platform only. Vintage tables can land on the neighbouring quantisation level on another platform (whole levels; see ALGORITHMS.md §15). Both carry `platform_stable: false` and are compared on the same platform only. Hashes are exact on one platform. Between platforms the comparison is by sample difference (at most 1 step) and by the `cross_platform_tolerances` in the manifest.

## What this package doesn't do

It doesn't modify or depend on DSP-Lab. It doesn't claim audibility thresholds. It doesn't describe the Osiris hardware's own playback: the tables are what the card holds, not what the module's oscillator does with them.
