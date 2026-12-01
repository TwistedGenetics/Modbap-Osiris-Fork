// WavPak Phase 1 tests. Stage 1 so far: 64-bit seed derivation, the deterministic phase-tie rule (independent review
// response 02, D3) and generator versioning (D1). Later stages add their tests here.
//
//   make test        (runs this with the other suites)
//
// Build-11 (version 1) reproduction is checked separately and bit-for-bit by tools/repro/legacy_check.sh, which compiles
// the generator from commit 87e70ad next to the current one; cross-platform reproduction (D4) by the CI's repro jobs.

#include "generator.hpp"
#include "seeds.hpp"
#include "wtprocess.hpp"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <functional>
#include <random>
#include <vector>

static const int N = 256;
static int checks = 0, failures = 0;

static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}
#define CHECK(x) check((x), #x, __LINE__)

static float maxDiff(const float *a, const float *b, int n) {
	float d = 0.f;
	for (int i = 0; i < n; i++)
		d = fmaxf(d, fabsf(a[i] - b[i]));
	return d;
}

static float maxDiff(const std::vector<float> &a, const std::vector<float> &b) {
	return a.size() == b.size() ? maxDiff(a.data(), b.data(), (int)a.size()) : 1e9f;
}

/** A wave from harmonics: amp[k] * sin(k * theta + phase[k] + shift * k), where `shift` is a time shift in radians of
the fundamental */
static void makeWave(float *out, const std::vector<float> &amp, const std::vector<float> &phase, float sign = 1.f, double shift = 0.0) {
	for (int i = 0; i < N; i++) {
		double th = 2.0 * M_PI * i / N, v = 0.0;
		for (size_t k = 1; k < amp.size(); k++)
			v += amp[k] * sin(k * (th + shift) + phase[k]);
		out[i] = (float)(sign * v);
	}
}

////////////////////
// Seeds

struct SeedCase {
	uint64_t master;
	uint64_t stream;
	uint32_t version;
	int bank, slot, attempt, recipe;
	uint64_t expected;
};

static void testSeeds() {
	// Values from tools/repro/seeds_reference.py, an independent Python implementation of the documented derivation
	static const SeedCase cases[] = {
		{0x0000000000000000ULL, seeds::PLAN, 0, -1, -1, -1, -1, 0xA8377D0E9949C7E7ULL},
		{0x0123456789ABCDEFULL, seeds::PLAN, 2, 0, -1, -1, -1, 0x81DE104F167DB1ACULL},
		{0x0123456789ABCDEFULL, seeds::PARAMS, 2, 0, 0, 0, -1, 0x4F87FC62D148729DULL},
		{0x0123456789ABCDEFULL, seeds::SYNTH, 2, 3, 31, 7, 16, 0x79C2201ECEF840F3ULL},
		{0xFFFFFFFFFFFFFFFFULL, seeds::SYNTH, 2, 2, 15, 0, 1, 0x9D6C816D698444AEULL},
		{0x0123456789ABCDEFULL, seeds::WALK, 0, -1, -1, -1, -1, 0x351F5A58A827D549ULL},
		{0xDEADBEEFCAFEF00DULL, seeds::MUTATION, 2, 1, 4, 2, -1, 0xD09B23DFB16CF358ULL},
	};
	for (const SeedCase &c : cases)
		CHECK(seeds::derive(c.master, c.stream, c.version, c.bank, c.slot, c.attempt, c.recipe) == c.expected);

	// Every combination a WavPak can ask for is distinct: 5 streams x 2 versions x 4 banks x 32 slots x 32 attempts x
	// 17 recipes = 696,320 seeds
	const uint64_t master = 0x0123456789ABCDEFULL;
	const uint64_t streams[] = {seeds::PLAN, seeds::PARAMS, seeds::SYNTH, seeds::WALK, seeds::MUTATION};
	std::vector<uint64_t> all;
	all.reserve(696320);
	for (uint64_t s : streams)
		for (uint32_t v = 1; v <= 2; v++)
			for (int b = 0; b < 4; b++)
				for (int slot = 0; slot < 32; slot++)
					for (int a = 0; a < 32; a++)
						for (int r = 0; r < 17; r++)
							all.push_back(seeds::derive(master, s, v, b, slot, a, r));
	std::sort(all.begin(), all.end());
	CHECK(std::adjacent_find(all.begin(), all.end()) == all.end());
	printf("seeds: %zu derived seeds, all distinct\n", all.size());

	// "Not used" (-1) is distinct from 0
	CHECK(seeds::derive(master, seeds::PLAN, 2, 0) != seeds::derive(master, seeds::PLAN, 2, -1));
	CHECK(seeds::derive(master, seeds::PARAMS, 2, 1, 0, 0) != seeds::derive(master, seeds::PARAMS, 2, 1, -1, 0));

	// Avalanche: flipping one bit of the master flips about half of the output bits
	std::mt19937_64 rng(12345);
	double flips = 0.0;
	int trials = 0, worstLow = 64, worstHigh = 0;
	for (int t = 0; t < 2000; t++) {
		uint64_t m = rng();
		uint64_t base = seeds::derive(m, seeds::SYNTH, 2, 1, 2, 3, 4);
		for (int bit = 0; bit < 64; bit++) {
			int n = __builtin_popcountll(base ^ seeds::derive(m ^ (1ULL << bit), seeds::SYNTH, 2, 1, 2, 3, 4));
			flips += n;
			trials++;
			worstLow = std::min(worstLow, n);
			worstHigh = std::max(worstHigh, n);
		}
	}
	double mean = flips / trials;
	printf("seeds: one master bit flipped -> %.2f output bits flip on average (range %d-%d, %d trials)\n", mean, worstLow, worstHigh, trials);
	CHECK(mean > 31.5 && mean < 32.5);

	// Hex
	uint64_t v = 0;
	CHECK(seeds::toHex(0x0123456789ABCDEFULL) == "0123456789ABCDEF");
	CHECK(seeds::fromHex("0123456789abcdef", &v) && v == 0x0123456789ABCDEFULL);
	CHECK(seeds::fromHex("0x7F3A", &v) && v == 0x7F3AULL);
	v = 42;
	CHECK(!seeds::fromHex("", &v) && !seeds::fromHex("12345678901234567", &v) && !seeds::fromHex("12G4", &v) && v == 42);
}

