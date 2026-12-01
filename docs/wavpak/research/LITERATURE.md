# WavPak generator — literature review (R1)

Independent review response 03, R1: research the published literature behind the Phase 1 DSP decisions, and keep established findings separate from our own choices.

**How this was produced.** Every source below was searched for and opened during the review. The "Checked" column says how deeply: full text read, or only an abstract or index page. Anything that could not be checked is listed in section 3 and is **not** cited for any claim. Arithmetic added by us is marked *(ours)*.

## 1. Sources

| ID | Citation | Link | Checked | What it establishes (confirmed content only) |
|---|---|---|---|---|
| R1 | J. Laroche, M. Dolson, "Improved Phase Vocoder Time-Scale Modification of Audio," *IEEE Trans. Speech Audio Process.* 7(3):323–332, 1999 | doi:10.1109/89.759041 | Full text | Phase increments are taken from their principal determination. Errors accumulate from frame to frame. Loss of "vertical" phase coherence (between bins in one frame) is the main cause of phasiness. Phase locking keeps phase *differences* around a spectral peak. |
| R2 | R. J. McAulay, T. F. Quatieri, "Speech analysis/synthesis based on a sinusoidal representation," *IEEE Trans. ASSP* 34(4):744–754, 1986 | doi:10.1109/TASSP.1986.1164910 | Abstract | A cubic phase function unwraps and interpolates phase between frames ("maximally smooth"). Sinusoids are tracked with birth and death. |
| R3 | X. Serra, J. O. Smith, "Spectral Modeling Synthesis …," *Computer Music Journal* 14(4):12–24, 1990 | https://mtg.upf.edu/node/251 | Abstract | Sinusoids with piecewise-linear amplitude and frequency, plus a filtered-noise residual. |
| R4 | M. Slaney, M. Covell, B. Lassiter, "Automatic Audio Morphing," Proc. ICASSP 1996 | https://engineering.purdue.edu/~malcolm/interval/1995-061/ | Full text | Morphs magnitude only. Phase is rebuilt afterwards by spectrogram inversion. |
| R5 | M. Caetano, X. Rodet, "Independent Manipulation of High-Level Spectral Envelope Shape Features for Sound Morphing …," DAFx-10 | https://www.dafx.de/paper-archive/2010/DAFx10/CaetanoRodet_DAFx10_P100.pdf | Full text | Linear variation of the interpolation parameters does not produce a perceptually linear morph. Covers magnitude envelopes only, not phase. |
| R6 | D. C. Rife, R. R. Boorstyn, "Single tone parameter estimation from discrete-time observations," *IEEE Trans. Inf. Theory* 20(5):591–598, 1974 | doi:10.1109/TIT.1974.1055282 | Abstract | Cramér–Rao bounds and maximum-likelihood estimation of tone parameters, including phase, linked to the DFT. The exact bound formula was not read. |
| R7 | J. Fowler, EECE 522 lecture notes, CRLB examples (after Kay, *Estimation Theory*) | Binghamton EE522 notes | Partial (garbled PDF) | Qualitative only: the phase-estimate variance bound scales as 1/SNR. |
| R8 | Z. Průša, P. Balázs, P. L. Søndergaard, "A Noniterative Method for Reconstruction of Phase From STFT Magnitude," *IEEE/ACM TASLP* 25(5):1154–1164, 2017 | https://arxiv.org/abs/1609.00291 | Full text | Below a relative magnitude tolerance `tol`, coefficients are too small for a reliable phase gradient and get random phase. The experiments use tol = 10⁻¹ and 10⁻¹⁰. |
| R9 | Z. Průša, N. Holighaus, "Phase Vocoder Done Right," arXiv:2202.07382 | https://arxiv.org/abs/2202.07382 | Full text (venue not confirmed) | Same thresholding in a phase vocoder: phase is propagated only above `tol`·max. |
| R10 | J. O. Smith III, *Spectral Audio Signal Processing*, 2011, sections "Phase Interpolation at a Peak", "Unwrapping Spectral Phase", "Wavetable Synthesis" | https://ccrma.stanford.edu/~jos/sasp/ | Full text | Unwrapping assumes any jump above π is a wrap. Real and imaginary parts can be interpolated separately instead of phase. Describes single-table wavetable playback with interpolation. |
| R11 | J. O. Smith III, *Mathematics of the DFT*, 2nd ed., "Linear Phase Terms" | https://ccrma.stanford.edu/~jos/mdft/Linear_Phase_Terms.html | Full text | A delay Δ multiplies bin k by e^{−jω_kΔ}: phase linear in frequency. |
| R12 | R. Bristow-Johnson, "Wavetable Synthesis 101, A Fundamental Perspective," AES 101st Conv., Paper 4400, 1996 | https://aes.org/publications/elibrary-page/?id=7379 | Abstract | Wavetable synthesis is simple to implement but subtle to optimise. For quasi-periodic tones it can match additive synthesis at far lower cost. |
| R13 | R. B. Dannenberg, "Interpolation Error in Waveform Table Lookup," CMU | https://kilthub.cmu.edu/articles/journal_contribution/Interpolation_Error_in_Waveform_Table_Lookup/6606596 | Abstract (venue and year not confirmed) | Lookup error appears as noise that depends on the stored spectrum and falls with table size and interpolation order. |
| R14 | T. Stilson, J. Smith, "Alias-Free Digital Synthesis of Classic Analog Waveforms," Proc. ICMC 1996, pp. 332–335 | https://freeverb3-vst.sourceforge.io/doc/blit.pdf | Full text | Simple digital generation of classic waveforms aliases. Proposes BLIT. Direct summation of sines can be cheaper in high octaves. |
| R15 | V. Välimäki, A. Huovilainen, "Antialiasing Oscillators in Subtractive Synthesis," *IEEE Signal Process. Mag.* 24(2):116–125, 2007 | doi:10.1109/MSP.2007.323276 | Abstract | Sorts oscillators into bandlimited, quasi-bandlimited and alias-reducing types. Wavetable methods are the most practical bandlimited approach. |
| R16 | J. Nam, V. Välimäki, J. S. Abel, J. O. Smith, "Efficient Antialiasing Oscillator Algorithms Using Low-Order Fractional Delay Filters," *IEEE TASLP* 18(4):773–785, 2010 | https://mac.kaist.ac.kr/pubs/jnam-taslp2010.pdf | Full text | BLIT-based saw, square, triangle, PWM and hard sync. Aliasing is judged against hearing and masking thresholds. |
| R17 | V. Välimäki, "Discrete-time synthesis of the sawtooth waveform with reduced aliasing," *IEEE SPL* 12(3):214–217, 2005 | — | Abstract | DPW gives about 10–15 dB better SNR than a trivially sampled sawtooth. |
| R18 | J. Timoney et al., "Virtual Analog Oscillator Hard Synchronisation: Fourier series and an efficient implementation," DAFx-12 | https://dafx.de/paper-archive/details/C3p4ljTQMk9GMtSpRIU8-A | Abstract | Fourier-series analysis of hard sync, plus a comb-filter model checked against an analog synth. |
| R19 | J. Roth, D. Keller, O. Castañeda, C. Studer, "Alias-Free Oscillator Synchronization via Additive Synthesis," DAFx26, 2026 | https://arxiv.org/pdf/2608.27648 | Full text | Synced coefficients as sums of sinc terms of the free-running coefficients, resynthesised below Nyquist only. Trivial emulations alias severely. Limitation: it can only transform harmonics that are already present. |
| R20 | P. P. La Pastina, S. D'Angelo, "A General Antialiasing Method for Sine Hard Sync," DAFx-22 | https://dafx.de/paper-archive/details/_cRnRtl-PzEnhM7qR_xmDA | Abstract | Sine hard sync introduces discontinuities of infinite order. |
| R21 | V. Zavalishin, "Generation of bandlimited sync transitions for sine waveforms," Native Instruments technical note, 2009 | https://www.native-instruments.com/fileadmin/ni_media/downloads/pdf/SineSync.pdf | Full text (not peer-reviewed) | BLEP handles saw, pulse and triangle but fails for the sine. |
| R22 | J. D. Parker, V. Zavalishin, E. Le Bivic, "Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time Convolution," DAFx-16 | https://dafx.de/paper-archive/details/vem_XXF5qBbfiWOH2RVVAA | Abstract | Waveshaping aliases, and oversampling is the usual fix. A continuous-time formulation reduces aliasing markedly. |
| R23 | S. Bilbao, F. Esqueda, J. D. Parker, V. Välimäki, "Antiderivative Antialiasing for Memoryless Nonlinearities," *IEEE SPL*, 2017 | https://core.ac.uk/download/322479137.pdf | Full text (volume and pages not confirmed) | Higher-order ADAA. Oversampling costs operations, and ADAA can attenuate high frequencies. |
| R24 | F. Esqueda, S. Bilbao, V. Välimäki, "Aliasing Reduction in Clipped Signals," *IEEE Trans. Signal Process.* 64(20):5255–5267, 2016 | https://www.pure.ed.ac.uk/ws/files/26997332/07499828.pdf | Full text | Oversampling is the standard approach, but the measured gains (about 9–13 dB) leave residual aliasing. |
| R25 | F. Esqueda, H. Pöntynen, J. D. Parker, S. Bilbao, "Virtual Analog Models of the Lockhart and Serge Wavefolders," *Applied Sciences* 7(12):1328, 2017 | doi:10.3390/app7121328 | Full text | Wavefolders alias, and "high oversampling factors are usually necessary". |
| R26 | J. Kahles, F. Esqueda, V. Välimäki, "Oversampling for Nonlinear Waveshaping: Choosing the Right Filters," *JAES* 67(6):440–449, 2019 | doi:10.17743/jaes.2019.0012 | Full text | Oversampling reduces reflected content but does not remove it. Results depend strongly on the resampling filters. |
| R27 | D. Goldberg, "What Every Computer Scientist Should Know About Floating-Point Arithmetic," *ACM Computing Surveys*, 1991 | https://docs.oracle.com/cd/E19957-01/816-2464/ncg_goldberg.html | Partial | Rounding error is bounded by machine epsilon. Basic IEEE operations agree bit for bit across conforming machines. |
| R28 | M. J. Corden, D. Kreitzer, "Consistency of Floating-Point Results using the Intel Compiler," Intel, 2018 | https://intel.com/content/dam/develop/external/us/en/documents/pdf/fp-consistency-121918.pdf | Full text (vendor document) | FMA can differ in the last bit, or by much more under cancellation. Reassociation and vectorisation change rounding. Disable FMA for reproducibility across processors. |
| R29 | D. H. Ahn et al., "Keeping Science on Keel When Software Moves," *CACM* 64(2), 2021 | doi:10.1145/3382037 | Full text | Compiler optimisations, including FMA and reordered reductions, cause unexpected floating-point differences. Lower local error does not guarantee lower global error. |
| R30 | R. Radna, "Dynamic Stochastic Wavetable Synthesis," DAFx23 | https://www.dafx.de/paper-archive/2023/DAFx23_paper_74.pdf | Full text | 64-harmonic tables avoid aliasing up to about 344.5 Hz at 44.1 kHz. Linear interpolation adds its own aliasing. |

