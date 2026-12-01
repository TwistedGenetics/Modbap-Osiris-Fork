#include "wavpak.hpp"
#include "seeds.hpp"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <sstream>

namespace pak {

namespace {

/** SplitMix64, integer only (the same draws on every platform) */
struct Rng {
	uint64_t state;
	explicit Rng(uint64_t s) : state(s) {}
	uint64_t next() { return seeds::mix(state += 0x9E3779B97F4A7C15ULL); }
	double uniform() { return (double)(next() >> 11) * (1.0 / 9007199254740992.0); }
	int below(int n) { return (int)(uniform() * n); }
};

const int PAK_VERSION = 2;

/** Ids for the plan groups (fed to the seed derivation as the "recipe" input) */
int groupId(const SlotPlan &p) {
	if (p.kind == SlotPlan::SYNTH)
		return (int)p.recipe;
	return p.hybrid ? 200 + (int)p.recipe : 100;
}

float lerp(Range r, float t) {
	return r.lo + (r.hi - r.lo) * t;
}

Recipe make(gen::Type t, float b0, float b1, float m0, float m1, float g0, float g1, int k0, int k1) {
	Recipe r;
	r.type = t;
	r.brightness = {b0, b1};
	r.movement = {m0, m1};
	r.grit = {g0, g1};
	r.keyMin = k0;
	r.keyMax = k1;
	return r;
}

Recipe counted(gen::Type t, int count) {
	Recipe r = recipeDefaults(t);
	r.count = count;
	r.weight = (float)count;
	return r;
}

Recipe weighted(gen::Type t, float weight) {
	Recipe r = recipeDefaults(t);
	r.weight = weight;
	return r;
}

std::string hex4(uint64_t seed) {
	char t[8];
	snprintf(t, sizeof(t), "%04X", (unsigned)(seed >> 48));
	return t;
}

/** Experimental (Milestone 5): every operation near full strength and nothing preserved. Values in ALGORITHMS.md
section 16. */
evo::Mutation experimental() {
	evo::Mutation m;
	m.amplitude = 0.9f;
	m.phase = 0.9f;
	m.envelope = 0.9f;
	m.tilt = 0.8f;
	m.addRemove = 0.85f;
	m.formant = 0.9f;
	m.nonlinear = 0.85f;
	m.movement = 1.f;
	m.preservation = 0.f;
	return m;
}

evo::Mutation preset(MutationPreset p) {
	switch (p) {
	case SUBTLE: return evo::subtle();
	case AGGRESSIVE: return evo::aggressive();
	case EXPERIMENTAL: return experimental();
	default: return evo::moderate();
	}
}

const char *presetName(MutationPreset p) {
	switch (p) {
	case SUBTLE: return "subtle";
	case AGGRESSIVE: return "aggressive";
	case EXPERIMENTAL: return "experimental";
	default: return "moderate";
	}
}

} // namespace

const char *mutationPresetName(MutationPreset p) {
	switch (p) {
	case SUBTLE: return "Subtle";
	case AGGRESSIVE: return "Aggressive";
	case EXPERIMENTAL: return "Experimental";
	default: return "Moderate";
	}
}

const char *diversityPresetName(DiversityPreset p) {
	static const char *names[DIVERSITY_PRESET_COUNT] = {"Off", "Related", "Balanced", "Diverse", "Strict", "Custom"};
	return p >= 0 && p < DIVERSITY_PRESET_COUNT ? names[p] : "Custom";
}

void applyDiversityPreset(DiversityPreset p, qa::DiversitySettings *d) {
	switch (p) {
	case DIVERSITY_OFF: d->rejectNear = false; d->nearScore = 0.05; d->nearCorrelation = 0.98; d->sourceMaxScore = 0.0; break;
	case DIVERSITY_RELATED: d->rejectNear = true; d->nearScore = 0.02; d->nearCorrelation = 0.995; d->sourceMaxScore = 0.35; break;
	case DIVERSITY_BALANCED: d->rejectNear = true; d->nearScore = 0.05; d->nearCorrelation = 0.98; d->sourceMaxScore = 0.0; break;
	case DIVERSITY_DIVERSE: d->rejectNear = true; d->nearScore = 0.10; d->nearCorrelation = 0.95; d->sourceMaxScore = 0.0; break;
	case DIVERSITY_STRICT: d->rejectNear = true; d->nearScore = 0.18; d->nearCorrelation = 0.90; d->sourceMaxScore = 0.0; break;
	default: break;
	}
}

evo::Mutation bankMutation(const BankProfile &b) {
	evo::Mutation m = preset(b.mutation);
	if (b.customMutation) {
		m.amplitude = b.custom[0];
		m.phase = b.custom[1];
		m.envelope = b.custom[2];
		m.tilt = b.custom[3];
		m.addRemove = b.custom[4];
		m.formant = b.custom[5];
		m.nonlinear = b.custom[6];
		m.movement = b.custom[7];
	}
	if (b.movementOfMutation >= 0.f)
		m.movement = b.movementOfMutation;
	m.protectFundamental = b.protectFundamental;
	m.protectedHarmonics = b.protectedHarmonics;
	m.protectKeyframes = b.protectKeyframes;
	m.gain = b.gain;
	m.waves = WAVES;
	m.bandwidth = b.bandwidth;
	m.fundamentalFloor = b.fundamentalFloor;
	return m;
}

const char *sourceModeName(SourceMode m) {
	switch (m) {
	case SYNTHESIS: return "Random synthesis";
	case SOURCE: return "Source mutation";
	case HYBRID: return "Hybrid";
	case MIXED: return "Mixed";
	default: return "";
	}
}

Recipe recipeDefaults(gen::Type t) {
	switch (t) {
	// Specification section 10
	case gen::SUB: return make(t, 0.05f, 0.35f, 0.10f, 0.40f, 0.00f, 0.15f, 2, 4);
	case gen::REESE: return make(t, 0.15f, 0.65f, 0.30f, 0.90f, 0.05f, 0.45f, 3, 7);
	case gen::NEURO: return make(t, 0.25f, 0.85f, 0.45f, 0.95f, 0.25f, 0.85f, 4, 8);
	case gen::TALKING: return make(t, 0.20f, 0.70f, 0.40f, 0.95f, 0.05f, 0.50f, 4, 8);
	case gen::HOOVER: return make(t, 0.30f, 0.80f, 0.20f, 0.85f, 0.05f, 0.35f, 3, 6);
	case gen::ACID: return make(t, 0.20f, 0.80f, 0.30f, 0.95f, 0.20f, 0.75f, 3, 7);
	case gen::WARM: return make(t, 0.05f, 0.40f, 0.10f, 0.60f, 0.00f, 0.15f, 2, 5);
	case gen::EVOLVING: return make(t, 0.10f, 0.70f, 0.30f, 0.90f, 0.00f, 0.35f, 3, 8);
	// Ours (ALGORITHMS.md section 12): around each recipe's defaults, wide enough to differ, narrow enough to stay
	// recognisable
	case gen::WOBBLE: return make(t, 0.15f, 0.60f, 0.40f, 0.95f, 0.10f, 0.60f, 3, 7);
	case gen::STAB: return make(t, 0.30f, 0.85f, 0.20f, 0.70f, 0.10f, 0.60f, 2, 5);
	case gen::GLASSY: return make(t, 0.30f, 0.90f, 0.20f, 0.80f, 0.00f, 0.40f, 3, 6);
	case gen::BELL: return make(t, 0.20f, 0.80f, 0.20f, 0.80f, 0.00f, 0.50f, 3, 6);
	case gen::PLUCK: return make(t, 0.30f, 0.90f, 0.30f, 0.90f, 0.00f, 0.40f, 2, 5);
	case gen::SYNC: return make(t, 0.30f, 0.85f, 0.30f, 0.95f, 0.00f, 0.50f, 3, 7);
	case gen::FOLD: return make(t, 0.20f, 0.80f, 0.30f, 0.90f, 0.10f, 0.70f, 3, 7);
	case gen::CHOIR: return make(t, 0.15f, 0.60f, 0.20f, 0.80f, 0.00f, 0.25f, 3, 7);
	case gen::STRINGS: return make(t, 0.20f, 0.70f, 0.20f, 0.80f, 0.00f, 0.30f, 3, 7);
	default: return make(t, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 2, 8);
	}
}

PackProfile jungleDnbVol1() {
	PackProfile p;
	p.name = "TWISTED GENETICS — JUNGLE & DNB VOL. 1";
	p.masterSeed = 0x54474A4E47444E42ULL; // "TGJNGDNB"
	BankProfile &a = p.banks[0];
	a.name = "Dark Bass";
	a.recipes = {counted(gen::REESE, 10), counted(gen::NEURO, 8), counted(gen::TALKING, 6), counted(gen::WOBBLE, 4),
		counted(gen::SUB, 4)};
	a.quality.fundPhaseStability = true;
	BankProfile &b = p.banks[1];
	b.name = "Old School & Analogue";
	b.recipes = {counted(gen::HOOVER, 8), counted(gen::ACID, 8), counted(gen::STAB, 6), counted(gen::SYNC, 4),
		counted(gen::FOLD, 4), counted(gen::WARM, 2)};
	BankProfile &c = p.banks[2];
	c.name = "Digital & Metallic";
	c.recipes = {counted(gen::BELL, 8), counted(gen::GLASSY, 6), counted(gen::FOLD, 6), counted(gen::NEURO, 4),
		counted(gen::SYNC, 4), counted(gen::PLUCK, 4)};
	BankProfile &d = p.banks[3];
	d.name = "Atmospheric & Organic";
	d.recipes = {counted(gen::EVOLVING, 10), counted(gen::STRINGS, 6), counted(gen::CHOIR, 6), counted(gen::WARM, 6),
		counted(gen::GLASSY, 4)};
	return p;
}

std::vector<std::string> bankProfileNames() {
	return {"Completely random", "Mixed synthesis", "Dark Bass", "Sub Bass", "Reese Bass", "Bristol Rollers",
		"Old School Jungle", "1990s Drum & Bass", "Techstep", "Neurofunk", "Speed Garage", "UK Garage", "Analogue",
		"Vintage Digital", "FM Synthesis", "Metallic", "Formant", "Atmospheric", "Organic", "Ambient", "Experimental",
		"Aggressive", "Soft and Warm", "User Defined"};
}

BankProfile bankProfile(const std::string &name) {
	// Starting points only: weights over the recipes, and a few settings. Names describe a style, not a claim to
	// recreate any record or instrument (specification section 8).
	using namespace gen;
	BankProfile b;
	b.name = name;
	b.exactCounts = false;
	auto w = [&](std::initializer_list<std::pair<Type, float>> list) {
		for (auto &e : list)
			b.recipes.push_back(weighted(e.first, e.second));
	};
	if (name == "Completely random" || name == "User Defined") {
		for (int t = 0; t < TYPE_COUNT; t++)
			b.recipes.push_back(weighted((Type)t, 1.f));
		if (name == "Completely random") {
			for (Recipe &r : b.recipes) {
				r.brightness = r.movement = r.grit = {0.f, 1.f};
				r.keyMin = 2;
				r.keyMax = 8;
			}
			b.motions = {SWEEP, PING_PONG, STEPPED, RANDOM_WALK};
		}
	}
	else if (name == "Mixed synthesis")
		w({{REESE, 2}, {HOOVER, 2}, {ACID, 2}, {BELL, 2}, {GLASSY, 2}, {EVOLVING, 2}, {SYNC, 1}, {FOLD, 1}, {STRINGS, 1}});
	else if (name == "Dark Bass") {
		w({{REESE, 10}, {NEURO, 8}, {TALKING, 6}, {WOBBLE, 4}, {SUB, 4}});
		b.quality.fundPhaseStability = true;
	}
	else if (name == "Sub Bass") {
		w({{SUB, 6}, {REESE, 1}, {WARM, 1}});
		b.fundamentalFloor = 0.5f;
		b.quality.fundPhaseStability = true;
	}
	else if (name == "Reese Bass") {
		w({{REESE, 8}, {WOBBLE, 2}, {NEURO, 1}});
		b.quality.fundPhaseStability = true;
	}
	else if (name == "Bristol Rollers") {
		w({{REESE, 4}, {SUB, 3}, {WOBBLE, 2}, {WARM, 1}});
		b.fundamentalFloor = 0.3f;
	}
	else if (name == "Old School Jungle") {
		w({{HOOVER, 3}, {STAB, 3}, {REESE, 2}, {SUB, 2}, {WARM, 1}});
		b.vintage = S950;
		b.vintageShare = 0.5f;
	}
	else if (name == "1990s Drum & Bass") {
		w({{REESE, 3}, {HOOVER, 2}, {STAB, 2}, {STRINGS, 2}, {SUB, 1}});
		b.vintage = S950;
		b.vintageShare = 0.25f;
	}
	else if (name == "Techstep")
		w({{REESE, 4}, {NEURO, 3}, {FOLD, 2}, {SYNC, 1}});
	else if (name == "Neurofunk") {
		w({{NEURO, 6}, {TALKING, 4}, {REESE, 2}, {FOLD, 1}});
		b.quality.fundPhaseStability = true;
	}
	else if (name == "Speed Garage")
		w({{WOBBLE, 3}, {REESE, 2}, {STAB, 2}, {ACID, 1}});
	else if (name == "UK Garage")
		w({{STAB, 3}, {WARM, 2}, {PLUCK, 2}, {SUB, 2}, {CHOIR, 1}});
	else if (name == "Analogue")
		w({{WARM, 3}, {ACID, 2}, {HOOVER, 2}, {STAB, 2}, {SUB, 1}, {SYNC, 1}});
	else if (name == "Vintage Digital") {
		w({{BELL, 2}, {GLASSY, 2}, {PLUCK, 2}, {STAB, 1}, {CHOIR, 1}});
		b.vintage = SP1200;
		b.vintageShare = 0.5f;
	}
	else if (name == "FM Synthesis")
		w({{BELL, 5}, {NEURO, 2}, {PLUCK, 1}});
	else if (name == "Metallic")
		w({{BELL, 3}, {GLASSY, 3}, {SYNC, 2}, {FOLD, 2}});
	else if (name == "Formant")
		w({{TALKING, 4}, {CHOIR, 4}, {NEURO, 1}});
	else if (name == "Atmospheric")
		w({{EVOLVING, 5}, {STRINGS, 3}, {CHOIR, 3}, {WARM, 3}, {GLASSY, 2}});
	else if (name == "Organic")
		w({{STRINGS, 3}, {CHOIR, 3}, {PLUCK, 2}, {WARM, 2}});
	else if (name == "Ambient") {
		w({{EVOLVING, 4}, {GLASSY, 2}, {STRINGS, 2}, {CHOIR, 2}});
		for (Recipe &r : b.recipes)
			r.grit = {0.f, std::min(r.grit.hi, 0.2f)};
	}
	else if (name == "Experimental") {
		w({{FOLD, 2}, {SYNC, 2}, {BELL, 2}, {NEURO, 1}, {GLASSY, 1}, {TALKING, 1}});
		b.motions = {SWEEP, PING_PONG, STEPPED, RANDOM_WALK};
	}
	else if (name == "Aggressive") {
		w({{NEURO, 3}, {FOLD, 2}, {SYNC, 2}, {ACID, 2}, {REESE, 1}});
		for (Recipe &r : b.recipes)
			r.grit = {std::max(r.grit.lo, 0.4f), 1.f};
	}
	else if (name == "Soft and Warm") {
		w({{WARM, 4}, {STRINGS, 2}, {CHOIR, 2}, {SUB, 1}, {EVOLVING, 1}});
		for (Recipe &r : b.recipes)
			r.grit = {0.f, std::min(r.grit.hi, 0.1f)};
	}
	return b;
}

std::vector<std::string> validate(const BankProfile &b, const snap::Library *library) {
	std::vector<std::string> out;
	std::string bank = "\"" + b.name + "\": ";
	if (b.tables < 1 || b.tables > SLOTS)
		out.push_back(bank + "a bank holds 1 to 32 tables");
	if (b.maxAttempts < 1 || b.maxAttempts > 100)
		out.push_back(bank + "attempts per slot must be 1 to 100");
	bool needsRecipes = b.source == SYNTHESIS || b.source == HYBRID || b.source == MIXED;
	int recipeSlots = b.source == MIXED ? b.tables - b.sourceCount : b.tables;
	if (b.source == MIXED && (b.sourceCount < 0 || b.sourceCount > b.tables))
		out.push_back(bank + "source tables must be between 0 and the bank's tables");
	if (needsRecipes && recipeSlots > 0) {
		if (b.recipes.empty())
			out.push_back(bank + "no recipes chosen");
		int total = 0;
		float weights = 0.f;
		for (const Recipe &r : b.recipes) {
			total += r.count;
			weights += r.weight;
			if (r.count < 0 || r.weight < 0.f)
				out.push_back(bank + std::string(gen::typeName(r.type)) + ": counts and weights can't be negative");
			auto bad = [](Range x) { return x.lo < 0.f || x.hi > 1.f || x.lo > x.hi; };
			if (bad(r.brightness) || bad(r.movement) || bad(r.grit))
				out.push_back(bank + std::string(gen::typeName(r.type)) + ": ranges must be within 0-100% and low <= high");
			if (r.keyMin < 2 || r.keyMax > 8 || r.keyMin > r.keyMax)
				out.push_back(bank + std::string(gen::typeName(r.type)) + ": keyframes must be 2 to 8, low <= high");
		}
		if (b.exactCounts && total != recipeSlots)
			out.push_back(bank + "recipe counts add up to " + std::to_string(total) + ", but " +
				std::to_string(recipeSlots) + " tables are made from recipes");
		if (!b.exactCounts && weights <= 0.f)
			out.push_back(bank + "recipe weights add up to nothing");
	}
	bool needsSource = b.source == SOURCE || b.source == HYBRID || (b.source == MIXED && b.sourceCount > 0);
	if (needsSource) {
		const snap::Snapshot *s = library ? library->get(b.sourceId) : nullptr;
		if (!s)
			out.push_back(bank + "no source captured for this bank");
		else {
			for (const snap::Issue &i : snap::validate(*s))
				if (i.severity == snap::Issue::ERROR)
					out.push_back(bank + "source: " + i.message);
			evo::Mutation m = bankMutation(b);
			m.preservation = b.exactSource ? 1.f : b.preservation.lo;
			for (const std::string &c : evo::conflicts(*s, m))
				out.push_back(bank + c);
		}
		auto bad = [](Range x, float top) { return x.lo < 0.f || x.hi > top || x.lo > x.hi; };
		if (bad(b.strength, 2.f) || bad(b.preservation, 1.f) || bad(b.hybrid, 1.f))
			out.push_back(bank + "mutation ranges must be low <= high (strength 0-2, preservation and hybrid 0-1)");
	}
	if (b.vintageShare < 0.f || b.vintageShare > 1.f)
		out.push_back(bank + "the vintage share must be 0-100%");
	if (b.bandwidth < 1 || b.bandwidth > 127)
		out.push_back(bank + "bandwidth must be 1-127 harmonics");
	return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Plans

std::vector<SlotPlan> planBank(const PackProfile &p, int bank) {
	const BankProfile &b = p.banks[bank];
	const int n = std::max(0, std::min(b.tables, SLOTS));
	std::vector<SlotPlan> plans;
	Rng plan(seeds::derive(p.masterSeed, seeds::PLAN, PAK_VERSION, bank));

	// Recipes for the recipe slots: exact counts, or weights apportioned by systematic (stratified) sampling over the
	// cumulative weights: n evenly spaced points from one random offset, so every recipe gets its share to within one
	int recipeSlots = b.source == SOURCE ? 0 : (b.source == MIXED ? n - b.sourceCount : n);
	std::vector<gen::Type> types;
	if (b.exactCounts) {
		for (const Recipe &r : b.recipes)
			for (int i = 0; i < r.count && (int)types.size() < recipeSlots; i++)
				types.push_back(r.type);
	}
	else {
		double total = 0.0;
		for (const Recipe &r : b.recipes)
			total += r.weight;
		double offset = plan.uniform();
		size_t j = 0;
		double cum = b.recipes.empty() ? 0.0 : b.recipes[0].weight / total;
		for (int i = 0; i < recipeSlots && total > 0.0; i++) {
			double point = (i + offset) / recipeSlots;
			while (point > cum && j + 1 < b.recipes.size())
				cum += b.recipes[++j].weight / total;
			types.push_back(b.recipes[j].type);
		}
	}
	for (gen::Type t : types) {
		SlotPlan s;
		s.bank = bank;
		s.recipe = t;
		s.kind = b.source == HYBRID ? SlotPlan::MUTATE : SlotPlan::SYNTH;
		s.hybrid = b.source == HYBRID;
		plans.push_back(s);
	}
	int sourceSlots = b.source == SOURCE ? n : (b.source == MIXED ? std::max(0, b.sourceCount) : 0);
	for (int i = 0; i < sourceSlots && (int)plans.size() < n; i++) {
		SlotPlan s;
		s.bank = bank;
		s.kind = SlotPlan::MUTATE;
		plans.push_back(s);
	}
	// Slot order: shuffled (Fisher-Yates) or as listed
	if (b.shuffle)
		for (int i = (int)plans.size() - 1; i > 0; i--)
			std::swap(plans[i], plans[plan.below(i + 1)]);
	for (size_t i = 0; i < plans.size(); i++)
		plans[i].slot = (int)i;

	// Strata: within each group (same kind and recipe), a Latin hypercube over brightness, movement, grit, keyframes,
	// mutation strength, preservation and hybrid amount: each dimension split into as many strata as the group has slots,
	// each slot in a different stratum of every dimension, the pairing shuffled per dimension
	std::vector<int> groups;
	for (const SlotPlan &s : plans)
		if (std::find(groups.begin(), groups.end(), groupId(s)) == groups.end())
			groups.push_back(groupId(s));
	for (int g : groups) {
		std::vector<int> members;
		for (size_t i = 0; i < plans.size(); i++)
			if (groupId(plans[i]) == g)
				members.push_back((int)i);
		int m = (int)members.size();
		Rng strata(seeds::derive(p.masterSeed, seeds::PARAMS, PAK_VERSION, bank, -1, -1, g));
		for (int d = 0; d < 7; d++) {
			std::vector<int> perm(m);
			for (int i = 0; i < m; i++)
				perm[i] = i;
			for (int i = m - 1; i > 0; i--)
				std::swap(perm[i], perm[strata.below(i + 1)]);
			for (int i = 0; i < m; i++) {
				SlotPlan &s = plans[members[i]];
				s.stratum[d] = perm[i];
				s.strata[d] = m;
			}
		}
	}
	// Motion: spread evenly over the bank when the profile lists motions; vintage on a stratified share of the tables
	if (!b.motions.empty()) {
		std::vector<int> order(plans.size());
		for (size_t i = 0; i < order.size(); i++)
			order[i] = (int)i;
		for (int i = (int)order.size() - 1; i > 0; i--)
			std::swap(order[i], order[plan.below(i + 1)]);
		for (size_t i = 0; i < order.size(); i++) {
			plans[order[i]].motion = b.motions[i % b.motions.size()];
			plans[order[i]].motionSet = true;
		}
	}
	int vintageCount = (int)lround(b.vintageShare * plans.size());
	if (b.vintage != gen::VINTAGE_OFF && vintageCount > 0) {
		std::vector<int> order(plans.size());
		for (size_t i = 0; i < order.size(); i++)
			order[i] = (int)i;
		for (int i = (int)order.size() - 1; i > 0; i--)
			std::swap(order[i], order[plan.below(i + 1)]);
		for (int i = 0; i < vintageCount; i++)
			plans[order[i]].vintage = b.vintage;
	}
	return plans;
}

/** A position inside the slot's stratum: the stratum, plus a jitter drawn from the slot's attempt */
static void place(SlotPlan &s, Rng &jitter) {
	float *dims[7] = {&s.brightness, &s.movement, &s.grit, &s.keyframes, &s.strength, &s.preserve, &s.hybridAmount};
	for (int d = 0; d < 7; d++)
		*dims[d] = (float)((s.stratum[d] + jitter.uniform()) / s.strata[d]);
}

static std::string provenanceText(const PackProfile &p, const SlotPlan &plan, int attempt, uint64_t seed,
	const Candidate &c, const snap::Snapshot *source) {
	const BankProfile &b = p.banks[plan.bank];
	std::ostringstream o;
	char f[64];
	o << "wavpak=1 generator=" << PAK_VERSION << " master=" << seeds::toHex(p.masterSeed) << " bank="
	  << (char)('A' + plan.bank) << " slot=" << plan.slot + 1 << " attempt=" << attempt << " seed=" << seeds::toHex(seed);
	if (plan.kind == SlotPlan::SYNTH) {
		const gen::Params &q = c.params;
		snprintf(f, sizeof(f), " b=%.4f m=%.4f g=%.4f", q.brightness, q.movement, q.grit);
		o << " kind=synth recipe=" << gen::typeName(q.type) << f << " keyframes=" << q.keyframes << " motion="
		  << gen::motionName(q.motion) << " morph=" << (q.morph == wt::SPECTRAL ? "spectral" : "crossfade")
		  << " vintage=" << gen::vintageName(q.vintage);
	}
	else {
		const evo::Mutation &m = c.mutation;
		snprintf(f, sizeof(f), " preservation=%.4f hybrid=%.4f", m.preservation, m.hybrid);
		o << " kind=" << (plan.hybrid ? "hybrid" : "mutation") << " preset=" << (b.customMutation ? "custom" : presetName(b.mutation)) << f;
		if (plan.hybrid)
			o << " recipe=" << gen::typeName(m.hybridType);
		snprintf(f, sizeof(f), " ops=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f movement=%.3f", m.amplitude, m.phase, m.envelope,
			m.tilt, m.addRemove, m.formant, m.nonlinear, m.movement);
		o << f << " generation=1";
		if (plan.strengthScale != 1.f) {
			snprintf(f, sizeof(f), " strength_scale=%.9g", plan.strengthScale);
			o << f;
		}
		// Milestone 5 settings, only when used (so provenance without them reads as before)
		if (!m.protectedHarmonics.empty()) {
			o << " protect=";
			for (size_t i = 0; i < m.protectedHarmonics.size(); i++)
				o << (i ? "," : "") << m.protectedHarmonics[i];
		}
		if (m.protectKeyframes)
			o << " keyframes=protected";
		if (m.gain != evo::Mutation::SOURCE_LEVEL) {
			static const char *gains[4] = {"source-level", "source-rms", "source-peak", "normalised"};
			o << " gain=" << gains[m.gain];
		}
		if (source)
			o << " source=\"" << source->name << "\" parent=" << seeds::toHex(source->fingerprint) << " scope="
			  << snap::scopeName(source->scope) << " representation="
			  << (source->representation == snap::RAW ? "raw" : "as heard");
	}
	o << " bandwidth=" << b.bandwidth << " normalise=\"" << gen::normaliseName(b.normalise) << "\"";
	snprintf(f, sizeof(f), " floor=%.3f", b.fundamentalFloor);
	o << f << " fundamental=" << (b.protectFundamental ? "protected" : "free");
	return o.str();
}

Candidate makeCandidate(const PackProfile &p, const SlotPlan &planIn, int attempt, const snap::Library *library) {
	const BankProfile &b = p.banks[planIn.bank];
	SlotPlan plan = planIn;
	Candidate c;
	int group = groupId(plan);
	Rng jitter(seeds::derive(p.masterSeed, seeds::PARAMS, PAK_VERSION, plan.bank, plan.slot, attempt, group));
	place(plan, jitter);
	if (plan.kind == SlotPlan::SYNTH) {
		Recipe r = recipeDefaults(plan.recipe);
		for (const Recipe &x : b.recipes)
			if (x.type == plan.recipe) {
				r = x;
				break;
			}
		gen::Params q = gen::defaults(plan.recipe);
		q.version = PAK_VERSION;
		q.waves = WAVES;
		q.brightness = lerp(r.brightness, plan.brightness);
		q.movement = lerp(r.movement, plan.movement);
		q.grit = lerp(r.grit, plan.grit);
		int span = r.keyMax - r.keyMin + 1;
		q.keyframes = std::min(r.keyMax, r.keyMin + (int)(plan.keyframes * span));
		if (plan.motionSet)
			q.motion = plan.motion;
		q.vintage = plan.vintage;
		q.bandwidth = b.bandwidth;
		q.normalise = b.normalise;
		q.fundamentalFloor = b.fundamentalFloor;
		uint64_t seed = seeds::derive(p.masterSeed, seeds::SYNTH, PAK_VERSION, plan.bank, plan.slot, attempt, group);
		q.setSeed64(seed);
		c.params = q;
		c.table = gen::generate(q);
		c.name = gen::tableName(q);
		c.provenance = provenanceText(p, plan, attempt, seed, c, nullptr);
		return c;
	}
	const snap::Snapshot *source = library ? library->get(b.sourceId) : nullptr;
	if (!source) {
		c.ok = false;
		c.error = "no source for this bank";
		return c;
	}
	evo::Mutation m = bankMutation(b);
	float s = lerp(b.strength, plan.strength) * plan.strengthScale;
	float *ops[7] = {&m.amplitude, &m.phase, &m.envelope, &m.tilt, &m.addRemove, &m.formant, &m.nonlinear};
	for (float *o : ops)
		*o = std::min(1.f, *o * s);
	m.preservation = lerp(b.preservation, plan.preserve);
	if (plan.hybrid) {
		m.hybrid = lerp(b.hybrid, plan.hybridAmount);
		m.hybridType = plan.recipe;
	}
	if (b.exactSource) {
		for (float *o : ops)
			*o = 0.f;
		m.hybrid = 0.f;
		m.preservation = 1.f;
		c.exactSource = true;
	}
	uint64_t seed = seeds::derive(p.masterSeed, seeds::MUTATION, PAK_VERSION, plan.bank, plan.slot, attempt, group);
	m.seed = seed;
	c.mutation = m;
	c.fromSource = true;
	evo::Result r;
	std::vector<std::string> problems;
	if (!evo::mutate(*source, m, &r, &problems)) {
		c.ok = false;
		c.error = problems.empty() ? "mutation refused" : problems[0];
		return c;
	}
	c.table = r.table;
	c.notices = r.notices;
	c.name = (source->name.empty() ? std::string("Source") : source->name) + "_" + hex4(seed);
	c.provenance = provenanceText(p, plan, attempt, seed, c, source);
	return c;
}

Candidate reproduce(const BankProfile &bank, uint64_t masterSeed, int bankIndex, int slot, int attempt,
	float strengthScale, const snap::Snapshot *source) {
	PackProfile p;
	p.masterSeed = masterSeed;
	p.banks[bankIndex] = bank;
	snap::Library lib;
	if (source)
		p.banks[bankIndex].sourceId = lib.add(*source);
	std::vector<SlotPlan> plans = planBank(p, bankIndex);
	if (slot < 0 || slot >= (int)plans.size()) {
		Candidate c;
		c.ok = false;
		c.error = "the bank's profile has no slot " + std::to_string(slot + 1);
		return c;
	}
	SlotPlan plan = plans[slot];
	plan.strengthScale = strengthScale;
	return makeCandidate(p, plan, attempt, &lib);
}

// ---------------------------------------------------------------------------------------------------------------------

uint64_t CardImage::fingerprint() const {
	uint64_t h = 0x43415244494D4700ULL; // "CARDIMG"
	auto text = [&](const std::string &s) {
		h = seeds::absorb(h, s.size());
		for (char ch : s)
			h = seeds::absorb(h, (uint8_t)ch);
	};
	for (int b = 0; b < BANKS; b++) {
		text(pack[b]);
		for (int s = 0; s < SLOTS; s++) {
			const CardSlot &x = slots[b][s];
			h = seeds::absorb(h, x.filled);
			text(x.name);
			text(x.source);
			text(x.provenance);
			h = seeds::absorb(h, (uint64_t)x.waveCount);
			h = seeds::absorb(h, qa::pcmHash(qa::canonicalPcm(x.samples)));
			// PCM alone would miss float changes below a 16-bit step: add the float bits too
			for (float v : x.samples) {
				uint32_t bits;
				memcpy(&bits, &v, 4);
				h = seeds::absorb(h, bits);
			}
		}
	}
	return h;
}

Engine::Engine(const PackProfile &profile, const snap::Library *library, const CardImage &current,
	const Request &request)
	: profile_(profile), library_(library), staged_(current), request_(request) {
	stats_.masterSeed = profile.masterSeed;
	stats_.version = PAK_VERSION;
	bool generating[BANKS];
	for (int b = 0; b < BANKS; b++) {
		generating[b] = request.banks[b] && profile.banks[b].enabled;
		if (generating[b])
			for (const std::string &e : validate(profile.banks[b], library))
				problems_.push_back(e);
	}
	if (!problems_.empty())
		return;
	for (int b = 0; b < BANKS; b++) {
		std::vector<SlotPlan> plans = generating[b] ? planBank(profile, b) : std::vector<SlotPlan>();
		for (int s = 0; s < SLOTS; s++) {
			const CardSlot &slot = current.slots[b][s];
			bool eligible = generating[b] && s < (int)plans.size() && !request.locked[b][s];
			if (eligible && request.fill == Request::EMPTY_ONLY)
				eligible = !slot.filled;
			if (eligible && request.fill == Request::SELECTED_SLOTS)
				eligible = request.slots[b][s];
			if (eligible) {
				jobs_.push_back(Job{b, s, plans[s]});
				jobs_.back().plan.strengthScale = request.strengthScale[b][s];
				outcomes_[b][s].plan = jobs_.back().plan;
				outcomes_[b][s].status = SlotOutcome::PENDING;
				stats_.bank[b].requested++;
				stats_.requested++;
			}
			else if (slot.filled)
				retained_[b].push_back(qa::analyse(slot.samples));
		}
	}
	// The reference for "stay close to the source": the source placed in a table unchanged, as exact-source mode
	// would make it
	for (int b = 0; b < BANKS; b++) {
		const BankProfile &bp = profile.banks[b];
		const snap::Snapshot *src = library ? library->get(bp.sourceId) : nullptr;
		if (!generating[b] || !src || bp.diversity.sourceMaxScore <= 0.0 || bp.source == SYNTHESIS)
			continue;
		evo::Mutation m = bankMutation(bp);
		m.amplitude = m.phase = m.envelope = m.tilt = m.addRemove = m.formant = m.nonlinear = 0.f;
		m.hybrid = 0.f;
		m.preservation = 1.f;
		m.seed = 0;
		evo::Result r;
		std::vector<std::string> ignored;
		if (evo::mutate(*src, m, &r, &ignored)) {
			sourceRef_[b] = qa::analyse(r.table);
			hasSourceRef_[b] = true;
		}
	}
}

bool Engine::finished() const {
	return cancelled_ || next_ >= jobs_.size();
}

double Engine::progress() const {
	if (jobs_.empty())
		return 1.0;
	return std::min(1.0, (next_ + (double)attempt_ / std::max(1, profile_.banks[jobs_[std::min(next_, jobs_.size() - 1)]
		.bank].maxAttempts)) / jobs_.size());
}

bool Engine::assess(const Job &job, Candidate &c, std::vector<std::string> &why, std::vector<qa::Finding> &warnings,
	qa::Features &f, double &score, int &kinds) {
	const BankProfile &b = profile_.banks[job.bank];
	BankStats &bs = stats_.bank[job.bank];
	score = 1e9;
	kinds = 0;
	if (!c.ok) {
		why.push_back(c.error);
		bs.invalid++;
		kinds |= REJECT_INVALID;
		return false;
	}
	f = qa::analyse(c.table);
	qa::Requirements r = b.quality;
	r.waves = WAVES;
	r.bandwidth = b.bandwidth;
	r.fundShareMin = b.fundamentalFloor;
	r.vintage = job.plan.vintage != gen::VINTAGE_OFF;
	r.fromSource = c.fromSource;
	r.fundPhaseStability = b.quality.fundPhaseStability && job.plan.kind == SlotPlan::SYNTH &&
		gen::isBass(job.plan.recipe);
	std::vector<qa::Finding> findings = qa::check(f, r);
	bool ok = !qa::failed(findings);
	for (const qa::Finding &x : findings) {
		if (x.severity == qa::Finding::FAIL)
			why.push_back(x.check + ": " + x.message);
		else
			warnings.push_back(x);
	}
	if (!ok) {
		bs.invalid++;
		kinds |= REJECT_QUALITY;
	}
	// Duplicates against the comparison set (see the class comment)
	std::vector<const std::vector<qa::Features> *> sets = {&accepted_[job.bank], &retained_[job.bank]};
	if (profile_.crossBankDiversity)
		for (int o = 0; o < BANKS; o++) {
			if (o == job.bank)
				continue;
			bool generatingO = request_.banks[o] && profile_.banks[o].enabled;
			if (!generatingO)
				sets.push_back(&retained_[o]);
			else if (o < job.bank) {
				sets.push_back(&accepted_[o]);
				sets.push_back(&retained_[o]);
			}
		}
	bool exact = false, nearDup = false;
	for (const std::vector<qa::Features> *set : sets)
		for (const qa::Features &other : *set) {
			qa::Similarity sim = qa::compare(f, other);
			score = std::min(score, sim.exact ? 0.0 : sim.score);
			if (sim.exact)
				exact = true;
			else if (qa::nearDuplicate(sim, b.diversity))
				nearDup = true;
		}
	if (exact) {
		bs.exactDuplicates++;
		if (b.diversity.rejectExact && !c.exactSource) {
			why.push_back("exact duplicate of another table");
			kinds |= REJECT_EXACT;
			ok = false;
		}
		else
			warnings.push_back(qa::Finding{qa::Finding::WARN, "duplicate", "exact duplicate of another table (kept: " +
				std::string(c.exactSource ? "exact-source mode" : "duplicates allowed") + ")"});
	}
	else if (nearDup) {
		bs.nearDuplicates++;
		if (b.diversity.rejectNear && !c.exactSource) {
			char t[100];
			snprintf(t, sizeof(t), "near-duplicate (distance %.3f)", score);
			why.push_back(t);
			kinds |= REJECT_NEAR;
			ok = false;
		}
		else
			warnings.push_back(qa::Finding{qa::Finding::WARN, "near-duplicate", "close to another table (kept)"});
	}
	// Related variations: not too far from the source
	if (c.fromSource && !c.exactSource && hasSourceRef_[job.bank] && b.diversity.sourceMaxScore > 0.0) {
		qa::Similarity sim = qa::compare(f, sourceRef_[job.bank]);
		if (!sim.exact && sim.score > b.diversity.sourceMaxScore) {
			char t[120];
			snprintf(t, sizeof(t), "too far from the source (distance %.3f, limit %.3f)", sim.score,
				b.diversity.sourceMaxScore);
			why.push_back(t);
			kinds |= REJECT_SOURCE_DISTANCE;
			ok = false;
		}
	}
	return ok;
}

bool Engine::step() {
	if (finished()) {
		if (!finalised_)
			finalise();
		return false;
	}
	auto t0 = std::chrono::steady_clock::now();
	const Job &job = jobs_[next_];
	const BankProfile &b = profile_.banks[job.bank];
	BankStats &bs = stats_.bank[job.bank];
	SlotOutcome &out = outcomes_[job.bank][job.slot];
	int attemptNumber = attempt_ + 1000 * request_.regeneration[job.bank][job.slot];
	Candidate c = makeCandidate(profile_, job.plan, attemptNumber, library_);
	bs.candidates++;
	stats_.candidates++;
	out.attempts++;
	std::vector<std::string> why;
	std::vector<qa::Finding> warnings;
	qa::Features f;
	double score;
	int kinds = 0;
	bool ok = assess(job, c, why, warnings, f, score, kinds);
	bool advance = false;
	if (ok) {
		CardSlot &slot = staged_.slots[job.bank][job.slot];
		slot.filled = true;
		slot.name = c.name;
		slot.source = "WavPak";
		slot.provenance = c.provenance;
		slot.waveCount = WAVES;
		slot.samples = c.table;
		out.status = SlotOutcome::ACCEPTED;
		out.acceptedAttempt = attemptNumber;
		out.warnings = warnings;
		for (const std::string &n : c.notices)
			out.warnings.push_back(qa::Finding{qa::Finding::WARN, "mutation", n});
		accepted_[job.bank].push_back(f);
		diagnose(job.bank, f);
		bs.accepted++;
		if (job.plan.kind == SlotPlan::SYNTH || job.plan.hybrid)
			bs.recipeCounts[job.plan.recipe]++;
		if (job.plan.kind == SlotPlan::MUTATE)
			bs.sourceTables++;
		advance = true;
	}
	else {
		bs.rejected++;
		std::string reason = "attempt " + std::to_string(attempt_ + 1) + ": ";
		for (size_t i = 0; i < why.size(); i++)
			reason += (i ? "; " : "") + why[i];
		out.rejections.push_back(reason);
		out.rejectionKinds.push_back(kinds);
		// Keep the best structurally valid candidate (rejected only for similarity): fewest similarity reasons, then
		// the most distinct. A candidate that failed a structural or signal check is never kept for acceptance.
		bool structural = (kinds & REJECT_STRUCTURAL) != 0;
		if (structural)
			out.structuralFailures++;
		else
			out.similarityRejections++;
		double badness = (double)why.size() * 10.0 - std::min(score, 1.0);
		if (c.ok && !structural && (out.best.table.empty() || badness < out.bestScore)) {
			out.best = c;
			out.bestScore = badness;
			out.bestAttempt = attemptNumber;
		}
		// Exact-source candidates are the same every attempt: no point retrying
		bool lastAttempt = attempt_ + 1 >= b.maxAttempts || c.exactSource || !c.ok;
		if (lastAttempt) {
			out.status = SlotOutcome::FAILED;
			bs.failed++;
			stats_.warnings.push_back(std::string("Bank ") + (char)('A' + job.bank) + " slot " +
				std::to_string(job.slot + 1) + ": no candidate passed in " + std::to_string(attempt_ + 1) +
				" attempt" + (attempt_ ? "s" : "") + " (last: " + reason + "). The slot is unchanged" +
				(out.best.table.empty() ? std::string("; no candidate was structurally valid.") :
					std::string("; its best structurally valid candidate can be accepted explicitly.")));
			advance = true;
		}
		else {
			attempt_++;
			bs.retries++;
		}
	}
	if (advance) {
		next_++;
		attempt_ = 0;
	}
	elapsed_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	if (finished())
		finalise();
	return !finished();
}

bool Engine::runFor(double milliseconds) {
	auto t0 = std::chrono::steady_clock::now();
	while (step())
		if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() >= milliseconds)
			return true;
	return false;
}

void Engine::summarise() {
	// Diagnostics (kept up to date by diagnose()): each table's nearest neighbour, and the bank means
	stats_.nearestScores.clear();
	for (int b = 0; b < BANKS; b++)
		stats_.bank[b].nearestScoreMean = 0.0;
	for (size_t i = 0; i < generated_.size(); i++) {
		if (nearest_[i] < 1e9)
			stats_.nearestScores.push_back(nearest_[i]);
		int b = generated_[i].first;
		if (nearestSame_[i] < 1e9)
			stats_.bank[b].nearestScoreMean += nearestSame_[i] / std::max<size_t>(1, accepted_[b].size());
	}
}

void Engine::diagnose(int bank, const qa::Features &f) {
	double nearest = 1e9, nearestSame = 1e9;
	for (size_t j = 0; j < generated_.size(); j++) {
		qa::Similarity s = qa::compare(f, generated_[j].second);
		double d = s.exact ? 0.0 : s.score;
		nearest = std::min(nearest, d);
		nearest_[j] = std::min(nearest_[j], d);
		if (generated_[j].first == bank) {
			nearestSame = std::min(nearestSame, d);
			nearestSame_[j] = std::min(nearestSame_[j], d);
		}
		else if (qa::nearDuplicate(s, profile_.banks[bank].diversity))
			stats_.warnings.push_back(std::string("Diversity: a table in bank ") + (char)('A' + generated_[j].first) +
				" is " + (s.exact ? "identical" : "close") + " to one in bank " + (char)('A' + bank) +
				(profile_.crossBankDiversity ? "" : " (cross-bank diversity is off, so both were kept)"));
	}
	generated_.push_back({bank, f});
	nearest_.push_back(nearest);
	nearestSame_.push_back(nearestSame);
}

bool Engine::acceptBest(int bank, int slot) {
	SlotOutcome &out = outcomes_[bank][slot];
	if (!out.canAcceptBest())
		return false;
	CardSlot &s = staged_.slots[bank][slot];
	s.filled = true;
	s.name = out.best.name;
	s.source = "WavPak";
	s.provenance = out.best.provenance + " accepted=user-override";
	s.waveCount = WAVES;
	s.samples = out.best.table;
	out.status = SlotOutcome::ACCEPTED;
	out.acceptedAttempt = out.bestAttempt;
	qa::Features f = qa::analyse(s.samples);
	accepted_[bank].push_back(f);
	diagnose(bank, f);
	out.warnings.push_back(qa::Finding{qa::Finding::WARN, "override", "accepted by the user despite: " +
		(out.rejections.empty() ? std::string("?") : out.rejections.back())});
	stats_.bank[bank].failed--;
	stats_.bank[bank].accepted++;
	stats_.failed--;
	stats_.accepted++;
	summarise();
	return true;
}

void Engine::finalise() {
	finalised_ = true;
	stats_.accepted = stats_.failed = stats_.rejected = stats_.exactDuplicates = stats_.nearDuplicates =
		stats_.invalid = stats_.retries = 0;
	for (int b = 0; b < BANKS; b++) {
		const BankStats &s = stats_.bank[b];
		stats_.accepted += s.accepted;
		stats_.failed += s.failed;
		stats_.rejected += s.rejected;
		stats_.exactDuplicates += s.exactDuplicates;
		stats_.nearDuplicates += s.nearDuplicates;
		stats_.invalid += s.invalid;
		stats_.retries += s.retries;
	}
	stats_.milliseconds = elapsed_;
	if (cancelled_)
		stats_.warnings.push_back("Cancelled: nothing from this operation is applied unless committed");
	summarise();
	if (profile_.crossBankDiversity)
		stats_.warnings.push_back("Cross-bank diversity was on: a bank's result can depend on the banks before it, so "
			"regenerating one bank alone may differ from a full generation");
}

// ---------------------------------------------------------------------------------------------------------------------

Transaction::Transaction(const CardImage &live) : before_(live.fingerprint()) {}

bool Transaction::commit(CardImage &live, const CardImage &staged, std::string *error) {
	if (committed_) {
		if (error)
			*error = "already committed";
		return false;
	}
	if (live.fingerprint() != before_) {
		if (error)
			*error = "the card changed while generating: generate again to include the changes";
		return false;
	}
	previous_ = live;
	live = staged;
	committedImage_ = staged;
	after_ = live.fingerprint();
	committed_ = true;
	return true;
}

bool Transaction::undo(CardImage &live, std::string *error) {
	if (!canUndo()) {
		if (error)
			*error = "nothing to undo";
		return false;
	}
	if (live.fingerprint() != after_) {
		if (error)
			*error = "the card changed after generating, so undoing would lose those changes";
		return false;
	}
	live = previous_;
	undone_ = true;
	return true;
}

bool Transaction::redo(CardImage &live, std::string *error) {
	if (!canRedo()) {
		if (error)
			*error = "nothing to redo";
		return false;
	}
	if (live.fingerprint() != before_) {
		if (error)
			*error = "the card changed after the undo, so redoing would lose those changes";
		return false;
	}
	live = committedImage_;
	undone_ = false;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Profile text format (version 1):
//   osiris-wavpak-profile 1
//   pack <name>                      (pack profiles only)
//   seed <16 hex digits>
//   crossbank <0|1>
//   bank <A-D> <name>                (bank profiles: "bank - <name>")
//   <key> <values...>                one setting per line, until the next "bank" or "end"
//   end
// Recipe lines: recipe <Type> <count> <weight> <bLo> <bHi> <mLo> <mHi> <gLo> <gHi> <kMin> <kMax>
// Unknown keys are an error (a typo shouldn't silently drop a setting). Names run to the end of the line.

/** A number as short as "%g" when that reads back exactly, otherwise with all the digits it needs (Milestone 5:
profiles in sessions must give back bit-identical settings, or a table couldn't be made again). Values that "%g"
already wrote exactly are written as before. */
static std::string num(double v, bool isFloat) {
	char t[40];
	snprintf(t, sizeof(t), "%g", v);
	double back = strtod(t, nullptr);
	if (isFloat ? (float)back == (float)v : back == v)
		return t;
	snprintf(t, sizeof(t), isFloat ? "%.9g" : "%.17g", v);
	return t;
}
static std::string F(float v) {
	return num(v, true);
}
static std::string D(double v) {
	return num(v, false);
}

static void writeBank(std::ostringstream &o, const BankProfile &b) {
	o << "enabled " << b.enabled << "\ntables " << b.tables << "\nexactCounts " << b.exactCounts << "\nshuffle "
	  << b.shuffle << "\n";
	for (const Recipe &r : b.recipes)
		o << "recipe " << gen::typeName(r.type) << " " << r.count << " " << F(r.weight) << " " << F(r.brightness.lo) << " "
		  << F(r.brightness.hi) << " " << F(r.movement.lo) << " " << F(r.movement.hi) << " " << F(r.grit.lo) << " "
		  << F(r.grit.hi) << " " << r.keyMin << " " << r.keyMax << "\n";
	o << "source " << (int)b.source << "\nsourceCount " << b.sourceCount << "\nexactSource " << b.exactSource
	  << "\nmutation " << (int)b.mutation << "\n";
	if (b.customMutation) {
		o << "customMutation";
		for (float v : b.custom)
			o << " " << F(v);
		o << "\n";
	}
	o << "strength " << F(b.strength.lo) << " " << F(b.strength.hi) << "\npreservation " << F(b.preservation.lo) << " "
	  << F(b.preservation.hi) << "\nhybrid " << F(b.hybrid.lo) << " " << F(b.hybrid.hi) << "\nmutationMovement "
	  << F(b.movementOfMutation) << "\n";
	o << "bandwidth " << b.bandwidth << "\nnormalise " << (int)b.normalise << "\nfloor " << F(b.fundamentalFloor)
	  << "\nprotectFundamental " << (int)b.protectFundamental << "\nvintage " << (int)b.vintage << " " << F(b.vintageShare)
	  << "\n";
	// Milestone 5 settings: written only when they differ from the default, so profiles that don't use them stay
	// exactly as Milestone 4 wrote them
	if (!b.protectedHarmonics.empty()) {
		o << "protectHarmonics";
		for (int h : b.protectedHarmonics)
			o << " " << h;
		o << "\n";
	}
	if (b.protectKeyframes)
		o << "protectKeyframes 1\n";
	if (b.gain != evo::Mutation::SOURCE_LEVEL)
		o << "gain " << (int)b.gain << "\n";
	if (b.diversityPreset != DIVERSITY_BALANCED)
		o << "diversityPreset " << (int)b.diversityPreset << "\n";
	if (b.diversity.sourceMaxScore > 0.0)
		o << "sourceDistance " << D(b.diversity.sourceMaxScore) << "\n";
	o << "motions";
	for (gen::Motion m : b.motions)
		o << " " << (int)m;
	o << "\nattempts " << b.maxAttempts << "\n";
	o << "diversity " << (int)b.diversity.rejectExact << " " << (int)b.diversity.rejectNear << " "
	  << D(b.diversity.nearScore) << " " << D(b.diversity.nearCorrelation) << "\nquality "
	  << (int)b.quality.fundPhaseStability << " " << D(b.quality.fundPhaseStepMax) << " " << D(b.quality.rmsStepMaxDb)
	  << " " << D(b.quality.continuityMax) << " " << D(b.quality.dcMaxDbfs) << "\n";
}

std::string saveProfile(const PackProfile &p) {
	std::ostringstream o;
	o << "osiris-wavpak-profile 1\npack " << p.name << "\nseed " << seeds::toHex(p.masterSeed) << "\ncrossbank "
	  << p.crossBankDiversity << "\n";
	for (int b = 0; b < BANKS; b++) {
		o << "bank " << (char)('A' + b) << " " << p.banks[b].name << "\n";
		writeBank(o, p.banks[b]);
	}
	o << "end\n";
	return o.str();
}

std::string saveBankProfile(const BankProfile &b) {
	std::ostringstream o;
	o << "osiris-wavpak-profile 1\nbank - " << b.name << "\n";
	writeBank(o, b);
	o << "end\n";
	return o.str();
}

static bool readBankLine(BankProfile &b, const std::string &key, std::istringstream &in, std::string *error) {
	int i;
	double x, y;
	if (key == "enabled") { in >> i; b.enabled = i; }
	else if (key == "tables") in >> b.tables;
	else if (key == "exactCounts") { in >> i; b.exactCounts = i; }
	else if (key == "shuffle") { in >> i; b.shuffle = i; }
	else if (key == "recipe") {
		std::string type;
		Recipe r;
		in >> type >> r.count >> r.weight >> r.brightness.lo >> r.brightness.hi >> r.movement.lo >> r.movement.hi >>
			r.grit.lo >> r.grit.hi >> r.keyMin >> r.keyMax;
		bool found = false;
		for (int t = 0; t < gen::TYPE_COUNT; t++)
			if (type == gen::typeName((gen::Type)t)) {
				r.type = (gen::Type)t;
				found = true;
			}
		if (!found) {
			*error = "unknown recipe \"" + type + "\"";
			return false;
		}
		b.recipes.push_back(r);
	}
	else if (key == "source") { in >> i; b.source = (SourceMode)std::max(0, std::min(i, (int)SOURCE_MODE_COUNT - 1)); }
	else if (key == "sourceCount") in >> b.sourceCount;
	else if (key == "exactSource") { in >> i; b.exactSource = i; }
	else if (key == "mutation") { in >> i; b.mutation = (MutationPreset)std::max(0, std::min(i, (int)MUTATION_PRESET_COUNT - 1)); }
	else if (key == "protectHarmonics") {
		b.protectedHarmonics.clear();
		while (in >> i) {
			if (i < 1 || i > 127) {
				*error = "protected harmonics must be 1 to 127";
				return false;
			}
			b.protectedHarmonics.push_back(i);
		}
		return true;
	}
	else if (key == "protectKeyframes") { in >> i; b.protectKeyframes = i; }
	else if (key == "gain") { in >> i; b.gain = (evo::Mutation::Gain)std::max(0, std::min(i, (int)evo::Mutation::NORMALISED)); }
	else if (key == "diversityPreset") { in >> i; b.diversityPreset = (DiversityPreset)std::max(0, std::min(i, (int)DIVERSITY_PRESET_COUNT - 1)); }
	else if (key == "sourceDistance") in >> b.diversity.sourceMaxScore;
	else if (key == "customMutation") {
		for (float &v : b.custom) {
			in >> x;
			v = (float)x;
		}
		b.customMutation = true;
	}
	else if (key == "strength") { in >> x >> y; b.strength = {(float)x, (float)y}; }
	else if (key == "preservation") { in >> x >> y; b.preservation = {(float)x, (float)y}; }
	else if (key == "hybrid") { in >> x >> y; b.hybrid = {(float)x, (float)y}; }
	else if (key == "mutationMovement") { in >> x; b.movementOfMutation = (float)x; }
	else if (key == "bandwidth") in >> b.bandwidth;
	else if (key == "normalise") { in >> i; b.normalise = (gen::Normalise)std::max(0, std::min(i, (int)gen::NORM_COUNT - 1)); }
	else if (key == "floor") { in >> x; b.fundamentalFloor = (float)x; }
	else if (key == "protectFundamental") { in >> i; b.protectFundamental = i; }
	else if (key == "vintage") { in >> i >> x; b.vintage = (gen::Vintage)std::max(0, std::min(i, (int)gen::VINTAGE_COUNT - 1)); b.vintageShare = (float)x; }
	else if (key == "motions") {
		b.motions.clear();
		while (in >> i)
			b.motions.push_back((gen::Motion)std::max(0, std::min(i, (int)gen::MOTION_COUNT - 1)));
		return true;
	}
	else if (key == "attempts") in >> b.maxAttempts;
	else if (key == "diversity") {
		int e, n;
		in >> e >> n >> b.diversity.nearScore >> b.diversity.nearCorrelation;
		b.diversity.rejectExact = e;
		b.diversity.rejectNear = n;
	}
	else if (key == "quality") {
		in >> i >> b.quality.fundPhaseStepMax >> b.quality.rmsStepMaxDb >> b.quality.continuityMax >> b.quality.dcMaxDbfs;
		b.quality.fundPhaseStability = i;
	}
	else {
		*error = "unknown setting \"" + key + "\"";
		return false;
	}
	if (in.fail()) {
		*error = "bad value for \"" + key + "\"";
		return false;
	}
	return true;
}

static bool parse(const std::string &text, PackProfile *pack, BankProfile *single, std::string *error) {
	std::istringstream lines(text);
	std::string line, err;
	BankProfile *current = nullptr;
	bool header = false, ended = false;
	int lineNo = 0;
	while (std::getline(lines, line)) {
		lineNo++;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty())
			continue;
		std::istringstream in(line);
		std::string key;
		in >> key;
		auto rest = [&]() {
			std::string r;
			std::getline(in, r);
			size_t s = r.find_first_not_of(' ');
			return s == std::string::npos ? std::string() : r.substr(s);
		};
		if (!header) {
			int v = 0;
			in >> v;
			if (key != "osiris-wavpak-profile" || v != 1) {
				*error = "not an Osiris WavPak profile (version 1)";
				return false;
			}
			header = true;
			continue;
		}
		if (key == "end") {
			ended = true;
			break;
		}
		if (key == "pack" && pack)
			pack->name = rest();
		else if (key == "seed" && pack) {
			std::string h;
			in >> h;
			if (!seeds::fromHex(h, &pack->masterSeed)) {
				*error = "line " + std::to_string(lineNo) + ": bad seed";
				return false;
			}
		}
		else if (key == "crossbank" && pack) {
			int i = 0;
			in >> i;
			pack->crossBankDiversity = i;
		}
		else if (key == "bank") {
			std::string letter;
			in >> letter;
			std::string name = rest();
			if (pack) {
				if (letter.size() != 1 || letter[0] < 'A' || letter[0] > 'D') {
					*error = "line " + std::to_string(lineNo) + ": bank must be A-D";
					return false;
				}
				current = &pack->banks[letter[0] - 'A'];
			}
			else
				current = single;
			*current = BankProfile();
			current->name = name;
		}
		else if (current) {
			if (!readBankLine(*current, key, in, &err)) {
				*error = "line " + std::to_string(lineNo) + ": " + err;
				return false;
			}
		}
		else {
			*error = "line " + std::to_string(lineNo) + ": \"" + key + "\" outside a bank";
			return false;
		}
	}
	if (!header || !ended) {
		*error = !header ? "empty profile" : "the profile is incomplete (no \"end\")";
		return false;
	}
	return true;
}

bool loadProfile(const std::string &text, PackProfile *out, std::string *error) {
	PackProfile p;
	for (BankProfile &b : p.banks)
		b = BankProfile();
	if (!parse(text, &p, nullptr, error))
		return false;
	*out = p;
	return true;
}

bool loadBankProfile(const std::string &text, BankProfile *out, std::string *error) {
	BankProfile b;
	if (!parse(text, nullptr, &b, error))
		return false;
	*out = b;
	return true;
}

} // namespace pak