////////////////////
// Phase rule (D3)

static void testPhaseStep() {
	const double PI = M_PI, E = wt::PHASE_TIE_TOLERANCE;
	auto near = [](double a, double b) { return fabs(a - b) < 1e-12; };

	// Exact opposite phases, from either side and any starting phase, turn the positive way
	CHECK(near(wt::phaseStep(0.0, PI), PI));
	CHECK(near(wt::phaseStep(0.0, -PI), PI));
	CHECK(near(wt::phaseStep(PI, 0.0), PI));
	CHECK(near(wt::phaseStep(1.0, 1.0 + PI), PI));
	CHECK(near(wt::phaseStep(1.0, 1.0 - PI), PI));
	CHECK(near(wt::phaseStep(0.0, 3.0 * PI), PI));

	// Rounding either side of pi gives the same direction
	CHECK(wt::phaseStep(0.0, PI - 1e-7) > 0.0 && wt::phaseStep(0.0, -(PI - 1e-7)) > 0.0);
	CHECK(fabs(wt::phaseStep(0.0, PI - 1e-7) - wt::phaseStep(0.0, -(PI - 1e-7))) < 3e-7);

	// Near-opposite, inside the tolerance: positive
	CHECK(near(wt::phaseStep(0.0, PI - E / 2), PI - E / 2));
	CHECK(near(wt::phaseStep(0.0, -(PI - E / 2)), PI + E / 2));

	// Outside the tolerance: the ordinary shorter way, both signs
	CHECK(near(wt::phaseStep(0.0, -(PI - 2 * E)), -(PI - 2 * E)));
	CHECK(near(wt::phaseStep(0.0, 0.5), 0.5) && near(wt::phaseStep(0.0, -0.5), -0.5));
	CHECK(near(wt::phaseStep(10.0, 10.5), 0.5));

	// The rule's one discontinuity sits at -(pi - tolerance), away from pi where real ties land
	double below = wt::phaseStep(0.0, -(PI - E) - 1e-9), above = wt::phaseStep(0.0, -(PI - E) + 1e-9);
	CHECK(below > 0.0 && above < 0.0);
	printf("phase rule: discontinuity at -(pi - %.0e): step %.6f just below, %.6f just above\n", E, below, above);

	// Everywhere else the step is continuous: sweep the whole circle
	double prev = wt::phaseStep(0.0, -PI + 1e-3), worstJump = 0.0;
	for (int i = 1; i <= 200000; i++) {
		double target = -PI + 1e-3 + (2.0 * PI - 2e-3) * i / 200000.0;
		double step = wt::phaseStep(0.0, target);
		if (fabs(target + (PI - E)) > 1e-4) // skip the one known discontinuity
			worstJump = std::max(worstJump, fabs(step - prev));
		prev = step;
	}
	CHECK(worstJump < 1e-4);
}

/** interpolateHarmonic's phase (and level, through `mag`) */
static double harmonicPhase(double magA, double phA, double maxA, double magB, double phB, double maxB, double t, double *mag = NULL) {
	double m, ph;
	wt::interpolateHarmonic(magA, phA, maxA, magB, phB, maxB, t, &m, &ph);
	if (mag)
		*mag = m;
	return ph;
}

