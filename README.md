# WavPak Milestone 4: example generated WavPaks

These packs were made by the bank engine on `dev/wavpak-phase1`, using `tools/research/pack_study.cpp` with the default seed. They are for independent review (review response 05).

Each folder is laid out as an Osiris card. `Osiris/A` to `Osiris/D` hold 16-bit, 44.1 kHz, 32-wave WAV files, named and converted exactly as the card exporter does it (libsndfile's PCM conversion is reproduced sample for sample). Each folder also has:

- `provenance.txt`: one line per table, with the seed, recipe or source, every parameter, and the attempt that was accepted.
- `statistics.txt`: requested, accepted and failed tables, candidates, rejections, per-bank recipe counts, warnings, and the full profile.

| Pack | Made from | Tables |
| --- | --- | --- |
| `TG_Jungle_DnB_Vol1` | The default profile (specification section 7), random synthesis | 126 of 128. Two bank A slots (Reese, Sub) found no candidate that passed the provisional near-duplicate check in 8 attempts. They are reported and left empty, not filled with a relaxed threshold. |
| `One_Source_Analogue` | Every bank from one captured source (three MOTM-300 waves from `catalog/`), mutation at subtle (A), moderate (B, D) and aggressive (C) | 89 of 128. Subtle mutations of one three-wave source are genuinely near-duplicates, so the unresolved slots are mostly in bank A. |
| `Four_Sources_Mixed` | A: a version 2 Reese source mixed with Neuro, Talking and Sub synthesis. B: hybrid from the analogue source. C: aggressive mutation of a four-wave Bell range. D: subtle mutation of `banks/ROM A.wav` waves 1–32 | 106 of 128 |

Unresolved slots leave gaps in their banks. The app will let the user accept the best candidate, change the settings, or leave the slot empty (the review asks for the user to decide).
