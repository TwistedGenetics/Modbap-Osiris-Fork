#pragma once

/** OSIRIS INTELLIGENCE (Phase 2, milestone P2-1): a bank as a coherent 32 x 32 waveform landscape.

An Osiris bank is 32 wavetable files of 32 waves (256 samples each). The module's Wave X and Wave Y knobs move over
that 2D grid, but which knob selects the file and which the wave within it isn't documented (docs/phase2/PROPOSAL.md
section 1.2). So everything here works in *design* coordinates (x, y), 0..31 each, and an AxisMapping (a hardware
profile setting, unverified until measured) decides where each design cell lands on the card (file, wave).

How a landscape is made (PROPOSAL.md section 4; every rule here is ours, not documented hardware behaviour):
- A Profile assigns sound parameters to the two axes (Assignment: range, curve, reversal, offset) over a base value
  for every parameter. Each cell's parameter vector is a smooth function of its position: a coherent parameter field,
  not independent random waves.
- Axis behaviour (Topology): open (the ends don't meet), circular (position 31 leads back to 0), mirrored (out and
  back, so both ends are the same sound) or stepped (plateaus with intentional jumps between them).
- "Coherent spectral evolution": an optional seeded perturbation of every harmonic's level and phase, made of a few
  low spatial frequencies only, so neighbouring cells always differ by a bounded amount.
- Each cell's spectrum (harmonics 1..127) is built from the parameters; nonlinear steps (FM, fold, saturation, phase
  distortion) are rendered over one period at 16x and band-limited, so no harmonic above the bandwidth is stored.
- Protected anchors: waves placed at chosen cells (from Pull from Editor snapshots). The rest of the landscape is
  filled by interpolating the anchors' spectra (inverse-distance by default, or Laplace), then processed by the parameter field with an
  amount that falls to zero at each anchor. Anchor cells are written from the anchor's samples, bit for bit.
- Everything is deterministic from the profile and a 64-bit seed (seeds::derive), double precision throughout.

Nothing here touches the live card or Phase 1 generation: stage() writes into a CardImage that a pak::Transaction
commits (and undoes). */

#include "mutation.hpp"
#include "wavpak.hpp"

#include <stdint.h>
#include <string>
#include <vector>

