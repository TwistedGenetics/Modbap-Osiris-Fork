#pragma once

/** WavPak bank generation engine (WavPak Phase 1, item 12), with quality and diversity (item 13) and staging (item 14).

A WavPak is four banks of up to 32 tables. Each bank has its own profile: what it's made from (random synthesis, a
captured source through the mutation engine, hybrid synthesis, or a mixture), which recipes in what numbers, the
parameter ranges, bandwidth, normalisation, fundamental protection, vintage, and its quality and diversity settings.

Everything is deterministic from one 64-bit master seed (seeds.hpp):
- a bank's plan (which recipe or source goes in which slot, and each slot's place in the parameter strata) comes from
  (master, PLAN or PARAMS, bank, recipe) and the bank's own profile only;
- a slot's table comes from (master, SYNTH or MUTATION, bank, slot, attempt, recipe);
- acceptance depends only on the slot's own candidates and the content it is compared with (see Engine).
So a bank or a slot can be regenerated on its own, and nothing outside it changes.

Nothing here touches the live card: the Engine fills a staged CardImage, which a Transaction (below) commits as one
undoable operation.
No UI, no file I/O, no libraries. */

#include "generator.hpp"
#include "mutation.hpp"
#include "quality.hpp"
#include "snapshot.hpp"

#include <stdint.h>
#include <string>
#include <vector>

namespace pak {

static const int BANKS = 4;
static const int SLOTS = 32;
static const int WAVES = 32;

struct Range {
	float lo, hi;
};

/** One recipe in a bank: how many tables of it (exact counts) or how much of the bank (weights), and its ranges */
struct Recipe {
	gen::Type type = gen::REESE;
	int count = 0;        // exact-count mode
	float weight = 0.f;   // weighted mode
	Range brightness = {0.f, 1.f}, movement = {0.f, 1.f}, grit = {0.f, 1.f};
	int keyMin = 2, keyMax = 8;
};

/** The starting ranges for a recipe: the specification's table (section 10) for Sub, Reese, Neuro, Talking, Hoover,
Acid, Warm and Evolving; ours for the rest (documented in ALGORITHMS.md section 12) */
Recipe recipeDefaults(gen::Type t);

enum SourceMode {
	SYNTHESIS, // every slot from the recipes
	SOURCE,    // every slot from the bank's source through the mutation engine
	HYBRID,    // every slot from the source, blended with the slot's recipe (hybrid synthesis)
	MIXED,     // `sourceCount` slots from the source, the rest from the recipes
	SOURCE_MODE_COUNT
};
const char *sourceModeName(SourceMode m);

enum MutationPreset { SUBTLE, MODERATE, AGGRESSIVE, EXPERIMENTAL, MUTATION_PRESET_COUNT };
const char *mutationPresetName(MutationPreset p);

/** Diversity presets (Milestone 5): starting points for a bank's near-duplicate settings. They set `nearScore`,
`nearCorrelation`, `rejectNear` and `sourceMaxScore` only: exact-duplicate rejection is its own setting and no preset
changes it. The values are in ALGORITHMS.md section 16; CUSTOM leaves the settings as the user set them. Nothing
relaxes a threshold on its own: an unresolved slot stays unresolved until the user decides. */
enum DiversityPreset { DIVERSITY_OFF, DIVERSITY_RELATED, DIVERSITY_BALANCED, DIVERSITY_DIVERSE, DIVERSITY_STRICT,
	DIVERSITY_CUSTOM, DIVERSITY_PRESET_COUNT };
const char *diversityPresetName(DiversityPreset p);
/** Applies a preset's values to `d` (CUSTOM changes nothing) */
void applyDiversityPreset(DiversityPreset p, qa::DiversitySettings *d);

struct BankProfile {
	std::string name = "Bank";
	bool enabled = true;
	int tables = 32;
	bool exactCounts = true;  // counts are exact; otherwise weights are apportioned (stratified)
	bool shuffle = true;      // slot order randomised, the distribution kept
	std::vector<Recipe> recipes;