static void testInterpolateHarmonic() {
	const double PI = M_PI;
	auto wrapDiff = [](double a, double b) { return fabs(remainder(a - b, 2.0 * M_PI)); };
	double mag;

	// Both sides reliable: the plain spectral blend, phase phA + d t, level linear
	for (double t : {0.0, 0.25, 0.5, 1.0}) {
		CHECK(fabs(harmonicPhase(1.0, 0.3, 1.0, 0.5, 1.1, 1.0, t, &mag) - (0.3 + 0.8 * t)) < 1e-12);
		CHECK(fabs(mag - (1.0 - 0.5 * t)) < 1e-12);
	}
	// Exact tie between strong harmonics: positive, from either side
	CHECK(fabs(harmonicPhase(1.0, 0.0, 1.0, 1.0, PI, 1.0, 0.5) - PI / 2) < 1e-12);
	CHECK(fabs(harmonicPhase(1.0, 0.0, 1.0, 1.0, -PI, 1.0, 0.5) - PI / 2) < 1e-12);

	// A harmonic growing out of near-silence (1e-6 of the loudest, as found in Neuro): its phase is noise, and two
	// noisy phases either side of the tie give the same in-between phase, the audible side's
	for (double t : {0.2, 0.5, 0.8}) {
		double p1 = harmonicPhase(1e-6, 1.571106, 1.0, 0.05, -1.570800, 1.0, t);
		double p2 = harmonicPhase(1e-6, 1.560234, 1.0, 0.05, -1.570800, 1.0, t);
		CHECK(wrapDiff(p1, p2) < 1e-4);
		CHECK(wrapDiff(p1, -1.570800) < 1e-4);
	}
	// Silent on one side: the other side's phase, with the level ramping (the legacy rule's behaviour for silence)
	CHECK(wrapDiff(harmonicPhase(0.0, 2.0, 1.0, 0.3, -1.0, 1.0, 0.4, &mag), -1.0) < 1e-12 && fabs(mag - 0.12) < 1e-12);
	CHECK(wrapDiff(harmonicPhase(0.3, 2.0, 1.0, 0.0, -1.0, 1.0, 0.4), 2.0) < 1e-12);
	CHECK(harmonicPhase(0.0, 2.0, 1.0, 0.0, -1.0, 1.0, 0.4, &mag) == 2.0 && mag == 0.0);

	// Both sides faint (5e-5 of the loudest) with nearly equal noisy phases: no flip (a version of the rule whose tie
	// zone could widen to pi put its discontinuity exactly here)
	double f1 = harmonicPhase(5e-5, 1.0, 1.0, 5e-5, 1.0 + 1e-6, 1.0, 0.5);
	double f2 = harmonicPhase(5e-5, 1.0, 1.0, 5e-5, 1.0 - 1e-6, 1.0, 0.5);
	CHECK(wrapDiff(f1, f2) < 1e-5);

	// A weak but reliable harmonic (2e-3 of the loudest) near a tie, nudged by its estimated phase noise either side
	// of pi: same direction
	double noise = wt::PHASE_NOISE / 2e-3;
	double q1 = harmonicPhase(2e-3, 0.0, 1.0, 0.5, PI - noise, 1.0, 0.5);
	double q2 = harmonicPhase(2e-3, 0.0, 1.0, 0.5, -(PI - noise), 1.0, 0.5);
	CHECK(wrapDiff(q1, q2) < 3.0 * noise);

	// Continuity: one side's level swept from silence to full (through the faint, transition and reliable zones), the
	// other side's phase swept around the circle away from the tie-zone edge, and both sides faint with one phase
	// swept all the way round: the result never jumps
	auto sweep = [&](std::function<void(int, double *, double *)> at) {
		double prevMag = 0.0, prevPh = 0.0, worst = 0.0;
		for (int i = 0; i <= 100000; i++) {
			double m, ph;
			at(i, &m, &ph);
			if (i > 0)
				worst = fmax(worst, hypot(m * cos(ph) - prevMag * cos(prevPh), m * sin(ph) - prevMag * sin(prevPh)));
			prevMag = m;
			prevPh = ph;
		}
		return worst;
	};
	double jump = sweep([](int i, double *m, double *ph) {
		wt::interpolateHarmonic(pow(10.0, -8.0 + 8.0 * i / 100000.0), 0.4, 1.0, 1.0, 2.5, 1.0, 0.5, m, ph);
	});
	printf("harmonic rule: level swept 1e-8 to 1, largest change between neighbouring levels %.2e\n", jump);
	CHECK(jump < 1e-3);
	CHECK(sweep([](int i, double *m, double *ph) {
		wt::interpolateHarmonic(0.5, 0.0, 1.0, 0.5, -2.5 + 5.0 * i / 100000.0, 1.0, 0.5, m, ph);
	}) < 1e-3);
	jump = sweep([](int i, double *m, double *ph) {
		wt::interpolateHarmonic(5e-5, 0.0, 1.0, 5e-5, -M_PI + 2.0 * M_PI * i / 100000.0, 1.0, 0.5, m, ph);
	});
	CHECK(jump < 1e-8);
}

