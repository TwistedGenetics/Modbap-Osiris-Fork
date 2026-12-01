# Osiris WavPak — Phase 1 engineering handover

This document is for independent review (response 07). It reflects branch `dev/wavpak-phase1` at the commit named in PROGRESS.md (report 7). Nothing is merged into `main`, and no production release exists. DSP-Lab is untouched, and no Phase 2 engine has been started.

Contents:
1. Architecture
2. Source-file map
3. The 37 requirements
4. Outstanding issues
5. Test commands and results
6. Numerical measurements
7. Known DSP limitations
8. Performance
9. User interface documentation
10. Physical Osiris hardware test procedure
11. Development build
12. DSP-Lab fixture package
13. Reviewer instructions

---

## 1. Architecture

```
Editor (existing)                Generate WavPak window (wavpakdialog)          SD Card page (cardpage)
   |  read only                     |  settings -> pak::PackProfile               |  card layout, audition, export
   v                                v                                             |
snap::capture  ----------->  snap::Library (immutable snapshots)                  |
                                    |                                             |
                                    v                                             |
            pak::Engine  (planBank -> makeCandidate -> assess -> accept / retry)   |
             |  gen::generate (v2 recipes)   evo::mutate (source mutation, hybrid) |
             |  qa::analyse / check / compare (quality, duplicates)               |
             v                                                                    |
      staged pak::CardImage --- pak::Transaction (commit / undo) ------------------+--> osiris::Card --> exportCard --> Osiris/A-D/*.wav
                                    |
                     pak::Session (profile, sources, locks, records) --> .osiriscard project ("wavpak")
                     pak::ProfileLibrary (global bank profiles and pack presets)

Audio: every screen requests a source per frame -> audio.cpp preview engine (one oscillator, crossfaded switches,
engine-owned table buffers, smoothed gain, meters, diagnostics) -> SDL audio device
```

The layers are separated deliberately:

- **DSP, no UI and no file I/O:**
  - `generator`, `wtprocess` (spectral morph, phase rule);
  - `mutation`, `quality`, `snapshot`, `seeds`;
  - `wavpak` (engine, transaction, profiles), `wavpak_session`.
  - These are built strict (`-O3` without fast-math, §15), unit-tested without UI libraries on Linux and macOS, and reused by the fixture generator.
- **File layer:**
  - `cardio` / `osiriscard`: the card, export, projects;
  - `wavpak_export`: validation of an exported folder;
  - `wavpak_library`: the global profile files.
- **UI:**
  - `wavpakdialog`, `cardpage`, `ui`, `theme`, `uiscript` (scripted clicks and layout audit for the GUI tests);
  - `wavpakscript`: the end-to-end GUI and audio tests.
- **Audio:** `audio.cpp`, the shared preview engine (OS-022).

**Determinism.** Every table is a pure function of four things:
- the bank profile;
- the master seed;
- the slot's plan, which includes the per-slot strength scale;
- the attempt number, which includes the regeneration offset.

Add the source snapshot for source slots. Seeds come from SplitMix64 derivation (`seeds::derive`), never the clock. Acceptance only chooses among candidates, so any accepted table can be remade from its record (`pak::reproduce`).

## 2. Source-file map