	SourceMode source = SYNTHESIS;
	int sourceId = 0;          // snap::Library id (SOURCE, HYBRID, MIXED). The snapshot's scope (whole table, wave, range,
	                           // keyframes) is the source.
	int sourceCount = 0;       // MIXED: slots from the source
	bool exactSource = false;  // source slots copy the source (preservation 1, nothing mutated)
	MutationPreset mutation = MODERATE;
	DiversityPreset diversityPreset = DIVERSITY_BALANCED; // what the UI shows; `diversity` holds the values used
	/** Individual operation strengths instead of the preset (review response 05, M3-4): amplitude, phase, envelope,
	tilt, add/remove, formant, nonlinear and movement, as in evo::Mutation. `strength` still scales them per slot. */
	bool customMutation = false;
	float custom[8] = {0.35f, 0.2f, 0.4f, 0.3f, 0.2f, 0.3f, 0.15f, 0.5f};
	Range strength = {0.6f, 1.4f};     // scales every operation of the preset, per slot (stratified)
	Range preservation = {0.2f, 0.6f}; // per slot (stratified)
	Range hybrid = {0.3f, 0.8f};       // HYBRID: amount per slot (stratified)
	float movementOfMutation = -1.f;   // overrides the preset's mutation movement when >= 0

	int bandwidth = 127;
	gen::Normalise normalise = gen::NORM_WAVE_PEAK;
	float fundamentalFloor = 0.f;
	bool protectFundamental = true; // source slots: the fundamental is kept; bass synthesis: its phase must stay put
	std::vector<int> protectedHarmonics; // source slots: more harmonics kept exactly as in the source (2..127)
	bool protectKeyframes = false;       // source slots: the snapshot's keyframe-marked waves are copied exactly
	evo::Mutation::Gain gain = evo::Mutation::SOURCE_LEVEL; // source slots: how the result's level is set
	gen::Vintage vintage = gen::VINTAGE_OFF;
	float vintageShare = 0.f;       // fraction of the bank's tables that get `vintage` (stratified)
	std::vector<gen::Motion> motions; // motions to spread over the bank; empty: every recipe's own default