static void testMorphRule() {
	// A wave with arbitrary harmonic phases, and its exact inverse: every harmonic is exactly opposite
	std::vector<float> amp(40, 0.f), phase(40, 0.f);
	std::mt19937 r(7);
	std::uniform_real_distribution<float> u(0.f, 1.f);
	for (int k = 1; k < 40; k++) {
		amp[k] = 1.f / k;
		phase[k] = (u(r) * 2.f - 1.f) * (float)M_PI;
	}
	float a[N], b[N], out[N], expected[N];
	makeWave(a, amp, phase);
	makeWave(b, amp, phase, -1.f);

	// Exact ties at t = 0.5: every harmonic turned a quarter turn the positive way, levels unchanged
	wt::morph(a, b, 0.5f, wt::SPECTRAL, out, wt::PHASE_POSITIVE_TIE);
	std::vector<float> turned(phase);
	for (int k = 1; k < 40; k++)
		turned[k] += (float)(M_PI / 2);
	makeWave(expected, amp, turned);
	CHECK(maxDiff(out, expected, N) < 2e-4f);

	// Rounding differences: the inverse nudged a hair either side of exactly opposite (time shifts of +-1e-5
	// samples, so harmonic k moves by up to 3e-5 rad). The new rule gives the same wave; the legacy rule doesn't.
	float bPlus[N], bMinus[N], newPlus[N], newMinus[N], oldPlus[N], oldMinus[N];
	double shift = 2.0 * M_PI * 1e-5 / N;
	makeWave(bPlus, amp, phase, -1.f, shift);
	makeWave(bMinus, amp, phase, -1.f, -shift);
	wt::morph(a, bPlus, 0.5f, wt::SPECTRAL, newPlus, wt::PHASE_POSITIVE_TIE);
	wt::morph(a, bMinus, 0.5f, wt::SPECTRAL, newMinus, wt::PHASE_POSITIVE_TIE);
	wt::morph(a, bPlus, 0.5f, wt::SPECTRAL, oldPlus, wt::PHASE_LEGACY);
	wt::morph(a, bMinus, 0.5f, wt::SPECTRAL, oldMinus, wt::PHASE_LEGACY);
	float newSpread = maxDiff(newPlus, newMinus, N), oldSpread = maxDiff(oldPlus, oldMinus, N);
	printf("phase rule: nudged ties at t = 0.5, max difference between the two nudges: new rule %.2e, legacy %.2e\n",
		newSpread, oldSpread);
	CHECK(newSpread < 1e-3f);
	CHECK(oldSpread > 0.1f); // the defect this fixes, still there in the legacy rule

	// Low-amplitude and zero-amplitude harmonics: finite output; a silent harmonic takes the other side's phase
	std::vector<float> ampB(amp);
	ampB[5] = 0.f;    // silent in b
	ampB[6] = 1e-7f;  // barely there, and opposite
	makeWave(b, ampB, phase, -1.f);
	wt::morph(a, b, 0.3f, wt::SPECTRAL, out, wt::PHASE_POSITIVE_TIE);
	bool finite = true;
	for (int i = 0; i < N; i++)
		finite = finite && std::isfinite(out[i]);
	CHECK(finite);

	// Waves without ties: the two rules agree to float precision
	float c[N], legacy[N], current[N];
	std::vector<float> phase2(phase);
	for (int k = 1; k < 40; k++)
		phase2[k] += 0.4f + 0.01f * k;
	makeWave(c, amp, phase2);
	for (float t : {0.1f, 0.5f, 0.9f}) {
		wt::morph(a, c, t, wt::SPECTRAL, legacy, wt::PHASE_LEGACY);
		wt::morph(a, c, t, wt::SPECTRAL, current, wt::PHASE_POSITIVE_TIE);
		CHECK(maxDiff(legacy, current, N) < 1e-5f);
	}

	// Crossfade ignores the rule
	wt::morph(a, b, 0.4f, wt::CROSSFADE, legacy, wt::PHASE_LEGACY);
	wt::morph(a, b, 0.4f, wt::CROSSFADE, current, wt::PHASE_POSITIVE_TIE);
	CHECK(maxDiff(legacy, current, N) == 0.f);

	// The keyframe morph passes the rule through; keyframes stay exact
	std::vector<float> table(4 * N, 0.f), table2;
	memcpy(&table[0], a, sizeof(a));
	makeWave(&table[3 * N], amp, phase, -1.f);
	table2 = table;
	std::vector<int> keys = {0, 3};
	wt::morphKeyframes(table.data(), 4, keys, wt::SPECTRAL, wt::LINEAR, wt::PHASE_POSITIVE_TIE);
	CHECK(maxDiff(&table[0], a, N) == 0.f);
	wt::morph(a, &table2[3 * N], 1.f / 3.f, wt::SPECTRAL, out, wt::PHASE_POSITIVE_TIE);
	CHECK(maxDiff(&table[N], out, N) == 0.f);
}

