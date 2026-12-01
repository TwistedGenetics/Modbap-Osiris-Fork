# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

Report date: 1 December 2026. Branch: `dev/wavpak-phase1`. Base: `main` at `87e70ad` (build 11).

## Status in one paragraph

Phase 1 is at the end of review and planning. **No Phase 1 feature has been implemented yet**: the four-bank
generator, Pull from Editor, genetic source mutation and spectral diversity analysis exist only as a design. No file
under `src/` has changed. What is complete is the source review against §3–§4, a reproducible measurement harness,
measurements on Linux and on an Apple Silicon CI runner, a CI path that tests development branches without releasing
them, and a list of decisions that need approval before implementation starts. The measurements confirmed a defect
with direct consequences for §9 reproducibility: the same seed produces audibly different Neuro and Talking tables on
Mac and on Linux (OS-014).

## Branch and commits

| Item | Value |
| --- | --- |
| Branch | `dev/wavpak-phase1` (not merged into `main`) |
| Base | `87e70ad` on `main`, unchanged |
| Commits on the branch | `4f5cd56` audit harness and dev-branch CI · `3ac77da` CI runner moved to `macos-15` · the commit adding this report (see `git log`) |
| CI results | branch `ci-results/dev/wavpak-phase1`: unit-test and integration logs, audit results, the 2048-point table dump and screenshots from the Mac runner |
| Last CI run | 46550213357 on `3ac77da`: success, all steps; Publish release skipped as intended |

## Completed

1. **Source review** of the files listed in §3, against the findings in §4.
2. **All 13 findings checked**, with 4 new ones found (OS-014 to OS-017). See the findings table below.
3. **Measurement harness** in `tools/audit/`, reproducible with one command. It reads the generator; it never
   modifies the source tree (oversampling variants are compiled from copies under `build/audit`).
4. **Cross-platform measurement**: the same 340 tables generated on the Mac runner and on Linux, compared.
5. **CI for review branches**: `dev/**` pushes build and run every existing test on Apple Silicon, run the audit,
   and publish results to `ci-results/<branch>`. Releases now come only from `main` and tags.
