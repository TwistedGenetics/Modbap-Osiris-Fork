# Phase 2 algorithms (P2-1): the coherent 32 × 32 landscape

Code: `src/landscape.hpp/.cpp`. Tests: `tests/landscape_test.cpp`.

Everything in this document is **[OURS]**, a proposed engineering algorithm. Nothing here describes the Osiris module (`PROPOSAL.md` §1). The design follows `PROPOSAL.md` §4. Where the implementation deviates from the proposal, §9 says how and why, with the measurement that led to it.

## 1. Coordinates and mapping

- A landscape is 32 × 32 cells in **design coordinates** (x, y), each cell a 256-sample wave.
- `AxisMapping` places cell (x, y) on the card:
  - X selects the file and Y the wave, or the reverse;
  - optionally with the file and/or wave order reversed.
- The mapping is marked unverified until hardware measurement M1 is done (`HARDWARE_MEASUREMENT.md`).
- The physical mapping is applied only by `stage()` and `fromCard()`. Generation and analysis never depend on it.

## 2. Parameter fields

There are 17 parameters (`Param`), each with:
- a range;
- a default;
- a **neutral** value, the value at which it has no effect. Shape, FM ratio, pulse width, formant position and source preservation have none.

**Per axis**

| Topology | Position s(i), i = 0…31 |
| --- | --- |
| Open | i/31 |
| Circular | (1 − cos 2πi/32)/2 (cell 31 leads back to 0) |
| Mirrored | 1 − \|2i/31 − 1\| (both ends identical) |
| Stepped (n) | plateau ⌊i·n/32⌋/(n − 1) |

**Per assignment**
- Value: `lo + (hi − lo)·clamp(offset + range·(c(s′) − ½), 0, 1)`, where s′ = 1 − s if reversed.
- Curves c:
  - linear;
  - exponential: (e^{ks} − 1)/(e^k − 1);
  - logarithmic: its inverse;
  - S: a normalised logistic with steepness 2k;
  - steps(n).
- When several assignments drive one parameter, their deviations from the base value add, and the result is clamped to the parameter's range.

**Coherent spectral evolution** (the Mutation parameter)
- Each harmonic has a level field and a phase field.
- Each field is a sum of 2D basis products with spatial frequencies ≤ M, where M = evolution scale, 1–4.
  - Open, mirrored and stepped axes use a DCT basis, cos(πns).
  - Circular axes use a Fourier basis.
- Coefficients are uniform in [−1, 1]/(1 + n_x + n_y), seeded with `seeds::derive`, and each field is normalised to unit RMS.
- Mutation m adds 12·m·L dB and π·m·Φ radians, where L and Φ are the level and phase fields at that cell.
- The field is band-limited in space, so the difference between neighbouring cells is bounded by construction.

## 3. Spectrum of a cell

The spectrum is C_k for k = 1…127, with wave(n) = Σ|C_k| sin(2πkn/256 + arg C_k).

1. **Base spectrum**
   - With no anchors: the shape spectrum, blending adjacent shapes linearly by complex amplitude. The shapes are:
     - sine;
     - triangle (8/π²)(−1)^{(k−1)/2}/k², odd k;
     - saw (2/π)(−1)^{k+1}/k;
     - square, the 50 % pulse;
     - pulse (4/πk)·sin(πkd), cosine phase.
   - With anchors: §5.
2. **Levels**, in dB:
   - tilt s·log₂k;
   - formant peak R·exp(−(log₂(k/k_f))²/(2·0.35²)), with k_f = 2^{6F};
   - evolution, if any.
   - Then:
     - roll-off (k/k_c)^{−β} above k_c = 2^{1+6b};
     - density: a smooth mask on k ≥ 2 with seeded thresholds in [0.05, 0.95] and a smoothstep width of 0.1, so density 1 keeps everything.
