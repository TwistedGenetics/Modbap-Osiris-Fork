// Study of the phase rule's remaining discontinuity (independent review response 03, M1-1).
//
// Version 2's spectral morph turns each reliable harmonic the shorter way round, except inside a tie zone around pi
// where it turns the positive way. Any rule that maps a phase difference on the circle to an amount of rotation must be
// discontinuous somewhere (see docs/wavpak/milestone-2/ALGORITHMS.md); version 1's is at pi, version 2's at
// -(pi - tolerance). This tool measures how often generated tables have harmonics near that point, and what happens when
// a slider moves continuously:
//
//   1. Census: in spectral-morph tables (bass recipes, and every recipe with the spectral morph), for each pair of
//      neighbouring keyframes and each reliable harmonic, the distance of its phase difference from the discontinuity.
//   2. Sweeps: each recipe, each slider (brightness, movement, grit) swept 0..1 in 400 steps, both versions; every step
//      where the table changes far more than its neighbours is a jump.
//   3. Attribution: for each version 2 jump, whether a reliable harmonic crossed the discontinuity between the two
//      steps (the rule) or not (the recipe itself, e.g. a choice that depends on the slider).
//
//   boundary_study            (prints the report)

#include "generator.hpp"
#include "wtprocess.hpp"

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <vector>

static const int N = 256;

struct Harmonics {
	double mag[N / 2 + 1], ph[N / 2 + 1], max;
};

static Harmonics analyse(const float *w) {
	Harmonics h;
	h.max = 0.0;
	for (int k = 0; k <= N / 2; k++) {
		double re = 0.0, im = 0.0;
		for (int n = 0; n < N; n++) {
			re += w[n] * cos(2.0 * M_PI * k * n / N);
			im -= w[n] * sin(2.0 * M_PI * k * n / N);
		}
		h.mag[k] = hypot(re, im);
		h.ph[k] = atan2(im, re);
		if (k >= 1 && k < N / 2)
			h.max = fmax(h.max, h.mag[k]);
	}
	return h;
}

/** For a keyframe pair and harmonic: which side of the discontinuity the phase difference is on, and how far */
struct EdgeInfo {
	bool reliable;   // reliability weight > 0 (the spectral rule applies at all)
	double weight;   // reliability weight c
	double level;    // the weaker side's relative level
	double distance; // radians from the discontinuity
	double tolerance; // the tie zone's width for this harmonic
	double noise;    // its estimated phase noise, PHASE_NOISE (1/rA + 1/rB)
	bool positive;   // which way the rule turns
};

static EdgeInfo edge(const Harmonics &a, const Harmonics &b, int k) {
	EdgeInfo e;
	double rA = a.max > 0 ? a.mag[k] / a.max : 0.0, rB = b.max > 0 ? b.mag[k] / b.max : 0.0;
	e.level = fmin(rA, rB);
	e.weight = wt::harmonicReliability(e.level);
	e.reliable = e.weight > 0.0;
	double tol = wt::tieTolerance(rA, rB);
	e.tolerance = fmin(tol, M_PI);
	e.noise = wt::PHASE_NOISE * (1.0 / fmax(rA, 1e-30) + 1.0 / fmax(rB, 1e-30));
	double d = b.ph[k] - a.ph[k];
	d -= 2.0 * M_PI * floor((d + M_PI) / (2.0 * M_PI)); // [-pi, pi)
	double at = -(M_PI - fmin(tol, M_PI));
	e.distance = fabs(d - at);
	e.positive = wt::phaseStep(a.ph[k], b.ph[k], tol) > 0.0;
	return e;
}