	int maxAttempts = 8;            // candidates per slot, then the slot is reported as failed
	qa::DiversitySettings diversity;
	qa::Requirements quality;       // `waves`, `bandwidth`, `fundShareMin`, `vintage` and `fromSource` are set per slot
};

struct PackProfile {
	std::string name = "WavPak";
	uint64_t masterSeed = 0;
	bool crossBankDiversity = false; // compare against other banks for acceptance too (see Engine)
	BankProfile banks[BANKS];
};

/** TWISTED GENETICS — JUNGLE & DNB VOL. 1 (specification section 7), exact counts */
PackProfile jungleDnbVol1();

/** Starting bank profiles (specification section 8): names, and a profile by name (empty recipes if unknown) */
std::vector<std::string> bankProfileNames();
BankProfile bankProfile(const std::string &name);

/** Problems that stop a bank from being generated (counts that don't add up, no source, bad ranges...) */
std::vector<std::string> validate(const BankProfile &b, const snap::Library *library);

/** Text form of a profile, for saved and user-defined profiles (format in wavpak.cpp; stable, line-based) */
std::string saveProfile(const PackProfile &p);
bool loadProfile(const std::string &text, PackProfile *out, std::string *error);
std::string saveBankProfile(const BankProfile &b);
bool loadBankProfile(const std::string &text, BankProfile *out, std::string *error);

/** What one slot will be: decided before any audio is made */
struct SlotPlan {
	int bank = 0, slot = 0;
	enum Kind { SYNTH, MUTATE } kind = SYNTH;
	gen::Type recipe = gen::REESE; // SYNTH; the hybrid recipe for MUTATE in HYBRID mode
	bool hybrid = false;
	// Strata positions (0..1) in each dimension; the attempt adds jitter inside the stratum
	float brightness = 0.5f, movement = 0.5f, grit = 0.5f, keyframes = 0.5f, strength = 0.5f, preserve = 0.5f,
		hybridAmount = 0.5f;
	int stratum[7] = {0, 0, 0, 0, 0, 0, 0};
	int strata[7] = {1, 1, 1, 1, 1, 1, 1};
	gen::Motion motion = gen::SWEEP;
	bool motionSet = false;
	gen::Vintage vintage = gen::VINTAGE_OFF;
	float strengthScale = 1.f; // Request::strengthScale for this slot (source slots)
};

/** The mutation settings a bank's source slots start from (preset or custom operations, protection, gain,
bandwidth), before each slot's strength, preservation and hybrid amount are applied */
evo::Mutation bankMutation(const BankProfile &b);

/** The plan for a whole bank (one entry per table, in slot order). Depends only on the bank's profile, the master seed
and the bank number. */
std::vector<SlotPlan> planBank(const PackProfile &p, int bank);

/** A table made from a plan at an attempt, and everything needed to make it again */
struct Candidate {
	std::vector<float> table;
	std::string name;
	std::string provenance;
	gen::Params params;  // SYNTH
	evo::Mutation mutation; // MUTATE
	bool fromSource = false;
	bool exactSource = false;
	std::vector<std::string> notices;
	bool ok = true;
	std::string error;
};
Candidate makeCandidate(const PackProfile &p, const SlotPlan &plan, int attempt, const snap::Library *library);

// ---------------------------------------------------------------------------------------------------------------------
// Card image: the card as plain data (the app's osiris::Card is converted by wavpak_card.cpp)

struct CardSlot {
	bool filled = false;
	std::string name, source, provenance;
	int waveCount = 0;
	std::vector<float> samples;
};

struct CardImage {
	std::string pack[BANKS];
	CardSlot slots[BANKS][SLOTS];
	/** Fingerprint of every slot's content and names (to notice the live card changing under a transaction) */
	uint64_t fingerprint() const;
};

// ---------------------------------------------------------------------------------------------------------------------

struct Request {
	bool banks[BANKS] = {true, true, true, true};
	enum Fill {
		REPLACE,        // every slot of the selected banks (locked slots excepted)
		EMPTY_ONLY,     // only empty slots of the selected banks
		SELECTED_SLOTS, // only the slots marked in `slots`
	} fill = REPLACE;
	bool slots[BANKS][SLOTS] = {};
	bool locked[BANKS][SLOTS] = {};
	/** How many times each slot has been regenerated before: the slot's attempts are numbered from 1000 x this, so
	"regenerate" gives a new table while staying deterministic (the count is kept in the slot's provenance) */
	int regeneration[BANKS][SLOTS] = {};
	/** Per-slot multiplier on the bank's mutation strength for this request ("Retry Stronger"); 1 = as the profile
	says. Recorded in the table's provenance and in the session, so the table can be made again exactly. */
	float strengthScale[BANKS][SLOTS];
	Request() {
		for (int b = 0; b < BANKS; b++)
			for (int s = 0; s < SLOTS; s++)
				strengthScale[b][s] = 1.f;
	}
};

struct BankStats {
	int requested = 0, accepted = 0, failed = 0, candidates = 0, rejected = 0, exactDuplicates = 0,
		nearDuplicates = 0, invalid = 0, retries = 0;
	int recipeCounts[gen::TYPE_COUNT] = {};
	int sourceTables = 0;
	double nearestScoreMean = 0.0; // diagnostic: mean distance to the nearest other table in the bank
};

struct Stats {
	BankStats bank[BANKS];
	int requested = 0, accepted = 0, failed = 0, candidates = 0, rejected = 0, exactDuplicates = 0, nearDuplicates = 0,
		invalid = 0, retries = 0;
	double milliseconds = 0.0;
	uint64_t masterSeed = 0;
	int version = 2;
	std::vector<std::string> warnings; // quality warnings, unresolved diversity, failures, cross-bank near-duplicates
	std::vector<double> nearestScores;  // diagnostic distribution: every generated table's nearest neighbour (any bank)
};

/** Why a candidate was rejected (a bit set: one candidate can fail for several reasons) */
enum Rejection {
	REJECT_INVALID = 1,         // structural: the candidate couldn't be made (a refused mutation, a bad source)
	REJECT_QUALITY = 2,         // signal: a quality check failed (DC, continuity, bandwidth, level steps...)
	REJECT_EXACT = 4,           // similarity: an exact duplicate (exported PCM) of a compared table
	REJECT_NEAR = 8,            // similarity: a near-duplicate of a compared table
	REJECT_SOURCE_DISTANCE = 16 // similarity: further from the bank's source than the bank allows
};
static const int REJECT_STRUCTURAL = REJECT_INVALID | REJECT_QUALITY;
static const int REJECT_SIMILARITY = REJECT_EXACT | REJECT_NEAR | REJECT_SOURCE_DISTANCE;

/** What happened to one slot */
struct SlotOutcome {
	enum Status { UNTOUCHED, PENDING, ACCEPTED, FAILED } status = UNTOUCHED;
	int attempts = 0;
	std::vector<std::string> rejections; // why each rejected candidate was rejected
	std::vector<int> rejectionKinds;     // Rejection bits, one per entry of `rejections`
	int structuralFailures = 0;          // candidates that failed a structural or signal check
	int similarityRejections = 0;        // structurally valid candidates rejected only for similarity
	std::vector<qa::Finding> warnings;
	/** FAILED: the best structurally valid candidate (it passed every quality check and was rejected only for
	similarity), for the user to accept explicitly. Empty if every candidate failed a structural or signal check:
	invalid audio is never offered. */
	Candidate best;
	double bestScore = 1e9;
	/** The attempt number makeCandidate() was given for the accepted table (ACCEPTED) and for `best` (FAILED), with
	the regeneration offset included, and the slot's plan: with the bank profile and master seed, everything needed
	to make that exact table again (reproduce()). */
	int acceptedAttempt = -1, bestAttempt = -1;
	SlotPlan plan;
	/** Kinds of failure seen (Rejection bits, ORed) */
	int kinds() const {
		int k = 0;
		for (int x : rejectionKinds)
			k |= x;
		return k;
	}
	bool canAcceptBest() const { return status == FAILED && !best.table.empty(); }
};

/** Generates into a staged copy of a card, a candidate at a time, so a UI can run it in slices (step() or runFor())
and cancel it. The live card is never touched.

Acceptance of a candidate for slot (b, s) depends on:
- its own quality checks;
- exact and near duplicates among the comparison set: the tables already accepted in bank b during this operation,
  and every retained table in bank b (slots that aren't being regenerated, including locked ones);
- with crossBankDiversity, also every retained table in other banks that aren't being regenerated, and the tables
  accepted earlier in this operation in banks before b (banks are processed A to D, slots in order).
Without crossBankDiversity, a bank's result depends on nothing outside it, so regenerating bank C alone gives exactly
what a full generation would have given it (with the same seed and the same retained content in C). With it, a bank's
result can depend on the banks before it, and regenerating a bank alone can differ from a full generation; the
statistics say so. Similarity across banks is always measured and reported, whatever the setting. */
class Engine {
public:
	Engine(const PackProfile &profile, const snap::Library *library, const CardImage &current, const Request &request);

