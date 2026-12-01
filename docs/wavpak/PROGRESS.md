# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

**Report 6**, 1 December 2026, after Milestone 5.

- Branch: `dev/wavpak-phase1`, not merged into `main`. No production release.
- Base: `main` at `87e70ad` (build 11).
- Earlier reports are in this file's history: report 1 `f5beb08`, report 2 `db72740`, report 3 `b7784f3`, report 4 `1328fd9`, report 5 `58b34c8`.

| Material | Where |
| --- | --- |
| Algorithms (§15 decision and result, §16 new) | [ALGORITHMS.md](ALGORITHMS.md) |
| User guide, install and test instructions | [USER_GUIDE.md](USER_GUIDE.md) |
| Evidence | `milestone-5/` |
| Screenshots, GUI reports, example WavPak | branch `evidence/wavpak-milestone-5` (and `ci-results/dev/wavpak-phase1`) |
| Development build | CI artifact `OsirisEdit-macos-arm64`, run 46643614986; also `OsirisEdit-1.1-mac-arm64.zip` on `ci-results/dev/wavpak-phase1` |

## Status

Milestone 5 delivers the Generate WavPak window and the compiler correction:

- **Compiler correction.** DSP code is now built with `-O3` without `-ffast-math`. OS-018 and OS-019 are resolved on Apple Silicon and Linux.
- **Generate WavPak window**, opened from a prominent button on the SD Card page. It covers all four banks, Pull from Editor, eight generation modes, diversity presets, unresolved-slot handling, auditioning, and commit/discard/undo.
- **Persistence.** The WavPak session is saved in `.osiriscard` projects and reproduces bit for bit after reopening.
- **End-to-end test through the GUI.** Scripted clicks on the real buttons generate, commit, export (fresh, cancel, merge, backup), validate and re-import 128 files, reopen the project and regenerate, then undo. It passes on Apple Silicon at the runner's 1024×653 and on Linux at four MacBook sizes.

Every requirement in the authorisation has an implementation and a test or screenshot below. Final engineering acceptance is not claimed. Your listening evaluation of the provisional thresholds (M4-1) is still outstanding.

## Commits (since report 5, `58b34c8`)

| Commit | Content |
| --- | --- |
| `b981da6` | OS-018/OS-019: DSP translation units built `-O3` without fast-math; CI requires byte identity under app flags |
| `0368917` | Engine: Experimental preset, protected harmonics/keyframes, gain mode, diversity presets, source distance, structured rejections, accept-best only for valid candidates; sessions; export validator; tests |
| `27a8a05` | Generate WavPak window, SD Card page integration, scripted GUI run in CI |
| `74e9ae8` | Pack names set inside the commit transaction; synthesis-only settings hidden for source banks; editor-unchanged checks |
| `7c19e7e` | Layout down to the app's default 1024×768 window; Linux GUI job at MacBook sizes; preset study; ALGORITHMS.md §15–16; user guide |
| this commit | This report and the evidence |

CI runs:
- **46641673860** (`27a8a05`) failed. The GUI run caught a real bug: pack names set after the commit made Undo refuse. It also showed that the macOS runner's display is 1024×768.
- **46641980310** (`74e9ae8`) failed for the same display limit.
- **46643614986** (`7c19e7e`) passed all five jobs.

## 1. Compiler corrections (OS-018, OS-019)

