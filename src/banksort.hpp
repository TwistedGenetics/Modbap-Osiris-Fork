#pragma once

/** Intelligent bank sorting (Phase 2, P2-2). Reorders the 32 tables of one bank so neighbouring tables suit X/Y
navigation better. Sorting only moves whole tables between slots: every table's samples, name and provenance are
kept exactly, and nothing is added, lost or duplicated. Locked and protected slots keep their tables in place.

Two situations are told apart:
- a bank of independent tables (generated or imported one by one): any mode may reorder it;
- a coherent landscape (OSIRIS INTELLIGENCE banks, or a bank whose neighbouring tables are already far closer than
  random pairs): sorting would break its spatial structure, so it is refused unless explicitly allowed, and then
  only applied if it doesn't make neighbouring tables less alike (the result says why).

Every result reports the neighbour cost before and after. That number is a spectral distance, not a judgement of how
the bank sounds (M4-1). No claim of perceptual improvement is made from it. */

#include "wavpak.hpp"

#include <string>
#include <vector>

namespace bsort {

static const int N = 32;

enum Mode {
	SPECTRAL,       // seriation: neighbouring tables with similar average spectra
	BRIGHTNESS,     // spectral centroid, low to high
	FUNDAMENTAL,    // fundamental's share of the energy, high to low (strong bass first)
	COMPLEXITY,     // spectral entropy, simple to complex
	RMS,            // level, quiet to loud
	WARM_TO_BRIGHT, // centroid plus high-frequency share
	SMOOTH_XY,      // seriation on wave-by-wave distance: the transition a crossfade between files would make
	HARMONIC_PITCH, // pitch multiple (harmonic-ladder rung), then brightness
	USER,           // weighted mix of the features below
	MODE_COUNT
};
const char *modeName(Mode m);

struct Priorities {
	float brightness = 1.f, fundamental = 0.f, complexity = 0.f, rms = 0.f, pitch = 0.f, hf = 0.f;
};

struct Options {
	Mode mode = SMOOTH_XY;
	Priorities priorities;     // USER
	bool descending = false;   // feature modes: reverse the order
	bool locked[N] = {};       // slots that keep their table
	bool protectAnchors = true; // slots holding OSIRIS INTELLIGENCE anchor waves keep their table
	bool allowCoherent = false; // sort a coherent landscape anyway (explicit)
};

struct TableFeatures {
	bool filled = false;
	double centroid = 0, fundamental = 0, entropy = 0, rmsDb = -200, hf = 0;
	int pitch = 1;
};

struct Result {
	int order[N];              // order[new slot] = old slot
	bool changed = false;      // a different order was found and is worth applying
	bool coherent = false;     // the bank looks like a coherent landscape
	bool refused = false;      // nothing applied (coherent landscape without permission, or no improvement)
	double costBefore = 0, costAfter = 0;         // mean wave-by-wave distance between filled neighbouring tables
	double spectralBefore = 0, spectralAfter = 0; // mean average-spectrum distance between neighbours
	double randomPairCost = 0;                    // the same distance between all pairs (for the coherence test)
	int fixed = 0, moved = 0;
	std::vector<std::string> notes;
	double milliseconds = 0;
};

TableFeatures features(const pak::CardSlot &s);
/** Wave-by-wave distance between two tables (each resampled to 32 waves); landscape.hpp's edge distance, averaged */
double tableDistance(const pak::CardSlot &a, const pak::CardSlot &b);

/** Plans a new order for bank `bank` of `card`. Deterministic: the same card and options give the same order. */
Result plan(const pak::CardImage &card, int bank, const Options &o);
/** Moves the tables as planned (exact copies). Returns the slots whose table changed position. */
int apply(const Result &r, int bank, pak::CardImage *card);

} // namespace bsort
