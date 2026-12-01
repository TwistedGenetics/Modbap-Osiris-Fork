# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

**Report 5**, 1 December 2026, after Milestone 4.

- Branch: `dev/wavpak-phase1`, not merged into `main`.
- Base: `main` at `87e70ad` (build 11).
- Earlier reports are in this file's history: report 1 `f5beb08`, report 2 `db72740`, report 3 `b7784f3`, report 4 (Milestone 3) `1328fd9`.

| Material | Where |
| --- | --- |
| Algorithms (established findings kept apart from our choices; §12–15 are new) | [ALGORITHMS.md](ALGORITHMS.md) |
| Literature | [research/LITERATURE.md](research/LITERATURE.md) |
| Evidence | `milestone-4/` |
| Example WavPaks | branch `evidence/wavpak-milestone-4-packs` |

## Status

Milestone 4 delivers items 12–14 as non-UI code, with tests, measurements and example packs:

- **Item 12:** the independent four-bank generation engine.
- **Item 13:** quality and spectral diversity assessment.
- **Item 14:** transactional card integration: staging, commit, undo, cancellation and rollback.

Response 05's points on Milestone 3 (M3-1 to M3-5) are answered below. OS-018 has been measured and its mechanism found; OS-019 has the same cause. A fix for both is ready for your decision.

**Generators.**
- Version 1 stays byte-identical to build 11 on Apple Silicon and Linux under `-O2`.
- Version 2 stays within ±1 sixteen-bit step across platforms and build configurations. That now includes whole packs, so acceptance and retry decisions are checked too.

**In the app.** The editor and the SD Card page are unchanged. The Generate WavPak window, with its Pull from Editor button, is the next milestone.

Final engineering acceptance is not claimed.

## Commits (since report 4, `1328fd9`)

| Commit | Content |
| --- | --- |
| `440fd8d` | Items 12–14 (`wavpak`, `quality`, `wavpak_card`), project provenance, engine and PCM tests, pack fixtures, OS-018 study and OS-019 explainer in CI, pack study |
| `119d09f` | Custom mutation per bank (M3-4); ALGORITHMS.md §12–15 |
| `6059550` | Exported PCM reproduced exactly as libsndfile 1.2.2 writes it |
| this commit | OS-019 explainer category, this report, the evidence |

The first two CI runs failed on the new Mac test of exported PCM. That test exists to catch exactly that. My first two models of libsndfile's conversion were wrong, so I read libsndfile's source and reproduced it exactly (details under item 13). Run 46630563475 on `6059550` passed all four jobs.

## Response 05: Milestone 3 follow-ups

### M3-1: phase boundary

Version 2 is kept, as approved. The quality engine reports neighbouring-wave continuity, and the fundamental phase step for bass where requested.

Tables with opposite-phase harmonics are **not** rejected automatically. A candidate fails continuity only when its shape distance between neighbouring waves exceeds the bank's limit (default 3, provisional). That limit is meant to separate intended timbral evolution from discontinuities. Qualifying it needs the listening evaluation, so it stays configurable per bank.

### M3-2: source level

Approved, and the headroom gain is reported. The engine passes every mutation notice into the slot's warnings, including:

> Levels lowered by X dB … protected harmonics are that much lower than the source's

ALGORITHMS.md §10 states that exact fundamental level holds only without a headroom gain. The strict mode (source RMS) remains available.

### M3-3: snapshots

Processed (as heard) stays the default; raw remains available. Every snapshot carries its representation, and every table made from it records it in its provenance (`representation=as heard` or `raw`). The source preview in the coming window will show it. Snapshots stay independent of later editor changes, as tested in Milestone 3.

### M3-4: mutation presets

Kept as provisional. Each bank can now set every mutation operation individually (`BankProfile::customMutation`: amplitude, phase, envelope, tilt, add/remove, formant, nonlinear, movement). These settings are saved in profiles and recorded in provenance, and they are tested.

### M3-5 / OS-018: Apple Silicon and fast-math (ALGORITHMS.md §15)

**Mechanism.** The cause is reassociation under `-ffast-math`. Each fast-math sub-flag on its own leaves version 1 byte-identical to build 11; full fast-math does not. Fast-math without `-fassociative-math` does. Build 11's `generator.cpp` with today's `wtprocess.cpp` is identical, so the compiler rounds `generator.cpp` differently now that the code around the version 1 paths has changed. It reproduces with clang 18 on Linux (Neuro, Talking, Wobble and Bell), but not with gcc.