| File | Role |
| --- | --- |
| `src/generator.{hpp,cpp}` | 17 recipes. Version 1 (build 11, byte-identical) and version 2 (corrections, bandwidth, normalisation, fundamental floor, closed-form sync). |
| `src/wtprocess.{hpp,cpp}` | Spectral morph, phase interpolation rule, keyframes |
| `src/seeds.{hpp,cpp}` | SplitMix64 seed derivation, hex helpers |
| `src/snapshot.{hpp,cpp}`, `src/snapshot_editor.{hpp,cpp}` | Source snapshots (Pull from Editor), library of sources, editor glue (read only) |
| `src/mutation.{hpp,cpp}` | Genetic source mutation, presets, protection, gain rules, hybrid synthesis |
| `src/quality.{hpp,cpp}` | Analysis, quality checks, similarity, exported-PCM rule (`toPcm`) |
| `src/wavpak.{hpp,cpp}` | Bank profiles (24 + Vol. 1), plans, candidates, engine, rejection kinds, transaction, profile text, `reproduce` |
| `src/wavpak_session.{hpp,cpp}` | Session (profile, sources bit for bit, locks, regeneration counts, table records, archive) and its text format |
| `src/wavpak_library.{hpp,cpp}` | Global library of bank profiles and pack presets |
| `src/wavpak_card.{hpp,cpp}` | `osiris::Card` ↔ `pak::CardImage` |
| `src/wavpak_export.{hpp,cpp}` | Exported-folder validation and re-import comparison |
| `src/wavpakdialog.{hpp,cpp}` | The Generate WavPak window |
| `src/wavpakscript.cpp` | Automated GUI run: WavPak flow, export, project, library, audio-path tests |
| `src/uiscript.{hpp,cpp}` | Scripted clicks, layout audit |
| `src/audio.cpp` | Shared audio preview engine, device handling, diagnostics, capture |
| `src/cardpage.{hpp,cpp}` | SD Card page: layout, Generate WavPak button, audition panel, export dialog |
| `src/cardio.{hpp,cpp}`, `src/osiriscard.{hpp,cpp}` | Card model, WAV I/O, export (backup, merge, cancel), projects |
| `src/gendialog.cpp`, `src/morphdialog.cpp`, `src/import.cpp`, `src/batch*.cpp`, `src/ui.cpp`, … | Existing app (single-table generator, Mutate & Breed, morph, import, batch, editor) |
| `tests/*.cpp` | Unit tests (table in §5) |
| `tools/repro/` | Legacy check against build 11, cross-platform fixtures and comparison, OS-018 study |
| `tools/research/` | Studies behind the algorithm choices (pack, mutation, presets, phase, sync, levels) |
| `tools/fixtures/` | DSP-Lab fixture generator, independent validator, documentation |
| `tools/gui/linux_gui_run.sh` | GUI run at MacBook sizes under Xvfb |
| `docs/wavpak/` | ALGORITHMS.md, PROGRESS.md, USER_GUIDE.md, this file, the evidence folders |

## 3. The 37 requirements