The DSP translation units are built with `DSP_FLAGS` (the app's flags minus `-ffast-math`):
- `generator`, `wtprocess`, `mutation`, `quality`, `wavpak`, `snapshot`, `seeds`;
- `pffft`.

So are the unit tests that exercise them. CI's app-flags check, previously report-only for version 1, now requires byte identity.

| Measurement (Apple Silicon, Apple clang 17; Linux gcc 13) | Result |
| --- | --- |
| v1 vs build 11 source, app flags (`-O3`), Mac | byte-identical, 884 tables |
| v1 vs build 11 source, Linux | byte-identical, 884 tables |
| v2 under app flags vs the O2 reference, Mac | 1,028 of 1,028 clean tables and 204 of 204 vintage tables identical |
| OS-018 (Bell under fast-math) | gone |
| OS-019 (vintage samples off grid) | gone: 0 by every cause (was 276) |
| v2, Mac vs Linux, clean tables | all within ±1 step; 0 samples beyond |
| v2, Mac vs Linux, vintage | 196 samples beyond ±1, all whole quantisation levels (unchanged, as designed) |
| v2 time per table, Mac: O2 / fast-math / strict `-O3` | 0.77 / 0.57 / 0.70 ms (a 128-table pack: 99 / 73 / 90 ms) |
| pffft forward vs a double DFT, strict | −134.9 dB (same as O2) |

The full regression suite was repeated under the new flags on both platforms: unit tests (1,617 + 68 + 2,507 + 129 + 123 + 108 + 19 + 26 checks), the legacy check, the v2 fixtures and the cross-platform comparison. Every existing regression fixture and evidence file is unchanged. Version 2 tables are byte-identical before and after the Milestone 5 engine changes (1,232 fixture tables compared).

**Historical source vs historical binary.** Source compatibility is complete: today's code, built as the app builds it, matches build 11's source exactly. The released build 11 binary was compiled with fast-math by an older Apple clang and has no headless mode, so its output can't be captured. Version 1 tables from the new app can therefore differ from tables made with the old binary by the amounts fast-math moved them: mostly a few steps, Bell further. Recorded as **OS-020**; the detail is in ALGORITHMS.md §15. Evidence: `milestone-5/b981da6-*.txt`.

## 2. The Generate WavPak window

**Generate WavPak...** is highlighted at the top right of the SD Card page, in the existing theme. The window fills the app and has three columns: sources, bank settings, and the staged pack with audition. Screenshots are in §8.

| Requirement | Implementation |
| --- | --- |
| Generate all 128 / a bank / individual slots | Generate All 128, Generate Bank X, Generate N Selected (shift-click), Regenerate Slot, Regenerate Bank |
| Banks A–D configured independently | Tabs A–D; every setting is per bank |
| 24 starting profiles, custom profiles | Starting profile list + Apply; Save Profile (kept in the project); Copy to All |
| Master seed, randomise | Hex seed field, Randomise Seed (entropy, never the clock in generation) |
| Recipe selection and weighting | Exact counts or weights, add/remove, per-recipe ranges, Fit Counts, shuffle |
| Mutation presets, advanced DSP | Generation modes; Mutation and Advanced DSP sections (expandable) |
| Progress, cancel | Progress bar with the run's name; Cancel keeps nothing from that run |
| Commit, discard, undo | Commit to Card (confirms if it replaces tables), Discard, Undo Commit; the SD Card page's Undo also works |
| Slot locking | Right-click or Lock Slot; locked slots are never generated |
| Existing-content protection | Fill mode defaults to "Empty slots only" when the card has tables; replacing asks first |

The engine runs in 12 ms slices per frame, so the window stays responsive. A full pack takes 0.15–0.5 s for random synthesis and up to 3.6 s for a one-source pack at Strict.

## 3. Pull from Editor

A large **PULL FROM EDITOR** button sits at the top of the left column.

- **Capture options:** whole table, selected wave, selected range or keyframes, either as heard or raw.
- **What each source shows:** name, wave count, scope, representation, a waveform strip with keyframes marked, and a fingerprint.
- **Source actions:** Refresh from Editor, Clear Source, Audition Source.
- **Assignment:** any combination of banks (A B C D), or All 128 From This Source. Each bank can also pick its own source from its Source list.

The editor is only read. The GUI run fingerprints the editor's raw and processed samples before the pull and at the end of the run, and both checks pass.

## 4. Generation modes and controls

Modes: Random, Exact source, Subtle, Moderate, Aggressive, **Experimental** (new preset), Hybrid, Custom (ALGORITHMS.md §16.1).

Every control writes a field the engine reads; nothing is decorative.

| Control | Field | Reaches the DSP in | Test |
| --- | --- | --- | --- |
| Preservation (range) | `preservation` | `evo::Mutation::preservation` per slot | engine tests (M4) |
| Harmonic amplitude, relative phase, spectral envelope, tilt, add/remove, formants, nonlinear, movement | `custom[8]` / preset | `evo::Mutation` operations | M3-4 test; moving one switches to Custom |
| Strength (range) | `strength` | scales the operations per slot | M4 |
| Fundamental protection | `protectFundamental` | mutation, bass phase check | "settings reach the DSP" |
| Protected harmonics | `protectedHarmonics` (new) | `evo::Mutation::protectedHarmonics` | same |
| Protected keyframes | `protectKeyframes` (new) | `evo::Mutation::protectKeyframes` | same |
| Bandwidth | `bandwidth` | synthesis and mutation | same |
| Gain preservation | `gain` (new) | `evo::Mutation::gain` | same |
| Normalisation | `normalise` | synthesis (hidden for banks with no synthesis) | M2 |
| Fundamental floor, vintage + share, attempts, quality limits | existing fields | generator, `qa::check` | M2–M4 |

To prove no control is decorative, the new test changes each new setting on its own and checks the tables change. A low bandwidth is refused while preservation keeps the source's upper harmonics; that is the engine's existing conflict check, and the test sets preservation to 0 for it.

## 5. Diversity presets

Each bank has Off, Related, Balanced (default), Diverse, Strict or Custom.

- **Exact duplicates** are rejected by a separate setting, which no preset changes.
- **Related** also turns on "Prioritise similarity to the source". This rejects source candidates further than 0.35 from the source, which is where Aggressive's distribution is centred.
- **Thresholds are never relaxed silently.** "Relax Diversity" is an explicit button, and the message says exactly which bank moved to which preset.

Values and measurements are in ALGORITHMS.md §16.2 and `milestone-5/preset_study.txt`:

| Pack | Off | Related | Balanced | Diverse | Strict |
| --- | --- | --- | --- | --- | --- |
| Vol. 1 (random synthesis): unresolved | 0 | 0 | 2 | 8 | 14 |
| One source, Moderate: unresolved | 0 | 0 | 0 | 41 | 90 |

## 6. Unresolved slots

Rejections now carry a structured kind (§16.3):
- **Structural or signal:** the candidate couldn't be made, or failed a quality check.
- **Similarity:** exact duplicate, near-duplicate, or too far from the source.

The grid shows the two in different colours (amber for similarity, red for no valid candidate), and the slot details label each reason "Similarity:" or "Failed check:".

For unresolved slots the user can:
- Retry Unresolved;
- Retry Stronger (+25% strength);
- Relax Diversity;
- Accept Best Valid;
- Regenerate Slot or Regenerate Bank;
- Leave Them Empty;
- Cancel Generation.

**Invalid audio is never accepted.** The best candidate is now chosen only among candidates that passed every quality check. This changes Milestone 4's engine, where it could be one that failed a check; the test now covers both cases.

## 7. Auditioning, persistence, export

**Auditioning** reuses the app's audio preview (`playingBank`). Controls:
- original source vs generated table (A/B);
- Play/Stop, pitch and position;
- auto-scan and scan speed;
- previous/next table.

Three views: the current wave, a waterfall, and the harmonic spectrum (1–64).

**Persistence.** `.osiriscard` projects gain an optional `"wavpak"` session. It holds:
- sources bit for bit, refused if a fingerprint doesn't match;
- bank profiles with every setting, including presets, mutation parameters, quality and diversity;
- the master seed, slot locks and regeneration counts;
- custom profiles and the algorithm version.

Derived seeds and parameters are in each slot's provenance. Older projects load unchanged, and older versions ignore the key.

Reopening is tested at three levels:
- `session_test`: 19 checks;
- `pcm_test`: the project round trip;
- the GUI run: **125 of 125** first-run tables regenerated bit for bit, provenance included, from the reopened project.

**Export through the actual GUI.** On Apple Silicon and at each MacBook size, the GUI run exports through the SD Card page's own dialog to a plain folder:
- fresh export, then Cancel (nothing on disk changes), Merge and Backup;
- after each, every file is validated: 128 files in `Osiris/A`–`D`, 32 per bank, names `Osiris_<bank>_<pack>_<n>.wav` numbered by slot, 16-bit PCM mono 44.1 kHz, 8,192 frames, every sample equal to the card's (libsndfile's PCM rule);
- the folder is re-imported with `openCard` and compared slot by slot.

