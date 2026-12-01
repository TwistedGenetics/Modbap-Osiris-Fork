# WavPak generator, version 2 — algorithms

What version 2 of the generator does differently from version 1, why, and how each change was checked.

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

### Options for the reviewer (not implemented)

1. Leave it as it is. The jump is rare at musically used settings, and every case found is at a reliable harmonic crossing the edge.
2. Make the edge depend on harmonic number, for example alternating its side. That spreads simultaneous crossings, but each harmonic still jumps once.
3. Have the generator nudge a slider value that lands within a small distance of a crossing. This hides the jump in a user-facing control. We don't recommend it.

---

## 2. Bass phase alignment (version 2 precision)

Every bass keyframe is shifted in time so its fundamental sits at −π/2: harmonic k turns by k × shift. In version 2 this is done in double precision, because k × shift reaches about 800 rad at k = 127.

**Established.** A time shift is a phase turn linear in harmonic number (R11).

**Ours.** The −π/2 target, and applying the alignment to bass recipes only.

**Measured.** The fundamental's level before alignment, as a share of the loudest harmonic, over the bass recipes at 40 seeds × 27 slider settings:
- Sub, Reese and Wobble are always at 0.5 or above.
- Neuro and Talking dip as low as 2 × 10⁻⁴ and 6 × 10⁻⁴: 10 of 12,960 keyframes are below 10⁻³ and 244 below 10⁻².

At those levels the fundamental's phase is still well defined in double precision, so cross-platform reproducibility is not at risk; the CI comparison confirms it. It can, however, swing quickly as a slider moves, and some of Neuro's remaining jumps may come from this. Weighting the alignment by fundamental reliability would be a version 2 change for the reviewer to decide.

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

The spec asked for RMS "smoothed ≤0.5 dB adjacent", and there are two ways to read it. We read it as gain smoothness: the gain applied changes by at most 0.5 dB from wave to wave, so normalisation never adds a level step. It does not mean that the output RMS of neighbouring waves differs by at most 0.5 dB. Where the recipe itself jumps in level between neighbouring waves (Neuro at movement 1 jumps up to 4.75 dB), meeting the second reading would need a gain step of over 4 dB, which is the zipper effect the smoothing exists to avoid. The two readings conflict, so this is a reviewer decision.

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
