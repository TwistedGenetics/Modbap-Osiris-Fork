# Generate WavPak — user guide (development build)

A WavPak is a full Osiris card: four banks (A–D) of 32 wavetables, each 32 waves of 256 samples. The Generate WavPak window makes one from random synthesis, from your own waves in the editor, or from both, and lets you review everything before anything touches your card layout.

This is a **development build** from the `dev/wavpak-phase1` branch, for testing. It is not a release.

## Install the development build (Apple Silicon Mac)

1. Download `OsirisEdit-1.1-mac-arm64.zip` from the CI run's artifacts (`OsirisEdit-macos-arm64`), or from the `ci-results/dev/wavpak-phase1` branch.
2. Unzip it. You get `OsirisEdit/OsirisEdit.app`.
3. The app is ad-hoc signed, not notarised, so macOS will refuse to open it the first time. Either right-click the app, choose **Open** and confirm, or run this once in Terminal:

       xattr -dr com.apple.quarantine /path/to/OsirisEdit.app

4. Open the app. Before testing, save a project of any card layout you care about.

## Open the window

Go to the **SD Card** page and click **Generate WavPak...** (top right, highlighted). The window fills the app; nothing on the card changes until you click **Commit to Card**.

The window has three columns and an action bar:

- **Source** (left): Pull from Editor and your captured sources.
- **Bank** (middle): tabs A–D, each bank configured on its own.
- **Staged pack / The card** (right): the 4 × 32 grid, the selected slot, unresolved slots, and the audition panel.
- **Action bar** (bottom): fill mode, Generate, progress and Cancel, and Undo Commit / Discard / Commit to Card.

## Pull from Editor

