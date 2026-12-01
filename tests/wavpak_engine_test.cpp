// WavPak bank generation, quality and diversity, staging (WavPak Phase 1, items 12-14). No UI, audio or file
// libraries: the osiris::Card adapter and the exporter's PCM are tested in pcm_test.cpp (Mac).
//
//   make build/wavpak_engine_test && ./build/wavpak_engine_test

#include "quality.hpp"
#include "seeds.hpp"
#include "wavpak.hpp"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <vector>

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

static const int N = 256;

static void run(pak::Engine &e) {
	while (e.step()) {
	}
}

/** A smaller pack for tests that don't need 128 tables: 8 tables per bank, counts scaled to match */
static pak::PackProfile smallPack() {
	pak::PackProfile p = pak::jungleDnbVol1();
	for (pak::BankProfile &b : p.banks) {
		b.tables = 8;
		int left = 8;
		for (size_t i = 0; i < b.recipes.size(); i++) {
			int n = i + 1 == b.recipes.size() ? left : std::min(left, std::max(1, b.recipes[i].count / 4));
			b.recipes[i].count = n;
			left -= n;
		}
		b.recipes.erase(std::remove_if(b.recipes.begin(), b.recipes.end(),
			[](const pak::Recipe &r) { return r.count == 0; }), b.recipes.end());
	}
	return p;
}

static bool sameBank(const pak::CardImage &a, const pak::CardImage &b, int bank) {
	for (int s = 0; s < pak::SLOTS; s++) {
		const pak::CardSlot &x = a.slots[bank][s], &y = b.slots[bank][s];
		if (x.filled != y.filled || x.samples != y.samples || x.name != y.name || x.provenance != y.provenance)
			return false;
	}
	return true;
}

static snap::Snapshot sawSource(const char *name, int waves, double darken) {
	std::vector<float> t;
	for (int w = 0; w < waves; w++) {
		double peak = 0.0;
		std::vector<double> y(N, 0.0);
		for (int n = 0; n < N; n++) {
			for (int k = 1; k < 100; k++)
				y[n] += sin(2.0 * M_PI * k * n / N) / k / (1.0 + pow(k / (50.0 - darken * w), 4.0));
			peak = fmax(peak, fabs(y[n]));
		}
		for (int n = 0; n < N; n++)
			t.push_back((float)(0.9 * y[n] / peak));
	}
	snap::Snapshot s;
	std::vector<snap::Issue> issues;
	snap::fromSamples(t, name, "test", &s, &issues);
	return s;
}

// ---------------------------------------------------------------------------------------------------------------------

