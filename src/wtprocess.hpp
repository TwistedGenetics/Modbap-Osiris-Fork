#pragma once

/** Wavetable processing shared by the editor, the SD Card page and batch processing:
Cycle and Normalize (the exact maths the editor uses), blank-wave detection, and filling blank runs
by morphing between their neighbours. No UI, no file I/O. Tests: tests/process_test.cpp. */

#include <string>
#include <vector>

namespace wt {

static const int WAVE = 256; // samples per wave

/** A wave is blank if its peak is below this level (-60 dBFS) */
static const float BLANK_DB = -60.f;
float blankThreshold();
bool isBlank(const float *wave);

/** The editor's Cycle: tilts the wave so its end lines up with its start. In-place, one wave. */
void cycleWave(float *wave);
/** The editor's Normalize: rescales the wave to span -1..1 (a flat wave becomes silence). In-place, one wave. */
void normalizeWave(float *wave);
/** Clamps to -1..1, as the editor does at the end of its effects */
void clipWave(float *wave);

/** What opening a file and clicking Cycle All / Normalize All gives: cycle, then normalize, then clip.
`samples` holds `waveCount` waves. */
void processTable(float *samples, int waveCount, bool cycle, bool normalize);

/** A run of blank waves, indices inclusive. `before`/`after` are the filled neighbours, -1 at the table's edge. */
struct Run {
	int first, last;
	int before, after;
	int length() const { return last - first + 1; }
};

struct BlankReport {
	int waveCount;    // waves checked
	int paddedFrom;   // waves from here on are padding (the file was shorter than the table); -1 if none
	int blankCount;   // blank waves among those checked
	bool allBlank;    // nothing to morph from
	std::vector<int> blank; // indices
	std::vector<Run> runs;
	BlankReport() : waveCount(0), paddedFrom(-1), blankCount(0), allBlank(false) {}
	bool any() const { return blankCount > 0 && !allBlank; }
	bool hasEdgeRuns() const;
	/** "waves 9-14 (between 8 and 15)", 1-based for display */
	static std::string describe(const Run &run);
};

/** Finds blank waves. `sourceWaves` is how many waves the file really had: anything from there on is padding and is
ignored (pass waveCount if there's no padding). */
BlankReport findBlanks(const float *samples, int waveCount, int sourceWaves);

enum MorphMode {
	CROSSFADE, // blend sample by sample
	SPECTRAL,  // blend harmonic amplitudes and phases
};
enum EdgeMode {
	EDGE_HOLD,  // copy the nearest filled wave
	EDGE_WRAP,  // morph towards the wave at the other end of the table
	EDGE_LEAVE, // leave blank
};

/** How a spectral morph turns a harmonic's phase from one wave to the other.

PHASE_LEGACY is the original rule: the shorter way round. When the phases are exactly opposite (a difference of pi)
both ways are equally short, and floating-point rounding decides, so the result can differ between builds and
platforms (finding OS-014). It is kept unchanged for generator version 1 and the editor's existing features.

PHASE_POSITIVE_TIE (generator version 2 onwards) is interpolateHarmonic() below, computed in double precision: it
weighs each harmonic's phase by how reliable it is, so that rounding-sized differences between builds can't change the
result by much more than rounding. */
enum PhaseRule {
	PHASE_LEGACY,
	PHASE_POSITIVE_TIE,
};
/** Provisional constants of the version 2 rule (independent review response 02, D3). Levels are relative to the
loudest harmonic of the same wave. */
static const double PHASE_TIE_TOLERANCE = 1e-4; // radians: the narrowest tie zone, for strong harmonics
static const double PHASE_NOISE = 1e-5;         // assumed relative noise floor of a harmonic's level, from float maths
static const double PHASE_RELIABLE_LOW = 1e-4;  // below this relative level a harmonic's phase is treated as unknown
static const double PHASE_RELIABLE_HIGH = 1e-3; // above this it is fully trusted; in between, a smooth transition

/** The phase change to travel from `phA` to `phB` (radians, any range): the shorter way, except that differences
within `tolerance` of pi turn the positive way whichever side of pi rounding put them. The result lies in
(-(pi - tolerance), pi + tolerance]; a tolerance of pi or more makes every step positive. The one discontinuity sits at
-(pi - tolerance), away from pi where real opposite-phase harmonics land. Double precision. */
double phaseStep(double phA, double phB, double tolerance = PHASE_TIE_TOLERANCE);

/** One harmonic at `t` (0..1) between two waves, under PHASE_POSITIVE_TIE. Returns its level and phase.

`magA`, `magB` are the harmonic's levels and `maxA`, `maxB` the loudest harmonic's level in each wave, so rA = magA /
maxA and rB = magB / maxB are relative levels. The phase of a quiet harmonic is mostly rounding noise (estimated as
PHASE_NOISE / r radians), so the result combines two blends:
  - spectral S: level (1 - t) magA + t magB, phase phA + d t, with d = phaseStep(phA, phB, tolerance) and the tie zone
    widened by the phase uncertainty: tolerance = min(pi/2, PHASE_TIE_TOLERANCE + PHASE_NOISE (1/rA + 1/rB)). Capping it
    at pi/2 keeps the rule's one discontinuity away from a phase difference of zero, where two noisy phases sit.
  - crossfade X: (1 - t) A + t B as complex numbers, which involves no choice of direction at all.
  - result: c S + (1 - c) X, where c rises from 0 to 1 as the weaker side's relative level goes from
    PHASE_RELIABLE_LOW to PHASE_RELIABLE_HIGH (a smoothstep on a log scale).
Reliable harmonics (c = 1) get the plain spectral blend; faint ones are crossfaded, so a harmonic growing out of
silence keeps the phase of the side where it is audible. Continuous in every input except across the tie-zone edge of
reliable harmonics. */
void interpolateHarmonic(double magA, double phA, double maxA, double magB, double phB, double maxB, double t, double *mag,
	double *ph);

/** The two parts of that rule, for analysis tools: the tie-zone width for relative levels rA, rB, and the reliability
weight c for a relative level r */
double tieTolerance(double rA, double rB);
double harmonicReliability(double r);

/** One wave between `a` (t = 0) and `b` (t = 1) */
void morph(const float *a, const float *b, float t, MorphMode mode, float *out, PhaseRule rule = PHASE_LEGACY);

/** Fills the blank runs found by `report`. Returns how many waves were filled. */
int fillBlanks(float *samples, int waveCount, const BlankReport &report, MorphMode mode, EdgeMode edges);

////////////////////
// Keyframe morph
////////////////////

/** How the morph moves between two keyframes */
enum Curve {
	LINEAR,
	EASE_IN,  // starts slowly
	EASE_OUT, // finishes slowly
	S_CURVE,  // slow at both ends
};
float curve(Curve c, float t);

/** The keyframes to morph between. With a selection of two or more waves (selStart < selEnd), the first and last
selected waves plus any marked keyframes between them. Otherwise every marked keyframe. Sorted, no duplicates. */
std::vector<int> keyframesFor(int waveCount, const bool *marked, int selStart, int selEnd);

/** A stretch of waves between two neighbouring keyframes */
struct Segment {
	int from, to; // keyframes; the waves strictly between are replaced
	int count() const { return to - from - 1; }
};
/** Segments between neighbouring keyframes that have waves in between */
std::vector<Segment> segmentsFor(const std::vector<int> &keyframes);

/** Replaces the waves between neighbouring keyframes with morphs from one keyframe to the next. Keyframes are not
changed. Returns how many waves were written. */
int morphKeyframes(float *samples, int waveCount, const std::vector<int> &keyframes, MorphMode mode, Curve c,
	PhaseRule rule = PHASE_LEGACY);

/** Root-mean-square level of one wave */
float rms(const float *wave);

} // namespace wt
