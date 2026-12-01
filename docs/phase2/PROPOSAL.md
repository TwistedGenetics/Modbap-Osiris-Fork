# Osiris Phase 2: Hardware-Aware Wavetable Intelligence
## Research, architecture review and implementation proposal

Written on `dev/wavpak-phase1` (commit `b42894c`); implementation continues on `dev/osiris-phase2`, which is based on that commit.

**Status (2026-12-01): provisionally approved, implementation authorised.** The independent engineering reviewer provisionally accepts Phase 1 as a development foundation and has approved this proposal as the basis for implementation. The product owner has confirmed SD Card audio works and authorised Phase 2 development. The earlier restriction ("no Phase 2 code until Phase 1 receives final approval") is **superseded**. Final Phase 1 *production-release* acceptance is a separate matter and is not required for isolated Phase 2 development. Still in force: nothing is merged to `main`; no production release without separate approval; DSP-Lab is not touched without separate authorisation; no exact-emulation claims before hardware verification. `dev/wavpak-phase1` stays as the stable baseline.

**Milestone order as authorised.** The reviewer's P2-1 covers more than §9's P2-1 below: the coherent 32 × 32 architecture (§9's P2-1 analysis, P2-3 XY generation and P2-5 anchors and Pull from Editor), configurable physical axis mapping, and the diagnostic WavPaks (§9's P2-0). Progress is reported in `docs/phase2/PROGRESS.md`.

It answers §17 of the Phase 2 specification, items 1–10, in order.

**How each claim is labelled**

| Label | Meaning |
| --- | --- |
| **[HW]** | Established hardware behaviour, with a public source (§1.6 lists them). |
| **[HW?]** | Hardware behaviour that is ambiguous or undocumented. A measurement (§7) is needed before we rely on it. |
| **[LIT]** | Published DSP or psychoacoustics research (§3). |
| **[OURS]** | Our proposed engineering algorithm or derivation. It is not established and not validated until the tests in §8 pass. |

---

## 1. Verified hardware research

### 1.1 What could be reached

| Source | Reached | Hardware content |
| --- | --- | --- |
| Osiris manual v1.0 (Dec 2021), PDF mirror at analoguehaven.com | Yes | Controls, CV ranges, timbre modes, card layout |
| modbap.com/products/osiris | Search extracts only (direct fetch blocked) | Feature list |
| osirisedit.modbap.com/manual/ and /docs/addendum.html | Yes | **Editor only.** Both pages state no hardware behaviour beyond the file format (16-bit, 44.1 kHz, 32 × 256, A–D) |
| OSIRISedit PDF and module quick guide (gear4music mirrors) | Yes | Editor XY and Z modes; card layout |
| YouTube -oNpOgavrzQ, tYkDT82wxx0 | **No.** Both are blocked by this session's network allowlist | — Please watch them, or send a transcript, and I'll add what they show |
| Reviews and press: gearnews (Knobcon 2021 and review), Sound On Sound, ModWiggler launch thread, controlvoltage.net, gear4music listing, matrixsynth (WavPak Vol 3 press release, Chris Meyer video description) | Yes (search extracts or fetch) | Corroboration, Chris Meyer's axis design |

**No firmware source, algorithm description or interpolation specification was found.** The module is "built on the daisy platform" and was "developed in collaboration with Ess Mattisson of Fors" (launch thread). It is updated through Electrosmith DFU (manual).

### 1.2 Bank layout and the X/Y axes

| Item | Status | What is known |
| --- | --- | --- |
| Card structure | **[HW]** | 4 banks (A–D) × 32 wavetable files × 32 waves × 256 samples, so 1024 waves per bank. Files are 16-bit, 44.1 kHz, in `OSIRIS/A…D` and follow the naming convention (manual). |
| X/Y navigate a 2D grid | **[HW]** | Wave X and Wave Y "navigate through [the] selected wavetable bank along the X [Y] axis", each with a CV input (manual). Reviewers describe "a matrix of 1024 waveforms that are accessible via the Wave X and Wave Y knobs" (gearnews review). |
| Which axis selects the file and which the wave | **[HW?] Undocumented** | The manual doesn't say. Chris Meyer's Vol 3 puts "different waveforms" on X and harmonic intervals on Y (§1.5), but a pack's design doesn't tell us which physical dimension is which. → **M1** |
| Interpolation between neighbouring waves and files | **[HW?] Undocumented** | Reviewers say positions "morph through from one to the other giving you in between waveforms and smooth transitions, except for the leap to the 2nd octave" (gearnews). What "the leap to the 2nd octave" means is not explained, and it is the only hint of a discontinuity. The method could be a time-domain crossfade, a spectral method or stepping, and it may differ per axis. → **M2, M3** |
| Wrap at the ends of an axis | **[HW?] Unknown** | → **M1** (the sweep past the end) |
| Sample rate | **[HW]** for 96 kHz, **[HW?]** for how files are played | The engine runs at 96 kHz (gearnews Knobcon report; gear4music; product copy "bi-fidelity 96 kHz"). Files are 44.1 kHz. A 256-sample cycle has no inherent rate, so the 44.1 kHz header probably doesn't matter, but the in-cycle interpolation (sample-to-sample read) isn't documented. → **M4** |

**Important for the architecture:** the editor's XY mode (inherited from WaveEdit, and kept in our `audio.cpp`) reads **one** table as an 8 × 8 grid (`BANK_GRID_WIDTH/HEIGHT = 8`) and wraps at the edges (`eucmodi`). It is **not** a model of the hardware's 32 × 32 bank grid. The web editor's manual says the same about its own XY mode ("reads the table as an 8 by 8 grid").

### 1.3 Timbre, fidelity, sub, CV

