# WavPak Phase 1, Milestone 5 evidence

From CI run 46643614986 on `7c19e7e` (branch `dev/wavpak-phase1`).

- `macos-1024x653/`: the automated Generate WavPak GUI run on Apple Silicon (macos-15), at the runner display's limit (the app's default window). 16 screenshots and `wavpak-gui-report.txt`.
- `macbook-<size>/`: the same run on Linux (Xvfb, Mesa) at MacBook sizes 1280x800, 1440x900, 1512x982 and 1728x1117.
- `example-wavpak.zip`: the 128-file WavPak the Apple Silicon GUI run exported through the SD Card page's export dialog (`Osiris/A`-`D`), with the `.osiriscard` project holding its session. Bank A: random synthesis (A1 is the locked demo table); B: random synthesis; C: Moderate variations of a table pulled from the editor; D: Hybrid from the same table.

Screenshot order: 01 SD Card button, 02 window, 03 four-bank configuration, 04 Pull from Editor, 05 source preview, 06 mutation controls, 07 advanced DSP, 08 progress, 09 completed pack, 10 unresolved slots, 11 audition, 12 commit confirmation, 13 SD Card page with the pack, 14 export dialog, 15 export summary, 16 after Undo Commit.
