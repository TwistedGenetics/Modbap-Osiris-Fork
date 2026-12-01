// "Generate WavPak" window (WavPak Phase 1, Milestone 5): four banks of 32 tables generated into a staged copy of the SD
// card, reviewed, auditioned and committed as one undoable change. Sources come from the editor (Pull from Editor) as
// immutable snapshots; the editor is only ever read.
//
// Everything a control changes is a field of pak::BankProfile / pak::PackProfile / pak::Session that the engine reads:
// there are no decorative controls. The window never touches the live card until Commit, and never writes to an SD
// card (exporting stays on the SD Card page, where the user chooses the destination).

#include "OsirisEdit.hpp"
#include "cardio.hpp"
#include "cardpage.hpp"
#include "snapshot_editor.hpp"
#include "theme.hpp"
#include "uiscript.hpp"
#include "wavpak.hpp"
#include "wavpak_card.hpp"
#include "seeds.hpp"
#include "wavpak_session.hpp"
#include "wavpak_library.hpp"
#include "osdialog/osdialog.h"
#include "wavpakdialog.hpp"
#include "intelligence.hpp"

#include "imgui.h"
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui_internal.h"

#include <SDL.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <memory>
#include <functional>
#include <set>

namespace {

using pak::BANKS;
using pak::SLOTS;

// ---------------------------------------------------------------------------------------------------------------------
// State

bool openRequested = false;
bool isOpen = false;
bool used = false; // the session is worth saving in projects
pak::Session session;
int bankTab = 0;

// Staging: one transaction from the live card as it was when generation started, through any number of runs
// (generate, retry, regenerate, accept), to Commit or Discard
bool staging = false;
std::unique_ptr<pak::Transaction> transaction;
pak::CardImage staged;
pak::SlotOutcome outcomes[BANKS][SLOTS];
std::unique_ptr<pak::Engine> engine;
pak::CardImage runBase; // the staged image the running engine started from (restored on Cancel)
std::string runLabel;
pak::Stats lastStats;
bool haveStats = false;
std::unique_ptr<pak::Transaction> committed; // the last commit, for Undo
std::string message;
bool messageWarn = false;
// Records of the staged tables (response 07, M5-2): how to make each again; they become the session's on Commit
pak::TableRecord pending[BANKS][SLOTS];
pak::TableRecord bestRecord[BANKS][SLOTS]; // for Accept Best Valid
pak::TableRecord recordsBeforeCommit[BANKS][SLOTS];

// Selection in the pack grid
int selB = 0, selS = 0;
bool multi[BANKS][SLOTS] = {};

// Sources
int selSource = 0;
int captureScope = snap::WHOLE_TABLE;
int captureRep = snap::AS_HEARD;
std::vector<snap::Issue> captureIssues;

// Audition
Bank silentBank;              // all zeros: nothing to play
Bank *previewP = &silentBank; // what the audition plays (an engine-owned buffer)
Bank *previewBankPtr() {
	return previewP;
}
enum { HEAR_GENERATED, HEAR_SOURCE } hearing = HEAR_GENERATED;
uint64_t previewKey = 0;
bool autoScan = false;
float scanSpeed = 0.5f;

// Confirmation for commits that replace existing tables
bool confirmCommit = false;
int replacing = 0;

// Custom profile naming
char customName[48] = "";
char seedBuf[20] = "";
uint64_t seedShown = 1; // seedBuf is refreshed when the seed changes elsewhere
char protectBuf[BANKS][64] = {};
bool forceOpen[4] = {false, false, false, false}; // script: open the collapsing sections
int scrollTarget = -1;                             // script: scroll the bank panel to a section (as a person would)

// Global profile library (response 07, M5-3)
bool openLibrary = false;
int libKind = 0;      // 0 bank profiles, 1 pack presets
int libSel = -1;
char libName[64] = "";
char libRename[64] = "";
std::string libMessage;
bool libMessageWarn = false;
bool libConfirmDelete = false;
std::function<bool(std::string *)> libRetry; // the action refused because something exists, with overwrite on
std::string libRetryWhat, libRetryDone;
std::string scriptDialogPath; // the automated GUI run answers file dialogs with this

// Phase 2: 0 the standard (Phase 1) window, 1 OSIRIS INTELLIGENCE. Slots the landscape mode wrote into the staged
// card: their Phase 1 records are cleared on commit (they are no longer Phase 1 tables).
int dialogMode = 0;
bool xyWritten[BANKS][SLOTS] = {};
// P2-2: how the staged banks were reordered (sortOrder[b][new slot] = old slot), so the committed tables' records and
// regeneration counts move with them; and the records after the last commit, for Redo
int sortOrder[BANKS][SLOTS];
pak::TableRecord recordsAfterCommit[BANKS][SLOTS];
int regenerationBeforeCommit[BANKS][SLOTS], regenerationAfterCommit[BANKS][SLOTS];

// Running budget per frame (smaller in screenshot mode so progress can be seen)
double frameBudgetMs = 12.0;

ImU32 warnColor() {
	return theme.modern ? IM_COL32(0xf5, 0xb5, 0x4a, 0xff) : IM_COL32(0xc0, 0x60, 0x00, 0xff);
}
ImU32 errorColor() {
	return theme.modern ? IM_COL32(0xff, 0x6b, 0x6b, 0xff) : IM_COL32(0xb0, 0x10, 0x10, 0xff);
}
ImVec4 v4(ImU32 c) {
	return ImGui::ColorConvertU32ToFloat4(c);
}

void setMessage(const std::string &m, bool warn = false) {
	message = m;
	messageWarn = warn;
}

std::string slotName(int b, int s) {
	return std::string(1, (char)('A' + b)) + std::to_string(s + 1);
}

// ---------------------------------------------------------------------------------------------------------------------
// Generation modes: how the window's mode buttons map onto the profile

enum Mode { M_RANDOM, M_EXACT, M_SUBTLE, M_MODERATE, M_AGGRESSIVE, M_EXPERIMENTAL, M_HYBRID, M_CUSTOM, MODE_COUNT };
const char *modeLabels[MODE_COUNT] = {"Random", "Exact source", "Subtle", "Moderate", "Aggressive", "Experimental",
	"Hybrid", "Custom"};
const char *modeHelp[MODE_COUNT] = {
	"Completely random synthesis from the bank's recipes. No source.",
	"The source itself, placed in a 32-wave table. Nothing is mutated; duplicates are allowed.",
	"Small changes to the source's harmonics; most of it is kept.",
	"Clear variations of the source.",
	"Strong variations: every operation pushed hard, nothing preserved.",
	"Every operation near full strength: far from the source, most likely to fail the quality checks.",
	"The mutated source blended with the bank's recipes (hybrid synthesis).",
	"Your own operation strengths (Mutation section)."};

Mode modeOf(const pak::BankProfile &b) {
	if (b.source == pak::SYNTHESIS)
		return M_RANDOM;
	if (b.source == pak::HYBRID)
		return M_HYBRID;
	if (b.exactSource)
		return M_EXACT;
	if (b.customMutation)
		return M_CUSTOM;
	switch (b.mutation) {
	case pak::SUBTLE: return M_SUBTLE;
	case pak::AGGRESSIVE: return M_AGGRESSIVE;
	case pak::EXPERIMENTAL: return M_EXPERIMENTAL;
	default: return M_MODERATE;
	}
}

bool needsSource(Mode m) {
	return m != M_RANDOM;
}

/** The operation strengths a bank uses now (preset or custom), for the sliders */
void currentOps(const pak::BankProfile &b, float out[8]) {
	evo::Mutation m = pak::bankMutation(b);
	float v[8] = {m.amplitude, m.phase, m.envelope, m.tilt, m.addRemove, m.formant, m.nonlinear, m.movement};
	memcpy(out, v, sizeof(v));
}

void setMode(pak::BankProfile &b, Mode m) {
	bool mixed = b.source == pak::MIXED;
	b.exactSource = false;
	switch (m) {
	case M_RANDOM: b.source = pak::SYNTHESIS; return;
	case M_HYBRID: b.source = pak::HYBRID; b.customMutation = false; return;
	case M_EXACT: b.exactSource = true; break;
	case M_SUBTLE: b.mutation = pak::SUBTLE; b.customMutation = false; break;
	case M_MODERATE: b.mutation = pak::MODERATE; b.customMutation = false; break;
	case M_AGGRESSIVE: b.mutation = pak::AGGRESSIVE; b.customMutation = false; break;
	case M_EXPERIMENTAL: b.mutation = pak::EXPERIMENTAL; b.customMutation = false; break;
	case M_CUSTOM: {
		float ops[8];
		currentOps(b, ops);
		b.customMutation = true;
		memcpy(b.custom, ops, sizeof(ops));
		break;
	}
	default: break;
	}
	b.source = mixed ? pak::MIXED : pak::SOURCE;
	if (b.source == pak::SOURCE)
		b.sourceCount = b.tables;
}

/** Recipe counts scaled to fill the recipe slots exactly (exact-count banks) */
void fitCounts(pak::BankProfile &b) {
	if (!b.exactCounts || b.recipes.empty())
		return;
	int target = b.source == pak::MIXED ? b.tables - b.sourceCount : b.tables;
	int total = 0;
	for (const pak::Recipe &r : b.recipes)
		total += std::max(0, r.count);
	std::vector<double> share(b.recipes.size());
	for (size_t i = 0; i < b.recipes.size(); i++)
		share[i] = total > 0 ? (double)std::max(0, b.recipes[i].count) / total : 1.0 / b.recipes.size();
	int left = target;
	std::vector<std::pair<double, size_t>> rem;
	for (size_t i = 0; i < b.recipes.size(); i++) {
		double x = share[i] * target;
		b.recipes[i].count = (int)floor(x);
		left -= b.recipes[i].count;
		rem.push_back(std::make_pair(x - floor(x), i));
	}
	std::sort(rem.begin(), rem.end(), [](const std::pair<double, size_t> &a, const std::pair<double, size_t> &c) {
		return a.first > c.first || (a.first == c.first && a.second < c.second);
	});
	for (size_t k = 0; left > 0 && k < rem.size(); k++, left--)
		b.recipes[rem[k].second].count++;
}

// ---------------------------------------------------------------------------------------------------------------------
// Sources

std::string sourceLabel(int id) {
	const snap::Snapshot *s = session.library.get(id);
	if (!s)
		return "(none)";
	char t[160];
	snprintf(t, sizeof(t), "%s  (%d %s, %s)", s->name.c_str(), s->count(), s->count() == 1 ? "wave" : "waves",
		s->representation == snap::RAW ? "raw" : "as heard");
	return t;
}

void pullFromEditor() {
	captureIssues.clear();
	snap::Snapshot s;
	std::string base = lastFilename[0] ? std::string(lastFilename) : std::string("Editor");
	size_t slash = base.find_last_of("/\\");
	if (slash != std::string::npos)
		base = base.substr(slash + 1);
	size_t dot = base.find_last_of('.');
	if (dot != std::string::npos && dot > 0)
		base = base.substr(0, dot);
	static const char *scopeShort[snap::SCOPE_COUNT] = {"table", "wave", "range", "keyframes"};
	std::string name = base + " " + scopeShort[captureScope];
	if (!editorCapture((snap::Scope)captureScope, (snap::Representation)captureRep, name, &s, &captureIssues)) {
		setMessage(captureIssues.empty() ? "Nothing could be taken from the editor" : captureIssues[0].message, true);
		return;
	}
	selSource = session.library.add(s);
	used = true;
	// A bank on this tab that has no source yet gets this one
	pak::BankProfile &b = session.profile.banks[bankTab];
	if (!b.sourceId || !session.library.get(b.sourceId))
		b.sourceId = selSource;
	hearing = HEAR_SOURCE;
	previewKey = 0;
	setMessage("Pulled " + sourceLabel(selSource) + " from the editor. The editor was not changed.");
}

bool pendingUses(uint64_t fingerprint) {
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			if ((pending[b][s].used && pending[b][s].source == fingerprint) ||
				(bestRecord[b][s].used && bestRecord[b][s].source == fingerprint))
				return true;
	return false;
}

void refreshSource(int id) {
	const snap::Snapshot *old = session.library.get(id);
	if (!old)
		return;
	captureIssues.clear();
	snap::Snapshot s;
	if (!editorRefresh(*old, &s, &captureIssues)) {
		setMessage(captureIssues.empty() ? "Couldn't refresh the source" : captureIssues[0].message, true);
		return;
	}
	session.archiveIfUsed(*old, pendingUses(old->fingerprint));
	session.library.replace(id, s);
	previewKey = 0;
	setMessage("Refreshed " + s.name + " from the editor (banks using it will use the new waves next time)");
}

void clearSource(int id) {
	std::string name = session.library.get(id) ? session.library.get(id)->name : "";
	int moved = 0;
	for (pak::BankProfile &b : session.profile.banks)
		if (b.sourceId == id) {
			b.sourceId = 0;
			if (b.source != pak::SYNTHESIS) {
				b.source = pak::SYNTHESIS;
				moved++;
			}
		}
	if (session.library.get(id))
		session.archiveIfUsed(*session.library.get(id), pendingUses(session.library.get(id)->fingerprint));
	session.library.remove(id);
	std::vector<int> ids = session.library.ids();
	selSource = ids.empty() ? 0 : ids.back();
	previewKey = 0;
	setMessage("Removed " + name + (moved ? "; " + std::to_string(moved) + " bank(s) that used it are back to Random" : ""));
}

void assignSource(int bank, int id, bool on) {
	pak::BankProfile &b = session.profile.banks[bank];
	if (on) {
		b.sourceId = id;
		if (b.source == pak::SYNTHESIS)
			setMode(b, M_MODERATE);
	}
	else if (b.sourceId == id) {
		b.sourceId = 0;
		b.source = pak::SYNTHESIS;
	}
	used = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Running

bool running() {
	return engine && !engine->finished();
}

pak::CardImage liveImage() {
	osiris::Card *c = cardGet();
	return cardImage(*c);
}

void beginStaging() {
	if (staging)
		return;
	pak::CardImage live = liveImage();
	transaction.reset(new pak::Transaction(live));
	staged = live;
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++) {
			outcomes[b][s] = pak::SlotOutcome();
			pending[b][s] = bestRecord[b][s] = pak::TableRecord();
		}
	memset(xyWritten, 0, sizeof xyWritten);
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			sortOrder[b][s] = s;
	staging = true;
	haveStats = false;
}

/** Starts a run. `slots` (if any) are the only slots generated; `bump` gives them new candidates. */
void startRun(const bool banks[BANKS], const std::vector<std::pair<int, int>> &slots, bool bump, const std::string &label,
	float strengthScale = 1.f) {
	if (running())
		return;
	beginStaging();
	used = true;
	for (const std::pair<int, int> &x : slots)
		if (bump)
			session.regeneration[x.first][x.second]++;
	pak::Request r = session.request(banks);
	if (!slots.empty()) {
		r.fill = pak::Request::SELECTED_SLOTS;
		for (const std::pair<int, int> &x : slots) {
			r.slots[x.first][x.second] = true;
			r.strengthScale[x.first][x.second] = strengthScale;
		}
	}
	runBase = staged;
	engine.reset(new pak::Engine(session.profile, &session.library, staged, r));
	if (!engine->problems().empty()) {
		std::string m = engine->problems()[0];
		if (engine->problems().size() > 1)
			m += " (and " + std::to_string(engine->problems().size() - 1) + " more)";
		setMessage("Can't generate: " + m, true);
		engine.reset();
		return;
	}
	runLabel = label;
	setMessage(label + "...");
}

void finishRun() {
	if (!engine)
		return;
	if (engine->cancelled()) {
		staged = runBase;
		setMessage(runLabel + " cancelled. Nothing from this run was kept.");
		engine.reset();
		return;
	}
	staged = engine->staged();
	session.recordRun(*engine, pending);
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++) {
			const pak::SlotOutcome &o = engine->outcome(b, s);
			if (o.status != pak::SlotOutcome::UNTOUCHED)
				outcomes[b][s] = o;
			if (o.status == pak::SlotOutcome::FAILED && o.canAcceptBest())
				bestRecord[b][s] = session.recordFor(engine->profile(), b, o, o.bestAttempt);
		}
	lastStats = engine->stats();
	haveStats = true;
	int failed = 0;
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			failed += outcomes[b][s].status == pak::SlotOutcome::FAILED;
	char t[200];
	snprintf(t, sizeof(t), "%s: %d accepted, %d unresolved, %d candidates in %.0f ms. Review, then Commit to Card.",
		runLabel.c_str(), lastStats.accepted, failed, lastStats.candidates, lastStats.milliseconds);
	setMessage(t, failed > 0);
	engine.reset();
	previewKey = 0;
}