namespace xy {

static const int N = 32;     // cells per axis (files per bank, waves per file)
static const int WAVE = 256; // samples per wave
static const int K = 127;    // highest harmonic a 256-sample wave can hold (bin 128 excluded, as in Phase 1)
static const int CELLS = N * N;
static const float PEAK = 0.95f;
static const int LANDSCAPE_VERSION = 1; // landscape algorithm version, recorded in provenance

// ---------------------------------------------------------------------------------------------------------------------
// Parameters

enum Param {
	BRIGHTNESS,      // 0..1: roll-off corner, harmonic 2 (0) to 128 (1), exponential
	ROLLOFF,         // 0..4: slope above the corner, gain (k / corner)^-slope
	DENSITY,         // 0..1: fraction of harmonics 2..127 kept (a seeded, smooth mask)
	TILT,            // -12..+6 dB per octave
	SHAPE,           // 0..4: sine, triangle, saw, square, pulse (adjacent shapes blended)
	FM_INDEX,        // 0..8: phase-modulation index (modulator: a sine at FM_RATIO times the fundamental)
	FM_RATIO,        // 1..8: integer ratios; between integers, the two neighbours are blended
	FOLD,            // 0..1: symmetric triangle fold, gain 1..8
	PULSE_WIDTH,     // 0.02..0.5: duty cycle of the pulse shape
	FORMANT,         // 0..1: formant peak position, harmonic 1 to 64 on a log scale
	RESONANCE,       // 0..24 dB: formant peak gain
	MOVEMENT,        // 0..1: seeded per-harmonic phase rotation (changes the waveform, not the magnitudes)
	PHASE_DIST,      // 0..1: phase distortion (a sinusoidal warp of the read position)
	SOURCE_PRESERVE, // 0..1: with anchors, how much of the anchors' own sound is kept away from them
	MUTATION,        // 0..1: amount of coherent spectral evolution (shown as "Spectral evolution"; key "mutation")
	HARMONIC_PITCH,  // 0..1: position along the harmonic ladder (Profile::ladder); 0 = first rung (x1)
	NONLINEAR,       // 0..1: band-limited tanh saturation, drive 0..6
	GENETIC,         // 0..1: strength of Phase 1 genetic mutation (evo::mutate), see Genetic below
	PARAM_COUNT
};

struct ParamInfo {
	const char *name;    // "Brightness"
	const char *key;     // "brightness" (profile text)
	const char *unit;    // "", "dB", "dB/oct"
	float min, max;
	float neutral;       // the value at which the parameter has no effect (NaN: it always has one)
	float def;           // default base value
};
const ParamInfo &paramInfo(Param p);
/** Parameters that can process an anchor's sound (they have a neutral value) */
bool processesSource(Param p);

enum Curve { LINEAR, EXPONENTIAL, LOGARITHMIC, S_CURVE, CURVE_STEPS, CURVE_COUNT };
const char *curveName(Curve c);

enum Topology { OPEN, CIRCULAR, MIRRORED, STEPPED, TOPOLOGY_COUNT };
const char *topologyName(Topology t);

/** One parameter driven by one axis. Along the axis, position s (0..1, after the axis topology) gives
	value = lo + (hi - lo) * clamp(offset + range * (curve(s) - 0.5), 0, 1)
with s reversed first if `reversed`. range 1 and offset 0.5 span lo..hi exactly. */
struct Assignment {
	Param param = BRIGHTNESS;
	float lo = 0.f, hi = 1.f;
	Curve curve = LINEAR;
	float shape = 3.f; // EXPONENTIAL, LOGARITHMIC, S_CURVE steepness (> 0)
	int steps = 4;     // CURVE_STEPS
	bool reversed = false;
	float range = 1.f, offset = 0.5f;
	float at(float s) const; // the value at axis position s (0..1)
};

struct AxisConfig {
	Topology topology = OPEN;
	int steps = 4; // STEPPED: number of plateaus (2..32)
	std::vector<Assignment> assignments;
	/** Position 0..1 of index i (0..31) after the topology: open i/31; circular (1 - cos(2 pi i/32)) / 2; mirrored
	1 - |2 i/31 - 1|; stepped the plateau's position. */
	float position(int i) const;
	/** Raw position for the noise basis (circular i/32, otherwise i/31; mirrored folded; stepped quantised) */
	float noisePosition(int i) const;
	/** True if i and i + 1 are on different plateaus (STEPPED topology, or a stepped curve on one of the axis's
	assignments): an intentional jump */
	bool stepBoundary(int i) const;
};

// ---------------------------------------------------------------------------------------------------------------------
// Anchors, mapping, profile

/** A protected wave at a design cell. Its samples are written to that cell unchanged. */
struct Anchor {
	int x = 0, y = 0;
	std::vector<float> wave; // 256 samples
	std::string name;        // shown to the user
	uint64_t fingerprint = 0; // of the wave (snap::fingerprint)
	int snapshotId = 0;      // where it came from (0: unknown), for the session
	int snapshotWave = -1;
};

/** Where design cell (x, y) goes on the card. Unverified until hardware measurement M1 (PROPOSAL.md section 7). */
struct AxisMapping {
	bool xSelectsFile = true; // X picks the file (1..32), Y the wave within it; false swaps them
	bool reverseFile = false, reverseWave = false;
	bool verified = false;    // set only from a measured hardware profile
	void toCard(int x, int y, int *file, int *wave) const;
	void fromCard(int file, int wave, int *x, int *y) const;
	std::string describe() const; // "X = file, Y = wave (unverified)"
};

enum Level {
	BANK_PEAK, // one gain for the whole landscape: the loudest sample reaches PEAK (level changes are kept). With
	           // anchors: the anchors' level is kept and each generated wave above PEAK is brought down to it
	WAVE_PEAK, // every wave to PEAK (as Phase 1 version 1)
	LEVEL_COUNT
};
const char *levelName(Level l);

/** P2-1a: how far protected sources' own spectra reach into the landscape around them. ORIGINAL is P2-1's behaviour
(no added influence). SOFT, MEDIUM and DEEP use fixed widths (2, 4, 8 cells); ADAPTIVE sets each anchor's width per
axis from how different the landscape would be next to it; CUSTOM uses radiusX / radiusY. Within a source's zone the
cell's base spectrum moves towards the source's: harmonic energy interpolated, phases aligned on the fundamental
before mixing (phase-coherent) with the more reliable side's phase where the mix cancels. The anchors themselves are
never changed. */
enum TransitionMode { T_ORIGINAL, T_SOFT, T_MEDIUM, T_DEEP, T_ADAPTIVE, T_CUSTOM, TRANSITION_MODE_COUNT };
enum TransitionCurve { TC_RAISED_COSINE, TC_SMOOTHSTEP, TC_LINEAR, TC_GAUSSIAN, TRANSITION_CURVE_COUNT };
const char *transitionModeName(TransitionMode m);
const char *transitionCurveName(TransitionCurve c);

struct Transition {
	TransitionMode mode = T_ORIGINAL;
	TransitionCurve curve = TC_RAISED_COSINE;
	float radiusX = 4.f, radiusY = 4.f; // CUSTOM (cells)
	float amount = 1.f;                 // source influence, 0..1
	bool preserveFundamental = true;    // the fundamental keeps the source's phase inside its zone
	bool protectGain = true;            // the level moves from the source's to the landscape's (log energy) across the zone
	float adaptiveMax = 8.f;            // ADAPTIVE: the widest zone (cells), so the axes' own progression isn't lost
	/** Width per axis (cells) for a fixed mode; 0 for ORIGINAL; ADAPTIVE is per anchor */
	void widths(float *wx, float *wy) const;
};

/** P2-1d: Phase 1's genetic mutation engine (evo::mutate) applied to the landscape. Each column (constant X) is one
evo table along Y: the engine's own smooth trajectories run along Y, the same seed and settings are used for every
column, and the strengths scale with the GENETIC parameter's field across X (its mean over the column), so neighbouring
columns differ smoothly. Anchors in a column are protected waves (copied exactly). Distinct from Spectral evolution
(MUTATION), which only perturbs levels and phases with band-limited spatial noise. */
struct Genetic {
	evo::Mutation settings; // operation strengths, movement, preservation, protections; seed is derived per landscape
	Genetic();
};

/** P2-1e: how two harmonic-ladder rungs are blended inside a cell */
enum LadderBlend { LADDER_LINEAR, LADDER_EQUAL_POWER, LADDER_ENERGY, LADDER_BLEND_COUNT };
const char *ladderBlendName(LadderBlend b);

/** P2-3: spectral character and anti-harshness. Independent controls with closed forms (ALGORITHMS.md section 16);
the profiles below only set them (and some base values) to starting points. None is a validated "harshness" measure. */
enum CharacterProfile { CHAR_CUSTOM, CHAR_DEEP, CHAR_DARK_ANALOGUE, CHAR_WARM, CHAR_BALANCED, CHAR_BRIGHT, CHAR_AGGRESSIVE,
	CHAR_EXPERIMENTAL, CHAR_COUNT };
const char *characterName(CharacterProfile c);
/** P2-3: Target Timbre Mode source profiles (PROPOSAL.md section 4.6). Hypotheses: untested on the module. Fidelity
(LoFi) is the module's Fidelity processing, not a timbre mode; Sub Friendly is ours. */
enum TargetMode { TM_GENERAL, TM_UNISON, TM_BEND, TM_FOLD, TM_SYNC, TM_NOISE, TM_FM, TM_FIDELITY, TM_SUB, TM_EXPERIMENTAL,
	TM_COUNT };
const char *targetName(TargetMode t);
const char *targetNote(TargetMode t); // what it does and why (labelled hypothesis)

struct Character {
	float oddEven = 0.f;          // -1..1: power gain (1 + b) on odd harmonics k >= 3, (1 - b) on even ones
	float smoothing = 0.f;        // 0..4: Gaussian smoothing of the harmonic levels (dB) across k, sigma in harmonics
	bool preservePeaks = true;    // smoothing keeps local peaks more than 6 dB above the smoothed envelope
	float fundamentalFloor = 0.f; // 0..0.9: the fundamental's least share of each wave's energy (not on ladder rungs > 1)
	float registerNote = 0.f;     // MIDI note of the highest note to be played (0: off): harmonics at or above half the
	                              // rate there are removed (register-aware bandwidth)
	float registerRate = 48000.f; // the rate assumed for that: 48 kHz (Phase 1's conservative choice) or 96 kHz (the
	                              // module's claimed engine rate, unmeasured: M4)
	bool active() const { return oddEven != 0.f || smoothing > 0.f || fundamentalFloor > 0.f || registerNote > 0.f; }
};

struct Profile {
	std::string name = "User Defined";
	float base[PARAM_COUNT];
	AxisConfig x, y;
	float evolutionScale = 1.f; // spatial frequency of the coherent evolution: 1..4 (modes per axis)
	std::vector<int> ladder;    // harmonic ladder multipliers, default 1 2 3 4 5 6 8
	int bandwidth = K;          // highest harmonic kept (raised-cosine taper as Phase 1's gen::bandwidthGain)
	Level level = BANK_PEAK;
	float anchorRadius = 6.f;   // cells: processing reaches full strength this far from an anchor
	/** How the anchors' sound fills the grid. SMOOTH: inverse-distance weights 1/d^4 (Shepard), flat at every anchor,
	so an anchor's neighbours are close to it. LAPLACE: the discrete Laplace (membrane) solution: exact for anchors in
	lines (a whole table along a row or column), but it makes a cusp at an isolated point anchor (its neighbours
	already sound ~6-8 distance units away), so it isn't the default. */
	enum Interpolation { SMOOTH, LAPLACE, INTERPOLATION_COUNT } interpolation = SMOOTH;
	std::vector<Anchor> anchors;
	Transition transition;      // P2-1a (new profiles start ADAPTIVE; profiles saved before P2-1a load as ORIGINAL)
	Genetic genetic;            // P2-1d
	LadderBlend ladderBlend = LADDER_LINEAR; // P2-1e
	/** P2-1b: with anchors, each generated wave above PEAK is brought down; the gain (dB) is then smoothed so it changes
	by at most this much per cell (a lower envelope: never louder, so never clipping). 0: per wave, as P2-1. */
	float gainSlopeDb = 0.5f;
	Character character;        // P2-3
	CharacterProfile characterProfile = CHAR_CUSTOM;
	TargetMode target = TM_GENERAL;
	Profile();
};

/** P2-3: set the character controls (and tilt, brightness, roll-off, bandwidth, saturation) to a profile's starting
point; set a target mode's source constraints. Both are plain settings afterwards: every control stays editable. */
void applyCharacter(Profile *p, CharacterProfile c);

/** P2-4: harmonic ladder layouts */
enum LadderLayout { LL_LADDER, LL_OCTAVES, LL_OCTAVES_FIFTHS, LL_SERIES, LL_CUSTOM, LADDER_LAYOUT_COUNT };
const char *ladderLayoutName(LadderLayout l);
/** The multipliers of a layout (LL_SERIES: 1..n; LL_CUSTOM: empty, the user's list stays) */
std::vector<int> ladderLayout(LadderLayout l, int n);
/** What each rung can hold and where it sits. Pitch and sub relations are derived, not measured (M6). */
struct RungInfo {
	int multiple = 1;
	int sourceHarmonics = 0;   // source harmonics that fit below the bandwidth after multiplication
	double highestNoteHz = 0;  // the highest oscillator f0 at which the rung's top harmonic stays below rate / 2
	int subRatio = 2;          // perceived pitch : the sub's square/sine/triangle (one octave below the oscillator)
	std::string interval;      // that ratio as an interval ("two octaves and a fifth")
	std::string warning;       // too few harmonics to carry the timbre, etc.
};
std::vector<RungInfo> ladderReport(const Profile &p);
void applyTarget(Profile *p, TargetMode t);

/** The provisional presets of the spec's section 4 (every value is a starting point, PROPOSAL.md section 4.1) */
std::vector<std::string> presetNames();
Profile preset(const std::string &name);
/** One line per axis describing its assignments, for the UI and the documentation */
std::string describeAxis(const AxisConfig &a);

/** Profile text (key = value lines), with anchors' samples bit for bit (hex) */
std::string saveProfile(const Profile &p);
bool loadProfile(const std::string &text, Profile *out, std::string *error);

/** Problems that stop generation (bad ranges, anchors off the grid or with a wrong length, two anchors on one cell,
an empty ladder) */
std::vector<std::string> validate(const Profile &p);

// ---------------------------------------------------------------------------------------------------------------------
// Generation

struct Cell {
	float params[PARAM_COUNT]; // the parameter values used (after anchor falloff)
	float amount = 1.f;        // processing amount (1 without anchors; 0 at an anchor)
	bool anchor = false;
	int anchorIndex = -1;
	double alias = 0.0;        // energy that a 32x render puts above harmonic 1024, relative (nonlinear cells)
	float sourceInfluence = 0.f; // P2-1a: how much of a source's spectrum this cell took (0..1)
	int sourceAnchor = -1;       // the source it took it from
	float gainDb = 0.f;          // the clip guard's gain (anchors present)
};

struct Landscape {
	std::vector<float> samples; // CELLS * WAVE; cell (x, y) at (x * N + y) * WAVE
	Cell cells[N][N];
	uint64_t seed = 0;
	std::vector<std::string> notices; // e.g. a harmonic-ladder rung that loses energy, conflicting sources
	std::vector<float> zoneX, zoneY;  // P2-1a: each anchor's zone width per axis (cells), as used
	int conflicts = 0;                // P2-1a: pairs of sources with overlapping zones and very different spectra
	double maxGainStepDb = 0.0;       // P2-1b: largest gain change between neighbouring cells from the clip guard
	const float *wave(int x, int y) const { return &samples[(size_t)(x * N + y) * WAVE]; }
	float *wave(int x, int y) { return &samples[(size_t)(x * N + y) * WAVE]; }
	/** Fingerprint of every sample (as exported PCM) */
	uint64_t hash() const;
};

/** Makes the landscape. False (with problems) if the profile doesn't validate. Deterministic. */
bool generate(const Profile &p, uint64_t seed, Landscape *out, std::vector<std::string> *problems);

/** The parameter vector of a cell (before anchor falloff) */
void cellParams(const Profile &p, uint64_t seed, int x, int y, float *out);

// ---------------------------------------------------------------------------------------------------------------------
// Card staging

struct StageOptions {
	int bank = 0;
	bool locked[N] = {}; // card files (slots) to leave as they are
	std::string pack;    // pack name for slot names (empty: keep the card's)
	std::string profileName;
};

/** Writes the landscape into bank `bank` of `card` (a staged copy) through `mapping`. Locked files are left. Each file
gets a name and a provenance line (seed, profile, mapping, anchors, landscape version). Returns the files written. */
int stage(const Landscape &l, const Profile &p, const AxisMapping &mapping, const StageOptions &o,
	pak::CardImage *card);

/** Reads a card bank back into design coordinates (for analysing existing banks and locked files). Files with fewer
than 32 waves are padded with silence; `present[x][y]` says which cells had a wave. */
void fromCard(const pak::CardImage &card, int bank, const AxisMapping &mapping, std::vector<float> *samples,
	bool present[N][N]);

// ---------------------------------------------------------------------------------------------------------------------
// Two-dimensional continuity analysis (PROPOSAL.md section 4.3)

struct CellFeatures {
	double rmsDb = -200.0, peak = 0.0;
	double fundamentalShare = 0.0; // harmonic 1's share of the energy
	double fundamentalPhase = 0.0;
	double centroid = 0.0;         // energy-weighted, in harmonics
	double entropy = 0.0;          // normalised spectral entropy, 0..1
	double hfShare = 0.0;          // energy share of harmonics 32 and above
	int pitchMultiple = 1;         // largest m <= 16 with >= 99% of the energy at multiples of m (0: silent)
	double crestDb = 0.0;          // peak / RMS, dB (P2-3)
	double oddEvenDb = 0.0;        // odd (k >= 3) against even (k >= 2) harmonic energy, dB (P2-3)
	double amp[K + 1], ph[K + 1];  // harmonic amplitudes and phases (sine phase)
	double energy = 0.0;
};
CellFeatures analyseWave(const float *wave);

enum Direction { DIR_X, DIR_Y, DIR_DIAG, DIR_ANTI, DIRECTION_COUNT };

struct Edge {
	int x = 0, y = 0;            // from (x, y) to (x + dx, y + dy), wrapped on circular axes
	Direction dir = DIR_X;
	double correlation = 0.0, alignedCorrelation = 0.0;
	int alignedShift = 0;
	double magnitudeDb = 0.0;    // energy-weighted RMS difference of harmonic levels, dB (re each wave's strongest, floor -60)
	double phaseDeviation = 0.0; // energy-weighted circular deviation of phase relative to the fundamental, k <= 16
	double centroidDelta = 0.0, rmsDeltaDb = 0.0, fundamentalDeltaDb = 0.0, fundamentalPhaseDelta = 0.0;
	double envelopeDb = 0.0;     // third-octave band levels, RMS difference
	double crossfadeDipDb = 0.0; // closed-form energy dip of a time-domain crossfade (<= 0)
	double distance = 0.0;       // magnitudeDb + |rmsDeltaDb| + 10 (1 - alignedCorrelation)
	bool wrap = false;           // crosses a circular boundary
	bool intentional = false;    // on a stepped boundary
	bool betweenAnchors = false; // both ends are protected anchors: the source's own content, not generated
	bool atAnchor = false;       // exactly one end is an anchor: the step from the source into the landscape
	bool abrupt = false;
};

struct Analysis {
	CellFeatures cells[N][N];
	std::vector<Edge> edges;          // X, Y and both diagonals
	double centreDipDb[N][N];         // bilinear mix at the centre of the 2 x 2 block at (x, y), against the corners
	double diversity = 0.0;           // median distance between seeded random cell pairs
	double coherence = 0.0;           // median neighbour (X and Y) distance / diversity: lower is more coherent
	double medianDistance[DIRECTION_COUNT] = {}, p95Distance[DIRECTION_COUNT] = {}, maxDistance[DIRECTION_COUNT] = {};
	int abruptCount = 0, intentionalCount = 0;
	int anchorAbruptCount = 0;        // abrupt edges between two anchors (the source's own jumps; not counted above)
	int nearAnchorAbruptCount = 0;    // abrupt edges from an anchor into the landscape (not counted above either)
	double worstDipDb = 0.0;
	std::vector<std::string> summary; // human-readable lines
	/** Per-cell map values for the heatmaps */
	enum Map { MAP_FUNDAMENTAL, MAP_BRIGHTNESS, MAP_COMPLEXITY, MAP_RMS, MAP_CONTINUITY, MAP_HF, MAP_SIMILARITY,
		MAP_PITCH, MAP_CREST, MAP_ODD_EVEN, MAP_COUNT };
	double map[MAP_COUNT][N][N];
	static const char *mapName(int m);
};

/** Analyses a landscape in design coordinates. The topologies say which boundary edges exist (circular) and which
jumps are intentional (stepped). */
void analyse(const std::vector<float> &samples, const AxisConfig &x, const AxisConfig &y, Analysis *out,
	const std::vector<bool> *anchors = nullptr);
/** Which cells of a landscape are anchors (for analyse()) */
std::vector<bool> anchorMask(const Landscape &l);

/** P2-6: smooth regions: 4-connected cells whose X and Y edges (non-intentional) are all below the given percentile of
the landscape's neighbour distances. labels[cell] = region number (-1: none); returns the region sizes. */
std::vector<int> smoothRegions(const Analysis &a, double percentile, std::vector<int> *labels);

/** The edge distance between two waves (level difference + |RMS difference| + 10 (1 - aligned correlation)), with
their features (analyseWave) */
double waveDistance(const float *a, const float *b, const CellFeatures &fa, const CellFeatures &fb);

/** Crossfade dip between two waves (dB, <= 0): min over t of E((1-t)a + t b) / ((1-t) E(a) + t E(b)), t in 0..1 */
double crossfadeDipDb(const float *a, const float *b);

/** P2-1c: landscape-specific diagnostics (Phase 1's independent-table diversity thresholds don't apply to coherent
landscapes). Files are columns or rows depending on the mapping. Repeats and static regions explained by a mirrored
or stepped axis (or a stepped curve) are counted as intentional. */
struct Diagnostics {
	int duplicateFiles = 0, intentionalDuplicateFiles = 0; // exact PCM duplicates among the 32 files
	int repeatedRows = 0, repeatedColumns = 0;             // unintended exact repeats of a whole row / column
	int intentionalRepeats = 0;
	int staticCells = 0, largestStaticRegion = 0;          // cells identical to every neighbour, not explained by plateaus
	int plateauCells = 0;                                  // cells in intentional plateaus
	double localContinuity = 0.0;                          // median neighbour distance
	double diversity = 0.0;                                // as Analysis::diversity
	std::vector<std::string> lines;
};
Diagnostics diagnose(const std::vector<float> &samples, const AxisConfig &x, const AxisConfig &y,
	const AxisMapping &mapping, const Analysis &a);

/** Writes the per-cell maps and the edge list as CSV (for engineering evidence) */
std::string mapsCsv(const Analysis &a);
std::string edgesCsv(const Analysis &a);

// ---------------------------------------------------------------------------------------------------------------------
// Anchor interpolation weights (exposed for tests): weights[a][cell] of each anchor at every cell, summing to 1.
void smoothWeights(const std::vector<std::pair<int, int>> &anchors, bool wrapX, bool wrapY,
	std::vector<std::vector<double>> *weights);
void laplaceWeights(const std::vector<std::pair<int, int>> &anchors, bool wrapX, bool wrapY,
	std::vector<std::vector<double>> *weights);

} // namespace xy
