# Osiris Phase 2 progress report 1: milestone P2-1

- **Branch:** `dev/osiris-phase2`, based on `b42894c` (Phase 1 and the research proposal). `dev/wavpak-phase1` is unchanged, as the stable baseline.
- **Not merged** to `main`. No production release. DSP-Lab not touched.
- **Authorisation:** independent engineering reviewer and product owner, 2026-12-01 (Phase 2 implementation authorised; Phase 1 provisionally accepted as the foundation).

## Status

| Requested for P2-1 | State | Where |
| --- | --- | --- |
| Coherent 32 × 32 bank architecture | Done | `src/landscape.*` |
| Independent XY parameter assignments (17 parameters) | Done | `Assignment`, `AxisConfig` |
| Deterministic two-dimensional generation | Done; bit-identical per seed | `generate()`, tests |
| Continuous parameter fields | Done | `ALGORITHMS.md` §2 |
| Coherent spectral evolution | Done: band-limited spatial fields per harmonic | §2 |
| Independent axis curves | Done: linear, exp, log, S, steps; reversal, range, offset | §2 |
| Open, circular, mirrored, stepped | Done | §2, tests |
| Two-dimensional spectral continuity analysis | Done: per-cell features, X/Y/diagonal edges, crossfade dip, bilinear centre, abrupt detection, diversity against coherence, 8 heatmaps | §7 |
| Protected source anchors | Done: bit-exact, smooth or Laplace fill, processing falls to zero at each anchor | §5 |
| Pull from Editor integration | Done: any captured snapshot (table, wave, range, keyframes) as one wave, a row or a column; several sources | `intelligence.cpp` |
| Configurable physical axis mapping | Done: X = file or X = wave, either order reversed; marked unverified | `AxisMapping` |
| Non-destructive bank generation | Done: writes only the staged card | `stage()` |
| Existing slot protection | Done: locked slots kept (GUI-tested) | |
| Transactional commit and undo | Done: the Phase 1 transaction, shared | `wavpakdialog.cpp` |
| Source provenance | Done: per-file provenance (profile, seed, mapping, anchor count, landscape hash); anchors keep snapshot id, wave and fingerprint | |
| Phase 1 regression compatibility | Done: Phase 1 synthesis files and flags unchanged; every Phase 1 test, fixture and GUI check passes | |
| Legacy 8 × 8 editor preview kept; 32 × 32 preview a distinct mode | Done: both tested through the real audio callback | `audio.cpp` |
| Diagnostic WavPaks | Done: banks A–D, a manifest, an analysis script and a simulated self-test | `tools/hardware/`, `HARDWARE_MEASUREMENT.md` |
| Documentation update (superseded restriction, LoFi wording) | Done | `PROPOSAL.md` |

## Evidence (local; CI results are on `ci-results/dev/osiris-phase2`)

**Unit tests**
- `make test`: every Phase 1 suite passes unchanged (1617, 68, 2507, 129, 123, 108, 23, 29 and 26 checks).
- `landscape_test`: 182 checks, 0 failed.
- The landscape tests cover:
  - every preset deterministic and within peak;
  - no abrupt edges at the presets' defaults;
  - bandwidth respected through the nonlinear steps (≤ 4.5·10⁻⁸ above the limit);
  - mirrored ends identical; the circular wrap no worse than any other step; stepped plateaus identical and their jumps reported as intentional;
  - a noise-row negative control found (64 edges at the row, 0 elsewhere);
  - closed forms (crossfade dip −∞ / 0 / −3.01 dB; pitch multiple; centroid);
  - Laplace exact for line anchors (error 2.3·10⁻¹¹), and the weights bounded;
  - anchors bit-exact on the card (PCM-equal);
  - 8 mappings round-trip;
  - locked files kept;
  - transaction commit and undo;
  - ladder pitch (1024 of 1024 cells);
  - profile text round trip, with corruption and truncation refused.

**Presets** (seed `0123456789ABCDEF`; diversity is the median distance between random cells; coherence is median neighbour distance ÷ diversity):

| Preset | ms | Diversity | Coherence | Abrupt | Intentional jumps | Worst crossfade dip (dB) |
| --- | --- | --- | --- | --- | --- | --- |
| Analogue Morph | 9 | 7.2 | 0.039 | 0 | 0 | −0.02 |
| Dark Reese Evolution | 9 | 1.6 | 0.011 | 0 | 0 | 0.00 |
| Bristol Rollers | 306 | 7.0 | 0.075 | 0 | 0 | −0.03 |
| Neuro Matrix | 370 | 35.2 | 0.049 | 0 | 282 | −0.07 |
| Acid Matrix | 12 | 9.8 | 0.053 | 0 | 0 | −0.09 |
| FM Matrix | 315 | 44.6 | 0.013 | 0 | 658 | −0.19 |
| Harmonic Ladder | 10 | 66.5 | 0.004 | 0 | 564 | −4.43 |
| Formant Matrix | 10 | 10.4 | 0.057 | 0 | 0 | −0.19 |
| Organic Evolution | 11 | 6.1 | 0.043 | 0 | 0 | −0.09 |
| Metallic Percussion | 469 | 20.0 | 0.022 | 0 | 0 | −0.04 |
| Vintage Digital | 222 | 12.6 | 0.188 | 0 | 0 | −0.30 |
| Warm Atmospheric | 11 | 1.6 | 0.077 | 0 | 0 | −0.02 |
| Controlled Chaos | 212 | 21.9 | 0.046 | 0 | 282 | −4.52 |
| User Defined | 7 | 5.1 | 0.035 | 0 | 0 | 0.00 |