| Feature | Status | Documented behaviour (manual unless noted) | Unknown |
| --- | --- | --- | --- |
| Unison | [HW] | A second oscillator, detuned up to +1 octave | Detune law, phase of the second oscillator, whether it reads the same X/Y position |
| Bend | [HW] | "Compresses the wave thinner" | The exact phase-warp function |
| Fold | [HW] | Symmetric two-stage fold | Gain staging, any oversampling or antialiasing |
| Sync | [HW] | Repeats the cycle count within a Hanning window | Window placement; how the count relates to Amount |
| Noise | [HW] | Window-synced noise added to the waveform phase (also controlvoltage.net) | Noise bandwidth and level law |
| FM x1 | [HW] | Phase modulation using the same waveform | Index range |
| FM x…8 | [HW] | "Scans through a ratio of 1 up to a ratio of 8 smoothly, with mixed stages in between" (controlvoltage.net) | The crossfade law between ratios |
| Mode morphing | [HW] | Timbre modes morph into each other | The morph law |
| Fidelity | [HW] | Bi-Fidelity, Amiga-inspired: "sample jitter, phase drift and resolution reduction" (gear4music); it affects the main oscillator and the sub | Bit depth and rate at each setting |
| LoFi | [HW] | **Not a hardware timbre mode.** "LoFi" is the character of the Fidelity processing ("LoFi processing", product page). The spec's Target Timbre Mode list item is therefore treated as a *Fidelity (LoFi)* target, not a timbre mode | — |
| Sub | [HW] | Square, sine or triangle one octave below, or −1 and −2 octave copies of the current wave (gearnews review, manual). Own V/Oct input, mix knob and mono out; normalled to the mix out when unpatched (product page) | Whether the copy follows X/Y interpolation; phase relation to the main wave |
| CV ranges | [HW] | V/Oct 0–5 V; Wave X, Wave Y, Sub Wave, Fidelity, Timbre Mode, Timbre Amount and Decay ±5 V; Trig > 1 V | Knob + CV summing, the position law, quantisation steps → **M1** |
| Sync button | [HW] | Syncs (resets) the X/Y wave start on a trigger (manual; "resets the wave on the trigger", launch thread) | — |
| Pitch quantiser | [HW] exists | — | The scale(s) aren't documented |
| "Sub Friendly" | Not a hardware feature | The spec's Sub Friendly target is our own profile (§4.6) | — |

### 1.4 Firmware algorithms

None are published. Every row marked [HW?] above is therefore a measurement item in §7, not something we design around.

### 1.5 Chris Meyer's WavPak Vol 3 (design study only; no content used)

- **[HW]** (published pack description, matrixsynth, June 2024): in the Harmonics bank, "as you modulate the Y value, this WavPak smoothly crossfades between different consonant musical intervals to the root (octave, octave + fifth, two octaves, two octaves + third, two octaves + fifth, and three octaves)". It is used with the sub and the stack & detune feature, so "one VCO sounds like three".
- **[OURS] observation:** those intervals are frequency ratios **2, 3, 4, 5, 6 and 8**, and the root is **1**. That is exactly the spec's ladder: 1, 2, 3, 4, 5, 6, 8.
- The same description says Y "smoothly crossfades" between intervals. If the hardware crossfades, a position between two rungs is a **chord of both pitches**, not a pitch glide. This matters for §4.4.
- The banks were sampled from Chris Meyer's modular (press release). **We use none of his waves.** The Harmonic Ladder in §4.4 is synthesised from our own recipes.

### 1.6 Source list (hardware)

- Osiris manual v1.0: https://www.analoguehaven.com/modbap-modular/osiris/manual.pdf
- Product page: https://www.modbap.com/products/osiris
- Editor manual and addendum (editor only): https://osirisedit.modbap.com/manual/ and https://osirisedit.modbap.com/docs/addendum.html
- Gearnews review: https://gearnews.com/modbap-osiris-bi-fidelity-wavetable-oscillator-the-review
- Gearnews, Knobcon 2021: https://www.gearnews.com/knobcon-2021-osiris-bi-fidelity-wavetable-oscillator-from-modbap-modular
- ModWiggler launch thread: https://www.modwiggler.com/forum/viewtopic.php?t=253070
- controlvoltage.net listing: https://controlvoltage.net/modbap-modular-osiris.html
- Chris Meyer video description: https://www.matrixsynth.com/2024/06/chris-meyers-trick-wavpak-for-modbap.html
- WavPak Vol 3 press release: https://www.matrixsynth.com/2023/11/modbap-modular-osiris-wavpak-volume-3.html

---

## 2. Existing architecture assessment

### 2.1 What Phase 2 can reuse

| Area | Code | Phase 2 use |
| --- | --- | --- |
| Harmonic synthesis | `generator.*` (harmonics 1–127; `bandwidthGain` raised-cosine taper; `Normalise`; `fundamentalFloor`) | The renderer for parameter fields, with bandwidth limits after multiplication. The existing taper is reused. |
| Quality features | `quality.*` (`Features`: centroid, spread, rolloff, odd/even, evolution, `aligned` fundamental-at-phase-0 waves, `relPhase`; `compare()`; PCM hashing) | Per-wave features for the 2D metrics. `relPhase` already measures phase against k·φ₁. |
| Determinism | `seeds.*` (64-bit derivation); `DSP_FLAGS` strict, `-O3`, no fast-math | Seeded parameter fields and sorting tie-breaks; the same cross-platform rule. |
| Mutation and evolution | `mutation.*`, `evo::Mutation` | The "Genetic mutation" axis parameter; evolving around anchors. |
| Snapshots | `snapshot.*` (immutable; exact-source PCM requirement) | Pull from Editor anchors (§4.10). |
| Transactions and undo | `wavpak::Transaction` (staged `CardImage`, refuses stale commits) | Applying sorting and XY banks. |
| Sessions | `wavpak_session.*` (TableRecords, exact `reproduce`) | XY records: profile, seed, axis configuration, anchors. |
| Audio preview | `audio.cpp` shared engine (per-client staged buffers, crossfaded source switching, capture hooks for tests) | Preview from a 32 × 32 landscape (new source type). |
| Tests | `uiscript`, `wavpakscript`, fixture generator with an independent Python validator | The same pattern for Phase 2 fixtures. |

### 2.2 Gaps and constraints