/** Every keyframe pair's harmonics, for a sweep-motion table */
static std::vector<std::vector<EdgeInfo>> census(const gen::Params &p, const std::vector<float> &t) {
	std::vector<std::vector<EdgeInfo>> out;
	std::vector<int> keys = gen::keyframePositions(p);
	for (size_t i = 0; i + 1 < keys.size(); i++) {
		if (keys[i + 1] - keys[i] < 2)
			continue;
		Harmonics a = analyse(&t[keys[i] * N]), b = analyse(&t[keys[i + 1] * N]);
		std::vector<EdgeInfo> row;
		for (int k = 1; k < N / 2; k++)
			row.push_back(edge(a, b, k));
		out.push_back(row);
	}
	return out;
}

static float tableStep(const std::vector<float> &a, const std::vector<float> &b) {
	float d = 0.f;
	for (size_t i = 0; i < a.size(); i++)
		d = fmaxf(d, fabsf(a[i] - b[i]));
	return d;
}

int main() {
	// 1. Census
	printf("== Census: reliable harmonics near the discontinuity, version 2, spectral-morph sweep tables ==\n");
	printf("(17 recipes with the spectral morph x 20 seeds x {defaults, all sliders at 1}; per keyframe pair, harmonics 1-127)\n");
	long pairs = 0, reliable = 0, ties = 0, closerThanNoise = 0, band[5] = {0, 0, 0, 0, 0};
	double loudestCloser = 0.0;
	for (int type = 0; type < gen::TYPE_COUNT; type++)
		for (int seed = 1; seed <= 20; seed++)
			for (int v = 0; v < 2; v++) {
				gen::Params p = gen::defaults((gen::Type)type);
				p.version = 2;
				p.seed = seed * 37;
				p.morph = wt::SPECTRAL;
				if (v) {
					p.brightness = p.movement = p.grit = 1.f;
					p.keyframes = 8;
				}
				std::vector<float> t = gen::generate(p);
				for (const std::vector<EdgeInfo> &row : census(p, t)) {
					pairs++;
					for (const EdgeInfo &e : row) {
						if (!e.reliable)
							continue;
						reliable++;
						// Exact ties sit inside the zone, PHASE_TIE_TOLERANCE away from the edge, by design
						if (fabs(e.distance - e.tolerance) < 1e-6)
							ties++;
						// Danger: closer to the edge than the harmonic's own estimated phase noise
						if (e.distance < e.noise) {
							closerThanNoise++;
							loudestCloser = fmax(loudestCloser, e.level);
						}
						const double limits[5] = {1e-6, 1e-5, 1e-4, 1e-3, 1e-2};
						for (int j = 0; j < 5; j++)
							band[j] += e.distance < limits[j];
					}
				}
			}
	printf("keyframe pairs %ld, reliable harmonics %ld\n", pairs, reliable);
	printf("exact opposite-phase ties (inside the zone, %.0e rad from its edge by design): %ld\n", wt::PHASE_TIE_TOLERANCE, ties);
	printf("distance from the edge: <1e-6 %ld, <1e-5 %ld, <1e-4 %ld, <1e-3 %ld, <1e-2 %ld (ties included from <1e-3 up)\n", band[0],
		band[1], band[2], band[3], band[4]);
	printf("closer to the edge than their own estimated phase noise: %ld (loudest at %.2e of its wave's largest harmonic)\n",
		closerThanNoise, loudestCloser);

	// 2 and 3. Sweeps
	printf("\n== Sweeps: each slider 0..1 in 400 steps; a jump is a step > 0.05 and > 10x the sweep's median step ==\n");
	const char *sliders[3] = {"brightness", "movement", "grit"};
	int jumps[3] = {0, 0, 0}, edgeJumps = 0, otherJumps = 0, v1Jumps = 0;
	int matrix[3][gen::TYPE_COUNT][3] = {};
	int large[3][gen::TYPE_COUNT][3] = {};   // steps > 0.25 whatever the median
	float medians[3][gen::TYPE_COUNT][3] = {};
	for (int version = 1; version <= 2; version++) {
		for (int type = 0; type < gen::TYPE_COUNT; type++) {
			for (int s = 0; s < 3; s++) {
				gen::Params base = gen::defaults((gen::Type)type);
				base.version = version;
				base.seed = 2024;
				std::vector<std::vector<float>> tables;
				std::vector<gen::Params> params;
				for (int i = 0; i <= 400; i++) {
					gen::Params p = base;
					float x = i / 400.f;
					(s == 0 ? p.brightness : s == 1 ? p.movement : p.grit) = x;
					params.push_back(p);
					tables.push_back(gen::generate(p));
				}
				std::vector<float> steps;
				for (int i = 1; i <= 400; i++)
					steps.push_back(tableStep(tables[i - 1], tables[i]));
				std::vector<float> sorted = steps;
				std::nth_element(sorted.begin(), sorted.begin() + 200, sorted.end());
				float median = sorted[200];
				medians[version][type][s] = median;
				for (float st : steps)
					large[version][type][s] += st > 0.25f;
				for (int i = 1; i <= 400; i++) {
					float st = steps[i - 1];
					if (st <= 0.05f || st <= 10.f * median)
						continue;
					matrix[version][type][s]++;
					if (version == 1) {
						v1Jumps++;
						continue;
					}
					jumps[s]++;
					// Attribution: did a reliable harmonic of a spectral segment cross the discontinuity?
					bool crossed = false;
					double crossedLevel = 0.0;
					if (params[i].morph == wt::SPECTRAL) {
						std::vector<std::vector<EdgeInfo>> a = census(params[i - 1], tables[i - 1]), b = census(params[i], tables[i]);
						if (a.size() == b.size())
							for (size_t r = 0; r < a.size(); r++)
								for (size_t k = 0; k < a[r].size(); k++)
									if ((a[r][k].reliable || b[r][k].reliable) && a[r][k].positive != b[r][k].positive &&
										(a[r][k].distance < 0.5 || b[r][k].distance < 0.5)) {
										crossed = true;
										crossedLevel = fmax(crossedLevel, fmax(a[r][k].level, b[r][k].level));
									}
					}
					(crossed ? edgeJumps : otherJumps)++;
					printf("  v2 %-9s %-10s at %.4f: step %.3f (median %.4f) -> %s", gen::typeName((gen::Type)type), sliders[s],
						i / 400.f, st, median, crossed ? "a reliable harmonic crossed the discontinuity" : "not the phase rule");
					if (crossed)
						printf(" (relative level %.2e)", crossedLevel);
					printf("\n");
				}
			}
		}
	}
	printf("version 2 jumps: brightness %d, movement %d, grit %d; from the phase rule's discontinuity %d, other causes %d\n",
		jumps[0], jumps[1], jumps[2], edgeJumps, otherJumps);
	printf("version 1 jumps (same sweeps, for comparison): %d\n", v1Jumps);
	printf("\nJumps per recipe and slider, version 1 / version 2:\n%-9s %12s %12s %12s\n", "recipe", "brightness", "movement", "grit");
	for (int type = 0; type < gen::TYPE_COUNT; type++)
		printf("%-9s %5d / %-5d %5d / %-5d %5d / %-5d\n", gen::typeName((gen::Type)type), matrix[1][type][0], matrix[2][type][0],
			matrix[1][type][1], matrix[2][type][1], matrix[1][type][2], matrix[2][type][2]);
	printf("\nSteps larger than 0.25 (tables peak at 0.95), whatever the median, version 1 / version 2, with median steps:\n");
	printf("%-9s %22s %22s %22s\n", "recipe", "brightness", "movement", "grit");
	for (int type = 0; type < gen::TYPE_COUNT; type++) {
		printf("%-9s", gen::typeName((gen::Type)type));
		for (int sl = 0; sl < 3; sl++)
			printf("  %3d/%-3d (%.3f/%.3f)", large[1][type][sl], large[2][type][sl], medians[1][type][sl], medians[2][type][sl]);
		printf("\n");
	}
	return 0;
}
