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

	/** The request for generating `banks` with this session's fill mode, locks and regeneration counts */
	Request request(const bool banks[BANKS]) const;
};

std::string saveSession(const Session &s);
/** False, with the reason, for anything that isn't a complete, uncorrupted session (a source whose samples don't
match its fingerprint is an error: a regenerated bank would silently differ) */
bool loadSession(const std::string &text, Session *out, std::string *error);

} // namespace pak