std::vector<std::pair<int, int>> unresolved() {
	std::vector<std::pair<int, int>> v;
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			if (staging && outcomes[b][s].status == pak::SlotOutcome::FAILED)
				v.push_back(std::make_pair(b, s));
	return v;
}

bool acceptBest(int b, int s) {
	pak::SlotOutcome &o = outcomes[b][s];
	if (!o.canAcceptBest())
		return false;
	pak::CardSlot &slot = staged.slots[b][s];
	slot.filled = true;
	slot.name = o.best.name;
	slot.source = "WavPak";
	slot.provenance = o.best.provenance + " accepted=user-override";
	pending[b][s] = bestRecord[b][s];
	slot.waveCount = pak::WAVES;
	slot.samples = o.best.table;
	o.status = pak::SlotOutcome::ACCEPTED;
	o.warnings.push_back(qa::Finding{qa::Finding::WARN, "override", "accepted by you despite: " +
		(o.rejections.empty() ? std::string("?") : o.rejections.back())});
	return true;
}

void leaveSlot(int b, int s) {
	// The slot keeps what the card had (or stays empty); it no longer counts as unresolved
	outcomes[b][s].status = pak::SlotOutcome::UNTOUCHED;
	outcomes[b][s].warnings.push_back(qa::Finding{qa::Finding::WARN, "left", "left as it was by you"});
}

int countReplacing() {
	pak::CardImage live = liveImage();
	int n = 0;
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			if (live.slots[b][s].filled && staged.slots[b][s].samples != live.slots[b][s].samples)
				n++;
	return n;
}

void commit() {
	osiris::Card *card = cardGet();
	pak::CardImage live = cardImage(*card);
	std::string error;
	cardSnapshot("Generate WavPak");
	// Banks without a pack name get their profile's name (it goes into every file name on the card); part of the
	// same transaction, so Undo takes it back too
	for (int b = 0; b < BANKS; b++) {
		bool generated = false;
		for (int s = 0; s < SLOTS; s++)
			generated = generated || outcomes[b][s].status == pak::SlotOutcome::ACCEPTED;
		if (generated && staged.pack[b].empty())
			staged.pack[b] = session.profile.banks[b].name;
	}
	if (!transaction->commit(live, staged, &error)) {
		setMessage("Not committed: " + error, true);
		return;
	}
	applyCardImage(live, *card);
	cardChanged();
	// The records of the committed tables become the session's (the old ones are kept for Undo); tables moved by
	// sorting take their records and regeneration counts with them
	memcpy(recordsBeforeCommit, session.records, sizeof(session.records));
	memcpy(regenerationBeforeCommit, session.regeneration, sizeof(session.regeneration));
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++) {
			session.records[b][s] = recordsBeforeCommit[b][sortOrder[b][s]];
			session.regeneration[b][s] = regenerationBeforeCommit[b][sortOrder[b][s]];
		}
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			if (pending[b][s].used && staged.slots[b][s].filled)
				session.records[b][s] = pending[b][s];
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			if (xyWritten[b][s])
				session.records[b][s] = pak::TableRecord(); // a landscape table: its record is the intelligence session's
	intel::onCommitted(staged);
	memcpy(recordsAfterCommit, session.records, sizeof(session.records));
	memcpy(regenerationAfterCommit, session.regeneration, sizeof(session.regeneration));
	committed = std::move(transaction);
	staging = false;
	int n = 0;
	for (int b = 0; b < BANKS; b++)
		for (int s = 0; s < SLOTS; s++)
			n += staged.slots[b][s].filled;
	setMessage("Committed to the card (" + std::to_string(n) + " tables). Undo puts the card back as it was.");
	cardSetStatus("Generated WavPak committed");
}

void discard() {
	staging = false;
	transaction.reset();
	intel::onDiscarded();
	haveStats = false;
	setMessage("Discarded. The card was not changed.");
}

void undoCommit() {
	if (!committed || !committed->canUndo())
		return;
	osiris::Card *card = cardGet();
	pak::CardImage live = cardImage(*card);
	std::string error;
	if (!committed->undo(live, &error)) {
		setMessage("Can't undo: " + error, true);
		return;
	}
	applyCardImage(live, *card);
	cardChanged();
	memcpy(session.records, recordsBeforeCommit, sizeof(session.records));
	memcpy(session.regeneration, regenerationBeforeCommit, sizeof(session.regeneration));
	intel::onUndone();
	setMessage("Undone: the card is back as it was before the commit.");
}

// ---------------------------------------------------------------------------------------------------------------------
// Audition

/** What the audition plays: the selected slot's table (staged, else live), or the bank's source */
std::vector<float> auditionTable(std::string *label) {
	if (hearing == HEAR_SOURCE) {
		int id = session.profile.banks[selB].sourceId;
		if (!id)
			id = selSource;
		const snap::Snapshot *s = session.library.get(id);
		if (s) {
			evo::Mutation keep;
			keep.preservation = 1.f;
			keep.waves = pak::WAVES;
			evo::Result r;
			std::vector<std::string> problems;
			if (evo::mutate(*s, keep, &r, &problems)) {
				*label = "Source: " + s->name;
				return r.table;
			}
		}
		*label = "No source";
		return std::vector<float>();
	}
	const pak::CardSlot &slot = staging ? staged.slots[selB][selS] : pak::CardSlot();
	if (staging && slot.filled) {
		*label = slotName(selB, selS) + "  " + slot.name;
		return std::vector<float>(slot.samples.begin(), slot.samples.begin() + std::min<size_t>(slot.samples.size(),
			pak::WAVES * WAVE_LEN));
	}
	osiris::Slot *live = cardSlot(selB, selS);
	if (live && live->filled) {
		*label = slotName(selB, selS) + "  " + live->name + " (on the card)";
		return osiris::slotTo32(*live, osiris::FIX_RESAMPLE);
	}
	*label = slotName(selB, selS) + "  (empty)";
	return std::vector<float>();
}

std::vector<float> auditioned;
std::string auditionLabel;

void updatePreview() {
	uint64_t key = (uint64_t)hearing << 60 ^ (uint64_t)selB << 50 ^ (uint64_t)selS << 40 ^ (uint64_t)BANK_LEN << 30 ^
		(staging ? staged.slots[selB][selS].samples.size() + 1 : 0) ^ (uint64_t)session.profile.banks[selB].sourceId << 20 ^
		(uint64_t)selSource << 10;
	if (staging && !staged.slots[selB][selS].samples.empty())
		key ^= (uint64_t)(staged.slots[selB][selS].samples[100] * 1e6);
	if (key == previewKey && previewKey)
		return;
	previewKey = key;
	auditioned = auditionTable(&auditionLabel);
	// Played from a buffer the audio engine owns (OS-022: nothing the audio thread reads belongs to this window)
	previewP = auditioned.empty() ? &silentBank : audioStageTable(auditioned.data(), (int)auditioned.size() / WAVE_LEN, AUDIO_CLIENT_WAVPAK);
}