1. **Generation is per table, not per bank.** `gen::Params` describes one table with high-level controls (brightness, movement, grit, keyframes). A coherent 32 × 32 landscape needs an explicit **per-wave parameter vector** (§4.1). Phase 2 should add a parametric renderer beside the recipes. It must not change them, so Phase 1 seeds still reproduce.
2. **The preview's XY mode is the legacy 8 × 8 single-table grid** (§1.2). A bank-level map needs a new engine source of 1024 waves (1 MB as float). The existing staging rule (engine-owned buffers, swapped once per frame) carries over.
3. **Register bandwidth assumes 48 kHz.** `harmonicsForNote(note, 48000)` is conservative, given the 96 kHz engine claim. Phase 2 should make the rate a hardware-profile setting, and keep 48 kHz until M4 measures the hardware.
4. **No 2D metrics.** `Features` are per table: neighbours along the wave axis only. Cross-table (file-axis) neighbours aren't measured anywhere.
5. **Fundamental dominance is enforced by `fundamentalFloor` and the quality requirements.** A ladder rung at m > 1 has no energy at harmonic 1 by construction, so those requirements must be off for ladder tables (the spec requires this). M6-2 (ambiguous pitch without a fundamental) becomes a feature to measure, not a defect.
6. **The existing XY preview wraps.** Hardware wrapping is unknown. The new map must default to *open* and say so.

---

## 3. DSP and perceptual references

Sources R1–R30 are in `docs/wavpak/research/LITERATURE.md`, which records what was read and how. The ones Phase 2 relies on:

- R10 (Smith, SASP: wavetable synthesis, phase), R12 (Bristow-Johnson, wavetable fundamentals), R13 (Dannenberg, lookup interpolation error), R15 (Välimäki and Huovilainen, antialiasing oscillators), R30 (Radna: harmonic count against aliasing at a given rate).
- R22–R26: nonlinear waveshaping and folding alias. Oversampling reduces aliasing but does not remove it, and the filters matter. These matter for the hardware's Fold, and for our saturation control (§4.5).
- R1, R2 and D1: phase interpolation. D1 is our shortest-arc morph rule; LITERATURE.md §2 found no published method for static frames.

New for Phase 2. **These bibliographic details are from prior knowledge and were not re-read in this session.** Each must be checked and added to LITERATURE.md with its access status before anything in the app cites it.

| ID | Reference | Used for |
| --- | --- | --- |
| R31 | J. M. Chowning, "The Synthesis of Complex Audio Spectra by Means of Frequency Modulation," *JAES* 21(7):526–534, 1973 | FM sideband growth with index; why low-harmonic sources suit FM (§4.6) |
| R32 | J. M. Grey, "Multidimensional perceptual scaling of musical timbres," *JASA* 61(5):1270–1277, 1977 | Spectral energy distribution as one timbre dimension |
| R33 | S. McAdams et al., "Perceptual scaling of synthesized musical timbres…," *Psychological Research* 58:177–192, 1995 | Spectral centroid correlates with one perceptual dimension, which is *not* harshness |
| R34 | G. Peeters et al., "The Timbre Toolbox," *JASA* 130(5):2902–2916, 2011 | Descriptor definitions (centroid, flatness, crest, odd/even) |
| R35 | H. Fastl, E. Zwicker, *Psychoacoustics: Facts and Models*, 3rd ed., Springer, 2007 | Sharpness and roughness models; the basis for not equating harshness with the centroid |
| R36 | P. Daniel, R. Weber, "Psychoacoustical roughness: implementation of an optimized model," *Acustica* 83:113–123, 1997 | Roughness as a candidate harshness indicator |
| R37 | R. Plomp, W. J. M. Levelt, "Tonal consonance and critical bandwidth," *JASA* 38:548–560, 1965 | Dissonance between close partials (ladder crossfade chords) |
| R38 | W. A. Sethares, "Local consonance and the relationship between timbre and scale," *JASA* 94(3):1218–1228, 1993 | Spectrum-dependent consonance |
| R39 | G. A. Croes, "A method for solving traveling-salesman problems," *Oper. Res.* 6(6):791–812, 1958 (2-opt) | Ordering for bank sorting |
| R40 | S. Lin, B. W. Kernighan, "An effective heuristic algorithm for the traveling-salesman problem," *Oper. Res.* 21(2):498–516, 1973 | Ordering refinements |
| R41 | M. Hahsler, K. Hornik, C. Buchta, "Getting Things in Order: An Introduction to the R Package seriation," *J. Stat. Software* 25(3), 2008 | Seriation criteria and methods |
| R42 | W. S. Torgerson, "Multidimensional scaling: I. Theory and method," *Psychometrika* 17(4):401–419, 1952 | Classical MDS for the bank map display |
| R43 | T. Kohonen, "The self-organizing map," *Proc. IEEE* 78(9):1464–1480, 1990 | Considered for 2D layout and rejected as the default (iterative, initialisation-dependent) |
| R44 | ITU-R BS.1534 (MUSHRA) | Listening-test method for §8.6 |

**Not found:** any published study that validates a single "harshness" metric for synthesiser waveforms. The proposal treats every harshness indicator as a descriptor, not a validated measure.

---

## 4. Proposed algorithms [OURS unless marked]

Notation:
- A wave w[n], n = 0…255, has DFT coefficients X_k = a_k e^{iφ_k}, k = 1…127. DC and bin 128 are excluded, as in Phase 1.
- Grid cell (i, j): i = file 0…31, j = wave 0…31. **The X/Y labels are applied only at export, through a measured mapping (M1).**
- t_i = i/31 is the normalised axis position.

### 4.1 Parameter fields (spec §2–3)

Each wave is rendered from a parameter vector θ(i, j) by the harmonic renderer. Each axis a ∈ {u (file), v (wave)} carries a list of **assignments**:

```
assignment = { parameter p (one of the 17), lo, hi (in p's own units),
               curve c ∈ {linear, exp(k), log(k), S(k), steps(n)},
               reversed (bool), range r ∈ [0, 1], offset o ∈ [0, 1],
               topology ∈ {open, circular, mirrored, stepped(boundaries)} }
```

**Position mapping**
- Reversal: s = reversed ? 1 − t : t.
- Mirrored: s ← 1 − |2s − 1|. The field runs out and back, so both ends match.
- Circular: content is generated on a ring, s ← (1 − cos 2πs)/2 for periodic parameters, or with periodic noise. The first and last positions are then neighbours.
- Stepped: s ← ⌊s·n⌋/(n − 1). Boundaries are recorded and exempt from continuity checks (§4.3).

**Range**
- The effective value is p = lo + (hi − lo)·clamp(o + r·(c(s) − ½), 0, 1).
- Curves: exp(k): (e^{ks} − 1)/(e^k − 1); log is its inverse; S(k) is a logistic normalised to [0, 1].