1. Choose what to take: **Table** (every wave), **Wave** (the selected wave), **Range** (the selected waves) or **Keyframes** (the waves marked as keyframes).
2. Choose **As heard** (after the editor's effects, what you hear and export; the default) or **Raw** (before the effects).
3. Click **PULL FROM EDITOR**.

The waves are copied into a source; the editor is only read, never changed. The source shows its name, wave count, scope, representation, a waveform strip (keyframes marked) and a fingerprint.

- **Refresh from Editor** takes the same waves again after you've edited them.
- **Clear Source** removes it (banks that used it go back to Random).
- **Audition Source** plays it.
- **Use for banks A B C D** assigns it to any combination of banks; **All 128 From This Source** assigns it to every bank. Each bank can also pick any captured source from its own Source list, so every bank can have a different source.

## Configure a bank

- **Generate this bank**, its name, and how many **Tables** (1–32).
- **Starting profile**: one of the 24 built-in profiles, or a custom one. Click **Apply** to load it (the bank keeps its source). **Copy to All** copies this bank's settings to the other banks. **Save Profile** saves the bank as a custom profile under the name you type; custom profiles are kept in the project.
- **Generation**: Random, Exact source, Subtle, Moderate, Aggressive, Experimental, Hybrid or Custom. Source modes add a Source list and a **Tables from the source** slider (the rest come from the recipes).
- **Recipes and weighting**: exact counts or weights per recipe, add or remove recipes, **Ranges** for brightness, movement, grit and keyframes, **Fit Counts** to make counts add up, and **Shuffle slot order**.
- **Diversity**: Off, Related, Balanced, Diverse, Strict or Custom. **Reject exact duplicates** is separate and isn't changed by the presets. **Prioritise similarity to the source** keeps variations close to the source (Related turns it on). Thresholds are never relaxed for you.
- **Mutation** (source modes): strength, preservation and hybrid ranges, and the eight operations (harmonic amplitude, relative phase, spectral envelope, tilt, add/remove, formants, nonlinear, movement). Moving an operation switches the bank to Custom.
- **Advanced DSP**: bandwidth, normalisation (synthesised tables), fundamental floor, protect the fundamental, protect keyframes, protected harmonics (type e.g. `2, 3, 5`), gain (source level, RMS, peak, normalised), movement override, vintage (synthesised tables), candidates per slot, and the quality limits.

Problems that would stop a bank are listed in red at the bottom of its panel.

At the top: the pack name, the **Master seed** (type one, or **Randomise Seed**), **Cross-bank diversity**, and **Load Vol. 1 Pack** (the Jungle & DnB Vol. 1 layout, keeping your seed and sources). The same seed and settings always give the same pack.

## Generate

1. Choose the fill mode:
   - **Replace (except locked)**: every slot of the banks you generate.
   - **Empty slots only**: the default when the card already has tables, so existing tables are protected.
   - **Selected slots**.
2. Lock any slot you want kept: right-click it in the grid, or select it and click **Lock Slot**. A locked slot shows a diamond.
3. Click **Generate All 128**, **Generate Bank X** or **Generate N Selected** (shift-click slots in the grid to select several).

The progress bar shows the run; **Cancel** stops it and keeps nothing from that run. Generated tables appear in the grid in the accent colour; the card itself hasn't changed yet.

## Unresolved slots

A slot is unresolved when none of its candidates passed. The grid shows it in **amber** if its candidates were rejected only for being too similar, and in **red** if no candidate passed the quality checks. The slot details say which: "Similarity: ..." in amber, "Failed check: ..." in red.

For unresolved slots you can:

- **Retry Unresolved**: new candidates.
- **Retry Stronger**: new candidates with 25% stronger mutation.
- **Relax Diversity**: one step looser for the banks involved (you'll see what changed); then retry.
- **Accept Best Valid**: take the best candidate that passed every quality check and was rejected only for similarity. A candidate that failed a quality check is never offered.
- **Regenerate Slot** or **Regenerate Bank** (on the selected slot).
- **Leave Them Empty** (they keep whatever the card had).
- **Cancel Generation** (discard everything staged).

## Audition

Select a slot in the grid. The audition panel plays it through the app's normal audio output.

- **B: Generated / A: Source** switches between the table and the bank's source.
- **Play / Stop**, **Pitch**, **Position** (which wave), **Auto-scan** and **Scan speed** (sweeps through the table), and **< Prev / Next >** to step through the tables.
- Three views: the current wave, a waterfall of the table, and its harmonic spectrum (harmonics 1–64).

## Commit, undo, save

- **Commit to Card** puts the staged pack on the SD Card page as one change. If it replaces tables already on the card, it asks first. Banks without a pack name get the bank's name.
- **Undo Commit** puts the card back exactly as it was. The SD Card page's Undo also works.
- **Discard** throws the staged pack away.
- **Save Project...** on the SD Card page now also saves the WavPak session: sources (bit for bit), bank settings, seed, locks and custom profiles. **Open Project...** restores it, so you can regenerate later.

## Audition on the SD Card page (OS-022)

You can listen to any table on the card without opening it in the editor. Select a slot; the **Audition** panel under the slot's picture plays it.

- **Play / Stop**, **< Prev / Next >**: step through the filled slots of all four banks while it plays.
- **Pitch** and **Fine** (cents), **Position** (which wave), **Volume**.
- **Scan** with **Speed** and **Forward / Backward / Ping-pong**: sweeps through the table.
- **Play when a slot is selected**: start playing as soon as you click a slot.
- The **level meter** shows what is actually being sent to the output.
- The **status line** says what is playing, or why nothing is:
  - "Empty slot";
  - "Invalid waveform data";
  - a device problem.

While the SD Card page is shown, the Play button at the top of the window also plays the selected slot. On other pages it plays the editor's table, as before. **Audio Output** in the menu bar shows the current output and its status, and lets you pick a device or go back to the system default. If you unplug the device in use, the app moves to the default device.

The audition is a software preview of the table. It is not an emulation of the Osiris module's own oscillator: what you hear on the module can differ in interpolation and aliasing.

**Please check this by ear:**
1. Select a few slots in each bank and press Play, using built-in speakers, headphones and, if you have one, a USB interface.
2. Report anything silent, glitchy or wrong, with the slot and the Audio Output menu's status line.

## OSIRIS INTELLIGENCE (Phase 2, development)

Choose **OSIRIS INTELLIGENCE** at the top of the Generate WavPak window. It treats one bank as a single 32 × 32 landscape: 32 files of 32 waves, which the Osiris explores with Wave X and Wave Y. Choose **Standard** to return to the Phase 1 window. Nothing in Standard has changed.

1. **XY Designer** (middle column).
   - Pick a preset and press **Load Preset**, then choose the bank (**Into**) and a seed.
   - For each axis, choose how it behaves:
     - **Open**: the ends don't meet.
     - **Circular**: the last position leads back to the first.
     - **Mirrored**: out and back; both ends sound the same.
     - **Stepped**: plateaus with deliberate jumps.
   - Give the axis parameters with **Add Parameter to X / Y**. Each has a start and end, a range and offset, a curve (Linear, Exp, Log, S, Steps) and Reverse.
   - **Base values** sets every parameter where no axis drives it. **Spectral character** sets the bandwidth, the level (bank or wave peak), the evolution scale and the harmonic ladder.
2. **Protected anchors.**
   - Capture a source with **Pull from Editor** (left column): a table, a wave, a range or keyframes.
   - Choose **One wave**, **Along a row** or **Along a column**, then **Add Anchors**.
   - Anchors are written exactly as captured. The landscape is filled between them and processed less and less towards each one:
     - **Processing radius** sets how far that takes;
     - **Source preservation** sets how much of the anchors' own sound is kept everywhere;
     - **Smooth** suits single waves, **Laplace** suits whole rows or columns.
3. **Hardware profile.** Choose whether X selects the file or the wave, and optionally reverse either order. This mapping is **unverified**: nobody has published which knob picks the file, so keep it as it is until the measurement in `docs/phase2/HARDWARE_MEASUREMENT.md` has been done.
4. **Generate Landscape into Bank …** writes the 32 files into the staged card. Locked slots are kept, and nothing reaches the card until **Commit to Card**. **Discard** and **Undo Commit** work as in Standard.
5. **32 × 32 bank map** (right column).
   - Eight heatmaps: fundamental strength, brightness, spectral complexity, RMS, morph continuity, high-frequency energy, waveform similarity and harmonic pitch. Abrupt edges are drawn in red, deliberate steps in grey.
   - Hover over a cell to see its card file and wave. The continuity summary lists diversity, coherence, abrupt transitions and the worst crossfade dip.
   - **Analyse Staged Bank** and **Analyse Card Bank** analyse any bank, including imported ones.
6. **32 × 32 preview.** This is a separate mode from the editor's 8 × 8 Grid XY View, which still works as before.
   - Press **Play**, then click or drag on the map, or use the X and Y sliders.
   - **Bilinear crossfade** and **Nearest cell** are two **software approximations**. How the module itself interpolates hasn't been measured, so this is not an Osiris emulation.
   - **X CV / Y CV** simulate modulation: sine, triangle, saw, sample & hold, random walk or envelope, each with its own rate, depth and offset. **Circular movement** traces a circle.
   - **Hear: Nearest anchor** compares a position with the source it came from.

Projects save the designer, the mapping and a record of every committed landscape bank. A reopened project can make each bank again exactly.


**Added in Phase 2 report 2 and report 3** (all in OSIRIS INTELLIGENCE):
- **Source Transition** (designer): how far your anchors' sound reaches into the bank. Options are Original, Soft, Medium, Deep, Adaptive and Custom, with a curve, influence radius per axis, source influence, Preserve fundamental and Protect source gain. Use **Compare: Before** on the map to see and hear the result without transitions.
- **Genetic mutation (Phase 1 engine)**: the Standard window's mutation engine, run down each column. Set its strength with the Genetic mutation parameter.
- **Spectral character**: Deep to Experimental profiles, a Target Timbre Mode (each explains itself and is untested on the module), odd/even balance, smoothing, fundamental floor, and a highest note for register-aware bandwidth.
- **Harmonic Ladder**: layouts, one-click assignment to X or Y, and a report per rung (harmonics kept, highest clean note, the sub's interval below it).
- **Sweet Spot Finder** (map): show smooth regions, right-drag to select, and **Use Selection as Source**.
- **Intelligent bank sorting** (map): nine orders. Sorting moves whole tables only. Coherent landscapes are refused unless you allow it, and Commit, Undo and **Redo Commit** work as usual.
- **Load / Save Profile File**: for example the `suggested.xyprofile` that `tools/phase2/reference_analysis.py` makes from a WavPak you own.

**Things to listen for on the module:**
- Does turning X move between files or between waves?
- Are there clicks or steps while sweeping?
- Do the preset banks sound smooth?

The diagnostic pack (`osiris-diagnostic-wavpak.zip` on the `ci-results/dev/osiris-phase2` branch) is designed to answer the first two questions with a recording.

## Export to the SD card

Exporting is unchanged and stays on the SD Card page: **Export to SD Card...**, choose the card or a folder, and choose what to do with an existing Osiris folder (back it up, or merge). Nothing is ever written to a card automatically. A complete WavPak is 128 files: `Osiris/A` to `Osiris/D`, 32 files each, named `Osiris_<bank>_<pack>_<n>.wav`, 16-bit PCM mono 44.1 kHz, 8,192 samples (32 waves × 256).

## Test checklist for this build

1. Open the window from the SD Card page; check the four bank tabs.
2. Load a table in the editor, click PULL FROM EDITOR, audition the source.
3. Assign it to banks C and D; set C to Moderate and D to Hybrid.
4. Generate all 128; try Cancel once, then generate again.
5. Handle any unresolved slots; audition a few tables, A/B against the source.
6. Commit; check the SD Card page shows 128 tables; Undo Commit; Commit again.
7. Save the project, reopen it, open the window: the sources and settings are back.
8. Export to an empty folder (not your card) and check the 128 files; then try the card.

Please report anything that looks wrong, with a screenshot and, if possible, the project file.
