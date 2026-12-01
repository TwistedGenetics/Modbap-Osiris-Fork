// Phase 2, P2-2: intelligent bank sorting (banksort.hpp). Exactness (every table kept, none lost or duplicated),
// locked and empty slots, determinism, undo/redo through the transaction, continuity on deliberately disordered
// banks, coherent landscapes refused or warned, harmonic ordering, and negative controls.

#include "banksort.hpp"
#include "landscape.hpp"
#include "quality.hpp"
#include "seeds.hpp"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

static int checks = 0, failures = 0;
#define CHECK(x) check((x), #x, __LINE__)
static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}

using bsort::N;

static uint64_t tableHash(const pak::CardSlot &s) {
	return s.filled ? qa::pcmHash(qa::canonicalPcm(s.samples)) ^ seeds::mix(std::hash<std::string>()(s.name + "|" + s.provenance)) : 0;
}

/** The multiset of tables (samples, name, provenance) in a bank */
static std::vector<uint64_t> contents(const pak::CardImage &c, int b) {
	std::vector<uint64_t> v;
	for (int i = 0; i < N; i++)
		if (c.slots[b][i].filled)
			v.push_back(tableHash(c.slots[b][i]));
	std::sort(v.begin(), v.end());
	return v;
}

/** A bank whose files are the columns (X) of a landscape, in their order, as independent tables (no xy provenance) */
static void bankFrom(const xy::Landscape &l, bool rows, pak::CardImage *c, int b, bool xyProvenance) {
	for (int f = 0; f < N; f++) {
		pak::CardSlot &s = c->slots[b][f];
		s.filled = true;
		s.waveCount = N;
		s.samples.resize((size_t)N * xy::WAVE);
		for (int w = 0; w < N; w++) {
			const float *src = rows ? l.wave(w, f) : l.wave(f, w);
			std::copy(src, src + xy::WAVE, s.samples.begin() + (size_t)w * xy::WAVE);
		}
		s.name = "T" + std::to_string(f + 1);
		s.provenance = xyProvenance ? "xy=1 file=" + std::to_string(f + 1) + " anchorWavesInFile=0" : "test file=" + std::to_string(f + 1);
	}
}

static void shuffle(pak::CardImage *c, int b, uint64_t seed) {
	pak::CardSlot tmp[N];
	for (int i = 0; i < N; i++)
		tmp[i] = c->slots[b][i];
	std::vector<int> perm(N);
	for (int i = 0; i < N; i++)
		perm[i] = i;
	for (int i = N - 1; i > 0; i--) {
		int j = (int)(seeds::mix(seeds::absorb(seed, (uint64_t)i)) % (uint64_t)(i + 1));
		std::swap(perm[i], perm[j]);
	}
	for (int i = 0; i < N; i++)
		c->slots[b][i] = tmp[perm[i]];
}

