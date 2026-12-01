# Osiris hardware measurement procedure (Phase 2)

This procedure measures the module behaviour that no public documentation describes (`PROPOSAL.md` §1–§7):
- which knob selects the file and which the wave;
- how a voltage becomes a position;
- what happens at the ends of each axis;
- how neighbouring waves and files are interpolated;
- how a 256-sample cycle is played back;
- whether harmonic-ladder tables give the pitch they should.

Until these results are in a hardware profile, the app labels its 32 × 32 preview "software approximation" and its export mapping "unverified".

You can run it while development continues. Nothing here changes the module, and the diagnostic pack uses only sines synthesised by our own tool.

## 1. Make the diagnostic pack

```
make diagnostic-wavpak                 # writes build/diagnostic-wavpak/Osiris/A..D and manifest.json
python3 tools/hardware/analyse.py selftest build/diagnostic-wavpak   # checks the analysis on simulated recordings
```

`manifest.json` lists every file's content: its partials (harmonic, amplitude and phase per wave) and a PCM hash.

| Bank | Purpose | Files |
| --- | --- | --- |
| A | Orientation, file-to-coordinate mapping, axis ends, crossfade law | Every wave has a fundamental (0 dB), a **file marker** at harmonic 2 + file index, and a **wave marker** at harmonic 40 + wave index. Both markers are at −12 dB. |
| B | Interpolation and playback | B1 sine/inverted, B2 sine/quadrature, B3 reference, B4 harmonic 1/2 alternating (wave axis); B5–B8 inverted and quadrature pairs on the file axis; B9–B11 single harmonics 100, 127 and 64; B12 full-bandwidth saw; B13 silence then sine; B14 level staircase (−1 dB per wave); B15–B32 marked reference sines |
| C | Harmonic pitch | C1–C7 rungs ×1, ×2, ×3, ×4, ×5, ×6, ×8; C8 ladder across the wave axis (shared phases); C9 the same with random phases (control); C10–C13 the same timbre at 16, 32, 64 and 127 harmonics; C14–C17 sines at 0°, 90°, 180° and 270° (sub phase) |
| D | XY continuity | A smooth landscape (Analogue Morph), written X = file, Y = wave |

Back up your card, then copy the pack's `Osiris` folder to the card root. Hold the bank button until the LEDs show the SD card banks, as for any WavPak.

## 2. Equipment and settings

- An audio interface recording at 96 kHz/24-bit (48 kHz works, but limits M4). Record the main output; for M6, record the sub output on a second channel.
- A steady voltage source for Wave X and Wave Y: a precision voltage module, a MIDI-to-CV interface, or a DC-coupled interface output. Check each voltage with a multimeter at the jack.
- Module settings: Timbre Amount 0; Fidelity fully clean; sub mix 0 (except M6); VCA open and Decay off, or held by a gate.
- Set V/Oct so a B3 sine plays at 110.0 Hz (check with a tuner).
- Note the firmware version, the knob positions and the date.

## 3. Recording, and the steps file

Hold each setting for about 2 seconds. Write one row per setting in a CSV with this header:

```
start_s,end_s,bank,file,test,x_volts,y_volts,note_hz,setting,comment
```

For example, `12.0,14.0,A,,M1-X,-3.2,0.0,110,knob X at 12 o'clock,`. A spreadsheet works; timings to about 0.1 s are enough, because the first 0.25 s of each step is skipped.

Analyse:

```
python3 tools/hardware/analyse.py analyse recording.wav steps.csv build/diagnostic-wavpak results/
```

This writes `results/steps.csv` (per step: f0, level, marker positions, harmonics 1–64 in dB, inharmonic energy, pitch multiple) and `results/summary.txt`.

## 4. Measurements

| ID | Bank and setting | Steps (test label) | What the analysis reports |
| --- | --- | --- | --- |
| M1 | Bank A; X knob at 12 o'clock | X CV from −5 to +5 V in 0.1 V steps, Y fixed (`M1-X`); then Y swept, X fixed (`M1-Y`). Continue 0.5 V past each end if your source allows. Repeat with the knob fully left and fully right. | Which knob moves the file marker and which the wave marker: **orientation**. Position against voltage (slope, offset, R²): **file-to-coordinate mapping**. Whether the ends clamp or wrap: **boundary behaviour**. |
| M2 | Bank A, near a boundary | 0.01 V steps across one marker change on each axis (labelled `M1-X` / `M1-Y` too) | **Crossfade law**: linear amplitude, equal power or stepped, from the two neighbouring markers' levels |
| M3 | Bank B1/B2 (wave axis), B5–B8 (file axis) | Each pair's reference and midpoint (`setting` = `reference` / `midpoint`, test `M3-…`) | The midpoint level against the reference. A time-domain crossfade gives about −∞ dB (inverted) and −3 dB (quadrature); a spectral morph gives about 0 dB. This decides whether the app's crossfade-dip metrics apply. |
| M4 | B9–B12 and C10–C13 | f0 = 110, 440, 880 and 1760 Hz (`M4-…`, with the file in `setting`) | Inharmonic energy (aliasing and images) against pitch and harmonic count: the effective rate and in-cycle interpolation |
| Ladder | C1–C7 | One step each (`ladder`, `setting` = `x1` … `x8`) | The measured pitch multiple per rung (**harmonic pitch accuracy**) |
| M6 | C1–C7 and C14–C17, sub mix up, sub out recorded | Each sub waveform (`M6-…`) | Sub frequency against the perceived pitch; the sub's phase against the main wave |
| M7 | B3 and B14 | Fidelity 0, 25, 50, 75 and 100 % (`M7-…`) | Resolution and rate at each Fidelity setting |
| M8 | Bank D | Slow LFO on X, then Y (0.1, 1 and 10 Hz); listen and record | Clicks, steps or dips while scanning a smooth landscape |

## 5. What the analysis can and can't conclude

- The `selftest` command simulates four modules: X = file or X = wave, combined with linear, equal-power or stepped crossfades. The analysis recovers each one. These are the positive and negative controls for the method.
- The analysis reports fit quality (R², coefficients of variation) with every conclusion. A result with a poor fit is reported as such; it is not rounded to a hypothesis.
- **The results don't establish exact emulation.** They set the app's hardware profile: orientation, voltage law, end behaviour and crossfade law. The preview stays labelled an approximation until a separate comparison of recordings against the software preview is within tolerance (`PROPOSAL.md` §8.5).

## 6. Please send back

- `recording.wav`, `steps.csv` and the `results/` folder;
- firmware version, voltage source and interface;
- anything you heard that the numbers don't show (clicks, zipper noise, level jumps).