6. **CI runner replacement**: GitHub now refuses `macos-14` ("The configuration 'macos-14-arm64-us-default' is not
   supported"); `macos-15` works on this branch.
7. **Phase 1 plan**: architecture, seed derivation, bank planning, quality and diversity, Pull from Editor and source
   mutation, DSP changes, window design, project format, test plan and delivery stages. Shared with the product owner
   as a document; the parts the reviewer needs are summarised in this report.

## In progress

Nothing is being implemented until the decisions below are answered. The next work, once D1–D4 are decided, is
stage 1 (engine changes, no UI): the generator version field and a test that pins version 1 to build 11's output,
64-bit seed derivation, the morph tie fix, the grit fixes and Sync, then bandwidth profiles and normalisation modes.

## The four focus areas

| Area | Status | What exists | What doesn't yet |
| --- | --- | --- | --- |
| Four-bank generator (§5–§10) | Designed, not built | Findings OS-001 to OS-005 confirmed and measured; bank planning design (exact recipe counts by largest remainder, Latin-hypercube parameter spread fixed per slot, 64-bit derived seeds per bank, slot and attempt) | Any code: `BankConfig`, planner, staging card, presets, profiles, window |
| Pull from Editor (§11–§13) | Designed, not built | Snapshot design (immutable copies, four capture modes, library of snapshots, saved in the project) | Any code |
| Non-destructive genetic mutation (§14–§15) | Designed, not built | Preservation defined mathematically (below); mutation operators specified in the harmonic domain; existing `gen::mutate`/`gen::breed` (genes = recorded random draws) reviewed as the base | Any code. Note: the existing mutation acts on recipe random draws, not on a source wave; source mutation is new work |
| Spectral diversity (§24) | Designed, not built | Feature vector and retry design; the measurement code in `tools/audit` already computes energy-normalised harmonic-level distances, which the diversity metric will build on | Any code; the threshold (D6) |

Source preservation, as designed: for each frame and harmonic k,
`A_out = p·A_source + (1−p)·A_processed` and `φ_out = arg(p·e^{iφ_source} + (1−p)·e^{iφ_processed})`. At p = 100%
the source samples are copied, not resynthesised, so the output is the source exactly.

## Findings against §4, with evidence

| ID | Status | Evidence | Proposed resolution |
| --- | --- | --- | --- |
| OS-001 | Confirmed | `bankCount` slider is 1–32 (`src/gendialog.cpp`) | Up to 32 per bank, 128 per WavPak |
| OS-002 | Confirmed | `cardFreeSlots()` walks free slots from the selection | Per-bank, per-slot plan |
| OS-003 | Confirmed | Mixed mode calls `gen::defaults(type)` | Per-recipe ranges, stratified |
| OS-004 | Confirmed, measured | 4-digit seeds; a repeat within 128 `nextSeed()` draws for 1023 of 2000 start seeds (51%), within 32 for 21 (1%) | 64-bit derived seeds |
| OS-005 | Confirmed | No duplicate check in the loop | Hash of 16-bit export data plus byte compare |
| OS-006 | Confirmed | No similarity check | Feature-vector distance, provisional threshold |
| OS-007 | Confirmed, measured | Max/min RMS across frames after per-wave peak normalisation: Neuro 6.3 dB, Fold 5.7 dB, Wobble and Bell 4.6 dB; worst adjacent step Neuro 4.1 dB | Normalisation modes; legacy default kept |
| OS-008 | Agreed, not measurable here | Depends on the undocumented Osiris oscillator | Bandwidth profiles, register helper, no alias-free claims |
| OS-009 | Confirmed, measured | Grit effect (0 = none): Hoover 0.000, Glassy 0.000, Stab 0.050. Hoover never reads grit; Glassy's grit factor scales every harmonic equally and peak normalisation removes it | Fix in generator version 2 (D1, D2) |
| OS-010, OS-011 | Confirmed | `Slot` has filled, name, source, waveCount, samples only | Provenance and lock fields, project version 2 |
| OS-012 | Not a defect at current cost | 0.2 ms per table; 128 tables ≈ 26 ms (Linux x86-64) and ≈ 32 ms (Apple Silicon CI runner), one thread | Few tables per frame with progress and Cancel (D5) |
| OS-013 | Confirmed | Only `card_test`, `process_test`, `morph_test` | `tests/wavpak_test.cpp` |
| OS-014 (new) | Confirmed, measured on two platforms | Spectral morph turns each harmonic's phase the shorter way; at exactly opposite phases rounding decides. Ties in 10/10 Neuro and Talking tables (374 and 594 ties). Mac vs Linux, same seeds: Neuro up to 38 516 and Talking up to 29 497 16-bit steps apart in all 20 tables each; 2 of 20 Sub tables (8 keyframes) up to 194 steps, from a tie on harmonic 3 | Deterministic tie rule in generator version 2 (D3) |
| OS-015 (new) | Confirmed, measured | Sync harmonic-level error against a 65536-point build: 9.0e-3 at 2048, 3.3e-3 at 8192, 1.5e-3 at 16384 | Sync from its exact Fourier series |
| OS-016 (new) | Measured | Fundamental share of energy: Sub 97.7–99.3%, Reese 79.6–86.9%, Talking 31.7–66.6%, Neuro 23.8–68.2%, Wobble 23.1–44.4% | Optional energy-share floor |
| OS-017 (new) | Confirmed | SD Card undo holds one snapshot | Meets "one undoable operation"; noted |

Every other recipe differs between Mac and Linux by at most one 16-bit step in a few samples: 339 of the 340 tables
are not bit-identical after export, so a bit-exact cross-platform guarantee is not achievable with platform maths
libraries; this supports D4 option (b).

## Architectural decisions (proposed, awaiting approval)

- **Generator versioning (D1):** version 1 reproduces build 11 exactly and stays the single-table default; version 2
  carries all output-changing fixes and is used by the WavPak generator.
- **Non-UI core:** new modules `source.cpp` (snapshots), `wavpak.cpp` (planning, seeds, retries), `quality.cpp`
  (checks and diversity) and a staging card, with the window (`wavpakdialog.cpp`) as the only UI. The command-line
  tool drives the same code for CI and DSP-Lab.
- **Seeds:** 64-bit master seed; derived seeds by chaining the existing SplitMix64 finaliser over stream tag, version,
  bank, slot and attempt; recipe plan stream independent of slot and attempt; clock never read during generation.
- **Staging and commit:** generation writes a copy of the card; Commit applies it as one undo step.
- **Execution (D5):** a few tables per frame on the UI thread rather than a worker thread.
- **Project format:** version 2 adds only optional fields (`locked`, `provenance`, `sources`, `wavpak`). The current
  loader ignores unknown keys and doesn't check the version, so old builds still open new projects (dropping the new
  data if they save).
- **Export:** existing code unchanged; nothing added inside bank folders.

## Problems and blockers

