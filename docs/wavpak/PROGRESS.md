# Osiris Intelligent Random WavPak — Phase 1 engineering progress report

**Report 7**, 1 December 2026. It covers response 07's items, OS-022 (priority), Milestone 6 (item 18) and the engineering handover.

- Branch: `dev/wavpak-phase1`. It is not merged into `main`, and there is no production release.
- Earlier reports are in this file's history: report 5 `58b34c8`, report 6 `732a92d`.

| Material | Where |
| --- | --- |
| Engineering handover (all 13 items of response 07) | [HANDOVER.md](HANDOVER.md) |
| Algorithms (§15–16) | [ALGORITHMS.md](ALGORITHMS.md) |
| User guide, including SD Card audition and the test checklist | [USER_GUIDE.md](USER_GUIDE.md) |
| Fixture package: definitions, commands, controls | [../../tools/fixtures/FIXTURES.md](../../tools/fixtures/FIXTURES.md) |
| Evidence: fixture package, audio captures, screenshots, example WavPak | branch `evidence/wavpak-milestone-6` |
| CI results and the development build | `ci-results/dev/wavpak-phase1` (`OsirisEdit-1.1-mac-arm64.zip`); CI artifact `OsirisEdit-macos-arm64` |

## Status

| Item | Status |
| --- | --- |
| **OS-022**: no audio on the SD Card page | Root cause confirmed and fixed. The audio-path regression tests pass on macOS and Linux. **Physical audible playback needs your confirmation.** |
| **M5-2**: Retry Stronger reproducibility | Resolved. Every committed table, retries included, reproduces exactly from the saved project. |
| **M5-3**: global profile library | Resolved. Import, export, rename and delete, with overwrite protection; project profiles kept. |
| **Milestone 6, item 18**: DSP-Lab fixtures | 522 fixtures with a manifest and an independent validator; macOS and Linux compared in CI. DSP-Lab itself is unchanged. |
| **Handover** | HANDOVER.md |
| OS-020, OS-021, M4-1 | Kept as you directed. The Linux display tests are not claimed to establish native macOS usability. |

Final engineering acceptance is not claimed. It needs:
- your OS-022 listening check;
- a real-MacBook pass (OS-021);
- the listening evaluation of the thresholds (M4-1).

The hardware test procedure is in HANDOVER.md §10.

## Commits (since report 6, `732a92d`)

| Commit | Content |
| --- | --- |
| `1d50367` | M5-2: per-slot strength scale, table records, `pak::reproduce`, source archive, exact profile numbers |
| `309125a` | M5-3: `pak::ProfileLibrary` and its dialog |
| `194dea6` | OS-022: shared audio preview engine, SD Card audition, diagnostics, audio-path tests |
| `05f3543` | Milestone 6: fixture generator, validator, FIXTURES.md, CI jobs |
| `aa49263`, `c282b35` | Audio test diagnostics; handover; mutated tables auditioned at their loudest wave; vintage fixtures compared on the same platform only |
| `aa4696d` | SD Card toolbar on narrow windows |
| this commit | This report |

CI runs:
- **46656838845** (`194dea6`) failed on macOS. The audio test played a mutated table at a position where that table is silent. In the full Mac run, an earlier screenshot page blanks some of the editor's waves, so the source carried silent waves into its mutations (M6-1, below). The test now plays each table's loudest wave.
- **46657449776** (`05f3543`) failed for the same reason. It also failed the cross-platform fixture comparison on one vintage table, 15 steps apart. That is one whole quantisation level, as documented for vintage, so vintage fixtures are now compared on the same platform only.
- **46661330734** (`c282b35`) passed all five jobs.

## OS-022: SD Card audio

**Root cause.** I confirmed this in the code and reproduced it with an automated test through the same path.

1. **The SD Card page had no audition.** Every frame the UI pointed the audio thread at the editor's table (`playingBank = &currentBank`), and nothing on the SD Card page changed it. So Play on that page played the editor's table, never a card slot.
2. **The editor's table is empty on a fresh install.** On macOS the app runs from `Contents/Resources`. A newly installed or quarantined (translocated) app has no `autosave.dat` there, so the editor table is all zeros and Play produced digital silence. The test "reported defect reproduced" plays an empty editor table through that path and measures exact silence.
3. **Failures were silent.** If the audio device failed to open, the app showed no message.

**Correction.** There is now one shared preview engine, in `audio.cpp`. It serves the editor, the SD Card page, the Generate WavPak window, the generator, Mutate & Breed and the import preview.