3. **Movement**: a seeded phase rotation 2π·m·r_k for k ≥ 2, with r_k in [−1, 1].
4. **Harmonic ladder**: §4.
5. **Nonlinear steps**, only where phase distortion, FM index, fold or drive is above zero:
   - render one period at 4096 points;
   - read it at a warped phase, p + pd·0.9/(2π)·sin 2πp + I/(2π)·sin 2πrp, with cubic interpolation;
     - a fractional FM ratio blends the two neighbouring integer ratios;
   - normalise to peak 1;
   - fold with gain 1 + 7·fold;
   - saturate with tanh(6d·x)/tanh(6d);
   - restore the peak;
   - FFT, and keep harmonics 1…127.
   - The energy that the render puts above bin 1024 is recorded per cell as `alias`. Test results: ≤ 5.1·10⁻⁴ of the energy (Controlled Chaos) and ≤ 1.6·10⁻⁵ (Neuro Matrix).
6. **Bandwidth**: Phase 1's raised-cosine taper `gen::bandwidthGain(k, bandwidth)`, applied last. No harmonic above the bandwidth is ever stored. Test result: the largest level above harmonic 32 at bandwidth 32 is 4.5·10⁻⁸ relative.

## 4. Harmonic ladder

- Rung m moves source harmonic k to harmonic mk, keeping only mk ≤ 127.
- **Phase map shared by every rung**: harmonic h gets phase h·φ₁, where φ₁ is the source fundamental's phase.
  - Rungs therefore crossfade without cancelling a shared harmonic.
  - Neighbouring cells don't jump in phase as a harmonic appears.
- Each rung is energy-matched to the source.
- Harmonic Pitch p ∈ [0, 1] moves along the ladder, blending the two nearest rungs by complex amplitude.
- When the ladder is used anywhere in a landscape, every cell goes through it (rung ×1 at p = 0), so the phase map doesn't switch on between neighbours.
- A notice is given when the dominant rung loses more than 1 dB above harmonic ⌊bandwidth/m⌋.
- Test result: every cell of the Harmonic Ladder preset has the expected pitch multiple, 1024 of 1024. The estimator is the largest m ≤ 16 with ≥ 99 % of the energy at multiples of m.

## 5. Anchors

- An anchor is a 256-sample wave at a cell, from a Pull from Editor snapshot.
- **Weights** W_a(cell), which sum to 1:
  - **Smooth** (default): Shepard 1/d⁴, with wrapped distances on circular axes. This makes a plateau around each anchor.
  - **Laplace**: the discrete membrane solution, by SOR (ω = 1.85, fixed sweep order, to |Δ| < 10⁻¹³). Open edges use zero-gradient boundaries; circular axes are periodic. It is exact for line anchors.
- **Base spectrum at a cell**:
  - magnitude |C_k| = sqrt(Σ_a W_a·|C_{a,k}|²), i.e. power interpolation;
  - phase = arg Σ_a W_a·C_{a,k}, falling back to the most heavily weighted anchor's phase where that sum cancels (below 10⁻³ of the magnitude).
- **Processing amount**: α = (1 − e^{−d²/r²})·(1 − preservation), where d is the distance to the nearest anchor and r is the radius.
  - Every parameter that has a neutral value is moved: v_eff = neutral + α·(v − neutral).
  - At an anchor α = 0, and the cell is written from the anchor's samples **bit for bit**.
- **Level with anchors**: the anchors' level is kept. Each generated wave whose peak exceeds 0.95 is brought down to it on its own.

## 6. Levels without anchors

- Bank peak (default): one gain for the whole landscape, so designed level changes are kept.
- Wave peak: every wave to 0.95.

## 7. Continuity analysis

**Per cell**
- RMS, peak;
- fundamental share and phase;
- centroid (energy-weighted, in harmonics);
- normalised spectral entropy;
- energy share of harmonics ≥ 32;
- pitch multiple.

**Per edge** (X, Y, both diagonals; plus wrap edges on circular axes)
- Correlation, DC removed.
- Best circular-shift (aligned) correlation, via FFT.
- **Level difference**: an energy-weighted RMS of per-harmonic dB differences, relative to each wave's strongest harmonic, floored at −60 dB. Each harmonic is weighted by the larger of its two energy shares.
- **Phase deviation**: the energy-weighted RMS of the phase change relative to the fundamental, (φ_k − kφ₁), for k = 2…16, where both are within 40 dB of their strongest.
- Δ centroid, Δ RMS, Δ fundamental level and phase.
- Third-octave envelope difference.
- **Crossfade dip**: min_t 10·log₁₀ E((1−t)a + tb)/((1−t)E_a + tE_b), over 201 values of t.