**Combining the axes**
- θ(i, j) = θ₀ + Σ_{assignments on u} Δp(t_i) + Σ_{assignments on v} Δp(t_j) + ε(i, j).
- When both axes drive the same parameter, the contributions add and are clamped. The UI warns about this.
- ε is an optional **band-limited spatial noise field**: a sum of 2D Fourier modes with |n_u|, |n_v| ≤ N_s (default 2), seeded from `seeds::derive`.
- Because it is band-limited, its change between neighbours is bounded: |Δε| ≤ Σ 2π|n|·A_n/32. Coherence is guaranteed by construction, not by rejection.
- This is the spec's "coherent two-dimensional parameter fields rather than unrestricted independent waveform randomisation".

**How the 17 parameters reach the renderer**

| Parameter | Implementation |
| --- | --- |
| Brightness | Roll-off corner k_c |
| Harmonic roll-off | Slope β, giving a_k·(k/k_c)^{−β} above k_c |
| Harmonic density | Fraction of harmonics kept, a deterministic seeded mask |
| Spectral tilt | s dB/octave, giving a gain of 10^{s·log₂k/20} |
| Waveform shape | Morph through the saw, square, triangle and sine harmonic series |
| FM index, FM ratio | Offline phase modulation at 16× oversampling, band-limited to K (§4.5) |
| Wavefolding | Offline fold at 16× oversampling, band-limited |
| Pulse width | Pulse harmonic series a_k ∝ sin(πkd)/k |
| Formant position | Spectral envelope peak (Gaussian in log-k) |
| Resonance | Peak gain and Q of that envelope |
| Spectral movement | Phase-locked harmonic phase rotation ψ_k |
| Phase distortion | Warp of the phase reading |
| Source preservation | Mix weight toward an anchor or snapshot (§4.10) |
| Genetic mutation | `evo::Mutation` strength |
| Harmonic pitch | Ladder multiplier m (§4.4) |
| Nonlinear character | Drive of a band-limited saturation |

Every rendered wave passes through the Phase 1 bandwidth, normalisation and quality pipeline unchanged.

**Presets (spec §4)**

Every value below is provisional and listening-dependent (M4-1 applies). u is the file axis and v is the wave axis; the physical X/Y labels come from M1.

| Preset | u axis | v axis |
| --- | --- | --- |
| Analogue Morph | Waveform shape (saw → square → triangle) | Brightness (dark → open), exp curve |
| Dark Reese Evolution | Spectral movement (detune-like phase rotation) | Brightness, low range (Deep profile) |
| Bristol Rollers | Formant position (low) | Nonlinear character (gentle), mirrored |
| Neuro Matrix | FM ratio (stepped 1–4) | Wavefolding + resonance |
| Acid Matrix | Resonance | Brightness (corner sweep) |
| FM Matrix | FM ratio (1…8, stepped) | FM index (0 → high, exp) |
| Harmonic Ladder | Waveform shape or timbre recipe | Harmonic pitch m ∈ {1,2,3,4,5,6,8} (§4.4) |
| Formant Matrix | Formant position (vowel path) | Resonance |
| Organic Evolution | Genetic mutation (low) + spatial noise ε | Spectral movement |
| Metallic Percussion | Harmonic density (inharmonic-sounding masks) | FM index |
| Vintage Digital | Pulse width | Phase distortion; Vintage on |
| Warm Atmospheric | Spectral tilt (−6 → −2 dB/oct) | Spectral movement, circular |
| Controlled Chaos | Mutation (high) | ε at a higher spatial bandwidth; stepped |
| User Defined | Any | Any |

### 4.2 Synthesis guarantees

- Everything is rendered in the harmonic domain at k ≤ K(i, j) ≤ 127, so no spectral wrapping occurs inside the 256-sample cycle by construction.
- Nonlinear steps (fold, FM, saturation) are rendered over one period at N = 4096 points (16×), then truncated to K.
- For a periodic signal this is exact apart from aliasing of components above 2048. That residual is measured and reported per wave: energy above k = 1024 in a 32× check render, which must be below −100 dB. This follows R22–R26: oversampling reduces aliasing but doesn't remove it, so it is measured, not assumed.

### 4.3 Two-dimensional continuity (spec §5)

For each neighbour edge e = (c₁, c₂) along u, along v, and on both diagonals:

| Metric | Definition |
| --- | --- |
| Correlation | ρ = ⟨w₁, w₂⟩ / (‖w₁‖‖w₂‖), DC removed |
| Phase-aligned correlation | ρ* = max_τ ρ(w₁, w₂ shifted by τ), with the best shift τ* (circular cross-correlation by FFT) |
| Harmonic magnitude difference | D_mag = sqrt(mean_k (L₁k − L₂k)²), with L in dB re each wave's strongest harmonic and floored at −60 dB. Only harmonics with energy in either wave count. |
| Relative harmonic phase | δ_k = wrap((φ₂k − kφ₂₁) − (φ₁k − kφ₁₁)) (the existing `relPhase` convention). Reported as the energy-weighted circular deviation over k ≤ 16, with harmonics below −40 dB skipped (thresholding as in R8 and R9). |
| Centroid | Energy-weighted, in harmonics, as in `quality.cpp`; Δcentroid |
| RMS | Δ in dB |
| Fundamental | Δa₁ in dB and wrapped Δφ₁ |
| Spectral envelope | Third-octave band energies over k; RMS dB difference |
| **Crossfade dip** | For a time-domain crossfade w(t) = (1 − t)w₁ + t·w₂, the energy is E(t) = (1 − t)²E₁ + t²E₂ + 2t(1 − t)⟨w₁, w₂⟩. The dip is min_t 10·log₁₀(E(t) / ((1 − t)E₁ + tE₂)), in closed form. It measures cancellation at the midpoint. **This metric is valid only if M2 shows the hardware crossfades in the time domain.** |
| Bilinear centre | For each 2 × 2 cell, the energy dip of the bilinear mix at (½, ½) against the corner mean. This is the diagonal check. |