| Problem | Effect | Status |
| --- | --- | --- |
| Decisions D1–D9 unanswered | Stage 1 changes generator output, so it waits for D1–D4 | Blocking implementation |
| OS-014 cross-platform divergence | Same-seed reproducibility already broken between Mac and Linux for Neuro, Talking and some Sub tables | Fix designed (D3), not applied |
| `macos-14` runner refused by GitHub | `main` cannot build or release until its workflow moves to `macos-15` | Fixed on this branch only; `main` unchanged per instructions |
| Ubuntu package servers unreachable from my workspace | The existing unit tests could not be run on Linux here; they were run on the Mac runner | Worked around via CI |
| CI artifact downloads blocked by the workspace proxy | Results must come back through a git branch | Worked around (`ci-results/...`) |
| §35 references not yet consulted | No literature has been checked; no citation is made in the plan | Outstanding |

## Questions for the product owner and independent engineering

| ID | Question | Recommendation |
| --- | --- | --- |
| D1 | Ship fixes as generator version 2 and keep version 1 bit-for-bit, or change output in place? | Version 2 |
| D2 | What grit should mean for Hoover (saturation), Glassy (denser partials) and Stab (drive into the resonance)? | As listed, pending listening |
| D3 | Tie rule for opposite phases: always turn the positive way, pass through zero, or leave? | Positive way, within 1e-4 rad of π |
| D4 | Reproducibility: same build and platform only, or also across platforms within a tolerance? | Across platforms within ±1 16-bit step after D3, checked by a Linux CI job |
| D5 | Worker thread, or a few tables per frame? | A few tables per frame |
| D6 | Near-duplicate threshold default | One provisional default, visible, never relaxed silently |
| D7 | Recipe weights and ranges for the 24 profiles | Drafted by Claude, approved by ear |
| D8 | MIDI auditioning (no MIDI input exists today) | Pitch and computer-keyboard notes in Phase 1; MIDI later |
| D9 | Preservation at 100% with diversity on | Warn and report; never alter the source |
| Q10 | Move `main`'s workflow to `macos-15` now, separately from Phase 1? | Yes, as its own small change on `main` |
| Q11 (reviewer) | Is the harmonic-level distance (energy-normalised, phase ignored) acceptable as the basis of the diversity metric? | — |

## Modified files

No application source file has changed. On this branch:

| File | Change |
| --- | --- |
| `.github/workflows/build-macos.yml` | Runs on `dev/**`; releases only from `main` and tags; audit step; results branch for `dev/**`; failure logs scoped to `main`; runner `macos-15` |
| `tools/audit/audit.cpp` | New: slider effect, RMS spread, fundamental share, seed collisions, timing |
| `tools/audit/dump_tables.cpp`, `tools/audit/dump_one.cpp` | New: table dumps for comparison |
| `tools/audit/compare.py` | New: oversampling convergence, keyframe vs in-between errors, phase-tie count |
| `tools/audit/compare_platforms.py` | New: cross-platform comparison |
| `tools/audit/run_audit.sh` | New: builds and runs the audit |
| `docs/wavpak/audit-results-linux.txt`, `audit-results-macos.txt`, `cross-platform-87e70ad.txt` | New: results |
| `docs/wavpak/PROGRESS.md` | This report |

## Tests executed and results

| Test | Where | Command | Result |
| --- | --- | --- | --- |
| Existing unit tests (`card_test`, `process_test`, `morph_test`) | Mac CI run 46550213357, macos-15 arm64 | `make test` | 1617 checks, 0 failed · 68 checks, 0 failed · 2494 checks, 0 failed |
| SD card export integration | Same run | workflow step "Test SD card export" | "SD card export checks passed" |
| Batch processing integration | Same run | "Test batch processing" | "Batch checks passed" |
| Generator integration (153 tables, afinfo, determinism) | Same run | "Test the wavetable generator" | "Generator checks passed" |
| App launch, bundle and screenshots | Same run | smoke test, bundle check, screenshot mode | All passed; 11 screenshots |
| Generator audit | Same run, and Linux x86-64 | `tools/audit/run_audit.sh` | Results files in `docs/wavpak/` |
| Cross-platform comparison | Linux | `tools/audit/compare_platforms.py` | 339 of 340 tables differ after export; see OS-014 |

The new Phase 1 tests (§31) do not exist yet, because the code they test does not exist yet.

## DSP measurements

All on the build 11 generator, `87e70ad`. Full output: `docs/wavpak/audit-results-*.txt`.