## 2. Decisions: what is established and what is ours

### D1. Morph phase rule (shortest arc, positive-direction tie zone)

**Established**
- Principal-value phase differences and unwrapping by the "a jump above π is a wrap" convention (R1, R10).
- Phase interpolation between frames in sinusoidal modelling (R2).
- Complex (real/imaginary) interpolation as an alternative to phase interpolation (R10).

**Ours**
- Shortest-arc interpolation between two static single-cycle frames.
- The positive-direction tie rule and its tolerance.

No source found covers morph phase between static wavetable frames. Morphing papers either drop phase (R4, R5) or deal with moving sinusoids (R2, R3), so this appears to be a genuine gap in the literature.

**Risks to test**
- The tie rule makes A→B differ from the reverse of B→A.
- A polarity-inverted pair puts every harmonic exactly π apart.
- A perturbation just outside the zone still flips direction: the discontinuity is moved, not removed. Our boundary study measures this.
- Linear morph position is not perceptually linear (R5).

### D2. Phase reliability gating

**Established**
- Phase-estimate variance scales as 1/SNR (R6, R7; qualitative form only). This matches our σ ≈ noise / amplitude model.
- Treating phase below a relative magnitude threshold as unreliable has direct precedent (R8, R9).

**Ours**
- The constants 1e-5, 1e-4 and 1e-3.
- The log-scale crossfade.
- Crossfading as complex numbers instead of randomising phase as R8 and R9 do.