**Distance** = level difference + |Δ RMS| + 10·(1 − aligned correlation).

**Abrupt edge**
- The edge's distance is above 6 and above 3·(the smaller of the two edges before and after it on the same line) + 3.
- At the end of a short line, the parallel edges are used instead.
- This flags spikes, not gradual changes in step size.
- Edge categories:
  - Edges on a stepped boundary (a stepped topology or a stepped curve) are **intentional** and never abrupt.
  - Edges between two anchors are the source's own content.
  - Edges from an anchor into the landscape are counted on their own.
  - `abruptCount` covers only edges within the generated landscape.

**Bank-level summary**
- **Diversity**: the median distance over 1500 seeded random pairs. The seed is fixed, so the same landscape always gives the same number.
- **Coherence**: the median X/Y neighbour distance divided by the diversity.

These are descriptors. They are not validated measures of how a bank sounds on the module (M4-1 still applies).

## 8. Determinism and platforms

- Everything is double precision, built strict with `-ffp-contract=off` (new files only; Phase 1's flags are unchanged).
- The seeds are derived with `seeds::derive`, with no clock or entropy, apart from the UI's New Seed button.
- Same seed and profile: bit-identical (tested).
- macOS arm64 against Linux x86-64: CI compares the exported PCM of the 14 preset landscapes; the target is ≤ 1 PCM step, the Phase 1 rule.
- Profile text round-trips bit for bit, including anchors (their float bit patterns in hex, checked against their fingerprints).

## 9. Deviations from the proposal (and why)

| Proposal | Implemented | Evidence |
| --- | --- | --- |
| Laplace fill (§4.10) | Smooth (1/d⁴ Shepard) is the default; Laplace stays as an option | Laplace with point anchors makes a cusp. Each anchor's neighbours measured 6–8 distance units from it, against about 1 elsewhere, and were flagged abrupt. With 1/d², sparse ROM-bank anchors gave 3 abrupt diagonals; with 1/d⁴, none. |
| Log-magnitude interpolation | Power interpolation | With a row of 32 different anchors (the editor's ROM A table), the log-magnitude mean kept only what every anchor shared. In the GUI run, cell (21, 26) played at −67.8 dBFS against −21.7 dBFS at an anchor, about 46 dB down. With power interpolation, energy stays between the anchors' (unit test: within the clip guard's reduction). |
| One bank gain (clip guard) | A per-wave guard when anchors are present | A single gain dropped every generated wave about 7.5 dB below the anchors next to it (RMS 0.227 against 0.536 in the same ROM A case). |
| Ladder phase from the source at the output harmonic | Shared map h·φ₁ | The source's phase at a harmonic flips when that harmonic's amplitude passes through zero (a sine-to-triangle blend). This gave a −46 dB crossfade dip between neighbouring cells; with the shared map the dip is −4.4 dB. |
| Abrupt rule: global median + 6 MAD | Local spike rule (§7) | Gradual changes in step size (dark to bright) were flagged as abrupt. The local rule finds the noise-row negative control (64 edges at the row, none elsewhere) and flags nothing in any preset. |

---

# Engineering response 09: P2-1a to P2-1e and P2-2

## 10. P2-1a: source transition zones

Code: `generate()` in `landscape.cpp`. Options: `Profile::transition`. Everything here is **[OURS]**.

**Modes and widths**

| Mode | Zone width |
| --- | --- |
| Original | No zone. Bit-identical to P2-1. |
| Soft | 2 cells per axis |
| Medium | 4 cells per axis |
| Deep | 8 cells per axis |
| Custom | `radiusX`, `radiusY` |
| Adaptive | Per anchor and per axis: w = clamp(2 + D/6, 2, `adaptiveMax`) |

- **Adaptive's D** is the mean, over the anchor's non-anchor neighbours on that axis, of: edge distance (§7) + |Δ centroid| + ½·|Δ fundamental dB| + 2·phase deviation. It is measured between the anchor and the P2-1 field (§5) rendered at that neighbour. So it combines:
  - spectral distance;
  - relative harmonic phase;
  - fundamental amplitude;
  - RMS;
  - waveform correlation;
  - centroid;
  - harmonic energy distribution.
- **Directional**: an axis whose neighbours are all anchors gets no zone. A table placed along a row passes its character across the row, not along it.
- Anchors that touch (a row or a column) share the widest width of the group, so the character is passed on evenly.
- **Influence** of anchor a at a cell: u = sqrt((dx/w_x)² + (dy/w_y)²), with wrapped distances on circular axes. Then s_a = curve(u):
  - raised cosine ½(1 + cos πu);
  - smoothstep 1 − u²(3 − 2u);
  - linear 1 − u;
  - Gaussian e^{−4.5u²}.
  - All are zero for u ≥ 1, except the Gaussian, which is cut below 10⁻³.
- The cell follows the source with the largest s_a. Its influence is s = amount · s_a.
- **Mixing** the field spectrum F with the source spectrum G (both harmonics 1–127):
  - **Harmonic energy**: |B_k|² = (1 − s)|F_k|² + s|G_k|².
  - **Phase-coherent**: d₁ = wrap(arg G₁ − arg F₁). Both sides are moved to a common alignment: F_k·e^{iks d₁} and G_k·e^{−ik(1−s) d₁}. Their fundamentals then coincide, shared harmonics add instead of cancelling, and at s = 0 F is unchanged.
  - The phase is that of the mix. Only where the mix cancels exactly is the more reliable (more heavily weighted) side's phase used. An earlier version switched below 30 % of the magnitude; that switch made neighbouring cells jump and was flagged abrupt.
  - **Preserve fundamental**: harmonic 1 uses √s, so it follows the source further out.
  - **Protect source gain**: the cell's energy is set to exp((1 − s)·ln E_F + s·ln E_G), i.e. the level moves in dB.
- **Processing** (the parameter field's amount α, §5) and everything after it (ladder, nonlinear steps, bandwidth) are unchanged. Intentional steps and harmonic-ladder rungs are therefore never smoothed. Test: same intentional-edge count and identical pitch multiples in every cell, Deep against Original.
- **Silent sources** (no energy) keep their place but have no zone and no weight in the field. A notice says so. In Original mode they still weigh in the field, as in P2-1.
- **Conflicts**: two non-silent sources whose zones overlap (ellipse test on the summed widths) with a distance above 20 are reported (up to 3 by position, then a count). Neither is changed; each cell follows the nearer source.

**ROM A fixture** (`p2-1a-rom-a-row.tsv`): the editor's 32 waves along row Y = 1, Analogue Morph, seed `0123456789ABCDEF`.

| Mode | Abrupt within | Abrupt out of the anchors | Max neighbour distance | Max RMS step (dB) | Worst crossfade dip (dB) | Diversity | ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Original | 0 | **92** | 54.2 | 8.83 | −2.6 | 4.10 | 89 |
| Soft | 7 | 52 | 57.3 | 8.83 | −17.4 | 4.10 | 94 |
| Medium | 3 | 35 | 60.5 | 8.60 | −15.0 | 4.10 | 111 |
| Deep | 0 | **7** | 61.9 | 7.56 | −19.2 | 4.44 | 124 |
| Adaptive | 0 | **7** | 61.9 | 7.56 | −19.2 | 4.44 | 98 |

What the table shows:
- Every mode keeps the sources bit for bit.
- Cells outside the zones are bit-identical to Original: 768 of 768 with Deep, so the axes' parameter progression is untouched.
- Diversity doesn't fall. It rises from 4.10 to 4.44, so the improvement isn't bought by flattening the landscape.

**What smoothing does not fix (limitations)**
- The ROM A waves differ a lot from each other, with distances up to 76 between neighbouring anchors.
- Inside a zone, each column inherits its own source, so the row's own differences reappear, fading, in the rows next to it. This explains the larger maximum distance and the deeper worst dip, both on X edges inside the zones; the step *across* the row is what improves.
- Soft and Medium squeeze a large mismatch into 2–4 cells, so some steps stay abrupt.
- Maximum fundamental step (60 dB in every mode) is saturated by source waves without a fundamental (M6-2). The median would be a better statistic; it is listed for the next report.

**Cost**: one extra field render per anchor neighbour (Adaptive) and the per-cell mixing, about +10–35 ms per landscape. The comparison (Original) result shown in the window costs one more generation.

## 11. P2-1b: limits of the P2-1 interpolation, and the clip guard

**Shepard 1/d⁴**
- Cost: O(cells × anchors).
- Weak spots:
  - far from every anchor, it tends towards an average of all anchors;
  - with many dissimilar anchors close together, the plateaus are narrow and the transitions between them steep.
- It has no notion of lines (that's what Laplace and the P2-1a zones are for).

**Laplace**
- Cost: one SOR solve per anchor (fixed sweep order, tolerance 10⁻¹³, up to 20,000 sweeps). That is about 0.6 s for a 32-anchor row on the CI machine.
- It makes cusps at isolated points.

**Power interpolation**
- It keeps energy.
- It can't create a harmonic no anchor has.
- Phase comes from the complex mix, so where anchors have opposite phases the result is set by the stronger weight. This is a judgement, not an average.

**The local abrupt rule** (§7)
- Weakness: a uniformly rough line (every edge large) is never flagged, because every edge is compared with its neighbours. This is why the steps between ROM A anchors are not "abrupt" though they are large.
- `betweenAnchors` and `atAnchor` report them separately.

**Per-wave clip guard**: gain steps were measured between neighbouring cells, on the ROM A row in Original mode.
- **Up to 2.45 dB** per wave: an unwanted spatial gain discontinuity.
- Now a **lower envelope**: G(c) = min over clipping cells h of (g_h + slope · |c − h|), capped at 0 dB, with a default slope of 0.5 dB per cell.
  - It is never above the per-wave gain, so it never clips.
  - It changes by at most slope · distance between cells: measured 0.50 dB.
  - Cost: O(cells × clipping cells).
  - Profiles saved before this load with slope 0 (per wave), so P2-1 projects reproduce exactly.

## 12. P2-1c: landscape diagnostics

`diagnose()` reports the following. None of them rejects anything; Phase 1's independent-table diversity thresholds are not applied to landscapes.
- Exact duplicate files (lines along the file axis).
- Repeated rows and columns.
- Static regions: connected cells joined by identical neighbours.
- Cells in intentional plateaus.
- Local continuity and overall diversity.

An identical pair is **intentional** when the axis explains it:
- a mirrored axis (positions equal); or
- no parameter on that axis changes between the two lines (a stepped topology, stepped curves, or an unused axis).

Tests:
- Analogue Morph: no findings.
- Mirrored X: 16 repeated files, all counted as intentional.
- Stepped X: plateaus, not static cells.
- Negative controls: a copied file, and a 6 × 6 identical block, are found (1 duplicate file, 1 repeated column, a 36-cell static region).

## 13. P2-1d: genetic mutation in the landscape

| | Spectral evolution (parameter `mutation`) | Genetic mutation (parameter `genetic`) |
| --- | --- | --- |
| What | Seeded band-limited spatial noise on each harmonic's level and phase | Phase 1's `evo::mutate` |
| Operations | Level, phase | Harmonic amplitude, relative phase, spectral envelope, tilt, add/remove, formants, nonlinear; movement, preservation, protected fundamental and harmonics |
| Where | Every cell | Each column is one evo table along Y, with the same seed and settings for every column; the operation strengths are scaled by the column's mean Genetic value |
| Smooth because | Low spatial frequencies only | The engine's own trajectories along Y; strengths smooth across X |
| Anchors | Processed less near them (α) | Protected waves: copied exactly |

How it runs:
- It runs after the field and the cell rendering, before the level stage.
- Columns whose strength is 0 are untouched. Test: column X = 1 is bit-identical with and without a 0→1 Genetic ramp on X.
- Deterministic, with no abrupt edges in the test.
- Limitation: the trajectory always runs along Y (columns). Mutating along X would need the same per-row treatment; it is not offered yet.

## 14. P2-1e: the harmonic ladder's −4.43 / −4.52 dB

**Where the dips are**
- The worst non-intentional crossfade dips of the Harmonic Ladder preset are on **X and diagonal edges at rung ×8**. The Y edges are 0.00 dB.
- Along X the shape changes (sine to square), which turns the fundamental's phase φ₁ from 0 to π/2.
- The shared phase map gives harmonic h the phase h·φ₁, so at rung ×8 every harmonic turns at least 8 times as fast as the fundamental. Neighbouring X cells are then less correlated, which a time-domain crossfade would hear as a dip.
- This is the expected cost of a phase map that never cancels between rungs (§4). It is not a level change in any wave: rung energies are matched.
- Controlled Chaos's −4.52 dB comes from its fold and mutation, not from the ladder.

**Blending inside a cell** (continuous Harmonic Pitch, X = 21, level along Y)

| Blend | Lowest level between rungs | Largest step between neighbours |
| --- | --- | --- |
| Linear (default; presets unchanged) | −2.86 dB | 1.49 dB |
| Equal power | 0.00 dB | 1.04 dB |
| Energy compensated | 0.00 dB | **0.00 dB** |

- Mixing two rungs with mostly different harmonics loses up to 3 dB with a linear blend, which is expected for uncorrelated content.
- Energy-compensated keeps the level exactly.
- None of these is a model of the module: how the Osiris crossfades is unmeasured (M2, M3).

## 15. P2-2: intelligent bank sorting

Code: `src/banksort.*`. Sorting moves whole `CardSlot`s; nothing else is touched.

**Modes**

| Mode | Order |
| --- | --- |
| Spectral similarity | Seriation on average-spectrum distance (energy-weighted dB difference + level difference) |
| Smooth XY transitions | Seriation on wave-by-wave distance: the transition a crossfade between files makes, averaged over the 32 waves |
| Brightness | Centroid |
| Fundamental energy | Fundamental share, high first |
| Harmonic complexity | Entropy |
| RMS | Level |
| Warm to bright | Centroid + 20 × HF share |
| Harmonic pitch | Pitch multiple, then centroid |
| User priorities | A weighted sum of z-scored features |

Any mode can be descending.

**Seriation**
- For each starting table, a nearest-neighbour fill of the movable slots in slot order, taking fixed tables into account.
- Then pairwise swaps and reversals of fully movable runs, until nothing improves (at most 200 passes).
- Deterministic: fixed visiting order, strict improvement only.
- If no order improves on the bank's own, it is left unchanged.

**Fixed slots**
- Locked slots;
- slots holding OSIRIS INTELLIGENCE anchor waves (unless turned off);
- empty slots (they stay empty, so bank boundaries and filled positions don't change).

**Coherent landscapes**
- A bank counts as coherent when either:
  - at least half its tables carry `xy=` provenance; or
  - its neighbour distance is below 0.35 × the mean distance between random pairs.
- Such a bank is refused unless the user allows it explicitly.
- When allowed, seriation never makes it worse, and a feature order that makes neighbours less alike is reported as degrading the structure.
- Independent tables and landscapes differ in kind: a landscape's file order *is* its X (or Y) axis.

**Records**
- The window moves each table's Phase 1 record and regeneration count with it, so a sorted Phase 1 table still reproduces.
- Each sort is recorded in the intelligence session as the permutation.
- Undo and Redo go through the transaction.

**Tests** (`sorting_test`, 35 checks)

| Test | Result |
| --- | --- |
| A shuffled 32-table bank with 3 locked slots and an empty one, smooth XY | Neighbour distance 8.34 → 1.46 (the unshuffled bank: 0.72) |
| Every table kept | Multiset of PCM hashes, names and provenance unchanged |
| Locked and empty slots | In place |
| Determinism | Same order on a second run |
| Undo, redo, undo | Exact |
| Sorting a sorted bank | Changes nothing |
| Feature modes | Monotone in their keys |
| Coherent landscape | Refused, or warned about when allowed |
| Harmonic pitch on shuffled ladder rows | ×1 first, ×8 last, rising throughout |

Negative controls:
- a duplicated table is caught by the exactness check;
- an anchor slot stays put;
- a noise bank gives only a negligible "improvement" (17.25 → 17.05), with the caution that the number is not a listening judgement.

---

# Remaining milestones: P2-3 to P2-7

## 16. P2-3: spectral character and anti-harshness

All controls are independent. They act on C_k after the nonlinear steps and before the bandwidth taper, and only when set, so existing profiles and presets are unchanged (same hashes).

| Control | Formula |
| --- | --- |
| Odd/even balance b ∈ [−1, 1] | Power gain (1 + b) on odd harmonics k ≥ 3 and (1 − b) on even ones. The fundamental is untouched. |
| Spectral smoothing σ (harmonics) | Gaussian smoothing of L_k = 20·log₁₀(\|C_k\|/max), floored at −120 dB, giving S_k. Each harmonic moves to S_k + keep·(L_k − S_k). With "keep spectral peaks", keep = smoothstep((L_k − S_k − 3)/6); otherwise keep = 0. |
| Fundamental floor f | If the fundamental's energy share is below f: \|C₁\| = sqrt(f·E_rest/(1 − f)), phase kept. Not applied to harmonic-ladder rungs above ×1, whose missing fundamental is intended. |
| Register-aware bandwidth | K = min(bandwidth, ⌊(rate/2)/f(note)⌋), with rate 48 kHz (conservative) or 96 kHz (claimed, unmeasured: M4) |

- Tilt, roll-off corner and slope, saturation and bandwidth are the existing parameters (§2–§3).
- An earlier yes/no peak rule switched between neighbouring cells, which the analysis flagged as abrupt (44 edges in the GUI run). The continuous rule removed this: no character profile now produces abrupt edges on Analogue Morph.
- Descriptors added to the analysis and the map:
  - crest factor, peak/RMS in dB (a sine: 3.01 dB, tested);
  - odd/even energy, dB.
- None of these, nor the centroid or HF share, is presented as a validated harshness measure.

**Profiles** (`p2-3-character-profiles.tsv`, measured on Analogue Morph)
- Each profile sets tilt, corner, slope, bandwidth, saturation and smoothing to `PROPOSAL.md` §4.5's starting points.

| Profile | Bandwidth | Centroid | HF share | Crest (dB) | Odd/even (dB) |
| --- | --- | --- | --- | --- | --- |
| Deep | 32 | 1.04 | 0.0000 | 3.16 | 1.17 |
| Dark Analogue | 48 | 1.11 | 0.0000 | 2.77 | 2.46 |
| Warm | 64 | 1.29 | 0.0001 | 3.68 | 0.58 |
| Balanced | 96 | 1.38 | 0.0003 | 3.65 | 2.49 |
| Bright | 127 | 1.82 | 0.0027 | 3.79 | 5.79 |
| Aggressive | 127 | 2.33 | 0.0081 | 2.62 | 11.07 |
| Experimental | 127 | 2.30 | 0.0083 | 4.40 | 6.00 |

**Target Timbre Modes**
- Each sets source constraints (bandwidth, fundamental floor, smoothing) and shows its reason, labelled as a hypothesis (`targetNote()`).
- Fidelity (LoFi) is described as the module's Fidelity processing, not a timbre mode.
- No improvement on the module is claimed.

## 17. P2-4: Harmonic Ladder controls

**Layouts**: 1–8, Octaves (1 2 4 8), Octaves and fifths (1 2 3 4 6 8), Harmonic series (1…n), and Custom, a typed list of whole numbers.

**Buttons**: assign Harmonic Pitch to X or Y, as plateaus (a stepped curve, one step per rung) or continuous.

**Rung report** (`ladderReport()`), for each rung m:
- the source harmonics that fit, ⌊bandwidth/m⌋;
- the highest alias-free oscillator f₀: (rate/2)/(m·⌊bandwidth/m⌋);
- the sub's square/sine/triangle ratio to the perceived pitch (2m:1), named as an interval. This is derived from the documented one-octave-down sub, not measured (M6).
- A warning when fewer than 4 source harmonics fit.

The rung blend modes are in §14.

**Tests**
- Every layout puts the right pitch multiple on every plateau.
- The GUI run checks the Octaves layout on Y: 0 wrong.

## 18. P2-5: XY auditioning and CV simulation

Most of this was delivered in P2-1:
- independent X and Y;
- sine, triangle, saw, sample & hold, random walk and envelope (attack 10 %, exponential decay, retriggered at the rate);
- circular movement;
- independent rates, depth and offset;
- pitch and volume;
- source/output comparison (Hear: Nearest anchor).

New:
- the CV path is drawn on the map (the last 150 positions);
- the before/after (Compare) audition from P2-1a.

The interpolation model is still labelled a software approximation (bilinear or nearest cell) until M2 and M3. Driving the position from a measured voltage law will be added when M1 is in.

## 19. P2-6: Sweet Spot Finder and region-based generation

- **Smooth regions**: 4-connected cells joined by X/Y edges, with intentional and wrap edges excluded, whose distance is at or below a chosen percentile of all such edges. A region must have at least 4 cells. They are drawn on the map.
- **Selecting**: right-drag selects a rectangle; "Select Largest Smooth Region" selects the largest region.
- **Region as source**: "Use Selection as Source" turns the selected cells (row by row, X fastest, from the view shown: after or before) into a captured source. It can then be used as anchors here, or as a source for Phase 1 genetic generation in Standard mode.
- **Region statistics**: mean RMS, centroid and continuity.
- The eight maps from P2-1 (§7), plus crest and odd/even from P2-3, are descriptors. No composite score is shown as a musical judgement.

## 20. P2-7: fixtures, reference analysis, hardware validation

**Fixture package** (`make_p2_fixtures`, about 1 s; 327 tables, 17 MB)
- Contents: `manifest.json` with SHA-256 per file, WAV (exporter PCM) and raw f32.
- It is **not** added to DSP-Lab.

| Category | Positive | Negative control |
| --- | --- | --- |
| Continuity | Smooth landscape | Noise in file 17 |
| Axis mapping | X = wave is the transpose of X = file | — |
| Harmonic ladder | Expected pitch multiple per file | — |
| Bandwidth | 32 harmonics | Harmonic 40 added in file 6 |
| Phase stability | Coherent waves | An inverted wave |
| RMS continuity | 1 dB per wave fade | A 12 dB step |
| Sorting | Before, after and the order; 3 locked slots | — |
| Anchor preservation | Anchors bit for bit | One anchor changed by 10⁻³ |
| Determinism | Same seed identical | Another seed different |
| Hardware comparison | A pointer to the measurement procedure and its self-test | — |

**Validator** (`validate_p2_fixtures.py`)
- Its own numpy measures:
  - log-spectral file distances;
  - pitch multiple;
  - band level;
  - closed-form crossfade dip;
  - RMS steps;
  - bytes and SHA-256;
  - transposition;
  - multisets;
  - fixed slots.
- Plus `--corrupt-control`: one flipped bit in a copy must be detected.
- Result: all positives pass and all negative controls are found. Sorting is also confirmed by the validator's own distance (8.84 → 2.23 dB).

**Reference WavPak analysis** (`reference_analysis.py`)
- Per bank and file:
  - centroid (mean, first, last);
  - fundamental share;
  - RMS mean and range;
  - wave-axis and file-axis steps (log-spectral);
  - spread of the relative harmonic phase;
  - pitch-multiple histogram.
- Plus a suggested profile:
  - tilt from the average spectrum's slope, relative to a saw;
  - brightness from the 85 % roll-off;
  - bandwidth from 99.9 % of the energy.
- The window loads it with **Load Profile File**.
- `reference.json` says `"contains_audio": false`, and no samples are written.

**Near-copy refusal** (`check`)
- Every generated wave is compared with every *distinctive* reference wave (at least 6 harmonics within 40 dB of the strongest), by magnitude-spectrum cosine and then by the best circular cross-correlation (threshold 0.999).
- Sines and simple marked sines are common property and are excluded.
- Negative controls:
  - the diagnostic pack against itself is refused;
  - an Analogue Morph landscape is refused against the diagnostic pack's bank D, which *is* an Analogue Morph landscape, since that preset uses no seeded parameter. This is correctly detected.
- An FM Matrix bank passes: 0 near copies.

**Hardware validation** is unchanged. The diagnostic pack and `analyse.py` (with its simulated self-test) wait for recordings from the module. No result in this document has been checked on hardware.