	/** Configuration problems found before starting (if any, nothing is generated) */
	const std::vector<std::string> &problems() const { return problems_; }

	/** Makes and assesses one candidate. False once finished (or cancelled). */
	bool step();
	/** Runs steps until `milliseconds` have passed or it's finished. False once finished. */
	bool runFor(double milliseconds);
	void cancel() { cancelled_ = true; }
	bool cancelled() const { return cancelled_; }
	bool finished() const;
	/** 0..1 */
	double progress() const;

	/** The staged card: the current card with accepted tables in place */
	const CardImage &staged() const { return staged_; }
	const SlotOutcome &outcome(int bank, int slot) const { return outcomes_[bank][slot]; }
	/** Puts a failed slot's best structurally valid candidate into the staged card anyway (the user's decision).
	False if the slot has none: a candidate that failed a structural or signal check is never accepted. */
	bool acceptBest(int bank, int slot);
	const Request &request() const { return request_; }
	const PackProfile &profile() const { return profile_; }
	/** Final statistics (complete once finished) */
	const Stats &stats() const { return stats_; }

private:
	struct Job {
		int bank, slot;
		SlotPlan plan;
	};
	PackProfile profile_;
	const snap::Library *library_;
	CardImage staged_;
	Request request_;
	std::vector<std::string> problems_;
	std::vector<Job> jobs_;
	size_t next_ = 0;
	int attempt_ = 0;
	bool cancelled_ = false, finalised_ = false;
	SlotOutcome outcomes_[BANKS][SLOTS];
	std::vector<qa::Features> retained_[BANKS]; // tables kept in each bank (not being regenerated)
	std::vector<qa::Features> accepted_[BANKS]; // tables accepted in each bank during this operation
	Stats stats_;
	double elapsed_ = 0.0;
	std::vector<std::pair<int, qa::Features>> generated_; // every accepted table, for the diagnostics
	std::vector<double> nearest_, nearestSame_;          // running nearest-neighbour distances, per generated table

