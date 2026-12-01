// Slider effect, versions 1 and 2 (Milestone 2, item 5 evidence). Same measure as the Phase 1 audit: the mean over
// waves of the L1 distance between energy-normalised harmonic magnitudes, slider at 0 against slider at 1, other
// sliders at the recipe defaults, mean of 5 seeds. Peak normalisation can't hide a change from this measure, and
// neither can a level change: it only sees the shape of the spectrum.
//
//   slider_effect
#include "generator.hpp"

#include <math.h>
#include <stdio.h>

static float distance(const std::vector<float> &a, const std::vector<float> &b) {
	float s = 0.f, A[129], B[129], ph[129];
	int W = (int)a.size() / 256;
	for (int w = 0; w < W; w++) {
		gen::analyse(&a[w * 256], A, ph);
		gen::analyse(&b[w * 256], B, ph);
		float ea = 0.f, eb = 0.f;
		for (int k = 1; k < 128; k++) {
			ea += A[k] * A[k];
			eb += B[k] * B[k];
		}
		for (int k = 1; k < 128; k++)
			s += fabsf(A[k] / sqrtf(ea) - B[k] / sqrtf(eb));
	}
	return s / W;
}

static float effect(int type, int slider, int version) {
	float sum = 0.f;
	for (int seed = 1; seed <= 5; seed++) {
		gen::Params lo = gen::defaults((gen::Type)type), hi;
		lo.seed = seed;
		lo.version = version;
		hi = lo;
		float *l = slider == 0 ? &lo.brightness : slider == 1 ? &lo.movement : &lo.grit;
		float *h = slider == 0 ? &hi.brightness : slider == 1 ? &hi.movement : &hi.grit;
		*l = 0.f;
		*h = 1.f;
		sum += distance(gen::generate(lo), gen::generate(hi));
	}
	return sum / 5.f;
}

int main() {
	printf("Slider effect, slider 0 against 1 (normalised harmonic-magnitude distance, mean of 5 seeds)\n");
	printf("%-9s %18s %18s %18s\n", "", "brightness v1/v2", "movement v1/v2", "grit v1/v2");
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		printf("%-9s", gen::typeName((gen::Type)t));
		for (int s = 0; s < 3; s++)
			printf("   %7.3f / %7.3f", effect(t, s, 1), effect(t, s, 2));
		printf("\n");
	}
	return 0;
}