**Edge distance**
- d(e) = Σ_m w_m·norm_m(metric), with documented weights and normalisation by the bank's median per metric.
- **Abrupt discontinuity:** robust z = (d(e) − median of the 8 surrounding edges)/(1.4826·MAD) > 4, **and** d(e) above an absolute floor.
- Edges on declared *stepped* boundaries are reported as intentional, not as failures. With *circular* topology the wrap edges (31 → 0) are included. With *open* topology they are not. Opposite edges are never assumed to connect.

**Diversity against coherence**
- Global diversity D = median distance over random cell pairs (fixed seeded sample).
- Coherence ratio R = median neighbour distance / D.
- A good XY bank has a high D and a low R. The two are reported separately and never combined into one score.
- The existing per-table near-duplicate rule still runs between whole tables (files). Adjacent files that are coherent neighbours are expected to fall below the duplicate threshold, so in XY mode the rule is relaxed for adjacent files only and kept for non-adjacent ones. **This is a deviation from Phase 1 behaviour and needs approval.**

### 4.4 Harmonic Ladder (spec §6)

**Rendering**
- Rung m is the source spectrum S (a_k, φ_k) moved to harmonic m·k. The period becomes 256/m samples (an integer cycle relationship).
- **Bandwidth after multiplication:** a source harmonic k survives only if m·k ≤ K_max, so k ≤ ⌊K_max/m⌋.

| m | 1 | 2 | 3 | 4 | 5 | 6 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Source harmonics kept (K_max = 127) | 127 | 63 | 42 | 31 | 25 | 21 | 15 |

- The table bandwidth from §4.5 applies **after** multiplication: harmonic mk gets gain `bandwidthGain(mk, K)`.
- Harmonics are never folded or wrapped.

**Warnings**
1. Energy loss: when the source energy above ⌊K/m⌋ is more than 1 dB (default) of the total.
2. Register: for a target highest note f_top, alias-free playback needs m·k·f_top < f_s/2. Both the f_s assumption (48 kHz now, 96 kHz after M4) and the note are shown.
3. Representation: when ⌊K/m⌋ < 4, the rung is a near-sine and can't carry the timbre.

**Pitch**
- The rung's spectrum has energy only at multiples of m, so its period, and the expected perceived pitch, is m·f₀. This is checked automatically: the harmonic GCD estimator (§4.8) must return m.
- The fundamental-dominance requirements (`fundamentalFloor`, fundamental checks) are disabled for m > 1. Instead, "energy at multiples of m" must be at least 99%.

**Crossfades between rungs**
- If M2 confirms a time-domain crossfade, a position between rungs sounds both pitches at once. The rungs' **absolute-harmonic phases are therefore shared**: harmonic h has the same phase φ(h) in every rung that contains it.
- Harmonics common to two rungs (for example multiples of 6 in rungs 2 and 3) then add rather than cancel. The crossfade-dip metric (§4.3) must be ≤ 1 dB between rungs.
- Per-rung loudness is matched (RMS or fundamental-of-rung).

**Layouts**
- Ladder: 1, 2, 3, 4, 5, 6, 8.
- Octaves: 1, 2, 4, 8.
- Fifths: rungs a 3:2 apart (2, 3, 6). A 3:2 fifth above the root itself isn't possible, because a 256-sample table must repeat a whole number of times. Only integer multipliers are offered, and the UI explains why.
- Harmonic series: 1…n.
- Custom: integers ≤ 16.

**Placement on 32 positions**
- Seven rungs on 32 positions means plateaus of 4–5 identical waves with crossfade regions between them, or one wave per rung position with interpolated waves between them.
- The choice depends on M2 and M3 (stepping or crossfade). Both are implemented, and the default follows the measurement.

**Sub interaction (derived, to be measured)**
- The sub's square, sine or triangle sits one octave below the **oscillator** pitch f₀ (manual), not below the perceived m·f₀. On rung m the interval between sub and perceived pitch is therefore 2m:1. For m = 3 that is 6:1 (two octaves and a fifth).
- The UI shows this interval per rung.
- The −1 and −2 octave copies of the wave keep the m structure, so they sit at m·f₀/2 and m·f₀/4.
- Both are hypotheses until M6.

### 4.5 Anti-harshness controls (spec §8)

All gains apply to a_k before rendering. Each control is independent and has a closed form.

| Control | Formula |
| --- | --- |
| Roll-off | g_k = 1 for k ≤ k_c; (k/k_c)^{−β} above |
| Tilt | g_k = 10^{s·log₂(k)/20} (s in dB/oct) |
| Taper | Raised cosine from k_a to k_b, generalising the existing `bandwidthGain` |
| Register bandwidth | K = min(127, ⌊(f_s/2)/f_top⌋), with f_s from the hardware profile |
| Saturation | tanh(g·x)/tanh(g) rendered at 16× and band-limited (§4.2); g from 1 to 8 |
| Smoothing | Gaussian smoothing of L_k (dB) across k, width σ_k. An optional "preserve peaks" mode keeps local maxima above 6 dB. |
| Odd/even balance | Gains (1 + b)^{½} on odd and (1 − b)^{½} on even harmonics, k ≥ 2, b ∈ [−1, 1] (closes the §18 gap) |
| Fundamental stability | The existing `fundamentalFloor` and NORM_FUNDAMENTAL |

**Analysis descriptors** (R34 definitions where they exist). They are reported and never combined into a "harshness" score.
- High-frequency energy ratio: E(k·f₀ > 4 kHz)/E at a stated note.
- Harmonic concentration: normalised spectral entropy H = −Σ p_k log p_k / log K.
- Odd/even dB: the existing feature.
- Crest factor: peak/RMS in dB.
- Centroid: in harmonics and in Hz at a stated note.
- A roughness estimate (R36) is a candidate for later and is not proposed for Milestone 1.

**Profiles** (provisional)

| Profile | Tilt (dB/oct) | k_c | β | K | Saturation g | Smoothing σ |
| --- | --- | --- | --- | --- | --- | --- |
| Deep | −6 | 6 | 2.0 | 32 | 1 | 2 |
| Dark Analogue | −4.5 | 10 | 1.5 | 48 | 2 | 1.5 |
| Warm | −3 | 16 | 1.2 | 64 | 1.5 | 1 |
| Balanced | −1.5 | 24 | 1.0 | 96 | 1 | 0.5 |
| Bright | 0 | 48 | 0.5 | 127 | 1 | 0 |
| Aggressive | +1 | 64 | 0.3 | 127 | 4 | 0 |
| Experimental | off | off | off | 127 | any | off |