int main() {
	const uint64_t seed = 0x0123456789ABCDEFull;
	xy::Landscape l;
	xy::Profile p = xy::preset("Analogue Morph");
	xy::generate(p, seed, &l, nullptr);

	// A deliberately disordered bank of independent tables
	pak::CardImage card;
	bankFrom(l, false, &card, 1, false);
	pak::CardImage ordered = card;
	shuffle(&card, 1, 7);
	card.slots[1][9] = pak::CardSlot(); // an empty slot stays empty
	pak::CardImage start = card;
	bsort::Options o;
	o.mode = bsort::SMOOTH_XY;
	o.locked[0] = o.locked[17] = o.locked[31] = true;
	bsort::Result r = bsort::plan(card, 1, o), r2 = bsort::plan(card, 1, o);
	CHECK(!r.coherent && !r.refused && r.changed);
	CHECK(memcmp(r.order, r2.order, sizeof r.order) == 0); // deterministic
	bsort::Result trueOrder = bsort::plan(ordered, 1, o);
	printf("disordered bank, %s: neighbour distance %.2f -> %.2f (the unshuffled bank: %.2f); %d moved, %d fixed, %.0f ms\n",
		bsort::modeName(o.mode), r.costBefore, r.costAfter, trueOrder.costBefore, r.moved, r.fixed, r.milliseconds);
	CHECK(r.costAfter < 0.5 * r.costBefore); // continuity improves on a disordered bank
	pak::CardImage live = card;
	pak::Transaction t(live);
	pak::CardImage staged = live;
	CHECK(bsort::apply(r, 1, &staged) == r.moved);
	CHECK(contents(staged, 1) == contents(start, 1)); // every table kept exactly; none lost or duplicated
	for (int i : {0, 17, 31, 9})
		CHECK(tableHash(staged.slots[1][i]) == tableHash(start.slots[1][i])); // locked and empty slots in place
	CHECK(!staged.slots[1][9].filled);
	std::string err;
	uint64_t before = live.fingerprint();
	CHECK(t.commit(live, staged, &err));
	CHECK(t.undo(live, &err) && live.fingerprint() == before); // undo restores the original bank exactly
	CHECK(t.canRedo() && t.redo(live, &err) && live.fingerprint() == staged.fingerprint());
	CHECK(t.undo(live, &err) && live.fingerprint() == before);
	// sorting the sorted bank again changes nothing
	bsort::Result again = bsort::plan(staged, 1, o);
	CHECK(!again.changed);

	// Spectral similarity and the feature modes: exact, and monotone in their key
	for (int m = 0; m < bsort::MODE_COUNT; m++) {
		bsort::Options q;
		q.mode = (bsort::Mode)m;
		q.priorities.brightness = 1.f;
		q.priorities.rms = 0.5f;
		bsort::Result rm = bsort::plan(start, 1, q);
		pak::CardImage s2 = start;
		bsort::apply(rm, 1, &s2);
		CHECK(contents(s2, 1) == contents(start, 1));
		if (m == bsort::BRIGHTNESS || m == bsort::RMS || m == bsort::COMPLEXITY) {
			double prev = -1e300;
			bool mono = true;
			for (int i = 0; i < N; i++) {
				if (!s2.slots[1][i].filled)
					continue;
				bsort::TableFeatures f = bsort::features(s2.slots[1][i]);
				double v = m == bsort::BRIGHTNESS ? f.centroid : m == bsort::RMS ? f.rmsDb : f.entropy;
				mono = mono && v >= prev - 1e-9;
				prev = v;
			}
			CHECK(mono);
		}
		printf("  %-22s %.2f -> %.2f, moved %d\n", bsort::modeName(q.mode), rm.costBefore, rm.costAfter, rm.moved);
	}

	// A coherent landscape: refused by default; allowed explicitly, a degrading order is warned about
	pak::CardImage coh;
	bankFrom(l, false, &coh, 0, true);
	bsort::Options c;
	c.mode = bsort::BRIGHTNESS;
	bsort::Result rc = bsort::plan(coh, 0, c);
	CHECK(rc.coherent && rc.refused && !rc.changed);
	c.allowCoherent = true;
	c.mode = bsort::RMS;
	c.descending = true;
	rc = bsort::plan(coh, 0, c);
	bool warned = false;
	for (const std::string &n : rc.notes)
		warned = warned || n.find("degraded") != std::string::npos;
	CHECK(rc.coherent && (!rc.changed || rc.costAfter <= rc.costBefore || warned));
	// a coherent bank without xy provenance is recognised from its distances
	pak::CardImage coh2;
	bankFrom(l, false, &coh2, 0, false);
	c.allowCoherent = false;
	CHECK(bsort::plan(coh2, 0, c).coherent);
	// smooth-XY on the coherent bank (allowed) never makes it worse
	c.allowCoherent = true;
	c.mode = bsort::SMOOTH_XY;
	rc = bsort::plan(coh2, 0, c);
	CHECK(rc.costAfter <= rc.costBefore + 1e-9);

	// Harmonic ordering: ladder rungs (rows of the Harmonic Ladder landscape), shuffled, come back in rung order
	{
		xy::Profile hp = xy::preset("Harmonic Ladder");
		xy::Landscape hl;
		xy::generate(hp, seed, &hl, nullptr);
		pak::CardImage hc;
		bankFrom(hl, true, &hc, 2, false);
		shuffle(&hc, 2, 11);
		bsort::Options h;
		h.mode = bsort::HARMONIC_PITCH;
		bsort::Result rh = bsort::plan(hc, 2, h);
		bsort::apply(rh, 2, &hc);
		int prev = 0;
		bool rising = true;
		for (int i = 0; i < N; i++) {
			int m = bsort::features(hc.slots[2][i]).pitch;
			rising = rising && m >= prev;
			prev = m;
		}
		CHECK(rising && bsort::features(hc.slots[2][0]).pitch == 1 && bsort::features(hc.slots[2][31]).pitch == 8);
	}

	// Negative controls: the exactness check catches a duplicated table; anchor slots are protected
	{
		pak::CardImage bad = start;
		bad.slots[1][4] = bad.slots[1][5];
		CHECK(contents(bad, 1) != contents(start, 1));
		pak::CardImage an = start;
		an.slots[1][6].provenance = "xy=1 file=7 anchorWavesInFile=2";
		bsort::Options q;
		q.mode = bsort::BRIGHTNESS;
		bsort::Result ra = bsort::plan(an, 1, q);
		CHECK(ra.order[6] == 6);
		// noise tables: a lower number is reported, with the caution that it isn't a listening judgement
		pak::CardImage noise;
		for (int i = 0; i < N; i++) {
			pak::CardSlot &s = noise.slots[3][i];
			s.filled = true;
			s.waveCount = N;
			s.samples.resize((size_t)N * xy::WAVE);
			for (size_t k = 0; k < s.samples.size(); k++)
				s.samples[k] = (float)(0.8 * ((seeds::mix(seeds::absorb(i, k)) >> 40) / 8388608.0 - 1.0));
			s.name = "N" + std::to_string(i);
		}
		bsort::Result rn = bsort::plan(noise, 3, o);
		bool caution = false;
		for (const std::string &n : rn.notes)
			caution = caution || n.find("not a listening judgement") != std::string::npos;
		CHECK(caution);
		printf("noise bank (negative control): %.2f -> %.2f (random pairs %.2f)\n", rn.costBefore, rn.costAfter, rn.randomPairCost);
	}
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
