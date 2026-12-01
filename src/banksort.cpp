// Intelligent bank sorting (Phase 2, P2-2). See banksort.hpp and docs/phase2/ALGORITHMS.md section 10.

#include "banksort.hpp"

#include "landscape.hpp"

#include <math.h>
#include <stdio.h>
#include <time.h>

#include <algorithm>

namespace bsort {

const char *modeName(Mode m) {
	static const char *n[MODE_COUNT] = {"Spectral similarity", "Brightness", "Fundamental energy", "Harmonic complexity",
		"RMS", "Warm to bright", "Smooth XY transitions", "Harmonic pitch", "User priorities"};
	return m >= 0 && m < MODE_COUNT ? n[m] : "?";
}

namespace {

/** The table's waves, resampled to 32 (nearest wave), and their features */
struct Prepared {
	bool filled = false;
	std::vector<float> waves; // 32 x 256
	std::vector<xy::CellFeatures> f;
	std::vector<double> meanPower; // harmonics 1..127, averaged over the waves
	double meanEnergy = 0;
};

void prepare(const pak::CardSlot &s, Prepared *p) {
	p->filled = s.filled && s.waveCount > 0 && s.samples.size() >= (size_t)s.waveCount * xy::WAVE;
	if (!p->filled)
		return;
	p->waves.assign((size_t)N * xy::WAVE, 0.f);
	p->f.resize(N);
	p->meanPower.assign(xy::K + 1, 0.0);
	for (int w = 0; w < N; w++) {
		int src = s.waveCount == 1 ? 0 : (int)lround((double)w * (s.waveCount - 1) / (N - 1));
		std::copy(s.samples.begin() + (size_t)src * xy::WAVE, s.samples.begin() + (size_t)(src + 1) * xy::WAVE,
			p->waves.begin() + (size_t)w * xy::WAVE);
		p->f[w] = xy::analyseWave(&p->waves[(size_t)w * xy::WAVE]);
		for (int k = 1; k <= xy::K; k++)
			p->meanPower[k] += p->f[w].amp[k] * p->f[w].amp[k] / N;
	}
	for (int k = 1; k <= xy::K; k++)
		p->meanEnergy += p->meanPower[k];
}

double waveCost(const Prepared &a, const Prepared &b) {
	double s = 0;
	for (int w = 0; w < N; w++)
		s += xy::waveDistance(&a.waves[(size_t)w * xy::WAVE], &b.waves[(size_t)w * xy::WAVE], a.f[w], b.f[w]);
	return s / N;
}

double spectralCost(const Prepared &a, const Prepared &b) {
	// energy-weighted level difference of the average spectra, dB, plus the level difference
	double ma = 0, mb = 0;
	for (int k = 1; k <= xy::K; k++) {
		ma = std::max(ma, a.meanPower[k]);
		mb = std::max(mb, b.meanPower[k]);
	}
	double sum = 0, wsum = 0;
	for (int k = 1; k <= xy::K; k++) {
		double la = ma > 0 ? 10 * log10(std::max(a.meanPower[k] / ma, 1e-6)) : -60;
		double lb = mb > 0 ? 10 * log10(std::max(b.meanPower[k] / mb, 1e-6)) : -60;
		double w = std::max(a.meanEnergy > 0 ? a.meanPower[k] / a.meanEnergy : 0, b.meanEnergy > 0 ? b.meanPower[k] / b.meanEnergy : 0);
		sum += w * (la - lb) * (la - lb);
		wsum += w;
	}
	double rms = a.meanEnergy > 0 && b.meanEnergy > 0 ? fabs(10 * log10(a.meanEnergy / b.meanEnergy)) : 60.0;
	return (wsum > 0 ? sqrt(sum / wsum) : 0) + std::min(rms, 60.0);
}

double orderCost(const std::vector<std::vector<double>> &D, const int *order, const bool *filled) {
	double s = 0;
	int n = 0;
	for (int i = 0; i + 1 < N; i++) {
		int a = order[i], b = order[i + 1];
		if (!filled[a] || !filled[b])
			continue;
		s += D[a][b];
		n++;
	}
	return n ? s / n : 0;
}

} // namespace

TableFeatures features(const pak::CardSlot &s) {
	TableFeatures t;
	Prepared p;
	prepare(s, &p);
	t.filled = p.filled;
	if (!p.filled)
		return t;
	int pitchVotes[17] = {};
	double e = 0;
	for (int w = 0; w < N; w++) {
		const xy::CellFeatures &f = p.f[w];
		t.centroid += f.centroid / N;
		t.fundamental += f.fundamentalShare / N;
		t.entropy += f.entropy / N;
		t.hf += f.hfShare / N;
		e += f.energy;
		if (f.pitchMultiple >= 1 && f.pitchMultiple <= 16)
			pitchVotes[f.pitchMultiple]++;
	}
	t.rmsDb = e > 0 ? 10 * log10(e / N / 2) : -200;
	int best = 1;
	for (int m = 1; m <= 16; m++)
		if (pitchVotes[m] > pitchVotes[best])
			best = m;
	t.pitch = best;
	return t;
}

double tableDistance(const pak::CardSlot &a, const pak::CardSlot &b) {
	Prepared pa, pb;
	prepare(a, &pa);
	prepare(b, &pb);
	return pa.filled && pb.filled ? waveCost(pa, pb) : 0.0;
}

Result plan(const pak::CardImage &card, int bank, const Options &o) {
	clock_t t0 = clock();
	Result r;
	for (int i = 0; i < N; i++)
		r.order[i] = i;
	if (bank < 0 || bank >= pak::BANKS) {
		r.refused = true;
		r.notes.push_back("no such bank");
		return r;
	}
	const pak::CardSlot *slots = card.slots[bank];
	std::vector<Prepared> prep(N);
	bool filled[N], fixed[N];
	int filledCount = 0, xyCount = 0;
	for (int i = 0; i < N; i++) {
		prepare(slots[i], &prep[i]);
		filled[i] = prep[i].filled;
		filledCount += filled[i];
		xyCount += filled[i] && slots[i].provenance.compare(0, 3, "xy=") == 0;
		bool anchor = slots[i].provenance.find("anchorWavesInFile=") != std::string::npos &&
			slots[i].provenance.find("anchorWavesInFile=0") == std::string::npos;
		// empty slots stay empty, locked slots keep their table, and so do slots holding protected source waves
		fixed[i] = !filled[i] || o.locked[i] || (o.protectAnchors && anchor);
		r.fixed += filled[i] && fixed[i];
	}
	// distances
	std::vector<std::vector<double>> Dw(N, std::vector<double>(N, 0.0)), Ds(N, std::vector<double>(N, 0.0));
	double pairSum = 0;
	int pairs = 0;
	for (int i = 0; i < N; i++)
		for (int j = i + 1; j < N; j++) {
			if (!filled[i] || !filled[j])
				continue;
			Dw[i][j] = Dw[j][i] = waveCost(prep[i], prep[j]);
			Ds[i][j] = Ds[j][i] = spectralCost(prep[i], prep[j]);
			pairSum += Dw[i][j];
			pairs++;
		}
	r.randomPairCost = pairs ? pairSum / pairs : 0;
	r.costBefore = orderCost(Dw, r.order, filled);
	r.spectralBefore = orderCost(Ds, r.order, filled);
	r.coherent = filledCount >= 8 && (xyCount * 2 >= filledCount || (r.randomPairCost > 0 && r.costBefore < 0.35 * r.randomPairCost));
	char t[300];
	if (r.coherent) {
		snprintf(t, sizeof t, "This bank looks like a coherent landscape (%d of %d tables from OSIRIS INTELLIGENCE; neighbour "
			"distance %.2f against %.2f between random tables): sorting would break its spatial structure", xyCount,
			filledCount, r.costBefore, r.randomPairCost);
		r.notes.push_back(t);
		if (!o.allowCoherent) {
			r.refused = true;
			r.notes.push_back("Not sorted. Allow sorting coherent banks to do it anyway.");
			r.costAfter = r.costBefore;
			r.spectralAfter = r.spectralBefore;
			r.milliseconds = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
			return r;
		}
	}
	std::vector<int> movablePos, tables;
	for (int i = 0; i < N; i++)
		if (!fixed[i]) {
			movablePos.push_back(i);
			tables.push_back(i);
		}
	int order[N];
	for (int i = 0; i < N; i++)
		order[i] = i;
	if (o.mode == SPECTRAL || o.mode == SMOOTH_XY) {
		const std::vector<std::vector<double>> &D = o.mode == SPECTRAL ? Ds : Dw;
		double best = 1e300;
		int bestOrder[N];
		std::copy(order, order + N, bestOrder);
		// nearest-neighbour fills from every starting table, walking the slots in order (fixed tables included)
		for (size_t start = 0; start < tables.size(); start++) {
			int cand[N];
			std::copy(order, order + N, cand);
			std::vector<bool> used(N, false);
			bool first = true;
			for (int pos : movablePos) {
				int prev = pos > 0 && filled[cand[pos - 1]] ? cand[pos - 1] : -1;
				int pick = -1;
				if (first && prev < 0)
					pick = tables[start];
				else {
					double bd = 1e300;
					for (int t2 : tables)
						if (!used[t2]) {
							double d = prev >= 0 ? D[prev][t2] : (t2 == tables[start] ? -1.0 : 0.0);
							if (d < bd - 1e-12) {
								bd = d;
								pick = t2;
							}
						}
				}
				if (pick < 0 || used[pick])
					for (int t2 : tables)
						if (!used[t2]) {
							pick = t2;
							break;
						}
				used[pick] = true;
				cand[pos] = pick;
				first = false;
			}
			double c = orderCost(D, cand, filled);
			if (c < best - 1e-12) {
				best = c;
				std::copy(cand, cand + N, bestOrder);
			}
		}
		std::copy(bestOrder, bestOrder + N, order);
		// improvement: pairwise swaps and reversals of runs of movable slots, until nothing improves
		double cost = orderCost(D, order, filled);
		for (int pass = 0; pass < 200; pass++) {
			bool improved = false;
			for (size_t a = 0; a < movablePos.size(); a++)
				for (size_t b = a + 1; b < movablePos.size(); b++) {
					int pa = movablePos[a], pb = movablePos[b];
					std::swap(order[pa], order[pb]);
					double c = orderCost(D, order, filled);
					if (c < cost - 1e-12) {
						cost = c;
						improved = true;
					}
					else
						std::swap(order[pa], order[pb]);
					// reversal of the run pa..pb if every slot in it is movable
					bool run = true;
					for (int k = pa; k <= pb && run; k++)
						run = !fixed[k];
					if (run && pb - pa >= 2) {
						std::reverse(order + pa, order + pb + 1);
						c = orderCost(D, order, filled);
						if (c < cost - 1e-12) {
							cost = c;
							improved = true;
						}
						else
							std::reverse(order + pa, order + pb + 1);
					}
				}
			if (!improved)
				break;
		}
	}
	else {
		// feature modes: a key per table, sorted (ties by slot), placed into the movable slots in order
		std::vector<TableFeatures> tf(N);
		for (int i = 0; i < N; i++)
			tf[i] = features(slots[i]);
		// z-scores for the user mode
		auto z = [&](double TableFeatures::*m, double v) {
			double mean = 0, sd = 0;
			for (int t2 : tables)
				mean += tf[t2].*m / tables.size();
			for (int t2 : tables)
				sd += (tf[t2].*m - mean) * (tf[t2].*m - mean) / tables.size();
			sd = sqrt(sd);
			return sd > 0 ? (v - mean) / sd : 0.0;
		};
		std::vector<std::pair<double, int>> keyed;
		for (int t2 : tables) {
			const TableFeatures &f = tf[t2];
			double key = 0;
			switch (o.mode) {
				case BRIGHTNESS: key = f.centroid; break;
				case FUNDAMENTAL: key = -f.fundamental; break;
				case COMPLEXITY: key = f.entropy; break;
				case RMS: key = f.rmsDb; break;
				case WARM_TO_BRIGHT: key = f.centroid + 20.0 * f.hf; break;
				case HARMONIC_PITCH: key = f.pitch * 1000.0 + f.centroid; break;
				default: {
					const Priorities &p = o.priorities;
					key = p.brightness * z(&TableFeatures::centroid, f.centroid) +
						p.fundamental * -z(&TableFeatures::fundamental, f.fundamental) +
						p.complexity * z(&TableFeatures::entropy, f.entropy) + p.rms * z(&TableFeatures::rmsDb, f.rmsDb) +
						p.pitch * (f.pitch - 1) + p.hf * z(&TableFeatures::hf, f.hf);
				}
			}
			keyed.push_back(std::make_pair(o.descending ? -key : key, t2));
		}
		std::stable_sort(keyed.begin(), keyed.end(), [](const std::pair<double, int> &a, const std::pair<double, int> &b) {
			return a.first < b.first - 1e-12 || (fabs(a.first - b.first) <= 1e-12 && a.second < b.second);
		});
		for (size_t i = 0; i < movablePos.size(); i++)
			order[movablePos[i]] = keyed[i].second;
	}
	r.costAfter = orderCost(Dw, order, filled);
	r.spectralAfter = orderCost(Ds, order, filled);
	bool different = false;
	for (int i = 0; i < N; i++)
		different = different || order[i] != i;
	bool seriation = o.mode == SPECTRAL || o.mode == SMOOTH_XY;
	double before = o.mode == SPECTRAL ? r.spectralBefore : r.costBefore, after = o.mode == SPECTRAL ? r.spectralAfter : r.costAfter;
	if (seriation && after >= before - 1e-9) {
		r.notes.push_back("No order with less distance between neighbours was found: the bank is left as it is");
		different = false;
		r.costAfter = r.costBefore;
		r.spectralAfter = r.spectralBefore;
	}
	if (!different) {
		r.refused = !r.coherent || o.allowCoherent ? r.refused : true;
		r.changed = false;
	}
	else {
		std::copy(order, order + N, r.order);
		r.changed = true;
		for (int i = 0; i < N; i++)
			r.moved += r.order[i] != i;
		if (r.coherent && r.costAfter > r.costBefore + 1e-9) {
			snprintf(t, sizeof t, "Warning: this order makes neighbouring tables less alike (%.2f -> %.2f): the landscape's "
				"structure is degraded", r.costBefore, r.costAfter);
			r.notes.push_back(t);
		}
	}
	snprintf(t, sizeof t, "%s: neighbour distance %.2f -> %.2f (wave by wave), %.2f -> %.2f (average spectra); %d tables "
		"moved, %d kept in place. A numerical distance, not a listening judgement.", modeName(o.mode), r.costBefore,
		r.costAfter, r.spectralBefore, r.spectralAfter, r.moved, r.fixed);
	r.notes.push_back(t);
	r.milliseconds = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
	return r;
}

int apply(const Result &r, int bank, pak::CardImage *card) {
	if (!r.changed || bank < 0 || bank >= pak::BANKS)
		return 0;
	pak::CardSlot old[N];
	for (int i = 0; i < N; i++)
		old[i] = card->slots[bank][i];
	int moved = 0;
	for (int i = 0; i < N; i++) {
		card->slots[bank][i] = old[r.order[i]];
		moved += r.order[i] != i;
	}
	return moved;
}

} // namespace bsort