void stepSelection(int dir) {
	int idx = selB * SLOTS + selS;
	for (int k = 0; k < BANKS * SLOTS; k++) {
		idx = (idx + dir + BANKS * SLOTS) % (BANKS * SLOTS);
		int b = idx / SLOTS, s = idx % SLOTS;
		bool filled = staging ? staged.slots[b][s].filled : (cardSlot(b, s) && cardSlot(b, s)->filled);
		if (filled) {
			selB = b;
			selS = s;
			hearing = HEAR_GENERATED;
			return;
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Drawing helpers

/** SameLine if an item `width` wide still fits on this line (leaving `reserve` at the right), else a new line */
void flow(float width, float spacing = -1.f, float reserve = 0.f) {
	ImGui::SameLine(0, spacing);
	if (ImGui::GetCursorPosX() + width > ImGui::GetWindowContentRegionMax().x - reserve)
		ImGui::NewLine();
}

float buttonWidth(const char *label) {
	return ImGui::CalcTextSize(label, NULL, true).x + ImGui::GetStyle().FramePadding.x * 2.f;
}

void rowLabel(const char *label, float column = 150.f) {
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("%s", label);
	// Narrow panels: the label's own width, so the control keeps its room
	float w = ImGui::GetWindowContentRegionMax().x;
	if (w < 420.f)
		column = std::min(column, ImGui::CalcTextSize(label).x + 12.f + ImGui::GetStyle().WindowPadding.x);
	ImGui::SameLine(column);
}

/** Segmented buttons whose items can be scripted as "<id>:<label>" */
bool seg(const char *id, const char *const *labels, int count, int *selected, bool wrap = false) {
	bool changed = false;
	ImGui::PushID(id);
	float right = ImGui::GetWindowContentRegionMax().x;
	for (int i = 0; i < count; i++) {
		bool on = *selected == i;
		ImU32 bg = on ? colAlpha(theme.accent, 0.20f) : theme.control;
		ImGui::PushStyleColor(ImGuiCol_Button, v4(bg));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, v4(on ? colAlpha(theme.accent, 0.28f) : theme.controlHover));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, v4(colAlpha(theme.accent, 0.35f)));
		ImGui::PushStyleColor(ImGuiCol_Text, v4(on ? theme.accent : theme.text));
		if (i > 0) {
			float w = ImGui::CalcTextSize(labels[i]).x + ImGui::GetStyle().FramePadding.x * 2.f;
			ImGui::SameLine(0, 2);
			if (wrap && ImGui::GetCursorPosX() + w > right)
				ImGui::NewLine();
		}
		ImGui::PushID(i);
		bool pressed = ImGui::Button(labels[i]);
		std::string key = std::string(id) + ":" + labels[i];
		uiAuditRecord(key.c_str());
		if (pressed || uiScriptClick(key.c_str())) {
			changed = *selected != i;
			*selected = i;
		}
		ImGui::PopID();
		ImGui::PopStyleColor(4);
	}
	ImGui::PopID();
	return changed;
}

bool slider(const char *id, const char *label, float *v, float lo, float hi, const char *fmt, float power = 1.f) {
	return ui::Slider(id, label, v, lo, hi, fmt, power);
}

bool intSlider(const char *id, const char *label, int *v, int lo, int hi) {
	float f = (float)*v;
	if (ui::Slider(id, label, &f, (float)lo, (float)hi, "%.0f")) {
		*v = std::max(lo, std::min(hi, (int)lroundf(f)));
		return true;
	}
	return false;
}

/** Two sliders side by side for a range */
bool rangeSliders(const char *id, const char *label, pak::Range *r, float lo, float hi, const char *fmt) {
	ImGui::PushID(id);
	float w = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	ImGui::PushItemWidth(w);
	std::string a = std::string(label) + " low", b = std::string(label) + " high";
	bool c = slider("##lo", a.c_str(), &r->lo, lo, hi, fmt);
	ImGui::SameLine();
	c |= slider("##hi", b.c_str(), &r->hi, lo, hi, fmt);
	ImGui::PopItemWidth();
	if (r->lo > r->hi)
		std::swap(r->lo, r->hi);
	ImGui::PopID();
	return c;
}

bool section(const char *label, int force, bool defaultOpen) {
	if (force >= 0 && scrollTarget == force) {
		ImGui::SetScrollHere(0.f);
		scrollTarget = -1;
	}
	if (force >= 0 && forceOpen[force]) {
		ImGui::SetNextTreeNodeOpen(true);
		forceOpen[force] = false;
	}
	return ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
}

void wrapped(ImU32 col, const char *fmt, ...) IM_FMTARGS(2);
void wrapped(ImU32 col, const char *fmt, ...) {
	char t[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(t, sizeof(t), fmt, args);
	va_end(args);
	ImGui::PushStyleColor(ImGuiCol_Text, v4(col));
	ImGui::TextWrapped("%s", t);
	ImGui::PopStyleColor();
}

/** A table as a few stacked waves (a waterfall), back to front */
void waterfall(const std::vector<float> &t, ImVec2 size) {
	ImDrawList *dl = ImGui::GetWindowDrawList();
	ImVec2 a = ImGui::GetCursorScreenPos();
	ImGui::Dummy(size);
	dl->AddRectFilled(a, a + size, theme.display, ImGui::GetStyle().FrameRounding);
	int waves = (int)t.size() / WAVE_LEN;
	if (!waves)
		return;
	const int LAYERS = 12;
	float dx = 5.f, dy = 5.f;
	float left = a.x + 8.f, right = a.x + size.x - 8.f - dx * (LAYERS - 1);
	float amp = (size.y - 16.f - dy * (LAYERS - 1)) * 0.5f;
	int current = (int)clampf(roundf(morphZ * (waves - 1) / std::max(1, BANK_LEN - 1)), 0.f, (float)(waves - 1));
	for (int layer = LAYERS - 1; layer >= 0; layer--) {
		int w = waves <= 1 ? 0 : (int)lroundf((float)layer * (waves - 1) / (LAYERS - 1));
		const float *wave = &t[(size_t)w * WAVE_LEN];
		float baseY = a.y + 8.f + amp + dy * (LAYERS - 1) - layer * dy;
		ImVec2 pts[64];
		for (int i = 0; i < 64; i++) {
			int s = i * (WAVE_LEN - 1) / 63;
			pts[i] = ImVec2(left + layer * dx + (right - left) * i / 63.f, baseY - clampf(wave[s], -1.f, 1.f) * amp);
		}
		bool near = abs(w - current) <= (waves - 1) / (LAYERS - 1) / 2;
		float alpha = near ? 1.f : 0.2f + 0.5f * (1.f - (float)layer / LAYERS);
		dl->AddPolyline(pts, 64, colAlpha(colMix(theme.accent, theme.accent2, (float)layer / LAYERS), alpha), false,
			near ? 1.8f : 1.f, true);
	}
}

/** The wave under the playhead, large */
void waveView(ImVec2 size) {
	ImDrawList *dl = ImGui::GetWindowDrawList();
	ImVec2 a = ImGui::GetCursorScreenPos();
	ImGui::Dummy(size);
	dl->AddRectFilled(a, a + size, theme.display, ImGui::GetStyle().FrameRounding);
	if (auditioned.empty()) {
		const char *t = "Nothing to play";
		ImVec2 ts = ImGui::CalcTextSize(t);
		dl->AddText(a + (size - ts) * 0.5f, theme.textDim, t);
		return;
	}
	int w = (int)clampf(roundf(morphZ), 0.f, (float)(BANK_LEN - 1));
	const float *wave = previewP->waves[w].postSamples;
	ImVec2 pts[WAVE_LEN];
	float mid = a.y + size.y * 0.5f, half = size.y * 0.5f - 6.f;
	for (int i = 0; i < WAVE_LEN; i++)
		pts[i] = ImVec2(a.x + 6.f + (size.x - 12.f) * i / (WAVE_LEN - 1), mid - clampf(wave[i], -1.f, 1.f) * half);
	dl->AddLine(ImVec2(a.x + 6.f, mid), ImVec2(a.x + size.x - 6.f, mid), theme.gridStrong);
	if (theme.modern)
		ui::FillUnderCurve(dl, pts, WAVE_LEN, mid, colAlpha(theme.accent, 0.28f), colAlpha(theme.accent, 0.02f));
	ui::GlowPolyline(dl, pts, WAVE_LEN, theme.accent, 1.6f);
	char label[32];
	snprintf(label, sizeof(label), "wave %d", w * (pak::WAVES - 1) / std::max(1, BANK_LEN - 1) + 1);
	ImVec2 ls = ImGui::CalcTextSize(label);
	dl->AddText(ImVec2(a.x + size.x - ls.x - 6.f, a.y + size.y - ls.y - 3.f), theme.textDim, label);
}

/** Harmonic spectrum of the wave under the playhead (harmonics 1-64, dB) */
void spectrumView(ImVec2 size) {
	ImDrawList *dl = ImGui::GetWindowDrawList();
	ImVec2 a = ImGui::GetCursorScreenPos();
	ImGui::Dummy(size);
	dl->AddRectFilled(a, a + size, theme.display, ImGui::GetStyle().FrameRounding);
	if (auditioned.empty())
		return;
	int w = (int)clampf(roundf(morphZ), 0.f, (float)(BANK_LEN - 1));
	const float *wave = previewP->waves[w].postSamples;
	const int H = 64;
	float mags[H];
	float peak = 1e-9f;
	for (int k = 1; k <= H; k++) {
		double re = 0, im = 0;
		for (int i = 0; i < WAVE_LEN; i++) {
			double ph = 2.0 * M_PI * k * i / WAVE_LEN;
			re += wave[i] * cos(ph);
			im -= wave[i] * sin(ph);
		}
		mags[k - 1] = (float)sqrt(re * re + im * im) * 2.f / WAVE_LEN;
		peak = std::max(peak, mags[k - 1]);
	}
	float bw = (size.x - 12.f) / H;
	for (int k = 0; k < H; k++) {
		float db = 20.f * log10f(std::max(mags[k] / peak, 1e-6f));
		float h = clampf((db + 72.f) / 72.f, 0.f, 1.f) * (size.y - 18.f);
		ImVec2 p0 = ImVec2(a.x + 6.f + k * bw, a.y + size.y - 6.f - h), p1 = ImVec2(a.x + 6.f + (k + 1) * bw - 1.f, a.y + size.y - 6.f);
		dl->AddRectFilled(p0, p1, colAlpha(colMix(theme.accent, theme.accent2, (float)k / H), 0.85f));
	}
	dl->AddText(ImVec2(a.x + 6.f, a.y + 3.f), theme.textDim, "harmonics 1-64, 72 dB");
}

// ---------------------------------------------------------------------------------------------------------------------
// Panels

void headerRow() {
	const float closeW = 90.f;
	const float reserve = closeW + ImGui::GetStyle().ItemSpacing.x;
	float firstRowY = ImGui::GetCursorPosY();
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextColored(v4(theme.accent), "GENERATE WAVPAK");
	static const char *modes[2] = {"Standard", "OSIRIS INTELLIGENCE"};
	ImGui::SameLine(0, 16);
	seg("mode", modes, 2, &dialogMode);
	// Pack name
	static char packName[48];
	if (strcmp(packName, session.profile.name.c_str()) != 0 && !ImGui::IsAnyItemActive())
		snprintf(packName, sizeof(packName), "%s", session.profile.name.c_str());
	flow(ImGui::CalcTextSize("Pack").x + 178.f, 20.f, reserve);
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Pack");
	ImGui::SameLine();
	ImGui::PushItemWidth(170);
	if (ImGui::InputText("##packName", packName, sizeof(packName)))
		session.profile.name = packName;
	ImGui::PopItemWidth();
	// Master seed
	if (seedShown != session.profile.masterSeed) {
		snprintf(seedBuf, sizeof(seedBuf), "%s", seeds::toHex(session.profile.masterSeed).c_str());
		seedShown = session.profile.masterSeed;
	}
	flow(ImGui::CalcTextSize("Master seed").x + 158.f + buttonWidth("Randomise Seed"), 16.f, reserve);
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Master seed");
	ImGui::SameLine();
	ImGui::PushItemWidth(150);
	if (ImGui::InputText("##seed", seedBuf, sizeof(seedBuf), ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase)) {
		uint64_t v;
		if (seeds::fromHex(seedBuf, &v)) {
			session.profile.masterSeed = v;
			seedShown = v;
		}
	}
	ImGui::PopItemWidth();
	ImGui::SameLine();
	if (uiButton("Randomise Seed")) {
		session.profile.masterSeed = seeds::fromEntropy();
		used = true;
	}
	flow(ImGui::CalcTextSize("Cross-bank diversity").x + 30.f, 16.f, reserve);
	ImGui::Checkbox("Cross-bank diversity", &session.profile.crossBankDiversity);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("Also compare each table with the other banks when rejecting near-duplicates");
	flow(buttonWidth("Load Vol. 1 Pack"), 16.f, reserve);
	if (uiButton("Load Vol. 1 Pack", ImVec2(0, 0), !running())) {
		uint64_t seed = session.profile.masterSeed;
		int ids[BANKS];
		for (int b = 0; b < BANKS; b++)
			ids[b] = session.profile.banks[b].sourceId;
		session.profile = pak::jungleDnbVol1();
		session.profile.masterSeed = seed;
		for (int b = 0; b < BANKS; b++)
			session.profile.banks[b].sourceId = ids[b];
		setMessage("Loaded the Jungle & DnB Vol. 1 bank layout (your seed and sources kept)");
	}
	// Close at the right of the first row
	float after = ImGui::GetCursorPosY();
	ImGui::SameLine();
	ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - closeW, firstRowY));
	if (uiButton("Close", ImVec2(closeW, 0), !running()))
		ImGui::CloseCurrentPopup();
	ImGui::SetCursorPosY(std::max(after, ImGui::GetCursorPosY()));
}