static void testDefaultProfile() {
	// Exact counts from the specification, section 7
	pak::PackProfile p = pak::jungleDnbVol1();
	const std::map<std::string, int> expected[4] = {
		{{"Reese", 10}, {"Neuro", 8}, {"Talking", 6}, {"Wobble", 4}, {"Sub", 4}},
		{{"Hoover", 8}, {"Acid", 8}, {"Stab", 6}, {"Sync", 4}, {"Fold", 4}, {"Warm", 2}},
		{{"Bell", 8}, {"Glassy", 6}, {"Fold", 6}, {"Neuro", 4}, {"Sync", 4}, {"Pluck", 4}},
		{{"Evolving", 10}, {"Strings", 6}, {"Choir", 6}, {"Warm", 6}, {"Glassy", 4}},
	};
	const char *names[4] = {"Dark Bass", "Old School & Analogue", "Digital & Metallic", "Atmospheric & Organic"};
	for (int b = 0; b < 4; b++) {
		std::vector<pak::SlotPlan> plan = pak::planBank(p, b);
		std::map<std::string, int> got;
		for (const pak::SlotPlan &s : plan)
			got[gen::typeName(s.recipe)]++;
		CHECK(plan.size() == 32 && got == expected[b] && p.banks[b].name == names[b]);
		// Shuffled: not simply in recipe order
		bool inOrder = true;
		for (size_t i = 1; i < plan.size(); i++)
			inOrder = inOrder && plan[i].recipe >= plan[i - 1].recipe;
		CHECK(!inOrder);
		// Latin hypercube: within each recipe, each dimension's strata are a permutation
		std::map<int, std::vector<int>> strata[7];
		for (const pak::SlotPlan &s : plan)
			for (int d = 0; d < 7; d++)
				strata[d][s.recipe].push_back(s.stratum[d]);
		bool latin = true;
		for (int d = 0; d < 7; d++)
			for (auto &e : strata[d]) {
				std::vector<int> v = e.second;
				std::sort(v.begin(), v.end());
				for (size_t i = 0; i < v.size(); i++)
					latin = latin && v[i] == (int)i;
			}
		CHECK(latin);
	}
	// The plan depends on the seed and the bank, nothing else
	pak::PackProfile q = p;
	q.banks[1].recipes[0].count = 7;
	q.banks[1].recipes[1].count = 9; // bank B changed: bank A's plan is not
	std::vector<pak::SlotPlan> a1 = pak::planBank(p, 0), a2 = pak::planBank(q, 0);
	bool same = a1.size() == a2.size();
	for (size_t i = 0; same && i < a1.size(); i++)
		same = a1[i].recipe == a2[i].recipe && memcmp(a1[i].stratum, a2[i].stratum, sizeof(a1[i].stratum)) == 0;
	CHECK(same);
	// Unshuffled keeps the listed order
	q = p;
	q.banks[0].shuffle = false;
	std::vector<pak::SlotPlan> ordered = pak::planBank(q, 0);
	CHECK(ordered[0].recipe == gen::REESE && ordered[9].recipe == gen::REESE && ordered[10].recipe == gen::NEURO &&
		ordered[31].recipe == gen::SUB);
	// Every starting profile is valid and plans 32 tables
	int good = 0;
	for (const std::string &name : pak::bankProfileNames()) {
		pak::BankProfile b = pak::bankProfile(name);
		pak::PackProfile one;
		one.banks[0] = b;
		good += pak::validate(b, nullptr).empty() && pak::planBank(one, 0).size() == 32;
	}
	printf("profiles: %d of %zu starting profiles valid\n", good, pak::bankProfileNames().size());
	CHECK(good == (int)pak::bankProfileNames().size());
}

static void testWeighted() {
	// Weights apportioned by systematic sampling: every recipe within one of its exact share
	pak::PackProfile p;
	p.masterSeed = 99;
	pak::BankProfile &b = p.banks[0];
	b.exactCounts = false;
	b.tables = 32;
	float weights[] = {5.f, 3.f, 1.5f, 0.5f};
	gen::Type types[] = {gen::REESE, gen::HOOVER, gen::BELL, gen::CHOIR};
	for (int i = 0; i < 4; i++) {
		pak::Recipe r = pak::recipeDefaults(types[i]);
		r.weight = weights[i];
		b.recipes.push_back(r);
	}
	bool within = true;
	for (uint64_t seed = 1; seed <= 50; seed++) {
		p.masterSeed = seed;
		std::map<int, int> got;
		for (const pak::SlotPlan &s : pak::planBank(p, 0))
			got[s.recipe]++;
		for (int i = 0; i < 4; i++)
			within = within && fabs(got[types[i]] - 32.0 * weights[i] / 10.0) < 1.0 + 1e-9;
	}
	CHECK(within);
	// Bad configurations are reported, not guessed
	pak::BankProfile bad = pak::jungleDnbVol1().banks[0];
	bad.recipes[0].count = 9; // 31 tables
	CHECK(!pak::validate(bad, nullptr).empty());
	bad = pak::jungleDnbVol1().banks[0];
	bad.source = pak::SOURCE;
	bad.sourceId = 5; // no such source
	CHECK(!pak::validate(bad, nullptr).empty());
}

