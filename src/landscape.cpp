// OSIRIS INTELLIGENCE: coherent 32 x 32 bank landscapes (Phase 2, P2-1). See landscape.hpp and
// docs/phase2/ALGORITHMS.md. Double precision throughout; built with the DSP flags (no fast-math, no FP contraction).

#include "landscape.hpp"

#include "generator.hpp"
#include "quality.hpp"
#include "seeds.hpp"
#include "snapshot.hpp"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>
#include <map>
#include <limits>
#include <sstream>

namespace xy {

typedef std::complex<double> cplx;
static const double PI = 3.14159265358979323846;
static const double NaN = std::numeric_limits<double>::quiet_NaN();

// Seed streams ("XYFIELD", "XYDENS", ...), derived from the master seed with seeds::derive
static const uint64_t STREAM_FIELD = 0x585946494C440000ull;
static const uint64_t STREAM_DENSITY = 0x585944454E530000ull;
static const uint64_t STREAM_MOVEMENT = 0x58594D4F56450000ull;
static const uint64_t STREAM_EVOLVE = 0x585945564F4C0000ull;
static const uint64_t STREAM_GENETIC = 0x585947454E450000ull; // "XYGENE"


// ---------------------------------------------------------------------------------------------------------------------
// Parameters

static const ParamInfo PARAMS[PARAM_COUNT] = {
	{"Brightness", "brightness", "", 0.f, 1.f, 1.f, 0.7f},
	{"Harmonic roll-off", "rolloff", "", 0.f, 4.f, 0.f, 1.f},
	{"Harmonic density", "density", "", 0.f, 1.f, 1.f, 1.f},
	{"Spectral tilt", "tilt", "dB/oct", -12.f, 6.f, 0.f, 0.f},
	{"Waveform shape", "shape", "", 0.f, 4.f, (float)NaN, 2.f},
	{"FM index", "fm-index", "", 0.f, 8.f, 0.f, 0.f},
	{"FM ratio", "fm-ratio", "", 1.f, 8.f, (float)NaN, 2.f},
	{"Wavefolding", "fold", "", 0.f, 1.f, 0.f, 0.f},
	{"Pulse width", "pulse-width", "", 0.02f, 0.5f, (float)NaN, 0.5f},
	{"Formant position", "formant", "", 0.f, 1.f, (float)NaN, 0.3f},
	{"Resonance", "resonance", "dB", 0.f, 24.f, 0.f, 0.f},
	{"Spectral movement", "movement", "", 0.f, 1.f, 0.f, 0.f},
	{"Phase distortion", "phase-distortion", "", 0.f, 1.f, 0.f, 0.f},
	{"Source preservation", "source-preservation", "", 0.f, 1.f, (float)NaN, 0.5f},
	{"Spectral evolution", "mutation", "", 0.f, 1.f, 0.f, 0.f},
	{"Harmonic pitch", "harmonic-pitch", "", 0.f, 1.f, 0.f, 0.f},
	{"Nonlinear character", "nonlinear", "", 0.f, 1.f, 0.f, 0.f},
	{"Genetic mutation", "genetic", "", 0.f, 1.f, 0.f, 0.f},
};

const ParamInfo &paramInfo(Param p) { return PARAMS[p]; }
bool processesSource(Param p) { return !isnan(PARAMS[p].neutral); }

const char *curveName(Curve c) {
	static const char *n[CURVE_COUNT] = {"Linear", "Exponential", "Logarithmic", "S-curve", "Steps"};
	return c >= 0 && c < CURVE_COUNT ? n[c] : "?";
}
const char *topologyName(Topology t) {
	static const char *n[TOPOLOGY_COUNT] = {"Open", "Circular", "Mirrored", "Stepped"};
	return t >= 0 && t < TOPOLOGY_COUNT ? n[t] : "?";
}
const char *transitionModeName(TransitionMode m) {
	static const char *n[TRANSITION_MODE_COUNT] = {"Original", "Soft", "Medium", "Deep", "Adaptive", "Custom"};
	return m >= 0 && m < TRANSITION_MODE_COUNT ? n[m] : "?";
}
const char *transitionCurveName(TransitionCurve c) {
	static const char *n[TRANSITION_CURVE_COUNT] = {"Raised cosine", "Smoothstep", "Linear", "Gaussian"};
	return c >= 0 && c < TRANSITION_CURVE_COUNT ? n[c] : "?";
}
const char *characterName(CharacterProfile c) {
	static const char *n[CHAR_COUNT] = {"Custom", "Deep", "Dark Analogue", "Warm", "Balanced", "Bright", "Aggressive",
		"Experimental"};
	return c >= 0 && c < CHAR_COUNT ? n[c] : "?";
}
const char *targetName(TargetMode t) {
	static const char *n[TM_COUNT] = {"General Purpose", "Unison", "Bend", "Fold", "Sync", "Noise", "FM",
		"Fidelity (LoFi)", "Sub Friendly", "Experimental"};
	return t >= 0 && t < TM_COUNT ? n[t] : "?";
}
const char *targetNote(TargetMode t) {
	switch (t) {
		case TM_UNISON: return "Hypothesis: detuned copies beat; a strong fundamental (share >= 30%) and moderate bandwidth (64) keep the stack clear.";
		case TM_BEND: return "Hypothesis: the module's Bend compression is undocumented; bandwidth 32 leaves room for the harmonics it adds.";
		case TM_FOLD: return "Hypothesis: folding generates harmonics from amplitude (published for analogue folders); simple sources (16 harmonics) leave room.";
		case TM_SYNC: return "Hypothesis: sync repeats the cycle within a Hanning window; bandwidth 32 limits the content the window then spreads.";
		case TM_NOISE: return "Hypothesis: phase noise is more audible on simple, smooth waves: 16 harmonics, smoothed levels.";
		case TM_FM: return "Hypothesis: FM/PM sidebands grow with the modulator's content (Chowning 1973); near-sine sources (8 harmonics).";
		case TM_FIDELITY: return "Fidelity (LoFi) is the module's resolution reduction, not a timbre mode; bandwidth 32 favours content that survives it (unmeasured).";
		case TM_SUB: return "Ours: the sub is -1/-2 octave copies or a square/sine/triangle; a dominant fundamental (share >= 50%) keeps the low end together.";
		case TM_EXPERIMENTAL: return "No constraints.";
		default: return "Phase 1 defaults: no constraints.";
	}
}

void applyCharacter(Profile *p, CharacterProfile c) {
	// tilt dB/oct, roll-off corner (harmonic), slope, bandwidth, saturation gain, smoothing sigma (PROPOSAL.md 4.5)
	struct Row { float tilt, corner, slope; int bw; float sat, sigma; };
	static const Row rows[CHAR_COUNT] = {
		{0, 0, 0, 0, 0, 0},              // custom: unchanged
		{-6.f, 6.f, 2.0f, 32, 1.f, 2.f},
		{-4.5f, 10.f, 1.5f, 48, 2.f, 1.5f},
		{-3.f, 16.f, 1.2f, 64, 1.5f, 1.f},
		{-1.5f, 24.f, 1.0f, 96, 1.f, 0.5f},
		{0.f, 48.f, 0.5f, 127, 1.f, 0.f},
		{1.f, 64.f, 0.3f, 127, 4.f, 0.f},
		{0.f, 128.f, 0.f, 127, 1.f, 0.f},
	};
	p->characterProfile = c;
	if (c == CHAR_CUSTOM)
		return;
	const Row &r = rows[c];
	p->base[TILT] = r.tilt;
	p->base[BRIGHTNESS] = (float)std::max(0.0, std::min(1.0, (log2((double)r.corner) - 1.0) / 6.0));
	p->base[ROLLOFF] = r.slope;
	p->bandwidth = r.bw;
	p->base[NONLINEAR] = (float)std::max(0.0, std::min(1.0, (r.sat - 1.0) / 7.0 * 1.4)); // gain 1..4 -> drive 0..0.6
	p->character.smoothing = r.sigma;
	p->character.preservePeaks = true;
	if (c == CHAR_EXPERIMENTAL) {
		p->character = Character();
		p->base[NONLINEAR] = 0.f;
	}
}

void applyTarget(Profile *p, TargetMode t) {
	p->target = t;
	Character &c = p->character;
	switch (t) {
		case TM_UNISON: p->bandwidth = 64; c.fundamentalFloor = 0.3f; break;
		case TM_BEND: p->bandwidth = 32; break;
		case TM_FOLD: p->bandwidth = 16; p->base[FOLD] = 0.f; break;
		case TM_SYNC: p->bandwidth = 32; break;
		case TM_NOISE: p->bandwidth = 16; c.smoothing = std::max(c.smoothing, 1.f); break;
		case TM_FM: p->bandwidth = 8; p->base[FM_INDEX] = 0.f; break;
		case TM_FIDELITY: p->bandwidth = 32; break;
		case TM_SUB: p->bandwidth = 64; c.fundamentalFloor = 0.5f; break;
		default: break;
	}
}

const char *ladderLayoutName(LadderLayout l) {
	static const char *n[LADDER_LAYOUT_COUNT] = {"Ladder 1-8", "Octaves", "Octaves and fifths", "Harmonic series", "Custom"};
	return l >= 0 && l < LADDER_LAYOUT_COUNT ? n[l] : "?";
}

std::vector<int> ladderLayout(LadderLayout l, int n) {
	switch (l) {
		case LL_LADDER: return {1, 2, 3, 4, 5, 6, 8};
		case LL_OCTAVES: return {1, 2, 4, 8};
		case LL_OCTAVES_FIFTHS: return {1, 2, 3, 4, 6, 8};
		case LL_SERIES: {
			std::vector<int> v;
			for (int i = 1; i <= std::max(2, std::min(16, n)); i++)
				v.push_back(i);
			return v;
		}
		default: return std::vector<int>();
	}
}

static std::string intervalName(int ratio) {
	// ratio = 2^a * b, b odd: octaves plus an interval of the harmonic series
	int oct = 0, r = ratio;
	while (r % 2 == 0 && r > 1) {
		r /= 2;
		oct++;
	}
	int extraOct = 0;
	while ((1 << (extraOct + 1)) <= r)
		extraOct++;
	oct += extraOct;
	const char *name = "";
	switch (r) {
		case 1: name = ""; break;
		case 3: name = " and a fifth"; break;
		case 5: name = " and a major third"; break;
		case 7: name = " and a (flat) minor seventh"; break;
		case 9: name = " and a major second"; break;
		case 11: name = " and an (sharp) fourth"; break;
		case 13: name = " and a (flat) sixth"; break;
		case 15: name = " and a major seventh"; break;
		default: name = " and more"; break;
	}
	std::string o = oct == 1 ? "an octave" : oct == 2 ? "two octaves" : oct == 3 ? "three octaves" : oct == 4 ? "four octaves" :
		std::to_string(oct) + " octaves";
	return o + name;
}

std::vector<RungInfo> ladderReport(const Profile &p) {
	std::vector<RungInfo> out;
	double rate = p.character.registerRate;
	for (int m : p.ladder) {
		RungInfo r;
		r.multiple = m;
		r.sourceHarmonics = p.bandwidth / std::max(1, m);
		int top = std::max(1, r.sourceHarmonics) * m;
		r.highestNoteHz = rate * 0.5 / top;
		r.subRatio = 2 * m;
		r.interval = intervalName(2 * m);
		if (r.sourceHarmonics < 4)
			r.warning = "only " + std::to_string(r.sourceHarmonics) + " source harmonics fit: close to a sine, it can't carry the timbre";
		out.push_back(r);
	}
	return out;
}

std::vector<int> smoothRegions(const Analysis &a, double percentile, std::vector<int> *labels) {
	std::vector<double> ds;
	for (const Edge &e : a.edges)
		if ((e.dir == DIR_X || e.dir == DIR_Y) && !e.intentional && !e.wrap)
			ds.push_back(e.distance);
	std::sort(ds.begin(), ds.end());
	double limit = ds.empty() ? 0.0 : ds[(size_t)std::min(ds.size() - 1.0, floor(percentile * (ds.size() - 1)))];
	std::vector<int> parent(CELLS);
	for (int c = 0; c < CELLS; c++)
		parent[c] = c;
	std::function<int(int)> root = [&](int c) { return parent[c] == c ? c : parent[c] = root(parent[c]); };
	for (const Edge &e : a.edges) {
		if ((e.dir != DIR_X && e.dir != DIR_Y) || e.intentional || e.wrap)
			continue;
		int c0 = e.x * N + e.y, c1 = e.dir == DIR_X ? (e.x + 1) * N + e.y : e.x * N + e.y + 1;
		if (e.distance <= limit)
			parent[root(c0)] = root(c1);
	}
	labels->assign(CELLS, -1);
	std::map<int, int> ids, count;
	std::vector<int> sizes;
	for (int c = 0; c < CELLS; c++)
		count[root(c)]++;
	// regions: components joined by smooth edges, at least 4 cells
	for (int c = 0; c < CELLS; c++) {
		int r = root(c);
		if (count[r] < 4)
			continue;
		if (!ids.count(r)) {
			ids[r] = (int)sizes.size();
			sizes.push_back(0);
		}
		(*labels)[c] = ids[r];
		sizes[ids[r]]++;
	}
	return sizes;
}

const char *ladderBlendName(LadderBlend b) {
	static const char *n[LADDER_BLEND_COUNT] = {"Linear", "Equal power", "Energy compensated"};
	return b >= 0 && b < LADDER_BLEND_COUNT ? n[b] : "?";
}

void Transition::widths(float *wx, float *wy) const {
	float w = mode == T_SOFT ? 2.f : mode == T_MEDIUM ? 4.f : mode == T_DEEP ? 8.f : 0.f;
	if (mode == T_CUSTOM) {
		*wx = radiusX;
		*wy = radiusY;
		return;
	}
	*wx = *wy = w;
}

Genetic::Genetic() {
	settings = evo::moderate();
	settings.waves = N;
	settings.gain = evo::Mutation::SOURCE_RMS;
	settings.preservation = 0.3f;
}

const char *levelName(Level l) {
	static const char *n[LEVEL_COUNT] = {"Bank peak", "Wave peak"};
	return l >= 0 && l < LEVEL_COUNT ? n[l] : "?";
}

static double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

static double curveValue(Curve c, double s, double k, int steps) {
	s = clampd(s, 0.0, 1.0);
	if (k < 1e-3)
		k = 1e-3;
	switch (c) {
		case EXPONENTIAL: return (exp(k * s) - 1.0) / (exp(k) - 1.0);
		case LOGARITHMIC: return log(1.0 + s * (exp(k) - 1.0)) / k;
		case S_CURVE: {
			double g = 2.0 * k;
			double lo = 1.0 / (1.0 + exp(g * 0.5)), hi = 1.0 / (1.0 + exp(-g * 0.5));
			return (1.0 / (1.0 + exp(-g * (s - 0.5))) - lo) / (hi - lo);
		}
		case CURVE_STEPS: {
			int n = steps < 2 ? 2 : (steps > N ? N : steps);
			int q = (int)floor(s * n);
			if (q > n - 1)
				q = n - 1;
			return (double)q / (n - 1);
		}
		default: return s;
	}
}

float Assignment::at(float s) const {
	double t = reversed ? 1.0 - s : s;
	double c = curveValue(curve, t, shape, steps);
	double u = clampd(offset + range * (c - 0.5), 0.0, 1.0);
	return (float)(lo + (hi - lo) * u);
}

static int plateau(int i, int steps) {
	int n = steps < 2 ? 2 : (steps > N ? N : steps);
	int q = i * n / N;
	return q > n - 1 ? n - 1 : q;
}

float AxisConfig::position(int i) const {
	switch (topology) {
		case CIRCULAR: return (float)((1.0 - cos(2.0 * PI * i / N)) * 0.5);
		case MIRRORED: return (float)(1.0 - fabs(2.0 * i / (N - 1) - 1.0));
		case STEPPED: {
			int n = steps < 2 ? 2 : (steps > N ? N : steps);
			return (float)plateau(i, n) / (n - 1);
		}
		default: return (float)i / (N - 1);
	}
}

float AxisConfig::noisePosition(int i) const {
	if (topology == CIRCULAR)
		return (float)i / N;
	return position(i);
}

bool AxisConfig::stepBoundary(int i) const {
	if (i < 0 || i >= N - 1)
		return false;
	if (topology == STEPPED && plateau(i, steps) != plateau(i + 1, steps))
		return true;
	// a stepped curve on an assignment jumps on purpose too
	for (const Assignment &a : assignments)
		if (a.curve == CURVE_STEPS && a.at(position(i)) != a.at(position(i + 1)))
			return true;
	return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Mapping

void AxisMapping::toCard(int x, int y, int *file, int *wave) const {
	int f = xSelectsFile ? x : y, w = xSelectsFile ? y : x;
	if (reverseFile)
		f = N - 1 - f;
	if (reverseWave)
		w = N - 1 - w;
	*file = f;
	*wave = w;
}

void AxisMapping::fromCard(int file, int wave, int *x, int *y) const {
	int f = reverseFile ? N - 1 - file : file, w = reverseWave ? N - 1 - wave : wave;
	*x = xSelectsFile ? f : w;
	*y = xSelectsFile ? w : f;
}

std::string AxisMapping::describe() const {
	std::string s = xSelectsFile ? "X = file, Y = wave" : "X = wave, Y = file";
	if (reverseFile)
		s += ", files reversed";
	if (reverseWave)
		s += ", waves reversed";
	s += verified ? " (measured)" : " (unverified)";
	return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// Profiles and presets

Profile::Profile() {
	for (int p = 0; p < PARAM_COUNT; p++)
		base[p] = PARAMS[p].def;
	ladder = {1, 2, 3, 4, 5, 6, 8};
	transition.mode = T_ADAPTIVE; // P2-1a: the proposed starting preference (subject to listening tests)
}

static Assignment assign(Param p, float lo, float hi, Curve c = LINEAR, float shape = 3.f, int steps = 4) {
	Assignment a;
	a.param = p;
	a.lo = lo;
	a.hi = hi;
	a.curve = c;
	a.shape = shape;
	a.steps = steps;
	return a;
}

std::vector<std::string> presetNames() {
	return {"Analogue Morph", "Dark Reese Evolution", "Bristol Rollers", "Neuro Matrix", "Acid Matrix", "FM Matrix",
		"Harmonic Ladder", "Formant Matrix", "Organic Evolution", "Metallic Percussion", "Vintage Digital",
		"Warm Atmospheric", "Controlled Chaos", "User Defined"};
}

Profile preset(const std::string &name) {
	Profile p;
	p.name = name;
	float *b = p.base;
	if (name == "Analogue Morph") {
		p.x.assignments.push_back(assign(SHAPE, 1.f, 3.f));
		p.y.assignments.push_back(assign(BRIGHTNESS, 0.2f, 0.9f, EXPONENTIAL, 2.f));
	}
	else if (name == "Dark Reese Evolution") {
		b[SHAPE] = 2.f;
		b[TILT] = -3.f;
		b[ROLLOFF] = 2.f;
		p.x.assignments.push_back(assign(MOVEMENT, 0.f, 0.8f));
		p.y.assignments.push_back(assign(BRIGHTNESS, 0.1f, 0.5f));
	}
	else if (name == "Bristol Rollers") {
		b[SHAPE] = 2.f;
		b[BRIGHTNESS] = 0.45f;
		b[RESONANCE] = 9.f;
		p.x.assignments.push_back(assign(FORMANT, 0.1f, 0.45f));
		p.y.topology = MIRRORED;
		p.y.assignments.push_back(assign(NONLINEAR, 0.f, 0.5f));
	}
	else if (name == "Neuro Matrix") {
		b[SHAPE] = 0.f;
		b[BRIGHTNESS] = 0.8f;
		b[FM_INDEX] = 2.f;
		p.x.assignments.push_back(assign(FM_RATIO, 1.f, 4.f, CURVE_STEPS, 3.f, 4));
		p.y.assignments.push_back(assign(FOLD, 0.f, 0.7f));
		p.y.assignments.push_back(assign(RESONANCE, 0.f, 12.f));
	}
	else if (name == "Acid Matrix") {
		b[SHAPE] = 2.f;
		b[ROLLOFF] = 2.f;
		p.x.assignments.push_back(assign(RESONANCE, 0.f, 18.f));
		p.y.assignments.push_back(assign(BRIGHTNESS, 0.15f, 0.85f));
		p.y.assignments.push_back(assign(FORMANT, 0.15f, 0.6f));
	}
	else if (name == "FM Matrix") {
		b[SHAPE] = 0.f;
		p.x.assignments.push_back(assign(FM_RATIO, 1.f, 8.f, CURVE_STEPS, 3.f, 8));
		p.y.assignments.push_back(assign(FM_INDEX, 0.f, 6.f, EXPONENTIAL, 2.f));
	}
	else if (name == "Harmonic Ladder") {
		b[BRIGHTNESS] = 0.7f;
		p.x.assignments.push_back(assign(SHAPE, 0.f, 3.f));
		p.y.assignments.push_back(assign(HARMONIC_PITCH, 0.f, 1.f, CURVE_STEPS, 3.f, 7));
	}
	else if (name == "Formant Matrix") {
		b[SHAPE] = 2.f;
		b[BRIGHTNESS] = 0.8f;
		p.x.assignments.push_back(assign(FORMANT, 0.1f, 0.7f));
		p.y.assignments.push_back(assign(RESONANCE, 3.f, 20.f));
	}
	else if (name == "Organic Evolution") {
		b[TILT] = -2.f;
		p.evolutionScale = 2.f;
		p.x.assignments.push_back(assign(MUTATION, 0.f, 0.5f));
		p.y.assignments.push_back(assign(MOVEMENT, 0.f, 0.6f));
	}
	else if (name == "Metallic Percussion") {
		b[SHAPE] = 0.f;
		b[FM_RATIO] = 3.5f;
		p.x.assignments.push_back(assign(DENSITY, 1.f, 0.25f));
		p.y.assignments.push_back(assign(FM_INDEX, 0.f, 5.f));
	}
	else if (name == "Vintage Digital") {
		b[SHAPE] = 4.f;
		b[BRIGHTNESS] = 1.f;
		b[ROLLOFF] = 0.f;
		p.x.assignments.push_back(assign(PULSE_WIDTH, 0.5f, 0.05f));
		p.y.assignments.push_back(assign(PHASE_DIST, 0.f, 0.9f));
	}
	else if (name == "Warm Atmospheric") {
		b[SHAPE] = 1.5f;
		b[BRIGHTNESS] = 0.5f;
		b[MUTATION] = 0.15f;
		p.x.assignments.push_back(assign(TILT, -6.f, -2.f));
		p.y.topology = CIRCULAR;
		p.y.assignments.push_back(assign(MOVEMENT, 0.f, 0.7f));
	}
	else if (name == "Controlled Chaos") {
		p.evolutionScale = 4.f;
		p.x.assignments.push_back(assign(MUTATION, 0.2f, 0.9f));
		p.y.topology = STEPPED;
		p.y.steps = 4;
		p.y.assignments.push_back(assign(FOLD, 0.f, 0.8f));
	}
	else { // User Defined
		p.name = "User Defined";
		p.x.assignments.push_back(assign(BRIGHTNESS, 0.2f, 0.9f));
		p.y.assignments.push_back(assign(SHAPE, 0.f, 2.f));
	}
	return p;
}

std::string describeAxis(const AxisConfig &a) {
	std::string s = topologyName(a.topology);
	if (a.topology == STEPPED)
		s += " (" + std::to_string(a.steps) + " steps)";
	s += ":";
	if (a.assignments.empty())
		s += " no parameters";
	for (size_t i = 0; i < a.assignments.size(); i++) {
		const Assignment &x = a.assignments[i];
		char buf[200];
		snprintf(buf, sizeof buf, "%s %s %g to %g%s%s%s", i ? ";" : "", PARAMS[x.param].name, x.reversed ? x.hi : x.lo,
			x.reversed ? x.lo : x.hi, *PARAMS[x.param].unit ? " " : "", PARAMS[x.param].unit,
			x.curve == LINEAR ? "" : (std::string(", ") + curveName(x.curve)).c_str());
		s += buf;
	}
	return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// Profile text

static std::string fnum(double v) {
	char b[40];
	snprintf(b, sizeof b, "%.9g", v);
	return b;
}

static std::string hexWave(const std::vector<float> &w) {
	std::string s;
	char b[16];
	for (float f : w) {
		uint32_t u;
		memcpy(&u, &f, 4);
		snprintf(b, sizeof b, "%08X", u);
		s += b;
	}
	return s;
}

static bool unhexWave(const std::string &s, std::vector<float> *w) {
	if (s.size() != (size_t)WAVE * 8)
		return false;
	w->resize(WAVE);
	for (int i = 0; i < WAVE; i++) {
		uint32_t u = 0;
		for (int j = 0; j < 8; j++) {
			char c = s[i * 8 + j];
			int d = c >= '0' && c <= '9' ? c - '0' : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1);
			if (d < 0)
				return false;
			u = u << 4 | (uint32_t)d;
		}
		memcpy(&(*w)[i], &u, 4);
	}
	return true;
}

static void saveAxis(std::ostringstream &o, const char *name, const AxisConfig &a) {
	o << "axis " << name << " " << a.topology << " " << a.steps << "\n";
	for (const Assignment &x : a.assignments)
		o << "assign " << name << " " << PARAMS[x.param].key << " " << fnum(x.lo) << " " << fnum(x.hi) << " "
		  << x.curve << " " << fnum(x.shape) << " " << x.steps << " " << (x.reversed ? 1 : 0) << " " << fnum(x.range)
		  << " " << fnum(x.offset) << "\n";
}

std::string saveProfile(const Profile &p) {
	std::ostringstream o;
	o << "xy-profile " << LANDSCAPE_VERSION << "\n";
	o << "name " << p.name << "\n";
	for (int i = 0; i < PARAM_COUNT; i++)
		o << "base " << PARAMS[i].key << " " << fnum(p.base[i]) << "\n";
	saveAxis(o, "x", p.x);
	saveAxis(o, "y", p.y);
	o << "evolution-scale " << fnum(p.evolutionScale) << "\n";
	o << "ladder";
	for (int m : p.ladder)
		o << " " << m;
	o << "\n";
	o << "bandwidth " << p.bandwidth << "\n";
	o << "level " << p.level << "\n";
	o << "anchor-radius " << fnum(p.anchorRadius) << "\n";
	o << "interpolation " << p.interpolation << "\n";
	const Transition &t = p.transition;
	o << "transition " << t.mode << " " << t.curve << " " << fnum(t.radiusX) << " " << fnum(t.radiusY) << " "
	  << fnum(t.amount) << " " << (t.preserveFundamental ? 1 : 0) << " " << (t.protectGain ? 1 : 0) << " "
	  << fnum(t.adaptiveMax) << "\n";
	const evo::Mutation &g = p.genetic.settings;
	o << "genetic " << fnum(g.amplitude) << " " << fnum(g.phase) << " " << fnum(g.envelope) << " " << fnum(g.tilt) << " "
	  << fnum(g.addRemove) << " " << fnum(g.formant) << " " << fnum(g.nonlinear) << " " << fnum(g.movement) << " "
	  << fnum(g.preservation) << " " << (g.protectFundamental ? 1 : 0) << " " << g.gain;
	for (int h : g.protectedHarmonics)
		o << " " << h;
	o << "\n";
	o << "ladder-blend " << p.ladderBlend << "\n";
	o << "gain-slope " << fnum(p.gainSlopeDb) << "\n";
	const Character &ch = p.character;
	o << "character " << p.characterProfile << " " << p.target << " " << fnum(ch.oddEven) << " " << fnum(ch.smoothing) << " "
	  << (ch.preservePeaks ? 1 : 0) << " " << fnum(ch.fundamentalFloor) << " " << fnum(ch.registerNote) << " "
	  << fnum(ch.registerRate) << "\n";
	for (const Anchor &a : p.anchors) {
		o << "anchor " << a.x << " " << a.y << " " << a.snapshotId << " " << a.snapshotWave << " "
		  << seeds::toHex(a.fingerprint) << " " << a.name << "\n";
		o << "anchor-wave " << hexWave(a.wave) << "\n";
	}
	o << "end\n";
	return o.str();
}

static int paramByKey(const std::string &k) {
	for (int i = 0; i < PARAM_COUNT; i++)
		if (k == PARAMS[i].key)
			return i;
	return -1;
}

bool loadProfile(const std::string &text, Profile *out, std::string *error) {
	Profile p;
	p.x.assignments.clear();
	p.y.assignments.clear();
	// profiles saved before P2-1a/b have no transition or gain-slope lines: they load with P2-1's behaviour
	p.transition.mode = T_ORIGINAL;
	p.gainSlopeDb = 0.f;
	std::istringstream in(text);
	std::string line;
	bool header = false, ended = false;
	int lineNo = 0;
	auto fail = [&](const std::string &why) {
		if (error)
			*error = "line " + std::to_string(lineNo) + ": " + why;
		return false;
	};
	while (std::getline(in, line)) {
		lineNo++;
		if (line.empty())
			continue;
		std::istringstream ls(line);
		std::string key;
		ls >> key;
		if (!header) {
			int v = 0;
			if (key != "xy-profile" || !(ls >> v) || v < 1 || v > LANDSCAPE_VERSION)
				return fail("not an XY profile (or a newer version)");
			header = true;
			continue;
		}
		if (key == "name") {
			std::string rest;
			std::getline(ls, rest);
			p.name = rest.size() > 1 ? rest.substr(1) : "";
		}
		else if (key == "base") {
			std::string k;
			double v;
			if (!(ls >> k >> v))
				return fail("bad base value");
			int i = paramByKey(k);
			if (i >= 0) // unknown parameters (from a newer version) are ignored
				p.base[i] = (float)v;
		}
		else if (key == "axis") {
			std::string a;
			int t, s;
			if (!(ls >> a >> t >> s) || (a != "x" && a != "y") || t < 0 || t >= TOPOLOGY_COUNT)
				return fail("bad axis");
			AxisConfig &ax = a == "x" ? p.x : p.y;
			ax.topology = (Topology)t;
			ax.steps = s;
		}
		else if (key == "assign") {
			std::string a, k;
			Assignment x;
			int curve, rev;
			double lo, hi, shape, range, offset;
			if (!(ls >> a >> k >> lo >> hi >> curve >> shape >> x.steps >> rev >> range >> offset) ||
				(a != "x" && a != "y") || curve < 0 || curve >= CURVE_COUNT)
				return fail("bad assignment");
			int i = paramByKey(k);
			if (i < 0)
				continue;
			x.param = (Param)i;
			x.lo = (float)lo;
			x.hi = (float)hi;
			x.curve = (Curve)curve;
			x.shape = (float)shape;
			x.reversed = rev != 0;
			x.range = (float)range;
			x.offset = (float)offset;
			(a == "x" ? p.x : p.y).assignments.push_back(x);
		}
		else if (key == "evolution-scale") {
			double v;
			if (!(ls >> v))
				return fail("bad evolution scale");
			p.evolutionScale = (float)v;
		}
		else if (key == "ladder") {
			p.ladder.clear();
			int m;
			while (ls >> m)
				p.ladder.push_back(m);
		}
		else if (key == "bandwidth") {
			if (!(ls >> p.bandwidth))
				return fail("bad bandwidth");
		}
		else if (key == "level") {
			int l;
			if (!(ls >> l) || l < 0 || l >= LEVEL_COUNT)
				return fail("bad level");
			p.level = (Level)l;
		}
		else if (key == "anchor-radius") {
			double v;
			if (!(ls >> v))
				return fail("bad anchor radius");
			p.anchorRadius = (float)v;
		}
		else if (key == "interpolation") {
			int v;
			if (!(ls >> v) || v < 0 || v >= Profile::INTERPOLATION_COUNT)
				return fail("bad interpolation");
			p.interpolation = (Profile::Interpolation)v;
		}
		else if (key == "transition") {
			int m, c, pf, pg;
			double rx, ry, am, amax;
			if (!(ls >> m >> c >> rx >> ry >> am >> pf >> pg >> amax) || m < 0 || m >= TRANSITION_MODE_COUNT || c < 0 ||
				c >= TRANSITION_CURVE_COUNT)
				return fail("bad transition");
			p.transition.mode = (TransitionMode)m;
			p.transition.curve = (TransitionCurve)c;
			p.transition.radiusX = (float)rx;
			p.transition.radiusY = (float)ry;
			p.transition.amount = (float)am;
			p.transition.preserveFundamental = pf != 0;
			p.transition.protectGain = pg != 0;
			p.transition.adaptiveMax = (float)amax;
		}
		else if (key == "genetic") {
			evo::Mutation &g = p.genetic.settings;
			double v[9];
			int pf, gain;
			for (int i = 0; i < 9; i++)
				if (!(ls >> v[i]))
					return fail("bad genetic settings");
			if (!(ls >> pf >> gain) || gain < 0 || gain > 3)
				return fail("bad genetic settings");
			g.amplitude = (float)v[0], g.phase = (float)v[1], g.envelope = (float)v[2], g.tilt = (float)v[3];
			g.addRemove = (float)v[4], g.formant = (float)v[5], g.nonlinear = (float)v[6], g.movement = (float)v[7];
			g.preservation = (float)v[8];
			g.protectFundamental = pf != 0;
			g.gain = (evo::Mutation::Gain)gain;
			g.protectedHarmonics.clear();
			int h;
			while (ls >> h)
				g.protectedHarmonics.push_back(h);
		}
		else if (key == "ladder-blend") {
			int b;
			if (!(ls >> b) || b < 0 || b >= LADDER_BLEND_COUNT)
				return fail("bad ladder blend");
			p.ladderBlend = (LadderBlend)b;
		}
		else if (key == "character") {
			int cp, tm, pp;
			double oe, sm, ff, rn, rr;
			if (!(ls >> cp >> tm >> oe >> sm >> pp >> ff >> rn >> rr) || cp < 0 || cp >= CHAR_COUNT || tm < 0 || tm >= TM_COUNT)
				return fail("bad character");
			p.characterProfile = (CharacterProfile)cp;
			p.target = (TargetMode)tm;
			p.character.oddEven = (float)oe;
			p.character.smoothing = (float)sm;
			p.character.preservePeaks = pp != 0;
			p.character.fundamentalFloor = (float)ff;
			p.character.registerNote = (float)rn;
			p.character.registerRate = (float)rr;
		}
		else if (key == "gain-slope") {
			double v;
			if (!(ls >> v))
				return fail("bad gain slope");
			p.gainSlopeDb = (float)v;
		}
		else if (key == "anchor") {
			Anchor a;
			std::string fp, rest;
			if (!(ls >> a.x >> a.y >> a.snapshotId >> a.snapshotWave >> fp) || !seeds::fromHex(fp, &a.fingerprint))
				return fail("bad anchor");
			std::getline(ls, rest);
			a.name = rest.size() > 1 ? rest.substr(1) : "";
			p.anchors.push_back(a);
		}
		else if (key == "anchor-wave") {
			std::string h;
			if (p.anchors.empty() || !(ls >> h) || !unhexWave(h, &p.anchors.back().wave))
				return fail("bad anchor wave");
			if (snap::fingerprint(p.anchors.back().wave, std::vector<int>()) != p.anchors.back().fingerprint)
				return fail("anchor wave doesn't match its fingerprint (corrupted)");
		}
		else if (key == "end") {
			ended = true;
			break;
		}
		// unknown keys (a newer version) are ignored
	}
	if (!header)
		return fail("empty");
	if (!ended)
		return fail("truncated (no end line)");
	for (const Anchor &a : p.anchors)
		if (a.wave.size() != (size_t)WAVE)
			return fail("anchor without its wave");
	*out = p;
	return true;
}

std::vector<std::string> validate(const Profile &p) {
	std::vector<std::string> v;
	for (int i = 0; i < PARAM_COUNT; i++)
		if (!(p.base[i] >= PARAMS[i].min && p.base[i] <= PARAMS[i].max))
			v.push_back(std::string(PARAMS[i].name) + ": base value outside its range");
	const AxisConfig *axes[2] = {&p.x, &p.y};
	for (int a = 0; a < 2; a++) {
		const AxisConfig &ax = *axes[a];
		if (ax.topology == STEPPED && (ax.steps < 2 || ax.steps > N))
			v.push_back(std::string(a ? "Y" : "X") + " axis: stepped needs 2 to 32 steps");
		for (const Assignment &x : ax.assignments) {
			const ParamInfo &pi = PARAMS[x.param];
			if (!(x.lo >= pi.min && x.lo <= pi.max && x.hi >= pi.min && x.hi <= pi.max))
				v.push_back(std::string(a ? "Y" : "X") + " axis: " + pi.name + " range outside " + fnum(pi.min) +
					" to " + fnum(pi.max));
			if (!(x.range >= 0.f && x.range <= 1.f && x.offset >= 0.f && x.offset <= 1.f))
				v.push_back(std::string(a ? "Y" : "X") + " axis: " + pi.name + " range and offset must be 0..1");
			if (x.curve == CURVE_STEPS && (x.steps < 2 || x.steps > N))
				v.push_back(std::string(a ? "Y" : "X") + " axis: " + pi.name + " needs 2 to 32 steps");
			if (!(x.shape > 0.f && x.shape <= 20.f))
				v.push_back(std::string(a ? "Y" : "X") + " axis: " + pi.name + " curve shape must be 0..20");
		}
	}
	if (p.ladder.empty())
		v.push_back("The harmonic ladder needs at least one multiplier");
	for (int m : p.ladder)
		if (m < 1 || m > 16) {
			v.push_back("Harmonic ladder multipliers must be whole numbers from 1 to 16");
			break;
		}
	if (p.bandwidth < 1 || p.bandwidth > K)
		v.push_back("Bandwidth must be 1 to 127 harmonics");
	if (!(p.anchorRadius >= 0.5f && p.anchorRadius <= 64.f))
		v.push_back("Anchor radius must be 0.5 to 64 cells");
	if (!(p.evolutionScale >= 1.f && p.evolutionScale <= 4.f))
		v.push_back("Evolution scale must be 1 to 4");
	if (!(p.transition.amount >= 0.f && p.transition.amount <= 1.f))
		v.push_back("Source influence must be 0 to 1");
	if (!(p.transition.radiusX >= 0.f && p.transition.radiusX <= 32.f && p.transition.radiusY >= 0.f &&
		p.transition.radiusY <= 32.f && p.transition.adaptiveMax >= 1.f && p.transition.adaptiveMax <= 32.f))
		v.push_back("Transition widths must be 0 to 32 cells (adaptive maximum 1 to 32)");
	if (!(p.character.oddEven >= -1.f && p.character.oddEven <= 1.f && p.character.smoothing >= 0.f &&
		p.character.smoothing <= 4.f && p.character.fundamentalFloor >= 0.f && p.character.fundamentalFloor <= 0.9f &&
		p.character.registerNote >= 0.f && p.character.registerNote <= 127.f && p.character.registerRate >= 8000.f &&
		p.character.registerRate <= 384000.f))
		v.push_back("Spectral character settings out of range");
	if (!(p.gainSlopeDb >= 0.f && p.gainSlopeDb <= 12.f))
		v.push_back("Gain slope must be 0 to 12 dB per cell");
	{
		const evo::Mutation &g = p.genetic.settings;
		float ops[9] = {g.amplitude, g.phase, g.envelope, g.tilt, g.addRemove, g.formant, g.nonlinear, g.movement,
			g.preservation};
		for (float o : ops)
			if (!(o >= 0.f && o <= 1.f)) {
				v.push_back("Genetic mutation settings must be 0 to 1");
				break;
			}
		for (int h : g.protectedHarmonics)
			if (h < 1 || h > K) {
				v.push_back("Protected harmonics must be 1 to 127");
				break;
			}
	}
	for (size_t i = 0; i < p.anchors.size(); i++) {
		const Anchor &a = p.anchors[i];
		if (a.x < 0 || a.x >= N || a.y < 0 || a.y >= N)
			v.push_back("Anchor " + a.name + " is outside the 32 x 32 grid");
		if (a.wave.size() != (size_t)WAVE)
			v.push_back("Anchor " + a.name + " isn't one 256-sample wave");
		else
			for (float s : a.wave)
				if (!std::isfinite(s)) {
					v.push_back("Anchor " + a.name + " has a non-finite sample");
					break;
				}
		for (size_t j = 0; j < i; j++)
			if (p.anchors[j].x == a.x && p.anchors[j].y == a.y)
				v.push_back("Two anchors on cell " + std::to_string(a.x + 1) + ", " + std::to_string(a.y + 1));
	}
	return v;
}

// ---------------------------------------------------------------------------------------------------------------------
// FFT (radix 2, double, deterministic). Forward uses e^{-i}, inverse e^{+i}, both unnormalised.

struct Twiddles {
	int n;
	std::vector<double> c, s;
	explicit Twiddles(int n) : n(n), c(n / 2), s(n / 2) {
		for (int i = 0; i < n / 2; i++) {
			c[i] = cos(2.0 * PI * i / n);
			s[i] = sin(2.0 * PI * i / n);
		}
	}
};

static void fft(std::vector<cplx> &a, bool inverse) {
	static const Twiddles t256(256), t4096(4096), t8192(8192);
	int n = (int)a.size();
	const Twiddles &t = n == 256 ? t256 : (n == 4096 ? t4096 : t8192);
	for (int i = 1, j = 0; i < n; i++) {
		int bit = n >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
			std::swap(a[i], a[j]);
	}
	for (int m = 2; m <= n; m <<= 1) {
		int step = n / m;
		for (int start = 0; start < n; start += m)
			for (int j = 0; j < m / 2; j++) {
				double wr = t.c[j * step], wi = inverse ? t.s[j * step] : -t.s[j * step];
				cplx &x = a[start + j], &y = a[start + j + m / 2];
				double tr = y.real() * wr - y.imag() * wi, ti = y.real() * wi + y.imag() * wr;
				y = cplx(x.real() - tr, x.imag() - ti);
				x = cplx(x.real() + tr, x.imag() + ti);
			}
	}
}

// A spectrum is C[1..K] with wave(n) = sum_k |C_k| sin(2 pi k n / len + arg C_k)
typedef std::vector<cplx> Spectrum; // size K + 1, C[0] unused

static void render(const Spectrum &C, int len, std::vector<double> *out) {
	std::vector<cplx> z(len);
	for (int k = 1; k <= K && k < len / 2; k++)
		z[k] = C[k];
	fft(z, true);
	out->resize(len);
	for (int i = 0; i < len; i++)
		(*out)[i] = z[i].imag();
}

static void analyseSignal(const std::vector<double> &x, Spectrum *C, int maxK) {
	int len = (int)x.size();
	std::vector<cplx> z(len);
	for (int i = 0; i < len; i++)
		z[i] = cplx(x[i], 0.0);
	fft(z, false);
	C->assign(K + 1, cplx());
	for (int k = 1; k <= maxK && k <= K; k++)
		(*C)[k] = cplx(0.0, 2.0 / len) * z[k];
}

static void waveSpectrum(const float *w, Spectrum *C) {
	std::vector<double> x(WAVE);
	for (int i = 0; i < WAVE; i++)
		x[i] = w[i];
	analyseSignal(x, C, K);
}

// ---------------------------------------------------------------------------------------------------------------------
// Seeded numbers

static double uniform(uint64_t h, uint64_t i) { // [0, 1)
	return (double)(seeds::mix(seeds::absorb(h, i)) >> 11) * (1.0 / 9007199254740992.0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Parameter fields

void cellParams(const Profile &p, uint64_t seed, int x, int y, float *out) {
	(void)seed;
	for (int i = 0; i < PARAM_COUNT; i++)
		out[i] = p.base[i];
	double sum[PARAM_COUNT];
	for (int i = 0; i < PARAM_COUNT; i++)
		sum[i] = p.base[i];
	const AxisConfig *axes[2] = {&p.x, &p.y};
	int idx[2] = {x, y};
	for (int a = 0; a < 2; a++) {
		float s = axes[a]->position(idx[a]);
		for (const Assignment &as : axes[a]->assignments)
			sum[as.param] += (double)as.at(s) - p.base[as.param];
	}
	for (int i = 0; i < PARAM_COUNT; i++)
		out[i] = (float)clampd(sum[i], PARAMS[i].min, PARAMS[i].max);
}

/** Coherent evolution fields: for each harmonic, a level field and a phase field over the grid, made of a few low
spatial frequencies (DCT basis on open, mirrored and stepped axes; Fourier on circular ones), each with unit RMS over
the grid. */
struct Evolution {
	std::vector<float> level, phase; // [k][x][y], k = 1..K
	float at(const std::vector<float> &f, int k, int x, int y) const { return f[((size_t)k * N + x) * N + y]; }
};

static void basis(const AxisConfig &a, int modes, std::vector<std::vector<double>> *b) {
	b->clear();
	std::vector<double> c(N);
	for (int i = 0; i < N; i++)
		c[i] = 1.0;
	b->push_back(c);
	for (int n = 1; n <= modes; n++) {
		if (a.topology == CIRCULAR) {
			for (int i = 0; i < N; i++)
				c[i] = cos(2.0 * PI * n * a.noisePosition(i));
			b->push_back(c);
			for (int i = 0; i < N; i++)
				c[i] = sin(2.0 * PI * n * a.noisePosition(i));
			b->push_back(c);
		}
		else {
			for (int i = 0; i < N; i++)
				c[i] = cos(PI * n * a.noisePosition(i));
			b->push_back(c);
		}
	}
}

static void makeEvolution(const Profile &p, uint64_t seed, Evolution *e) {
	int modes = (int)floor(p.evolutionScale + 0.5);
	modes = modes < 1 ? 1 : (modes > 4 ? 4 : modes);
	std::vector<std::vector<double>> bx, by;
	basis(p.x, modes, &bx);
	basis(p.y, modes, &by);
	uint64_t h = seeds::derive(seed, STREAM_EVOLVE, LANDSCAPE_VERSION);
	e->level.assign((size_t)(K + 1) * CELLS, 0.f);
	e->phase.assign((size_t)(K + 1) * CELLS, 0.f);
	std::vector<double> f(CELLS);
	for (int field = 0; field < 2; field++)
		for (int k = 1; k <= K; k++) {
			std::fill(f.begin(), f.end(), 0.0);
			uint64_t hk = seeds::absorb(seeds::absorb(h, (uint64_t)field), (uint64_t)k);
			int counter = 0;
			for (size_t a = 0; a < bx.size(); a++)
				for (size_t b = 0; b < by.size(); b++) {
					// coefficients fall with spatial frequency, so the field is smooth
					double c = (2.0 * uniform(hk, (uint64_t)counter++) - 1.0) / (1.0 + (double)(a + b));
					for (int x = 0; x < N; x++)
						for (int y = 0; y < N; y++)
							f[x * N + y] += c * bx[a][x] * by[b][y];
				}
			double ss = 0.0;
			for (double v : f)
				ss += v * v;
			double g = ss > 0.0 ? 1.0 / sqrt(ss / CELLS) : 0.0;
			std::vector<float> &out = field ? e->phase : e->level;
			for (int c = 0; c < CELLS; c++)
				out[(size_t)k * CELLS + c] = (float)(f[c] * g);
		}
}

// ---------------------------------------------------------------------------------------------------------------------
// Spectrum of a cell

static void shapeSpectrum(int shape, double pw, Spectrum *C) {
	C->assign(K + 1, cplx());
	for (int k = 1; k <= K; k++) {
		double a = 0.0;
		cplx ph(1.0, 0.0);
		switch (shape) {
			case 0: a = k == 1 ? 1.0 : 0.0; break;
			case 1: a = (k & 1) ? 8.0 / (PI * PI) * (((k - 1) / 2) & 1 ? -1.0 : 1.0) / ((double)k * k) : 0.0; break;
			case 2: a = 2.0 / PI * ((k & 1) ? 1.0 : -1.0) / k; break;
			case 3: // square: the 50% pulse (cosine phase, so it blends with the pulse shape without a jump)
				a = 4.0 / (PI * k) * sin(PI * k * 0.5);
				ph = cplx(0.0, 1.0);
				break;
			default:
				a = 4.0 / (PI * k) * sin(PI * k * pw);
				ph = cplx(0.0, 1.0);
				break;
		}
		(*C)[k] = a * ph;
	}
}

struct Context {
	const Profile *p;
	uint64_t seed;
	double densityThreshold[K + 1];
	double movement[K + 1];
	Evolution evolution;
	bool evolve = false;
	bool ladder = false; // the harmonic ladder is in use somewhere in the landscape
};

static double smoothstep(double t) {
	t = clampd(t, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

/** Read a periodic signal at a fractional index (Catmull-Rom cubic) */
static double readCubic(const std::vector<double> &x, double pos) {
	int n = (int)x.size();
	double f = floor(pos);
	double t = pos - f;
	int i = ((int)f % n + n) % n;
	double y0 = x[(i - 1 + n) % n], y1 = x[i], y2 = x[(i + 1) % n], y3 = x[(i + 2) % n];
	return y1 + 0.5 * t * (y2 - y0 + t * (2.0 * y0 - 5.0 * y1 + 4.0 * y2 - y3 + t * (3.0 * (y1 - y2) + y3 - y0)));
}

static double foldValue(double x) { // triangle fold: identity on [-1, 1], reflected beyond
	return 4.0 * fabs(x * 0.25 - 0.25 - floor(x * 0.25 - 0.25) - 0.5) - 1.0;
}

static const int OVER = 4096; // 16x oversampled period for nonlinear steps

/** Nonlinear steps over one period at 16x: phase distortion and FM (read-position warps), then fold and saturation;
band-limited back to harmonics 1..K. Returns the relative energy the render puts above harmonic 1024. */
static double nonlinear(Spectrum *C, double pd, double fmIndex, double fmRatio, double fold, double drive) {
	std::vector<double> x;
	render(*C, OVER, &x);
	double peak = 0.0;
	for (double v : x)
		peak = std::max(peak, fabs(v));
	if (peak < 1e-12)
		return 0.0;
	int ra = (int)floor(fmRatio), rb = ra + 1;
	double rf = fmRatio - ra;
	if (rb > 8) {
		rb = 8;
		rf = 0.0;
	}
	std::vector<double> y(OVER);
	for (int i = 0; i < OVER; i++) {
		double ph = (double)i / OVER;
		double warp = ph + pd * 0.9 / (2.0 * PI) * sin(2.0 * PI * ph);
		double v;
		if (fmIndex > 0.0) {
			double va = readCubic(x, (warp + fmIndex / (2.0 * PI) * sin(2.0 * PI * ra * ph)) * OVER);
			double vb = rf > 0.0 ? readCubic(x, (warp + fmIndex / (2.0 * PI) * sin(2.0 * PI * rb * ph)) * OVER) : va;
			v = (1.0 - rf) * va + rf * vb;
		}
		else
			v = readCubic(x, warp * OVER);
		v /= peak;
		if (fold > 0.0)
			v = foldValue((1.0 + 7.0 * fold) * v);
		if (drive > 0.0) {
			double g = 6.0 * drive;
			v = tanh(g * v) / tanh(g);
		}
		y[i] = v * peak;
	}
	std::vector<cplx> z(OVER);
	for (int i = 0; i < OVER; i++)
		z[i] = cplx(y[i], 0.0);
	fft(z, false);
	double total = 0.0, high = 0.0;
	for (int k = 1; k < OVER / 2; k++) {
		double e = std::norm(z[k]);
		total += e;
		if (k >= 1024)
			high += e;
	}
	C->assign(K + 1, cplx());
	for (int k = 1; k <= K; k++)
		(*C)[k] = cplx(0.0, 2.0 / OVER) * z[k];
	return total > 0.0 ? high / total : 0.0;
}

static double energy(const Spectrum &C) {
	double e = 0.0;
	for (int k = 1; k <= K; k++)
		e += std::norm(C[k]);
	return e;
}

/** One rung of the harmonic ladder: harmonic k of the source moves to m k; output phases are the source's phases at
the *output* harmonic (shared by every rung, so rungs crossfade without cancelling); energy matched to the source. */
static void rung(const Spectrum &src, int m, int bandwidth, Spectrum *out, double *lostDb) {
	out->assign(K + 1, cplx());
	double kept = 0.0, all = energy(src);
	// shared phase map: harmonic h at h times the source fundamental's phase, the same for every rung and smooth
	// across the landscape, so crossfades between rungs and between neighbours never cancel a shared harmonic
	double phi1 = std::abs(src[1]) > 0.0 ? std::arg(src[1]) : 0.0;
	for (int k = 1; k * m <= K; k++) {
		int h = k * m;
		double a = std::abs(src[k]);
		(*out)[h] = std::polar(a, h * phi1);
		if (h <= bandwidth)
			kept += a * a;
	}
	double e = energy(*out);
	if (e > 0.0 && all > 0.0) {
		double g = sqrt(all / e);
		for (int h = 1; h <= K; h++)
			(*out)[h] *= g;
	}
	*lostDb = all > 0.0 && kept > 0.0 ? 10.0 * log10(all / kept) : (all > 0.0 ? 99.0 : 0.0);
}

static void cellSpectrum(const Context &ctx, const Spectrum *anchorBase, const float *v, int x, int y, Spectrum *C,
	double *alias, std::vector<std::string> *notices) {
	const Profile &p = *ctx.p;
	if (anchorBase)
		*C = *anchorBase;
	else {
		double s = clampd(v[SHAPE], 0.0, 4.0);
		int i = (int)floor(s);
		if (i > 3)
			i = 3;
		double f = s - i;
		Spectrum a, b;
		shapeSpectrum(i, v[PULSE_WIDTH], &a);
		shapeSpectrum(i + 1, v[PULSE_WIDTH], &b);
		C->assign(K + 1, cplx());
		for (int k = 1; k <= K; k++)
			(*C)[k] = (1.0 - f) * a[k] + f * b[k];
	}
	// Level shaping: roll-off above the brightness corner, tilt, density mask, formant peak
	double corner = pow(2.0, 1.0 + 6.0 * v[BRIGHTNESS]);
	double kf = pow(2.0, 6.0 * v[FORMANT]);
	for (int k = 1; k <= K; k++) {
		double gdb = v[TILT] * log2((double)k);
		if (v[RESONANCE] > 0.f) {
			double d = log2(k / kf);
			gdb += v[RESONANCE] * exp(-d * d / (2.0 * 0.35 * 0.35));
		}
		if (ctx.evolve && v[MUTATION] > 0.f)
			gdb += 12.0 * v[MUTATION] * ctx.evolution.at(ctx.evolution.level, k, x, y);
		double g = pow(10.0, gdb / 20.0);
		if (k > corner && v[ROLLOFF] > 0.f)
			g *= pow(k / corner, -(double)v[ROLLOFF]);
		if (k >= 2 && v[DENSITY] < 1.f)
			g *= smoothstep((v[DENSITY] - ctx.densityThreshold[k]) / 0.1 + 0.5);
		double rot = 0.0;
		if (k >= 2)
			rot += 2.0 * PI * v[MOVEMENT] * ctx.movement[k];
		if (ctx.evolve && v[MUTATION] > 0.f)
			rot += PI * v[MUTATION] * ctx.evolution.at(ctx.evolution.phase, k, x, y);
		(*C)[k] *= g * cplx(cos(rot), sin(rot));
	}
	// Harmonic ladder (applied to every cell when the profile uses it anywhere, so the shared phase map doesn't switch
	// on between neighbours)
	if (ctx.ladder && p.ladder.size() > 1) {
		double pos = v[HARMONIC_PITCH] * (p.ladder.size() - 1);
		int a = (int)floor(pos);
		if (a > (int)p.ladder.size() - 2)
			a = (int)p.ladder.size() - 2;
		double f = pos - a;
		Spectrum ra, rb;
		double la = 0.0, lb = 0.0;
		rung(*C, p.ladder[a], p.bandwidth, &ra, &la);
		rung(*C, p.ladder[a + 1], p.bandwidth, &rb, &lb);
		double wa = 1.0 - f, wb = f;
		if (p.ladderBlend == LADDER_EQUAL_POWER) {
			wa = cos(f * PI * 0.5);
			wb = sin(f * PI * 0.5);
		}
		for (int k = 1; k <= K; k++)
			(*C)[k] = wa * ra[k] + wb * rb[k];
		if (p.ladderBlend == LADDER_ENERGY && f > 0.0 && f < 1.0) {
			// the blend's energy brought to the rungs' interpolated energy (shared harmonics can add or cancel)
			double e = energy(*C), want = (1.0 - f) * energy(ra) + f * energy(rb);
			if (e > 0.0)
				for (int k = 1; k <= K; k++)
					(*C)[k] *= sqrt(want / e);
		}
		double lost = f < 0.5 ? la : lb;
		int m = f < 0.5 ? p.ladder[a] : p.ladder[a + 1];
		if (notices && lost > 1.0) {
			char buf[200];
			snprintf(buf, sizeof buf, "Harmonic ladder rung x%d loses %.1f dB above harmonic %d (bandwidth %d)", m,
				lost, p.bandwidth / m, p.bandwidth);
			if (std::find(notices->begin(), notices->end(), buf) == notices->end())
				notices->push_back(buf);
		}
	}
	else if (p.ladder.size() == 1 && p.ladder[0] != 1) {
		Spectrum r;
		double lost = 0.0;
		rung(*C, p.ladder[0], p.bandwidth, &r, &lost);
		*C = r;
	}
	// Nonlinear steps
	*alias = 0.0;
	if (v[PHASE_DIST] > 0.f || v[FM_INDEX] > 0.f || v[FOLD] > 0.f || v[NONLINEAR] > 0.f)
		*alias = nonlinear(C, v[PHASE_DIST], v[FM_INDEX], v[FM_RATIO], v[FOLD], v[NONLINEAR]);
	// P2-3: spectral character (only when set, so existing profiles are unchanged)
	int bandwidth = p.bandwidth;
	if (p.character.active()) {
		const Character &ch = p.character;
		if (ch.oddEven != 0.f)
			for (int k = 2; k <= K; k++)
				(*C)[k] *= sqrt(std::max(0.0, (k & 1) ? 1.0 + ch.oddEven : 1.0 - ch.oddEven));
		if (ch.smoothing > 0.f) {
			double mx = 0.0;
			for (int k = 1; k <= K; k++)
				mx = std::max(mx, std::abs((*C)[k]));
			if (mx > 0.0) {
				double L[K + 1], S[K + 1];
				for (int k = 1; k <= K; k++)
					L[k] = 20.0 * log10(std::max(std::abs((*C)[k]) / mx, 1e-6));
				double sg = ch.smoothing;
				int reach = (int)ceil(3.0 * sg);
				for (int k = 1; k <= K; k++) {
					double a = 0.0, w = 0.0;
					for (int j = std::max(1, k - reach); j <= std::min(K, k + reach); j++) {
						double g = exp(-0.5 * (j - k) * (j - k) / (sg * sg));
						a += g * L[j];
						w += g;
					}
					S[k] = a / w;
				}
				for (int k = 1; k <= K; k++) {
					if (std::abs((*C)[k]) <= 0.0)
						continue;
					// peaks standing above the smoothed envelope are kept progressively (none at 3 dB above it, all
					// at 9 dB): a yes/no rule would switch between neighbouring cells and make jumps
					double keep = ch.preservePeaks ? smoothstep((L[k] - S[k] - 3.0) / 6.0) : 0.0;
					double target = S[k] + keep * (L[k] - S[k]);
					(*C)[k] *= pow(10.0, (target - L[k]) / 20.0);
				}
			}
		}
		bool rung = ctx.ladder && v[HARMONIC_PITCH] > 0.f; // intentional higher-harmonic pitch: no fundamental floor
		if (ch.fundamentalFloor > 0.f && !rung) {
			double rest = 0.0;
			for (int k = 2; k <= K; k++)
				rest += std::norm((*C)[k]);
			double f = std::min(0.9, (double)ch.fundamentalFloor), e1 = std::norm((*C)[1]);
			if (rest > 0.0 && e1 / (e1 + rest) < f) {
				double a = sqrt(f * rest / (1.0 - f));
				(*C)[1] = std::abs((*C)[1]) > 0.0 ? (*C)[1] * (a / std::abs((*C)[1])) : cplx(a, 0.0);
			}
		}
		if (ch.registerNote > 0.f) {
			double f0 = 440.0 * pow(2.0, (ch.registerNote - 69.0) / 12.0);
			int kmax = (int)floor((ch.registerRate * 0.5 - 1e-9) / f0);
			bandwidth = std::max(1, std::min(bandwidth, kmax));
		}
	}
	// Bandwidth (Phase 1's raised-cosine taper), applied last, so nothing above it is ever stored
	for (int k = 1; k <= K; k++)
		(*C)[k] *= gen::bandwidthGain(k, bandwidth);
}

// ---------------------------------------------------------------------------------------------------------------------
// Anchor interpolation

void smoothWeights(const std::vector<std::pair<int, int>> &anchors, bool wrapX, bool wrapY,
	std::vector<std::vector<double>> *weights) {
	size_t n = anchors.size();
	weights->assign(n, std::vector<double>(CELLS, 0.0));
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			int c = x * N + y;
			int at = -1;
			double s = 0.0;
			for (size_t a = 0; a < n; a++) {
				double dx = fabs((double)(x - anchors[a].first)), dy = fabs((double)(y - anchors[a].second));
				if (wrapX)
					dx = std::min(dx, N - dx);
				if (wrapY)
					dy = std::min(dy, N - dy);
				double d2 = dx * dx + dy * dy;
				if (d2 == 0.0) {
					at = (int)a;
					break;
				}
				double w = 1.0 / (d2 * d2); // 1 / d^4: a plateau around each anchor, so its neighbours stay close to it
				(*weights)[a][c] = w;
				s += w;
			}
			for (size_t a = 0; a < n; a++)
				(*weights)[a][c] = at >= 0 ? (a == (size_t)at ? 1.0 : 0.0) : (*weights)[a][c] / s;
		}
}

void laplaceWeights(const std::vector<std::pair<int, int>> &anchors, bool wrapX, bool wrapY,
	std::vector<std::vector<double>> *weights) {
	size_t n = anchors.size();
	weights->assign(n, std::vector<double>(CELLS, 0.0));
	if (n == 0)
		return;
	if (n == 1) {
		std::fill((*weights)[0].begin(), (*weights)[0].end(), 1.0);
		return;
	}
	std::vector<int> fixed(CELLS, -1);
	for (size_t a = 0; a < n; a++)
		fixed[anchors[a].first * N + anchors[a].second] = (int)a;
	// neighbour lists (open axes: only existing neighbours, i.e. a zero-gradient boundary; circular: wrapped)
	std::vector<std::vector<int>> nb(CELLS);
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
			for (int d = 0; d < 4; d++) {
				int nx = x + dx[d], ny = y + dy[d];
				if (nx < 0 || nx >= N) {
					if (!wrapX)
						continue;
					nx = (nx + N) % N;
				}
				if (ny < 0 || ny >= N) {
					if (!wrapY)
						continue;
					ny = (ny + N) % N;
				}
				nb[x * N + y].push_back(nx * N + ny);
			}
		}
	const double omega = 1.85;
	for (size_t a = 0; a < n; a++) {
		std::vector<double> &u = (*weights)[a];
		for (int c = 0; c < CELLS; c++)
			u[c] = fixed[c] == (int)a ? 1.0 : (fixed[c] >= 0 ? 0.0 : 1.0 / n);
		for (int sweep = 0; sweep < 20000; sweep++) {
			double change = 0.0;
			for (int c = 0; c < CELLS; c++) {
				if (fixed[c] >= 0)
					continue;
				double s = 0.0;
				for (int j : nb[c])
					s += u[j];
				double v = u[c] + omega * (s / nb[c].size() - u[c]);
				change = std::max(change, fabs(v - u[c]));
				u[c] = v;
			}
			if (change < 1e-13)
				break;
		}
	}
	for (int c = 0; c < CELLS; c++) {
		double s = 0.0;
		for (size_t a = 0; a < n; a++)
			s += (*weights)[a][c];
		if (s > 0.0)
			for (size_t a = 0; a < n; a++)
				(*weights)[a][c] /= s;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Generation

static void compareCells(const float *wa, const float *wb, const CellFeatures &a, const CellFeatures &b, Edge *e);
static double wrapPi(double a);

uint64_t Landscape::hash() const {
	std::vector<int16_t> pcm(samples.size());
	for (size_t i = 0; i < samples.size(); i++)
		pcm[i] = qa::toPcm(samples[i]);
	return qa::pcmHash(pcm);
}

bool generate(const Profile &p, uint64_t seed, Landscape *out, std::vector<std::string> *problems) {
	std::vector<std::string> v = validate(p);
	if (!v.empty()) {
		if (problems)
			*problems = v;
		return false;
	}
	Landscape &l = *out;
	l.samples.assign((size_t)CELLS * WAVE, 0.f);
	l.seed = seed;
	l.notices.clear();

	Context ctx;
	ctx.p = &p;
	ctx.seed = seed;
	uint64_t hd = seeds::derive(seed, STREAM_DENSITY, LANDSCAPE_VERSION), hm = seeds::derive(seed, STREAM_MOVEMENT, LANDSCAPE_VERSION);
	for (int k = 0; k <= K; k++) {
		ctx.densityThreshold[k] = 0.05 + 0.9 * uniform(hd, (uint64_t)k);
		ctx.movement[k] = 2.0 * uniform(hm, (uint64_t)k) - 1.0;
	}
	(void)STREAM_FIELD;

	// Parameter field
	float params[N][N][PARAM_COUNT];
	bool anyMutation = false;
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			cellParams(p, seed, x, y, params[x][y]);
			anyMutation = anyMutation || params[x][y][MUTATION] > 0.f;
			ctx.ladder = ctx.ladder || params[x][y][HARMONIC_PITCH] > 0.f;
		}
	ctx.evolve = anyMutation;
	if (anyMutation)
		makeEvolution(p, seed, &ctx.evolution);

	// Anchors: interpolated spectra (the "field") and the processing amount (zero at each anchor)
	size_t na = p.anchors.size();
	std::vector<Spectrum> anchorSpec(na);
	std::vector<double> anchorEnergy(na, 0.0);
	std::vector<std::vector<double>> W;
	double amplitudeFloor = 0.0;
	std::vector<Spectrum> field;
	bool wrapX = p.x.topology == CIRCULAR, wrapY = p.y.topology == CIRCULAR;
	auto delta = [&](int a, int b, bool wrap) {
		double d = fabs((double)(a - b));
		return wrap ? std::min(d, N - d) : d;
	};
	if (na) {
		std::vector<std::pair<int, int>> pos;
		for (size_t a = 0; a < na; a++) {
			pos.push_back(std::make_pair(p.anchors[a].x, p.anchors[a].y));
			waveSpectrum(p.anchors[a].wave.data(), &anchorSpec[a]);
			anchorEnergy[a] = energy(anchorSpec[a]);
			for (int k = 1; k <= K; k++)
				amplitudeFloor = std::max(amplitudeFloor, std::abs(anchorSpec[a][k]));
		}
		amplitudeFloor *= 1e-4; // -80 dB re the strongest anchor harmonic
		std::vector<std::pair<int, int>> wpos;
		bool excludeSilent = p.transition.mode != T_ORIGINAL;
		std::vector<size_t> used;
		for (size_t a = 0; a < na; a++)
			if (!(excludeSilent && anchorEnergy[a] < 1e-12)) {
				wpos.push_back(pos[a]);
				used.push_back(a);
			}
		std::vector<std::vector<double>> Wu;
		if (p.interpolation == Profile::LAPLACE)
			laplaceWeights(wpos, wrapX, wrapY, &Wu);
		else
			smoothWeights(wpos, wrapX, wrapY, &Wu);
		W.assign(na, std::vector<double>(CELLS, 0.0));
		for (size_t i = 0; i < used.size(); i++)
			W[used[i]] = Wu[i];
		// the anchors' spectra, interpolated: each harmonic's power (so energy is kept however different the anchors
		// are: a log-magnitude mean of many anchors keeps only what they all share), and the phase of the linear
		// (complex) mix, or of the strongest weighted anchor where that mix cancels
		field.resize(CELLS);
		for (int c = 0; c < CELLS; c++) {
			Spectrum &base = field[c];
			base.assign(K + 1, cplx());
			for (int k = 1; k <= K; k++) {
				double power = 0.0, best = -1.0, bestPhase = 0.0;
				cplx P;
				for (size_t a = 0; a < na; a++) {
					double w = W[a][c];
					if (excludeSilent && anchorEnergy[a] < 1e-12)
						continue; // P2-1a: a silent source has no spectrum to pass on
					double m = std::abs(anchorSpec[a][k]);
					power += w * m * m;
					P += w * anchorSpec[a][k];
					if (w * m > best) {
						best = w * m;
						bestPhase = std::arg(anchorSpec[a][k]);
					}
				}
				double mag = sqrt(power);
				if (mag <= amplitudeFloor)
					mag = 0.0;
				double phase = std::abs(P) > 1e-3 * mag ? std::arg(P) : bestPhase;
				base[k] = std::polar(mag, phase);
			}
		}
	}

	// P2-1a: source transition zones (width per anchor and axis; 0 = no influence along that axis)
	const Transition &tr = p.transition;
	bool zones = na && tr.mode != T_ORIGINAL && tr.amount > 0.f;
	l.zoneX.assign(na, 0.f);
	l.zoneY.assign(na, 0.f);
	l.conflicts = 0;
	std::vector<bool> isAnchorCell(CELLS, false);
	for (const Anchor &a : p.anchors)
		isAnchorCell[a.x * N + a.y] = true;
	std::vector<bool> silent(na, false);
	for (size_t a = 0; a < na; a++)
		silent[a] = anchorEnergy[a] < 1e-12;
	if (zones) {
		int silentCount = 0;
		for (size_t a = 0; a < na; a++)
			silentCount += silent[a];
		if (silentCount)
			l.notices.push_back(std::to_string(silentCount) + " silent source wave(s): they keep their place but have no "
				"spectrum to pass on, so they get no transition zone");
		for (size_t a = 0; a < na; a++) {
			if (silent[a])
				continue;
			if (tr.mode != T_ADAPTIVE) {
				tr.widths(&l.zoneX[a], &l.zoneY[a]);
				continue;
			}
			// ADAPTIVE: how different the landscape would be next to the source, on each axis (combined distance,
			// plus centroid and fundamental differences); no zone along an axis whose neighbours are sources too
			const Anchor &an = p.anchors[a];
			CellFeatures fa = analyseWave(an.wave.data());
			for (int axis = 0; axis < 2; axis++) {
				double sum = 0.0;
				int count = 0;
				for (int sgn = -1; sgn <= 1; sgn += 2) {
					int nx = an.x + (axis == 0 ? sgn : 0), ny = an.y + (axis == 1 ? sgn : 0);
					if ((axis == 0 && wrapX) || (axis == 1 && wrapY)) {
						nx = (nx + N) % N;
						ny = (ny + N) % N;
					}
					if (nx < 0 || nx >= N || ny < 0 || ny >= N || isAnchorCell[nx * N + ny])
						continue;
					std::vector<double> r;
					render(field[nx * N + ny], WAVE, &r);
					std::vector<float> wv(r.begin(), r.end());
					CellFeatures fb = analyseWave(wv.data());
					Edge e;
					compareCells(an.wave.data(), wv.data(), fa, fb, &e);
					double d = e.distance + fabs(e.centroidDelta) + 0.5 * fabs(e.fundamentalDeltaDb) + 2.0 * e.phaseDeviation;
					sum += d;
					count++;
				}
				float w = count ? (float)std::min((double)tr.adaptiveMax, std::max(2.0, 2.0 + sum / count / 6.0)) : 0.f;
				(axis == 0 ? l.zoneX : l.zoneY)[a] = w;
			}
		}
		// sources that touch (a row or column of them) share one zone width per axis (the widest), so a placed table
		// passes its character on evenly instead of in ragged bands
		{
			std::vector<int> comp(na, -1);
			for (size_t a = 0; a < na; a++) {
				if (comp[a] >= 0)
					continue;
				std::vector<size_t> stack(1, a), members;
				comp[a] = (int)a;
				while (!stack.empty()) {
					size_t c = stack.back();
					stack.pop_back();
					members.push_back(c);
					for (size_t b = 0; b < na; b++)
						if (comp[b] < 0 && delta(p.anchors[c].x, p.anchors[b].x, wrapX) + delta(p.anchors[c].y, p.anchors[b].y, wrapY) == 1.0) {
							comp[b] = (int)a;
							stack.push_back(b);
						}
				}
				float mx = 0.f, my = 0.f;
				for (size_t c : members)
					if (!silent[c]) {
						mx = std::max(mx, l.zoneX[c]);
						my = std::max(my, l.zoneY[c]);
					}
				for (size_t c : members)
					if (!silent[c]) {
						l.zoneX[c] = mx;
						l.zoneY[c] = my;
					}
			}
		}
		// conflicts: two sources whose zones overlap but whose spectra differ strongly (neither is changed; the
		// stronger influence wins each cell, so the boundary between them stays as it is)
		for (size_t a = 0; a < na; a++)
			for (size_t b = a + 1; b < na; b++) {
				if (silent[a] || silent[b])
					continue;
				double dx = delta(p.anchors[a].x, p.anchors[b].x, wrapX), dy = delta(p.anchors[a].y, p.anchors[b].y, wrapY);
				double rx = l.zoneX[a] + l.zoneX[b], ry = l.zoneY[a] + l.zoneY[b];
				if (rx <= 0.0 && dx > 0.0)
					continue;
				if (ry <= 0.0 && dy > 0.0)
					continue;
				double u = (rx > 0 ? dx * dx / (rx * rx) : 0.0) + (ry > 0 ? dy * dy / (ry * ry) : 0.0);
				if (u >= 1.0)
					continue;
				CellFeatures fa = analyseWave(p.anchors[a].wave.data()), fb = analyseWave(p.anchors[b].wave.data());
				Edge e;
				compareCells(p.anchors[a].wave.data(), p.anchors[b].wave.data(), fa, fb, &e);
				if (e.distance > 20.0) {
					if (l.conflicts < 3) {
						char t[260];
						snprintf(t, sizeof t, "Sources at X %d, Y %d and X %d, Y %d have overlapping transition zones but "
							"very different spectra (distance %.1f): neither is changed; each cell follows the nearer one",
							p.anchors[a].x + 1, p.anchors[a].y + 1, p.anchors[b].x + 1, p.anchors[b].y + 1, e.distance);
						l.notices.push_back(t);
					}
					l.conflicts++;
				}
			}
		if (l.conflicts > 3)
			l.notices.push_back("... " + std::to_string(l.conflicts - 3) + " more conflicting source pairs");
	}
	auto curveAt = [&](double u) {
		switch (tr.curve) {
			case TC_SMOOTHSTEP: return u >= 1.0 ? 0.0 : 1.0 - u * u * (3.0 - 2.0 * u);
			case TC_LINEAR: return u >= 1.0 ? 0.0 : 1.0 - u;
			case TC_GAUSSIAN: {
				double g = exp(-4.5 * u * u);
				return g < 1e-3 ? 0.0 : g;
			}
			default: return u >= 1.0 ? 0.0 : 0.5 * (1.0 + cos(PI * u));
		}
	};

	double maxPeak = 0.0;
	std::vector<double> peaks(CELLS, 0.0);
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			Cell &cell = l.cells[x][y];
			float *v = params[x][y];
			cell.anchor = false;
			cell.anchorIndex = -1;
			cell.amount = 1.f;
			cell.sourceInfluence = 0.f;
			cell.sourceAnchor = -1;
			Spectrum base;
			const Spectrum *basePtr = nullptr;
			if (na) {
				int c = x * N + y;
				double nearest = 1e30;
				for (size_t a = 0; a < na; a++) {
					double dx = delta(x, p.anchors[a].x, wrapX), dy = delta(y, p.anchors[a].y, wrapY);
					nearest = std::min(nearest, dx * dx + dy * dy);
					if (p.anchors[a].x == x && p.anchors[a].y == y) {
						cell.anchor = true;
						cell.anchorIndex = (int)a;
					}
				}
				double r = p.anchorRadius;
				double amount = (1.0 - exp(-nearest / (r * r))) * (1.0 - v[SOURCE_PRESERVE]);
				cell.amount = (float)amount;
				// the processing parameters move from neutral (no effect) towards their field value with the amount
				for (int i = 0; i < PARAM_COUNT; i++)
					if (processesSource((Param)i))
						v[i] = (float)(PARAMS[i].neutral + amount * (v[i] - PARAMS[i].neutral));
				base = field[c];
				// P2-1a: the dominant source's spectrum, by its zone
				if (zones && !cell.anchor) {
					double best = 0.0;
					int dom = -1;
					for (size_t a = 0; a < na; a++) {
						if (silent[a])
							continue;
						double dx = delta(x, p.anchors[a].x, wrapX), dy = delta(y, p.anchors[a].y, wrapY);
						double zx = l.zoneX[a], zy = l.zoneY[a];
						if ((zx <= 0.f && dx > 0.0) || (zy <= 0.f && dy > 0.0))
							continue;
						double u = sqrt((zx > 0 ? dx * dx / (zx * zx) : 0.0) + (zy > 0 ? dy * dy / (zy * zy) : 0.0));
						double sa = curveAt(u);
						if (sa > best) {
							best = sa;
							dom = (int)a;
						}
					}
					double sInf = tr.amount * best;
					if (dom >= 0 && sInf > 0.0) {
						cell.sourceInfluence = (float)sInf;
						cell.sourceAnchor = dom;
						const Spectrum &G = anchorSpec[dom];
						const Spectrum &F = field[c];
						// phase-coherent: both sides moved towards a common time alignment (the fundamental's phase
						// interpolated), so shared harmonics add instead of cancelling
						double d1 = std::abs(G[1]) > 0.0 && std::abs(F[1]) > 0.0 ? wrapPi(std::arg(G[1]) - std::arg(F[1])) : 0.0;
						double eF = energy(F), eG = anchorEnergy[dom];
						for (int k = 1; k <= K; k++) {
							double sk = (k == 1 && tr.preserveFundamental) ? sqrt(sInf) : sInf;
							cplx Fa = F[k] * std::polar(1.0, k * sk * d1), Ga = G[k] * std::polar(1.0, -k * (1.0 - sk) * d1);
							double mag = sqrt((1.0 - sk) * std::norm(F[k]) + sk * std::norm(G[k]));
							cplx P = (1.0 - sk) * Fa + sk * Ga;
							double rel = (1.0 - sk) * std::abs(Fa) + sk * std::abs(Ga);
							// the mix's phase; only where the two sides cancel exactly, the more reliable side's
							double phase = std::abs(P) > 1e-9 * rel ? std::arg(P) :
								(sk * std::abs(Ga) >= (1.0 - sk) * std::abs(Fa) ? std::arg(Ga) : std::arg(Fa));
							base[k] = std::polar(mag, phase);
						}
						if (tr.protectGain && eF > 0.0 && eG > 0.0) {
							double want = exp((1.0 - sInf) * log(eF) + sInf * log(eG)), e = energy(base);
							if (e > 0.0)
								for (int k = 1; k <= K; k++)
									base[k] *= sqrt(want / e);
						}
					}
				}
				basePtr = &base;
			}
			for (int i = 0; i < PARAM_COUNT; i++)
				cell.params[i] = v[i];
			float *w = l.wave(x, y);
			if (cell.anchor) {
				const std::vector<float> &src = p.anchors[cell.anchorIndex].wave;
				std::copy(src.begin(), src.end(), w);
				cell.alias = 0.0;
				continue;
			}
			Spectrum C;
			cellSpectrum(ctx, basePtr, v, x, y, &C, &cell.alias, &l.notices);
			std::vector<double> s;
			render(C, WAVE, &s);
			double pk = 0.0;
			for (int i = 0; i < WAVE; i++) {
				w[i] = (float)s[i];
				pk = std::max(pk, fabs(s[i])); // from the double render, as P2-1 (the bank gain depends on it)
			}
			peaks[x * N + y] = pk;
		}

	// P2-1d: Phase 1 genetic mutation along each column (Y), strengths following the GENETIC field across X
	{
		double scale[N];
		bool any = false;
		for (int x = 0; x < N; x++) {
			double sum = 0.0;
			for (int y = 0; y < N; y++) {
				float raw[PARAM_COUNT];
				cellParams(p, seed, x, y, raw);
				sum += raw[GENETIC];
			}
			scale[x] = sum / N;
			any = any || scale[x] > 0.0;
		}
		if (any) {
			uint64_t gseed = seeds::derive(seed, STREAM_GENETIC, LANDSCAPE_VERSION);
			int skipped = 0;
			for (int x = 0; x < N; x++) {
				if (scale[x] <= 0.0)
					continue;
				std::vector<float> col((size_t)N * WAVE);
				for (int y = 0; y < N; y++)
					std::copy(l.wave(x, y), l.wave(x, y) + WAVE, col.begin() + (size_t)y * WAVE);
				snap::Snapshot src;
				std::vector<snap::Issue> issues;
				if (!snap::fromSamples(col, "column", "landscape", &src, &issues)) {
					skipped++;
					continue;
				}
				evo::Mutation m = p.genetic.settings;
				float f = (float)scale[x];
				m.amplitude *= f, m.phase *= f, m.envelope *= f, m.tilt *= f, m.addRemove *= f, m.formant *= f,
					m.nonlinear *= f;
				m.hybrid = 0.f;
				m.waves = N;
				m.seed = gseed;
				m.bandwidth = p.bandwidth;
				m.protectKeyframes = false;
				m.protectedWaves.clear();
				for (int y = 0; y < N; y++)
					if (l.cells[x][y].anchor)
						m.protectedWaves.push_back(y);
				evo::Result res;
				std::vector<std::string> why;
				if (!evo::mutate(src, m, &res, &why) || res.table.size() != col.size()) {
					skipped++;
					if (!why.empty() && std::find(l.notices.begin(), l.notices.end(), "Genetic mutation: " + why[0]) ==
						l.notices.end())
						l.notices.push_back("Genetic mutation: " + why[0]);
					continue;
				}
				for (int y = 0; y < N; y++)
					if (!l.cells[x][y].anchor) {
						std::copy(res.table.begin() + (size_t)y * WAVE, res.table.begin() + (size_t)(y + 1) * WAVE, l.wave(x, y));
						double pk = 0.0;
						for (int i = 0; i < WAVE; i++)
							pk = std::max(pk, fabs((double)l.wave(x, y)[i]));
						peaks[x * N + y] = pk;
					}
			}
			if (skipped)
				l.notices.push_back("Genetic mutation skipped " + std::to_string(skipped) + " column(s)");
		}
	}

	for (int c = 0; c < CELLS; c++)
		if (!isAnchorCell[c])
			maxPeak = std::max(maxPeak, peaks[c]);

	// Level
	std::vector<double> gainDb(CELLS, 0.0);
	if (na && p.level == BANK_PEAK) {
		// keep the anchors' level (the interpolation keeps their energy); guard each wave against clipping, then (P2-1b)
		// smooth the guard's gain into a lower envelope with at most gainSlopeDb per cell, so it never jumps between
		// neighbours and never lets a wave pass PEAK
		std::vector<double> g(CELLS, 0.0);
		for (int c = 0; c < CELLS; c++)
			if (!isAnchorCell[c] && peaks[c] > PEAK)
				g[c] = 20.0 * log10(PEAK / peaks[c]);
		gainDb = g;
		if (p.gainSlopeDb > 0.f) {
			std::vector<int> hot;
			for (int c = 0; c < CELLS; c++)
				if (g[c] < 0.0)
					hot.push_back(c);
			for (int c = 0; c < CELLS; c++) {
				if (isAnchorCell[c])
					continue;
				double m = g[c];
				for (int h : hot) {
					double dx = delta(c / N, h / N, wrapX), dy = delta(c % N, h % N, wrapY);
					m = std::min(m, g[h] + p.gainSlopeDb * sqrt(dx * dx + dy * dy));
				}
				gainDb[c] = std::min(0.0, m);
			}
		}
	}
	l.maxGainStepDb = 0.0;
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			int c = x * N + y;
			if (isAnchorCell[c])
				continue;
			if (x + 1 < N && !isAnchorCell[c + N])
				l.maxGainStepDb = std::max(l.maxGainStepDb, fabs(gainDb[c] - gainDb[c + N]));
			if (y + 1 < N && !isAnchorCell[c + 1])
				l.maxGainStepDb = std::max(l.maxGainStepDb, fabs(gainDb[c] - gainDb[c + 1]));
		}
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			int c = x * N + y;
			if (l.cells[x][y].anchor)
				continue;
			double pk = peaks[c];
			double g = 0.0;
			if (p.level == WAVE_PEAK)
				g = pk > 1e-9 ? PEAK / pk : 0.0;
			else if (na)
				g = pow(10.0, gainDb[c] / 20.0);
			else
				g = maxPeak > 1e-9 ? PEAK / maxPeak : 0.0;
			l.cells[x][y].gainDb = (float)(g > 0.0 ? 20.0 * log10(g) : -200.0);
			float *w = l.wave(x, y);
			for (int i = 0; i < WAVE; i++)
				w[i] = (float)(w[i] * g);
		}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Card staging

static std::string trimName(const std::string &s) {
	std::string o;
	for (char c : s)
		o += (isalnum((unsigned char)c) ? c : (c == ' ' || c == '-' || c == '_' ? '_' : '_'));
	while (o.find("__") != std::string::npos)
		o.erase(o.find("__"), 1);
	if (o.size() > 24)
		o.resize(24);
	return o.empty() ? std::string("XY") : o;
}

int stage(const Landscape &l, const Profile &p, const AxisMapping &mapping, const StageOptions &o,
	pak::CardImage *card) {
	if (o.bank < 0 || o.bank >= pak::BANKS || l.samples.size() != (size_t)CELLS * WAVE)
		return 0;
	if (!o.pack.empty())
		card->pack[o.bank] = o.pack;
	uint64_t h = l.hash();
	int written = 0;
	for (int f = 0; f < N; f++) {
		if (o.locked[f])
			continue;
		pak::CardSlot &slot = card->slots[o.bank][f];
		slot.samples.assign((size_t)N * WAVE, 0.f);
		int anchors = 0;
		for (int w = 0; w < N; w++) {
			int x, y;
			mapping.fromCard(f, w, &x, &y);
			std::copy(l.wave(x, y), l.wave(x, y) + WAVE, slot.samples.begin() + (size_t)w * WAVE);
			anchors += l.cells[x][y].anchor ? 1 : 0;
		}
		char num[8];
		snprintf(num, sizeof num, "%02d", f + 1);
		slot.filled = true;
		slot.waveCount = N;
		slot.name = trimName(o.profileName.empty() ? p.name : o.profileName) + "_XY" + num;
		slot.source = "OSIRIS INTELLIGENCE";
		std::string prov = "xy=" + std::to_string(LANDSCAPE_VERSION) + " profile=\"" + p.name + "\" seed=" + seeds::toHex(l.seed) +
			" file=" + std::to_string(f + 1) + " mapping=\"" + mapping.describe() + "\" anchors=" +
			std::to_string(p.anchors.size()) + " anchorWavesInFile=" + std::to_string(anchors) +
			" landscape=" + seeds::toHex(h) + " preview=approximation";
		slot.provenance = prov;
		written++;
	}
	return written;
}

void fromCard(const pak::CardImage &card, int bank, const AxisMapping &mapping, std::vector<float> *samples,
	bool present[N][N]) {
	samples->assign((size_t)CELLS * WAVE, 0.f);
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++)
			present[x][y] = false;
	if (bank < 0 || bank >= pak::BANKS)
		return;
	for (int f = 0; f < N; f++) {
		const pak::CardSlot &s = card.slots[bank][f];
		if (!s.filled)
			continue;
		int waves = (int)(s.samples.size() / WAVE);
		for (int w = 0; w < N && w < waves; w++) {
			int x, y;
			mapping.fromCard(f, w, &x, &y);
			std::copy(s.samples.begin() + (size_t)w * WAVE, s.samples.begin() + (size_t)(w + 1) * WAVE,
				samples->begin() + (size_t)(x * N + y) * WAVE);
			present[x][y] = true;
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Analysis

CellFeatures analyseWave(const float *wave) {
	CellFeatures f;
	Spectrum C;
	waveSpectrum(wave, &C);
	double ss = 0.0, pk = 0.0;
	for (int i = 0; i < WAVE; i++) {
		ss += (double)wave[i] * wave[i];
		pk = std::max(pk, fabs((double)wave[i]));
	}
	f.peak = pk;
	f.rmsDb = ss > 0.0 ? 10.0 * log10(ss / WAVE) : -200.0;
	f.amp[0] = f.ph[0] = 0.0;
	double E = 0.0, cen = 0.0, hf = 0.0;
	for (int k = 1; k <= K; k++) {
		f.amp[k] = std::abs(C[k]);
		f.ph[k] = std::arg(C[k]);
		double e = f.amp[k] * f.amp[k];
		E += e;
		cen += k * e;
		if (k >= 32)
			hf += e;
	}
	f.energy = E;
	if (E <= 1e-20) {
		f.pitchMultiple = 0;
		return f;
	}
	f.fundamentalShare = f.amp[1] * f.amp[1] / E;
	f.fundamentalPhase = f.ph[1];
	f.centroid = cen / E;
	f.hfShare = hf / E;
	double H = 0.0;
	for (int k = 1; k <= K; k++) {
		double q = f.amp[k] * f.amp[k] / E;
		if (q > 0.0)
			H -= q * log(q);
	}
	f.entropy = H / log((double)K);
	f.crestDb = ss > 0.0 ? 20.0 * log10(pk / sqrt(ss / WAVE)) : 0.0;
	double odd = 0.0, even = 0.0;
	for (int k = 2; k <= K; k++)
		((k & 1) ? odd : even) += f.amp[k] * f.amp[k];
	f.oddEvenDb = 10.0 * log10(std::max(odd, 1e-20) / std::max(even, 1e-20));
	f.oddEvenDb = std::max(-60.0, std::min(60.0, f.oddEvenDb));
	f.pitchMultiple = 1;
	for (int m = 16; m >= 2; m--) {
		double e = 0.0;
		for (int k = m; k <= K; k += m)
			e += f.amp[k] * f.amp[k];
		if (e >= 0.99 * E) {
			f.pitchMultiple = m;
			break;
		}
	}
	return f;
}

double crossfadeDipDb(const float *a, const float *b) {
	double ea = 0.0, eb = 0.0, c = 0.0;
	for (int i = 0; i < WAVE; i++) {
		ea += (double)a[i] * a[i];
		eb += (double)b[i] * b[i];
		c += (double)a[i] * b[i];
	}
	if (ea + eb <= 1e-20)
		return 0.0;
	double worst = 0.0;
	for (int i = 0; i <= 200; i++) {
		double t = i / 200.0;
		double ref = (1.0 - t) * ea + t * eb;
		if (ref <= 0.0)
			continue;
		double e = (1.0 - t) * (1.0 - t) * ea + t * t * eb + 2.0 * t * (1.0 - t) * c;
		double d = 10.0 * log10(std::max(e, 1e-12 * ref) / ref);
		worst = std::min(worst, d);
	}
	return worst;
}

static double wrapPi(double a) {
	while (a > PI)
		a -= 2.0 * PI;
	while (a < -PI)
		a += 2.0 * PI;
	return a;
}

static double bandDb(const CellFeatures &f, double lo, double hi) {
	double e = 0.0;
	for (int k = 1; k <= K; k++)
		if (k >= lo && k < hi)
			e += f.amp[k] * f.amp[k];
	return f.energy > 0.0 ? 10.0 * log10(std::max(e / f.energy, 1e-6)) : -60.0;
}

static void compareCells(const float *wa, const float *wb, const CellFeatures &a, const CellFeatures &b, Edge *e) {
	// correlation (DC removed) and the best circular shift
	double ma = 0.0, mb = 0.0;
	for (int i = 0; i < WAVE; i++) {
		ma += wa[i];
		mb += wb[i];
	}
	ma /= WAVE;
	mb /= WAVE;
	double sab = 0.0, saa = 0.0, sbb = 0.0;
	for (int i = 0; i < WAVE; i++) {
		double x = wa[i] - ma, y = wb[i] - mb;
		sab += x * y;
		saa += x * x;
		sbb += y * y;
	}
	double norm = sqrt(saa * sbb);
	e->correlation = norm > 0.0 ? sab / norm : (saa == sbb ? 1.0 : 0.0);
	if (norm > 0.0) {
		std::vector<cplx> A(WAVE), B(WAVE);
		for (int i = 0; i < WAVE; i++) {
			A[i] = cplx(wa[i] - ma, 0.0);
			B[i] = cplx(wb[i] - mb, 0.0);
		}
		fft(A, false);
		fft(B, false);
		for (int i = 0; i < WAVE; i++)
			A[i] = std::conj(A[i]) * B[i];
		fft(A, true);
		double best = -1e30;
		int shift = 0;
		for (int i = 0; i < WAVE; i++)
			if (A[i].real() > best + 1e-12) {
				best = A[i].real();
				shift = i;
			}
		e->alignedCorrelation = best / WAVE / norm;
		e->alignedShift = shift;
	}
	else
		e->alignedCorrelation = e->correlation;
	// harmonic levels
	double amaxA = 0.0, amaxB = 0.0;
	for (int k = 1; k <= K; k++) {
		amaxA = std::max(amaxA, a.amp[k]);
		amaxB = std::max(amaxB, b.amp[k]);
	}
	// level differences weighted by each harmonic's larger energy share, so a harmonic passing through zero (a pulse
	// width or formant sweep) counts for little, as it is heard
	double sum = 0.0, wsum = 0.0;
	for (int k = 1; k <= K; k++) {
		double la = amaxA > 0.0 ? 20.0 * log10(std::max(a.amp[k] / amaxA, 1e-3)) : -60.0;
		double lb = amaxB > 0.0 ? 20.0 * log10(std::max(b.amp[k] / amaxB, 1e-3)) : -60.0;
		double w = std::max(a.energy > 0.0 ? a.amp[k] * a.amp[k] / a.energy : 0.0,
			b.energy > 0.0 ? b.amp[k] * b.amp[k] / b.energy : 0.0);
		double d = la - lb;
		sum += w * d * d;
		wsum += w;
	}
	e->magnitudeDb = wsum > 0.0 ? sqrt(sum / wsum) : 0.0;
	// phase against the fundamental (k phi_1 removed), k = 2..16, where both are within 40 dB of their strongest
	double ws = 0.0, wd = 0.0;
	if (a.amp[1] > 1e-3 * amaxA && b.amp[1] > 1e-3 * amaxB)
		for (int k = 2; k <= 16; k++) {
			if (a.amp[k] < 0.01 * amaxA || b.amp[k] < 0.01 * amaxB)
				continue;
			double d = wrapPi((b.ph[k] - k * b.ph[1]) - (a.ph[k] - k * a.ph[1]));
			double w = std::min(a.amp[k], b.amp[k]);
			w *= w;
			ws += w;
			wd += w * d * d;
		}
	e->phaseDeviation = ws > 0.0 ? sqrt(wd / ws) : 0.0;
	e->centroidDelta = b.centroid - a.centroid;
	e->rmsDeltaDb = clampd(b.rmsDb - a.rmsDb, -60.0, 60.0);
	e->fundamentalDeltaDb = clampd(20.0 * log10(std::max(b.amp[1], 1e-6) / std::max(a.amp[1], 1e-6)), -60.0, 60.0);
	e->fundamentalPhaseDelta = wrapPi(b.ph[1] - a.ph[1]);
	// third-octave envelope
	double es = 0.0;
	int ec = 0;
	for (double lo = 1.0; lo <= K; lo *= pow(2.0, 1.0 / 3.0)) {
		double hi = lo * pow(2.0, 1.0 / 3.0);
		if (floor(hi - 1e-9) < ceil(lo))
			continue; // no harmonic in this band
		double da = bandDb(a, lo, hi), db = bandDb(b, lo, hi);
		if (std::max(da, db) <= -59.9)
			continue;
		es += (da - db) * (da - db);
		ec++;
	}
	e->envelopeDb = ec ? sqrt(es / ec) : 0.0;
	e->crossfadeDipDb = crossfadeDipDb(wa, wb);
	e->distance = e->magnitudeDb + fabs(e->rmsDeltaDb) + 10.0 * (1.0 - e->alignedCorrelation);
}

double waveDistance(const float *a, const float *b, const CellFeatures &fa, const CellFeatures &fb) {
	Edge e;
	compareCells(a, b, fa, fb, &e);
	return e.distance;
}

const char *Analysis::mapName(int m) {
	static const char *n[MAP_COUNT] = {"Fundamental strength", "Brightness", "Spectral complexity", "RMS",
		"Morph continuity", "High-frequency energy", "Waveform similarity", "Harmonic pitch", "Crest factor",
		"Odd/even balance"};
	return m >= 0 && m < MAP_COUNT ? n[m] : "?";
}

static double median(std::vector<double> v) {
	if (v.empty())
		return 0.0;
	std::sort(v.begin(), v.end());
	size_t n = v.size();
	return n & 1 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

static double percentile(std::vector<double> v, double p) {
	if (v.empty())
		return 0.0;
	std::sort(v.begin(), v.end());
	size_t i = (size_t)floor(p * (v.size() - 1) + 0.5);
	return v[std::min(i, v.size() - 1)];
}

std::vector<bool> anchorMask(const Landscape &l) {
	std::vector<bool> m(CELLS, false);
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++)
			m[x * N + y] = l.cells[x][y].anchor;
	return m;
}

void analyse(const std::vector<float> &samples, const AxisConfig &xa, const AxisConfig &ya, Analysis *out,
	const std::vector<bool> *anchors) {
	auto fixedCell = [&](int x, int y) { return anchors && (*anchors)[(size_t)(x * N + y)]; };
	Analysis &A = *out;
	A.edges.clear();
	A.summary.clear();
	const float *w = samples.data();
	auto wave = [&](int x, int y) { return w + (size_t)(x * N + y) * WAVE; };
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++)
			A.cells[x][y] = analyseWave(wave(x, y));
	bool wrapX = xa.topology == CIRCULAR, wrapY = ya.topology == CIRCULAR;
	auto addEdge = [&](int x0, int y0, int x1, int y1, Direction d, bool wrap, bool intentional) {
		Edge e;
		e.x = x0;
		e.y = y0;
		e.dir = d;
		e.wrap = wrap;
		e.intentional = intentional;
		e.betweenAnchors = fixedCell(x0, y0) && fixedCell(x1, y1);
		e.atAnchor = fixedCell(x0, y0) != fixedCell(x1, y1);
		compareCells(wave(x0, y0), wave(x1, y1), A.cells[x0][y0], A.cells[x1][y1], &e);
		A.edges.push_back(e);
	};
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			if (x < N - 1)
				addEdge(x, y, x + 1, y, DIR_X, false, xa.stepBoundary(x));
			else if (wrapX)
				addEdge(x, y, 0, y, DIR_X, true, false);
			if (y < N - 1)
				addEdge(x, y, x, y + 1, DIR_Y, false, ya.stepBoundary(y));
			else if (wrapY)
				addEdge(x, y, x, 0, DIR_Y, true, false);
			if (x < N - 1 && y < N - 1) {
				bool in = xa.stepBoundary(x) || ya.stepBoundary(y);
				addEdge(x, y, x + 1, y + 1, DIR_DIAG, false, in);
				Edge e;
				e.x = x;
				e.y = y;
				e.dir = DIR_ANTI;
				e.intentional = in;
				e.betweenAnchors = fixedCell(x + 1, y) && fixedCell(x, y + 1);
				e.atAnchor = fixedCell(x + 1, y) != fixedCell(x, y + 1);
				compareCells(wave(x + 1, y), wave(x, y + 1), A.cells[x + 1][y], A.cells[x][y + 1], &e);
				A.edges.push_back(e);
			}
		}
	// Abrupt edges: a spike along its own path. An edge is abrupt if its distance is above an absolute floor (6) and
	// well above the smaller of the two edges before and after it in the same direction (3 x that + 3). A landscape
	// whose step size changes gradually (dark to bright) is not flagged; a jump, or a band of unrelated waves, is.
	A.abruptCount = A.intentionalCount = A.anchorAbruptCount = A.nearAnchorAbruptCount = 0;
	A.worstDipDb = 0.0;
	{
		std::vector<int> index[DIRECTION_COUNT];
		for (int d = 0; d < DIRECTION_COUNT; d++)
			index[d].assign(CELLS, -1);
		for (size_t i = 0; i < A.edges.size(); i++)
			index[A.edges[i].dir][A.edges[i].x * N + A.edges[i].y] = (int)i;
		for (Edge &e : A.edges) {
			if (e.intentional) {
				A.intentionalCount++;
				continue;
			}
			int sx = e.dir == DIR_Y ? 0 : 1, sy = e.dir == DIR_X ? 0 : 1;
			double ref = 1e30;
			for (int s = -1; s <= 1; s += 2) {
				int px = e.x + s * sx, py = e.y + s * sy;
				if (e.dir == DIR_X && wrapX)
					px = (px + N) % N;
				if (e.dir == DIR_Y && wrapY)
					py = (py + N) % N;
				if (px < 0 || px >= N || py < 0 || py >= N)
					continue;
				int j = index[e.dir][px * N + py];
				if (j >= 0)
					ref = std::min(ref, A.edges[j].distance);
			}
			if (ref > 1e29) { // the end of a short line (a corner diagonal): compare with the parallel edges instead
				int px[4] = {e.x - 1, e.x + 1, e.x, e.x}, py[4] = {e.y, e.y, e.y - 1, e.y + 1};
				for (int q = 0; q < 4; q++) {
					if (px[q] < 0 || px[q] >= N || py[q] < 0 || py[q] >= N)
						continue;
					int j = index[e.dir][px[q] * N + py[q]];
					if (j >= 0)
						ref = std::min(ref, A.edges[j].distance);
				}
			}
			if (ref > 1e29)
				ref = 0.0;
			e.abrupt = e.distance > 6.0 && e.distance > 3.0 * ref + 3.0;
			if (e.abrupt)
				(e.betweenAnchors ? A.anchorAbruptCount : (e.atAnchor ? A.nearAnchorAbruptCount : A.abruptCount))++;
			A.worstDipDb = std::min(A.worstDipDb, e.crossfadeDipDb);
		}
		for (int d = 0; d < DIRECTION_COUNT; d++) {
			std::vector<double> ds;
			for (const Edge &e : A.edges)
				if (e.dir == d && !e.intentional)
					ds.push_back(e.distance);
			A.medianDistance[d] = median(ds);
			A.p95Distance[d] = percentile(ds, 0.95);
			A.maxDistance[d] = ds.empty() ? 0.0 : *std::max_element(ds.begin(), ds.end());
		}
	}
	// bilinear centre dips
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			A.centreDipDb[x][y] = 0.0;
			if (x == N - 1 || y == N - 1)
				continue;
			const float *c[4] = {wave(x, y), wave(x + 1, y), wave(x, y + 1), wave(x + 1, y + 1)};
			double em = 0.0, ec = 0.0;
			for (int i = 0; i < WAVE; i++) {
				double m = 0.25 * ((double)c[0][i] + c[1][i] + c[2][i] + c[3][i]);
				em += m * m;
				for (int j = 0; j < 4; j++)
					ec += 0.25 * (double)c[j][i] * c[j][i];
			}
			A.centreDipDb[x][y] = ec > 1e-20 ? 10.0 * log10(std::max(em, 1e-12 * ec) / ec) : 0.0;
		}
	// diversity: seeded random pairs (fixed seed, so the same landscape always gives the same number)
	std::vector<double> pairs;
	uint64_t h = seeds::mix(0x5859444956455253ull);
	for (int i = 0; pairs.size() < 1500 && i < 20000; i++) {
		int a = (int)(uniform(h, (uint64_t)(2 * i)) * CELLS), b = (int)(uniform(h, (uint64_t)(2 * i + 1)) * CELLS);
		if (a == b)
			continue;
		Edge e;
		compareCells(w + (size_t)a * WAVE, w + (size_t)b * WAVE, A.cells[a / N][a % N], A.cells[b / N][b % N], &e);
		pairs.push_back(e.distance);
	}
	A.diversity = median(pairs);
	std::vector<double> nbr;
	for (const Edge &e : A.edges)
		if ((e.dir == DIR_X || e.dir == DIR_Y) && !e.intentional)
			nbr.push_back(e.distance);
	A.coherence = A.diversity > 0.0 ? median(nbr) / A.diversity : 0.0;
	// maps
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			const CellFeatures &f = A.cells[x][y];
			A.map[Analysis::MAP_FUNDAMENTAL][x][y] = f.fundamentalShare;
			A.map[Analysis::MAP_BRIGHTNESS][x][y] = f.centroid;
			A.map[Analysis::MAP_COMPLEXITY][x][y] = f.entropy;
			A.map[Analysis::MAP_RMS][x][y] = std::max(f.rmsDb, -96.0);
			A.map[Analysis::MAP_CONTINUITY][x][y] = 0.0;
			A.map[Analysis::MAP_HF][x][y] = f.hfShare;
			A.map[Analysis::MAP_SIMILARITY][x][y] = 0.0;
			A.map[Analysis::MAP_PITCH][x][y] = f.pitchMultiple;
			A.map[Analysis::MAP_CREST][x][y] = f.crestDb;
			A.map[Analysis::MAP_ODD_EVEN][x][y] = f.oddEvenDb;
		}
	int simCount[N][N] = {};
	for (const Edge &e : A.edges) {
		if (e.dir != DIR_X && e.dir != DIR_Y)
			continue;
		int x1 = e.dir == DIR_X ? (e.x + 1) % N : e.x, y1 = e.dir == DIR_Y ? (e.y + 1) % N : e.y;
		int ends[2][2] = {{e.x, e.y}, {x1, y1}};
		for (auto &c : ends) {
			double &m = A.map[Analysis::MAP_CONTINUITY][c[0]][c[1]];
			if (!e.intentional)
				m = std::max(m, e.distance);
			A.map[Analysis::MAP_SIMILARITY][c[0]][c[1]] += e.alignedCorrelation;
			simCount[c[0]][c[1]]++;
		}
	}
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++)
			if (simCount[x][y])
				A.map[Analysis::MAP_SIMILARITY][x][y] /= simCount[x][y];
	// pitch stability: neighbours with the same pitch multiple
	int same = 0, pairsCount = 0;
	for (const Edge &e : A.edges)
		if (e.dir == DIR_X || e.dir == DIR_Y) {
			int x1 = e.dir == DIR_X ? (e.x + 1) % N : e.x, y1 = e.dir == DIR_Y ? (e.y + 1) % N : e.y;
			pairsCount++;
			same += A.cells[e.x][e.y].pitchMultiple == A.cells[x1][y1].pitchMultiple;
		}
	char buf[300];
	snprintf(buf, sizeof buf, "Diversity (median distance between random cells): %.2f", A.diversity);
	A.summary.push_back(buf);
	snprintf(buf, sizeof buf, "Coherence ratio (median neighbour distance / diversity): %.3f (lower is smoother)",
		A.coherence);
	A.summary.push_back(buf);
	snprintf(buf, sizeof buf, "Neighbour distance, X: median %.2f, 95th %.2f, max %.2f; Y: median %.2f, 95th %.2f, max %.2f",
		A.medianDistance[DIR_X], A.p95Distance[DIR_X], A.maxDistance[DIR_X], A.medianDistance[DIR_Y],
		A.p95Distance[DIR_Y], A.maxDistance[DIR_Y]);
	A.summary.push_back(buf);
	snprintf(buf, sizeof buf, "Abrupt transitions: %d within the landscape; %d from an anchor into it; %d between anchors "
		"(the source's own); intentional (stepped) boundaries: %d", A.abruptCount, A.nearAnchorAbruptCount,
		A.anchorAbruptCount, A.intentionalCount);
	A.summary.push_back(buf);
	snprintf(buf, sizeof buf, "Worst crossfade dip: %.1f dB (applies if the module crossfades in the time domain: unverified)",
		A.worstDipDb);
	A.summary.push_back(buf);
	snprintf(buf, sizeof buf, "Harmonic pitch stability: %.1f%% of neighbours share a pitch multiple",
		pairsCount ? 100.0 * same / pairsCount : 100.0);
	A.summary.push_back(buf);
}


// ---------------------------------------------------------------------------------------------------------------------
// P2-1c: landscape diagnostics

static bool axisFlat(const AxisConfig &a, int i) {
	if (a.topology == STEPPED && plateau(i, a.steps) == plateau(i + 1, a.steps))
		return true;
	for (const Assignment &s : a.assignments)
		if (s.at(a.position(i)) != s.at(a.position(i + 1)))
			return false;
	return true; // nothing on this axis changes between i and i + 1
}

/** Lines i and j of an axis are meant to be the same */
static bool explained(const AxisConfig &a, int i, int j) {
	if (i > j)
		std::swap(i, j);
	if (a.topology == MIRRORED && a.position(i) == a.position(j))
		return true;
	for (int k = i; k < j; k++)
		if (!axisFlat(a, k))
			return false;
	return true;
}

Diagnostics diagnose(const std::vector<float> &samples, const AxisConfig &xa, const AxisConfig &ya,
	const AxisMapping &mapping, const Analysis &a) {
	Diagnostics d;
	auto wave = [&](int x, int y) { return &samples[(size_t)(x * N + y) * WAVE]; };
	auto same = [&](int x0, int y0, int x1, int y1) { return memcmp(wave(x0, y0), wave(x1, y1), WAVE * sizeof(float)) == 0; };
	auto lineSame = [&](bool column, int i, int j) {
		for (int k = 0; k < N; k++)
			if (column ? !same(i, k, j, k) : !same(k, i, k, j))
				return false;
		return true;
	};
	// files: the lines along the file axis
	bool fileIsX = mapping.xSelectsFile;
	for (int i = 0; i < N; i++)
		for (int j = i + 1; j < N; j++)
			if (lineSame(fileIsX, i, j)) {
				if (explained(fileIsX ? xa : ya, i, j))
					d.intentionalDuplicateFiles++;
				else
					d.duplicateFiles++;
			}
	for (int i = 0; i < N; i++)
		for (int j = i + 1; j < N; j++) {
			if (lineSame(true, i, j))
				(explained(xa, i, j) ? d.intentionalRepeats : d.repeatedColumns)++;
			if (lineSame(false, i, j))
				(explained(ya, i, j) ? d.intentionalRepeats : d.repeatedRows)++;
		}
	// static regions: cells joined by identical neighbours that no plateau explains
	std::vector<int> parent(CELLS);
	for (int c = 0; c < CELLS; c++)
		parent[c] = c;
	std::function<int(int)> root = [&](int c) { return parent[c] == c ? c : parent[c] = root(parent[c]); };
	std::vector<bool> stat(CELLS, false), plat(CELLS, false);
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			if (x + 1 < N && same(x, y, x + 1, y)) {
				if (axisFlat(xa, x))
					plat[x * N + y] = plat[(x + 1) * N + y] = true;
				else {
					stat[x * N + y] = stat[(x + 1) * N + y] = true;
					parent[root(x * N + y)] = root((x + 1) * N + y);
				}
			}
			if (y + 1 < N && same(x, y, x, y + 1)) {
				if (axisFlat(ya, y))
					plat[x * N + y] = plat[x * N + y + 1] = true;
				else {
					stat[x * N + y] = stat[x * N + y + 1] = true;
					parent[root(x * N + y)] = root(x * N + y + 1);
				}
			}
		}
	std::map<int, int> size;
	for (int c = 0; c < CELLS; c++) {
		d.staticCells += stat[c];
		d.plateauCells += plat[c] && !stat[c];
		if (stat[c])
			d.largestStaticRegion = std::max(d.largestStaticRegion, ++size[root(c)]);
	}
	d.localContinuity = 0.5 * (a.medianDistance[DIR_X] + a.medianDistance[DIR_Y]);
	d.diversity = a.diversity;
	char t[300];
	snprintf(t, sizeof t, "Exact duplicate files: %d unintended, %d explained by a mirrored or stepped axis",
		d.duplicateFiles, d.intentionalDuplicateFiles);
	d.lines.push_back(t);
	snprintf(t, sizeof t, "Repeated rows / columns: %d / %d unintended, %d intentional", d.repeatedRows, d.repeatedColumns,
		d.intentionalRepeats);
	d.lines.push_back(t);
	snprintf(t, sizeof t, "Static cells: %d (largest region %d); cells in intentional plateaus: %d", d.staticCells,
		d.largestStaticRegion, d.plateauCells);
	d.lines.push_back(t);
	snprintf(t, sizeof t, "Local continuity (median neighbour distance) %.2f; overall spectral diversity %.2f",
		d.localContinuity, d.diversity);
	d.lines.push_back(t);
	return d;
}