////////////////////
// Generator versions

/** Generates with the user's waves as keyframes (sourceMix 0): a wave and its inverse, nudged by `shift` */
static std::vector<float> tieTable(int version, gen::Motion motion, wt::MorphMode morph, double shift) {
	std::vector<float> amp(30, 0.f), phase(30, 0.f);
	for (int k = 1; k < 30; k++) {
		amp[k] = 1.f / k;
		phase[k] = 0.37f * k * k;
	}
	gen::Params p = gen::defaults(gen::WARM); // not a bass type, so the source keyframes are used as they are
	p.version = version;
	p.motion = motion;
	p.morph = morph;
	p.keyframes = 4;
	p.source.resize(2 * N);
	makeWave(&p.source[0], amp, phase);
	makeWave(&p.source[N], amp, phase, -1.f, shift);
	p.sourceMix = 0.f;
	return gen::generate(p);
}

/** Normalised harmonic-magnitude distance between two tables (the audit's slider-effect measure) */
static float shapeDistance(const std::vector<float> &a, const std::vector<float> &b) {
	float s = 0.f, A[129], B[129], ph[129];
	int W = (int)a.size() / N;
	for (int w = 0; w < W; w++) {
		gen::analyse(&a[w * N], A, ph);
		gen::analyse(&b[w * N], B, ph);
		float ea = 1e-30f, eb = 1e-30f;
		for (int k = 1; k < 128; k++) {
			ea += A[k] * A[k];
			eb += B[k] * B[k];
		}
		for (int k = 1; k < 128; k++)
			s += fabsf(A[k] / sqrtf(ea) - B[k] / sqrtf(eb));
	}
	return s / W;
}

static void testGrit() {
	// Item 5: in version 2, grit changes the sound of Hoover, Stab and Glassy (version 1: Hoover and Glassy not at all,
	// Stab barely); in version 1 nothing changes
	for (gen::Type t : {gen::HOOVER, gen::STAB, gen::GLASSY}) {
		float effect[3];
		for (int version = 1; version <= 2; version++) {
			gen::Params lo = gen::defaults(t), hi;
			lo.version = version;
			lo.grit = 0.f;
			hi = lo;
			hi.grit = 1.f;
			effect[version] = shapeDistance(gen::generate(lo), gen::generate(hi));
		}
		printf("grit: %-7s grit 0 against 1, version 1 %.3f, version 2 %.3f\n", gen::typeName(t), effect[1], effect[2]);
		CHECK(effect[1] < 0.1f);
		CHECK(effect[2] > 0.5f);
	}
	// Grit 0 is the clean table, and a hair of grit is a hair of change (version 1 switches saturation on at 0.01)
	float worst = 0.f;
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		gen::Params a = gen::defaults((gen::Type)t), b;
		a.version = 2;
		a.grit = 0.f;
		b = a;
		b.grit = 1e-4f;
		worst = fmaxf(worst, maxDiff(gen::generate(a), gen::generate(b)));
	}
	printf("grit: version 2, grit 0 against 1e-4, largest sample difference over every recipe %.2e\n", worst);
	CHECK(worst < 2e-3f);
}