	bool hasSourceRef_[BANKS] = {false, false, false, false};
	qa::Features sourceRef_[BANKS]; // the bank's source placed in a table unchanged (for sourceMaxScore)

	bool assess(const Job &job, Candidate &c, std::vector<std::string> &why, std::vector<qa::Finding> &warnings,
		qa::Features &features, double &score, int &kinds);
	/** Diagnostics for a newly accepted table: its distance to every table accepted before (any bank), updated both
	ways, so no step has to compare everything at the end */
	void diagnose(int bank, const qa::Features &f);
	void summarise();
	void finalise();
};

/** Makes one table again from what its record holds: the bank's profile and the master seed it was made with, its
slot plan (planBank(), with the strength scale), the attempt number, and its source (when it has one). The result is
bit-identical to the table the engine accepted: acceptance never changes a candidate, it only chooses among them. */
Candidate reproduce(const BankProfile &bank, uint64_t masterSeed, int bankIndex, int slot, int attempt,
	float strengthScale, const snap::Snapshot *source);

/** One generation as a single, undoable change to a card (item 14).

	Transaction t(live);            // remembers the card as it was
	Engine e(profile, &lib, live, request);   ... run, cancel or finish ...
	t.commit(live, e.staged(), &error);       // the only point where the live card changes
	t.undo(live, &error);           // puts it back

Cancelling or a failure is a rollback by construction: the live card was never written, so there is nothing to
undo. commit() refuses if the live card changed after the transaction began (the staged card was made from an older
state); undo() refuses if the card changed after the commit. */
class Transaction {
public:
	explicit Transaction(const CardImage &live);
	bool commit(CardImage &live, const CardImage &staged, std::string *error);
	bool canUndo() const { return committed_ && !undone_; }
	bool undo(CardImage &live, std::string *error);
	/** After an undo: puts the committed change back (Phase 2, response 09: undo and redo). Refuses if the card changed
	after the undo. */
	bool canRedo() const { return committed_ && undone_; }
	bool redo(CardImage &live, std::string *error);

private:
	uint64_t before_;
	CardImage previous_, committedImage_;
	uint64_t after_ = 0;
	bool committed_ = false, undone_ = false;
};

} // namespace pak