static void testDeterminismAndIndependence() {
	pak::PackProfile p = smallPack();
	pak::CardImage empty;
	pak::Request all;
	pak::Engine a(p, nullptr, empty, all), b(p, nullptr, empty, all);
	run(a);
	run(b);
	CHECK(a.problems().empty());
	CHECK(a.staged().fingerprint() == b.staged().fingerprint());
	CHECK(a.stats().accepted == b.stats().accepted && a.stats().candidates == b.stats().candidates);
	printf("determinism: small pack %d tables, %d candidates, %d accepted, %d failed\n", a.stats().requested,
		a.stats().candidates, a.stats().accepted, a.stats().failed);

	// Bank C alone, from the empty card, is exactly the full pack's bank C; nothing else is made
	pak::Request onlyC;
	for (int i = 0; i < 4; i++)
		onlyC.banks[i] = i == 2;
	pak::Engine c(p, nullptr, empty, onlyC);
	run(c);
	CHECK(sameBank(c.staged(), a.staged(), 2));
	CHECK(sameBank(c.staged(), empty, 0) && sameBank(c.staged(), empty, 1) && sameBank(c.staged(), empty, 3));
	// Regenerating bank C on the full card changes only bank C
	pak::PackProfile q = p;
	q.masterSeed ^= 0xFF;
	pak::Engine c2(q, nullptr, a.staged(), onlyC);
	run(c2);
	CHECK(!sameBank(c2.staged(), a.staged(), 2));
	CHECK(sameBank(c2.staged(), a.staged(), 0) && sameBank(c2.staged(), a.staged(), 1) &&
		sameBank(c2.staged(), a.staged(), 3));

	// One slot regenerated: only that slot changes, and a regeneration count gives a new table each time
	pak::Request one;
	one.fill = pak::Request::SELECTED_SLOTS;
	one.slots[1][4] = true;
	one.regeneration[1][4] = 1;
	pak::Engine s(p, nullptr, a.staged(), one);
	run(s);
	bool othersSame = true;
	for (int bk = 0; bk < 4; bk++)
		for (int sl = 0; sl < pak::SLOTS; sl++)
			if (!(bk == 1 && sl == 4))
				othersSame = othersSame && s.staged().slots[bk][sl].samples == a.staged().slots[bk][sl].samples;
	CHECK(othersSame);
	CHECK(s.staged().slots[1][4].samples != a.staged().slots[1][4].samples && s.staged().slots[1][4].filled);
	pak::Engine s2(p, nullptr, a.staged(), one);
	run(s2);
	CHECK(s2.staged().slots[1][4].samples == s.staged().slots[1][4].samples); // deterministic

	// Every table's provenance carries what's needed to make it again
	const std::string &prov = a.staged().slots[0][0].provenance;
	CHECK(prov.find("master=" + seeds::toHex(p.masterSeed)) != std::string::npos && prov.find("bank=A") != std::string::npos &&
		prov.find("slot=1") != std::string::npos && prov.find("seed=") != std::string::npos);
}