All pass. Nothing is ever written to a mounted card automatically.

## 8. Screenshots and layout

The GUI run takes 16 screenshots per size:
- SD Card button, main window, four-bank configuration;
- Pull from Editor, source preview;
- mutation controls, advanced DSP;
- progress, completed 128-table pack, unresolved handling, audition;
- commit confirmation, SD Card page with the pack;
- export dialog, export summary, after Undo.

It also audits every button in every frame. A button fails the audit if:
- it overlaps another button in the same window;
- it is cut off at the side of its panel or by the window;
- its label is wider than the button.

A scripted click fails the run unless its button is drawn, enabled and fully on screen.

| Size | Where | Result |
| --- | --- | --- |
| 1024×653 (app default window; macOS runner's display limit) | Apple Silicon, CI | PASS, 0 layout problems |
| 1280×800 | Linux / Xvfb, CI | PASS |
| 1440×900 | Linux / Xvfb, CI | PASS |
| 1512×982 | Linux / Xvfb, CI | PASS |
| 1728×1117 | Linux / Xvfb, CI | PASS |

**Deviation, recorded as OS-021:** GitHub's macOS runners have a 1024×768 display, so the app can't open a MacBook-sized window there. The MacBook sizes run on Linux from the same source, with the same fonts and the same ImGui code; only the GL driver differs. The Mac run covers the smallest case, which is also the app's own default window. A check on a real MacBook display is part of the test checklist in the user guide.

## 9. Development build

- **CI artifact** `OsirisEdit-macos-arm64` (run 46643614986). The same zip is on `ci-results/dev/wavpak-phase1` as `OsirisEdit-1.1-mac-arm64.zip`, for download without an Actions login.
- **Not a release:** releases are made only from `main` and tags, and this branch publishes none.
- **Install and test:** USER_GUIDE.md covers the Gatekeeper step (`xattr -dr com.apple.quarantine`, or right-click Open) and an eight-step test checklist.

**Example WavPak:** `example-wavpak.zip`, exported by the GUI run on Apple Silicon. It holds 128 WAVs and the `.osiriscard` project with its session.
- Bank A: random synthesis, with A1 the locked demo table.
- Bank B: random synthesis.
- Bank C: Moderate variations of a table pulled from the editor.
- Bank D: Hybrid, from the same table.

## Issue register

| ID | Issue | Status |
| --- | --- | --- |
| OS-018 | Legacy Bell differs under fast-math on Apple clang | **Resolved** (`b981da6`, strict DSP flags) |
| OS-019 | Vintage samples off grid under fast-math on Apple clang | **Resolved** (same fix; 0 remain) |
| OS-020 | Version 1 tables can't be compared with the released build 11 binary's output (fast-math, older compiler, no headless mode) | Documented; source compatibility proven; old WAVs remain the reference |
| OS-021 | macOS CI display is 1024×768: MacBook sizes run on Linux | Documented; real-display check in the user guide |
| M4-1 | Near-duplicate and preset thresholds are provisional | Needs listening evaluation; per-bank presets and Custom available |
| M4-2 | Default pack: 2 Dark Bass slots unresolved at Balanced | Shown in the window with all resolution options; Accept Best Valid resolves them |
| M4-3 | The exporter floors to 16 bits (−½ step, about −96 dBFS DC) | Existing behaviour, unchanged |
| M4-4 | Vintage applies to synthesised tables only | By design; the window hides vintage for source-only banks |
| M5-1 | Accept-best now refuses candidates that failed a quality check | Change to Milestone 4 behaviour, required by the authorisation |
| M5-2 | "Retry Stronger" uses a one-off strength that isn't stored in the profile | Its tables carry the operations in provenance; first-run tables reproduce exactly |
| M5-3 | Custom bank profiles live in the project, not in a global library | Reported; a global profile folder is a small addition if wanted |
| Q10 | `main` workflow to `macos-15` | Your authorisation, still outstanding |

## Outstanding decisions

1. **Listening evaluation** of the diversity presets (M4-1), the Experimental values (§16.1) and Related's source limit (0.35).
2. **Q10:** `main` CI runner to `macos-15`.
3. Whether custom profiles should also be kept in a global library (M5-3).
4. Whether a real-MacBook screenshot pass by you is needed before acceptance, beyond OS-021's Linux runs.

## Next

Independent review of Milestone 5. The remaining Phase 1 items wait for the review's direction. DSP-Lab is untouched, and no Phase 2 synthesis engine has been started.

## How to review Milestone 5

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-5`
2. Read the GUI reports: `wavpak-gui-report-macos.txt` and `macbook-<size>/wavpak-gui-report.txt` on `ci-results/dev/wavpak-phase1`, and the screenshots beside them.
3. Unit tests without UI libraries: `make build/wavpak_engine_test build/session_test && ./build/wavpak_engine_test && ./build/session_test`.
4. File layer (needs libsndfile and jansson): `make build/pcm_test && ./build/pcm_test`.
5. The GUI run on any Linux machine: `tools/gui/linux_gui_run.sh out 1440x900`.
6. The preset measurements: build `tools/research/preset_study.cpp` like the engine test.
7. On a Mac: install the development build per USER_GUIDE.md and follow its checklist.
