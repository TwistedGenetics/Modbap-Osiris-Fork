#pragma once

/** Source snapshots (WavPak Phase 1, item 10: Pull from Editor).

A snapshot is an immutable copy of waves taken from the editor (or anywhere else) for the generator to work from. The
generator only ever reads snapshots, never the editor, so generating can't change the editor's contents, and a bank keeps
using the waves it was given even if the editor changes afterwards (until the user refreshes it).

Raw and processed waves. Each editor wave has two forms:
- raw: `Wave::samples`, what was drawn, imported or generated;
- as heard: `Wave::postSamples`, the raw wave after the wave's effects (pre-gain, phase and harmonic shift, comb, ring,
  Chebyshev, sample & hold, quantisation, slew, lowpass/highpass, post-gain), then Cycle and Normalize if they're on, then
  the hard clip to +-1. This is what the editor plays, shows in the Effects view and writes to WAV files and Osiris cards.
Snapshots take the waves as heard by default (review response 04: capture the waveform the user intends to hear). Raw is
available for tools that want to redo the processing.

No UI or editor dependencies here: the editor side (snapshot_editor.cpp) fills an EditorView and calls capture(). */

#include <stdint.h>
#include <memory>
#include <string>
#include <vector>

namespace snap {

static const int WAVE = 256;

enum Scope {
	WHOLE_TABLE,    // every wave of the table
	SELECTED_WAVE,  // the wave the selection started on (the one the editor shows)
	SELECTED_RANGE, // every wave from the selection's start to its end
	KEYFRAMES,      // the waves marked as keyframes, in order (all of the table's marked waves)
	SCOPE_COUNT
};
const char *scopeName(Scope s);

enum Representation {
	AS_HEARD, // after the wave's effects, Cycle, Normalize and the clip (Wave::postSamples). Default.
	RAW,      // before them (Wave::samples)
};

/** What capture() reads: the editor's state, as plain arrays. Nothing here is written. */
struct EditorView {
	int length = 0;                 // waves in the table (BANK_LEN)
	const float *raw = nullptr;     // length x WAVE
	const float *heard = nullptr;   // length x WAVE
	const bool *keyframes = nullptr; // length marks; may be null (no keyframes)
	int selectionStart = 0;         // the selection's first and last wave, inclusive, in either order
	int selectionEnd = 0;
};

/** One problem found by validate() or capture(). Errors make a snapshot unusable; warnings are for the user to see. */
struct Issue {
	enum Severity { WARNING, ERROR } severity;
	std::string message;
};

/** The waves, immutable. Copies of a Snapshot share the same data. */
struct Snapshot {
	std::string name;             // shown to the user; free to change (not part of the fingerprint)
	std::string origin;           // "Editor", or a file name
	Scope scope = WHOLE_TABLE;
	Representation representation = AS_HEARD;
	int tableLength = 0;          // waves in the table it came from
	std::vector<int> indices;     // which waves of that table, in order (0-based)
	std::vector<int> keyframes;   // positions within this snapshot (0..count-1) that were marked as keyframes
	uint64_t fingerprint = 0;     // of the waves and keyframe marks (see fingerprint())
	int64_t capturedAt = 0;       // seconds since 1970, metadata only

	int count() const { return data ? (int)(data->size() / WAVE) : 0; }
	bool empty() const { return count() == 0; }
	const float *wave(int i) const { return &(*data)[(size_t)i * WAVE]; }
	const std::vector<float> &samples() const {
		static const std::vector<float> none;
		return data ? *data : none;
	}
	/** Replaces the waves. Only capture(), fromSamples() and refresh() call this. */
	void setSamples(std::vector<float> s) { data = std::make_shared<const std::vector<float>>(std::move(s)); }

private:
	std::shared_ptr<const std::vector<float>> data;
};

/** 64-bit fingerprint of a source's content: the wave count, every sample's bit pattern (with -0 counted as +0) and the
keyframe marks, through the SplitMix64 chain in seeds.hpp. The same waves give the same fingerprint on every platform;
the name, origin and capture time don't affect it. */
uint64_t fingerprint(const std::vector<float> &samples, const std::vector<int> &keyframes);

/** Takes a snapshot of `view`. Returns false, with the reason in `issues`, if nothing could be taken (an empty table, an
empty selection, no keyframes marked, a selection outside the table). Otherwise `out` is filled and validated, and
any warnings are added to `issues`. */
bool capture(const EditorView &view, Scope scope, Representation representation, const std::string &name,
	Snapshot *out, std::vector<Issue> *issues);

/** A snapshot of waves from somewhere other than the editor (an imported file, a test). `samples` must be a whole number
of waves. */
bool fromSamples(const std::vector<float> &samples, const std::string &name, const std::string &origin, Snapshot *out,
	std::vector<Issue> *issues);

/** Takes the same waves again (same scope, representation and, for SELECTED_*, the same wave numbers) from the editor as
it is now, as a new snapshot with the same name. The old snapshot is left as it was. Fails if those waves no longer
exist (the table got shorter) or, for KEYFRAMES, if none are marked now. */
bool refresh(const Snapshot &old, const EditorView &view, Snapshot *out, std::vector<Issue> *issues);

/** Checks a snapshot: errors for no waves, a partial wave, a non-finite sample or a fingerprint that doesn't match the
data (corrupted); warnings for silent waves, samples outside +-1, DC offset over 0.05 and clicks at the loop point. */
std::vector<Issue> validate(const Snapshot &s);
bool hasErrors(const std::vector<Issue> &issues);

/** The snapshots the generator can use, and which one each bank uses. Snapshots are kept by id; removing one that a bank
uses clears that bank's choice. */
class Library {
public:
	static const int BANKS = 4;
	/** Adds a snapshot; returns its id (never 0) */
	int add(const Snapshot &s);
	/** Adds a snapshot under a given id (reopening a saved session). False if the id is 0 or taken. */
	bool restore(int id, const Snapshot &s);
	/** Replaces snapshot `id` (after refresh()); banks using it keep using it. False if there's no such id. */
	bool replace(int id, const Snapshot &s);
	bool remove(int id);
	const Snapshot *get(int id) const;
	std::vector<int> ids() const;
	/** Bank 0..3's source: a snapshot id, or 0 for none */
	bool select(int bank, int id);
	int selected(int bank) const;
	const Snapshot *sourceFor(int bank) const;

private:
	struct Entry {
		int id;
		Snapshot snapshot;
	};
	std::vector<Entry> entries;
	int nextId = 1;
	int bankSource[BANKS] = {0, 0, 0, 0};
};

} // namespace snap