| § | Requirement | Status |
| --- | --- | --- |
| 1 | Engineering governance | Followed: review cycle, no merge, no release, DSP-Lab untouched, decisions escalated |
| 2 | Project objective | Phase 1 delivered pending your listening tests and hardware test |
| 3 | Existing architecture review | Done (Milestone 1) |
| 4 | Existing findings | Investigated; corrected in version 2 (version 1 kept byte-identical) |
| 5 | Generate WavPak interface | Done: the window, opened from the SD Card page |
| 6 | Independent bank configuration | Done: tabs A–D, every setting per bank |
| 7 | Default Twisted Genetics WavPak | Done: Jungle & DnB Vol. 1, exact counts, tested |
| 8 | Additional bank profiles | 24 starting profiles; custom profiles per project and in a global library (M5-3) |
| 9 | Randomisation architecture | Done: seed derivation, stratified plans, deterministic retries, no clock |
| 10 | Recipe parameter ranges | Specification ranges plus documented ranges for the other nine recipes; editable per recipe |
| 11 | Pull from Current Editor | Done: whole table, wave, range, keyframes; as heard or raw |
| 12 | Editor source snapshots | Done: immutable, fingerprinted, refreshable, saved bit for bit |
| 13 | Bank-specific sources | Done: any source per bank, or one for all |
| 14 | Source manipulation | Done: preservation, protection (fundamental, harmonics, keyframes), gain rules |
| 15 | Genetic evolution | Done: presets (Subtle to Experimental), custom operations, hybrid; Mutate & Breed for single tables |
| 16 | Harmonic generation, bandwidth, anti-aliasing | Done: bandwidth profiles with taper; closed-form sync; oversampled nonlinear stages |
| 17 | Nonlinear processing | Done in version 2 (oversampled, double precision); mutation fold |
| 18 | Analogue character | **Partial.** Available: bandwidth taper, tilt and envelope (mutation), fundamental floor, normalisation modes, per-recipe brightness and grit ranges. Missing: dedicated odd/even balance and spectral-smoothing controls for synthesis. |
| 19 | Fundamental preservation | Done: energy floor, bass phase stability, protection in mutation |
| 20 | Normalisation and gain | Done: five modes (synthesis), four gain rules (sources) |
| 21 | Motion and morphing | Done: phase interpolation rule; four motions |
| 22 | Vintage character | Done for synthesis (M4-4: not applied to source tables) |
| 23 | Quality assessment | Done; thresholds provisional (M4-1) |
| 24 | Diversity analysis | Done: exact (PCM) and near duplicates, presets, retries; never relaxed silently |
| 25 | Generation statistics | Done: engine statistics, shown in the window |
| 26 | Data integrity, provenance | Done: staging, transactions, undo, provenance, exact reproduction from records (M5-2) |
| 27 | WavPak export | Done: existing exporter, PCM rule reproduced, folder validated and re-imported through the GUI |
| 28 | Audio auditioning | Done: shared preview engine; SD Card audition; WavPak A/B (OS-022). Hardware listening is yours. |
| 29 | Performance, UX | Measured (§8); incremental generation; usable from 1024×653 to 1728×1117 |
| 30 | Visual interface | Done; layout audited in every frame of the GUI run |
| 31 | Validation and regression | Unit, GUI, audio, cross-platform and legacy suites in CI (§5) |
| 32 | DSP-Lab integration | Fixture package and independent validator delivered (item 18). Integration into DSP-Lab needs your authorisation. Not covered: the playback oscillator's aliasing (it is a software preview, not hardware). |
| 33 | Phase 2 engines | Not started, as instructed |
| 34 | Reusable architecture | DSP, engine, session and library are UI-free modules |
| 35 | Research references | Consulted where cited in ALGORITHMS.md / research/LITERATURE.md; no invented citations |
| 36 | Deliverables | This handover, PROGRESS.md, evidence branches |
| 37 | Acceptance | Not claimed: it needs your listening evaluation, a real-MacBook pass and the hardware test |

## 4. Outstanding issues

| ID | Issue | Status |
| --- | --- | --- |
| OS-020 | Version 1 can't be compared with the released build 11 binary's output (fast-math, old compiler, no headless mode) | Documented limitation; source compatibility proven |
| OS-021 | macOS CI display is 1024×768; MacBook sizes are tested on Linux/Xvfb | Real-MacBook test is a product-owner acceptance step; Linux tests don't establish native macOS usability |
| OS-022 | No audible output on the SD Card page | Fixed in code and tested on the callback's output; product owner's listening check reported "seems ok" on 2026-12-01 (provisional) |
| M4-1 | Quality and diversity thresholds provisional | Needs listening evaluation |
| M4-2 | Default pack: 2 Dark Bass slots unresolved at Balanced | Resolved through the window's options |
| M4-3 | Exporter floors to 16 bits (−½ step DC, about −96 dBFS) | Existing behaviour, documented |
| M4-4 | Vintage only on synthesised tables | By design |
| M5-1 | Accept-best limited to structurally valid candidates | Required change, documented |
| M5-2 | Retry Stronger reproducibility | **Resolved** (per-slot strength scale; table records; 127/127 and 31/31 reproduced) |
| M5-3 | Global profile library | **Resolved** (import, export, rename, delete, overwrite protection) |
| §18 | Analogue-character controls incomplete | Open: odd/even and smoothing controls for synthesis |
| Q10 | `main` workflow to `macos-15` | Your authorisation |

