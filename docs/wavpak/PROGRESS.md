# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

Report 2, 1 December 2026, after Milestone 1. Branch: `dev/wavpak-phase1` (not merged into `main`). Base: `main` at
`87e70ad` (build 11). Report 1 (review and measurements, commit `f5beb08`) is in this file's history.

## Status

Milestone 1 covers items 1–4 of the implementation sequence in independent engineering response 02: generator
versioning with legacy regression fixtures, the 64-bit seed architecture, the phase-interpolation correction and
cross-platform reproducibility tests. All four are implemented, with test evidence from Apple Silicon and Linux x86-64.

- **Version 1 is byte-identical to build 11** on both platforms: 884 fixture tables, compared against the build 11
  generator compiled from commit `87e70ad` on the same machine.
- **Version 2 meets the ±1-step cross-platform target** on clean tables: Apple Silicon against Linux x86-64, 748
  tables, 6,684,672 samples, none more than one 16-bit step apart; worst spectral difference −109.1 dB (Sync).
  Version 1 on the same comparison: up to 40,950 steps apart (Neuro), 844,874 samples outside the target.
- **The phase-tie defect (OS-014) is corrected in version 2** and the correction is shared by every generator path.

Nothing from items 5–19 has started. The four-bank generator, Pull from Editor, genetic source mutation and diversity
analysis are still design only. The existing single-table window and every other existing feature use version 1 and
are unchanged.

Final engineering acceptance is not claimed. The cross-platform target is met on the fixture set and the two CI
platforms; it is an engineering target (D4), not a guarantee.

## Branch and commits

| Commit | Content |
| --- | --- |
| `4f5cd56`, `3ac77da`, `f5beb08` | Report 1: audit harness, dev-branch CI, `macos-15` runner, report |
| `bcd3958` | Items 1–4: versions, seeds, phase rule, reproducibility tools and CI jobs |
| `772abf3` | Comparison diagnostics (per-wave and per-harmonic detail) |
| `5567d9a`, `ae6db72` | A double-precision random-walk path, then its revert: the next CI run showed it wasn't the cause |
| `b4e9db8` | Version 2 keyframe analysis and oversampled synthesis in double precision |
| this commit | Report 2 and its evidence (`docs/wavpak/milestone-1/`) |

CI run 46556588793 on `b4e9db8`: Mac build and tests, Linux reproducibility job and cross-platform comparison all
passed. Results branch: `ci-results/dev/wavpak-phase1`.

## What was implemented

### 1. Generator versioning and legacy regression fixtures (D1)

- `gen::Params::version`. 1 is the default and reproduces build 11; 2 carries the output-changing corrections. The
  single-table Generate window, Mutate & Breed and the card tool all still use version 1.
- `tools/repro/legacy_check.sh` extracts `src/generator.cpp`, `generator.hpp`, `wtprocess.cpp` and `wtprocess.hpp` at
  `87e70ad` from git, compiles them and the current sources with the same compiler and flags, generates the fixture
  set with each (`tools/repro/repro_tables.cpp`, version 1 set compiled against the old API) and requires the two
  outputs to be byte-identical. It also requires version 2 to repeat exactly.
- Fixture set: 17 recipes × 4 seeds (1, 427, 2024, 9999) × 13 variants (defaults; all sliders at 1 with 8 keyframes;
  the other morph mode; 64 waves; ping-pong, stepped and random-walk motion; S950, SP-1200 and Crush; start from
  waves; mutated; bred) = 884 tables. Version 2 adds 68 tables from 64-bit seeds.
- Because both sides are compiled on the machine running the check, the check is valid on any platform, including
  ones whose version 1 output differs from other platforms' (OS-014). Per-platform stored hashes are not used: they
  would also fail on harmless compiler updates.

### 2. 64-bit seed architecture (section 9)