void sourcesPanel(float height) {
	ImGui::BeginChild("sources", ImVec2(0, height), true);
	ui::SectionHeading("Source");
	float w = ImGui::GetContentRegionAvailWidth();
	if (uiButton("PULL FROM EDITOR", ImVec2(w, 48.f), true, true))
		pullFromEditor();
	wrapped(theme.textDim, "Copies the editor's waves as a source. The editor is never changed.");
	static const char *scopes[snap::SCOPE_COUNT] = {"Table", "Wave", "Range", "Keyframes"};
	seg("scope", scopes, snap::SCOPE_COUNT, &captureScope, true);
	static const char *reps[2] = {"As heard", "Raw"};
	seg("rep", reps, 2, &captureRep);
	for (const snap::Issue &i : captureIssues)
		wrapped(i.severity == snap::Issue::ERROR ? errorColor() : warnColor(), "%s", i.message.c_str());

	ImGui::Dummy(ImVec2(0, 2));
	ImGui::TextDisabled("CAPTURED SOURCES");
	std::vector<int> ids = session.library.ids();
	if (ids.empty())
		ImGui::TextDisabled("None yet");
	if (!session.library.get(selSource) && !ids.empty())
		selSource = ids.back();
	ImGui::BeginChild("sourceList", ImVec2(0, std::min(120.f, 26.f * std::max<size_t>(1, ids.size()) + 6.f)), false);
	for (int id : ids) {
		ImGui::PushID(id);
		std::string label = sourceLabel(id);
		if (ImGui::Selectable(label.c_str(), selSource == id)) {
			selSource = id;
			previewKey = 0;
		}
		ImGui::PopID();
	}
	ImGui::EndChild();

	const snap::Snapshot *s = session.library.get(selSource);
	if (s) {
		std::vector<unsigned char> marks(s->count(), ui::STRIP_NORMAL);
		for (int k : s->keyframes)
			if (k >= 0 && k < s->count())
				marks[k] = ui::STRIP_KEYFRAME;
		ui::WaveStrip("##sourceStrip", s->samples().data(), s->count(), marks.data(), 42.f);
		static const char *scopeNames[snap::SCOPE_COUNT] = {"whole table", "selected wave", "selected range", "keyframes"};
		ImGui::Text("%s", s->name.c_str());
		ImGui::TextDisabled("%d %s of %d, %s, %s", s->count(), s->count() == 1 ? "wave" : "waves", s->tableLength,
			scopeNames[s->scope], s->representation == snap::RAW ? "raw" : "as heard");
		ImGui::TextDisabled("fingerprint %s", seeds::toHex(s->fingerprint).substr(0, 8).c_str());
		if (uiButton("Refresh from Editor", ImVec2(-1, 0), s->origin == "Editor"))
			refreshSource(selSource);
		bool clear = uiButton("Clear Source", ImVec2(-1, 0));
		if (uiButton("Audition Source", ImVec2(-1, 0))) {
			hearing = HEAR_SOURCE;
			int b;
			for (b = 0; b < BANKS && session.profile.banks[b].sourceId != selSource; b++) {
			}
			if (b < BANKS)
				selB = b;
			previewKey = 0;
			playEnabled = true;
		}
		if (clear) {
			clearSource(selSource);
			s = nullptr;
		}
		ImGui::Dummy(ImVec2(0, 2));
		s = session.library.get(selSource);
		if (s)
			ImGui::TextDisabled("USE FOR BANKS");
		float bw = floorf((ImGui::GetContentRegionAvailWidth() - 3 * ImGui::GetStyle().ItemSpacing.x) / BANKS);
		for (int b = 0; b < BANKS && s; b++) {
			if (b)
				ImGui::SameLine();
			bool on = session.profile.banks[b].sourceId == selSource && session.profile.banks[b].source != pak::SYNTHESIS;
			char label[16];
			snprintf(label, sizeof(label), "%c##use", 'A' + b);
			if (uiButton(label, ImVec2(bw, 0), true, on))
				assignSource(b, selSource, !on);
		}
		if (s && uiButton("All 128 From This Source", ImVec2(-1, 0)))
			for (int b = 0; b < BANKS; b++)
				assignSource(b, selSource, true);
	}
	ImGui::EndChild();
}

void recipesSection(pak::BankProfile &b) {
	if (!section("Recipes and weighting", 0, b.source != pak::SOURCE))
		return;
	if (b.source == pak::SOURCE) {
		ImGui::TextDisabled("Every table in this bank comes from the source; recipes aren't used.");
		return;
	}
	int counting = b.exactCounts ? 0 : 1;
	static const char *countModes[2] = {"Exact counts", "Weights"};
	if (seg("counting", countModes, 2, &counting)) {
		b.exactCounts = counting == 0;
		if (b.exactCounts) {
			for (pak::Recipe &r : b.recipes)
				r.count = (int)lroundf(r.weight * 10.f);
			fitCounts(b);
		}
		else
			for (pak::Recipe &r : b.recipes)
				r.weight = std::max(0.1f, (float)r.count);
	}
	ImGui::SameLine(0, 18);
	ImGui::Checkbox("Shuffle slot order", &b.shuffle);
	int target = b.source == pak::MIXED ? b.tables - b.sourceCount : b.tables;
	int total = 0;
	for (const pak::Recipe &r : b.recipes)
		total += r.count;
	int remove = -1;
	for (size_t i = 0; i < b.recipes.size(); i++) {
		pak::Recipe &r = b.recipes[i];
		ImGui::PushID((int)i);
		ImGui::AlignFirstTextHeightToWidgets();
		ImGui::Text("%s", gen::typeName(r.type));
		float nameCol = std::min(110.f, ImGui::GetContentRegionAvailWidth() * 0.28f);
		ImGui::SameLine(nameCol);
		float tail = buttonWidth("Ranges") + buttonWidth("x") + 2 * ImGui::GetStyle().ItemSpacing.x;
		ImGui::PushItemWidth(std::max(50.f, ImGui::GetContentRegionAvailWidth() - tail));
		if (b.exactCounts)
			intSlider("##count", "Tables", &r.count, 0, 32);
		else
			slider("##weight", "Weight", &r.weight, 0.f, 10.f, "%.1f");
		ImGui::PopItemWidth();
		ImGui::SameLine();
		if (uiButton("Ranges"))
			ImGui::OpenPopup("ranges");
		ImGui::SameLine();
		if (uiButton("x"))
			remove = (int)i;
		if (ImGui::BeginPopup("ranges")) {
			ImGui::Text("%s ranges", gen::typeName(r.type));
			ImGui::PushItemWidth(360);
			rangeSliders("bright", "Brightness", &r.brightness, 0.f, 1.f, "%.2f");
			rangeSliders("move", "Movement", &r.movement, 0.f, 1.f, "%.2f");
			rangeSliders("grit", "Grit", &r.grit, 0.f, 1.f, "%.2f");
			ImGui::PopItemWidth();
			pak::Range k = {(float)r.keyMin, (float)r.keyMax};
			if (rangeSliders("keys", "Keyframes", &k, 2.f, 8.f, "%.0f")) {
				r.keyMin = (int)lroundf(k.lo);
				r.keyMax = (int)lroundf(k.hi);
			}
			if (uiButton("Defaults")) {
				pak::Recipe d = pak::recipeDefaults(r.type);
				d.count = r.count;
				d.weight = r.weight;
				r = d;
			}
			ImGui::EndPopup();
		}
		ImGui::PopID();
	}
	if (remove >= 0)
		b.recipes.erase(b.recipes.begin() + remove);
	// Add a recipe
	static int addType = 0;
	const char *names[gen::TYPE_COUNT];
	for (int t = 0; t < gen::TYPE_COUNT; t++)
		names[t] = gen::typeName((gen::Type)t);
	ImGui::PushItemWidth(150);
	ImGui::Combo("##addType", &addType, names, gen::TYPE_COUNT);
	ImGui::PopItemWidth();
	ImGui::SameLine();
	if (uiButton("Add Recipe")) {
		pak::Recipe r = pak::recipeDefaults((gen::Type)addType);
		r.count = 0;
		r.weight = 1.f;
		b.recipes.push_back(r);
	}
	if (b.exactCounts) {
		ImGui::SameLine(0, 18);
		ImGui::AlignFirstTextHeightToWidgets();
		if (total == target)
			ImGui::TextDisabled("%d of %d tables", total, target);
		else
			ImGui::TextColored(v4(warnColor()), "%d of %d tables", total, target);
		ImGui::SameLine();
		if (uiButton("Fit Counts", ImVec2(0, 0), total != target))
			fitCounts(b);
	}
}

void diversitySection(pak::BankProfile &b) {
	if (!section("Diversity", 1, true))
		return;
	int preset = b.diversityPreset;
	const char *labels[pak::DIVERSITY_PRESET_COUNT];
	for (int i = 0; i < pak::DIVERSITY_PRESET_COUNT; i++)
		labels[i] = pak::diversityPresetName((pak::DiversityPreset)i);
	if (seg("diversity", labels, pak::DIVERSITY_PRESET_COUNT, &preset, true)) {
		b.diversityPreset = (pak::DiversityPreset)preset;
		pak::applyDiversityPreset(b.diversityPreset, &b.diversity);
	}
	ImGui::Checkbox("Reject exact duplicates (judged on the exported 16-bit audio)", &b.diversity.rejectExact);
	bool custom = false;
	ImGui::PushItemWidth(-1);
	custom |= ImGui::Checkbox("Reject near-duplicates", &b.diversity.rejectNear);
	float near = (float)b.diversity.nearScore, corr = (float)b.diversity.nearCorrelation;
	if (slider("##near", "Near-duplicate below distance", &near, 0.f, 0.3f, "%.3f")) {
		b.diversity.nearScore = near;
		custom = true;
	}
	if (slider("##corr", "... and aligned correlation above", &corr, 0.8f, 1.f, "%.3f")) {
		b.diversity.nearCorrelation = corr;
		custom = true;
	}
	bool close = b.diversity.sourceMaxScore > 0.0;
	if (ImGui::Checkbox("Prioritise similarity to the source (related variations)", &close)) {
		b.diversity.sourceMaxScore = close ? 0.35 : 0.0;
		custom = true;
	}
	if (close) {
		float m = (float)b.diversity.sourceMaxScore;
		if (slider("##srcmax", "Furthest from the source", &m, 0.02f, 1.f, "%.3f")) {
			b.diversity.sourceMaxScore = m;
			custom = true;
		}
	}
	ImGui::PopItemWidth();
	if (custom)
		b.diversityPreset = pak::DIVERSITY_CUSTOM;
	ImGui::TextDisabled("Thresholds are never relaxed on their own: slots that can't meet them are reported.");
}

void mutationSection(pak::BankProfile &b, Mode mode) {
	if (!section("Mutation", 2, needsSource(mode)))
		return;
	if (!needsSource(mode)) {
		ImGui::TextDisabled("Random synthesis: choose a source mode to use mutation.");
		return;
	}
	if (mode == M_EXACT) {
		ImGui::TextDisabled("Exact source: nothing is mutated.");
		return;
	}
	ImGui::PushItemWidth(-1);
	rangeSliders("strength", "Strength", &b.strength, 0.f, 2.f, "%.2f");
	rangeSliders("preserve", "Preservation", &b.preservation, 0.f, 1.f, "%.2f");
	if (mode == M_HYBRID)
		rangeSliders("hybrid", "Hybrid amount", &b.hybrid, 0.f, 1.f, "%.2f");
	ImGui::PopItemWidth();
	ImGui::TextDisabled("Each slot gets its own strength, preservation%s from these ranges (stratified).",
		mode == M_HYBRID ? " and hybrid amount" : "");
	ImGui::Dummy(ImVec2(0, 2));
	ImGui::TextDisabled(b.customMutation ? "OPERATIONS (custom)" : "OPERATIONS (%s preset; moving one switches to Custom)",
		pak::mutationPresetName(b.mutation));
	float ops[8];
	currentOps(b, ops);
	static const char *names[8] = {"Harmonic amplitude", "Relative phase", "Spectral envelope", "Tilt", "Add / remove",
		"Formants", "Nonlinear", "Movement"};
	float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	ImGui::PushItemWidth(half);
	bool changed = false;
	int which = -1;
	for (int i = 0; i < 8; i++) {
		if (i % 2)
			ImGui::SameLine();
		char id[16];
		snprintf(id, sizeof(id), "##op%d", i);
		if (slider(id, names[i], &ops[i], 0.f, 1.f, "%.2f")) {
			changed = true;
			which = i;
		}
	}
	ImGui::PopItemWidth();
	if (changed) {
		b.customMutation = true;
		memcpy(b.custom, ops, sizeof(ops));
		if (which == 7)
			b.movementOfMutation = -1.f; // movement is now the custom value
	}
}