static void testSources() {
	snap::Library lib;
	int one = lib.add(sawSource("Saw", 3, 8.0));
	pak::PackProfile p = smallPack();
	// One captured source for all four banks (128 tables from one source, here 32)
	for (pak::BankProfile &b : p.banks) {
		b.source = pak::SOURCE;
		b.sourceId = one;
	}
	pak::CardImage empty;
	pak::Engine e(p, &lib, empty, pak::Request());
	for (const std::string &x : e.problems())
		printf("  problem: %s\n", x.c_str());
	run(e);
	std::string parent = "parent=" + seeds::toHex(lib.get(one)->fingerprint);
	int fromSource = 0;
	for (int b = 0; b < 4; b++)
		for (int s = 0; s < 8; s++)
			fromSource += e.staged().slots[b][s].provenance.find(parent) != std::string::npos;
	printf("sources: one source, %d of 32 tables from it (%d candidates, %d failed)\n", fromSource, e.stats().candidates,
		e.stats().failed);
	CHECK(fromSource + e.stats().failed == 32 && e.stats().failed <= 2);

	// Four independent sources, one per bank, in different modes: mutation, hybrid, mixed, exact
	int ids[4] = {lib.add(sawSource("A", 1, 0.0)), lib.add(sawSource("B", 4, 6.0)), lib.add(sawSource("C", 2, 12.0)),
		lib.add(sawSource("D", 3, 3.0))};
	pak::PackProfile m = smallPack();
	for (int b = 0; b < 4; b++)
		m.banks[b].sourceId = ids[b];
	m.banks[0].source = pak::SOURCE;
	m.banks[1].source = pak::HYBRID;
	m.banks[2].source = pak::MIXED;
	m.banks[2].sourceCount = 3;
	m.banks[2].recipes = {pak::recipeDefaults(gen::BELL), pak::recipeDefaults(gen::PLUCK)};
	m.banks[2].recipes[0].count = 3;
	m.banks[2].recipes[1].count = 2;
	m.banks[3].source = pak::SOURCE;
	m.banks[3].exactSource = true;
	m.banks[3].tables = 2;
	pak::Engine e2(m, &lib, empty, pak::Request());
	for (const std::string &x : e2.problems())
		printf("  problem: %s\n", x.c_str());
	run(e2);
	CHECK(e2.problems().empty());
	auto count = [&](int b, const char *what) {
		int n = 0;
		for (int s = 0; s < pak::SLOTS; s++)
			n += e2.staged().slots[b][s].provenance.find(what) != std::string::npos;
		return n;
	};
	bool parents = true;
	for (int b = 0; b < 3; b++) {
		std::string pa = "parent=" + seeds::toHex(lib.get(ids[b])->fingerprint);
		for (int s = 0; s < pak::SLOTS; s++)
			if (e2.staged().slots[b][s].provenance.find("kind=synth") == std::string::npos &&
				e2.staged().slots[b][s].filled)
				parents = parents && e2.staged().slots[b][s].provenance.find(pa) != std::string::npos;
	}
	printf("sources: four sources: A %d mutation, B %d hybrid, C %d mutation + %d synthesis, D %d exact\n",
		count(0, "kind=mutation"), count(1, "kind=hybrid"), count(2, "kind=mutation"), count(2, "kind=synth"),
		count(3, "kind=mutation"));
	CHECK(parents);
	CHECK(count(1, "kind=hybrid") + e2.stats().bank[1].failed == 8);
	CHECK(count(2, "kind=mutation") == 3 && count(2, "kind=synth") == 5);
	// Exact source: the source itself, both slots, duplicates kept with a warning (exact-source mode wins)
	const snap::Snapshot *d = lib.get(ids[3]);
	evo::Mutation keep;
	keep.preservation = 1.f;
	evo::Result base;
	std::vector<std::string> probs;
	evo::mutate(*d, keep, &base, &probs);
	CHECK(e2.staged().slots[3][0].samples == base.table && e2.staged().slots[3][1].samples == base.table);
	CHECK(e2.stats().bank[3].exactDuplicates == 1 && e2.stats().bank[3].failed == 0);
	// Individual mutation settings (M3-4): a custom bank with only the fold on differs from the preset bank, and says so
	pak::PackProfile cm = m;
	cm.banks[0].customMutation = true;
	for (float &v : cm.banks[0].custom)
		v = 0.f;
	cm.banks[0].custom[6] = 0.8f;
	pak::Request onlyA;
	onlyA.banks[1] = onlyA.banks[2] = onlyA.banks[3] = false;
	pak::Engine ce(cm, &lib, empty, onlyA);
	run(ce);
	CHECK(ce.staged().slots[0][0].samples != e2.staged().slots[0][0].samples &&
		ce.staged().slots[0][0].provenance.find("preset=custom") != std::string::npos &&
		ce.staged().slots[0][0].provenance.find("ops=0.000,0.000,0.000,0.000,0.000,0.000,") != std::string::npos);
	// The sources themselves never change
	CHECK(snap::validate(*lib.get(ids[1])).empty() || !snap::hasErrors(snap::validate(*lib.get(ids[1]))));
}