- **Switching.** Each frame, a screen requests a source. The engine switches once per frame under the device lock, with a 512-sample crossfade.
- **Buffers.** Tables are copied into buffers the engine owns, three per screen, and never written while they are playing or fading. The audio thread can't read freed or half-written memory, so changing screens can't leave it in an invalid state.
- **Gain.** Gain is smoothed, so Play, Stop and volume changes fade instead of clicking. The engine adds no DC.
- **New controls.** Fine tuning; scan direction (forward, backward, ping-pong); peak and RMS meters; clip and non-finite counters.
- **Diagnostics,** shown on the page and in the Audio Output menu: no driver or device; open failure, with SDL's reason; unsupported rate; stream stall (no callbacks for 1.5 s); device removed, with fallback to the default.
- **Devices.** The Audio Output menu shows the current status and offers the system default. SDL converts the engine's float mono to the device's channels and format. That covers built-in speakers, headphones and USB interfaces under Core Audio, but this is from reading the code, not from listening on hardware.

**SD Card audition panel.** For the selected slot:
- Play/Stop, Prev/Next;
- pitch, fine tuning and position;
- scan, with speed and direction;
- volume, a level meter and a status line;
- optional play-on-select.

Changing the selection while playing crossfades to the new slot. Empty or invalid slots are refused with a message and play silence. On the SD Card page the top transport also plays the selected slot. The panel says it is a software preview, not an emulation of the Osiris oscillator.

**Modified files:**
- `src/audio.cpp`, `src/OsirisEdit.hpp`, `src/main.cpp`, `src/ui.cpp`;
- `src/cardpage.cpp/.hpp`, `src/wavpakdialog.cpp/.hpp`, `src/gendialog.cpp`, `src/import.cpp`;
- `src/wavpakscript.cpp`, `.github/workflows/build-macos.yml`.

**Audio-path regression tests.** The tests capture the audio callback's own output, inside SDL's audio thread, while the real buttons drive playback. A separate macOS run uses SDL's disk output, which also records the device stream. Every test below passes on macOS (CI) and Linux:

| Test | Measured (macOS CI, 44.1 kHz) |
| --- | --- |
| Reported defect reproduced (empty editor, old path) | Exact silence |
| Negative control: stopped | Peak 0, detected as silent |
| Negative control: wrong pitch | 110 Hz measured against 116.5 Hz: rejected |
| Bank A, imported table (A3) | 220.00 Hz; 99.4% of the energy on its harmonics; wave match 1.0000 |
| Bank B, imported, switched while playing | 220.00 Hz; match 1.0000; match to the previous slot 0.858 |
| Bank C, 64-wave table at position 9 | 220.00 Hz; match 1.0000 |
| Pitch 110 Hz; 440 Hz + 50 cents | 110.00 Hz; 452.90 Hz (452.89 wanted) |
| Volume −24 against −12 dB | 11.9997 dB lower |
| Scan off / 2 Hz ping-pong / backward | Centroid spread 0.017 / 2.95 / 3.17 |
| Stop | Silent |
| Empty slot; invalid slot (NaN) | Silent, with "Empty slot" and "Invalid waveform data" |
| Editor page and back; device reopened | 220.00 Hz; match 1.0000 |
| Generated tables: synthesis, mutated, hybrid, bank A | Each 220.00 Hz; match 1.0000 |
| Reopened project | 220.00 Hz; match 1.0000 |
| Generate WavPak window, B: Generated and A: Source | Match 1.0000 each |

Every audible capture has 0 clipped samples, 0 non-finite samples, no dropouts and periodicity above 0.95 (the test threshold). Pitch is verified by the share of energy on the set pitch's harmonics. A blind pitch estimator can't do that for tables with a weak fundamental. The captures (WAV) and `measurements.csv` are on the evidence branch.

**Screenshots:** the SD Card page playing, and playing a generated table, at 1024×653 (macOS) and 1440×900. They are on the evidence branch.

**Development build:** `OsirisEdit-1.1-mac-arm64.zip` on `ci-results/dev/wavpak-phase1`. It is a development build, not a release.

**Your test** (USER_GUIDE.md, "Audition on the SD Card page"):
1. Install the build.
2. Open the SD Card page with a card or the example WavPak.
3. Select slots in each bank and press Play. Try the built-in speakers, headphones and, if you have one, a USB interface.
4. Try Prev/Next, pitch, scan and volume.
5. Unplug the headphones while playing.
6. Report anything silent or wrong, with the status line from the Audio Output menu.