Metallic and digital recipes (Bell, Sync, Vintage) bypass the tilt and smoothing defaults unless the user selects a profile, which preserves intentional character.

### 4.6 Target Timbre Mode profiles (spec §7): hypotheses, not claims

| Target | Proposed source constraint | Reason (label) |
| --- | --- | --- |
| General Purpose | None (Phase 1 defaults) | — |
| Fold | K ≤ 16, crest factor ≥ 6 dB, high RMS | Folding generates harmonics from amplitude [LIT R25]; a simple source leaves headroom [OURS] |
| FM | K ≤ 8 (sine-like) | PM/FM sidebands grow with index and modulator content [LIT R31]; the hardware modulates with the same wave [HW] |
| Sync | Salient features mid-cycle | The window attenuates the cycle edges [HW: "Hanning window"]; our reading of what that means is [HW?] |
| Bend | Smooth waves with distinct features | The compression is undocumented [HW?] |
| Unison | Strong fundamental, moderate density | Detuned copies beat; dense spectra smear [OURS] |
| Noise | Smooth, low-K waves | Phase noise is more audible on simple waves [OURS] |
| Fidelity (LoFi), not a timbre mode | Higher-level, less fine detail | Resolution reduction [HW]; what survives is [HW?] |
| Sub Friendly | Fundamental share ≥ 50%, φ₁ aligned at 0 | The sub copies are −1/−2 octaves [HW]; whether they align in phase is [HW?] |
| Experimental | None | — |

The UI states that these are untested starting points. No improvement is claimed until the §8.6 listening and M5 measurement results support it.

### 4.7 Bank sorting (spec §9)

Sorting permutes **whole files** along the file axis. That is the only reordering that keeps every table's content unchanged. Reversing a file's wave order, or moving waves between files, changes table content, so each is a separate opt-in that the UI labels as processing.

**Steps**
1. **Distance matrix** between files: D(p, q) = mean_j d(w_p[j], w_q[j]), using §4.3's edge distance (the cost of placing p next to q). If wave reversal is allowed, a reversed state is also evaluated, giving 64 states.
2. **Ordering** is an open Hamiltonian path (seriation, R41). Exact Held–Karp needs 2³² states, so instead:
   - start from each of the 32 files and build a nearest-neighbour path;
   - improve each with 2-opt (R39) and Or-opt moves, to convergence;
   - keep the best.
   - Cost is O(32 · 32² · iterations), well under 100 ms.
   - Deterministic: fixed visiting order, ties broken by the lower index, no RNG.
3. **Locks** are fixed positions. Locked files split the path into segments, and each segment is solved with fixed endpoints.
4. **Pack-wide option** (moving tables between banks):
   - average-linkage hierarchical clustering into 4 groups of 32 (deterministic, with balanced size constraints);
   - then sort each bank.
   - Off by default.
5. **Map display:** classical MDS (R42) to 2D for the before/after scatter. Eigenvector signs are fixed so the first non-zero component is positive. SOM (R43) is rejected as the default: it is iterative and depends on initialisation.
6. **Report and undo:** before/after neighbour distances, the coherence ratio R, and the abrupt-edge count. The change is applied through `Transaction`, so undo is the existing mechanism.

### 4.8 Sweet Spot Finder maps (spec §11)

Each map is a 32 × 32 field with its value per cell:

| Map | Value |
| --- | --- |
| Fundamental | a₁ share of energy |
| Brightness | Centroid (harmonics and Hz) |
| Complexity | Spectral entropy |
| RMS | RMS in dB |
| Continuity | Max of the cell's four edge distances |
| HF energy | §4.5 HF ratio |
| Similarity | Mean correlation to the 4 neighbours |
| **Harmonic pitch stability** | m̂ = the largest m ≤ 16 with ≥ 99% of energy at multiples of m (harmonic GCD). Stability is the fraction of neighbours with the same m̂. |

- **Smooth regions:** connected components with all edges below the 25th percentile.
- **Abrupt transitions:** the §4.3 rule.
- **Selections** become an immutable snapshot (existing system) and can seed new generation.
- No composite "quality" score is shown as a musical judgement.

### 4.9 CV simulation (spec §10)

