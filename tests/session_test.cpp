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

	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