- `src/seeds.hpp`, `src/seeds.cpp`: `derive(master, stream, version, bank, slot, attempt, recipe)` chains the
  SplitMix64 finaliser over the inputs (`absorb(h, v) = mix(h ^ mix(v + 0x9E3779B97F4A7C15))`), integer arithmetic
  only, so it is identical on every platform. Streams: PLAN, PARAMS, SYNTH, WALK, MUTATION. Unused inputs are −1.
  The derivation is written out in the header; `tools/repro/seeds_reference.py` is an independent Python
  implementation whose values the tests check.
- `gen::Params::seed64` seeds the recipe directly when nonzero, and the random walk takes its own WALK stream from it.
  Names show the top 16 bits (`Reese_7F3A`); the full seed is kept separately. 0 keeps the legacy 4-digit seed.
- No clock or entropy is read during generation. `seeds::fromEntropy()` exists for a future Randomise button only.
- Not yet built: the bank planner that uses PLAN and PARAMS (item 12).

### 3. Phase interpolation correction (D3)

One shared function, `wt::interpolateHarmonic()` in `src/wtprocess.cpp`, used by the spectral morph
(`wt::morph`, `wt::morphKeyframes`), the generator's motion blend (ping-pong, random walk), the crossfade's spectral
fallback and the start-from-my-waves blend. Version 1 paths keep their original expressions.

For each harmonic, with relative levels rA = magA / maxA and rB = magB / maxB:

- **Reliable harmonics** take the spectral blend: level (1 − t)·magA + t·magB, phase phA + d·t, where d is the shorter
  way round, except that differences within a tie zone of π turn the positive way whichever side of π rounding put
  them. Tie zone = 10⁻⁴ rad (the approved provisional value), widened by each harmonic's estimated phase noise
  (10⁻⁵ / r per side), capped at π/2.
- **Faint harmonics** (relative level below 10⁻⁴ on either side) are crossfaded as complex numbers instead. Their
  phase is mostly rounding noise, and a crossfade involves no choice of direction.
- Between 10⁻⁴ and 10⁻³, a smoothstep on a log scale blends the two results.

Why it grew beyond the approved tie rule, from measurements during this milestone:

| Step | Finding | Change |
| --- | --- | --- |
| Tie rule alone | Neuro still differed by up to 18,450 steps between builds | — |
| Diagnosis | Harmonic 13 of a Neuro keyframe is at 1.8 × 10⁻⁶ of the loudest; its phase is rounding noise (1.571 vs 1.560 rad between builds), and the old rule turned it half a circle in whichever direction that noise pointed as it grew in the next keyframe | Fade the rotation out for faint harmonics |
| First fade design | Widening the tie zone with the noise estimate could reach π for very faint harmonics, which moved the rule's one discontinuity to a phase difference of zero, where two noisy, nearly equal phases sit | Cap at π/2; crossfade faint harmonics instead of rotating them |
| Remaining ~2-step differences | Smooth single-precision noise (FFT, phase and level arithmetic) | Version 2 spectral morph in double precision (a 256-point DFT with a fixed twiddle table) |
| One sample at 2 steps between Mac and Linux (Neuro, random walk) | Phase differences proportional to harmonic number with matching fundamentals: the bass rule time-shifts each keyframe so its fundamental sits at −π/2, multiplying a ~10⁻⁶ rad difference in the measured fundamental phase by k | Version 2 measures keyframe harmonics with a double-precision FFT, does the oversampled synthesis of Neuro, Bell, Fold and the shared saturation with double `sin`, and rotates in double |

A first guess at that last cause (single-precision random-walk path) was implemented, measured to make no difference
on the next CI run, and reverted.

Validation in `tests/wavpak_test.cpp`, as the review listed:

