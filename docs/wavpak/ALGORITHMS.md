# WavPak generator, version 2 — algorithms

What version 2 of the generator does differently from version 1, why, and how each change was checked; and the source snapshot and mutation modules built on it (§9–10).

Sources are cited by their IDs in [research/LITERATURE.md](research/LITERATURE.md). Each section separates what is **established** in the literature from what is **ours** (a design choice or a constant we picked). Version 1 is untouched throughout: it stays byte-identical to build 11 (`87e70ad`) on Apple Silicon and Linux, and it is what the existing editor uses.

---

## 1. Phase interpolation between keyframes (Milestone 1, item 3; response 03 M1-1)

### Rule

For each harmonic k of two keyframes A and B, the magnitude is interpolated linearly. The phase turns by `phaseStep(φA, φB)`:

1. Take the difference d = φB − φA, wrapped to [−π, π).
2. The turn is d, except when d < −(π − τ). Then the turn is d + 2π: the positive way round.

The tie zone τ for each harmonic is `tieTolerance(rA, rB) = min(π/2, 10⁻⁴ + 10⁻⁵ (1/rA + 1/rB))`, where r is the harmonic's level relative to the loudest harmonic of its own wave. The 10⁻⁵ term is an estimate of phase noise: a harmonic at relative level r has a phase uncertain by about 10⁻⁵/r.

Faint harmonics are handled by a reliability weight c = `harmonicReliability(min(rA, rB))`. It is a smoothstep in log₁₀ r from 0 at r = 10⁻⁴ to 1 at r = 10⁻³. The result is a blend of two interpolations: c × (magnitude-and-phase interpolation) + (1 − c) × (straight complex interpolation of the two phasors). Complex interpolation needs no phase decision at all, so a harmonic whose phase is mostly noise cannot flip the result.

Version 2 computes all of this in double precision. That covers the 256-point DFT of the morph, a radix-2 double FFT for keyframe analysis, and the oversampled synthesis and saturation.

### Why some discontinuity must remain

The phase difference lives on a circle, and the rotation applied is a real number. A rule that maps a point on the circle to a rotation, and that returns d itself for small d, cannot be continuous all the way round. Following the circle once changes the turn by 2π in total, but a continuous map from the circle to the real line has to come back to where it started, and so would add up to 0. The jump has to go somewhere.

- Version 1 puts it at d = π, exactly where rounding decides, so it is hit by every pair of exactly opposite harmonics. That is OS-014.
- Version 2 moves it to d = −(π − τ). Exact ties land inside the zone and turn deterministically, and the edge sits where nothing in particular puts a harmonic.

### Established

- Principal-value phase differences and the convention that a jump above π is a wrap (R1, R10).
- Interpolating real and imaginary parts as an alternative to interpolating phase (R10).
- Phase-estimate variance grows as 1/SNR (R6, R7; only the qualitative form was verified). This is the basis of the 10⁻⁵/r noise model.
- Treating phase below a relative magnitude threshold as unreliable has direct precedent in phase reconstruction (R8, R9). Those papers randomise phase below the threshold. We crossfade to complex interpolation instead.

### Ours

- The positive-direction tie rule.
- The constants: 10⁻⁴ rad base zone, 10⁻⁵ noise, π/2 cap, and the 10⁻⁴…10⁻³ reliability fade on a log scale.
- Applying the rule to static single-cycle frames. No published treatment of phase in frame-to-frame wavetable morphing was found (see LITERATURE §2 D8).

### Measured (`tools/research/boundary_study.cpp`, output in `milestone-2/boundary-study.txt`)

**Census.** The census covers 17 recipes × 20 seeds × 2 settings in spectral morph, 3,660 keyframe pairs and 307,961 reliable harmonics.
- 4,018 are exact ties. These fall inside the zone by design.
- 3 lie within 10⁻⁴ rad of the edge and 2,850 within 10⁻³.
- 471 lie closer to the edge than their own noise estimate. The loudest of these is at 2.6 × 10⁻² of its wave's largest harmonic.

**Slider sweeps.** Each recipe and slider was swept from 0 to 1 in 400 steps, with steps larger than 0.25 counted (the tables peak at 0.95):

| Recipe | brightness v1/v2 | movement v1/v2 | grit v1/v2 |
|---|---|---|---|
| Neuro | 0 / 0 | 154 / 24 | 148 / 17 |
| Talking | 235 / 3 | 125 / 0 | 291 / 0 |
| Glassy | 64 / 0 | 0 / 0 | 0 / 0 |
| others | 0 / 0 except Wobble movement 2 / 2 and Choir movement 2 / 2 | | |

The remaining version 2 jumps that can be traced to the rule come from strong harmonics whose phase difference sweeps past the edge as a slider moves. That is the topological jump above, and no phase rule removes it.

**Robustness to input noise.** A wave was morphed into its own polarity inverse, so every harmonic is an exact tie, after independent 16-bit quantisation with dither. This was repeated 200 times at three spectral slopes.
- Version 2: the two results agree within 1.7 sixteen-bit steps.
- Version 1: they differ by up to 86,000 steps.

This answers the literature review's concern that 16-bit input noise (2⁻¹⁵ ≈ 3 × 10⁻⁵ of full scale) is above the 10⁻⁵ noise term. A 256-point analysis averages that noise down by roughly √128, which brings it under the model's figure.

### Alternatives (response 04, M2-1)

The reviewer asked us not to dismiss the remaining jumps because of the topology argument alone, and to investigate four alternatives. `tools/research/phase_alternatives.cpp` (output in `milestone-3/phase-alternatives.txt`) morphs one harmonic from A = 1 at phase 0 to B = r at phase φ and sweeps φ through the ambiguous region in steps of 10⁻⁵ rad:

| Rule | Largest step (r = 1, t = 0.5) | Lowest level against linear interpolation |
|---|---|---|
| Version 2 | 2.0 (a jump) | 1.000 |
| Complex interpolation | 10⁻⁵ (continuous) | 0.000 |
| Version 2 blended to complex within 0.05 / 0.2 / 0.5 rad of π | 3 × 10⁻⁴ / 7 × 10⁻⁵ / 3 × 10⁻⁵ (continuous) | 0.000 |
| Energy-weighted (blend only below 10% of the loudest harmonic) | 2.0 for loud harmonics | 1.000 |
| Tracked: direction kept from the previous keyframe pair (trajectory tracking and unwrapping across keyframes) | 2.0 (the edge moves to 1.5π) | 1.000 |

At t = 0.25, or with r = 0.5, the pattern is the same; there the continuous rules bottom out at 0.50, 0.33 and 0.71 of the linear level instead of 0.

This is not peculiar to these rules; it is forced. Hold A = 1 fixed and let B = e^(iφ). A morph rule gives, for each φ, a path z(φ, t) from z = 1 at t = 0 to z = e^(iφ) at t = 1.

Suppose z is continuous in both φ and t and never zero. Then each path has a total turn θ(φ), its continuous phase change from t = 0 to t = 1, and θ(φ) is continuous in φ. Every path ends at e^(iφ), so θ(φ) − φ is a whole number of turns. Being continuous, it is the same whole number for every φ.

Now go once round the circle, φ from 0 to 2π. φ = 2π is the same B as φ = 0, so the rule gives the same path and θ(2π) = θ(0). But θ(2π) − 2π must equal θ(0) − 0, which needs 2π = 0. That's a contradiction. So:

**every morph rule continuous in the phase difference takes the harmonic through zero level, at some difference and some point of the morph.**

For the complex and blended rules that point is the exact opposite phase, at t = 1/(1 + r), where r is B's level against A's: mid-morph for equal levels. This is the same argument as §1's: there, the turn is a function on the circle that must jump. Here it is shown to apply to any rule, not just to rules defined by a turn.