The literature uses very different thresholds (10⁻¹ and 10⁻¹⁰), so there is no standard value to adopt.

**Risk** *(ours)*: one 16-bit step is 2⁻¹⁵ ≈ 3.05e-5 of full scale, which is above the 1e-5 noise term. Tables built from 16-bit user audio have a noise floor set by input quantisation. Test with 16-bit-quantised sources.

### D3. Bass phase alignment

**Established**
- Rotating harmonic k by k·shift is an exact time shift (R11).
- Relative phase between components is what matters perceptually (R1, vertical coherence).

**Ours**
- The −π/2 target and the restriction to bass recipes.

**Risk**: a weak fundamental gives a noisy alignment shift. This is the failure mode we found in Milestone 1 (the Mac/Linux 2-LSB sample). Gate the alignment by fundamental reliability.

### D4. Double precision for cross-platform agreement

**Established**
- FMA and reassociation are documented sources of differences in the last bit and beyond (R28, R29).
- Basic IEEE operations are reproducible (R27).

**Ours**
- The ±1 16-bit step target.
- The claim that double precision achieves it. No source guarantees agreement after quantisation, because a value near a rounding boundary can still flip one step.

We measure the worst case across platforms instead of assuming it. R28 recommends disabling FP contraction for reproducibility; whether to add `-ffp-contract=off` is a reviewer decision.