| Case | Result |
| --- | --- |
| Exact opposite phases | Turn positive from either side and any start phase; at t = 0.5 every harmonic is a quarter turn on, levels unchanged (within 2 × 10⁻⁴) |
| Near-opposite, both sides of the boundary | Inside the zone positive, outside the shorter way; the one discontinuity measured at −(π − 10⁻⁴): step +3.141693 just below, −3.141493 just above |
| Rounding differences | A tie nudged by ±10⁻⁵ samples: version 2 output changes by 3.2 × 10⁻⁶, the legacy rule by 3.83 |
| Low-amplitude harmonics | A harmonic at 10⁻⁶ of the loudest with two different noisy phases: same result within 10⁻⁴ rad, the audible side's phase; a weak but reliable harmonic (2 × 10⁻³) nudged by its own noise estimate either side of π: same direction |
| Zero-amplitude harmonics | Silent on one side: the other side's phase, level ramping; silent on both: zero, no NaN |
| Continuity | Level swept from 10⁻⁸ to 1: largest change between neighbouring steps 9.2 × 10⁻⁵ (sweep step ~1.8 × 10⁻⁴ decades); phase swept round the circle away from the zone edge: no jump; both sides faint, phase swept round: no jump |
| Spectral morph, keyframe morph | Rule passed through; keyframes exact; wave-by-wave and per-segment results identical |
| Crossfade fallback | Crossfade itself ignores the rule; the thinned crossfade's spectral redo uses it (generator test below) |
| Ping-pong and random walk | Generator test: a tie nudged ±10⁻⁵ samples, version 2 within 2.5 × 10⁻⁶, version 1 differs by 1.9, on sweep spectral, sweep crossfade with fallback, ping-pong spectral and crossfade, and random walk |
| Source-based mutation | Source mutation does not exist yet (item 11). The existing start-from-my-waves blend uses the shared function and is in the cross-platform fixture set |
| Neuro, Talking, Sub cross-platform | Version 1 → 2, Apple Silicon vs Linux: Neuro max 40,950 → 1 step, Talking 31,327 → 1, Sub 2,595 → 1 |

### 4. Cross-platform reproducibility tests (D4)

- `tools/repro/compare_repro.py` measures, per table and per recipe: maximum error and RMS error in 16-bit steps,
  spectral error (largest harmonic-level difference, dB re full scale) and the number of samples outside the target,
  with clean and vintage tables reported separately. `--target-lsb 1` fails on any clean-table sample outside ±1 step;
  `--details` prints per-wave and per-harmonic diagnostics for any table outside it.
- CI: the Mac job and a new Linux x86-64 job each run the legacy check and keep their fixture output; a third job
  compares them and fails if the target is missed. The reports are published to `ci-results/dev/wavpak-phase1` and
  copied into `docs/wavpak/milestone-1/`.
- Vintage tables: their quantisation turns a rounding-sized difference sitting on a level boundary into a whole level
  (16 steps at 12 bits, 256 at 8 bits). They are reported separately, not held to the target: 160 of 204 identical,
  200 samples in 44 tables differ by one 12-bit level. This is intentional quantisation, not a DSP defect; the vintage
  algorithms themselves are unchanged.

## Measurements

### Apple Silicon (macos-15, Apple clang 17) vs Linux x86-64 (ubuntu-24.04, gcc), fixture set

| | Version 1 | Version 2 |
| --- | --- | --- |
| Clean tables compared | 680 | 748 (incl. 64-bit seeds) |
| Bit-identical tables | 10 | 18 |
| Samples outside ±1 step | 844,874 in 137 tables | 0 |
| Worst maximum error | 40,950 steps (Neuro) | 1 step |
| Worst RMS error | 7,613 steps (Neuro) | 0.24 steps (Sync) |
| Worst spectral error | −18.2 dB (Neuro) | −109.1 dB (Sync) |
| Vintage tables, samples beyond one step | 103,522 in 62 tables | 200 in 44 tables (single 12-bit level flips) |

Per recipe, version 2 (clean): maximum error 1 step everywhere; worst spectral error per recipe from −137.6 dB
(Evolving) to −109.1 dB (Sync). Full tables: `milestone-1/cross-platform-v1.txt`, `cross-platform-v2.txt`.

### Generation time (Linux x86-64 container, one thread, 136 tables)

| Version | Per table | 128 tables |
| --- | --- | --- |
| 1 | 0.20 ms | about 26 ms |
| 2 | 0.56–0.67 ms (three runs) | about 72–86 ms |

The double-precision paths cost about 0.4 ms per table. A plain double DFT was tried first (4.0 ms per table) and
replaced by a radix-2 FFT with the same twiddle table: identical exported output in 727 of 748 tables, the rest within
one step. Apple Silicon timing for version 2 is not yet measured separately; the audit's timing covers version 1.