static void testDuplicatesAndRetries() {
	pak::PackProfile p = smallPack();
	pak::Request onlyA;
	onlyA.banks[1] = onlyA.banks[2] = onlyA.banks[3] = false;
	pak::CardImage empty;
	pak::Engine first(p, nullptr, empty, onlyA);
	run(first);
	// Put slot A1's table into slot A2 too, then regenerate only A1: its first candidate is the same table as A1 was,
	// which now also sits in A2, so it's an exact duplicate (by exported PCM) and is retried
	pak::CardImage card = first.staged();
	card.slots[0][1] = card.slots[0][0];
	pak::Request a1;
	a1.fill = pak::Request::SELECTED_SLOTS;
	a1.slots[0][0] = true;
	pak::Engine e(p, nullptr, card, a1);
	run(e);
	const pak::SlotOutcome &o = e.outcome(0, 0);
	printf("duplicates: A1 again, attempts %d, first rejection: %s\n", o.attempts,
		o.rejections.empty() ? "-" : o.rejections[0].c_str());
	CHECK(o.status == pak::SlotOutcome::ACCEPTED && o.attempts >= 2);
	CHECK(!o.rejections.empty() && o.rejections[0].find("exact duplicate") != std::string::npos);
	CHECK(e.stats().exactDuplicates >= 1 && e.stats().retries >= 1);
	CHECK(e.staged().slots[0][0].samples != card.slots[0][0].samples);

	// Exact duplicates are judged on exported PCM: a difference below half a 16-bit step is still a duplicate
	// (samples placed on 16-bit steps first, so a shift of a tenth of a step can't cross a rounding boundary)
	std::vector<float> t = card.slots[0][0].samples, u;
	for (float &x : t)
		x = qa::toPcm(x) / 32768.f;
	u = t;
	for (float &x : u)
		x += 0.1f / 32768.f; // still inside the same 16-bit step (a floor)
	CHECK(qa::compare(qa::analyse(t), qa::analyse(u)).exact);
	u[100] += 3.0f / 32768.f;
	CHECK(!qa::compare(qa::analyse(t), qa::analyse(u)).exact);

	// Bounded retries: a requirement nothing meets fails every slot after exactly maxAttempts candidates, leaves the
	// staged slot as it was, and is reported; the user can accept the best candidate explicitly
	pak::PackProfile impossible = smallPack();
	impossible.banks[0].quality.rmsStepMaxDb = -1.0;
	impossible.banks[0].maxAttempts = 3;
	pak::Engine f(impossible, nullptr, card, onlyA);
	run(f);
	CHECK(f.stats().bank[0].failed == 8 && f.stats().bank[0].candidates == 24 && f.stats().bank[0].accepted == 0);
	CHECK(sameBank(f.staged(), card, 0));
	CHECK(!f.stats().warnings.empty());
	// Milestone 5: a candidate that failed a signal check is never offered: nothing to accept
	pak::Engine g(impossible, nullptr, card, onlyA);
	run(g);
	CHECK(!g.outcome(0, 3).canAcceptBest() && !g.acceptBest(0, 3) && sameBank(g.staged(), card, 0));
	CHECK(g.outcome(0, 3).structuralFailures == 3 && g.outcome(0, 3).similarityRejections == 0 &&
		g.outcome(0, 3).kinds() == pak::REJECT_QUALITY);
	CHECK(g.stats().accepted == 0 && g.stats().failed == 8);
	// A slot rejected only for similarity keeps its best structurally valid candidate, which the user can accept
	pak::PackProfile similar = smallPack();
	similar.banks[0].diversity.nearScore = 100.0; // everything counts as near
	similar.banks[0].diversity.nearCorrelation = -2.0;
	similar.banks[0].maxAttempts = 2;
	pak::Engine sim(similar, nullptr, empty, onlyA);
	run(sim);
	const pak::SlotOutcome &o3 = sim.outcome(0, 3);
	CHECK(sim.outcome(0, 0).status == pak::SlotOutcome::ACCEPTED && o3.status == pak::SlotOutcome::FAILED);
	CHECK(o3.kinds() == pak::REJECT_NEAR && o3.similarityRejections == 2 && o3.structuralFailures == 0 &&
		o3.canAcceptBest());
	CHECK(sim.acceptBest(0, 3) && sim.staged().slots[0][3].provenance.find("user-override") != std::string::npos);
	CHECK(sim.stats().accepted == 2 && sim.stats().failed == 6);

	// Near-duplicate diagnostics: every generated table's nearest neighbour is reported; identical banks are flagged
	snap::Library lib;
	int id = lib.add(sawSource("Same", 2, 5.0));
	pak::PackProfile same = smallPack();
	for (int b = 0; b < 2; b++) {
		same.banks[b].source = pak::SOURCE;
		same.banks[b].sourceId = id;
		same.banks[b].exactSource = true;
		same.banks[b].tables = 1;
	}
	same.banks[2].enabled = same.banks[3].enabled = false;
	pak::Engine h(same, &lib, empty, pak::Request());
	run(h);
	bool flagged = false;
	for (const std::string &w : h.stats().warnings)
		flagged = flagged || w.find("identical to one in bank B") != std::string::npos;
	CHECK(flagged && h.stats().nearestScores.size() == 2 && h.stats().nearestScores[0] == 0.0);
}