**Measured** (`tools/repro/os018.sh`; `milestone-4/os018-macos.txt` from CI on Apple clang 17, and `os018-linux-clang18.txt`).

Apple Silicon:

| Configuration | v1 vs build 11, same flags | v1 vs `-O2` reference | v2, mutation, packs vs `-O2` | Vintage | v2 time per table | pffft accuracy |
| --- | --- | --- | --- | --- | --- | --- |
| `-O2` | identical | — | — | — | 0.59 ms | −134.9 dB |
| App flags | **Bell differs** (6 tables > 1 step, up to 15,080) | 134 tables > 1 step | within ±1 | OS-019 appears | 0.56 ms | −134.1 dB |
| App flags without reassociation | identical | 132 tables > 1 step | within ±1 | clean | 0.52 ms | −135.0 dB |
| `-O3`, no fast-math | identical | **identical** | **identical** | **identical** | 0.56 ms | −134.9 dB |

**Comparison with the real build 11 app.** Response 05 asked for this, but the released app is GUI-only, so its generator can't be run from CI. Its output came from an older Apple clang under fast-math, so no configuration can be shown to reproduce it.

**Recommendation for decision.** Build the DSP files (`generator`, `wtprocess`, `mutation`, `quality`, `wavpak`, `snapshot`, `pffft`) without `-ffast-math`. The shipped app would then produce exactly what CI verifies on both platforms, version 1 would be byte-identical to build 11's source, and nothing gets slower. Not done: it changes the shipped binary. **OS-018 stays open** until you decide, and full legacy compatibility is not claimed.

### OS-019: vintage classifier

It only appears with full fast-math, on the Mac, in the vintage path: 262 samples. It disappears with reassociation off and under strict flags. So the cause is the same as OS-018: the quantiser, DC removal and renormalisation round differently.

The explainer (`compare_repro.py --explain-vintage`, final CI run on `81a62a8`) accounts for all 276 such samples:
- **grid, 8 samples:** two SP1200 waves with too few distinct values for the grid to be found;
- **levels+offset, 36 samples:** one S950 wave whose differences are whole levels once one offset shared by the whole wave is taken out (the DC removal after quantisation);
- **one wave, 232 samples:** a single 8-bit (crush) Sync wave, where almost every sample moved by about 0.95 of a level. Fast-math rounded that wave onto a different level grid throughout, and the renormalisation then scaled it.

The build-flag fix for OS-018 removes OS-019 entirely in the measurements. **OS-019 stays open with OS-018.**

### Q10

Unchanged: still needs your authorisation. Nothing is merged into `main`.

## Item 12: four-bank engine (ALGORITHMS.md §12)

Everything response 05 lists is implemented in `src/wavpak.hpp` and tested:

**Banks**
- four independently configurable banks, up to 32 tables each, a full 128-table WavPak;
- independent bank regeneration, and individual slot regeneration (deterministic, with a regeneration count);
- exact recipe counts, or weighted selection by systematic stratified sampling;
- Latin hypercube parameters per recipe group;
- independent deterministic seeds per bank, slot, attempt and recipe;
- per-bank bandwidth, normalisation, fundamental floor and protection, vintage share, and motions;
- saved bank and pack profiles, user-defined profiles, and 24 starting profiles.

