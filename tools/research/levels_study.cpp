// Levels, bandwidth and fundamental energy (Milestone 2, items 7-9 evidence).
//
//   levels_study
//
// 1. Bandwidth profiles: the highest note each plays without aliasing (44.1 and 48 kHz), and the energy left above the
//    limit in generated tables.
// 2. Normalisation: per recipe (version 2 defaults, movement at 1 so levels vary), the spread of wave RMS across the
//    table and the largest RMS step between neighbouring waves, for each mode.
// 3. Fundamental energy share in the bass recipes (version 2 defaults, 10 seeds): lowest and median share of a wave's
//    energy in harmonic 1, floor off and at 0.25.
#include "generator.hpp"

#include <math.h>
#include <stdio.h>
#include <algorithm>

static const int N = 256;

static double rmsDb(const float *w) {
	double s = 0.0;
	for (int i = 0; i < N; i++)
		s += (double)w[i] * w[i];
	return 10.0 * log10(s / N + 1e-300);
}

int main() {
	printf("== 1. Bandwidth profiles ==\n");
	for (int limit : gen::BANDWIDTH_PROFILES) {
		// Highest MIDI note (to 0.01) whose harmonics up to `limit` stay below Nyquist
		double n441 = 69.0 + 12.0 * log2(22050.0 / limit / 440.0), n48 = 69.0 + 12.0 * log2(24000.0 / limit / 440.0);
		printf("  %3d harmonics: alias-free up to %7.1f Hz at 44.1 kHz (MIDI %.1f), %7.1f Hz at 48 kHz (MIDI %.1f)\n", limit,
			22050.0 / limit, n441, 24000.0 / limit, n48);
	}
	double worst = 0.0;
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		for (int limit : {16, 32, 64}) {
			gen::Params p = gen::defaults((gen::Type)t);
			p.version = 2;
			p.bandwidth = limit;
			std::vector<float> table = gen::generate(p);
			float A[129], ph[129];
			for (size_t w = 0; w < table.size() / N; w++) {
				gen::analyse(&table[w * N], A, ph);
				double all = 0.0, above = 0.0;
				for (int k = 1; k < 128; k++) {
					all += (double)A[k] * A[k];
					if (k > limit)
						above += (double)A[k] * A[k];
				}
				worst = fmax(worst, above / all);
			}
		}
	}
	printf("  generated tables (every recipe, profiles 16/32/64): energy above the limit at most %.1f dB of the wave's\n",
		10.0 * log10(worst + 1e-300));

	printf("\n== 2. Normalisation: RMS spread across the table / largest step between neighbours, dB (movement 1) ==\n");
	printf("%-9s", "recipe");
	for (int m = 0; m < gen::NORM_COUNT; m++)
		printf(" %17s", gen::normaliseName((gen::Normalise)m));
	printf("\n");
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		printf("%-9s", gen::typeName((gen::Type)t));
		for (int m = 0; m < gen::NORM_COUNT; m++) {
			gen::Params p = gen::defaults((gen::Type)t);
			p.version = 2;
			p.movement = 1.f;
			p.normalise = (gen::Normalise)m;
			std::vector<float> table = gen::generate(p);
			double lo = 1e9, hi = -1e9, step = 0.0, prev = 0.0;
			for (size_t w = 0; w < table.size() / N; w++) {
				double db = rmsDb(&table[w * N]);
				lo = fmin(lo, db);
				hi = fmax(hi, db);
				if (w > 0)
					step = fmax(step, fabs(db - prev));
				prev = db;
			}
			printf("      %5.2f / %4.2f", hi - lo, step);
		}
		printf("\n");
	}

	printf("\n== 3. Fundamental share of wave energy, bass recipes (10 seeds, defaults) ==\n");
	printf("%-9s %22s %22s\n", "recipe", "floor off: min / median", "floor 0.25: min / median");
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		if (!gen::isBass((gen::Type)t))
			continue;
		printf("%-9s", gen::typeName((gen::Type)t));
		for (float floor : {0.f, 0.25f}) {
			std::vector<double> share;
			for (uint32_t seed = 1; seed <= 10; seed++) {
				gen::Params p = gen::defaults((gen::Type)t);
				p.version = 2;
				p.seed = seed;
				p.fundamentalFloor = floor;
				std::vector<float> table = gen::generate(p);
				for (size_t w = 0; w < table.size() / N; w++)
					share.push_back(gen::fundamentalShare(&table[w * N]));
			}
			std::sort(share.begin(), share.end());
			printf("        %6.3f / %6.3f", share.front(), share[share.size() / 2]);
		}
		printf("\n");
	}
	return 0;
}
