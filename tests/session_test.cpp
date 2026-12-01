// WavPak sessions (Milestone 5): save, reopen and regenerate. No UI, audio or file libraries.

#include "wavpak_session.hpp"
#include "seeds.hpp"

#include <math.h>
#include <stdio.h>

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

static snap::Snapshot source(const char *name, int waves, double shape, bool keyframes) {
	std::vector<float> t;
	for (int w = 0; w < waves; w++)
		for (int n = 0; n < snap::WAVE; n++) {
			double x = 2.0 * M_PI * n / snap::WAVE;
			t.push_back((float)(0.6 * sin(x) + 0.3 * sin(2 * x + shape * w) + 0.1 * sin(5 * x)));
		}
	snap::Snapshot s;
	std::vector<snap::Issue> issues;
	snap::fromSamples(t, name, "test", &s, &issues);
	if (keyframes) {
		s.keyframes = {0, waves - 1};
		s.fingerprint = snap::fingerprint(s.samples(), s.keyframes);
	}
	return s;
}

static bool sameCard(const pak::CardImage &a, const pak::CardImage &b) {
	return a.fingerprint() == b.fingerprint();
}

static void run(pak::Engine &e) {
	while (e.step()) {
	}
}

int main() {
	pak::Session s;
	s.profile = pak::jungleDnbVol1();
	s.profile.masterSeed = 0x0123456789ABCDEFULL;
	for (pak::BankProfile &b : s.profile.banks)
		b.tables = 6, b.recipes.resize(1), b.recipes[0].count = 6;
	int one = s.library.add(source("Editor table", 4, 0.7, true));
	int two = s.library.add(source("Single wave", 1, 0.0, false));
	pak::BankProfile &a = s.profile.banks[0];
	a.source = pak::SOURCE;
	a.sourceId = one;
	a.mutation = pak::EXPERIMENTAL;
	a.protectedHarmonics = {2, 3};
	a.protectKeyframes = true;
	a.gain = evo::Mutation::SOURCE_RMS;
	a.diversityPreset = pak::DIVERSITY_RELATED;
	pak::applyDiversityPreset(pak::DIVERSITY_RELATED, &a.diversity);
	s.profile.banks[2].source = pak::HYBRID;
	s.profile.banks[2].sourceId = two;
	s.locked[1][2] = s.locked[3][5] = true;
	s.regeneration[0][4] = 3;
	s.fill = pak::Request::EMPTY_ONLY;
	s.customProfiles.push_back(std::make_pair(std::string("My bass"), pak::bankProfile("Neurofunk")));

	std::string text = pak::saveSession(s);
	pak::Session back;
	std::string error;
	CHECK(pak::loadSession(text, &back, &error));
	if (!error.empty())
		printf("  %s\n", error.c_str());
	CHECK(pak::saveSession(back) == text);
	CHECK(back.savedAlgorithm == pak::algorithmVersion() && back.fill == pak::Request::EMPTY_ONLY);
	CHECK(back.locked[1][2] && back.locked[3][5] && !back.locked[0][0] && back.regeneration[0][4] == 3);
	CHECK(back.customProfiles.size() == 1 && back.customProfiles[0].first == "My bass");
	const snap::Snapshot *x = back.library.get(one), *y = s.library.get(one);
	CHECK(x && y && x->samples() == y->samples() && x->fingerprint == y->fingerprint && x->keyframes == y->keyframes &&
		x->name == "Editor table" && x->scope == y->scope);
	CHECK(back.library.selected(0) == one && back.library.selected(2) == two);
	CHECK(back.profile.banks[0].protectKeyframes && back.profile.banks[0].gain == evo::Mutation::SOURCE_RMS);
	// New sources added after reopening don't reuse an id
	CHECK(back.library.add(source("New", 1, 0.0, false)) == two + 1);

	// Reopen and regenerate: the same tables
	bool all[4] = {true, true, true, true};
	pak::CardImage empty;
	pak::Engine e1(s.profile, &s.library, empty, s.request(all));
	pak::Engine e2(back.profile, &back.library, empty, back.request(all));
	CHECK(e2.problems().empty());
	for (const std::string &p : e1.problems())
		printf("  problem: %s\n", p.c_str());
	CHECK(e1.problems().empty());
	run(e1);
	run(e2);
	CHECK(sameCard(e1.staged(), e2.staged()));
	CHECK(!e1.staged().slots[1][2].filled && !e1.staged().slots[3][5].filled); // locked
	int filled = 0;
	for (int b = 0; b < 4; b++)
		for (int i = 0; i < 6; i++)
			filled += e1.staged().slots[b][i].filled;
	printf("session: %d of 22 tables regenerated identically after reopening (%zu bytes of session text)\n", filled,
		text.size());
	CHECK(filled + e1.stats().failed == 22);

	// Regenerating one slot changes that slot only
	pak::Session one_ = back;
	one_.fill = pak::Request::SELECTED_SLOTS;
	one_.regeneration[0][1]++;
	pak::Request r = one_.request(all);
	r.slots[0][1] = true;
	pak::Engine e3(one_.profile, &one_.library, e2.staged(), r);
	run(e3);
	int changed = 0;
	for (int b = 0; b < 4; b++)
		for (int i = 0; i < pak::SLOTS; i++)
			changed += e3.staged().slots[b][i].samples != e2.staged().slots[b][i].samples;
	CHECK(changed == 1 && e3.staged().slots[0][1].samples != e2.staged().slots[0][1].samples);

	// Corruption and truncation are errors, never a silently different source
	std::string bad = text;
	size_t at = bad.find("samples ") + 8;
	bad[at] = bad[at] == '3' ? '4' : '3';
	CHECK(!pak::loadSession(bad, &back, &error) && error.find("fingerprint") != std::string::npos);
	CHECK(!pak::loadSession(text.substr(0, text.size() / 2), &back, &error));
	CHECK(!pak::loadSession("hello", &back, &error));
	std::string unknown = text;
	unknown.replace(unknown.find("fill "), 5, "fil1 ");
	CHECK(!pak::loadSession(unknown, &back, &error) && error.find("fil1") != std::string::npos);

	// Response 07, M5-2: every accepted table reproduces exactly from the saved project, retries included: first run,
	// regenerated slots, Retry Stronger (a per-slot strength scale), and best candidates accepted by the user, even
	// after the bank's settings change and its source is refreshed
	{
		pak::Session r;
		r.profile = pak::jungleDnbVol1();
		r.profile.masterSeed = 0xFEEDFACE12345678ULL;
		int src = r.library.add(source("Editor table", 4, 0.7, true));
		for (pak::BankProfile &b : r.profile.banks)
			b.tables = 8, b.recipes.resize(1), b.recipes[0].count = 8;
		r.profile.banks[2].source = pak::SOURCE;
		r.profile.banks[2].sourceId = src;
		r.profile.banks[2].diversity.nearScore = 100.0; // everything near: unresolved slots to accept
		r.profile.banks[2].diversity.nearCorrelation = -2.0;
		r.profile.banks[2].maxAttempts = 2;
		bool all4[4] = {true, true, true, true};
		pak::CardImage card;
		// First run
		pak::Engine e1(r.profile, &r.library, card, r.request(all4));
		run(e1);
		card = e1.staged();
		r.recordRun(e1, r.records);
		// Retry Stronger on the unresolved slots of bank C, then accept the best valid candidates
		pak::Request q = r.request(all4);
		q.fill = pak::Request::SELECTED_SLOTS;
		int retried = 0;
		for (int i = 0; i < 8; i++)
			if (e1.outcome(2, i).status == pak::SlotOutcome::FAILED) {
				q.slots[2][i] = true;
				q.regeneration[2][i] = ++r.regeneration[2][i];
				q.strengthScale[2][i] = 1.25f;
				retried++;
			}
		pak::Engine e2(r.profile, &r.library, card, q);
		run(e2);
		card = e2.staged();
		r.recordRun(e2, r.records);
		int accepted = 0;
		for (int i = 0; i < 8; i++)
			if (e2.outcome(2, i).status == pak::SlotOutcome::FAILED && e2.outcome(2, i).canAcceptBest()) {
				pak::SlotOutcome o = e2.outcome(2, i);
				card.slots[2][i].samples = o.best.table;
				card.slots[2][i].filled = true;
				r.records[2][i] = r.recordFor(r.profile, 2, o, o.bestAttempt);
				accepted++;
			}
		// Regenerate one synthesis slot with changed settings
		r.profile.banks[0].recipes[0].brightness = {0.123456789f, 0.987654321f};
		pak::Request g = r.request(all4);
		g.fill = pak::Request::SELECTED_SLOTS;
		g.slots[0][3] = true;
		g.regeneration[0][3] = ++r.regeneration[0][3];
		pak::Engine e3(r.profile, &r.library, card, g);
		run(e3);
		card = e3.staged();
		r.recordRun(e3, r.records);
		// Then the source is refreshed (new waves) and the settings change again: the records must not care
		const snap::Snapshot old = *r.library.get(src);
		r.archiveIfUsed(old);
		r.library.replace(src, source("Editor table", 4, 1.9, true));
		r.profile.banks[2].mutation = pak::AGGRESSIVE;
		r.profile.masterSeed ^= 1;
		// Save, reopen, reproduce every recorded table
		pak::Session back2;
		std::string err;
		CHECK(pak::loadSession(pak::saveSession(r), &back2, &err));
		if (!err.empty())
			printf("  %s\n", err.c_str());
		CHECK(pak::saveSession(back2) == pak::saveSession(r));
		int records = 0, same = 0, strong = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 8; i++) {
				if (!back2.records[b][i].used)
					continue;
				records++;
				strong += back2.records[b][i].strengthScale == 1.25f;
				pak::Candidate c;
				if (back2.reproduceSlot(b, i, &c, &err) && c.table == card.slots[b][i].samples)
					same++;
				else
					printf("  %c%d not reproduced: %s\n", 'A' + b, i + 1, err.c_str());
			}
		printf("session: retries: %d slots retried stronger, %d best candidates accepted; %d of %d recorded tables "
			"reproduced exactly after reopening\n", retried, accepted, same, records);
		CHECK(retried > 0 && accepted > 0 && strong > 0 && back2.archive.size() == 1);
		int filled = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 8; i++)
				filled += card.slots[b][i].filled;
		CHECK(records == filled && records >= 30 && same == records);
	}

	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
