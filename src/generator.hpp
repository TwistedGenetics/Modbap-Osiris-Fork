#pragma once

/** Random wavetable generator for drum & bass / jungle sounds. Each sound type is a recipe for a few keyframe waves,
built from harmonics 1-127 (so every wave is band-limited, has no DC and loops seamlessly), which are then morphed
across the table and normalised to the same peak. No UI here; the dialog is in gendialog.cpp. */

#include "wtprocess.hpp"

#include <stdint.h>
#include <string>
#include <vector>

namespace gen {

enum Type {
	// Bass
	SUB,
	REESE,
	NEURO,
	WOBBLE,
	// Lead
	HOOVER,
	STAB,
	ACID,
	// Pad
	WARM,
	GLASSY,
	EVOLVING,
	// Added later (kept after the first ten so their seeds still give the same tables)
	TALKING,  // bass
	BELL,     // lead
	PLUCK,    // lead
	SYNC,     // lead
	FOLD,     // lead
	CHOIR,    // pad
	STRINGS,  // pad
	TYPE_COUNT
};

enum Group {
	BASS,
	LEAD,
	PAD,
};

const char *typeName(Type t);     // "Reese"
const char *typeBlurb(Type t);    // one line describing it
Group typeGroup(Type t);
const char *groupName(Group g);   // "Bass"
bool isBass(Type t);

/** The types in each group, in the order the dialog shows them */
std::vector<Type> typesIn(Group g);

/** How the table moves through its keyframes */
enum Motion {
	SWEEP,       // from the first keyframe to the last
	PING_PONG,   // out and back, so wave 32 leads straight back into wave 1 (loops cleanly with an LFO on Morph Z)
	STEPPED,     // holds each keyframe for a block of waves: rhythmic jumps when Morph Z is sequenced
	RANDOM_WALK, // wanders back and forth between the keyframes
	MOTION_COUNT
};
const char *motionName(Motion m);

/** Optional old-sampler character. Anything but OFF lets aliasing through on purpose, so those tables aren't band-limited. */
enum Vintage {
	VINTAGE_OFF,
	S950,    // 12-bit with a soft filter
	SP1200,  // 12-bit, lower rate, unfiltered aliasing
	CRUSH,   // 8-bit, very low rate
	VINTAGE_COUNT
};
const char *vintageName(Vintage v); // "S950"

static const int MAX_HARMONIC = 127;
static const float PEAK = 0.95f;  // every wave is normalised to this peak

/** How a version 2 table's levels are set (Milestone 2, item 8). Version 1 always uses WAVE_PEAK. */
enum Normalise {
	NORM_WAVE_PEAK,   // every wave to PEAK (version 1's behaviour, the default)
	NORM_TABLE_PEAK,  // one gain for the whole table: the loudest sample reaches PEAK, quieter waves stay quieter
	NORM_RMS,         // waves brought to the same RMS, the gain changing by at most NORM_SMOOTH_DB from one wave to the
	                  // next; then one gain for the table so no sample passes PEAK
	NORM_FUNDAMENTAL, // as NORM_RMS, but levelling the fundamental (harmonic 1) instead, so a bass's sub stays put while
	                  // its upper harmonics come and go
	NORM_NONE,        // the recipe's own levels; scaled down only if a sample would pass PEAK (clip guard)
	NORM_COUNT
};
const char *normaliseName(Normalise n); // "Wave peak"
static const float NORM_SMOOTH_DB = 0.5f;

/** Harmonic bandwidth profiles (Milestone 2, item 7): the highest harmonic a version 2 table keeps. A table with H
harmonics plays without aliasing up to a fundamental of (sample rate / 2) / H; bandwidthForNote() picks one for a
register. Below 127 the top quarter of the kept range is tapered with a raised cosine rather than cut off. */
static const int BANDWIDTH_PROFILES[4] = {16, 32, 64, 127};

/** Highest harmonic that stays below half the sample rate at this MIDI note (A4 = 69 = 440 Hz), 1..127 */
int harmonicsForNote(float midiNote, float sampleRate = 48000.f);

/** The largest of BANDWIDTH_PROFILES that doesn't alias at this note (16 if even that would) */
int bandwidthForNote(float midiNote, float sampleRate = 48000.f);

/** Gain applied to harmonic k under a bandwidth limit: 1 up to 3/4 of `limit`, a raised-cosine taper to 0 at
`limit` + 1, 0 above. A limit of 127 or more keeps everything. */
double bandwidthGain(int k, int limit);

struct Params {
	Type type;
	float brightness; // 0..1
	float movement;   // 0..1, how much the table changes from start to end
	float grit;       // 0..1, folding / FM / saturation
	int keyframes;    // 2..8
	wt::MorphMode morph;
	uint32_t seed;    // 0..9999
	int waves;        // waves in the table (16, 32 or 64)
	Motion motion;
	Vintage vintage;
	/** Optional waves to start from (count x 256 samples): the table starts on the first and turns into the type's
	sound by the end, `sourceMix` of the way */
	std::vector<float> source;
	float sourceMix;
	/** Mutate & breed: the random draws the recipe made, changed a little. Empty means "straight from the seed". */
	std::vector<uint32_t> genes;
	int generation;   // 0 for a fresh table, +1 for each mutation or breeding
	/** Generator version. 1 reproduces build 11 (commit 87e70ad) exactly and stays the default for the single-table
	window. 2 carries the output-changing corrections (so far: the deterministic phase-tie rule, finding OS-014). */
	int version;
	/** A full 64-bit seed (from seeds::derive), used instead of `seed` when `useSeed64` is set. It seeds the recipe's
	random numbers directly, so it should already include the recipe. Every value, 0 included, is a valid seed: the
	flag, not the value, selects it (independent review response 03). Set both with setSeed64(). */
	uint64_t seed64;
	bool useSeed64;
	/** Version 2 only (ignored by version 1, so the editor's tables are unchanged): */
	int bandwidth;          // highest harmonic kept, 1..127 (127: everything). See BANDWIDTH_PROFILES. Item 7.
	Normalise normalise;    // how levels are set. Item 8.
	float fundamentalFloor; // 0..0.9: the fundamental's least share of each wave's energy; 0 is off. Item 9.
	void setSeed64(uint64_t s) {
		seed64 = s;
		useSeed64 = true;
	}
	Params() : type(REESE), brightness(0.5f), movement(0.5f), grit(0.3f), keyframes(4), morph(wt::SPECTRAL), seed(427), waves(32),
		motion(SWEEP), vintage(VINTAGE_OFF), sourceMix(0.7f), generation(0), version(1), seed64(0), useSeed64(false), bandwidth(MAX_HARMONIC), normalise(NORM_WAVE_PEAK),
		fundamentalFloor(0.f) {}
};

/** The newest generator version */
static const int LATEST_VERSION = 2;

bool sameParams(const Params &a, const Params &b);

/** Default settings for a type (bass types use the spectral morph) */
Params defaults(Type t);

/** Generates the table: params.waves x 256 samples. The same params always give the same table. `genesOut` receives the
random draws the recipe made, for mutating it. */
std::vector<float> generate(const Params &params, std::vector<uint32_t> *genesOut = NULL);

/** Waves that are exact keyframes (for marking them in the editor so the table can be re-morphed). Empty for the stepped
and random-walk motions, which aren't straight morphs between keyframes. */
std::vector<int> keyframePositions(const Params &params);

/** A variation of `parent`: its random draws and sliders nudged by `amount` (0..1). Deterministic for the same `seed`. */
Params mutate(const Params &parent, float amount, uint32_t seed);
/** A child of two tables of the same type: each random draw comes from one parent or the other, sliders in between */
Params breed(const Params &a, const Params &b, float amount, uint32_t seed);

/** "Reese_0427", "Reese_0427_g2" after mutating, "Reese_0427_SP1200" with vintage character. With a 64-bit seed the
number is the seed's top 16 bits in hex ("Reese_7F3A"): a label only, the full seed is kept separately. */
std::string tableName(const Params &params);

/** A new random seed (0..9999) from a counter, the clock or anything else */
uint32_t nextSeed(uint32_t previous);

/** Energy of harmonic 1 as a share of harmonics 1..127, one wave */
double fundamentalShare(const float *wave);

/** Harmonic amplitude and phase (cosine phase, radians) of one wave, k = 0..128 */
void analyse(const float *wave, float *amp, float *phase);

/** Hard sync, exactly (version 2's Sync recipe; public for tests and research tools). The slave (0 saw, 1 square,
2 triangle) runs at `ratio` times the master and restarts at the start of each master cycle; slave phase 0 is the
saw's +1, the square's +1 part and the triangle's -1. `width` is the fraction of each slave cycle the square spends at
+1 (a pulse; 0.5 for a square), or the triangle spends rising. Writes the complex Fourier coefficients
c_k = integral over one master cycle (x = 0..1) of v(x) e^(-2 pi i k x) dx for k = 0..count-1 to re and im, worked out
in closed form segment by segment (the waveform is piecewise linear), so there's no sampling and no aliasing. A wave
built from them is sum over k >= 1 of 2|c_k| cos(2 pi k x + arg c_k), plus c_0. */
void syncCoefficients(int shape, double ratio, int count, double *re, double *im, double width = 0.5);

} // namespace gen
