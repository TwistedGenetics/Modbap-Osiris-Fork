#pragma once

/** Genetic source mutation (WavPak Phase 1, item 11).

Builds a new wavetable from a source snapshot by mutating its harmonics along smooth trajectories across the table, never
by randomising each wave on its own. The source is only read. Everything is generator version 2: double-precision
analysis and synthesis, the shared phase rule (wt::interpolateHarmonic), and seeds from seeds::derive.

How a table is made (docs/wavpak/ALGORITHMS.md section 8 has the details and the reasoning):
1. Baseline. The source waves are placed across the output table (evenly, first to last) and the waves between them are
   filled by the version 2 spectral morph. A one-wave source fills the whole table. The baseline is "the source" for
   every later step: at the source's own positions it's the source's samples exactly.
2. Mutation. Each baseline wave's harmonics (1..127) go through the operations below, each driven by smooth random
   curves over the table position u = 0..1. `movement` sets how much those curves change across the table: 0 applies
   one mutation throughout, 1 lets it evolve.
3. Preservation. The output wave lies `preservation` of the way from the mutated wave back to the baseline wave along
   the version 2 spectral morph (levels interpolated linearly, phases by the shared rule), plus that fraction of what the
   harmonic analysis can't represent (DC, the 128th harmonic, rounding). At 1 the output is the baseline's samples,
   copied exactly; at 0 it's the mutated wave.
4. Protection. Protected harmonics and the fundamental keep the baseline's level and phase exactly. Protected waves are
   copied exactly, and preservation rises smoothly to 1 towards them, so scanning past them stays smooth.
5. Level (`gain`).
   SOURCE_LEVEL (the default): as SOURCE_RMS, then, if any wave would pass the source table's peak, one gain for the
     whole table brings it back (faded to 1 at exactly kept waves, so levels stay smooth). The gain is reported in the
     notices: protected harmonics are then that much lower than the source, by the same amount on every wave.
   SOURCE_RMS: each changed wave's harmonic energy is brought back to its baseline wave's by scaling only the unprotected
     harmonics, so protected harmonics (the fundamental by default) keep their exact level and phase. A wave that then
     passes full scale is reported, not scaled.
   SOURCE_PEAK: each changed wave to its baseline wave's peak. Protected harmonics keep their level relative to their
     wave, but the fundamental's level can move from wave to wave as the shape (crest factor) changes.
   NORMALISED: every changed wave to gen::PEAK.

Settings that would force a protected wave, harmonic or source level to change (a fundamental floor with the fundamental
protected, normalisation with exact waves, a bandwidth below a protected harmonic, and so on) are reported by
conflicts() and generation refuses them: protection is never overridden silently. */

#include "generator.hpp"
#include "snapshot.hpp"

#include <stdint.h>
#include <string>
#include <vector>

namespace evo {

struct Mutation {
	// Operation strengths, 0..1 (0 is off). What 1 means is given for each.
	float amplitude = 0.f; // each harmonic's level wanders by up to +-12 dB (its own smooth curve)
	float phase = 0.f;     // each harmonic's phase relative to the fundamental turns by up to +-pi
	float envelope = 0.f;  // a smooth spectral envelope (four cosine terms over log frequency), up to +-12 dB
	float tilt = 0.f;      // spectral tilt, up to +-6 dB per octave
	float addRemove = 0.f; // up to 30% of harmonics fade out, and up to 30% of the silent ones fade in
	float formant = 0.f;   // three resonant peaks, up to +18 dB
	float nonlinear = 0.f; // drive into an oversampled sine fold, gain up to 4
	float movement = 0.5f; // 0: the same mutation across the whole table; 1: it evolves freely from wave to wave
	// Hybrid synthesis: the mutated source blended with a version 2 generator recipe along the spectral morph
	float hybrid = 0.f;    // how far towards the recipe (at the table's end when movement > 0)
	gen::Type hybridType = gen::REESE;

	float preservation = 0.5f;           // 1: the source exactly; 0: fully mutated (see above)
	bool protectFundamental = true;      // harmonic 1 keeps the baseline's level and phase
	std::vector<int> protectedHarmonics; // more harmonics kept as they are (1..127)
	bool protectKeyframes = false;       // the snapshot's keyframe-marked waves are copied exactly
	std::vector<int> protectedWaves;     // more source waves (0-based, in the snapshot) copied exactly
	enum Gain { SOURCE_LEVEL, SOURCE_RMS, SOURCE_PEAK, NORMALISED };
	Gain gain = SOURCE_LEVEL;            // see 5. above

	int waves = 32;               // output table length, 1..64
	int bandwidth = 127;          // highest harmonic the mutation may produce (protected and preserved content excepted)
	float fundamentalFloor = 0.f; // as gen::Params::fundamentalFloor; needs the fundamental unprotected
	uint64_t seed = 0;            // deterministic: the same source, settings and seed give the same table
};

/** Starting points for the three mutation depths (the seed and protections are left at their defaults) */
Mutation subtle();
Mutation moderate();
Mutation aggressive();

struct Result {
	std::vector<float> table;          // waves x 256
	std::vector<int> sourcePositions;  // where each used source wave sits in the table
	std::vector<bool> exact;           // per output wave: copied from the source unchanged
	std::vector<std::string> notices;  // things the user should know that didn't stop generation
};

/** Settings that can't all be honoured with this source. Empty means mutate() will run. */
std::vector<std::string> conflicts(const snap::Snapshot &source, const Mutation &m);

/** Generates the table. Returns false, with the reasons in `problems`, if the source is invalid or the settings conflict
(conflicts()). Never changes `source`. */
bool mutate(const snap::Snapshot &source, const Mutation &m, Result *out, std::vector<std::string> *problems);

/** Where the source waves go in a table of `waves`, and which source waves are used (all of them unless the source is
longer than the table, when an even spread is taken) */
void placement(int sourceCount, int waves, std::vector<int> *used, std::vector<int> *positions);

} // namespace evo