The timings are on a Linux x86-64 container, for the whole landscape of 1024 waves.

**GUI run** (real buttons, scripted)
- At 1024×653, 1280×800, 1440×900 and 1728×1117: `RESULT: PASS`.
- The full Phase 1 + Phase 2 run at 1440×900: 83 PASS, `RESULT: PASS`.
- The Phase 2 checks:
  - the mode switch and the designer buttons;
  - a captured table placed as 32 bit-exact anchors;
  - generation into the staged card, every wave where the mapping puts it (992 of 992);
  - the transposed result with X = wave;
  - the locked slot kept, and the live card untouched until commit;
  - no abrupt edges within the landscape;
  - the 32 × 32 preview through the real audio callback:
    - a cell (match 1.000);
    - a bilinear midpoint (match 1.000);
    - an anchor (match 1.000);
    - a distant cell as a negative control (0.746);
    - CV simulation continuous, with no clipping;
  - commit with provenance;
  - project save and reopen;
  - the committed bank reproduced exactly from the project (hash `631591400239DEF2`);
  - undo;
  - sparse anchors with no abrupt edges, in the landscape or out of the anchors;
  - Discard leaving the card unchanged;
  - the legacy 8 × 8 Grid XY View preview (match 1.000).

**CI evidence on macOS arm64** (run on `d92aaf2`):
- `landscape_test`: 182 checks, 0 failed.
- `analyse.py selftest`: 4 of 4 hypotheses recovered.
- **Cross-platform:** the 14 preset landscapes (14 × 262,144 samples of exported PCM) are **identical** on macOS arm64 and Linux x86-64: 0 samples differ (`p2-cross-platform.txt`).
- The Linux GUI job (four MacBook sizes) passed.
- **CI run 46686518463 on `f045cf1`: every job passed.**
  - The macOS full GUI run (Phase 1 + Phase 2): 82 PASS, `RESULT: PASS`.
  - The Linux runs at 1280×800, 1440×900, 1512×982 and 1728×1117: `RESULT: PASS`.
  - The cross-platform landscape comparison: 0 PCM steps.
  - Evidence is in `ci-results/dev/osiris-phase2`: `phase2/` holds the preset profiles, maps, edges and `osiris-diagnostic-wavpak.zip`; the `p2-*.png` screenshots are there too.
- The first macOS full run failed two Phase 2 checks. The window was selecting an older, partly blanked source captured earlier in the same run, so the GUI steps now reload the test bank and select the source they capture. This was reproduced and fixed locally in the same full mode at 1024×653.

**Diagnostic WavPak**
- 128 files and a manifest. `analyse.py selftest` recovers all four simulated hypotheses (X = file or wave; linear, equal-power or stepped crossfades).

## Findings and new issues

| ID | Finding | Status |
| --- | --- | --- |
| P2-1a | A captured table whose neighbouring waves differ a lot (the ROM A test bank), placed along a row, can't be followed closely in every direction: the step from the anchor row into the landscape is large (91 edges flagged "out of the anchors"), while the landscape itself has none. | Reported separately by the analysis and in the window's message. A later option could smooth the step (for example, extending the anchors' influence along their row). Your call whether it's needed. |
| P2-1b | Four proposal algorithms were changed after measurement: Shepard 1/d⁴ fill (not Laplace) by default; power (not log-magnitude) anchor interpolation; a per-wave clip guard with anchors; a local abrupt-edge rule. | `ALGORITHMS.md` §9 gives the before and after measurements for each. |
| P2-1c | The near-duplicate relaxation for adjacent files (proposal §4.3, decision 2) is not needed in P2-1. Landscape banks don't go through the Phase 1 duplicate filter; they are analysed with the continuity metrics instead. | No change to Phase 1 behaviour. |
| P2-1d | The "Genetic mutation" axis parameter is our coherent spectral evolution, not Phase 1's `evo::Mutation` applied per cell. Per-cell genetic mutation would break spatial coherence. | Documented. Using Phase 1 mutation on landscape sources is a later milestone. |
| HW | Orientation, mapping, interpolation and playback are unmeasured. | The diagnostic pack is ready (`osiris-diagnostic-wavpak.zip`, procedure in `HARDWARE_MEASUREMENT.md`). |

## Next (approved sequence)

The next milestones are P2-2 to P2-8 in `PROPOSAL.md` §9:
- Harmonic Ladder controls in their own panel (sub-interval display, custom series);
- Target Timbre Mode profiles;
- the anti-harshness profiles;
- bank sorting;
- the Sweet Spot regions as sources;
- reference WavPak analysis;
- DSP-Lab-format fixtures (prepared here, not added to DSP-Lab).

The hardware profile becomes "measured" when the M1–M4 recordings come back.
