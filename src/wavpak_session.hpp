#pragma once

/** A WavPak session (Milestone 5): everything the Generate WavPak window needs to reopen a project and regenerate it.

Saved inside .osiriscard projects (cardio.cpp, the optional "wavpak" key), so a project carries:
- the pack profile: every bank's settings, recipes, mutation, diversity and quality settings, and the master seed
  (wavpak.hpp's profile text, unchanged);
- the captured sources (snapshots), with their samples bit for bit and their fingerprints, so a bank that was made
  from the editor can be regenerated after the editor has moved on;
- slot locks and each slot's regeneration count (so "regenerate" stays deterministic after reopening);
- custom bank profiles the user saved;
- the algorithm version the session was made with.
Derived seeds and each table's recipe are in every generated slot's provenance, which the project already keeps.

No UI and no file I/O: text in, text out. */

#include "snapshot.hpp"
#include "wavpak.hpp"

#include <string>
#include <utility>
#include <vector>

namespace pak {

/** The engine's algorithm version (the `pak` value in provenance) */
int algorithmVersion();

/** How one table on the card was made: enough to make it again exactly (pak::reproduce), whatever has changed in
the session since (bank settings edited, seed changed, source refreshed or cleared). Kept for every table the
window commits: first-run tables, retries, regenerated slots, Retry Stronger, and best candidates accepted by the
user. */
struct TableRecord {
	bool used = false;
	int profile = -1;          // index into Session::recordProfiles: the bank's settings at the time
	uint64_t masterSeed = 0;
	int attempt = 0;           // with the regeneration offset
	float strengthScale = 1.f; // Retry Stronger
	uint64_t source = 0;       // the source's fingerprint (0: synthesis)
};

struct Session {
	PackProfile profile;
	snap::Library library;
	bool locked[BANKS][SLOTS] = {};
	int regeneration[BANKS][SLOTS] = {};
	Request::Fill fill = Request::REPLACE;
	/** Saved bank profiles: name and profile */
	std::vector<std::pair<std::string, BankProfile>> customProfiles;
	/** The algorithm version the session was saved with (set by loadSession; algorithmVersion() for a new one).
	A session from another version can still be loaded, but regenerating may not give the same tables. */
	int savedAlgorithm = 0;

	/** Records of the tables on the card (see TableRecord), the distinct bank settings they used, and sources that
	have since left the library (refreshed or cleared) but that records still need */
	TableRecord records[BANKS][SLOTS];
	std::vector<BankProfile> recordProfiles;
	std::vector<snap::Snapshot> archive;

	/** Index of `b` in recordProfiles, adding it if it isn't there (compared as profile text, source excluded) */
	int recordProfile(const BankProfile &b);
	/** A source by fingerprint, in the library or the archive */
	const snap::Snapshot *findSource(uint64_t fingerprint) const;
	/** Before a source leaves the library: keep it in the archive if a record needs it (or `needed` says so: records
	not committed yet) */
	void archiveIfUsed(const snap::Snapshot &s, bool needed = false);
	/** The record for a table the engine accepted (attempt = SlotOutcome::acceptedAttempt) or for a best candidate the
	user accepted (SlotOutcome::bestAttempt), made with `profile` and this session's library */
	TableRecord recordFor(const PackProfile &profile, int bank, const SlotOutcome &o, int attempt);
	/** Records every table `engine` accepted, into `into` (the session's records, or a pending set) */
	void recordRun(const Engine &engine, TableRecord into[BANKS][SLOTS]);
	/** Makes slot (b, s)'s table again from its record. False, with the reason, if there's no record or its source is
	missing. */
	bool reproduceSlot(int b, int s, Candidate *out, std::string *error) const;

	/** The request for generating `banks` with this session's fill mode, locks and regeneration counts */
	Request request(const bool banks[BANKS]) const;
};

std::string saveSession(const Session &s);
/** False, with the reason, for anything that isn't a complete, uncorrupted session (a source whose samples don't
match its fingerprint is an error: a regenerated bank would silently differ) */
bool loadSession(const std::string &text, Session *out, std::string *error);

} // namespace pak
