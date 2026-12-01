# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

**Report 3**, 1 December 2026, after Milestone 2.
- Branch: `dev/wavpak-phase1`, not merged into `main`.
- Base: `main` at `87e70ad` (build 11).
- Earlier reports are in this file's history: report 1 at `f5beb08`, report 2 (Milestone 1) at `db72740`.

The algorithms, with established findings kept apart from our own choices, are in [ALGORITHMS.md](ALGORITHMS.md). The verified literature review is in [research/LITERATURE.md](research/LITERATURE.md). Evidence files are in `milestone-2/`. Audio renders are on the branch `evidence/wavpak-milestone-2-audio`.

## Status

Milestone 2 covers items 5–9 of the implementation sequence:
- grit corrections;
- hard-sync investigation and correction;
- harmonic bandwidth profiles;
- normalisation modes;
- fundamental energy controls.

All five are implemented in generator version 2. For each one this report gives the algorithm, its source, numerical validation, regression tests, audio examples, performance and known limitations. Independent engineering response 03's requests on Milestone 1 (M1-1 to M1-4, R1 and the additional items) are answered below.

Throughout:
- **Version 1 is still byte-identical to build 11** on Apple Silicon and Linux (884 fixture tables). The existing editor uses version 1 and its behaviour is unchanged.
- **Version 2 still meets the ±1-step cross-platform target** on clean tables, now including the Milestone 2 options: 850 tables, 0 samples outside ±1 step, worst spectral difference −116.6 dB.
- Nothing from items 10–19 has started. That covers Pull from Editor, snapshots, genetic source mutation, the bank planner and the WavPak UI.

Final engineering acceptance is not claimed.

## Commits (since report 2, `db72740`)

| Commit | Content |
| --- | --- |
| `e45fd25` | Response 03 carry-overs: seed zero flag, boundary study, vintage level check, timing in CI, literature review |
| `3e43768` | Item 5: grit corrections (Hoover, Stab, Glassy; saturation fade-in) |
| `9fa4a72` | Item 6: hard sync in closed form |
| `d982589` | Items 7–9: bandwidth profiles, normalisation modes, fundamental floor |
| this commit | Milestone 2 fixtures in the reproducibility set, `ALGORITHMS.md`, this report and its evidence |

## Response 03: Milestone 1 follow-ups

### M1-1: the phase rule's remaining discontinuity

The constants are kept as provisional. The investigation is in ALGORITHMS.md §1, with the tool `tools/research/boundary_study.cpp` and its output in `milestone-2/boundary-study.txt`.

**Mathematics.** Any rule that maps a phase difference on the circle to a rotation, and that returns the difference itself for small differences, has a discontinuity somewhere. Version 2 moves it from d = π, where exact ties sit, to d = −(π − τ).

**Census.** 3,660 keyframe pairs and 307,961 reliable harmonics were checked:
- 3 lie within 10⁻⁴ rad of the edge;
- 2,850 lie within 10⁻³ rad;
- 471 are closer to the edge than their own noise estimate.

**Continuous slider changes.** Each recipe and slider was swept 0–1 in 400 steps. Steps larger than 0.25 against a peak of 0.95, version 1 → version 2:

| Recipe | Slider | v1 | v2 |
| --- | --- | --- | --- |
| Neuro | movement | 154 | 24 |
| Neuro | grit | 148 | 17 |
| Talking | brightness | 235 | 3 |
| Talking | movement | 125 | 0 |
| Talking | grit | 291 | 0 |
| Glassy | brightness | 64 | 0 (item 5) |

The jumps left in version 2 come from strong harmonics whose phase difference crosses the edge as a slider moves. Three options are listed in ALGORITHMS.md §1 for decision.

**Source mutation and future genetic generation.** These move parameters in steps, so they meet the same jumps as a slider would. The sweep counts above bound how often that happens.

**16-bit source noise.** The literature review raised a risk: 16-bit quantisation (3 × 10⁻⁵ of full scale) is above the rule's 10⁻⁵ noise term. Measured on polarity-inverted pairs, where every harmonic is an exact tie, with independent 16-bit quantisation over 200 trials:
- version 2 agrees within 1.7 steps;
- version 1 differs by up to 86,000 steps.

The 256-point analysis averages the noise down below the model's figure.