| Measurement | Result |
| --- | --- |
| Time per table | 0.2 ms (Linux x86-64, gcc 13.3); 0.2 ms (Apple Silicon CI runner, Apple clang 17); 128 tables ≈ 26 ms and ≈ 32 ms |
| Oversampling at 2048 vs 65536 | Converged: Fold 1.3e-4, Reese 1.3e-6, Bell 8.0e-7, Strings 3.0e-7, others 0. Not converged: Sync 9.0e-3. Neuro 0.13 and Talking 0.14 are OS-014, not aliasing: keyframe waves agree to 2.4e-7, in-between waves differ by 0.13 |
| Controls with little or no effect | Hoover grit 0.000, Glassy grit 0.000, Stab grit 0.050, Sub movement 0.040, Warm movement 0.075, Warm grit 0.090, Fold brightness 0.097 |
| Frame RMS spread (peak per wave) | 0.2 dB (Sub) to 6.3 dB (Neuro) |
| Fundamental energy share | See OS-016 |
| Seed collisions | 51% of 128-table runs, 1% of 32-table runs |
| Mac vs Linux | 15 recipes within one 16-bit step; Neuro, Talking and 2 Sub tables grossly different |

Conditions: one thread; pffft built with `-DPFFFT_SIMD_DISABLE`; seeds and settings as documented in
`tools/audit/*.cpp`. The Mac results file's timing heading reads "this Linux container"; that label was hard-coded
and has been corrected for later runs. The platform line at the top of each file is the correct one.

## Status against all 37 sections

| § | Requirement | Status |
| --- | --- | --- |
| 1 | Governance | Followed: no unsupported claims; confirmed, measured and unverified items marked |
| 2 | Objective | Not started (design only) |
| 3 | Review existing architecture | Done |
| 4 | Investigate findings | Done: 13 checked, 4 new |
| 5 | Generate WavPak interface | Designed, not built |
| 6 | Independent bank configuration | Designed, not built |
| 7 | Default Vol. 1 preset | Designed (counts as specified), not built |
| 8 | Bank profiles | Not started (D7) |
| 9 | Randomisation architecture and seeds | Designed, not built; collision risk measured |
| 10 | Recipe parameter ranges | Drafted for the 9 recipes the spec didn't cover, pending approval |
| 11 | Pull from Editor | Designed, not built |
| 12 | Source snapshots | Designed, not built |
| 13 | Bank-specific sources | Designed, not built |
| 14 | Source manipulation and preservation | Preservation defined mathematically, not built |
| 15 | Genetic wavetable evolution | Operators designed, not built |
| 16 | Harmonic generation and bandwidth | Profiles designed, not built; Nyquist and DC handling reviewed |
| 17 | Nonlinear processing | Measured: converged except Sync (OS-015) |
| 18 | Analogue character | Designed (neutral-by-default stage), not built |
| 19 | Fundamental preservation | Measured (OS-016); extension designed, not built |
| 20 | Normalisation | Measured (OS-007, Glassy example confirmed); modes designed, not built |
| 21 | Motion and morphing | Reviewed; tie defect found (OS-014) |
| 22 | Vintage | Reviewed; unchanged in the plan |
| 23 | Quality assessment | Designed, not built |
| 24 | Diversity analysis | Designed, not built |
| 25 | Statistics | Designed, not built |
| 26 | Data integrity and provenance | Designed; project compatibility checked in the loader |
| 27 | Export | Reviewed; reuse planned; naming checked against `sanitize()` |
| 28 | Auditioning | Reviewed (preview resamples with libsamplerate; no MIDI input); designed |
| 29 | Performance | Measured on Linux and Apple Silicon CI; threading decision D5 |
| 30 | Visual interface | Designed, not built |
| 31 | Validation and regression | Existing suites run on this branch; audit harness added; Phase 1 tests not written |
| 32 | DSP-Lab integration | Fixture layout designed; no fixtures yet; DSP-Lab untouched |
| 33 | Phase 2 engines | Deferred, as the spec requires |
| 34 | Reusable architecture | Module split designed |
| 35 | Research references | Not yet consulted |
| 36 | Deliverables | Partly: test commands, numerical measurements, performance measurements, commit reference, review instructions and outstanding decisions are in this report; the rest depend on implementation |
| 37 | Acceptance | Not met; nothing implemented |

## How to review

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1`
2. `git diff 87e70ad origin/dev/wavpak-phase1 --stat`: only the workflow, `tools/audit/` and `docs/wavpak/` change.
3. Reproduce the measurements: `git submodule update --init ext/pffft`, then `tools/audit/run_audit.sh /tmp/audit.txt`
   (needs a C++11 compiler and python3 with numpy). Compare with `docs/wavpak/audit-results-*.txt`.
4. Cross-platform: unzip `tables_2048_macos.bin.gz` from `ci-results/dev/wavpak-phase1`, then
   `tools/audit/compare_platforms.py tables_2048_macos.bin build/audit/tables_2048.bin Mac Local`.
5. Check the OS-014 diagnosis in `src/wtprocess.cpp`, `wt::morph()`: the phase difference is wrapped into [−π, π]
   with `while` loops, so a difference of exactly ±π has no defined direction.
6. Check the workflow change: `Publish release` runs only for `main` and tags.