void advancedSection(pak::BankProfile &b, Mode mode, int bank) {
	if (!section("Advanced DSP", 3, false))
		return;
	// Normalisation and vintage are synthesis settings: shown only when the bank synthesises tables (source tables
	// get their level from Gain), so no control here is without effect
	bool synth = b.source == pak::SYNTHESIS || (b.source == pak::MIXED && b.sourceCount < b.tables);
	ImGui::PushItemWidth(-1);
	intSlider("##bandwidth", "Bandwidth (highest harmonic)", &b.bandwidth, 1, 127);
	ImGui::PopItemWidth();
	if (synth) {
		rowLabel("Normalise");
		const char *norms[gen::NORM_COUNT];
		for (int i = 0; i < gen::NORM_COUNT; i++)
			norms[i] = gen::normaliseName((gen::Normalise)i);
		int norm = b.normalise;
		if (seg("normalise", norms, gen::NORM_COUNT, &norm, true))
			b.normalise = (gen::Normalise)norm;
	}
	ImGui::PushItemWidth(-1);
	slider("##floor", "Fundamental floor (share of energy)", &b.fundamentalFloor, 0.f, 0.9f, "%.2f");
	ImGui::PopItemWidth();
	ImGui::Checkbox("Protect the fundamental", &b.protectFundamental);
	if (needsSource(mode)) {
		ImGui::SameLine(0, 18);
		ImGui::Checkbox("Protect keyframes", &b.protectKeyframes);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("The source's keyframe-marked waves are copied exactly");
		rowLabel("Protected harmonics");
		// Text form, e.g. "2, 3, 5"
		std::string shown;
		for (size_t i = 0; i < b.protectedHarmonics.size(); i++)
			shown += (i ? ", " : "") + std::to_string(b.protectedHarmonics[i]);
		if (!ImGui::IsAnyItemActive() || strlen(protectBuf[bank]) == 0)
			snprintf(protectBuf[bank], sizeof(protectBuf[bank]), "%s", shown.c_str());
		ImGui::PushItemWidth(-1);
		if (ImGui::InputText("##protect", protectBuf[bank], sizeof(protectBuf[bank]))) {
			std::vector<int> h;
			const char *p = protectBuf[bank];
			while (*p) {
				char *end;
				long v = strtol(p, &end, 10);
				if (end == p) {
					p++;
					continue;
				}
				if (v >= 1 && v <= 127 && std::find(h.begin(), h.end(), (int)v) == h.end())
					h.push_back((int)v);
				p = end;
			}
			b.protectedHarmonics = h;
		}
		ImGui::PopItemWidth();
		rowLabel("Gain");
		static const char *gains[4] = {"Source level", "Source RMS", "Source peak", "Normalised"};
		int g = b.gain;
		if (seg("gain", gains, 4, &g, true))
			b.gain = (evo::Mutation::Gain)g;
		bool movement = b.movementOfMutation >= 0.f;
		if (ImGui::Checkbox("Override movement", &movement))
			b.movementOfMutation = movement ? 0.5f : -1.f;
		if (movement) {
			ImGui::SameLine();
			ImGui::PushItemWidth(-1);
			slider("##movement", "Movement", &b.movementOfMutation, 0.f, 1.f, "%.2f");
			ImGui::PopItemWidth();
		}
	}
	if (synth) {
		rowLabel("Vintage");
		const char *vintages[gen::VINTAGE_COUNT];
		for (int v = 0; v < gen::VINTAGE_COUNT; v++)
			vintages[v] = v == gen::SP1200 ? "SP-1200" : gen::vintageName((gen::Vintage)v);
		int vin = b.vintage;
		if (seg("vintage", vintages, gen::VINTAGE_COUNT, &vin, true))
			b.vintage = (gen::Vintage)vin;
		if (b.vintage != gen::VINTAGE_OFF) {
			ImGui::PushItemWidth(-1);
			slider("##vshare", "Share of the synthesised tables with vintage", &b.vintageShare, 0.f, 1.f, "%.2f");
			ImGui::PopItemWidth();
		}
	}
	else
		ImGui::TextDisabled("Normalisation and vintage apply to synthesised tables; source tables use Gain.");
	ImGui::PushItemWidth(-1);
	intSlider("##attempts", "Candidates per slot before it's reported", &b.maxAttempts, 1, 40);
	float dc = (float)b.quality.dcMaxDbfs, cont = (float)b.quality.continuityMax, step = (float)b.quality.rmsStepMaxDb;
	if (slider("##dc", "Quality: largest DC (dBFS)", &dc, -120.f, -40.f, "%.0f"))
		b.quality.dcMaxDbfs = dc;
	if (slider("##cont", "Quality: loop-point continuity limit", &cont, 0.5f, 10.f, "%.1f"))
		b.quality.continuityMax = cont;
	if (slider("##step", "Quality: largest level step between waves (dB)", &step, 3.f, 40.f, "%.0f"))
		b.quality.rmsStepMaxDb = step;
	ImGui::PopItemWidth();
}

void bankPanel(float height) {
	ImGui::BeginChild("bank", ImVec2(0, height), true);
	char labels[BANKS][64];
	const char *ptrs[BANKS];
	for (int b = 0; b < BANKS; b++) {
		// Short enough for four tabs side by side
		std::string n = session.profile.banks[b].name;
		size_t room = (size_t)std::max(4.f, (ImGui::GetContentRegionAvailWidth() / BANKS - 40.f) / 8.f);
		if (n.size() > room)
			n = n.substr(0, room - 2) + "..";
		snprintf(labels[b], sizeof(labels[b]), "%c  %s%s", 'A' + b, n.c_str(), session.profile.banks[b].enabled ? "" : " (off)");
		ptrs[b] = labels[b];
	}
	// Tabs, scriptable as "tab:A".."tab:D"
	int before = bankTab;
	ui::Tabs(ptrs, BANKS, &bankTab);
	if (bankTab != before)
		selB = bankTab;
	pak::BankProfile &b = session.profile.banks[bankTab];
	ImGui::PushID(bankTab);
	ImGui::BeginChild("bankScroll", ImVec2(0, 0), false);
	bool narrow = ImGui::GetContentRegionAvailWidth() < 440.f;
	ImGui::Checkbox("Generate this bank", &b.enabled);
	ImGui::SameLine(0, 14);
	char name[48];
	snprintf(name, sizeof(name), "%s", b.name.c_str());
	ImGui::PushItemWidth(narrow ? -1.f : std::max(120.f, ImGui::GetContentRegionAvailWidth() * 0.4f));
	if (ImGui::InputText("##name", name, sizeof(name)))
		b.name = name;
	ImGui::PopItemWidth();
	if (!narrow)
		ImGui::SameLine();
	ImGui::PushItemWidth(-1);
	intSlider("##tables", "Tables", &b.tables, 1, 32);
	ImGui::PopItemWidth();

	// Starting profile: the 24 built-in profiles, then the user's own
	std::vector<std::string> names = pak::bankProfileNames();
	for (const auto &c : session.customProfiles)
		names.push_back("Custom: " + c.first);
	static int pick[BANKS] = {0, 0, 0, 0};
	std::vector<const char *> cn;
	for (const std::string &n : names)
		cn.push_back(n.c_str());
	rowLabel("Starting profile");
	float pad = ImGui::GetStyle().FramePadding.x * 2.f, sp = ImGui::GetStyle().ItemSpacing.x;
	float buttons = ImGui::CalcTextSize("Apply").x + ImGui::CalcTextSize("Copy to All").x + 2 * pad + 2 * sp;
	ImGui::PushItemWidth(narrow ? -1.f : std::max(40.f, ImGui::GetContentRegionAvailWidth() - buttons));
	ImGui::Combo("##profile", &pick[bankTab], cn.data(), (int)cn.size(), 14);
	ImGui::PopItemWidth();
	if (!narrow)
		ImGui::SameLine();
	if (uiButton("Apply")) {
		int keepSource = b.sourceId, keepTables = b.tables;
		bool keepEnabled = b.enabled;
		int builtIn = (int)pak::bankProfileNames().size();
		if (pick[bankTab] < builtIn)
			b = pak::bankProfile(names[pick[bankTab]]);
		else
			b = session.customProfiles[pick[bankTab] - builtIn].second;
		b.sourceId = keepSource;
		b.enabled = keepEnabled;
		if (b.tables != keepTables && !b.exactCounts)
			b.tables = keepTables;
		pak::applyDiversityPreset(b.diversityPreset, &b.diversity);
		setMessage("Bank " + std::string(1, (char)('A' + bankTab)) + " now starts from \"" + names[pick[bankTab]] + "\"");
	}
	ImGui::SameLine();
	if (uiButton("Copy to All")) {
		for (int o = 0; o < BANKS; o++)
			if (o != bankTab) {
				int keep = session.profile.banks[o].sourceId;
				std::string keepName = session.profile.banks[o].name;
				session.profile.banks[o] = b;
				session.profile.banks[o].sourceId = keep ? keep : b.sourceId;
				session.profile.banks[o].name = keepName;
			}
		setMessage("Bank " + std::string(1, (char)('A' + bankTab)) + "'s settings copied to the other banks (names and sources kept)");
	}
	rowLabel("Save as custom");
	ImGui::PushItemWidth(std::max(40.f, ImGui::GetContentRegionAvailWidth() - ImGui::CalcTextSize("Save Profile").x - pad - sp));
	ImGui::InputText("##customName", customName, sizeof(customName));
	ImGui::PopItemWidth();
	ImGui::SameLine();
	if (uiButton("Save Profile", ImVec2(0, 0), customName[0] != 0)) {
		pak::BankProfile c = b;
		c.sourceId = 0;
		c.name = customName;
		bool replaced = false;
		for (auto &x : session.customProfiles)
			if (x.first == customName) {
				x.second = c;
				replaced = true;
			}
		if (!replaced)
			session.customProfiles.push_back(std::make_pair(std::string(customName), c));
		used = true;
		setMessage(std::string("Saved custom profile \"") + customName + "\" (kept in the project)");
		customName[0] = 0;
	}

	if (uiButton("Profile Library...", ImVec2(-1, 0)))
		openLibrary = true;

	// Generation mode
	ui::SectionHeading("Generation");
	Mode mode = modeOf(b);
	int m = mode;
	if (seg("mode", modeLabels, MODE_COUNT, &m, true)) {
		setMode(b, (Mode)m);
		if (needsSource((Mode)m) && !b.sourceId && session.library.get(selSource))
			b.sourceId = selSource;
		mode = (Mode)m;
	}
	ImGui::TextDisabled("%s", modeHelp[mode]);
	if (needsSource(mode)) {
		// Source for this bank
		std::vector<int> ids = session.library.ids();
		std::vector<std::string> labels2;
		int cur = 0;
		labels2.push_back("(none)");
		for (size_t i = 0; i < ids.size(); i++) {
			labels2.push_back(sourceLabel(ids[i]));
			if (ids[i] == b.sourceId)
				cur = (int)i + 1;
		}
		std::vector<const char *> lp;
		for (const std::string &l : labels2)
			lp.push_back(l.c_str());
		rowLabel("Source");
		ImGui::PushItemWidth(-1);
		if (ImGui::Combo("##bankSource", &cur, lp.data(), (int)lp.size()))
			b.sourceId = cur ? ids[cur - 1] : 0;
		ImGui::PopItemWidth();
		if (!b.sourceId)
			wrapped(warnColor(), "No source: use PULL FROM EDITOR, then choose it here.");
		if (mode != M_HYBRID) {
			int fromSource = b.source == pak::MIXED ? b.sourceCount : b.tables;
			ImGui::PushItemWidth(-1);
			if (intSlider("##share", "Tables from the source (the rest from recipes)", &fromSource, 0, b.tables)) {
				b.sourceCount = fromSource;
				b.source = fromSource >= b.tables ? pak::SOURCE : pak::MIXED;
				fitCounts(b);
			}
			ImGui::PopItemWidth();
		}
	}
	recipesSection(b);
	diversitySection(b);
	mutationSection(b, mode);
	advancedSection(b, mode, bankTab);
	// Problems that stop this bank
	std::vector<std::string> problems = pak::validate(b, &session.library);
	if (b.enabled)
		for (const std::string &p : problems)
			wrapped(errorColor(), "%s", p.c_str());
	ImGui::EndChild();
	ImGui::PopID();
	ImGui::EndChild();
}