Modulators run per audio block, deterministic per seed:
- sine, triangle and saw;
- sample & hold;
- random walk (bounded, reflecting);
- AD envelope (with the module's Decay-style curve **labelled generic**);
- circle (x = c_x + r·cos ωt, y = c_y + r·sin ωt).

Rate, depth and offset are independent per axis.

**Position from voltage:**
- **until M1:** linear, −5…+5 V → 0…31, knob + CV summed and clamped;
- **after M1:** the measured curve.

**Interpolation model** (selectable, always labelled in the UI):
- **Approximation – bilinear crossfade** (default until M2);
- **Approximation – stepped**;
- **Measured model** (after M2 and M3).

The UI never says "Osiris emulation". It says "software preview (approximation)" until hardware comparison (§8.5) passes.

### 4.10 Anchors and Pull from Editor (spec §12)

Anchors are protected cells A = {(i, j) → snapshot wave}. Sources can be a single wave, a range, keyframes, a whole table (placed along a row or column), several sources, a genetic result or a hybrid.

**Filling the landscape**
- **Laplace interpolation:** solve the discrete Laplace equation on the 32 × 32 grid, with anchors as fixed (Dirichlet) values.
  - The field is per-harmonic log-magnitude and per-harmonic relative phase δ_k (unwrapped by the D1 rule).
  - Open edges use natural (Neumann) conditions; circular axes are periodic.
  - The result is unique and smooth. By the maximum principle no magnitude overshoots its anchors.
  - Solved by conjugate gradient to a fixed tolerance with a fixed iteration order, so it is deterministic.
- **Evolution:** w = interp + σ·(1 − e^{−d²/r²})·mutation, where d is the distance to the nearest anchor. The mutation is exactly zero at anchors.
- **Exactness:** anchor cells are written from the snapshot's PCM and verified by `pcmHash` after export. This is the Phase 1 exact-source rule.

### 4.11 Reference WavPak analysis (spec §13)

- The tool reads a WavPak folder the user owns and computes **statistics only**: per-axis metric progressions, distributions, and ladder detection with m̂.
- Results are saved as a JSON profile containing **no sample data**.
- Generation from such a profile checks every output wave against the reference with the existing exact and near-duplicate comparator, and refuses near-copies.
- The tool is never pointed at bundled third-party content in tests. Fixtures use our own synthetic packs.

---

## 5. Proposed UI

An **OSIRIS INTELLIGENCE** tab in the Generate WavPak window. It is off by default, and the Phase 1 workflow is unchanged.

The existing design language applies: large high-contrast text, and the layout audit's text-fit checks at 1024 × 768 and at MacBook sizes.

```
┌ Generate WavPak ────────────────────────────────────────────────────────┐
│ [Standard]  [OSIRIS INTELLIGENCE]                                       │
├──────────────────────┬──────────────────────────────────────────────────┤
│ XY Designer          │  32 × 32 bank map (bank A ▾)   map: [Brightness▾]│
│  Preset [FM Matrix ▾]│  ┌──────────────────────────────┐   legend       │
│  File axis  ▸ params │  │ heatmap; drag = audition XY  │   ■ low ■ high │
│  Wave axis  ▸ params │  │ anchors ◆  locks 🔒  edges ⚠ │                │
│  Topology [open ▾]   │  └──────────────────────────────┘                │
│ Target Timbre Mode   │  Preview: software approximation (bilinear)  ⓘ   │
│ Harmonic Ladder      │  X ▸ LFO sine 0.3 Hz depth 40%  Y ▸ S&H …        │
│ Spectral Character   │  Pitch [A1] [Play] [Source/Output]               │
│ Sweet Spot Finder    │  Continuity: R = 0.21  diversity D = 0.64        │
│ Bank Sorting         │  Warnings (3): rung m=8 loses 2.1 dB above H15 … │
│ Hardware Profile     │                                                  │
└──────────────────────┴──────────────────────────────────────────────────┘
```

- Axis labels read **"File axis (X?)" / "Wave axis (Y?)"** until M1 confirms the orientation. After that they read "X (files)" and so on, and the export mapping is set from the hardware profile.
- **Hardware Profile** holds the measured facts: orientation, the position-from-voltage curve, the interpolation model, the f_s assumption and the firmware version tested. It is a versioned file, so a later firmware can have its own.
- Every metric has a tooltip with its formula and its label ([HW?], provisional and so on).

---

## 6. Engineering risks

| Risk | Effect | Mitigation |
| --- | --- | --- |
| X/Y orientation unknown | Banks exported transposed; ladder on the wrong knob | Export mapping is a hardware-profile setting; measure M1 before any XY export ships |
| Interpolation unknown | Continuity metrics and preview could be wrong for the hardware | Crossfade-specific metrics are flagged; measure M2 and M3; label the preview an approximation |
| Ladder crossfades make chords | Users expect glides | Explain this in the UI; plateau layout; the phase-sharing rule |
| Relaxed duplicate rule for adjacent files | A deviation from Phase 1 | Seek approval (§4.3); adjacent files only |
| 48 kHz assumption against the 96 kHz engine | Bandwidth too conservative (duller) | Hardware-profile f_s after M4 |
| Hardware Fold, FM and Sync add their own aliasing | Our band-limiting can't control it | Target profiles reduce the source's content; measure M5; no claims |
| Compute cost (1024 waves; 16× nonlinear render; Laplace solve) | UI stalls | Background job model as in Phase 1; measured budget (§10) |
| Cross-platform determinism | Fixtures differ between Mac and Linux | `DSP_FLAGS` strict; no FMA contraction in new DSP; fixtures compared across platforms |
| Third-party content | Licence breach | Statistics-only profiles; near-copy refusal; no third-party audio in the repo |
| Over-claiming | Misleading users | [HW?] labels in the UI; no composite "quality" score |
| Phase 1 regressions | Broken acceptance evidence | Phase 2 code in new files; recipe generation untouched; all Phase 1 tests and fixtures stay in CI |
| Hardware access | Measurements blocked | §7 needs only an interface and a voltage source; the product owner records, and we analyse |

---

## 7. Hardware measurements required

**Setup**
- An audio interface at 96 kHz/24-bit or better, recording the Osiris main output, and the sub output separately where needed.
- A known voltage source: a precision CV module, MIDI-to-CV or a DC-coupled interface, checked with a multimeter. A second recorded channel logs the CV where possible.
- Osiris settings:
  - Timbre Amount 0;
  - Fidelity at maximum (clean);
  - sub mix 0 unless the test needs it;
  - VCA open and Decay off, or held;
  - V/Oct set so f₀ = 110.0 Hz, checked by a tuner.
- Record the firmware version.

**Diagnostic WavPak (our own content)**

| Bank | Content |
| --- | --- |
| A, orientation | Each wave has its **fundamental at 0 dB**, a **file marker** partial at harmonic 2 + i (harmonics 2–33) and a **wave marker** partial at harmonic 40 + j (harmonics 40–71), both at −12 dB. The FFT of the recording reads the file and wave index directly. At an in-between position, the relative levels of the two neighbouring markers give the crossfade law. |
| B, interpolation | Pairs with identical magnitudes and phase offsets of 0, π/2 and π (crossfade dip); single-harmonic waves at k = 100 and 127 (in-cycle interpolation and images); sine/silence boundaries |
| C, ladder and bandwidth | Ladders (1…8) using shared absolute phases and, as a control, independent phases; the same timbre at K = 16, 32, 64, 127 |
| D, mode-ready | Fold-ready, FM-ready and sub-friendly waves alongside their Phase 1 "general" equivalents; vintage and clean pairs |

**Measurements**

| ID | Measurement | Procedure | Determines |
| --- | --- | --- | --- |
| M1 | Orientation and position law | Bank A. Step the X CV from −5 to +5 V in 0.1 V steps (Y fixed), 2 s each, then the same for Y. Repeat at three knob positions. Sweep a little past the ends. | Which knob selects files; the voltage → index curve; knob + CV summing; clamping or wrapping |
| M2 | Crossfade law | Bank A, the in-between steps (0.01 V near a boundary): marker-pair levels against position | Linear, equal-power or stepped, per axis |
| M3 | Time-domain or spectral | Bank B phase pairs: the level dip at the midpoint against the predicted §4.3 dip | Whether crossfade metrics apply |
| M4 | Rate and in-cycle interpolation | Bank B k = 100 and 127 waves at f₀ = 110, 440, 880 and 1760 Hz; alias and image components | Effective f_s; interpolation order; f_s for register bandwidth |
| M5 | Timbre modes | A sine and Bank D waves, each mode at amounts 0, 25, 50, 75 and 100%; FM x…8 swept by CV | Per-mode transfer; whether the profiles help (with §8.6) |
| M6 | Sub | Bank C ladders with the sub at each wave setting, sub out recorded alone | Sub frequency against m; whether copies follow X/Y |
| M7 | Fidelity | A sine and Bank C at Fidelity 0, 25, 50, 75 and 100% | Bit depth and rate behaviour |
| M8 | Modulation speed | An LFO on X at 0.1, 1, 10 and 100 Hz | Any smoothing or slew on position |
| M9 | Sync and quantiser | Trigger X/Y sync; quantiser sweep | Reset behaviour; quantiser scale |

**Analysis**
- A Python script (`tools/hardware/analyse.py`, after approval) reads the WAV and the step log CSV.
- It outputs per-step marker amplitudes, the fitted laws and plots, in a repo-friendly format.
- No hardware audio of third-party content is ever stored.

---

## 8. Independent test methodology

1. **Closed-form unit tests.** Each metric is checked against analytic cases: the crossfade dip of a sine against an inverted sine is −∞, capped at −120 dB; the GCD estimator on a pure rung m returns m; Laplace interpolation reproduces a linear field exactly; each anti-harshness gain matches its formula.
2. **Fixtures**, in the Phase 1 pattern: machine-readable WAV + JSON, a manifest with SHA-256, and an independent Python validator. They cover the spec's §15 list (2D continuity, axis mapping, ladder accuracy, bandwidth compliance, phase stability, RMS continuity, sorting, anchor preservation, determinism, export integrity, hardware comparison). Each has **negative controls**:
   - a bank with one deliberately discontinuous row, which must be flagged;
   - a ladder with an aliased rung, which must warn;
   - a modified anchor, which must fail;
   - a seed change, which must alter the output;
   - a corrupted export copy, which must be rejected.
   They are kept in this repository and **not added to DSP-Lab without authorisation**.
3. **Determinism:** the same seed and configuration give bit-identical PCM on Mac and Linux (stable fixtures within 1 step, as in Phase 1). Sorting output is identical on repeated runs.
4. **Audio path:** the landscape preview is tested through the real callback capture (as in OS-022), including a silent negative control and a positional check: the marker FFT on the captured output must match the commanded X/Y position.
5. **Hardware comparison:** for each M1–M8 step, render the same position with the software model and compare against the recording. Measures: marker-level error in dB, spectral distance, pitch error in cents. Deviations are documented, and the model is labelled "measured" only within the stated tolerances.
6. **Listening:** a blind MUSHRA-style test (R44) of profile against general on hardware recordings, with the product owner and, ideally, other listeners. Target profiles (§4.6) and anti-harshness claims are accepted only on a significant preference.
7. **Phase 1 regression:** every existing test, fixture and GUI script runs unchanged in CI on every Phase 2 commit.

---

## 9. Implementation milestones (after Phase 1 approval)

| # | Milestone | Content | Needs |
| --- | --- | --- | --- |
| P2-0 | Diagnostic WavPak + analysis script | §7 banks A–D generator; `analyse.py`; recording guide | Your approval (this is test tooling and could precede Phase 1 approval if you wish) |
| P2-1 | Landscape model and analysis (read-only) | 2D metrics, maps and reports on existing banks; no generation | P2-0 |
| P2-2 | Bank map and preview | 32 × 32 map, audition, CV simulation, approximation labels | P2-1; M1 for the labels |
| P2-3 | XY generation | Parametric renderer, axis assignments, presets, anti-harshness controls and profiles | P2-1 |
| P2-4 | Harmonic Ladder | Rungs, warnings, phase sharing, layouts | P2-3; M2/M3 for the default layout |
| P2-5 | Anchors and Pull from Editor | Laplace fill, evolution, exact-source verification | P2-3 |
| P2-6 | Bank sorting | Seriation, locks, pack clustering, report, undo | P2-1 |
| P2-7 | Hardware round 2 | Target profiles, reference analysis, measured preview model, hardware comparison | Measurements M1–M9 |
| P2-8 | Fixtures and handover | §8 package, documentation, evidence | All |

---

## 10. Acceptance criteria (proposed)

1. All Phase 1 tests, fixtures and GUI scripts pass unchanged; Phase 1 seeds reproduce bit for bit.
2. M1–M4 are measured and recorded in a versioned hardware profile before any XY export is offered as hardware-mapped.
3. Every metric matches its closed-form test to 1e-6 (relative) or within the stated tolerance.
4. XY banks: no unintended abrupt edges (§4.3 rule) in any preset at default settings over 20 seeds; intentional stepped boundaries are reported as such.
5. Ladder: m̂ = m for every rung; no harmonic above K after multiplication; ≤ 1 dB crossfade dip between rungs with shared phases; warnings fire on the negative controls.
6. Anchors: PCM-identical after export (hash), for every source type.
7. Sorting is deterministic, respects locks, never alters table content unless opted in, and is undoable. On the test banks it reduces the mean neighbour distance against the original order.
8. Preview: the captured-output position check passes; the UI says "approximation" until the hardware comparison is within tolerance.
9. Performance: a full 4-bank XY generation in ≤ 30 s on an M1-class Mac; map interaction at ≥ 30 fps; sorting ≤ 1 s per bank.
10. No [HW?] behaviour is described as fact in the UI or documentation.
11. Final acceptance stays with the independent engineering reviewer and the product owner, after a real-MacBook pass and a hardware listening pass.

## Decisions needed

1. Whether P2-0 (diagnostic WavPak and analysis script, test tooling only) may be built before Phase 1 approval, so the measurements can start early.
2. Whether the near-duplicate rule may be relaxed for **adjacent** files in XY mode (§4.3).
3. Whether you can run the M1–M4 measurements (interface + CV source), and which firmware version your module has.
4. The two YouTube videos couldn't be reached from here. A summary or transcript of what they show about X/Y would be added to §1.