**Weak bass fundamentals.** Before alignment, Neuro and Talking keyframes sometimes have a fundamental as faint as 2 × 10⁻⁴ of the loudest harmonic: 10 of 12,960 keyframes are below 10⁻³. This poses no reproducibility risk in double precision. It is a possible source of Neuro's remaining jumps. Gating the alignment by reliability is offered for decision, not implemented.

### M1-2: auditionable version 1 / version 2 comparisons

Renders are on the `evidence/wavpak-milestone-2-audio` branch (files `m1_*`) and in the zip sent with this report.
- Recipes: Neuro, Talking, Reese and Sub.
- Each is rendered three ways: one wave held, a slow scan (6 s) and a fast scan (2 Hz).
- All are at 55 Hz, 48 kHz, matched to −18 dBFS RMS, with the gain listed in `index.txt`.

`pairs.txt` gives the sample difference between each version 1 / version 2 pair:

| Recipe | Held | Slow scan | Fast scan |
| --- | --- | --- | --- |
| Neuro | +0.7 dB | −5.3 dB | −5.3 dB |
| Talking | −45 dB | −12.5 dB | −12.9 dB |
| Reese | −80 dB | −66 dB | −67 dB |
| Sub | identical | −108 dB | −109 dB |

A sample difference counts phase changes that may be inaudible on a held tone, so it is not a measure of audible difference. As the review asked, no claim is made that version 2 sounds better. Version 2 is deterministic and reproducible; its musical quality is for listening.

### M1-3: vintage reproducibility

Vintage stays separate from the clean tests and its algorithms are unchanged. `compare_repro.py` now checks every vintage discrepancy against the table's own quantisation level. The level size is found as the largest common divisor of the gaps between the distinct values.

On the Milestone 1 data, all 192 vintage discrepancies beyond ±1 step are whole single quantisation levels. In the latest CI run, all 196 are. None are anything else. This is consistent with a value near a quantiser threshold rounding differently.

### M1-4: editor morph rule

No change. The editor's keyframe morph, blank fill and batch still use version 1. `wt::morph` and `wt::morphKeyframes` take the rule as a parameter, so an opt-in version 2 editor morph can be added later without touching the default. The WavPak generator will use version 2.

### Q10: main's workflow

Not changed. It still needs product-owner authorisation, and nothing is merged into `main`.

### R1: research

Done, by a separate agent that opened every source it cites.
- `research/LITERATURE.md` lists 30 sources and how deeply each was checked (full text or abstract only).
- Sources that could not be verified are listed and not cited.
- Each decision is split into established findings and our own choices, which are carried into ALGORITHMS.md.
- Main conclusion: phase handling in frame-to-frame wavetable morphing appears to be a genuine gap in the published literature. The rule is supported by adjacent work (principal-value phase, reliability thresholds, complex interpolation) but is our own design.

### Additional requests

- **Seed zero.** `Params::useSeed64` replaces the zero sentinel. `setSeed64(0)` is a valid seed, and a stale `seed64` without the flag is ignored.
- **Fixtures and cross-platform tests.** All Milestone 1 fixtures are kept unchanged. The version 2 set grows from 952 to 1,054 tables:
  - 17 recipes × 6 option variants: bandwidth 32, four level modes, fundamental floor 0.3.
  - These now run in the cross-platform job too.
- **Compiler and FP testing.** CI covers Apple clang 17 on arm64 and gcc on x86-64, as before. The literature (R28) recommends disabling FP contraction for reproducibility. We have not added `-ffp-contract=off`, because the ±1 target is met without it; this is for decision.
- **Apple Silicon timing.** Measured in CI on every push (`tools/repro/timing.cpp`). See "Performance".

## Milestone 2 items

### Item 5: grit corrections

**Algorithm** (ALGORITHMS.md §3), all version 2 only:
- Hoover: grit drives oversampled saturation.
- Stab: grit adds a resonance peak of up to 7× whose width follows the cutoff, plus drive.
- Glassy: grit adds ring-modulation sum and difference partials. Partials sit at fractional positions at constant energy.
- Saturation is faded in over grit 0–0.15, so there is no switch-on step at grit 0.01. This changes nothing at grit ≥ 0.15, which includes every default.

**Source.** Nonlinear processing aliases, and oversampling reduces but does not remove it (R22–R26). The mappings are ours.