OS-022 stays open until you confirm it.

## Response 07 items

**M5-2.** Retry Stronger is now a per-slot strength scale in the request, written to the table's provenance. Every committed table now has a record in the session, holding:
- the bank settings at the time;
- the master seed;
- the attempt number, including the regeneration offset;
- the strength scale;
- the source fingerprint.

Sources that are later refreshed or cleared are archived if a record needs them, and `pak::reproduce` remakes the table bit for bit from its record. Profile numbers are now written so they read back exactly; the built-in profiles' text is unchanged.
- **Session test:** 31 of 31 tables reproduced, after Retry Stronger, accepted best candidates, a regenerated slot, changed settings and a refreshed source.
- **GUI run:** 127 of 127 generated tables reproduced from the reopened project, including 2 Retry Stronger tables and 2 accepted best candidates.

**M5-3.** `pak::ProfileLibrary` keeps bank profiles and pack presets in the app's data folder. Each entry is one file, written atomically, and nothing is overwritten without confirmation. **Profile Library...** in the window lets you:
- load a profile into a bank, or load a pack preset (sources stay the project's);
- save, rename, or delete (with confirmation);
- import and export.

Project-local custom profiles are kept. Tests: `library_test` (29 checks) and a GUI step for each operation, including the overwrite prompt.

## Milestone 6: DSP-Lab fixture package (item 18)

The package has 522 fixtures:
- all 17 recipes, and version 1 against version 2;
- bandwidth profiles, normalisation modes and the fundamental floor;
- hard sync, nonlinear processing and vintage;
- mutation presets, single operations, preservation and hybrid;
- exact and near duplicates, and the export rule;
- three complete WavPaks, one of them broken on purpose;
- 13 negative controls.

`manifest.json` is machine-readable and gives, for every fixture:
- source, parameters and seeds;
- algorithm versions;
- expected measurements, tolerances and defects;
- file hashes.

`validate_fixtures.py` is an independent numpy implementation of every measurement and detector. Results in CI (run 46661330734):

| Check | Result |
| --- | --- |
| Linux package, validated | PASS; all 13 negative controls detected |
| macOS package, validated | PASS |
| macOS against Linux | 486 platform-stable fixtures, all within 1 step (4 identical). Version 1 and vintage fixtures are compared on the same platform only. |
| Corrupted copy | Rejected (8 failures) |

DSP-Lab is not modified. Bringing the package into DSP-Lab needs your authorisation.

## Issue register

| ID | Issue | Status |
| --- | --- | --- |
| OS-022 | No audio on the SD Card page | Fixed and tested. Product owner's listening check, 2026-12-01: "seems ok" (provisional pass; screens and output device not yet recorded). Final acceptance with the reviewer. |
| OS-020 | Version 1 can't be compared with the released build 11 binary | Documented limitation |
| OS-021 | The macOS CI display is 1024×768 | A real-MacBook test is an acceptance requirement |
| M4-1 | Thresholds are provisional | Listening evaluation |
| M5-2 | Retry Stronger reproducibility | **Resolved** |
| M5-3 | Global profile library | **Resolved** |
| **M6-1** (new) | Silent waves in a source carry into source-mutation tables. By design, the quality check treats source content as warnings only, but on the module those positions would be silent. | Your decision: reject such tables, fill the silent waves, or keep warning? The Pull from Editor panel already warns when a source has silent waves. |
| **M6-2** (new) | Tables without a fundamental have an ambiguous perceived pitch (seen in a mutated table) | Noted; the window doesn't warn about it yet |
| §18 | Analogue-character controls incomplete (odd/even balance, smoothing) | Open |
| Q10 | `main` workflow to `macos-15` | Your authorisation |

## Outstanding decisions

1. OS-022: provisional pass reported 2026-12-01. Please note which screens (SD Card, Generate WavPak) and which output device you checked.
2. M6-1: how silent source waves should be handled.
3. Whether to bring the fixture package into DSP-Lab.
4. The listening evaluation (M4-1), the real-MacBook pass (OS-021) and the hardware test (HANDOVER.md §10).
5. Q10.

## How to review

The full instructions are in HANDOVER.md §13. In short:
1. `git fetch origin dev/wavpak-phase1 ci-results/dev/wavpak-phase1 evidence/wavpak-milestone-6`
2. Read `audio-test-report-macos.txt`, `wavpak-gui-report-macos.txt` and `fixtures-validation.txt` on `ci-results`.
3. Run `make test` and `make fixtures`, then `validate_fixtures.py`.