## 5. Test commands and results

Run from the repository root.

| Command | What it checks | Result (CI run on the report commit) |
| --- | --- | --- |
| `make test` | card 1,617, process 68, morph 2,507, wavpak 129, source 123, engine 108, session 23, library 29, pcm (full-pack export, project round trip) | all pass, macOS |
| Linux job (same sources, g++) | wavpak, source, engine, session, library | all pass |
| `tools/repro/legacy_check.sh` (`REPRO_FLAGS=-O3`) | version 1 byte-identical to build 11; version 2 repeatable | pass, both platforms |
| `tools/repro/compare_repro.py` (cross-platform job) | version 2 within ±1 step, Mac vs Linux | pass |
| `tools/repro/os018.sh` | build-configuration study | strict `-O3` identical to O2 |
| GUI run (screenshot mode), macOS 1024×653 | Generate WavPak end to end, export ×4, re-import, project reopen, exact reproduction, library, audio-path tests, layout audit | `RESULT: PASS` |
| `tools/gui/linux_gui_run.sh` | the same at 1280×800, 1440×900, 1512×982, 1728×1117 | `RESULT: PASS` each |
| Audio-only run (`OSIRIS_SCREENSHOT_AUDIO_ONLY=1`, SDL disk output) | OS-022 tests with the device stream recorded | `RESULT: PASS` |
| `make fixtures` + `validate_fixtures.py` | fixture package, independent validation, cross-platform comparison, corrupted copy rejected | pass |

## 6. Numerical measurements

**Reproducibility:**
- version 1 = build 11: 884 tables, byte-identical on both platforms;
- version 2 under app flags = O2: 1,028 of 1,028 clean and 204 of 204 vintage tables identical;
- Mac vs Linux: clean tables within ±1 step; 196 vintage samples whole levels.

**Export:** 0 of 8,192 samples differ between the exporter and `qa::toPcm`; 128 of 128 files validated after each of fresh, merge and backup exports.

**Reproduction from projects:**
- first-run tables: 125 of 125 identical (samples and provenance);
- every generated table, retries included: 127 of 127;
- session test: 31 of 31 after Retry Stronger, accepted best candidates, changed settings and a refreshed source.

**Diversity presets** (ALGORITHMS.md §16.2): unresolved at Off / Related / Balanced / Diverse / Strict.
- Vol. 1: 0 / 0 / 2 / 8 / 14.
- One source: 0 / 0 / 0 / 41 / 90.

**Audio path** (OS-022, `audio/measurements.csv`):
- every audible test plays at the set pitch within 0.5%, with more than 98% of its energy on that pitch's harmonics (110, 220 and 452.9 Hz measured for 110, 220 and 452.9 requested);
- wave match against the slot's own wave at least 0.99 (1.0000 typical);
- volume −24 against −12 dB: 11.9997 dB lower;
- scanning off against on: centroid spread 0.016 against 2.99;
- silence detected for Stop, empty and invalid slots, and the negative control;
- 0 clipped samples, 0 non-finite samples, no dropouts.

## 7. Known DSP limitations

- Thresholds for quality and diversity are provisional (M4-1); the presets are starting points.
- The exporter floors to 16 bits rather than rounding (M4-3).
- Vintage processing aliases on purpose and applies to synthesised tables only.
- Version 1 is reproducible on the same platform only (float maths in the platform library).
- The audio preview is a software oscillator (libsamplerate, linear morph between waves). It is not an emulation of the Osiris hardware's playback, interpolation or anti-aliasing.
- Analogue-character controls (§18) are incomplete.
- Tables without a fundamental are valid but have an ambiguous perceived pitch (seen in a mutated table during the audio tests); the window doesn't warn about it.

## 8. Performance

