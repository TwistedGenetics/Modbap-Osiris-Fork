# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

**Report 4**, 1 December 2026, after Milestone 3.

- Branch: `dev/wavpak-phase1`, not merged into `main`.
- Base: `main` at `87e70ad` (build 11).
- Earlier reports are in this file's history: report 1 `f5beb08`, report 2 `db72740`, report 3 (Milestone 2) `b7784f3`.

Where the rest of the material is:

- Algorithms: [ALGORITHMS.md](ALGORITHMS.md). Established findings are kept separate from our own choices; §9–11 are new.
- Literature: [research/LITERATURE.md](research/LITERATURE.md).
- Evidence: `milestone-3/`.
- Audio: the branch `evidence/wavpak-milestone-3-audio` (Milestone 2's audio stays on `evidence/wavpak-milestone-2-audio`).

## Status

Milestone 3 covers items 10 and 11: editor source snapshots (Pull from Editor) and non-destructive genetic source mutation. Both are implemented as UI-free modules, each with:

- dedicated tests;
- measurements;
- audio examples;
- cross-platform fixtures.

Response 04's Milestone 2 items (M2-1 to M2-6) are answered below.

- **Version 2, including the 18 new mutation tables, stays within ±1 sixteen-bit step** in three comparisons:
  - Apple Silicon against Linux: 868 clean tables, 0 samples outside, worst −116.6 dB.
  - `-O2` against the app's own `-O3 -ffast-math` flags on each platform: also 0 outside.
- **Version 1 is byte-identical to build 11 under `-O2` on both platforms**, and under the app's flags on Linux.
- **New finding — a decision for you (M3-5).** Under the app's flags on Apple clang, version 1's Bell recipe differs from build 11's generator compiled the same way. That affects 40 fixture tables; 6 of them by more than one step, up to 15,080 steps. Every other recipe is identical.
- **Nothing new is visible in the app yet.** The four-bank window (item 12) is where snapshots, per-bank sources and mutation get their controls. The existing editor and its behaviour are unchanged.

Final engineering acceptance is not claimed.

## Commits (since report 3, `b7784f3`)

| Commit | Content |
| --- | --- |
| `50799b6` | Items 10–11: `snapshot`, `snapshot_editor`, `mutation`, `source_test`, editor-level test, mutation fixtures, app-flag checks in CI |
| `ed5535b` | Gain modes, mutation by FFT (about 15× faster), −0 fingerprint fix, M2-1 and M2-2 studies, mutation study and renders |
| `ff5d9f7` | Version 1 under the app's flags measured and reported rather than failing CI; ALGORITHMS.md §1–2, 6, 9–11 |
| `70efe7e` | Version 1 loops for Neuro, Bell and Fold restored to build 11's exact structure (the version 2 branch moved outside the loop). Version 2 output unchanged. It did not remove the Bell difference (M3-5). |
| this commit | This report and the CI evidence |

**CI.** Run 46573374346 on `70efe7e` passed all three jobs.

The run on `50799b6` failed one check: the Makefile's `-ffast-math` removed a float comparison used to treat −0 as +0 in the fingerprint. `ed5535b` fixed it by comparing the bits instead.

## Response 04: Milestone 2 follow-ups

### M2-1: alternatives at the phase-rule boundary (ALGORITHMS.md §1)

`tools/research/phase_alternatives.cpp` (output in `milestone-3/phase-alternatives.txt`) tested four alternatives:

- complex interpolation near the ambiguous region (blends 0.05, 0.2 and 0.5 rad wide, plus full complex);
- energy weighting;
- trajectory tracking / unwrapping across keyframes.

Results:

- The continuous rules have no jump, but the harmonic's level falls to zero at the crossing (mid-morph for equal levels).
- Energy weighting keeps the jump for loud harmonics.
- Tracking only moves the jump, to 1.5π.

ALGORITHMS.md §1 now proves this is unavoidable. Any morph rule that is continuous in the phase difference must take the harmonic through zero level at some difference and some point of the morph. The proof uses the morph path from t = 0 to t = 1, whose endpoint is fixed. It doesn't rely only on the turn-amount argument that response 03 asked us not to depend on.

**Effect on mutation and evolution.** Every mutation setting, preservation and the hybrid amount were each swept 0 to 1 in 200 steps on four sources. No step was larger than 0.25.

**Recommendation:** keep version 2. The options are listed under decisions; this work did not delay items 10–11.

### M2-2: reliability-weighted bass alignment (ALGORITHMS.md §2)

Measured using a switch that exists only in research builds (`-DWAVPAK_RESEARCH`), so it is not in the app or the fixtures.

- The weighting makes Neuro worse: 42 → 65 large steps on the movement sweep.
- Removing alignment halves Neuro's jumps, but loses the sub's phase lock, which is the reason alignment exists.

**No output change**, as the review requires when there are no supporting measurements.

### M2-3: RMS normalisation

ALGORITHMS.md §6 now distinguishes gain smoothing (implemented, approved) from output-RMS smoothing. An output-level stabilisation mode is noted as possible future work; it would have to keep intended level evolution.

### M2-4: hard sync

Kept as approved. Version 1 is unchanged. Generation aliasing and playback aliasing are still reported separately.

### M2-5: compiler settings

No compiler restrictions were added. The regression programme was extended to the flags the app actually ships with (Makefile: `-O3 -ffast-math -fno-finite-math-only`); the fixtures had only used `-O2` before.

**Version 2** stays within ±1 step of the `-O2` build on all 868 clean tables, on Mac and on Linux.

**Version 1 under the app's flags:**
- Linux (gcc): byte-identical to build 11.
- Apple Silicon (Apple clang): every recipe identical except Bell.
  - All 40 Bell tables differ: 34 within one step, 6 by more, up to 15,080 steps.
  - Fast-math lets the compiler round the same source differently in a different context, and Bell's FM is the recipe that amplifies rounding most.
  - Restoring build 11's exact loop structure (`70efe7e`) didn't change it.
  - CI now reports this instead of failing on it.

**Vintage under the app's flags on the Mac:** 522 samples are beyond ±1 step. The largest is 16 steps, which is one 12-bit level. My level classifier counts 262 of them as not whole levels, though on Linux all are whole. I haven't explained that yet; vintage stays reported separately.

ALGORITHMS.md §11 has the full account. See M3-5.

### M2-6: defaults

Kept as before: bandwidth 127, wave-peak normalisation, fundamental floor off. All of them, and the mutation's `bandwidth`, `fundamentalFloor` and `gain`, are per-table fields that the bank planner (item 12) can set per sound profile.

### Q10

Unchanged: it still needs your authorisation. Nothing is merged into `main`.

## Item 10: Pull from Editor (ALGORITHMS.md §9)

Implemented in `src/snapshot.hpp` and `src/snapshot_editor.hpp`.

**What can be captured:**
- whole table, selected wave, selected range or marked keyframes;
- as heard (the default: after effects, Cycle, Normalize and clip; what the editor plays and exports) or raw.

**Each snapshot carries:**
- immutable shared data;
- name, origin, scope, representation, source wave numbers, keyframe marks and capture time;
- a content fingerprint;
- validation errors and warnings, each with a message for the user.

**Also implemented:**
- Refresh from Editor, which keeps the old snapshot;
- a library with an independent source choice for each of the four banks.

**Raw against processed** is documented in `snapshot.hpp` and ALGORITHMS.md §9.

**Non-destructive.** Snapshots only copy out of the editor, and the generator never sees the editor. The editor-level test compares the editor's whole `Bank` byte for byte before and after a capture plus a mutation.

**Tests** (`source_test` and the editor-level `morph_test`):
- integrity: fingerprint, tamper detection, shared immutable data, −0;
- independence from later edits;
- each scope, including a backwards selection and keyframes inside a range;
- refresh and the library;
- empty and invalid sources;
- warnings.

Not yet: the UI (item 12).

## Item 11: genetic source mutation (ALGORITHMS.md §10)

Implemented in `src/mutation.hpp`. Every item on the review's list is covered:

- harmonic amplitude, relative harmonic phase, spectral envelope and tilt;
- harmonic addition and removal;
- controlled spectral movement;
- formants;
- nonlinear;
- source preservation;
- protected harmonics, keyframes and waves;
- fundamental protection (on by default);
- hybrid synthesis with a version 2 recipe;
- source gain preservation;
- deterministic seeds, one stream per operation.

**Coherent, not per-frame.** Every random choice is a smooth curve across the table. The largest difference between neighbouring waves, against the same operations randomised wave by wave:

| Preset | Coherent | Per-frame random |
| --- | --- | --- |
| subtle | 0.04 | 0.42 |
| moderate | 0.41 | 1.67 |
| aggressive | 1.65 | 3.97 |

**Preservation** has a stated meaning. The output is p of the way from the mutated wave back to the source along the version 2 morph, plus p × the part the harmonic analysis can't carry.
- 100% gives the source bit for bit.
- 0% gives the mutated wave.
- In between, convergence is linear (6.7 × 10⁻³ at 99.9%, 6.7 × 10⁻⁴ at 99.99%).

**Level.** The default (*source level*) keeps each wave's harmonic energy and the fundamental exact. If a peak would pass the source's, one gain for the whole table brings it back, and the user is told. The other modes are source RMS (strict, may clip, reported), source peak and normalised.

**Never silently overridden.** Settings that would force a protected wave, harmonic or the source level to change are refused, with a message saying how to resolve them (ALGORITHMS.md §10, point 6). The headroom gain is the only automatic adjustment, and it is always reported.

**Tests.** `source_test` has 123 checks, covering:
- preservation endpoints and linearity;
- every gain mode;
- harmonic and keyframe protection;
- every conflict;
- bandwidth;
- determinism and independent operation streams;
- the source never changing;
- spectral and phase continuity;
- fundamental stability;
- each operation;
- hybrid.

Cross-platform behaviour is covered by the mutation fixtures, and existing-app regression by `make test` (all suites) on the Mac.

**Measurements** (`milestone-3/mutation-study.txt`). Four sources, all shipped with the repository under GPL or generated by it:
- analogue: the MOTM-300 saw, square and triangle;
- FM: sine FM waves;
- Reese: a version 2 Reese table;
- complex: ROM A, waves 1–32.

| | Subtle | Moderate | Aggressive |
| --- | --- | --- | --- |
| Mean distance from the source | 0.01–0.05 | 0.2–0.7 | 0.5–1.9 |

- The fundamental's range across the table matches the source's within 0.05 dB.
- No setting sweep produces a step larger than 0.25.
- Generating one 32-wave table takes 1.5–6 ms (one thread).

**Audio** (`evidence/wavpak-milestone-3-audio`, and the zip with this report):
- each source on its own;
- each source after subtle, moderate and aggressive mutation;
- one hybrid (analogue into Neuro).

All are matched to −18 dBFS RMS.

**Limitations:**
- Mutation acts on harmonics 1–127; DC and harmonic 128 are carried only in proportion to preservation.
- The preset strengths haven't been listened to by you yet.
- On aggressive, loud harmonics can turn about half a radian between neighbouring waves.
- Breeding two sources together, and diversity settings, come later (items 12–13).

## CI evidence (run 46573374346, `70efe7e`)

| Check | Result |
| --- | --- |
| v1 against build 11, `-O2`, Mac and Linux | Byte-identical (884 tables) |
| v1 against build 11, app flags, Linux | Byte-identical |
| v1 against build 11, app flags, Mac | Bell differs (M3-5); the other 16 recipes identical |
| v2, Mac against Linux, clean | 868 tables, 0 samples outside ±1 step, worst −116.6 dB; mutation tables −126.5 dB |
| v2, `-O2` against app flags, Mac / Linux, clean | 0 outside ±1 step on both |
| v2 vintage, Mac against Linux | 196 samples beyond ±1 step, all whole quantisation levels |
| Unit tests on the Mac | card 1617, process 68, morph 2507 (including Pull from Editor), wavpak 129, source 123: all pass |
| Timing on the Mac (generator) | Version 2: 0.68 ms per table on average, 87 ms for 128 tables |

The files are in `milestone-3/`.

## Files

| File | Change |
| --- | --- |
| `src/snapshot.*`, `src/snapshot_editor.*` | New: snapshots, Pull from Editor |
| `src/mutation.*` | New: genetic source mutation |
| `src/generator.cpp` | Version 1 loops given build 11's structure (version 2 unchanged); a research-only switch under `#ifdef WAVPAK_RESEARCH` |
| `tests/source_test.cpp`, `tests/morph_test.cpp` | New suite; editor-level Pull from Editor test |
| `tools/repro/` | Mutation fixtures; `REPRO_FLAGS` and `REPRO_V1_REPORT_ONLY` in `legacy_check.sh` |
| `tools/research/` | `phase_alternatives`, `alignment_study`, `mutation_study` |
| `.github/workflows/build-macos.yml`, `Makefile` | `source_test`; app-flag checks on both platforms |
| `docs/wavpak/` | This report, `ALGORITHMS.md`, `milestone-3/` |

## Decisions and open questions

| ID | Question | Recommendation |
| --- | --- | --- |
| M3-1 | Phase rule: keep version 2, adopt a narrow continuous blend (which notches harmonics near opposite phase), or have the planner reject tables with loud harmonics near the edge | Keep version 2; revisit with item 13's quality checks |
| M3-2 | Mutation level default: source level (RMS and fundamental kept, one reported headroom gain) | Approve |
| M3-3 | Snapshots default to the waves as heard (after effects); raw available | Approve |
| M3-4 | Mutation preset strengths | Listen to the renders and adjust before item 12 exposes them |
| M3-5 | Apple clang `-ffast-math` makes the app's version 1 Bell differ from build 11's generator built the same way. Options: (a) build `generator.cpp`, `wtprocess.cpp` and `mutation.cpp` in the app without `-ffast-math`, so the app produces exactly the output CI verifies on both platforms. Version 1 would then match build 11's source under strict IEEE arithmetic, but it would not match build 11's original fast-math app for Bell. (b) Accept and document the difference. | (a), with your approval: it changes the shipped binary's flags for three files |
| Q10 | `main` workflow to `macos-15` | Your authorisation, still outstanding |

## Limits

- Snapshots and mutation have no UI until item 12.
- Cross-platform evidence covers two platforms with two flag sets each.
- The Mac vintage classifier result under the app's flags (262 samples) is not yet explained.
- Hardware playback on an Osiris has not been tested.
- DSP-Lab is untouched, as instructed.

## Status against the 37 sections (changes since report 3)

| § | Requirement | Status |
| --- | --- | --- |
| 11–13 | Pull from Editor, snapshots, bank sources | Engine done (item 10); UI with item 12 |
| 14–15 | Source manipulation, genetic evolution | Source mutation done (item 11); breeding between sources and diversity later |
| 21 | Motion and morphing | Mutation trajectories are coherent; phase-rule alternatives studied |
| 26 | Data integrity and provenance | Fingerprints, validation, immutable snapshot data |
| 29 | Performance | Mutation takes 1.5–6 ms per table |
| 31 | Validation and regression | `source_test`, editor-level test, mutation fixtures, app-flag checks |

## Next

Item 12, the independent four-bank generation engine, then items 13 (quality and spectral diversity) and 14 (transactional card integration).

## How to review Milestone 3

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-3-audio`
2. Source tests without UI libraries: `make build/source_test && ./build/source_test`.
3. Under the app's flags: `REPRO_V1_REPORT_ONLY=1 REPRO_FLAGS="-O3 -ffast-math -fno-finite-math-only" tools/repro/legacy_check.sh build/repro-app`
4. Studies: `tools/research/*.cpp` (`alignment_study` needs `-DWAVPAK_RESEARCH`). Their outputs are in `milestone-3/`.
5. Listen: start with `index.txt` on the `evidence/wavpak-milestone-3-audio` branch.
