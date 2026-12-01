#pragma once

/** Quality and spectral diversity assessment for generated wavetables (WavPak Phase 1, item 13).

Every candidate table is analysed once (analyse()) into Features: structural facts, signal measurements, a spectral
summary and the shape of its motion. check() compares Features with a bank's Requirements (hard failures reject the
candidate, warnings are reported); compare() measures how alike two tables are, for duplicate rejection and for the
diversity diagnostics.

Thresholds marked "provisional" are engineering starting points chosen from measured distributions
(docs/wavpak/milestone-4/), not established perceptual limits. No UI, no libraries. */

#include <stdint.h>
#include <string>
#include <vector>

namespace qa {

static const int WAVE = 256;
static const int H = 127;

/** The 16-bit sample a float becomes on export, exactly as the card exporter's libsndfile (1.2.2, src/pcm.c,
f2les_clip_array) makes it: x * 2^31 in float, clipped, rounded to a 32-bit integer (lrintf), top 16 bits kept. That is
a floor at 16 bits: +1 clips to 32767, -1 is -32768, and a tiny negative value becomes -1. tests/pcm_test.cpp checks
every sample of a sweep against the real exporter on the Mac. */
int16_t toPcm(float x);
std::vector<int16_t> canonicalPcm(const std::vector<float> &table);
/** 64-bit hash of exported PCM (SplitMix64 chain, as seeds.hpp); equal tables give equal hashes on every platform */
uint64_t pcmHash(const std::vector<int16_t> &pcm);

struct Features {
	int waves = 0;
	size_t samples = 0;
	bool finite = true;
	std::vector<int16_t> pcm;
	uint64_t hash = 0;

	// Signal
	double peak = 0.0, rms = 0.0, crestDb = 0.0;
	int clipped = 0;          // samples beyond +-1 (they would clip on export)
	double dcDbfs = -400.0;   // the worst wave's mean, dB re full scale
	int silentWaves = 0;      // peak under -80 dBFS
	double fundShareMin = 0.0, fundShareMean = 0.0; // fundamental's share of wave energy
	double fundPhaseStepMax = 0.0; // largest fundamental phase change between neighbouring waves (reliable fundamentals)
	double rmsRangeDb = 0.0, rmsStepMaxDb = 0.0;
	double continuityMax = 0.0, continuityMean = 0.0; // shape distance between neighbouring waves
	double loopDistance = 0.0;                        // last wave against the first
	std::vector<double> aboveLimit;                   // per harmonic limit L: worst share of energy above L (index L)

	// Spectral summary (energy-normalised harmonic magnitudes, averaged over the waves)
	std::vector<double> meanSpectrum;       // 1..H (index 0 unused)
	double centroid = 0.0, spread = 0.0;    // in harmonics
	double rolloff = 0.0;                   // harmonic below which 85% of the energy lies
	double oddEvenDb = 0.0;                 // odd against even harmonic energy (k >= 2 even; odd includes k = 1)
	double evolution = 0.0;                 // mean spectral change between neighbouring waves
	std::vector<double> centroidPath, rmsPath; // per wave: motion trajectories
	std::vector<float> aligned;             // first, middle and last waves, shifted so the fundamental sits at phase 0, unit energy
	std::vector<double> relPhase;           // harmonics 2..16 against the fundamental (k phi1), first/middle/last; NaN if faint
};

Features analyse(const std::vector<float> &table);

struct Requirements {
	int waves = 32;
	bool allowSilentWaves = false;
	double dcMaxDbfs = -80.0;          // clean tables (vintage and source content: warnings only, see check())
	int bandwidth = 127;
	double bandwidthToleranceDb = -60.0; // energy allowed above the limit, dB re the wave's energy (provisional)
	double fundShareMin = 0.0;         // a fundamental floor's target; 0 doesn't check
	bool fundPhaseStability = false;   // bass: the fundamental's phase must stay put
	double fundPhaseStepMax = 0.5;     // rad between neighbouring waves (provisional)
	double rmsStepMaxDb = 12.0;        // between neighbouring waves (provisional)
	double continuityMax = 3.0;        // shape distance between neighbouring waves (provisional; 0..2 is typical)
	bool vintage = false;              // vintage tables alias and offset on purpose: DC and bandwidth become warnings
	bool fromSource = false;           // content kept from a source: source-made failures become warnings
};

struct Finding {
	enum Severity { FAIL, WARN } severity;
	std::string check;
	std::string message;
};

std::vector<Finding> check(const Features &f, const Requirements &r);
bool failed(const std::vector<Finding> &findings);

/** How alike two tables are. Every distance is 0 for identical tables. */
struct Similarity {
	bool exact = false;            // same exported PCM (hash and samples)
	double spectral = 0.0;         // L1 between mean spectra, 0..2
	double centroid = 0.0;         // harmonics
	double spread = 0.0;
	double rolloff = 0.0;
	double oddEvenDb = 0.0;
	double fundShare = 0.0;
	double correlation = 0.0;      // phase-aligned waveform correlation, first/middle/last averaged, -1..1
	double relPhase = 0.0;         // mean |difference| of relative harmonic phases where both are meaningful, rad
	double evolution = 0.0;        // |difference| of mean spectral change
	double trajectory = 0.0;       // centroid path distance, harmonics, and RMS path distance, dB, combined
	double score = 0.0;            // combined distance (see quality.cpp); near-duplicates are below DiversitySettings
};

Similarity compare(const Features &a, const Features &b);

struct DiversitySettings {
	bool rejectExact = true;
	bool rejectNear = true;
	double nearScore = 0.05;       // provisional, from the measured distribution (docs/wavpak/milestone-4/)
	double nearCorrelation = 0.98; // a near-duplicate must also look alike once phase-aligned (provisional)
	/** Source slots only: a candidate further than this from the bank's source (the same score as nearScore) is
	rejected, to keep related variations related. 0: off. */
	double sourceMaxScore = 0.0;
};

bool nearDuplicate(const Similarity &s, const DiversitySettings &d);

} // namespace qa