The choice is between a jump (version 2, which keeps the harmonic's level) and a notch (continuous rules, where the harmonic disappears at the crossing). Energy weighting and trajectory tracking only move the jump; they don't remove it.

**Does this matter for mutation and evolution?** Measured (`milestone-3/mutation-study.txt`, section 2): sweeping every mutation setting, preservation and the hybrid amount from 0 to 1 in 200 steps on four sources gives no step larger than 0.25. The preservation and hybrid morphs move t with the two spectra fixed, so the turn direction never changes along them. Mutation of a strength or a seed changes φ, and can cross the edge, but at the measured rate this did not produce a large step. Genetic evolution (item 11 now, item 12 later) moves in steps of a seed or a setting, not continuously, so a crossing appears as one generation differing a little more than usual from the last.

**Options** (version 2 unchanged; for decision):

1. Keep version 2 (recommended). Jumps are rare at musically used settings and the harmonic keeps its level.
2. A blended rule with a small width (0.05 rad). This is continuous, but harmonics within 0.05 rad of opposite phase are notched at mid-morph. The census found 2,850 of 307,961 reliable harmonics within 10⁻³ rad (mostly exact ties, which would then all be notched to zero at mid-morph: the thinning that version 2's tie rule was introduced to prevent).
3. Leave the existing rule, and in the bank planner (item 12) reject or reseed a table whose keyframe pairs have loud harmonics near the edge.

---

---

## 2. Bass phase alignment (version 2 precision)

Every bass keyframe is shifted in time so its fundamental sits at −π/2: harmonic k turns by k × shift. In version 2 this is done in double precision, because k × shift reaches about 800 rad at k = 127.

**Established.** A time shift is a phase turn linear in harmonic number (R11).

**Ours.** The −π/2 target, and applying the alignment to bass recipes only.

**Measured.** The fundamental's level before alignment, as a share of the loudest harmonic, over the bass recipes at 40 seeds × 27 slider settings:
- Sub, Reese and Wobble are always at 0.5 or above.
- Neuro and Talking dip as low as 2 × 10⁻⁴ and 6 × 10⁻⁴: 10 of 12,960 keyframes are below 10⁻³ and 244 below 10⁻².

At those levels the fundamental's phase is still well defined in double precision, so cross-platform reproducibility is not at risk; the CI comparison confirms it.

### Reliability-weighted alignment (response 04, M2-2)

`tools/research/alignment_study.cpp` uses a research-only switch in `generator.cpp`, compiled only with `-DWAVPAK_RESEARCH`, so the app and the fixtures don't contain it. It compares three alignments on 400-step slider sweeps × 5 seeds:

| Recipe | Slider | v2 as is | Reliability-weighted | None | Tables the weighting changes |
|---|---|---|---|---|---|
| Neuro | movement | 42 | 65 | 18 | 26 of 2,005 |
| Neuro | grit | 79 | 83 | 44 | 7 of 2,005 |
| Talking | brightness | 24 | 24 | 19 | 0 of 2,005 |
| Talking | grit | 5 | 5 | 3 | 29 of 2,005 |
| Reese, Wobble (all sliders) | | equal | equal | | 0 |

The figures are steps larger than 0.25. The weighted variant moves a faint fundamental's shift towards the previous keyframe's.

The weighting makes Neuro worse. With a faint fundamental, the previous keyframe's shift is no better a reference than its own, and following it chains one keyframe's choice into the next. Removing alignment altogether removes about half of Neuro's jumps, but alignment is what keeps a bass's sub in phase from keyframe to keyframe, so that isn't an option either.

**No output change is made.** As the review requires, there are no measurements to support one.

---



---

## 3. Grit corrections (Milestone 2, item 5)

The audit measured grit as having no effect on Hoover and Glassy, and very little on Stab.

### Hoover
Grit now drives the two pulses into the oversampled saturation already used by Reese, Neuro, Talking and Strings. Version 1 ignored grit here.

### Stab
Grit is now a resonance peak at the cutoff, up to 7× the level, with a width that follows the cutoff (1.5 + 0.08 × cutoff harmonics), plus saturation at 0.7 × grit. Version 1's peak was 1.8× and two harmonics wide, which peak normalisation all but removed.

### Glassy
Grit now adds the sum and difference partials of every pair of partials, as ring modulation produces. Each has level 0.9 × grit × √(product of the pair's levels), with differences at 0.7 of that. Sums are rolled off above the partials' own range. Version 1 scaled every partial by the same factor, which normalisation undid.

Partials also now sit at fractional harmonic positions. Each is shared between the two neighbouring harmonics with constant-energy weights √(1−f) and √f, so the brightness slider, which sets how high partials may sit, moves them smoothly. Version 1 picked whole harmonics, so every brightness step reshuffled them: 90 jumps in the 400-step sweep. Version 2 has none.

### Saturation fade-in
Version 1 switches saturation on at grit 0.01. Version 2 fades the saturated keyframe in over grit 0…0.15, interpolating complex spectra with a smoothstep weight, so grit 0 is exactly the clean keyframe. At grit ≥ 0.15 the result is the same as before, which includes every recipe's default.

### Established
- Saturation and folding alias, and oversampling reduces but does not remove it (R22–R26).
- Ring modulation produces sum and difference frequencies. This is textbook, not from a source we read.

### Ours
- All the mappings from grit to sound, and the 0.15 fade-in.

### Measured
Effect of the grit slider, 0 against 1: the mean L1 distance between energy-normalised harmonic spectra (the audit's measure), mean of 5 seeds:

| Recipe | v1 | v2 |
|---|---|---|
| Hoover | 0.000 | 3.26 |
| Stab | 0.053 | 1.24 |
| Glassy | 0.000 | 4.34 |

The full table is in `milestone-2/slider-effect.txt`. Going from grit 0 to grit 10⁻⁴ changes no sample by more than 3 × 10⁻⁴ for any recipe.

### Limitations
- Stab's brightness and movement effects shrink in version 2 (0.82 → 0.60 and 1.00 → 0.72) because saturation at the default grit compresses spectral differences.
- Sub and Warm grit remain weak (0.09 and 0.10). Neither was in scope; Sub's character is item 9's subject.

---

## 4. Hard sync in closed form (Milestone 2, item 6)

### Version 1
Version 1 samples the synced slave 2,048 times per cycle and measures harmonics 1–127.

Every jump in the slave puts energy at every harmonic, falling as 1/k. Whatever lies above harmonic 1,024 of the frame folds back onto lower harmonics: −50 dBFS (saw), −44 dBFS (square) and −60 dBFS (triangle) in the worst case.

### Version 2
`gen::syncCoefficients` integrates the slave exactly, segment by segment. Within each segment the slave is linear, v = α + βx, and

  ∫ₐᵇ (α + βx) e^(−iωx) dx = α (e^(−iωa) − e^(−iωb)) / (iω) + β [ x e^(−iωx)/(−iω) + e^(−iωx)/ω² ]ₐᵇ,  with ω = 2πk.

The breakpoints are the slave's restarts (j/ratio), its pulse edges and its triangle apexes. There is no sampling, so there is no aliasing. Harmonics above 127 are simply not computed.

### Grit
**Saw and triangle.** The fold sin(v × (1 + 2g) × π/2), as in version 1, is applied to the slave rebuilt from its first 255 harmonics in the 2,048-point frame. It is faded in over grit 0…0.15.
- Folding the band-limited slave aliases at −120 dBFS. With 511 harmonics the figure is −53 dBFS, which is why 255 was chosen.
- The result differs from folding the ideal discontinuous slave by up to −35.5 dBFS. That is a timbre difference near the folded edges, not an error; the ideal fold cannot be computed without aliasing in any finite frame.

**Square.** The fold maps the square's ±1 to a constant ±sin(a π/2), where a = 1 + 2g. That only changes its level, which normalisation then undoes, until grit 0.5, where the level is exactly 0. At that point version 1's square Sync tables are silent before normalisation, and normalisation amplifies rounding noise: a 1.9 million-fold jump at that one slider position. Version 2 does not fold the square. Grit narrows its pulse instead, from 50% at grit 0 to 15% at grit 1, and the pulse is also computed in closed form.

### Established
- Naive hard sync aliases (R16, R19, R20).
- Fourier-series treatments of sync exist (R18). R19 maps free-running coefficients to synced ones and resynthesises below Nyquist, which is close in spirit to ours.
- Sine sync needs special handling (R20, R21). It does not arise here: the slave shapes are piecewise linear.

### Ours
- Closed-form integration for these three shapes.
- The 255-harmonic band limit before the fold.
- Pulse-width grit for the square.

### Validated (`tools/research/sync_reference.cpp`, output in `milestone-2/sync-reference.txt`)

The closed form against the slave sampled 2²⁰ times per cycle at sample midpoints, over 8 ratios from 1.1 to 9.3:

| Slave | Worst harmonic difference | Note |
|---|---|---|
| Saw | −105 dBFS | The 2²⁰-point reference's own aliasing at the jumps |
| Square | −99 dBFS | As saw |
| Triangle (continuous) | −198 dBFS | Rounding |
| Pulse and skewed triangle, widths 0.15–0.7 | −100 dBFS | |

The unit tests repeat this against 2¹⁶-point integration.

**Cross-platform.** Sync's worst Mac-against-Linux spectral difference improved from −109.1 dB to −118.0 dB. The worst over all clean tables is now −116.6 dB.

### Limitation
Folds are steep, so a small grit change can move samples a lot near a fold, by up to 0.85 for a 0.01 grit step. This is continuous but fast, and version 1 has the same character. The unit test checks that the step across grit 0.5 is like its neighbours' steps (1.1×). Version 1 measures 1.9 × 10⁶×.

---

## 5. Harmonic bandwidth profiles (Milestone 2, item 7)

`Params::bandwidth` sets the highest harmonic kept: 16, 32, 64 or 127, or any value in between for a custom limit.

Below 127, harmonic k is multiplied by:
- 1 up to 0.75 × limit;
- a raised-cosine taper 0.5 (1 + cos(π (k − 0.75 L)/(L + 1 − 0.75 L))) from there to L + 1;
- 0 above that.

The limit is applied to the keyframes, so every wave between them is limited too. Both morphs and every motion only mix harmonics that the keyframes already have.

`harmonicsForNote(note, rate)` returns ⌊(rate/2)/f₀⌋ clamped to 1…127. `bandwidthForNote` picks the largest profile that does not alias at that note.

### Established
- A table with H harmonics plays without aliasing up to f₀ = (rate/2)/H. 64 harmonics reach 344.5 Hz at 44.1 kHz (R30), and the unit test checks our helper against that figure.
- Band-limited wavetables are the practical band-limited oscillator (R15).

### Ours
- The taper shape and the profile set.

| Profile | Highest alias-free note at 48 kHz |
|---|---|
| 16 | 1,500 Hz |
| 32 | 750 Hz |
| 64 | 375 Hz |
| 127 | 189 Hz |

The 127-harmonic default aliases above 189 Hz unless the player band-limits. That is a fact about every 127-harmonic table, not specific to ours.

### Measured
In generated tables (every recipe, profiles 16/32/64), energy above the limit is at most −135.8 dB of the wave. Vintage processing, which runs after this, deliberately lets aliasing through and is not limited.

---

## 6. Normalisation modes (Milestone 2, item 8)

`Params::normalise`. Version 1 always uses per-wave peak normalisation.

| Mode | What it does |
|---|---|
| Wave peak (default) | Every wave to PEAK (0.95), as in version 1 |
| Table peak | One gain for the whole table; the loudest sample reaches PEAK |
| Smoothed RMS | Gains that would give every wave the same RMS, limited so neighbouring gains differ by at most 0.5 dB, then one table gain so no sample passes PEAK |
| Fundamental | As smoothed RMS, but levelling harmonic 1, floored at a tenth of the wave's loudest harmonic so a wave with almost no fundamental is not boosted without limit |
| None | The recipe's own levels, scaled down only if a sample would pass PEAK (clip guard) |

The smoothing is done in two passes:
1. A forward pass brings each wave's gain within 0.5 dB of the previous wave's.
2. A backward pass brings each wave within 0.5 dB of the next wave's. That wave is already final when its neighbour is set, so every pair ends within range.

**Gain smoothing, not output-RMS smoothing** (approved in response 04, M2-3). The smoothed RMS mode limits the *gain applied*: it changes by at most 0.5 dB from wave to wave, so normalisation never adds a level step.

It does **not** limit the *output* level: where the recipe itself jumps between neighbouring waves (Neuro at movement 1, up to 4.75 dB), the output keeps that jump, because removing it would take a gain step of the same size.

An output-level stabilisation mode is a possible future addition. It would have to tell an intended level evolution (a pluck decaying, a filter closing) from a step, so it is not part of the approved scope.

**Established.** Nothing specific. Peak, RMS and gain smoothing are standard engineering.

**Ours.** All of it.

**Measured** (`milestone-2/levels-study.txt`; every recipe at movement 1, RMS spread across the table and largest RMS step between neighbours):
- Smoothed RMS levels completely (0.00 dB spread) wherever the recipe's level changes by less than 0.5 dB per wave.
- Elsewhere it narrows the spread, for example Fold from 6.6 to 5.8 dB.
- The unit tests check, for every mode, that each wave is the raw wave times one gain, that neighbouring gains are within 0.5 dB, and that the loudest sample is exactly PEAK.

---

## 7. Fundamental energy floor (Milestone 2, item 9)

`Params::fundamentalFloor` f (0 = off, the default; at most 0.9) gives every wave at least the share f of its energy (harmonics 1–127) in harmonic 1.

Where a wave falls short, a sine is added at the fundamental so its amplitude becomes √(f R/(1 − f)), where R is the energy in harmonics 2–127. The other harmonics are untouched.

The added sine is in phase with the existing fundamental. When the fundamental is faint, its direction leans towards the bass phase −π/2, weighted by `harmonicReliability`, so a fundamental fading in and out does not make the result jump.

It is applied per wave after morphing, so the floor holds on every wave and not only on keyframes.

**Ours.** The whole design. The literature we read has nothing on fundamental floors.

**Measured.** Fundamental share of wave energy at version 2 defaults over 10 seeds (minimum / median):

| Recipe | Floor off | Floor 0.25 |
|---|---|---|
| Sub | 0.98 / 0.99 | unchanged |
| Reese | 0.80 / 0.82 | unchanged |
| Neuro | 0.20 / 0.42 | 0.25 / 0.42 |
| Wobble | 0.22 / 0.37 | 0.25 / 0.37 |
| Talking | 0.31 / 0.50 | unchanged |

With a floor of 0.35, the unit test finds no wave below 0.35 in any bass recipe.

---

## 8. Performance

Time per table, one thread, recipe defaults, version 1 / version 2:

| Platform | Mean | Slowest version 2 (Talking) | 128 tables |
|---|---|---|---|
| Apple Silicon (CI, macos-15) | 0.15 / 0.78 ms | 2.38 ms | 20 / 100 ms |
| Linux x86-64 (CI, ubuntu-24.04) | 0.16 / 0.49 ms | 1.28 ms | 21 / 63 ms |

Full tables are in `milestone-2/timing-*.txt`. Bass recipes cost the most in version 2 because the spectral morph uses a plain 256-point double DFT. Replacing it with the double FFT already used for keyframe analysis is an available optimisation if needed; at about 2 ms per table it is not needed for 4 × 32-table banks.

---

## 9. Source snapshots: Pull from Editor (Milestone 3, item 10)

`src/snapshot.hpp` has no UI or editor dependency. `src/snapshot_editor.cpp` is the only part that reads the editor.

**What is captured**

| Scope | Waves |
|---|---|
| Whole table | Every wave |
| Selected wave | The wave the selection started on, which is the one the editor shows |
| Selected range | From the selection's first wave to its last, in table order, whichever way it was made |
| Keyframes | Every wave marked as a keyframe, in order |

Keyframe marks inside the captured waves are kept as positions within the snapshot.

**Raw against processed.** Every editor wave exists twice:

- *Raw* is `Wave::samples`: what was drawn, imported or generated.
- *As heard* is `Wave::postSamples`. It is the raw wave after the wave's effects (pre-gain, phase and harmonic shift, comb, ring, Chebyshev, sample & hold, quantisation, slew, lowpass/highpass, post-gain), then Cycle and Normalize if they are on, then the hard clip to ±1.

As heard is what the editor plays, shows and exports to WAV files and cards. Snapshots take it by default, as the review asks; raw is available. The editor-level test (`morph_test`, `testPullFromEditor`) checks both against the editor's own arrays, with an effect, Normalize and a lowpass applied to some waves.

**Immutability and non-destruction**
- The samples are held through a `shared_ptr<const vector<float>>`. Copies share them, and nothing can write to them.
- Capturing copies out of the editor and never writes to it. The editor test compares the whole `Bank` byte for byte before and after a capture and a mutation.
- A later edit in the editor doesn't reach an existing snapshot.
- **Refresh** takes the same waves again as a new snapshot with the same name and leaves the old one as it was. A selection keeps its wave numbers; the whole table and keyframes are taken as they are now. Refresh fails cleanly if the waves no longer exist.

**Fingerprint**
- SplitMix64 chained over the wave count, every sample's bit pattern (−0 counted as +0, done on the bits because `-ffast-math` removes the float comparison) and the keyframe marks.
- It identifies the content. The name, origin and capture time are not part of it.

**Validation**
- *Errors* (the snapshot can't be used): no waves, a partial wave, a non-finite sample, every wave silent, keyframe marks out of range, a fingerprint that doesn't match the data.
- *Warnings*: silent waves, samples beyond full scale, a DC offset over 0.05, a jump at the loop point.

**Per-bank sources.** `snap::Library` keeps snapshots by id, and each of the four banks selects one, or none, independently. Removing a snapshot clears any bank using it. Replacing one (after a refresh) keeps the banks' choice.

**Not yet.** The four-bank window that shows this (item 12). The functions are ready for it.

---

## 10. Genetic source mutation (Milestone 3, item 11)

`src/mutation.hpp` is all version 2: double-precision FFT analysis and synthesis, the shared phase rule (`wt::interpolateHarmonic`) and seeds from `seeds::derive`.

**1. Baseline.** The source waves are spread across the output table: the first at the start, the last at the end, evenly in between. The waves between them are filled by the version 2 spectral morph. A one-wave source fills the whole table.

If the source has more waves than the table, an even spread of them is used and the user is told (a notice).

At the source's own positions the baseline *is* the source's samples. The baseline is what preservation and protection refer to.

**2. Mutation.** Each baseline wave's harmonics 1–127 are changed by the operations below. Every random choice is a smooth curve over the table position u:

- each curve has one value for the whole table and four knots spread across it;
- `movement` blends between "the same mutation throughout" (0) and "evolving along the knots" (1);
- interpolation between knots is cosine.

So no wave is randomised on its own. Each operation draws from its own seed stream, so changing one operation's strength never changes another's choices; the tests check this.

| Operation | At strength 1 |
|---|---|
| Amplitude | each harmonic's level wanders along its own curve, ±12 dB |
| Relative phase | each harmonic above the fundamental turns along its own curve, ±π (the fundamental is the reference) |
| Envelope | four cosine terms over log frequency, ±12 dB |
| Tilt | ±6 dB per octave |
| Add / remove | 30% of the audible harmonics fade out, and 30% of the silent ones fade in at their neighbours' level. Each change happens at its own point across the table when movement > 0. |
| Formants | three resonant peaks, +18 dB, their centres drifting with movement |
| Nonlinear | oversampled (2,048-point) sine fold, drive up to 4, faded in over the first 0.15 of strength |
| Hybrid | the version 2 spectral morph towards a version 2 generator recipe's matching wave (levels matched first), by up to the hybrid amount: all the way through the table at movement 0, ramping up across it at movement 1 |

**3. Preservation, p from 0 to 1.** The output wave is p of the way from the mutated wave back to the baseline wave along the version 2 spectral morph: levels interpolated linearly, phases by the shared rule. To that is added p × the part of the baseline the harmonic analysis doesn't carry (DC, harmonic 128, rounding).

- At p = 1 the baseline's samples are copied, bit for bit.
- At p = 0 the result is the mutated wave.
- In between, harmonic levels are exactly the linear mix. The tests check that at p = ½ the shape distance from the source is about half of p = 0's (measured 0.70 of it for a strongly mutated wave: the distance is not exactly linear in the levels), and that the output converges on the source linearly as p → 1 (6.7 × 10⁻³ at 99.9%, 6.7 × 10⁻⁴ at 99.99%).

**4. Protection.**
- **Protected harmonics**, and the fundamental by default, keep the baseline's level and phase: they are copied back after every operation and after the preservation morph.
- **Protected waves** (marked keyframes, or listed waves) are copied exactly.
- Preservation rises smoothly to 1 towards a protected wave, over max(2, waves/8) waves either side, so scanning past it stays smooth.

**5. Level.**

| Mode | What it does |
|---|---|
| Source level (default) | Each changed wave's harmonic energy is brought back to its baseline wave's by scaling only the unprotected harmonics, so the fundamental keeps its exact level. If any wave would then pass the source table's peak, one gain for the table brings it back, faded to 1 at exact waves. That gain is **reported**: the protected harmonics are then that much lower than the source's, by the same amount on every wave. |
| Source RMS | As source level without the headroom gain. Protected harmonics keep their exact absolute level; waves that pass full scale are reported, not scaled. |
| Source peak | Each changed wave to its baseline wave's peak. Protected harmonics keep their level relative to their wave, but the fundamental's absolute level then moves with the wave's crest factor: up to 3.6 dB between neighbours on the aggressive preset. That is why this is not the default. |
| Normalised | Each changed wave to the generator's PEAK. |

**6. Conflicts are refused, not resolved silently.** `evo::conflicts()` lists every setting that can't be honoured with this source, and `mutate()` refuses to run while any remain:
- a fundamental floor with the fundamental protected, or with exact waves;
- normalisation with exact waves;
- a protected harmonic above the bandwidth;
- preserved source content above the bandwidth (preservation > 0 keeps it);
- protected waves that don't fit when the source has more waves than the table;
- protect-keyframes on a source with none marked;
- out-of-range settings.

Each message says how to resolve it.

Diversity settings don't exist yet (item 13); they will join this list.

### Established
- Spectral (magnitude and phase) interpolation, with the version 2 rule: see §1.
- Oversampled waveshaping to reduce aliasing (R22–R26).
- The idea of a spectral envelope and formants, and of ring and FM-like spectra: textbook.

### Ours
Everything else:
- the operation set and its scales;
- the curve model of coherent trajectories;
- the definition of preservation, and the residual term that makes p = 1 exact;
- the protection taper;
- the gain modes;
- the conflict rules.

### Measured
`milestone-3/mutation-study.txt` and `tests/source_test.cpp`.

**Sources.**
- Analogue: the MOTM-300 saw, square and triangle from `catalog/`.
- FM: sine FM 1/2/3/5 from `catalog/`.
- A version 2 Reese.
- Complex: `banks/ROM A.wav`, waves 1–32.

All of these ship with the repository under its GPL licence.

**Results.**
- **Distance from the source** (mean shape distance), subtle / moderate / aggressive: analogue 0.05 / 0.36 / 1.10, FM 0.01 / 0.21 / 0.49, Reese 0.04 / 0.43 / 1.08, complex 0.02 / 0.66 / 1.88.
- **Smooth scanning.** The largest shape distance between neighbouring waves, against the same operations applied to every wave with its own random choices (the per-frame approach the review rules out): subtle 0.04 against 0.42, moderate 0.41 against 1.67, aggressive 1.65 against 3.97. The complex source's own neighbours already differ by 4.6 (the ROM bank's waves are unrelated), and its mutations keep that.
- **Phase continuity.** Loud harmonics (above 5% of the loudest) turn by at most 0.10 rad between neighbouring waves on subtle and 0.22 on moderate. Aggressive turns them up to 0.6π along curves whose knots are about ten waves apart, and its fold can take a harmonic through zero, where its phase flips while the wave changes smoothly. The complex step stays under 0.73 of the loudest harmonic.
- **Fundamental stability.** With the fundamental protected (default) and source level, the fundamental's level against the source is identical on every wave (the tests require less than 10⁻⁴ dB of spread). Its range across the table equals the source's to within 0.05 dB on all four sources.
- **Continuity under setting changes.** Every operation, movement, hybrid and preservation swept 0 to 1 in 200 steps on the moderate preset, on all four sources: no step larger than 0.25.
- **Determinism.** The same source, settings and seed give the same table. On the cross-platform fixtures (18 mutation tables across three sources and six configurations), Mac and Linux and the app's own build flags are within ±1 sixteen-bit step; see the CI section of the progress report.
- **Performance.** 1.5–6 ms per 32-wave table on one thread (Linux container), so about 0.2–0.8 s for a 4 × 32-table pack.

### Limitations
- Mutation works on harmonics 1–127. DC and harmonic 128 of the source are carried only in proportion to preservation.
- The preset strengths are engineering choices that nobody has listened to yet. The renders are for that.
- Hybrid uses one generator recipe per table. Breeding between two sources is not in this milestone.

---

## 11. Build flags

The app is built with `-O3 -ffast-math -fno-finite-math-only` (Makefile). The reproducibility fixtures were built with `-O2`. Measured on the same machine, the two builds compare as follows:

- **Version 1** differs between them by up to many thousands of steps (827,648 samples outside ±1). That is expected: OS-014 makes version 1 sensitive to rounding.
- **Version 2** stays within ±1 step on all 868 clean tables, including the mutation tables.

Version 1 against build 11, with both built the app's way:
- **Linux (gcc 13):** byte-identical.
- **Apple Silicon (Apple clang):** byte-identical for every recipe except Bell. All 40 of Bell's fixture tables differ: 34 within one step, 6 by more, up to 15,080 steps.

Fast-math allows the compiler to round the same source differently depending on its surroundings. Bell's FM amplifies a rounding difference more than any other recipe (OS-014). Giving Bell's version 1 loop build 11's exact structure (`70efe7e`) did not change the result.

The strict `-O2` check still requires byte identity on both platforms. Under the app's flags, version 1 is measured and reported (`REPRO_V1_REPORT_ONLY`), while version 2 must still stay within ±1 step. The options for decision are in the progress report (M3-5).

**Established.** `-ffast-math` permits reassociation and contraction that change rounding (R28, R29).

**Ours.** Measuring it, and requiring version 2 to stay within the same ±1 target under it.

---

## 12. The four-bank generation engine (Milestone 4, item 12)

The engine is in `src/wavpak.hpp`. It has no UI, no file I/O and no libraries.

### Profiles

A WavPak profile holds a 64-bit master seed and four independent bank profiles. Each bank profile has:

- name, enabled, table count (1–32);
- recipes, with exact counts or weights, and per-recipe ranges for brightness, movement, grit and keyframes;
- shuffle on or off;
- the source mode (below), the source, and mutation settings: a preset, or every operation's strength individually (M3-4), plus per-slot strength, preservation and hybrid ranges;
- harmonic bandwidth, normalisation and fundamental floor;
- fundamental protection;
- vintage, with the share of tables that get it;
- motions to spread over the bank;
- quality requirements, diversity settings, and attempts per slot.

**Default profile.** *TWISTED GENETICS — JUNGLE & DNB VOL. 1* reproduces the specification's §7 counts exactly. The tests check every bank's recipe counts against them:

| Bank | Name | Recipes |
| --- | --- | --- |
| A | Dark Bass | Reese 10, Neuro 8, Talking 6, Wobble 4, Sub 4 |
| B | Old School & Analogue | Hoover 8, Acid 8, Stab 6, Sync 4, Fold 4, Warm 2 |
| C | Digital & Metallic | Bell 8, Glassy 6, Fold 6, Neuro 4, Sync 4, Pluck 4 |
| D | Atmospheric & Organic | Evolving 10, Strings 6, Choir 6, Warm 6, Glassy 4 |

**Starting profiles.** The 24 starting profiles in §8 are recipe weights plus a few settings each. They describe a style and make no claim to recreate a record or an instrument.

**Profile files.** Profiles are saved in a line-based text format, documented in `wavpak.cpp`. Loading one checks every line: an unknown setting is an error, so a typo can't silently drop a setting.

### Recipe ranges

The ranges for Sub, Reese, Neuro, Talking, Hoover, Acid, Warm and Evolving are the specification's (§10). The other nine are ours, chosen around each recipe's defaults:

| Recipe | Brightness | Movement | Grit | Keyframes |
| --- | --- | --- | --- | --- |
| Wobble | 15–60% | 40–95% | 10–60% | 3–7 |
| Stab | 30–85% | 20–70% | 10–60% | 2–5 |
| Glassy | 30–90% | 20–80% | 0–40% | 3–6 |
| Bell | 20–80% | 20–80% | 0–50% | 3–6 |
| Pluck | 30–90% | 30–90% | 0–40% | 2–5 |
| Sync | 30–85% | 30–95% | 0–50% | 3–7 |
| Fold | 20–80% | 30–90% | 10–70% | 3–7 |
| Choir | 15–60% | 20–80% | 0–25% | 3–7 |
| Strings | 20–70% | 20–80% | 0–30% | 3–7 |

All of these are provisional musical starting points, and every one can be overridden in a profile.

### Sources

Each bank independently chooses one of:

| Mode | What fills the slots |
| --- | --- |
| Random synthesis | Every slot from the bank's recipes |
| Source | Every slot from the bank's captured snapshot through the mutation engine |
| Hybrid | Every slot from the source, blended towards the slot's recipe (`evo::Mutation::hybrid`) |
| Mixed | An exact number of source slots; the rest from the recipes |

The snapshot's scope covers the four capture types: the whole editor table, one wave, a range, or keyframes. *Exact source* copies the source (preservation 1, nothing mutated). Any snapshot in the library can serve any number of banks, so one source can make all 128 tables, or each bank can have its own.

### Plan

A bank's plan is fixed before any audio is made. It depends only on the bank's profile, the master seed and the bank number.

1. **Recipes.** With exact counts, the counts are used as given, and must add up to the tables made from recipes; otherwise the bank is refused with a message. With weights, the counts come from **systematic (stratified) sampling**: n evenly spaced points, from one random offset, over the cumulative weights. Every recipe then gets its share to within one table, which the tests verify over 50 seeds.
2. **Order.** The slot order is shuffled (Fisher–Yates) unless shuffle is off. The distribution is unaffected.
3. **Parameters.** These use **Latin hypercube sampling** within each group of slots of the same kind and recipe. Each of seven dimensions (brightness, movement, grit, keyframes, mutation strength, preservation, hybrid amount) is split into as many strata as the group has slots, and every slot takes a different stratum in every dimension, with the pairings shuffled per dimension. The slot's attempt adds jitter within its stratum, so a retry stays in the same stratum. This avoids clustering by construction: m tables of a recipe cover each range in m distinct slices.
4. **Motions and vintage.** Listed motions are spread evenly over the bank. Vintage goes on a shuffled share of the tables.

### Seeds

Seeds follow `seeds.hpp`. The plan draws come from `(master, PLAN, bank)` and `(master, PARAMS, bank, group)`. A slot's jitter comes from `(master, PARAMS, bank, slot, attempt, group)`. Its synthesis or mutation seed comes from `(master, SYNTH or MUTATION, bank, slot, attempt, group)`.

Regenerating a slot again uses attempts 1000 × n upward, where n is that slot's regeneration count. Every slot records its provenance (below).

### Generation

`Engine` works on a copy of the card. It makes one candidate per `step()`, assesses it (§13), and either accepts it into the staged card or retries, up to the bank's `maxAttempts`. A slot with no passing candidate is reported and left as it was. Its best candidate is kept, and the user can accept it explicitly (`acceptBest`), which is recorded in its provenance.

What happens to each slot depends on the request:

- Slots in disabled or unselected banks, and locked slots, are never touched.
- Empty-slots-only leaves filled slots alone.
- Selected-slots touches only the marked slots.

### Provenance

Every generated table carries a provenance line. It is stored in the slot and saved in `.osiriscard` projects as an optional `provenance` key: older versions ignore it, and projects without it load as before.

The line records:
- engine and generator version, master seed, bank, slot, attempt and derived seed;
- for synthesis: recipe and every parameter (brightness, movement, grit, keyframes, motion, morph, vintage);
- for source tables: mutation kind, preset or custom, every operation's strength, preservation, hybrid amount and recipe, generation number, and the source's name, fingerprint (parent), scope and representation;
- bandwidth, normalisation, floor and fundamental protection;
- any user override.

---

## 13. Quality and spectral diversity (Milestone 4, item 13)

The checks are in `src/quality.hpp`. Every candidate is analysed once into a set of features.

### Checks

**Mandatory.** A failed check rejects the candidate.
- Structure: 32 waves of 256 samples.
- No non-finite samples.
- No clipping: samples beyond ±1.
- No unintended silent waves: peak under −80 dBFS.
- Worst wave DC under −80 dBFS.
- Energy above the bank's bandwidth no more than −60 dB of a wave's energy (provisional).
- The fundamental's share of energy at or above the bank's floor.
- RMS step between neighbouring waves no more than 12 dB (provisional).
- Neighbouring-wave shape distance no more than 3 (provisional).

**When requested.**
- Fundamental phase step between neighbouring waves no more than 0.5 rad, for reliable fundamentals: banks with `fundPhaseStability`, bass synthesis slots only. The Dark Bass bank requests it.

**Made warnings instead of failures.**
- For vintage tables, which alias and offset on purpose: DC and bandwidth.
- For tables that keep source content: clipping, silence, DC, bandwidth, RMS and continuity. These come from the user's source; rejecting them would make every attempt fail identically.

### PCM and exact duplicates

Exported 16-bit PCM is computed exactly as the card exporter computes it. The card exporter calls libsndfile 1.2.2 with clipping on (`src/pcm.c`, `f2les_clip_array`), which:

1. multiplies by 2³¹ in float;
2. clips;
3. rounds to a 32-bit integer (`lrintf`);
4. keeps the top 16 bits (an arithmetic shift).

That makes the conversion a floor at 16 bits: +1 clips to 32767, −1 becomes −32768, and a tiny negative value becomes −1.

`pcm_test` checks every sample of a sweep, ties and out-of-range values against the real exporter on the Mac. My first two models of this conversion (×32767 rounded, and ×32768 rounded) both failed that test; the third was read from libsndfile's source.

A side finding (M4-3): a floor gives exported files a −½ step bias, about −96 dBFS of DC. That is below the −80 dBFS requirement, and it already applies to everything this app exports, so the export path is unchanged.

Exact duplicates are judged on this PCM: a hash, then confirmed sample by sample. Two tables that differ by less than one exported step therefore count as the same, as the specification asks.

### Features and similarity

A table's features are:
- its mean energy distribution over harmonics 1–127, with its centroid, spread, 85% rolloff and odd/even balance;
- the fundamental's share;
- spectral evolution: the mean change between neighbouring waves;
- centroid and RMS trajectories across the waves;
- the first, middle and last waves, phase-aligned: shifted so the fundamental, or else the loudest harmonic, is at phase 0, at unit energy;
- relative phases of harmonics 2–16, where both they and the fundamental are meaningful.

`compare()` gives each distance separately, plus a combined score. The score is a weighted mean, each term scaled to about 1 for clearly different tables:

| Weight | Term |
| --- | --- |
| 0.35 | Spectral L1 / 0.5 |
| 0.25 | (1 − aligned correlation) / 0.2 |
| 0.1 | Centroid / 8 |
| 0.1 | Odd/even / 6 dB |
| 0.1 | Evolution / 0.1 |
| 0.1 | Trajectory / 1 |

A **near-duplicate** has a score under 0.05 *and* an aligned correlation over 0.98. Both thresholds are provisional.

### Calibration

Measured in `milestone-4/pack-study.txt`, section 1, with two reference sets for every recipe:
- a table against itself nudged by 0.02 in brightness, movement and grit (near by construction);
- two tables from different seeds and parameters (distinct).

The two sets overlap: no single threshold separates them. The overlap comes from two directions:

- **Recipes whose seed changes little.** For Sub, Reese, Strings and Fold, distinct seeds give scores (1st percentile 0.004–0.026) as low as a nudge. Those recipes' variety comes from their parameters, not their seed.
- **Chaotic recipes.** For Neuro, Glassy, Sync and Choir, a 0.02 nudge already gives scores of 0.05–0.22 (median). For these, the nudged pairs are not near-duplicates at all.

At 0.05 the measure catches 69% of nudged pairs and flags 9% of distinct-seed pairs. At 0.03 the figures are 52% and 5%; at 0.08, 79% and 15%. We keep 0.05 as the default, provisional until a listening evaluation, and configurable per bank.

The score measures similarity between generated tables. It is not a qualified perceptual measure, and the statistics label it a diagnostic.

### Comparison sets and determinism

A candidate for slot (b, s) is compared with:
- the tables already accepted in bank b in this operation;
- every table kept in bank b: locked, not selected, or existing in empty-only mode.

This is what keeps banks independent. Without cross-bank diversity, a bank's result depends on nothing outside it, so regenerating bank C alone gives exactly the bank C of a full generation. The tests check this, and check that regenerating C leaves A, B and D untouched.

With `crossBankDiversity` on, the comparison set also includes:
- every kept table in banks not being generated;
- the tables accepted earlier in this operation in banks before b (banks run A to D).

A bank's acceptance can then depend on the banks before it, so regenerating one bank alone may differ from a full generation. The statistics say so.

Similarity across banks is always measured and reported as diagnostics: the nearest neighbour of every table, the mean per bank, and warnings for cross-bank near or exact duplicates. These diagnostics never affect acceptance.

### Retries

Retries are deterministic, using the next attempt's seeds, and bounded by `maxAttempts` (default 8). Thresholds are never relaxed. A slot that runs out is reported with every rejection reason, and the user decides: accept its best candidate, change the settings, or leave it empty.

*Exact source* is respected even against diversity: its duplicates are kept with a warning, and it is never retried, because every attempt is identical.

---

## 14. Staging and transactions (Milestone 4, item 14)

`Engine` writes only to its staged copy of the card (`CardImage`). The live card changes in exactly one place: `Transaction::commit()`. That call refuses if the live card changed after the transaction began, comparing a fingerprint of every slot's samples (float bits and PCM), names, sources, provenance and pack names. `undo()` restores the card as it was before the commit, and refuses if the card changed after the commit.

So:
- a cancelled or failed generation is a rollback by construction: nothing was written;
- a successful one is a single undoable operation.

`src/wavpak_card.*` converts between the app's `osiris::Card` and the image. The SD Card page will use these, with its existing one-level Undo, in the next milestone. Generation never writes to an SD card: export stays the existing, separately confirmed step, with all its safeguards.

**Statistics** cover the whole operation and each bank:
- requested, accepted and failed;
- candidates, rejected, exact and near duplicates, invalid, retries;
- recipe counts and source tables;
- time taken;
- master seed and generator version;
- warnings;
- the nearest-neighbour diagnostic.

**UI budget.** Measured in `milestone-4/pack-study.txt`, section 2, one thread, this container:
- A step is one candidate made and assessed.
- Steps take 1–7 ms at the median, under 12 ms at the 99th percentile, and 16 ms at worst.
- Running the engine for a few milliseconds per frame (`runFor`) keeps the window responsive with no worker thread.
- A full pack takes 0.2 s (random synthesis) to 2 s (source mutation with many retries).

A worker thread is therefore not proposed now. If one is needed later, the engine is self-contained (it owns its copies of the profile, card and library pointer), so it could run on a worker that only hands back the staged card. The library would need to be immutable, or copied, while it runs.

---

## 15. OS-018 and OS-019: build configuration (review response 05, M3-5)

### OS-018

Under the app's own flags (`-O3 -ffast-math`), the version 1 Bell recipe on Apple clang differs from build 11's generator built the same way.

**Mechanism, measured with clang 18 on Linux, where it reproduces.** Each `-ffast-math` sub-flag on its own leaves version 1 byte-identical to build 11:
- reassociation (`-fassociative-math -fno-signed-zeros -fno-trapping-math`);
- reciprocal maths;
- contraction (`-ffp-contract=fast`);
- `-fno-math-errno`.

So does `-ffast-math -fno-associative-math`. Full `-ffast-math` does not: Bell, Neuro, Talking and Wobble differ, and every recipe moves by up to 1 step.

Further findings:
- Build 11's `generator.cpp` built with today's `wtprocess.cpp` is identical to build 11, so the difference comes from how the compiler optimises `generator.cpp` as a whole.
- Giving Bell's loop build 11's exact structure didn't help.

This is reassociation under fast-math: the compiler may round the same source differently once the code around it has changed.

**Configurations compared** (`tools/repro/os018.sh`):

| Configuration | Flags |
| --- | --- |
| O2 | `-O2`, the strict reference used by the fixtures |
| app | the app's flags |
| noassoc | the app's flags without reassociation |
| strictO3 | `-O3` without fast-math |

For each one the script measures:
- version 1 against build 11 built the same way;
- version 1 against the O2 reference;
- version 2, mutation, packs and vintage against O2;
- generation time;
- pffft accuracy.

**Linux, clang 18** (`milestone-4/os018-linux-clang18.txt`):

| Configuration | v1 vs build 11 (same flags) | v1 vs O2 | v2 / mutation / packs vs O2 | v2 time per table | pffft forward vs double DFT |
| --- | --- | --- | --- | --- | --- |
| O2 | identical | — | — | 0.71 ms | −134.9 dB |
| app | differs: 13 of 680 tables > 1 step | 90 tables > 1 step | within ±1 | 0.67 ms | −134.9 dB |
| noassoc | identical | 74 tables > 1 step | within ±1 | 0.65 ms | −134.9 dB |
| strictO3 | identical | **identical** | **identical** | 0.63 ms | −134.9 dB |

The Apple Silicon results come from CI and are in `milestone-4/os018-macos.txt`.

**Compatibility with the actual build 11 app.** The released build 11 application is a GUI program with no way to run its generator from a script, so its actual output can't be captured in CI; that comparison is not available. Build 11 was compiled by an older Apple clang on a macos-14 runner. Under fast-math that output depends on the compiler version, so no configuration can be shown to reproduce it.

What can be shown: **under strict flags, version 1 from today's source is byte-identical to build 11's source on both platforms and every recipe, and identical to the CI reference, with no loss of speed or FFT accuracy.**

The option for decision is to build the DSP translation units (`generator.cpp`, `wtprocess.cpp`, `mutation.cpp`, `quality.cpp`, `wavpak.cpp`, `snapshot.cpp`, `pffft.c`) without `-ffast-math`. That makes the shipped app's output exactly what CI verifies. It may change version 1 tables relative to the old fast-math app binary, as any compiler update can. Not changed: it alters the shipped binary and needs the product owner's approval.

### OS-019

Some vintage differences between builds are not whole quantisation levels; they appear on Apple Silicon under the app's flags only. `compare_repro.py --explain-vintage` sorts every such sample by cause:

- **grid:** the classifier couldn't find the wave's grid.
- **gain:** the two waves differ by an overall gain. The per-wave peak normalisation after quantisation scales a wave differently when its peak sample lands on another level, which moves every sample a fraction of a level.
- **other:** neither.

It runs in the CI study on the Mac. Linux (gcc and clang) has no such samples; the Mac results are in `milestone-4/os018-macos.txt` and the progress report.

### Decision and result (Milestone 5)

The product owner authorised the strict-flags option for Milestone 5. Since `b981da6` the Makefile builds the DSP translation units (`generator.cpp`, `wtprocess.cpp`, `mutation.cpp`, `quality.cpp`, `wavpak.cpp`, `snapshot.cpp`, `seeds.cpp`, `pffft.c`) with `-O3` and without `-ffast-math` (`DSP_FLAGS`); the rest of the app keeps its flags. The unit tests that exercise DSP code are built the same way, and CI's app-flags check now requires byte identity.

Apple Silicon, Apple clang 17, CI run 46634952783 (`milestone-5/b981da6-os018-macos.txt`):

| Configuration | v1 vs build 11 source (same flags) | v1 vs O2 | v2, mutation, packs vs O2 | vintage vs O2 | v2 time per table | 128 tables, v2 | pffft forward |
| --- | --- | --- | --- | --- | --- | --- | --- |
| O2 | identical | — | — | — | 0.77 ms | 99 ms | −134.9 dB |
| app (fast-math, before) | Bell differs (6 tables) | 134 tables > 1 step | within ±1 | 522 samples beyond ±1 (OS-019) | 0.57 ms | 73 ms | −134.1 dB |
| **strict -O3 (now)** | **identical** | **identical** | **identical (1,028 of 1,028)** | **identical (204 of 204)** | 0.70 ms | 90 ms | −134.9 dB |

Strict `-O3` costs about 0.13 ms per table against fast-math on Apple Silicon (17 ms for a 128-table pack) and is still faster than the O2 reference. On Linux the three are within noise. OS-018 and OS-019 are both gone: no Bell difference and no vintage sample off its grid. Cross-platform, version 2 stays within ±1 step between Apple Silicon and Linux on every clean table (`milestone-5/b981da6-cross-platform-v2.txt`).

**What remains different, and why it can't be closed.** The *source* compatibility above is complete: today's code, built as the app builds it, gives exactly what build 11's source gives built the same way. The *released build 11 binary* is another matter. It was compiled with fast-math by an older Apple clang on a `macos-14` runner, and its output depends on how that compiler reassociated the sums; it has no headless mode, so CI can't capture what it produced. Version 1 tables from the new app can therefore differ from tables a user made with the old binary by the same amounts fast-math moves them (up to the "app vs O2" row above: most tables within a few steps, Bell further). They are equally valid tables; they are not bit-for-bit the old ones. A user who needs an old table exactly should keep the WAV they exported. This is the only remaining caveat and is recorded as OS-020 in the progress report.

---

## 16. Milestone 5: the window's settings, unresolved slots, sessions

The Generate WavPak window (`wavpakdialog.cpp`) adds no DSP of its own. Every control writes a field of `pak::BankProfile`, `pak::PackProfile` or `pak::Session` that the engine reads; settings that don't apply to a bank (normalisation and vintage for a bank with no synthesised tables) are hidden rather than shown without effect. Below are the additions to the engine the window needed. All are **ours**.

### 16.1 Generation modes

| Mode | Profile | Notes |
| --- | --- | --- |
| Random | `source = SYNTHESIS` | the recipes only |
| Exact source | `source = SOURCE`, `exactSource` | every operation 0, preservation 1; duplicates kept (§12) |
| Subtle / Moderate / Aggressive | `mutation` = preset | `evo::subtle/moderate/aggressive` (§10) |
| Experimental | `mutation = EXPERIMENTAL` | new preset, below |
| Hybrid | `source = HYBRID` | hybrid synthesis with the bank's recipes (§10) |
| Custom | `customMutation`, `custom[8]` | the eight operation strengths (response 05, M3-4) |

A "tables from the source" slider below a source mode moves the bank between `SOURCE` and `MIXED` (the rest from the recipes).

**Experimental preset:** amplitude 0.9, phase 0.9, envelope 0.9, tilt 0.8, add/remove 0.85, formant 0.9, nonlinear 0.85, movement 1.0, preservation 0. It sits beyond Aggressive (0.7/0.6/0.8/0.6/0.6/0.7/0.6, movement 0.8) on every operation. The per-slot strength range still scales it; operations are clamped at 1.

**New per-bank settings passed to `evo::Mutation`** (`pak::bankMutation`): protected harmonics (`protectedHarmonics`, 1–127), protected keyframes (`protectKeyframes`), and the gain rule (`gain`: source level, source RMS, source peak, normalised). Each is tested to change the tables when set (`wavpak_engine_test`, "settings reach the DSP"). They are written to profiles and provenance only when used, so profiles and provenance that don't use them read exactly as before.

### 16.2 Diversity presets

Presets set `rejectNear`, `nearScore`, `nearCorrelation` and the new `sourceMaxScore`; **exact-duplicate rejection is a separate setting no preset touches.** Custom keeps the user's values; moving any diversity slider switches the bank to Custom.

| Preset | Near-duplicates | Near score below | and correlation above | Furthest from the source |
| --- | --- | --- | --- | --- |
| Off | not rejected (still measured) | — | — | off |
| Related | rejected | 0.02 | 0.995 | 0.35 |
| Balanced (default) | rejected | 0.05 | 0.98 | off |
| Diverse | rejected | 0.10 | 0.95 | off |
| Strict | rejected | 0.18 | 0.90 | off |

Balanced is Milestone 4's provisional threshold (§13; M4-1 still applies to all of them: these are starting points for listening, not calibrated values).

**Related, and similarity to the source.** "Prioritise similarity to the source" rejects a source candidate whose score against the bank's source exceeds `sourceMaxScore`. The source is placed in a 32-wave table unchanged (exact-source settings) and compared with `qa::compare`, the same score the near-duplicate test uses. The limit 0.35 is where the distribution of Aggressive tables is centred (`milestone-5/preset_study.txt`, one editor-like source, 128 tables per mode):

| Mode | p10 | median | p90 | max | within 0.35 |
| --- | --- | --- | --- | --- | --- |
| Subtle | 0.012 | 0.024 | 0.039 | 0.058 | 128/128 |
| Moderate | 0.040 | 0.084 | 0.162 | 0.282 | 128/128 |
| Aggressive | 0.188 | 0.353 | 0.527 | 0.708 | 64/128 |
| Experimental | 0.306 | 0.470 | 0.632 | 0.784 | 23/128 |
| Hybrid | 0.275 | 0.467 | 0.634 | 0.748 | 29/128 |

So Related lets Subtle and Moderate through untouched and keeps the nearer half of Aggressive, while allowing much closer tables to each other (0.02 instead of 0.05).

**Effect of each preset on whole packs** (same study, every bank set to the preset):

| Pack | Off | Related | Balanced | Diverse | Strict |
| --- | --- | --- | --- | --- | --- |
| Vol. 1, random synthesis: unresolved / candidates | 0 / 128 | 0 / 131 | 2 / 155 | 8 / 206 | 14 / 271 |
| One source, Moderate: unresolved / candidates | 0 / 128 | 0 / 128 | 0 / 180 | 41 / 540 | 90 / 846 |

Every unresolved slot in these runs had a structurally valid best candidate (rejected only for similarity). **Nothing relaxes a threshold on its own:** an unresolved slot stays unresolved until the user retries, strengthens the mutation, changes the diversity setting (one explicit step, shown in the message line), accepts the best valid candidate, regenerates, or leaves the slot.

### 16.3 Rejection kinds, and what can be accepted

Each rejected candidate now carries a bit set (`pak::Rejection`): `INVALID` (couldn't be made) and `QUALITY` (a quality check failed) are **structural or signal** failures; `EXACT`, `NEAR` and `SOURCE_DISTANCE` are **similarity**. `SlotOutcome` keeps the kinds per attempt and counts each class.

`SlotOutcome::best`, the candidate the user may accept for an unresolved slot, is now chosen **only among structurally valid candidates** (ones rejected for similarity alone): fewest reasons, then the most distinct. If every candidate failed a structural or signal check, there is nothing to accept and the window says so in red. This changes Milestone 4's behaviour, where the least bad candidate could have failed a quality check; response 05 and the Milestone 5 authorisation require that invalid audio is never accepted. The engine test now checks both cases.

### 16.4 Staging in the window

The window holds one `pak::Transaction` from the live card as it was when generation started, through any number of runs (generate, retry, regenerate slot or bank, accept), to Commit or Discard. Each run is an `Engine` over the staged image, run in slices of 12 ms per frame; Cancel restores the staged image the run started from. Regenerating a slot increments its `regeneration` count (§12), so the new candidates differ but stay reproducible. "Retry Stronger" runs the unresolved slots with every bank's strength range multiplied by 1.25 for that run only.

Commit asks for confirmation if it replaces tables that are on the card; locked slots are never generated. Banks without a pack name get their profile's name inside the same transaction (it goes into the file names), so Undo Commit restores the card exactly. The SD Card page's own Undo also holds the pre-commit card.

### 16.5 Sessions in projects

`wavpak_session.cpp` saves everything needed to reopen and regenerate: the pack profile text (§12), each bank's source id, custom bank profiles, slot locks and regeneration counts, the fill mode, the algorithm version, and every captured source with its samples written as IEEE-754 bit patterns (so a reopened source is bit-identical; its fingerprint is recomputed and must match, or the session is refused as corrupted). It goes into `.osiriscard` projects as an optional `"wavpak"` string: older versions ignore it, and projects without it load as before. Derived seeds and each table's recipe and parameters are already in every slot's provenance.

What reopening guarantees (checked in `session_test`, `pcm_test` and the GUI run): **the same session over the same card regenerates every first-run table bit for bit, with identical provenance.** Tables from retries are reproducible from their regeneration counts in the same sequence of operations; a "Retry Stronger" run used a one-off strength and is recorded in its tables' provenance (the ops values) rather than in the profile.

### 16.6 The automated GUI run

Screenshot mode continues into `wavpakscript.cpp`, which drives the window by scripted clicks: a queued label makes that button report a click the next time it is drawn, so the button's own code runs. A click is only delivered once the button is fully on screen and enabled; otherwise the run fails ("dead button"). Every frame, buttons are also audited for overlap with other buttons in the same window, for being cut off at the side of their panel, and for labels wider than the button. The run covers opening the window from the SD Card page, the four banks, Pull from Editor (checking the editor's samples are unchanged), source audition, mutation and advanced controls, generation with progress, unresolved handling, audition, commit with confirmation, export through the SD Card page's dialog (fresh, cancel, merge, backup), file-by-file validation and re-import (`wavpak_export.cpp`), saving and reopening the project, regenerating from the reopened session, and Undo Commit. It writes `wavpak-gui-report.txt` and CI requires `RESULT: PASS` at 1440×900, 1280×800, 1512×982 and 1728×1117.