**Sources** (every bank independently)
- random synthesis;
- captured editor table, single wave, range or keyframes (the snapshot's scope);
- source mutation;
- hybrid synthesis;
- mixed, with an exact number of source slots;
- exact source.

One source can make all 128 tables; four sources can serve one bank each.

**Default WavPak.** *TWISTED GENETICS — JUNGLE & DNB VOL. 1* uses exactly the specification's §7 counts, checked bank by bank. Its starting profiles and ranges are editable.

## Item 13: quality and diversity (ALGORITHMS.md §13)

**Mandatory checks**
- sample, wave and frame counts; finite samples;
- clipping, DC below −80 dBFS, no unintended silent waves;
- bandwidth (−60 dB tolerance);
- fundamental floor, and fundamental phase stability where requested (Dark Bass);
- RMS step, morph continuity;
- source protection (mutation conflicts are refused before generation);
- exact duplicates on exported PCM.

**Diversity features**
- harmonic magnitude distribution, centroid, spread, rolloff, odd/even balance, fundamental share;
- spectral evolution;
- phase-aligned waveform correlation;
- relative harmonic phase;
- centroid and RMS trajectories.

Candidates are compared with the tables already accepted in their bank and with retained content. Cross-bank checking is optional; how it affects determinism is documented, and cross-bank similarity is always reported. Retries are deterministic and bounded, thresholds are never relaxed, failures are reported with every reason, and exact-source mode is respected.

**Exported PCM is reproduced exactly.** From libsndfile 1.2.2's source, the card exporter writes x × 2³¹, rounds it to 32 bits (`lrintf`) and keeps the top 16 bits. `pcm_test` matches that on every sample of a sweep, on the Mac, against the real exporter.

New finding: this is a **floor**, not a rounding. Exported files carry a −½ step bias, about −96 dBFS of DC. That is below the −80 dBFS requirement, and it already applies to every table this app has ever exported. I've left the export path unchanged.

**Near-duplicate calibration** (`milestone-4/pack-study.txt`, section 1). I compared each recipe's "nudged by 0.02" pairs (near by construction) with its "different seeds" pairs (distinct). The two overlap, so no single threshold separates them:

- For Sub, Reese, Strings and Fold, the seed changes very little: distinct-seed pairs score as low as nudged pairs.
- For Neuro, Glassy, Sync and Choir, a nudge alone already changes the sound a lot.

The provisional default of 0.05 catches 69% of nudged pairs and flags 9% of distinct-seed pairs. The score is a diagnostic, not a perceptual measure. It is configurable per bank, and the listening evaluation should set it.

## Item 14: staging and transactions (ALGORITHMS.md §14)

**Implemented**
- a staging copy: the live card is never written during generation;
- empty-slots-only, replace selected banks, selected slots;
- slot locks, disabled-bank protection, existing-slot protection;
- cancellation, and rollback (nothing to undo, by construction);
- a single-operation commit that refuses if the card changed meanwhile;
- undo that refuses if the card changed after the commit;
- statistics for the whole pack and per bank.

**Card integration.** `src/wavpak_card.*` converts to and from `osiris::Card`. Slots gain an optional `provenance`, saved in `.osiriscard` projects under a key older versions ignore. Projects without it load as before (tested on the Mac with the real file layer). The SD card is never written automatically, and export keeps all its existing safeguards.

## Measurements

### Full pack (128 tables, one thread, Linux container; `milestone-4/pack-study.txt`)

| Scenario | Time | Per candidate | Step p99 / max | Candidates | Accepted | Unresolved |
| --- | --- | --- | --- | --- | --- | --- |
| Random synthesis (default pack) | 0.29 s | 1.9 ms | 5.4 / 6.3 ms | 155 | 126 | 2 |
| Source mutation only (one 3-wave source) | 1.8 s | 4.0 ms | 7.2 / 8.4 ms | 443 | 89 | 39 |
| Hybrid (one source) | 1.8 s | 7.7 ms | 11.8 / 15.2 ms | 228 | 122 | 6 |
| Four sources, mixed modes | 1.3 s | 3.6 ms | 6.9 / 10.6 ms | 371 | 106 | 22 |
| Diversity rejection off | 0.15 s | 1.2 ms | 2.8 / 2.9 ms | 128 | 128 | 0 |
| Demanding threshold (0.25), many retries | 0.35 s | 1.5 ms | 3.4 / 4.0 ms | 234 | 115 | 13 |

**UI budget.** No single step exceeds about 15 ms. Running the engine a few milliseconds per frame keeps a 60 fps window responsive, so no worker thread is needed. A worker design is outlined in ALGORITHMS.md §14 if it is ever needed.

**Unresolved slots** are real diversity limits, reported rather than hidden:
- Subtle mutations of one 3-wave source really are near-duplicates.
- In the default pack, two Dark Bass slots (one Reese, one Sub) found nothing distinct enough in 8 attempts.

### Diversity of the default pack (section 3 of the study)

Per bank, the following are reported:
- nearest-neighbour score: median 0.19–0.69;
- spread of spectral centroid (1.1–12 harmonics), odd/even balance, fundamental share and evolution.

The Digital & Metallic bank is the most diverse (nearest median 0.69) and Old School & Analogue the least (0.19).

### CI (run 46630563475, `6059550`)

| Check | Result |
| --- | --- |
| v1 against build 11, `-O2`, Mac and Linux | Byte-identical |
| v2, Mac against Linux, clean tables | 1,028 tables (including 18 mutation tables, the 128-table default pack and a 32-table source pack): 0 samples outside ±1 step, worst −113.2 dB (Pack) |
| v2 vintage | 196 samples beyond ±1, all whole levels |
| v2, `-O2` against the app's flags | Within ±1 on Mac and Linux |
| Unit tests on the Mac | card 1617, process 68, morph 2507, wavpak 129, source 123, engine 86, pcm 15: all pass |
| Generator timing, Mac | v2 0.56–0.59 ms per table |

## Deliverables (response 05)

1. **Progress report:** this file.
2. **Source:**
   - `src/wavpak.*`, `src/quality.*`, `src/wavpak_card.*`;
   - `cardio` gains slot provenance;
   - tests;
   - tools: `pack_study`, `os018.sh`, `fft_accuracy`, and the explainer in `compare_repro.py`.
3. **Algorithm documentation:** ALGORITHMS.md §12–15.
4. **Tests:** `wavpak_engine_test` (86 checks, Linux and Mac) and `pcm_test` (15, Mac), covering:
   - four-bank generation, independent configuration, exact distributions;
   - deterministic bank and slot seeds, source selection;
   - all tables from one source, multiple sources;
   - duplicate rejection, near-duplicate diagnostics, retry limits;
   - slot protection, cancellation, rollback, undo.

   Existing-generator regression and cross-platform reproducibility (including packs) run in CI. Output is in `milestone-4/`.
5. **Numerical quality measurements:** pack-study and statistics files; quality thresholds in ALGORITHMS.md §13.
6. **Diversity distributions:** pack-study sections 1 and 3.
7. **Full-pack performance:** above.
8. **Example WavPaks:** branch `evidence/wavpak-milestone-4-packs` (also sent as a zip). Three packs laid out as Osiris cards, with provenance and statistics.
9. **Outstanding issues:** below.
10. **37-section status:** below.

## Outstanding issues

| ID | Issue | Status |
| --- | --- | --- |
| OS-018 | Legacy Bell differs under the app's fast-math build on Apple clang | Cause found; the strict-flags fix is measured and awaits your decision |
| OS-019 | Vintage differences that aren't whole levels under fast-math on Apple clang | Explained: same cause as OS-018 (276 samples, all accounted for), gone under the same fix |
| M4-1 | Near-duplicate threshold is provisional (0.05); measured distributions overlap | Needs listening evaluation; configurable per bank |
| M4-2 | Default pack: 2 Dark Bass slots unresolved at the provisional threshold | Reported; the user can accept the best candidate, or the threshold and ranges can be adjusted after listening |
| M4-3 | The exporter floors to 16 bits (−½ step, about −96 dBFS DC) | Existing behaviour, left as is, reported |
| M4-4 | Vintage is applied to synthesis tables only, not to mutated source tables | By design for now; noted |
| Q10 | `main` workflow to `macos-15` | Your authorisation, still outstanding |

## Status against the 37-section specification (changes since report 4)

| § | Requirement | Status |
| --- | --- | --- |
| 5–6 | Generate WavPak window and bank controls | Engine and settings done; the window is next |
| 7 | Default Jungle & DnB Vol. 1 | Done (exact counts, tested) |
| 8 | Additional bank profiles | 24 starting profiles; user-defined profiles saved and loaded |
| 9 | Randomisation architecture | Done: seed derivation, stratified sampling, no clock |
| 10 | Recipe ranges | Specification ranges plus ours for the other nine; overridable |
| 13 | Bank-specific sources | Done |
| 23 | Quality assessment | Done (provisional thresholds documented) |
| 24 | Diversity analysis | Done (calibration measured; thresholds provisional) |
| 25 | Generation statistics | Done (engine); shown in the window next |
| 26 | Data integrity and provenance | Done: staging, transactions, undo, provenance in projects |
| 27 | WavPak export | Uses the existing exporter; PCM reproduced and verified |
| 29 | Performance | Measured; incremental processing sufficient |
| 31 | Validation | Engine and PCM suites; packs in the cross-platform fixtures |

All other sections are as in report 4.

## Next

The graphical Generate WavPak window, with the prominent Pull from Editor button, as response 05 directs. Then the remaining Phase 1 items.

## How to review Milestone 4

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-4-packs`
2. Run the engine tests without UI libraries: `make build/wavpak_engine_test && ./build/wavpak_engine_test`.
3. Run the measurements and packs: `build/research/pack_study <folder>`, built like the tests with `src/osiriscard.cpp`; run it from the repository root.
4. Run the build configuration study: `tools/repro/os018.sh`. It takes a few minutes and needs numpy.
5. Read the example packs: each folder's `statistics.txt` and `provenance.txt`, then the WAVs.