static void testProtectionAndTransactions() {
	pak::PackProfile p = smallPack();
	pak::CardImage live;
	// Something already on the card: two filled slots in bank A, one in bank D
	live.slots[0][1].filled = true;
	live.slots[0][1].name = "Mine";
	live.slots[0][1].samples.assign(32 * N, 0.25f);
	live.slots[0][1].waveCount = 32;
	live.slots[0][5] = live.slots[0][1];
	live.slots[3][0] = live.slots[0][1];
	const uint64_t before = live.fingerprint();

	// Empty-slots-only keeps both; locks and a disabled bank are left alone
	pak::Request req;
	req.fill = pak::Request::EMPTY_ONLY;
	req.locked[0][2] = true;
	p.banks[2].enabled = false;
	pak::Engine e(p, nullptr, live, req);
	run(e);
	const pak::CardImage &st = e.staged();
	CHECK(st.slots[0][1].name == "Mine" && st.slots[0][5].name == "Mine" && st.slots[3][0].name == "Mine");
	CHECK(!st.slots[0][2].filled);                // locked and empty: still empty
	CHECK(sameBank(st, live, 2));                 // disabled
	CHECK(st.slots[0][0].filled && st.slots[0][3].filled && st.slots[1][0].filled);
	CHECK(live.fingerprint() == before);          // the live card hasn't changed at all

	// Replace: existing content replaced except where locked
	pak::Request rep;
	rep.locked[0][1] = true;
	pak::Engine r(p, nullptr, live, rep);
	run(r);
	CHECK(r.staged().slots[0][1].name == "Mine" && r.staged().slots[0][5].name != "Mine");

	// Commit and undo
	pak::Transaction t(live);
	std::string error;
	CHECK(t.commit(live, e.staged(), &error) && live.fingerprint() == e.staged().fingerprint());
	CHECK(t.canUndo() && t.undo(live, &error) && live.fingerprint() == before && !t.canUndo());

	// A commit refuses if the card changed during generation; an undo refuses if it changed after the commit
	pak::Transaction stale(live);
	live.pack[0] = "Edited meanwhile";
	CHECK(!stale.commit(live, e.staged(), &error) && live.pack[0] == "Edited meanwhile");
	pak::Transaction t2(live);
	CHECK(t2.commit(live, e.staged(), &error));
	live.slots[1][1].name = "Renamed after";
	CHECK(!t2.undo(live, &error) && live.slots[1][1].name == "Renamed after");

	// Cancellation: stop part-way, nothing reaches the live card (rollback is not committing)
	pak::CardImage live2;
	const uint64_t before2 = live2.fingerprint();
	pak::Transaction t3(live2);
	pak::Engine c(p, nullptr, live2, pak::Request());
	for (int i = 0; i < 5; i++)
		c.step();
	c.cancel();
	CHECK(!c.step() && c.finished() && c.cancelled() && live2.fingerprint() == before2 && !t3.canUndo());
	// Failure: a configuration problem stops it before anything is made
	pak::PackProfile broken = smallPack();
	broken.banks[1].recipes[0].count += 5;
	pak::Engine b(broken, nullptr, live2, pak::Request());
	CHECK(!b.problems().empty() && !b.step() && b.staged().fingerprint() == before2);
}

static void testQualityChecks() {
	gen::Params q = gen::defaults(gen::HOOVER);
	q.version = 2;
	std::vector<float> good = gen::generate(q);
	qa::Requirements r;
	CHECK(!qa::failed(qa::check(qa::analyse(good), r)));
	auto fails = [&](std::vector<float> t, const qa::Requirements &req, const char *which) {
		for (const qa::Finding &f : qa::check(qa::analyse(t), req))
			if (f.severity == qa::Finding::FAIL && f.check == which)
				return true;
		return false;
	};
	std::vector<float> t = good;
	t.resize(31 * N);
	CHECK(fails(t, r, "structure"));
	t = good;
	t[7] = NAN;
	CHECK(fails(t, r, "finite"));
	t = good;
	t[7] = 1.2f;
	CHECK(fails(t, r, "clipping"));
	t = good;
	for (int i = 0; i < N; i++)
		t[5 * N + i] = 0.f;
	CHECK(fails(t, r, "silence"));
	t = good;
	for (float &x : t)
		x = x * 0.9f + 0.01f;
	CHECK(fails(t, r, "dc"));
	qa::Requirements narrow = r;
	narrow.bandwidth = 16;
	CHECK(fails(good, narrow, "bandwidth"));
	q.bandwidth = 16;
	CHECK(!fails(gen::generate(q), narrow, "bandwidth"));
	narrow.vintage = true;
	CHECK(!fails(good, narrow, "bandwidth")); // vintage: reported as a warning instead
	// PCM: full scale both ways, and the hash follows the samples
	// PCM as libsndfile writes it: a floor at 16 bits after scaling by 32768
	CHECK(qa::toPcm(1.f) == 32767 && qa::toPcm(-1.f) == -32768 && qa::toPcm(2.f) == 32767 && qa::toPcm(-2.f) == -32768);
	CHECK(qa::toPcm(0.9f / 32768.f) == 0 && qa::toPcm(1.f / 32768.f) == 1 && qa::toPcm(-1e-9f) == -1 &&
		qa::toPcm(-1.f / 32768.f) == -1 && qa::toPcm(0.f) == 0);
	CHECK(qa::pcmHash(qa::canonicalPcm(good)) == qa::analyse(good).hash);
	// Similarity: a table against itself is 0, against a different recipe clearly not
	qa::Features a = qa::analyse(good), b = qa::analyse(gen::generate(gen::defaults(gen::CHOIR)));
	CHECK(qa::compare(a, a).exact && qa::compare(a, a).score < 1e-5); // rounding (-ffast-math reorders the sums)
	qa::Similarity s = qa::compare(a, b);
	printf("quality: Hoover against Choir: spectral %.3f, aligned correlation %.3f, score %.3f\n", s.spectral,
		s.correlation, s.score);
	CHECK(s.score > 0.2 && !qa::nearDuplicate(s, qa::DiversitySettings()));
}

