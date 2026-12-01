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
