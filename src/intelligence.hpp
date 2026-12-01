#pragma once

/** OSIRIS INTELLIGENCE mode of the Generate WavPak window (Phase 2, P2-1): the XY Designer, the 32 x 32 bank map with
its continuity analysis, the 32 x 32 bank preview (a mode distinct from the editor's 8 x 8 grid) with CV simulation,
protected anchors from Pull from Editor snapshots, and the physical axis mapping (unverified until measured).

The window owns staging, commit and undo (one pak::Transaction for both modes): this module writes landscapes into
the staged card it is given and reports which slots it wrote. */

#include "landscape.hpp"
#include "snapshot.hpp"
#include "wavpak.hpp"

#include <functional>
#include <string>
#include <vector>

struct Bank;

namespace intel {

/** What the window lends the panel for one frame */
struct Host {
	const snap::Library *library = nullptr;
	const bool (*locked)[pak::SLOTS] = nullptr; // the session's slot locks
	pak::CardImage *staged = nullptr;           // valid while staging
	bool staging = false;
	bool busy = false;                          // a Phase 1 run is in progress
	std::function<void()> beginStaging;         // starts staging (a transaction from the live card) if not yet
	std::function<pak::CardImage()> live;       // the live card as an image
	std::function<void(const std::string &, bool)> say;
	std::function<void(int bank, int slot)> wrote; // a slot now holds a landscape table (not a Phase 1 table)
	/** P2-2: the staged bank's tables were reordered: order[new slot] = old slot (the window moves its records) */
	std::function<void(int bank, const int *order)> sorted;
	/** P2-6: adds waves (count x 256) to the captured sources; returns the new snapshot id (0 on failure) */
	std::function<int(const std::vector<float> &, const std::string &)> addSource;
};

void designerPanel(Host &h, float height);
void mapPanel(Host &h, float height);
/** The first action-bar row in this mode: Generate Landscape into the target bank */
void actionRow(Host &h);
/** The audio source to request this frame while the mode is shown */
Bank *previewSource();

/** Staging outcome hooks, called by the window */
void onCommitted(const pak::CardImage &committed);
void onDiscarded();
void onUndone();
void onRedone();

std::string sessionText();
bool loadSession(const std::string &text, std::string *error);
bool used();

// ---------------------------------------------------------------------------------------------------------------------
// Automated GUI run (wavpakscript.cpp) and tests

void scriptPreset(const std::string &name);
void scriptTargetBank(int bank);
void scriptSeed(uint64_t seed);
void scriptMapping(bool xSelectsFile, bool reverseFile, bool reverseWave);
/** Adds anchors from library snapshot `id`: placement 0 one wave (wave `wave`) at (x, y); 1 the whole snapshot along
row y; 2 along column x. False if the snapshot doesn't exist. */
bool scriptAnchors(int id, int placement, int x, int y, int wave);
void scriptClearAnchors();
/** The captured source the designer's Add Anchors button uses */
void scriptAnchorSource(int id);
/** Generates (synchronously) into the staged card; false with the reason in the window's message */
bool scriptGenerate(Host &h);
/** Moves the preview to a design position (and stops the CV simulation); stepped = nearest-cell model */
void scriptAudition(float x, float y, bool stepped);
void scriptModulation(int axis, int shape, float rate, float depth, float offset);
void scriptAnalyseStaged(Host &h, int bank);
/** The current landscape (CELLS x WAVE floats), its profile, analysis and committed records */
const xy::Landscape &landscape();
const xy::Profile &profile();
const xy::Analysis &analysis();
bool haveLandscape();
const xy::AxisMapping &mapping();
/** Regenerates the landscape a committed bank was made from (its recorded profile, seed and mapping) and returns its
hash; 0 if that bank has no record */
uint64_t reproduceCommitted(int bank, uint64_t *recordedHash);
int committedBankCount();

// P2-1a / P2-2 automation
void scriptTransition(int mode);
/** Plans and applies a sort of the target bank in the staged card; false if refused or unchanged */
bool scriptSort(Host &h, int mode, bool allowCoherent);
std::string lastSortNotes();
void scriptSortDescending(bool d);
/** 0 shows the current result, 1 the comparison (Original, or the bank before sorting) */
void scriptView(int view);
const xy::Analysis &comparison();
bool haveComparison();
const xy::Landscape &originalLandscape();
// P2-6
void scriptSelectRegion(int x0, int y0, int x1, int y1);
bool scriptSelectLargestSmooth(double percentile);
int scriptUseSelection(Host &h);
int selectionSize();
void scriptOpenSections(bool open);
/** P2-7: loads an XY profile file (e.g. a reference analysis's suggested.xyprofile); the anchors placed so far stay */
bool loadProfileFile(const std::string &path, std::string *error);
bool saveProfileFile(const std::string &path);
/** The path the next Load/Save Profile File dialog answers with (automated run) */
void scriptDialogPath(const std::string &path);

} // namespace intel