### What version 2 changes in sound, against version 1 (same seeds)

Measured over seeds 1, 427, 2024 and 9999 at defaults and with every slider at 1 (8 tables per recipe), as the largest
sample difference (tables peak at ±0.95):

| Recipes | Version 1 vs 2 |
| --- | --- |
| Hoover, Stab, Acid, Warm, Glassy, Evolving, Pluck, Choir | Identical |
| Sub, Wobble, Strings, Fold, Sync, Bell | At most 1.7 × 10⁻⁵ (at most one 16-bit step): double-precision analysis and synthesis |
| Reese | 0.026 (836 steps): near-silent harmonics no longer turn |
| Talking | 1.17 |
| Neuro | 1.90 |

Neuro and Talking change audibly because their tie-driven in-between waves were arbitrary before. No listening
comparison has been done yet.

## Tests executed

| Test | Where | Result |
| --- | --- | --- |
| `make test`: `card_test`, `process_test`, `morph_test`, `wavpak_test` | Mac CI, run 46556588793 | 1617, 68, 2494 and 89 checks, 0 failed |
| `wavpak_test` | Linux CI and Linux container | 89 checks, 0 failed |
| `tools/repro/legacy_check.sh` | Mac CI, Linux CI, Linux container | Version 1 byte-identical to `87e70ad`, 884 tables; version 2 repeatable, 952 tables |
| Cross-platform comparison | CI `cross-platform` job | Target met, version 2 clean tables |
| Existing integration checks (SD card export, batch, generator with afinfo, screenshots) | Mac CI | Passed |
| Simulated rounding change (gcc with and without FMA) | Linux container | Version 2 clean tables within ±1 step |

Commands: `make test`; `tools/repro/legacy_check.sh`; `python3 tools/repro/compare_repro.py <a.bin> <a.txt> <b.bin>
<b.txt> --target-lsb 1`; `python3 tools/repro/seeds_reference.py`.

## Modified files (Milestone 1)

| File | Change |
| --- | --- |
| `src/generator.hpp`, `src/generator.cpp` | `version`, `seed64`; version 2 paths: shared phase rule in the motion blend and source blend, double-precision keyframe analysis and oversampled synthesis, double-precision bass rotation; names from 64-bit seeds |
| `src/wtprocess.hpp`, `src/wtprocess.cpp` | `PhaseRule`, `phaseStep`, `interpolateHarmonic`; version 2 spectral morph in double precision; legacy paths unchanged |
| `src/seeds.hpp`, `src/seeds.cpp` | New: seed derivation |
| `tests/wavpak_test.cpp` | New: 89 checks |
| `tools/repro/` | New: fixture writer, legacy check, comparison, seed reference |
| `Makefile` | `wavpak_test` target; `seeds.cpp` in the test and tool builds |
| `.github/workflows/build-macos.yml` | Reproducibility step and artifact on the Mac job; Linux job; cross-platform job |
| `tools/audit/run_audit.sh` | Links `seeds.cpp` |
| `docs/wavpak/` | This report and `milestone-1/` evidence |

## Decisions and open questions

| ID | Question | Recommendation |
| --- | --- | --- |
| M1-1 | The phase rule grew beyond the approved tie rule: per-harmonic reliability, a crossfade for faint harmonics, and double precision. Approve the design, or ask for an alternative? | Approve as provisional; the constants (10⁻⁴ rad zone, 10⁻⁵ noise, 10⁻⁴–10⁻³ fade) need review |
| M1-2 | Version 2 changes Neuro and Talking audibly relative to version 1 at the same seeds | Expected (the version 1 in-betweens were arbitrary); listen to examples before item 12 |
| M1-3 | Vintage tables differ across platforms by whole quantisation levels in 44 of 204 tables | Accept as inherent to quantisation and keep reporting it, or ask for a mitigation study |
| M1-4 | Should the editor's own morph features (keyframe morph, blank fill, batch) also move to the version 2 rule? They still use the legacy rule | Leave unchanged in Phase 1 unless approved: it would change existing editor behaviour |
| Q10 | Move `main`'s workflow to `macos-15` (`main` cannot build while it requests `macos-14`) | Needs product-owner authorisation; not done |
| R1 | Research references (section 35) for the phase rule have not been consulted yet | Do before the rule is finalised, as the review requires |

