#pragma once

/** Export validation (Milestone 5, item 9): checks an exported Osiris folder against the card it was written from.

For every filled slot: the file exists in <Osiris>/<A-D>/ under the name the card gives it (Osiris_<bank>_<pack>_<n>.wav),
is a 16-bit PCM, mono, 44.1 kHz WAV of 32 x 256 = 8,192 frames, and holds exactly the samples the exporter's PCM rule
gives (qa::toPcm, libsndfile 1.2.2's rounding). No other WAVs are in the bank folders, nothing is outside them. Then the
folder is read back with openCard (re-import) and compared slot for slot. */

#include "cardio.hpp"

#include <string>
#include <vector>

struct ExportCheck {
	bool ok = false;
	int files = 0, perBank[4] = {0, 0, 0, 0};
	int formatErrors = 0, sampleErrors = 0, nameErrors = 0, missing = 0, unexpected = 0, reimportErrors = 0;
	std::vector<std::string> problems; // the first few, for the report
	std::string summary() const;
};

ExportCheck checkExport(const osiris::Card &card, const std::string &osirisPath);
