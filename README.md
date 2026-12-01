# WavPak Phase 1: Milestone 6 and OS-022 evidence

From CI run 46661330734 on `c282b35` (branch `dev/wavpak-phase1`), plus the fixture package generated locally on Linux with `make build/make_fixtures`. It is byte-identical to the CI Linux package on the same platform.

- `fixtures/`: the DSP-Lab fixture package. `manifest.json`, `wav/`, `f32/` and `packs/` (Linux x86-64). See `tools/fixtures/FIXTURES.md` on the branch.
- `fixtures-validation.txt`, `fixtures-cross-platform.json`: CI validation of both platforms' packages, the Mac/Linux comparison, and the corrupted-copy control.
- `audio/macos-audio-only/`: the OS-022 audio-path tests on macOS. Each capture is a WAV of the audio callback's output; `measurements.csv` holds the measurements, and `sdl-disk-stream.f32.gz` is the device stream recorded by SDL's disk output (float32 mono, 44.1 kHz). The device stream restarts when the test reopens the device.
- `audio/macos-full-run/`: the same tests inside the full GUI run (after a generated pack is committed, and after the project is reopened).
- `audio-test-report-macos.txt`, `wavpak-gui-report-macos.txt`: the reports.
- `screenshots/`: the SD Card audition at 1024x653 (macOS CI display) and 1440x900, and the profile library.
- `example-wavpak.zip`: the pack the macOS GUI run exported, with its project.
