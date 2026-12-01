// Milestone 5 measurements: diversity presets and mutation modes.
//
//   preset_study
//
// 1. Each diversity preset applied to every bank of the default pack (random synthesis) and to a one-source pack
//    (every bank from one captured table, Moderate): accepted, unresolved, candidates, rejections by kind, time.
// 2. Distance from the source (the score Related's "furthest from the source" uses) for each mutation mode: the
//    distribution over 128 tables, to place Related's limit.
// No UI or file libraries. The source is a band-limited table built here (a saw morphing to a square with a moving
// formant), standing in for a captured editor table.
#include "quality.hpp"
#include "seeds.hpp"
#include "wavpak.hpp"

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <chrono>
#include <vector>

static snap::Snapshot editorLike() {
	std::vector<float> t;
	for (int w = 0; w < 32; w++) {
		double x = w / 31.0;
		std::vector<double> y(256, 0.0);
		double peak = 0;
		for (int n = 0; n < 256; n++) {
			for (int k = 1; k < 64; k++) {
				double saw = 1.0 / k, sq = (k % 2) ? 1.0 / k : 0.0;
				double formant = exp(-pow((k - (4 + 20 * x)) / 3.0, 2.0));
				y[n] += ((1 - x) * saw + x * sq + 0.4 * formant / k) * sin(2 * M_PI * k * n / 256.0);
			}
			peak = std::max(peak, fabs(y[n]));
		}
		for (int n = 0; n < 256; n++)
			t.push_back((float)(0.9 * y[n] / peak));
	}
	snap::Snapshot s;
	std::vector<snap::Issue> issues;
	snap::fromSamples(t, "Editor table", "Editor", &s, &issues);
	return s;
}

static double pct(std::vector<double> v, double p) {
	if (v.empty())
		return NAN;
	std::sort(v.begin(), v.end());
	return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))];
}

struct Result {
	int accepted = 0, failed = 0, candidates = 0, near = 0, exact = 0, far = 0, quality = 0, valid = 0;
	double ms = 0;
};

static Result run(const pak::PackProfile &p, const snap::Library &lib) {
	pak::CardImage empty;
	pak::Engine e(p, &lib, empty, pak::Request());
	Result r;
	if (!e.problems().empty()) {
		printf("  problem: %s\n", e.problems()[0].c_str());
		return r;
	}
	auto t0 = std::chrono::steady_clock::now();
	while (e.step()) {
	}
	r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	r.accepted = e.stats().accepted;
	r.failed = e.stats().failed;
	r.candidates = e.stats().candidates;
	for (int b = 0; b < 4; b++)
		for (int s = 0; s < 32; s++) {
			const pak::SlotOutcome &o = e.outcome(b, s);
			for (int k : o.rejectionKinds) {
				r.near += (k & pak::REJECT_NEAR) != 0;
				r.exact += (k & pak::REJECT_EXACT) != 0;
				r.far += (k & pak::REJECT_SOURCE_DISTANCE) != 0;
				r.quality += (k & pak::REJECT_STRUCTURAL) != 0;
			}
			r.valid += o.status == pak::SlotOutcome::FAILED && o.canAcceptBest();
		}
	return r;
}

int main() {
	snap::Library lib;
	int id = lib.add(editorLike());
	printf("1. Diversity presets (every bank set to the preset)\n");
	printf("%-28s %-9s %8s %10s %10s %6s %6s %6s %8s %8s %8s\n", "pack", "preset", "accepted", "unresolved", "(valid)",
		"cand.", "near", "exact", "far", "checks", "ms");
	for (int which = 0; which < 2; which++) {
		for (int preset = 0; preset < pak::DIVERSITY_CUSTOM; preset++) {
			pak::PackProfile p = pak::jungleDnbVol1();
			for (pak::BankProfile &b : p.banks) {
				if (which == 1) {
					b.source = pak::SOURCE;
					b.sourceId = id;
					b.mutation = pak::MODERATE;
				}
				b.diversityPreset = (pak::DiversityPreset)preset;
				pak::applyDiversityPreset(b.diversityPreset, &b.diversity);
			}
			Result r = run(p, lib);
			printf("%-28s %-9s %8d %10d %10d %6d %6d %6d %8d %8d %8.0f\n",
				which ? "one source, Moderate" : "Vol. 1 (random synthesis)",
				pak::diversityPresetName((pak::DiversityPreset)preset), r.accepted, r.failed, r.valid, r.candidates, r.near,
				r.exact, r.far, r.quality, r.ms);
		}
	}

	printf("\n2. Distance from the source by mutation mode (128 tables, one source, diversity Off)\n");
	// The reference: the source placed in a table unchanged
	evo::Mutation keep;
	keep.preservation = 1.f;
	keep.waves = 32;
	evo::Result base;
	std::vector<std::string> probs;
	evo::mutate(*lib.get(id), keep, &base, &probs);
	qa::Features ref = qa::analyse(base.table);
	printf("%-14s %8s %8s %8s %8s %8s %10s\n", "mode", "p10", "median", "p90", "max", "fail", "under 0.35");
	for (int mode = 0; mode < 6; mode++) {
		pak::PackProfile p = pak::jungleDnbVol1();
		for (pak::BankProfile &b : p.banks) {
			b.source = mode == 5 ? pak::HYBRID : pak::SOURCE;
			b.sourceId = id;
			b.mutation = (pak::MutationPreset)std::min(mode, 3);
			b.exactSource = false;
			b.diversityPreset = pak::DIVERSITY_OFF;
			pak::applyDiversityPreset(pak::DIVERSITY_OFF, &b.diversity);
		}
		pak::CardImage empty;
		pak::Engine e(p, &lib, empty, pak::Request());
		while (e.step()) {
		}
		std::vector<double> d;
		int under = 0;
		for (int b = 0; b < 4; b++)
			for (int s = 0; s < 32; s++)
				if (e.staged().slots[b][s].filled) {
					double x = qa::compare(qa::analyse(e.staged().slots[b][s].samples), ref).score;
					d.push_back(x);
					under += x <= 0.35;
				}
		static const char *names[6] = {"Subtle", "Moderate", "Aggressive", "Experimental", "", "Hybrid"};
		if (mode == 4)
			continue;
		printf("%-14s %8.3f %8.3f %8.3f %8.3f %8d %6d/%zu\n", names[mode], pct(d, 0.1), pct(d, 0.5), pct(d, 0.9),
			pct(d, 1.0), e.stats().failed, under, d.size());
	}
	return 0;
}