static void testSync() {
	// Item 6: the closed-form slave against direct numerical integration (2^16 midpoint samples), every shape
	const int M = 1 << 16;
	double worst[3] = {0.0, 0.0, 0.0};
	for (int shape = 0; shape < 3; shape++) {
		for (double ratio : {1.0, 1.37, 2.5, 6.8}) {
			for (double width : {0.5, 0.2}) {
				double re[17], im[17];
				gen::syncCoefficients(shape, ratio, 17, re, im, width);
				for (int k = 0; k <= 16; k++) {
					double nr = 0.0, ni = 0.0;
					for (int n = 0; n < M; n++) {
						double x = (n + 0.5) / M, ph = ratio * x;
						ph -= floor(ph);
						double v = shape == 0 ? 1.0 - 2.0 * ph
						         : shape == 1 ? (ph < width ? 1.0 : -1.0)
						                      : (ph < width ? -1.0 + 2.0 * ph / width : 1.0 - 2.0 * (ph - width) / (1.0 - width));
						nr += v * cos(2.0 * M_PI * k * x);
						ni -= v * sin(2.0 * M_PI * k * x);
					}
					worst[shape] = fmax(worst[shape], hypot(re[k] - nr / M, im[k] - ni / M));
				}
			}
		}
	}
	printf("sync: closed form against 2^16-point integration, worst coefficient difference saw %.1e, square %.1e, "
		"triangle %.1e\n", worst[0], worst[1], worst[2]);
	CHECK(worst[0] < 1e-4 && worst[1] < 1e-4); // the numerical side's own error at the jumps
	CHECK(worst[2] < 1e-8);                    // continuous: they agree to the integration's accuracy

	// Version 1's square slave goes silent at grit 0.5 (the fold maps +-1 to 0), so the table jumps there; in version 2
	// the step across 0.5 is like its neighbours'. (Folds are steep, so a sample can move a lot for a small grit change;
	// the test compares the step across 0.5 with the steps either side of it, for every seed.)
	float ratio[3] = {0.f, 0.f, 0.f};
	for (uint32_t seed = 1; seed <= 24; seed++) {
		for (int version = 1; version <= 2; version++) {
			gen::Params p = gen::defaults(gen::SYNC);
			p.seed = seed;
			p.version = version;
			auto at = [&](float g) {
				p.grit = g;
				return gen::generate(p);
			};
			float across = maxDiff(at(0.495f), at(0.505f));
			float either = 0.5f * (maxDiff(at(0.475f), at(0.485f)) + maxDiff(at(0.515f), at(0.525f)));
			ratio[version] = fmaxf(ratio[version], across / fmaxf(either, 1e-6f));
		}
	}
	printf("sync: grit step across 0.5 against the steps beside it, worst of 24 seeds: version 1 %.0fx, version 2 %.1fx\n",
		ratio[1], ratio[2]);
	CHECK(ratio[1] > 10.f); // the silent square, still there in version 1
	CHECK(ratio[2] < 3.f);
}

/** Energy above harmonic `limit` as a share of the wave's energy, worst wave of the table */
static double worstEnergyAbove(const std::vector<float> &t, int limit) {
	double worst = 0.0;
	float A[129], ph[129];
	for (size_t w = 0; w < t.size() / N; w++) {
		gen::analyse(&t[w * N], A, ph);
		double all = 0.0, above = 0.0;
		for (int k = 1; k < 128; k++) {
			all += (double)A[k] * A[k];
			if (k > limit)
				above += (double)A[k] * A[k];
		}
		worst = fmax(worst, all > 0.0 ? above / all : 0.0);
	}
	return worst;
}

static void testBandwidth() {
	// Item 7: the taper, the register helper and the limit on generated tables
	CHECK(gen::bandwidthGain(24, 32) == 1.0 && gen::bandwidthGain(33, 32) == 0.0 && gen::bandwidthGain(90, 64) == 0.0);
	bool falling = true;
	for (int k = 24; k < 33; k++)
		falling = falling && gen::bandwidthGain(k + 1, 32) < gen::bandwidthGain(k, 32);
	CHECK(falling && gen::bandwidthGain(32, 32) > 0.0);
	CHECK(gen::bandwidthGain(127, 127) == 1.0);
	CHECK(gen::harmonicsForNote(69.f, 48000.f) == 54 && gen::bandwidthForNote(69.f, 48000.f) == 32);
	// 64 harmonics reach 344.5 Hz at 44.1 kHz (Radna, DAFx23); MIDI note 64.7 is 343.3 Hz, 64.8 is 345.3 Hz
	CHECK(gen::harmonicsForNote(64.7f, 44100.f) == 64 && gen::harmonicsForNote(64.8f, 44100.f) == 63);
	CHECK(gen::bandwidthForNote(24.f, 48000.f) == 127 && gen::bandwidthForNote(120.f, 48000.f) == 16);

	double worst = 0.0;
	bool unchanged = true;
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		gen::Params p = gen::defaults((gen::Type)t);
		p.version = 2;
		std::vector<float> full = gen::generate(p);
		p.bandwidth = 127;
		unchanged = unchanged && gen::generate(p) == full;
		for (int limit : {16, 32, 64}) {
			p.bandwidth = limit;
			worst = fmax(worst, worstEnergyAbove(gen::generate(p), limit));
		}
	}
	printf("bandwidth: profiles 16/32/64, every recipe, worst energy above the limit %.1f dB\n", 10.0 * log10(worst + 1e-300));
	CHECK(worst < 1e-9);
	CHECK(unchanged);
}