static void testProfiles() {
	pak::PackProfile p = pak::jungleDnbVol1();
	p.banks[1].motions = {gen::PING_PONG, gen::STEPPED};
	p.banks[2].source = pak::MIXED;
	p.banks[2].sourceCount = 4;
	p.crossBankDiversity = true;
	p.banks[3].customMutation = true;
	p.banks[3].custom[6] = 0.9f;
	std::string text = pak::saveProfile(p);
	pak::PackProfile back;
	std::string error;
	CHECK(pak::loadProfile(text, &back, &error));
	CHECK(pak::saveProfile(back) == text && back.masterSeed == p.masterSeed && back.banks[2].sourceCount == 4);
	CHECK(back.name == p.name && back.banks[3].name == "Atmospheric & Organic" && back.banks[1].motions.size() == 2);
	CHECK(back.banks[3].customMutation && back.banks[3].custom[6] == 0.9f && !back.banks[0].customMutation);
	// Same profile, same plans
	bool same = true;
	for (int b = 0; b < 4; b++) {
		std::vector<pak::SlotPlan> x = pak::planBank(p, b), y = pak::planBank(back, b);
		same = same && x.size() == y.size();
		for (size_t i = 0; same && i < x.size(); i++)
			same = x[i].recipe == y[i].recipe && x[i].kind == y[i].kind;
	}
	CHECK(same);
	pak::BankProfile bp = pak::bankProfile("Neurofunk"), bb;
	CHECK(pak::loadBankProfile(pak::saveBankProfile(bp), &bb, &error) && pak::saveBankProfile(bb) == pak::saveBankProfile(bp));
	// Errors are reported with the line
	CHECK(!pak::loadProfile("hello", &back, &error));
	std::string typo = text;
	typo.replace(typo.find("tables 32"), 9, "tablez 32");
	CHECK(!pak::loadProfile(typo, &back, &error) && error.find("tablez") != std::string::npos);
	CHECK(!pak::loadProfile(text.substr(0, text.size() - 4), &back, &error));
}