## Limits

- The cross-platform evidence covers two platforms, one compiler each, and the fixture set. Other compilers, flags
  or CPUs may differ; the CI comparison will catch it for these two.
- Bit-exactness across platforms is not achieved or claimed: 18 of 748 version 2 tables are bit-identical.
- Generation time was measured in a Linux container; Apple Silicon version 2 timing is outstanding.
- Hardware playback on an Osiris has not been tested.

## Status against all 37 sections

| § | Requirement | Status |
| --- | --- | --- |
| 1 | Governance | Followed |
| 2 | Objective | In progress (foundations only) |
| 3 | Review existing architecture | Done |
| 4 | Investigate findings | Done; OS-004 seed side and OS-014 corrected in version 2 |
| 5–8 | Interface, bank configuration, default preset, profiles | Not started (items 12, 15) |
| 9 | Randomisation architecture and seeds | Seed derivation done; bank planning and stratified sampling not started |
| 10 | Recipe parameter ranges | Drafted, not implemented |
| 11–13 | Pull from Editor, snapshots, bank sources | Not started (items 10, 15) |
| 14–15 | Source manipulation, genetic evolution | Not started (item 11) |
| 16 | Harmonic generation and bandwidth | Not started (item 7) |
| 17 | Nonlinear processing | Version 2 oversampled synthesis in double precision for Neuro, Bell, Fold, saturation; Sync correction not started (item 6) |
| 18 | Analogue character | Not started |
| 19 | Fundamental preservation | Version 2 bass alignment in double precision; energy floor not started (item 9) |
| 20 | Normalisation | Not started (item 8) |
| 21 | Motion and morphing | Phase interpolation corrected in version 2 for all motions |
| 22 | Vintage | Unchanged; cross-platform behaviour measured |
| 23–25 | Quality, diversity, statistics | Not started (item 13) |
| 26 | Data integrity and provenance | Version field exists for provenance; storage not started (items 14, 16) |
| 27 | Export | Not started (item 17) |
| 28 | Auditioning | Not started |
| 29 | Performance | Version 2 cost measured (Linux); within the D5 budget |
| 30 | Visual interface | Not started |
| 31 | Validation and regression | Legacy fixtures, cross-platform tests, `wavpak_test` (89 checks) in CI on two platforms |
| 32 | DSP-Lab | Fixture writer and comparison tools exist; DSP-Lab layout not started (item 18) |
| 33 | Phase 2 engines | Deferred |
| 34 | Reusable architecture | Seeds and phase rule are UI-free modules |
| 35 | Research references | Not yet consulted |
| 36 | Deliverables | Test commands, measurements, performance, commit reference, review instructions, open decisions: this report |
| 37 | Acceptance | Not claimed |

## How to review Milestone 1

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1`
2. Legacy equivalence on your machine: `git submodule update --init ext/pffft`, then `tools/repro/legacy_check.sh`
   (needs full history for `87e70ad`).
3. Unit tests without the UI libraries: build `tests/wavpak_test.cpp` with `src/seeds.cpp`, `src/generator.cpp`,
   `src/wtprocess.cpp` and `ext/pffft/pffft.c` (see the Linux CI job for the exact commands), or `make test`.
4. Cross-platform: run `tools/repro/repro_tables v2 ...` on a second machine and compare with
   `tools/repro/compare_repro.py --target-lsb 1`.
5. The phase rule: `wt::interpolateHarmonic` and `wt::phaseStep` in `src/wtprocess.cpp`, documented in
   `src/wtprocess.hpp`; its uses are the `PHASE_POSITIVE_TIE` and `precise` branches in `src/generator.cpp`.
6. Seeds: compare `src/seeds.cpp` with `tools/repro/seeds_reference.py`.