static void testNormalise() {
	// Item 8: every mode on a table whose waves vary in level (Neuro at full movement: RMS steps of up to 1.9 dB between
	// neighbouring waves after per-wave peak normalisation, so the smoothing limit is exercised)
	gen::Params p = gen::defaults(gen::NEURO);
	p.version = 2;
	p.movement = 1.f;
	std::vector<float> legacy = gen::generate(p);
	p.normalise = gen::NORM_NONE;
	std::vector<float> raw = gen::generate(p);
	const int W = (int)raw.size() / N;
	auto peakOf = [](const float *w) {
		float m = 0.f;
		for (int i = 0; i < N; i++)
			m = fmaxf(m, fabsf(w[i]));
		return m;
	};
	auto tablePeak = [&](const std::vector<float> &t) {
		float m = 0.f;
		for (float v : t)
			m = fmaxf(m, fabsf(v));
		return m;
	};
	CHECK(tablePeak(raw) <= gen::PEAK + 1e-6f);
	for (gen::Normalise mode : {gen::NORM_TABLE_PEAK, gen::NORM_RMS, gen::NORM_FUNDAMENTAL}) {
		p.normalise = mode;
		std::vector<float> t = gen::generate(p);
		// Each wave is the raw wave times one gain; neighbouring gains within NORM_SMOOTH_DB (table peak: all equal)
		double worstStep = 0.0, worstShape = 0.0;
		std::vector<double> gain(W);
		for (int w = 0; w < W; w++) {
			gain[w] = peakOf(&t[w * N]) / peakOf(&raw[w * N]);
			for (int i = 0; i < N; i++)
				worstShape = fmax(worstShape, fabs(t[w * N + i] - gain[w] * raw[w * N + i]));
			if (w > 0)
				worstStep = fmax(worstStep, fabs(20.0 * log10(gain[w] / gain[w - 1])));
		}
		printf("normalise: %-12s loudest sample %.4f, largest gain step between neighbours %.3f dB\n",
			gen::normaliseName(mode), tablePeak(t), worstStep);
		CHECK(fabsf(tablePeak(t) - gen::PEAK) < 1e-5f);
		CHECK(worstShape < 1e-5);
		CHECK(worstStep <= (mode == gen::NORM_TABLE_PEAK ? 1e-4 : gen::NORM_SMOOTH_DB + 1e-3));
	}
	p.normalise = gen::NORM_WAVE_PEAK;
	CHECK(gen::generate(p) == legacy);

	// The RMS mode actually levels: spread of wave RMS (dB) well under the per-wave-peak table's, on a Fold at full
	// movement (6.8 dB spread with per-wave peaks)
	gen::Params q = gen::defaults(gen::FOLD);
	q.version = 2;
	q.movement = 1.f;
	auto spread = [&](const std::vector<float> &t) {
		double lo = 1e9, hi = -1e9;
		for (size_t w = 0; w < t.size() / N; w++) {
			double sum = 0.0;
			for (int i = 0; i < N; i++)
				sum += (double)t[w * N + i] * t[w * N + i];
			double db = 10.0 * log10(sum / N);
			lo = fmin(lo, db);
			hi = fmax(hi, db);
		}
		return hi - lo;
	};
	double peaks = spread(gen::generate(q));
	q.normalise = gen::NORM_NONE;
	double own = spread(gen::generate(q));
	q.normalise = gen::NORM_RMS;
	double after = spread(gen::generate(q));
	printf("normalise: Fold RMS spread across the table: recipe's own levels %.2f dB, wave peak %.2f dB, smoothed RMS "
		"%.2f dB\n", own, peaks, after);
	// Levelling is limited by the 0.5 dB step between neighbours, so it narrows the spread rather than removing it
	CHECK(after < own && after < peaks);
}

static void testFundamentalFloor() {
	// Item 9: every wave's fundamental carries at least the floor's share of its energy; off changes nothing
	double worst = 1.0;
	bool unchanged = true;
	float continuity = 0.f;
	for (gen::Type t : {gen::SUB, gen::REESE, gen::NEURO, gen::WOBBLE, gen::TALKING}) {
		gen::Params p = gen::defaults(t);
		p.version = 2;
		std::vector<float> off = gen::generate(p);
		p.fundamentalFloor = 0.f;
		unchanged = unchanged && gen::generate(p) == off;
		p.fundamentalFloor = 1e-4f;
		continuity = fmaxf(continuity, maxDiff(gen::generate(p), off));
		p.fundamentalFloor = 0.35f;
		std::vector<float> on = gen::generate(p);
		for (size_t w = 0; w < on.size() / N; w++)
			worst = fmin(worst, gen::fundamentalShare(&on[w * N]));
	}
	printf("fundamental floor 0.35: lowest share over the bass recipes %.4f; floor 1e-4 against off, largest sample "
		"difference %.2e\n", worst, continuity);
	CHECK(worst > 0.35 - 1e-3);
	CHECK(unchanged);
	CHECK(continuity < 0.05f);
}