std::string mapsCsv(const Analysis &a) {
	std::ostringstream o;
	o << "x,y";
	for (int m = 0; m < Analysis::MAP_COUNT; m++)
		o << "," << Analysis::mapName(m);
	o << "\n";
	for (int x = 0; x < N; x++)
		for (int y = 0; y < N; y++) {
			o << x + 1 << "," << y + 1;
			for (int m = 0; m < Analysis::MAP_COUNT; m++)
				o << "," << fnum(a.map[m][x][y]);
			o << "\n";
		}
	return o.str();
}

std::string edgesCsv(const Analysis &a) {
	static const char *dn[DIRECTION_COUNT] = {"x", "y", "diagonal", "anti-diagonal"};
	std::ostringstream o;
	o << "x,y,direction,correlation,aligned_correlation,aligned_shift,magnitude_db,phase_deviation,centroid_delta,"
		 "rms_delta_db,fundamental_delta_db,fundamental_phase_delta,envelope_db,crossfade_dip_db,distance,wrap,"
		 "intentional,abrupt,between_anchors,at_anchor\n";
	for (const Edge &e : a.edges)
		o << e.x + 1 << "," << e.y + 1 << "," << dn[e.dir] << "," << fnum(e.correlation) << ","
		  << fnum(e.alignedCorrelation) << "," << e.alignedShift << "," << fnum(e.magnitudeDb) << ","
		  << fnum(e.phaseDeviation) << "," << fnum(e.centroidDelta) << "," << fnum(e.rmsDeltaDb) << ","
		  << fnum(e.fundamentalDeltaDb) << "," << fnum(e.fundamentalPhaseDelta) << "," << fnum(e.envelopeDb) << ","
		  << fnum(e.crossfadeDipDb) << "," << fnum(e.distance) << "," << e.wrap << "," << e.intentional << ","
		  << e.abrupt << "," << e.betweenAnchors << "," << e.atAnchor << "\n";
	return o.str();
}

} // namespace xy