**Validation.** Grit 0 against grit 1, measured as normalised spectral distance (the audit's measure):

| Recipe | v1 | v2 |
| --- | --- | --- |
| Hoover | 0.000 | 3.26 |
| Stab | 0.053 | 1.24 |
| Glassy | 0.000 | 4.34 |

Glassy's brightness jumps fell from 90 to 0. From grit 0 to 10⁻⁴, no sample in any recipe changes by more than 3 × 10⁻⁴.

**Tests.** `testGrit`: version 2 changes the sound while version 1 doesn't, plus grit continuity at 0 for every recipe.

**Audio.** `item5_*`: Hoover, Stab and Glassy at grit 0 and 1, both versions.

**Performance.** Hoover and Stab version 2 cost 0.3–0.4 ms per table (saturation).

**Limitations.**
- Stab's brightness and movement range shrinks a little (0.82 → 0.60, 1.00 → 0.72).
- Sub and Warm grit stay weak; they were not in scope.

### Item 6: hard sync

**Algorithm** (ALGORITHMS.md §4):
- The exact Fourier coefficients of the synced slave are computed segment by segment in closed form (`gen::syncCoefficients`).
- Saw and triangle grit: the fold is applied to the slave rebuilt from 255 harmonics.
- Square grit: narrows the pulse. Version 1's fold silenced the square at grit 0.5.

**Source.** Naive sync aliases (R16, R19, R20). Fourier-series treatments of sync exist (R18, R19). The closed-form integration of these shapes is ours.

**Validation** (`milestone-2/sync-reference.txt`):
- Closed form against 2²⁰-point integration: −105, −99 and −198 dBFS (saw, square, triangle). The first two are limited by the reference itself.
- Version 1's aliasing: −44 to −60 dBFS.
- Fold aliasing at 255 harmonics: −120 dBFS.
- Mac against Linux, Sync worst spectral difference: −109.1 dB before, −118.0 dB after.

**Tests.** `testSync`: closed form against 2¹⁶-point integration for every shape and width; continuity through grit 0.5. The step there is 1.1× its neighbours in version 2 and 1.9 × 10⁶× in version 1.

**Audio.**
- `item6_Sync_v1/v2_grit0`: the aliasing difference is subtle, −37 dB.
- `item6_SyncSquare_v1/v2_grit050`: version 1 is amplified rounding noise; version 2 is a narrowed pulse.

**Performance.** About 0.2 ms per table on Apple Silicon, against 0.11 ms for version 1.

**Limitation.** Folds are steep: up to 0.85 sample change per 0.01 of grit. This is continuous, and version 1 has the same character. The fold of the band-limited slave differs from the ideal fold by up to −35.5 dBFS; that is a timbre difference, not an error.

### Item 7: harmonic bandwidth profiles

**Algorithm** (ALGORITHMS.md §5):
- `Params::bandwidth`: 16, 32, 64 or 127, or a custom value, with a raised-cosine taper over the top quarter.
- Applied to the keyframes.
- `harmonicsForNote` and `bandwidthForNote` are the register helpers.

**Source.** Alias-free limit (rate/2)/H; 64 harmonics reach 344.5 Hz at 44.1 kHz (R30), which the unit test checks against.

**Validation.** Energy above the limit in generated tables is at most −135.8 dB.

**Tests.** `testBandwidth`: taper shape, helpers, limit on every recipe; 127 leaves tables unchanged.

**Audio.** `item7_*`: a bright Hoover at each profile at its highest alias-free note, plus 127 harmonics at 1,500 Hz to show playback aliasing.

**Performance.** Negligible.

**Limitations.**
- Vintage runs after the limit and deliberately reintroduces aliasing.
- Profiles are not chosen automatically yet. That is part of the bank planner (item 12).

### Item 8: normalisation modes

**Algorithm** (ALGORITHMS.md §6), set by `Params::normalise`:
- Wave peak (default; version 1 behaviour).
- Table peak.
- Smoothed RMS: neighbouring gains within 0.5 dB, then a table gain capped at PEAK.
- Fundamental-aware: the same smoothing, levelling harmonic 1.
- None, with a clip guard.

Preserve-source-gain is deferred to item 11, as approved.

**Source.** No specific literature; standard engineering. The design is ours.

**Validation** (`milestone-2/levels-study.txt`). Smoothed RMS levels completely wherever the recipe changes by less than 0.5 dB per wave, and narrows the spread elsewhere.

**Tests.** `testNormalise`, for every mode:
- each wave is the raw wave times one gain;
- neighbouring gains are within 0.5 dB, and equal for table peak;
- the loudest sample is exactly PEAK;
- the default is unchanged;
- RMS narrows the spread.

**Audio.** `item8_Neuro_*`: Neuro at movement 1 in each mode.

**Performance.** Negligible (one 256-point analysis per wave for the fundamental mode).

**Limitation, a reviewer decision.** We read "≤0.5 dB adjacent" as gain smoothness, not output-RMS smoothness. Where a recipe itself jumps 4.75 dB between neighbouring waves (Neuro at movement 1), the output keeps that jump. Removing it would need a gain step, which is what the smoothing exists to avoid.

### Item 9: fundamental energy controls

**Algorithm** (ALGORITHMS.md §7):
- `Params::fundamentalFloor`: off by default, up to 0.9.
- Each wave's fundamental is raised until it holds at least that share of the energy, by adding a sine in phase with it.
- A faint fundamental leans towards the bass phase, weighted by reliability.
- Applied per wave after morphing.

**Source.** None found. The design is ours.

**Validation.** With a floor of 0.35, every wave of every bass recipe ends at ≥ 0.35. Off leaves tables unchanged. At 0.25, Neuro's lowest share rises from 0.20 to 0.25 and Wobble's from 0.22 to 0.25; the medians are unchanged.

**Tests.** `testFundamentalFloor`.

**Audio.** `item9_*`: Neuro and Wobble, floor off and 0.4.

**Performance.** One 256-point analysis per wave when on.

**Limitation.** It acts on harmonic 1 only. A bass whose weight sits in harmonic 2 (an octave-up sub) is not helped.

## Measurements

### CI

Run 46567240817 on `1ae970d` (this report's content) passed all three jobs. Files are in `milestone-2/` (copied from `ci-results/dev/wavpak-phase1`).

- **Version 1** is byte-identical to build 11: 884 tables on Darwin arm64 and on Linux x86-64.
- **Version 2 clean tables, Mac against Linux:**
  - 850 tables, including the 102 new option fixtures (7,520,256 samples).
  - 0 samples outside ±1 step.
  - Worst spectral difference −116.6 dB (Talking, Acid). In report 2 it was −109.1 dB (Sync); Sync is now −118.0 dB.
- **Version 2 vintage tables**, reported separately: 196 samples beyond ±1 step in 47 of 204 tables. All 196 are whole single quantisation levels and none are anything else (M1-3).
- **Version 1 Mac against Linux**, for comparison: 844,874 clean samples outside ±1 step, unchanged from report 2.
- **Unit tests on the Mac**: 1617, 68 and 2494 checks (existing suites) and 129 (`wavpak_test`), all passing.

### Performance

Time per table in milliseconds, one thread, recipe defaults, from the same CI run (`milestone-2/timing-*.txt`):

| Platform | v1 mean | v2 mean | v2 slowest | 128 tables, v1 / v2 |
| --- | --- | --- | --- | --- |
| Apple Silicon (macos-15 runner) | 0.15 | 0.78 | 2.38 (Talking) | 20 ms / 100 ms |
| Linux x86-64 (ubuntu-24.04 runner) | 0.16 | 0.49 | 1.28 (Talking) | 21 ms / 63 ms |

Version 2's cost is the double-precision spectral morph for the bass recipes. A 4 × 32-table pack takes about 0.1 s. The CI runners are shared virtual machines, so expect some run-to-run variation.

## Tests executed

| Test | Where | Result |
| --- | --- | --- |
| `wavpak_test` | Linux container, CI Mac and Linux | 129 checks, 0 failed (96 at the start of Milestone 2) |
| `legacy_check.sh` | Linux container, CI Mac and Linux | v1 byte-identical (884 tables); v2 repeatable (1,054 tables) |
| Cross-platform v2, `--target-lsb 1` | CI | 850 clean tables, 0 samples outside ±1 step |
| `boundary_study`, `slider_effect`, `sync_reference`, `levels_study` | Linux container | Outputs in `milestone-2/` |
| `render_audition` | Linux container | 54 WAVs on the evidence branch |
| Existing unit tests (`make test`) | CI Mac | Pass (needs SDL; not runnable in the container) |

## Files

| File | Change |
| --- | --- |
| `src/generator.hpp`, `.cpp` | `useSeed64`; grit, sync, bandwidth, normalisation and fundamental floor in version 2; `syncCoefficients`, `harmonicsForNote`, `bandwidthForNote`, `bandwidthGain`, `fundamentalShare`, `normaliseName` |
| `src/wtprocess.hpp`, `.cpp` | `tieTolerance` and `harmonicReliability` made public |
| `tests/wavpak_test.cpp` | Tests for seed zero, grit, sync, bandwidth, normalisation and fundamental floor |
| `tools/research/` | `boundary_study`, `slider_effect`, `sync_reference`, `levels_study`, `render_audition` |
| `tools/repro/` | `timing.cpp`; vintage level check in `compare_repro.py`; Milestone 2 fixtures in `repro_tables.cpp` |
| `.github/workflows/build-macos.yml` | Timing on Mac and Linux, published with the results |
| `docs/wavpak/` | This report, `ALGORITHMS.md`, `research/LITERATURE.md`, `milestone-2/` |

## Decisions and open questions

| ID | Question | Recommendation |
| --- | --- | --- |
| M2-1 | Phase-rule edge (ALGORITHMS.md §1): leave as is, alternate the edge by harmonic, or nudge parameters | Leave as is; the remaining jumps are rare and come from the topology, not from rounding |
| M2-2 | Gate bass alignment by fundamental reliability (Neuro, Talking) | Study first: it changes version 2 output for those two |
| M2-3 | Smoothed RMS: gain smoothness (implemented) or output-RMS smoothness | Gain smoothness |
| M2-4 | Sync square grit as pulse width (implemented) instead of version 1's fold, which silences it at 0.5 | Approve |
| M2-5 | Add `-ffp-contract=off` for the version 2 analysis code (R28) | Not needed while the ±1 target is met; revisit if a new platform fails |
| M2-6 | Milestone 2 defaults: bandwidth 127, wave-peak normalisation, floor off, so version 2 tables are as before unless asked | Keep; the bank planner (item 12) will choose per bank |
| Q10 | `main` workflow to `macos-15` | Product-owner authorisation, still outstanding |

## Limits

- The cross-platform evidence covers two platforms, one compiler each.
- Grit, bandwidth, level and floor choices are engineering defaults that have not been listened to by the product owner yet. The renders are for that.
- Hardware playback on an Osiris has not been tested.
- DSP-Lab is untouched, as instructed.

## Status against the 37 sections (changes since report 2)

| § | Requirement | Status |
| --- | --- | --- |
| 16 | Harmonic generation and bandwidth | Profiles, taper and register helper done (item 7) |
| 17 | Nonlinear processing | Grit corrected (item 5); sync in closed form, fold aliasing −120 dBFS (item 6) |
| 19 | Fundamental preservation | Optional energy floor done (item 9); alignment gating open (M2-2) |
| 20 | Normalisation | Five modes done (item 8); preserve-source-gain with item 11 |
| 28 | Auditioning | Offline renders for review; in-app auditioning not started |
| 29 | Performance | Measured on Apple Silicon and Linux in CI |
| 31 | Validation and regression | 129 checks; fixtures extended; cross-platform job covers the new options |
| 35 | Research references | Done (`research/LITERATURE.md`), with established findings separated from our choices |

All other sections: as in report 2.

## Next

After review of Milestone 2: editor source snapshots (item 10), then non-destructive genetic generation (item 11), as response 03 directs.

## How to review Milestone 2

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-2-audio`
2. Legacy equivalence and v2 repeatability: `tools/repro/legacy_check.sh`.
3. Unit tests without the UI libraries: build `tests/wavpak_test.cpp` with `src/seeds.cpp`, `src/generator.cpp`, `src/wtprocess.cpp` and `ext/pffft/pffft.c` (as in the Linux CI job).
4. Research tools: each file in `tools/research/` builds the same way and prints its report. Their outputs are in `milestone-2/`.
5. Listen: the `evidence/wavpak-milestone-2-audio` branch, starting with `index.txt`.