### D5. Hard sync via analytic Fourier series, then the fold at 8× oversampling

**Established**
- Naive hard sync aliases (R16, R19, R20).
- Fourier-series treatments of sync exist (R18, R19). R19 is close prior art: it maps free-running coefficients to synced ones and resynthesises below Nyquist. We should compare against it.
- Sine sync needs special care (R20, R21).
- Oversampling, including 8×, reduces but does not eliminate waveshaper aliasing (R24, R26). ADAA is a recognised alternative (R22, R23, R25).

**Ours**
- Closed-form integration of piecewise-linear segments for saw, square and triangle, truncated at the table's harmonic limit.
- The 2048-point oversampled frame for the fold.

**Risk** *(ours)*: content folded above harmonic 1024 of the oversampled frame lands back on harmonic bins. It stays harmonic but is wrong. Measure the energy above the table's limit as fold gain rises.

### D6. Band-limited tables and harmonic profiles

**Established**
- Band-limited wavetables are the practical bandlimited approach (R15).
- A fixed harmonic count is alias-free only up to a certain fundamental: 64 harmonics up to about 344.5 Hz at 44.1 kHz (R30).
- Interpolated playback adds its own error (R13, R30).

**Ours**
- The raised-cosine taper and the 16/32/64/127 profile set.
- Scaling R30 to 127 harmonics gives about 173.6 Hz *(ours)*. Above that the Osiris (or any player) must band-limit or alias. The profiles exist to give a choice here.

### D7. Nonlinear processing

All of these are established (R22–R26):
- Waveshaping, clipping and folding alias.
- Oversampling is standard but incomplete.
- Filter choice matters.

### D8. Wavetable synthesis generally

**Established**: the basics (R10, R12, R13, R15, R30).

**Gap**: no peer-reviewed analysis of phase handling in frame-to-frame wavetable morphing was found.

## 3. Searched but not cited

These were found only second-hand or could not be read, so they support no claim here:

- Flanagan & Golden 1966; Dolson 1986 — known only through a bibliography.
- Brandt 2001, "Hard sync without aliasing" — known only from the reference lists of R16 and R19.
- Schatzman 1996 — metadata only.
- Higham, *Accuracy and Stability of Numerical Algorithms*, FFT error bound — not visible.
- Massie on wavetable sampling — not found.
- Schattschneider & Zölzer on oversampling — not found.
- The exact Cramér–Rao phase formula — only the 1/SNR scaling is used.
- Compiler FP-contraction defaults (Apple clang vs gcc) — not checked.

Citation note: the third author of the DAFx-16 paper (R22) is Efflam **Le Bivic**.

## 4. Follow-up tests this review asks for

These are added to the Milestone 2 work. Results go in `docs/wavpak/milestone-2/`.

1. **Polarity inversion.** Morph a table into its own negative. Every harmonic sits exactly at π, inside the tie zone, so the result must be deterministic.
2. **16-bit sources.** Run the reliability gate on 16-bit-quantised source tables and check the v2 cross-platform target still holds.
3. **Weak fundamental in bass alignment.** Check the alignment shift is stable when the fundamental is faint.
4. **Fold energy above the table limit** as fold gain rises (D5 risk).
5. **R19 comparison** for the sync rewrite (item 6).