static void testVersions() {
	gen::Params p;
	CHECK(p.version == 1 && !p.useSeed64); // the existing window keeps version 1 and its 4-digit seeds
	CHECK(gen::defaults(gen::NEURO).version == 1);

	// Crossfade recipes without a grit change are unchanged bit for bit; Sub and Wobble (spectral, no ties, no harmonics
	// fading in from silence at these seeds) to float precision. Reese changes a little (near-silent harmonics no longer
	// turn), Neuro and Talking a lot (ties), and Hoover, Stab and Glassy by design (grit, Milestone 2 item 5)
	for (gen::Type t : {gen::WARM, gen::EVOLVING, gen::SUB, gen::WOBBLE}) {
		gen::Params a = gen::defaults(t), b = a;
		b.version = 2;
		float d = maxDiff(gen::generate(a), gen::generate(b));
		CHECK(a.morph == wt::CROSSFADE ? d == 0.f : d < 1e-4f);
	}
	gen::Params n1 = gen::defaults(gen::NEURO), n2 = n1;
	n2.version = 2;
	printf("versions: Neuro seed 427, version 1 vs 2 max difference %.3f\n", maxDiff(gen::generate(n1), gen::generate(n2)));
	CHECK(maxDiff(gen::generate(n1), gen::generate(n2)) > 0.01f);
	CHECK(gen::generate(n2) == gen::generate(n2)); // repeatable
	CHECK(!gen::sameParams(n1, n2));

	// Every generator path that morphs, with ties nudged either side by rounding-sized amounts: version 2 gives the same
	// table both ways; version 1 shows the defect (on at least the paths where it was found)
	const double nudge = 2.0 * M_PI * 1e-5 / N;
	struct Path {
		gen::Motion motion;
		wt::MorphMode morph;
		const char *name;
	} paths[] = {
		{gen::SWEEP, wt::SPECTRAL, "sweep, spectral"},
		{gen::SWEEP, wt::CROSSFADE, "sweep, crossfade (thin, redone spectrally)"},
		{gen::PING_PONG, wt::SPECTRAL, "ping-pong, spectral"},
		{gen::RANDOM_WALK, wt::SPECTRAL, "random walk, spectral"},
		{gen::PING_PONG, wt::CROSSFADE, "ping-pong, crossfade (thin, redone spectrally)"},
	};
	for (const Path &path : paths) {
		float v2 = maxDiff(tieTable(2, path.motion, path.morph, nudge), tieTable(2, path.motion, path.morph, -nudge));
		float v1 = maxDiff(tieTable(1, path.motion, path.morph, nudge), tieTable(1, path.motion, path.morph, -nudge));
		printf("versions: tie nudged +-1e-5 samples, %-46s version 2 %.1e, version 1 %.1e\n", path.name, v2, v1);
		CHECK(v2 < 2e-3f);
		CHECK(v1 > 0.05f);
	}

	// 64-bit seeds: repeatable, distinct, named by their top 16 bits
	gen::Params s = gen::defaults(gen::REESE);
	s.version = 2;
	s.setSeed64(seeds::derive(0x0123456789ABCDEFULL, seeds::SYNTH, 2, 0, 0, 0, gen::REESE));
	gen::Params s2 = s;
	s2.seed64 ^= 1;
	CHECK(gen::generate(s) == gen::generate(s));
	CHECK(gen::generate(s) != gen::generate(s2));
	char expected[32];
	snprintf(expected, sizeof(expected), "Reese_%04X", (unsigned)(s.seed64 >> 48));
	CHECK(gen::tableName(s) == expected);
	CHECK(gen::tableName(gen::defaults(gen::REESE)) == "Reese_0427");
	// The random walk takes its own stream from the 64-bit seed
	s.motion = gen::RANDOM_WALK;
	s2 = s;
	s2.setSeed64(seeds::derive(0x0123456789ABCDEFULL, seeds::SYNTH, 2, 0, 1, 0, gen::REESE));
	CHECK(gen::generate(s) != gen::generate(s2));

	// Zero is a valid 64-bit seed (review response 03): with the flag set it is used, not the legacy 4-digit seed
	gen::Params z = gen::defaults(gen::REESE), legacy = z;
	z.version = legacy.version = 2;
	z.setSeed64(0);
	CHECK(z.useSeed64 && z.seed64 == 0);
	CHECK(gen::generate(z) == gen::generate(z));
	CHECK(gen::generate(z) != gen::generate(legacy));
	CHECK(!gen::sameParams(z, legacy));
	CHECK(gen::tableName(z) == "Reese_0000");
	// Every random-walk path too
	z.motion = legacy.motion = gen::RANDOM_WALK;
	CHECK(gen::generate(z) != gen::generate(legacy));
	// Without the flag, a stale seed64 value is ignored
	gen::Params stale = legacy;
	stale.seed64 = 12345;
	CHECK(gen::generate(stale) == gen::generate(legacy) && gen::sameParams(stale, legacy));
}

int main() {
	testSeeds();
	testPhaseStep();
	testInterpolateHarmonic();
	testMorphRule();
	testVersions();
	testGrit();
	testSync();
	testBandwidth();
	testNormalise();
	testFundamentalFloor();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