/** Milestone 5: the new bank settings reach the mutation engine; presets; staying close to the source */
static void testMilestone5() {
	snap::Library lib;
	int id = lib.add(sawSource("Saw", 3, 8.0));
	pak::PackProfile p = smallPack();
	pak::Request onlyA;
	onlyA.banks[1] = onlyA.banks[2] = onlyA.banks[3] = false;
	pak::CardImage empty;
	pak::BankProfile &a = p.banks[0];
	a.source = pak::SOURCE;
	a.sourceId = id;
	a.tables = 4;
	pak::Engine base(p, &lib, empty, onlyA);
	run(base);
	// Each setting changes the tables (a control that changes nothing would be decorative)
	auto differs = [&](void (*change)(pak::BankProfile &)) {
		pak::PackProfile q = p;
		change(q.banks[0]);
		pak::Engine e(q, &lib, empty, onlyA);
		run(e);
		return e.problems().empty() && !sameBank(e.staged(), base.staged(), 0);
	};
	CHECK(differs([](pak::BankProfile &b) { b.mutation = pak::EXPERIMENTAL; }));
	CHECK(differs([](pak::BankProfile &b) { b.protectedHarmonics = {2, 3, 4, 5}; }));
	CHECK(differs([](pak::BankProfile &b) { b.gain = evo::Mutation::NORMALISED; }));
	CHECK(differs([](pak::BankProfile &b) { b.protectFundamental = false; }));
	CHECK(differs([](pak::BankProfile &b) { b.bandwidth = 24; b.preservation = {0.f, 0.f}; }));
	CHECK(pak::bankMutation(p.banks[0]).gain == evo::Mutation::SOURCE_LEVEL);
	pak::BankProfile e = p.banks[0];
	e.mutation = pak::EXPERIMENTAL;
	e.protectedHarmonics = {3, 7};
	e.protectKeyframes = true;
	e.gain = evo::Mutation::SOURCE_PEAK;
	evo::Mutation m = pak::bankMutation(e);
	CHECK(m.protectedHarmonics.size() == 2 && m.protectKeyframes && m.gain == evo::Mutation::SOURCE_PEAK &&
		m.nonlinear > evo::aggressive().nonlinear);
	// Diversity presets set near-duplicate settings only; exact-duplicate rejection is separate
	qa::DiversitySettings d;
	d.rejectExact = false;
	pak::applyDiversityPreset(pak::DIVERSITY_STRICT, &d);
	CHECK(!d.rejectExact && d.rejectNear && d.nearScore > 0.1);
	pak::applyDiversityPreset(pak::DIVERSITY_OFF, &d);
	CHECK(!d.rejectExact && !d.rejectNear);
	pak::applyDiversityPreset(pak::DIVERSITY_RELATED, &d);
	CHECK(d.sourceMaxScore > 0.0 && d.nearScore < 0.05);
	qa::DiversitySettings before = d;
	pak::applyDiversityPreset(pak::DIVERSITY_CUSTOM, &d);
	CHECK(d.nearScore == before.nearScore && d.sourceMaxScore == before.sourceMaxScore);
	// Staying close to the source: a tiny limit rejects every aggressive candidate, as a similarity rejection
	pak::PackProfile far = p;
	far.banks[0].mutation = pak::AGGRESSIVE;
	far.banks[0].diversity.sourceMaxScore = 1e-4;
	far.banks[0].maxAttempts = 2;
	pak::Engine fe(far, &lib, empty, onlyA);
	run(fe);
	CHECK(fe.stats().bank[0].failed == 4 && fe.outcome(0, 0).kinds() == pak::REJECT_SOURCE_DISTANCE &&
		fe.outcome(0, 0).canAcceptBest());
	CHECK(fe.outcome(0, 0).rejections[0].find("too far from the source") != std::string::npos);
	// ... and a generous one changes nothing
	pak::PackProfile near = p;
	near.banks[0].diversity.sourceMaxScore = 100.0;
	pak::Engine ne(near, &lib, empty, onlyA);
	run(ne);
	CHECK(sameBank(ne.staged(), base.staged(), 0));
	// Profiles: the new settings survive saving; a profile without them is written exactly as before
	pak::PackProfile r = pak::jungleDnbVol1();
	std::string plain = pak::saveProfile(r);
	CHECK(plain.find("protectHarmonics") == std::string::npos && plain.find("diversityPreset") == std::string::npos &&
		plain.find("gain") == std::string::npos);
	r.banks[1] = e;
	r.banks[1].diversityPreset = pak::DIVERSITY_RELATED;
	pak::applyDiversityPreset(pak::DIVERSITY_RELATED, &r.banks[1].diversity);
	pak::PackProfile back;
	std::string error;
	CHECK(pak::loadProfile(pak::saveProfile(r), &back, &error));
	const pak::BankProfile &bb = back.banks[1];
	CHECK(bb.mutation == pak::EXPERIMENTAL && bb.protectedHarmonics == e.protectedHarmonics && bb.protectKeyframes &&
		bb.gain == evo::Mutation::SOURCE_PEAK && bb.diversityPreset == pak::DIVERSITY_RELATED &&
		bb.diversity.sourceMaxScore == r.banks[1].diversity.sourceMaxScore && pak::saveProfile(back) == pak::saveProfile(r));
	printf("milestone 5: settings reach the DSP, presets, source distance (%s)\n", fe.outcome(0, 0).rejections[0].c_str());
}

int main() {
	testDefaultProfile();
	testWeighted();
	testDeterminismAndIndependence();
	testSources();
	testDuplicatesAndRetries();
	testProtectionAndTransactions();
	testQualityChecks();
	testProfiles();
	testMilestone5();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