ImU32 slotColour(int b, int s, bool *hatched) {
	*hatched = false;
	const pak::SlotOutcome &o = outcomes[b][s];
	if (staging) {
		if (o.status == pak::SlotOutcome::FAILED)
			return (o.kinds() & pak::REJECT_STRUCTURAL) && !o.canAcceptBest() ? errorColor() : warnColor();
		if (o.status == pak::SlotOutcome::PENDING)
			return colAlpha(theme.accent, 0.25f);
		if (o.status == pak::SlotOutcome::ACCEPTED)
			return o.best.table.empty() || staged.slots[b][s].provenance.find("user-override") == std::string::npos ?
				theme.accent : colMix(theme.accent, warnColor(), 0.5f);
		if (staged.slots[b][s].filled)
			return colAlpha(theme.text, 0.35f);
		return colAlpha(theme.textDim, 0.12f);
	}
	osiris::Slot *live = cardSlot(b, s);
	if (live && live->filled)
		return colAlpha(theme.text, 0.35f);
	return colAlpha(theme.textDim, 0.12f);
}

void packGrid(float width) {
	ImDrawList *dl = ImGui::GetWindowDrawList();
	float labelW = 22.f;
	float cell = floorf((width - labelW) / SLOTS);
	float gap = cell > 9.f ? 2.f : 1.f;
	float rowH = std::min(cell * 1.5f, 26.f);
	ImVec2 a = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##grid", ImVec2(labelW + cell * SLOTS, rowH * BANKS + 4.f));
	bool hovered = ImGui::IsItemHovered();
	ImVec2 mouse = ImGui::GetIO().MousePos;
	int hb = -1, hs = -1;
	for (int b = 0; b < BANKS; b++) {
		char l[2] = {(char)('A' + b), 0};
		dl->AddText(ImVec2(a.x + 4.f, a.y + b * rowH + (rowH - ImGui::GetFontSize()) * 0.5f), theme.textDim, l);
		for (int s = 0; s < SLOTS; s++) {
			ImVec2 p0 = ImVec2(a.x + labelW + s * cell, a.y + b * rowH + 1.f);
			ImVec2 p1 = ImVec2(p0.x + cell - gap, p0.y + rowH - gap - 1.f);
			bool hatched;
			ImU32 c = slotColour(b, s, &hatched);
			dl->AddRectFilled(p0, p1, c, 2.f);
			if (session.locked[b][s]) {
				dl->AddRect(p0, p1, theme.text, 2.f, ~0, 1.5f);
				ui::Diamond(dl, (p0 + p1) * 0.5f, std::min(3.5f, cell * 0.25f), theme.text);
			}
			if (multi[b][s])
				dl->AddRect(p0 - ImVec2(1, 1), p1 + ImVec2(1, 1), theme.accent2, 2.f, ~0, 1.5f);
			if (b == selB && s == selS)
				dl->AddRect(p0 - ImVec2(2, 2), p1 + ImVec2(2, 2), theme.text, 3.f, ~0, 2.f);
			if (hovered && mouse.x >= p0.x && mouse.x < p0.x + cell && mouse.y >= p0.y && mouse.y < p0.y + rowH) {
				hb = b;
				hs = s;
			}
		}
	}
	if (hb >= 0) {
		const pak::CardSlot &x = staging ? staged.slots[hb][hs] : pak::CardSlot();
		osiris::Slot *live = cardSlot(hb, hs);
		std::string name = staging && x.filled ? x.name : (live && live->filled ? live->name : "empty");
		ImGui::SetTooltip("%s  %s%s\nclick: select   shift-click: add to selection   right-click: lock", slotName(hb, hs).c_str(),
			name.c_str(), session.locked[hb][hs] ? "  (locked)" : "");
		if (ImGui::IsMouseClicked(0)) {
			if (ImGui::GetIO().KeyShift)
				multi[hb][hs] = !multi[hb][hs];
			else {
				memset(multi, 0, sizeof(multi));
				selB = hb;
				selS = hs;
				hearing = HEAR_GENERATED;
			}
		}
		if (ImGui::IsMouseClicked(1))
			session.locked[hb][hs] = !session.locked[hb][hs];
	}
	// Legend
	struct Key {
		ImU32 c;
		const char *t;
	} keys[] = {{theme.accent, "generated"}, {colAlpha(theme.text, 0.35f), "on the card / kept"},
		{warnColor(), "unresolved (similarity)"}, {errorColor(), "failed checks"}, {colAlpha(theme.textDim, 0.12f), "empty"}};
	float right = ImGui::GetWindowContentRegionMax().x;
	for (int i = 0; i < 5; i++) {
		float h = ImGui::GetFontSize();
		if (i) {
			ImGui::SameLine(0, 10);
			if (ImGui::GetCursorPosX() + h + ImGui::CalcTextSize(keys[i].t).x > right)
				ImGui::NewLine();
		}
		ImVec2 p = ImGui::GetCursorScreenPos();
		dl->AddRectFilled(p + ImVec2(0, 3), p + ImVec2(h - 4, h - 1), keys[i].c, 2.f);
		ImGui::Dummy(ImVec2(h - 2, h));
		ImGui::SameLine(0, 3);
		ImGui::TextDisabled("%s", keys[i].t);
	}
}

void slotDetails() {
	const pak::SlotOutcome &o = outcomes[selB][selS];
	const pak::CardSlot *x = staging ? &staged.slots[selB][selS] : nullptr;
	osiris::Slot *live = cardSlot(selB, selS);
	std::string name = x && x->filled ? x->name : (live && live->filled ? live->name : "empty");
	ImGui::Text("%s  %s", slotName(selB, selS).c_str(), name.c_str());
	ImGui::SameLine();
	static const char *status[4] = {"", "waiting", "generated", "UNRESOLVED"};
	if (staging && o.status != pak::SlotOutcome::UNTOUCHED) {
		ImGui::TextColored(v4(o.status == pak::SlotOutcome::FAILED ? warnColor() : theme.accent), "%s", status[o.status]);
		ImGui::SameLine();
		ImGui::TextDisabled("%d %s", o.attempts, o.attempts == 1 ? "candidate" : "candidates");
	}
	if (session.locked[selB][selS]) {
		ImGui::SameLine();
		ImGui::TextColored(v4(theme.text), "locked");
	}
	if (x && x->filled && !x->provenance.empty()) {
		// The parts of the provenance a person wants: recipe/kind and seed
		std::string p = x->provenance;
		size_t k = p.find("kind="), seed = p.find("seed=");
		std::string shortP;
		if (k != std::string::npos)
			shortP += p.substr(k, p.find(' ', k) - k) + "  ";
		if (seed != std::string::npos)
			shortP += p.substr(seed, p.find(' ', seed) - seed);
		ImGui::TextDisabled("%s", shortP.c_str());
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("%s", p.c_str());
	}
	if (staging) {
		for (const qa::Finding &f : o.warnings)
			wrapped(warnColor(), "%s: %s", f.check.c_str(), f.message.c_str());
		if (o.status == pak::SlotOutcome::FAILED || (!o.rejections.empty() && o.status != pak::SlotOutcome::ACCEPTED)) {
			int shown = 0;
			for (size_t i = o.rejections.size(); i-- > 0 && shown < 2; shown++) {
				int kind = i < o.rejectionKinds.size() ? o.rejectionKinds[i] : 0;
				bool structural = kind & pak::REJECT_STRUCTURAL;
				wrapped(structural ? errorColor() : warnColor(), "%s %s", structural ? "Failed check:" : "Similarity:",
					o.rejections[i].c_str());
			}
			if (o.status == pak::SlotOutcome::FAILED) {
				if (o.canAcceptBest())
					ImGui::TextDisabled("%d structurally valid candidate(s) were rejected only for similarity.", o.similarityRejections);
				else
					wrapped(errorColor(), "No candidate passed the quality checks: there's nothing valid to accept.");
			}
		}
	}
	// Slot actions
	bool b1 = uiButton(session.locked[selB][selS] ? "Unlock Slot" : "Lock Slot");
	if (b1)
		session.locked[selB][selS] = !session.locked[selB][selS];
	flow(buttonWidth("Regenerate Slot"));
	bool all[BANKS] = {false, false, false, false};
	all[selB] = true;
	if (uiButton("Regenerate Slot", ImVec2(0, 0), !running() && !session.locked[selB][selS])) {
		std::vector<std::pair<int, int>> one(1, std::make_pair(selB, selS));
		startRun(all, one, true, "Regenerating " + slotName(selB, selS));
	}
	flow(buttonWidth("Regenerate Bank"));
	if (uiButton("Regenerate Bank", ImVec2(0, 0), !running())) {
		std::vector<std::pair<int, int>> slots;
		for (int s = 0; s < session.profile.banks[selB].tables; s++)
			if (!session.locked[selB][s])
				slots.push_back(std::make_pair(selB, s));
		startRun(all, slots, true, std::string("Regenerating bank ") + (char)('A' + selB));
	}
	if (staging && o.status == pak::SlotOutcome::FAILED) {
		if (uiButton("Accept Best Valid Candidate", ImVec2(0, 0), o.canAcceptBest()))
			acceptBest(selB, selS);
		flow(buttonWidth("Leave Slot As It Was"));
		if (uiButton("Leave Slot As It Was"))
			leaveSlot(selB, selS);
	}
}

void unresolvedPanel() {
	std::vector<std::pair<int, int>> u = unresolved();
	if (u.empty())
		return;
	ImGui::PushStyleColor(ImGuiCol_Text, v4(warnColor()));
	ImGui::Text("%d UNRESOLVED %s", (int)u.size(), u.size() == 1 ? "SLOT" : "SLOTS");
	ImGui::PopStyleColor();
	int structural = 0, similar = 0;
	std::string list;
	for (size_t i = 0; i < u.size(); i++) {
		const pak::SlotOutcome &o = outcomes[u[i].first][u[i].second];
		bool valid = o.canAcceptBest();
		(valid ? similar : structural)++;
		if (i < 16)
			list += (i ? ", " : "") + slotName(u[i].first, u[i].second) + (valid ? "" : "!");
	}
	if (u.size() > 16)
		list += ", ...";
	ImGui::TextWrapped("%s", list.c_str());
	ImGui::TextDisabled("%d rejected only for similarity, %d with no structurally valid candidate (!)", similar, structural);
	bool banks[BANKS] = {true, true, true, true};
	// Three to a row where they fit, else two
	int cols = ImGui::GetContentRegionAvailWidth() >= 3 * (buttonWidth("Cancel Generation") + 8.f) ? 3 : 2;
	float w3 = floorf((ImGui::GetContentRegionAvailWidth() - (cols - 1) * ImGui::GetStyle().ItemSpacing.x) / cols);
	int col = 0;
	auto next = [&]() {
		if (++col % cols)
			ImGui::SameLine();
	};
	if (uiButton("Retry Unresolved", ImVec2(w3, 0), !running()))
		startRun(banks, u, true, "Retrying unresolved slots");
	next();
	if (uiButton("Retry Stronger", ImVec2(w3, 0), !running()))
		startRun(banks, u, true, "Retrying with 25% stronger mutation (source slots; synthesis slots get new candidates)", 1.25f);
	if (ImGui::IsItemHovered())
		ImGui::SetTooltip("New candidates; source slots also get 25%% more mutation strength (kept in each table's record)");
	next();
	if (uiButton("Accept Best Valid", ImVec2(w3, 0), similar > 0)) {
		int n = 0;
		for (const std::pair<int, int> &x : u)
			n += acceptBest(x.first, x.second);
		setMessage("Accepted the best structurally valid candidate in " + std::to_string(n) + " slot(s); " +
			std::to_string(structural) + " slot(s) had none and stay unresolved");
	}
	next();
	// Changing the diversity requirement is the user's explicit choice, one step at a time, for the banks involved
	std::set<int> involved;
	for (const std::pair<int, int> &x : u)
		involved.insert(x.first);
	if (uiButton("Relax Diversity", ImVec2(w3, 0), !running())) {
		std::string what;
		for (int b : involved) {
			pak::BankProfile &bp = session.profile.banks[b];
			pak::DiversityPreset p = bp.diversityPreset;
			pak::DiversityPreset next = p == pak::DIVERSITY_STRICT ? pak::DIVERSITY_DIVERSE :
				p == pak::DIVERSITY_DIVERSE ? pak::DIVERSITY_BALANCED :
				p == pak::DIVERSITY_BALANCED || p == pak::DIVERSITY_CUSTOM ? pak::DIVERSITY_RELATED : pak::DIVERSITY_OFF;
			bp.diversityPreset = next;
			pak::applyDiversityPreset(next, &bp.diversity);
			what += std::string(what.empty() ? "" : ", ") + (char)('A' + b) + " to " + pak::diversityPresetName(next);
		}
		setMessage("Diversity changed by you: bank " + what + ". Retry Unresolved to use it.");
	}
	next();
	if (uiButton("Leave Them Empty", ImVec2(w3, 0))) {
		for (const std::pair<int, int> &x : u)
			leaveSlot(x.first, x.second);
		setMessage("Unresolved slots left as they were on the card");
	}
	next();
	if (uiButton("Cancel Generation", ImVec2(w3, 0)))
		discard();
}