| Measure | Value |
| --- | --- |
| Version 2 table, Apple Silicon, strict `-O3` | 0.70 ms (fast-math was 0.57, O2 0.77) |
| 128-table pack, random synthesis | 0.16–0.36 s depending on diversity preset (Linux container) |
| 128-table pack, one source, Strict | 3.6 s |
| Worst single engine step | about 15 ms; the window runs 12 ms slices per frame |
| Fixture package (522 fixtures) | about 2 s to generate, 0.5 s to validate |
| Audio callback | 1,024-frame buffers at the device rate; source switch crossfade of 512 table samples |

## 9. User interface documentation

`docs/wavpak/USER_GUIDE.md` covers installing the development build, the Generate WavPak window, Pull from Editor, bank settings, unresolved slots, auditioning, commit and undo, projects, the profile library, export, and a test checklist. The SD Card audition (OS-022) has its own section there.

## 10. Physical Osiris hardware test procedure

The software can't verify the module itself. Please run this on the Osiris:

1. **Prepare.**
   - Back up your SD card.
   - In the app, generate a pack (or use `example-wavpak.zip`) and audition a few tables on the SD Card page.
   - Note three slots you'll check on the module, for example A3, B17 and D32.
2. **Export** with Export to SD Card..., to the card. Choose Back up if the card already has an Osiris folder, then eject in Finder.
3. **Load.** Insert the card in the Osiris and power it on. Each bank A–D should list 32 tables in slot order 1–32, with the names the app shows (`Osiris_<bank>_<pack>_<n>`).
4. **Play** each noted slot at a medium pitch:
   - the timbre should match the app's audition at the same position;
   - sweep the wavetable position fully; there should be no clicks, dropouts or silent regions;
   - compare level across tables: generated tables are normalised (about −0.45 dBFS peak).
5. **High notes.** Play a bright table (Hoover, Sync) high on the keyboard. Aliasing is expected only for vintage tables and high-bandwidth tables at high notes (§16).
6. **Bass.** Play a bass table (Sub, Reese) low. The fundamental should stay steady while morphing.
7. **Report** the slot, what you heard, the module firmware version, and a photo or recording if possible.

## 11. Development build

The development build is not a release. It is the CI artifact `OsirisEdit-macos-arm64`, also on `ci-results/dev/wavpak-phase1` as `OsirisEdit-1.1-mac-arm64.zip`. Install it as described in USER_GUIDE.md: the Gatekeeper step is `xattr -dr com.apple.quarantine`, or right-click and choose Open.

## 12. DSP-Lab fixture package

`tools/fixtures/` holds the generator, the independent validator and FIXTURES.md: definitions, commands and controls. The package is on the evidence branch, `evidence/wavpak-milestone-6` (and CI artifacts `fixtures-macos`, `fixtures-linux`):

- 522 fixtures: 13 negative controls and 509 positives, 383 of which are the tables of three packs;
- 27 pairs and 3 packs;
- a machine-readable `manifest.json`;
- validated on both platforms, and identical between them for every platform-stable fixture.

## 13. Reviewer instructions

1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-6`
2. Read PROGRESS.md (report 7), then ALGORITHMS.md §15–16 and this file.
3. Build and run the tests: `make test` on macOS with Homebrew libraries, or the Linux commands in `.github/workflows/build-macos.yml`.
4. The fixtures: `make fixtures FIXTURES=/tmp/fx && python3 tools/fixtures/validate_fixtures.py /tmp/fx`.
5. The GUI and audio runs:
   - on Linux: `tools/gui/linux_gui_run.sh out 1440x900`;
   - on a Mac: `OSIRIS_SCREENSHOTS=<dir> OSIRIS_SCREENSHOT_BANK="$PWD/banks/ROM A.wav" ./OsirisEdit.app/Contents/MacOS/OsirisEdit`, then read `<dir>/wavpak-gui-report.txt` and `<dir>/audio/`.
6. Check the open items in §4, especially OS-022's physical confirmation and the §18 gap.