void auditionPanel() {
	updatePreview();
	ImGui::TextDisabled("AUDITION");
	ImGui::SameLine();
	ImGui::Text("%s", auditionLabel.c_str());
	int h = hearing;
	static const char *ab[2] = {"B: Generated", "A: Source"};
	if (seg("hear", ab, 2, &h)) {
		hearing = h == 0 ? HEAR_GENERATED : HEAR_SOURCE;
		previewKey = 0;
	}
	flow(70.f);
	bool playing = playEnabled;
	if (uiButton(playing ? "Stop" : "Play", ImVec2(70, 0), true, playing))
		playEnabled = !playEnabled;
	flow(buttonWidth("< Prev"));
	if (uiButton("< Prev"))
		stepSelection(-1);
	flow(buttonWidth("Next >"));
	if (uiButton("Next >"))
		stepSelection(1);
	float avail = ImGui::GetContentRegionAvailWidth();
	float half = (avail - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	ImGui::PushItemWidth(half);
	slider("##pitch", "Pitch", &playFrequency, 20.f, 2000.f, "%.0f Hz", 3.f);
	ImGui::SameLine();
	slider("##pos", "Position", &morphZ, 0.f, (float)(BANK_LEN - 1), "%.1f");
	ImGui::PopItemWidth();
	if (ImGui::Checkbox("Auto-scan", &autoScan))
		morphZSpeed = autoScan ? scanSpeed : 0.f;
	if (!autoScan && morphZSpeed > 0.f) // started elsewhere (or by the test run)
		autoScan = true;
	ImGui::SameLine();
	ImGui::PushItemWidth(-1);
	if (slider("##scan", "Scan speed", &scanSpeed, 0.f, 10.f, "%.2f Hz", 3.f) && autoScan)
		morphZSpeed = scanSpeed;
	ImGui::PopItemWidth();
	float third = (avail - 2 * ImGui::GetStyle().ItemSpacing.x) / 3.f;
	float hh = std::max(60.f, std::min(130.f, ImGui::GetContentRegionAvail().y - 4.f));
	waveView(ImVec2(third, hh));
	ImGui::SameLine();
	waterfall(auditioned, ImVec2(third, hh));
	ImGui::SameLine();
	spectrumView(ImVec2(third, hh));
}

void reviewPanel(float height) {
	ImGui::BeginChild("review", ImVec2(0, height), true);
	ui::SectionHeading(staging ? "Staged pack (not on the card yet)" : "The card");
	packGrid(ImGui::GetContentRegionAvailWidth());
	ImGui::Separator();
	if (!unresolved().empty()) {
		unresolvedPanel();
		ImGui::Separator();
	}
	slotDetails();
	ImGui::EndChild();
}

void redoCommit() {
	if (!committed || !committed->canRedo())
		return;
	osiris::Card *card = cardGet();
	pak::CardImage live = cardImage(*card);
	std::string error;
	if (!committed->redo(live, &error)) {
		setMessage("Can't redo: " + error, true);
		return;
	}
	cardSnapshot("Redo Generate WavPak");
	applyCardImage(live, *card);
	cardChanged();
	memcpy(session.records, recordsAfterCommit, sizeof(session.records));
	memcpy(session.regeneration, regenerationAfterCommit, sizeof(session.regeneration));
	intel::onRedone();
	setMessage("Redone: the committed change is back on the card.");
}

intel::Host intelligenceHost() {
	intel::Host h;
	h.library = &session.library;
	h.locked = session.locked;
	h.staged = &staged;
	h.staging = staging;
	h.busy = running();
	h.beginStaging = [] { beginStaging(); };
	h.live = [] { return liveImage(); };
	h.say = [](const std::string &m, bool warn) { setMessage(m, warn); };
	h.wrote = [](int b, int s) {
		xyWritten[b][s] = true;
		pending[b][s] = pak::TableRecord();
		outcomes[b][s] = pak::SlotOutcome();
	};
	h.addSource = [](const std::vector<float> &waves, const std::string &name) {
		snap::Snapshot sn;
		std::vector<snap::Issue> issues;
		if (!snap::fromSamples(waves, name, "OSIRIS INTELLIGENCE map", &sn, &issues))
			return 0;
		used = true;
		return session.library.add(sn);
	};
	h.sorted = [](int b, const int *order) {
		// everything the window keeps per staged slot moves with its table
		int prevOrder[SLOTS];
		pak::TableRecord prevPending[SLOTS], prevBest[SLOTS];
		bool prevXy[SLOTS];
		std::vector<pak::SlotOutcome> prevOut(outcomes[b], outcomes[b] + SLOTS);
		for (int s = 0; s < SLOTS; s++) {
			prevOrder[s] = sortOrder[b][s];
			prevPending[s] = pending[b][s];
			prevBest[s] = bestRecord[b][s];
			prevXy[s] = xyWritten[b][s];
		}
		for (int s = 0; s < SLOTS; s++) {
			sortOrder[b][s] = prevOrder[order[s]];
			pending[b][s] = prevPending[order[s]];
			bestRecord[b][s] = prevBest[order[s]];
			xyWritten[b][s] = prevXy[order[s]];
			outcomes[b][s] = prevOut[order[s]];
		}
	};
	return h;
}

void actionBar() {
	if (dialogMode == 1) {
		intel::Host h = intelligenceHost();
		intel::actionRow(h);
	}
	else {
	// Fill mode
	int fill = session.fill;
	static const char *fills[3] = {"Replace (except locked)", "Empty slots only", "Selected slots"};
	rowLabel("Fill", 34.f);
	if (seg("fill", fills, 3, &fill))
		session.fill = (pak::Request::Fill)fill;
	ImGui::SameLine(0, 18);
	bool all[BANKS] = {true, true, true, true};
	bool canRun = !running();
	if (running()) {
		float p = (float)engine->progress();
		char overlay[64];
		snprintf(overlay, sizeof(overlay), "%s  %.0f%%", runLabel.c_str(), p * 100.f);
		ImGui::ProgressBar(p, ImVec2(std::max(200.f, ImGui::GetContentRegionAvailWidth() - 110.f), 0), overlay);
		ImGui::SameLine();
		if (uiButton("Cancel", ImVec2(-1, 0)))
			engine->cancel();
	}
	else {
		if (uiButton("Generate All 128", ImVec2(0, 0), canRun, true))
			startRun(all, std::vector<std::pair<int, int>>(), false, "Generating all four banks");
		char label[32];
		snprintf(label, sizeof(label), "Generate Bank %c", 'A' + bankTab);
		flow(buttonWidth(label));
		bool one[BANKS] = {false, false, false, false};
		one[bankTab] = true;
		if (uiButton(label, ImVec2(0, 0), canRun))
			startRun(one, std::vector<std::pair<int, int>>(), false, std::string("Generating bank ") + (char)('A' + bankTab));
		std::vector<std::pair<int, int>> sel;
		for (int b = 0; b < BANKS; b++)
			for (int s = 0; s < SLOTS; s++)
				if (multi[b][s] || (b == selB && s == selS))
					sel.push_back(std::make_pair(b, s));
		snprintf(label, sizeof(label), "Generate %d Selected", (int)sel.size());
		flow(buttonWidth(label));
		if (uiButton(label, ImVec2(0, 0), canRun))
			startRun(all, sel, false, "Generating selected slots");
	}
	}
	// Second row: message, then Commit / Discard / Undo on the right
	float right = ImGui::GetWindowContentRegionMax().x;
	float bw = 150.f;
	ImGui::AlignFirstTextHeightToWidgets();
	std::string m = message;
	float room = right - 4 * bw - 40.f - ImGui::GetCursorPosX();
	if (ImGui::CalcTextSize(m.c_str()).x > room) {
		while (!m.empty() && ImGui::CalcTextSize((m + "...").c_str()).x > room)
			m.pop_back();
		m += "...";
	}
	if (messageWarn)
		ImGui::TextColored(v4(warnColor()), "%s", m.c_str());
	else
		ImGui::TextDisabled("%s", m.c_str());
	if (ImGui::IsItemHovered() && m != message)
		ImGui::SetTooltip("%s", message.c_str());
	ImGui::SameLine(right - 4 * bw - 3 * ImGui::GetStyle().ItemSpacing.x);
	if (uiButton("Undo Commit", ImVec2(bw, 0), committed && committed->canUndo() && !staging))
		undoCommit();
	ImGui::SameLine();
	if (uiButton("Redo Commit", ImVec2(bw, 0), committed && committed->canRedo() && !staging))
		redoCommit();
	ImGui::SameLine();
	if (uiButton("Discard", ImVec2(bw, 0), staging && !running()))
		discard();
	ImGui::SameLine();
	if (uiButton("Commit to Card", ImVec2(bw, 0), staging && !running(), true)) {
		replacing = countReplacing();
		if (replacing > 0)
			confirmCommit = true;
		else
			commit();
	}
}

std::string libraryFolder() {
	if (getenv("OSIRIS_PROFILE_LIBRARY"))
		return getenv("OSIRIS_PROFILE_LIBRARY");
	char *pref = SDL_GetPrefPath("Twisted Genetics", "OsirisEdit");
	std::string f = pref ? std::string(pref) + "WavPak Profiles" : std::string("WavPak Profiles");
	SDL_free(pref);
	return f;
}

/** A file path from the system dialog (or the automated run) */
std::string askPath(osdialog_file_action action, const char *defaultName) {
	if (!scriptDialogPath.empty())
		return scriptDialogPath;
	char *p = osdialog_file(action, NULL, defaultName, NULL);
	std::string r = p ? p : "";
	free(p);
	return r;
}

void libSay(const std::string &m, bool warn = false) {
	libMessage = m;
	libMessageWarn = warn;
}

/** Runs a library action; if it was refused because something already exists, asks before overwriting */
void libDo(const std::string &what, std::function<bool(bool, std::string *)> action, const std::string &done) {
	std::string e;
	libRetry = nullptr;
	if (action(false, &e)) {
		libSay(done);
		return;
	}
	if (e.compare(0, 6, "exists") == 0) {
		libRetryWhat = what;
		libRetry = [action](std::string *err) { return action(true, err); };
		std::string m = e.substr(8);
		if (!m.empty())
			m[0] = (char)toupper((unsigned char)m[0]);
		libSay(m + ". Overwrite it?", true);
		libRetryDone = done;
		return;
	}
	libSay(e, true);
}

void libraryDialog() {
	if (openLibrary) {
		ImGui::OpenPopup("WavPak Profile Library");
		openLibrary = false;
		libMessage.clear();
		libRetry = nullptr;
		libConfirmDelete = false;
	}
	ImGui::SetNextWindowContentWidth(560);
	ui::LimitModalHeight();
	if (!ImGui::BeginPopupModal("WavPak Profile Library", NULL, ImGuiWindowFlags_AlwaysAutoResize))
		return;
	ui::CenterModal();
	pak::ProfileLibrary lib(libraryFolder());
	pak::ProfileLibrary::Kind kind = libKind ? pak::ProfileLibrary::PACK : pak::ProfileLibrary::BANK;
	static const char *kinds[2] = {"Bank profiles", "Pack presets"};
	if (seg("libkind", kinds, 2, &libKind)) {
		libSel = -1;
		libConfirmDelete = false;
	}
	wrapped(theme.textDim, "Kept in %s, for every project. Projects also keep their own custom profiles.", lib.folder().c_str());
	std::vector<pak::ProfileLibrary::Entry> entries = lib.list(kind);
	if (libSel >= (int)entries.size())
		libSel = -1;
	ImGui::BeginChild("libList", ImVec2(0, 170), true);
	if (entries.empty())
		ImGui::TextDisabled(libKind ? "No pack presets yet" : "No bank profiles yet");
	for (size_t i = 0; i < entries.size(); i++) {
		ImGui::PushID((int)i);
		if (ImGui::Selectable(entries[i].name.c_str(), libSel == (int)i)) {
			libSel = (int)i;
			snprintf(libRename, sizeof(libRename), "%s", entries[i].name.c_str());
			libConfirmDelete = false;
		}
		ImGui::PopID();
	}
	ImGui::EndChild();
	// The selected entry
	bool sel = libSel >= 0;
	std::string selName = sel ? entries[libSel].name : "";
	char loadLabel[48];
	snprintf(loadLabel, sizeof(loadLabel), libKind ? "Load Pack Preset" : "Load into Bank %c", 'A' + bankTab);
	if (uiButton(loadLabel, ImVec2(0, 0), sel, true)) {
		std::string e;
		if (libKind) {
			pak::PackProfile p;
			if (lib.loadPack(selName, &p, &e)) {
				for (int b = 0; b < BANKS; b++)
					p.banks[b].sourceId = session.profile.banks[b].sourceId; // sources stay the project's
				session.profile = p;
				used = true;
				libSay("Loaded pack preset \"" + selName + "\" (seed and all four banks; your sources kept)");
			}
			else
				libSay(e, true);
		}
		else {
			pak::BankProfile b;
			if (lib.loadBank(selName, &b, &e)) {
				b.sourceId = session.profile.banks[bankTab].sourceId;
				b.enabled = session.profile.banks[bankTab].enabled;
				session.profile.banks[bankTab] = b;
				used = true;
				libSay("Bank " + std::string(1, (char)('A' + bankTab)) + " now uses \"" + selName + "\" (its source kept)");
			}
			else
				libSay(e, true);
		}
	}
	ImGui::SameLine();
	if (uiButton("Export...", ImVec2(0, 0), sel)) {
		std::string path = askPath(OSDIALOG_SAVE, (selName + (libKind ? ".wavpak-pack" : ".wavpak-bank")).c_str());
		if (!path.empty())
			libDo("export", [=](bool over, std::string *e) { return lib.exportTo(kind, selName, path, over, e); },
				"Exported \"" + selName + "\" to " + path);
	}
	ImGui::SameLine();
	if (uiButton(libConfirmDelete ? "Confirm Delete" : "Delete", ImVec2(0, 0), sel)) {
		if (!libConfirmDelete)
			libConfirmDelete = true;
		else {
			std::string e;
			if (lib.remove(kind, selName, &e))
				libSay("Deleted \"" + selName + "\" from the library");
			else
				libSay(e, true);
			libConfirmDelete = false;
			libSel = -1;
		}
	}
	ImGui::PushItemWidth(260);
	ImGui::InputText("##libRename", libRename, sizeof(libRename));
	ImGui::PopItemWidth();
	ImGui::SameLine();
	if (uiButton("Rename", ImVec2(0, 0), sel && libRename[0] && selName != libRename)) {
		std::string to = libRename;
		libDo("rename", [=](bool over, std::string *e) { return lib.rename(kind, selName, to, over, e); },
			"Renamed \"" + selName + "\" to \"" + to + "\"");
	}
	ImGui::Separator();
	// Save the current bank or pack
	ImGui::PushItemWidth(260);
	ImGui::InputText("##libName", libName, sizeof(libName));
	ImGui::PopItemWidth();
	ImGui::SameLine();
	char saveLabel[48];
	snprintf(saveLabel, sizeof(saveLabel), libKind ? "Save Pack as Preset" : "Save Bank %c to Library", 'A' + bankTab);
	if (uiButton(saveLabel, ImVec2(0, 0), libName[0] != 0)) {
		std::string name = libName;
		if (libKind) {
			pak::PackProfile p = session.profile;
			libDo("save", [=](bool over, std::string *e) { return lib.savePack(name, p, over, e); },
				"Saved pack preset \"" + name + "\"");
		}
		else {
			pak::BankProfile b = session.profile.banks[bankTab];
			libDo("save", [=](bool over, std::string *e) { return lib.saveBank(name, b, over, e); },
				"Saved bank profile \"" + name + "\"");
		}
	}
	ImGui::SameLine();
	if (uiButton("Import...")) {
		std::string path = askPath(OSDIALOG_OPEN, NULL);
		if (!path.empty())
			libDo("import", [=](bool over, std::string *e) {
				pak::ProfileLibrary::Kind k;
				std::string n;
				return lib.importFrom(path, over, &k, &n, e);
			}, "Imported " + path);
	}
	// Overwrite confirmation
	if (!libMessage.empty())
		wrapped(libMessageWarn ? warnColor() : theme.accent, "%s", libMessage.c_str());
	if (libRetry) {
		if (uiButton("Overwrite", ImVec2(0, 0), true, true)) {
			std::string e;
			if (libRetry(&e))
				libSay(libRetryDone + " (overwritten)");
			else
				libSay(e, true);
			libRetry = nullptr;
		}
		ImGui::SameLine();
		if (uiButton("Don't Overwrite")) {
			libRetry = nullptr;
			libSay("Nothing was changed");
		}
	}
	ImGui::Dummy(ImVec2(0, 4));
	if (uiButton("Close##library", ImVec2(120, 0)))
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

void confirmDialog() {
	if (confirmCommit) {
		ImGui::OpenPopup("Replace tables on the card?");
		confirmCommit = false;
	}
	ImGui::SetNextWindowContentWidth(460);
	if (!ImGui::BeginPopupModal("Replace tables on the card?", NULL, ImGuiWindowFlags_AlwaysAutoResize))
		return;
	ui::CenterModal();
	ImGui::TextWrapped("%d %s on the card will be replaced by generated ones.", replacing,
		replacing == 1 ? "table that is already" : "tables that are already");
	ImGui::TextDisabled("Locked slots are never replaced. Undo Commit puts everything back.");
	if (uiButton("Replace and Commit", ImVec2(0, 0), true, true)) {
		commit();
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	if (uiButton("Keep Reviewing", ImVec2(0, 0)))
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------

void wavpakOpenDialog() {
	openRequested = true;
	if (session.profile.masterSeed == 0) {
		session.profile = pak::jungleDnbVol1();
		// The interface font has no em dash
		size_t dash = session.profile.name.find("\xE2\x80\x94");
		if (dash != std::string::npos)
			session.profile.name.replace(dash, 3, "-");
		pak::CardImage live = liveImage();
		int filled = 0;
		for (int b = 0; b < BANKS; b++)
			for (int s = 0; s < SLOTS; s++)
				filled += live.slots[b][s].filled;
		// Existing content is protected by default: only empty slots are filled until the user chooses otherwise
		session.fill = filled ? pak::Request::EMPTY_ONLY : pak::Request::REPLACE;
	}
}

bool wavpakDialogOpen() {
	return isOpen;
}

std::string wavpakSessionText() {
	return used ? pak::saveSession(session) : std::string();
}

bool wavpakLoadSession(const std::string &text, std::string *error) {
	pak::Session s;
	if (!pak::loadSession(text, &s, error))
		return false;
	session = s;
	used = true;
	selSource = 0;
	previewKey = 0;
	if (s.savedAlgorithm != pak::algorithmVersion() && error)
		*error = "made with WavPak algorithm version " + std::to_string(s.savedAlgorithm) + "; regenerating may differ";
	return true;
}

std::string wavpakIntelligenceText() {
	return intel::sessionText();
}

bool wavpakLoadIntelligence(const std::string &text, std::string *error) {
	return intel::loadSession(text, error);
}

snap::Library *wavpakLibraryForIntelligence() {
	return &session.library;
}

void wavpakSetMode(int mode) {
	dialogMode = mode ? 1 : 0;
}

bool wavpakIntelligenceGenerate() {
	intel::Host h = intelligenceHost();
	return intel::scriptGenerate(h);
}

void wavpakIntelligenceAnalyseStaged(int bank) {
	intel::Host h = intelligenceHost();
	intel::scriptAnalyseStaged(h, bank);
}

bool wavpakIntelligenceSort(int mode, bool allowCoherent) {
	intel::Host h = intelligenceHost();
	return intel::scriptSort(h, mode, allowCoherent);
}

pak::CardImage wavpakStagedImage() {
	return staging ? staged : liveImage();
}

void wavpakSetFrameBudget(double ms) {
	frameBudgetMs = ms;
}

bool wavpakRunning() {
	return running();
}

bool wavpakStaging() {
	return staging;
}

int wavpakUnresolvedCount() {
	return (int)unresolved().size();
}

void wavpakSelect(int bank, int slot) {
	selB = bank;
	selS = slot;
	bankTab = bank;
	hearing = HEAR_GENERATED;
}

void wavpakFirstUnresolved() {
	std::vector<std::pair<int, int>> u = unresolved();
	if (!u.empty())
		wavpakSelect(u[0].first, u[0].second);
}

void wavpakOpenSections() {
	for (bool &f : forceOpen)
		f = true;
}

void wavpakScrollToSection(int section) {
	scrollTarget = section;
}

void wavpakLibraryScript(const char *name, const char *rename, const char *dialogPath, int kind) {
	if (name)
		snprintf(libName, sizeof(libName), "%s", name);
	if (rename)
		snprintf(libRename, sizeof(libRename), "%s", rename);
	if (dialogPath)
		scriptDialogPath = dialogPath;
	if (kind >= 0)
		libKind = kind;
}

void wavpakLibrarySelect(const char *name) {
	pak::ProfileLibrary lib(libraryFolder());
	std::vector<pak::ProfileLibrary::Entry> e = lib.list(libKind ? pak::ProfileLibrary::PACK : pak::ProfileLibrary::BANK);
	libSel = -1;
	for (size_t i = 0; i < e.size(); i++)
		if (e[i].name == name)
			libSel = (int)i;
	libConfirmDelete = false;
}

std::string wavpakLibraryMessage() {
	return libMessage;
}

std::string wavpakLibraryFolder() {
	return libraryFolder();
}

std::vector<float> wavpakAuditionTable() {
	return auditioned;
}

void wavpakSetBankTab(int bank) {
	bankTab = bank;
}

void wavpakRenderDialog() {
	if (openRequested) {
		ImGui::OpenPopup("Generate WavPak");
		openRequested = false;
	}
	ImVec2 d = ImGui::GetIO().DisplaySize;
	ImVec2 size = ImVec2(std::max(1000.f, d.x - 24.f), std::max(640.f, d.y - 24.f));
	ImGui::SetNextWindowSize(size);
	ImGui::SetNextWindowPos((d - size) * 0.5f);
	if (!ImGui::BeginPopupModal("Generate WavPak", NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
		if (isOpen) {
			isOpen = false;
			audioRequestBank(&currentBank);
			morphZSpeed = 0.f;
		}
		return;
	}
	isOpen = true;
	if (dialogMode == 1) {
		Bank *src = intel::previewSource();
		audioRequestBank(src ? src : &silentBank);
	}
	else
		audioRequestBank(previewBankPtr());
	playModeXY = false;
	if (engine) {
		engine->runFor(frameBudgetMs);
		if (engine->finished())
			finishRun();
	}

	headerRow();
	ImGui::Separator();
	float spacing = ImGui::GetStyle().ItemSpacing.y;
	float barH = ImGui::GetItemsLineHeightWithSpacing() * 2.f + 6.f;
	float bodyH = ImGui::GetContentRegionAvail().y - barH - spacing;
	float W = ImGui::GetContentRegionAvailWidth();
	float leftW = clampf(W * 0.21f, 220.f, 330.f);
	float rightW = clampf(W * 0.38f, 350.f, 640.f);
	float midW = W - leftW - rightW - 2 * ImGui::GetStyle().ItemSpacing.x;

	ImGui::BeginChild("left", ImVec2(leftW, bodyH), false);
	sourcesPanel(bodyH);
	ImGui::EndChild();
	ImGui::SameLine();
	if (dialogMode == 1) {
		intel::Host h = intelligenceHost();
		ImGui::BeginChild("middle", ImVec2(midW, bodyH), false);
		intel::designerPanel(h, bodyH);
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("right", ImVec2(rightW, bodyH), false);
		intel::mapPanel(h, bodyH);
		ImGui::EndChild();
	}
	else {
	ImGui::BeginChild("middle", ImVec2(midW, bodyH), false);
	bankPanel(bodyH);
	ImGui::EndChild();
	ImGui::SameLine();
	ImGui::BeginChild("right", ImVec2(rightW, bodyH), false);
	float auditionH = std::min(270.f, bodyH * 0.37f);
	reviewPanel(bodyH - auditionH - spacing);
	ImGui::BeginChild("audition", ImVec2(0, auditionH), true);
	auditionPanel();
	ImGui::EndChild();
	ImGui::EndChild();
	}

	actionBar();
	confirmDialog();
	libraryDialog();
	ImGui::EndPopup();
}
