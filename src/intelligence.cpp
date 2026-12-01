// OSIRIS INTELLIGENCE mode of the Generate WavPak window (Phase 2, P2-1). See intelligence.hpp and landscape.hpp.
// Every control writes a field of xy::Profile, xy::AxisMapping or the preview state: no decorative controls.

#include "intelligence.hpp"

#include "OsirisEdit.hpp"
#include "banksort.hpp"
#include "seeds.hpp"
#include "theme.hpp"
#include "uiscript.hpp"

#include "osdialog/osdialog.h"

#include "imgui.h"
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <sstream>

snap::Library *wavpakLibraryForIntelligence(); // wavpakdialog.cpp: the window's captured sources

namespace intel {
namespace {

using xy::N;

// ---------------------------------------------------------------------------------------------------------------------
// State

xy::Profile prof = xy::preset("Analogue Morph");
uint64_t seed = 0x5EED000000000001ull;
int targetBank = 0;
xy::AxisMapping axisMap;
bool sessionUsed = false;

xy::Landscape land;
bool haveLand = false;
xy::Analysis an;
bool haveAnalysis = false;
std::string analysisLabel; // what the map shows: "Generated landscape" or "Staged bank B"
std::vector<float> mapSamples; // what the map and the preview show (CELLS x WAVE)
xy::AxisConfig mapX, mapY;     // the topologies the analysis used
// Before/after: the comparison result (P2-1a: the Original transition mode; P2-2: the bank before sorting)
xy::Analysis cmpAn;
bool haveCmp = false;
std::vector<float> cmpSamples;
std::string cmpLabel;
int view = 0; // 0 current, 1 comparison
xy::Landscape origLand;
// P2-2 sorting
int sortMode = bsort::SMOOTH_XY;
bool sortDescending = false, sortAllowCoherent = false, sortProtectAnchors = true;
bsort::Priorities sortPri;
std::string sortNotes;
std::vector<std::string> sortRecords; // "bank order..." lines kept in the session
xy::Diagnostics diag;
// P2-5: the path the CV simulation has taken (map coordinates), for the trail
std::vector<ImVec2> trail;
// P2-6: Sweet Spot Finder selection
std::vector<int> selCells;
bool showRegions = false;
float regionPercentile = 0.25f;
bool rightDragging = false;
int dragX0 = 0, dragY0 = 0;

struct Record {
	std::string profileText;
	uint64_t seed = 0, hash = 0;
	xy::AxisMapping mapping;
};
std::map<int, Record> committed, previousCommitted, pendingRecords;

// Preview
Bank *previewBank = nullptr;
std::vector<float> stagedPreview; // what previewBank holds
int hearSource = 0;               // 0 output, 1 nearest anchor
int mapKind = xy::Analysis::MAP_BRIGHTNESS;
bool showEdges = true;
float posX = 0.f, posY = 0.f;

struct Mod {
	int shape = 0; // 0 off, 1 sine, 2 triangle, 3 saw, 4 sample & hold, 5 random walk, 6 envelope
	float rate = 0.25f, depth = 0.5f, offset = 0.5f;
	double phase = 0.0, held = 0.5, walk = 0.5;
	uint64_t counter = 0;
} mods[2];
bool circular = false;
float circleRate = 0.2f, circleRadius = 0.35f, circleX = 0.5f, circleY = 0.5f;
double circlePhase = 0.0;

// Designer editing
int presetSel = 0;
int anchorSnapshot = 0; // library id
int anchorPlacement = 0;
int anchorX = 0, anchorY = 0, anchorWave = 0;
char ladderBuf[64] = "1 2 3 4 5 6 8";
char seedBuf[20] = "";
uint64_t seedShown = 0;

bool openAll = false; // automated run: open every section

bool header(const char *label) {
	if (openAll)
		ImGui::SetNextTreeNodeOpen(true);
	return ImGui::CollapsingHeader(label);
}

ImVec4 v4(ImU32 c) {
	return ImGui::ColorConvertU32ToFloat4(c);
}
ImU32 warnColor() {
	return theme.modern ? IM_COL32(0xf5, 0xb5, 0x4a, 0xff) : IM_COL32(0xc0, 0x60, 0x00, 0xff);
}
ImU32 errorColor() {
	return theme.modern ? IM_COL32(0xff, 0x6b, 0x6b, 0xff) : IM_COL32(0xb0, 0x10, 0x10, 0xff);
}

float buttonWidth(const char *label) {
	return ImGui::CalcTextSize(label, NULL, true).x + ImGui::GetStyle().FramePadding.x * 2.f;
}

void flow(float width, float spacing = -1.f) {
	ImGui::SameLine(0, spacing);
	if (ImGui::GetCursorPosX() + width > ImGui::GetWindowContentRegionMax().x)
		ImGui::NewLine();
}

/** Segmented buttons, scriptable as "<id>:<label>" (as the Phase 1 window's) */
bool seg(const char *id, const char *const *labels, int count, int *selected) {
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
			if (ImGui::GetCursorPosX() + w > right)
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

bool paramCombo(const char *id, int *p) {
	const char *names[xy::PARAM_COUNT];
	for (int i = 0; i < xy::PARAM_COUNT; i++)
		names[i] = xy::paramInfo((xy::Param)i).name;
	return ImGui::Combo(id, p, names, xy::PARAM_COUNT);
}

void wrappedText(ImU32 col, const std::string &t) {
	ImGui::PushStyleColor(ImGuiCol_Text, v4(col));
	ImGui::PushTextWrapPos(0.f);
	ImGui::TextUnformatted(t.c_str());
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor();
}

// ---------------------------------------------------------------------------------------------------------------------
// Analysis and preview

void setMapSource(const std::vector<float> &samples, const xy::AxisConfig &x, const xy::AxisConfig &y,
	const std::string &label, const std::vector<bool> *anchors = nullptr) {
	mapSamples = samples;
	mapX = x;
	mapY = y;
	xy::analyse(mapSamples, mapX, mapY, &an, anchors);
	diag = xy::diagnose(mapSamples, mapX, mapY, axisMap, an);
	haveAnalysis = true;
	analysisLabel = label;
	stagedPreview.clear(); // restage the preview
}

/** The nearest anchor to a position (or -1) */
int nearestAnchor(float x, float y) {
	int best = -1;
	float bd = 1e30f;
	for (size_t a = 0; a < prof.anchors.size(); a++) {
		float dx = prof.anchors[a].x - x, dy = prof.anchors[a].y - y;
		float d = dx * dx + dy * dy;
		if (d < bd) {
			bd = d;
			best = (int)a;
		}
	}
	return best;
}

void updatePreview() {
	if (mapSamples.empty()) {
		previewBank = nullptr;
		return;
	}
	std::vector<float> want;
	int na = hearSource == 1 ? nearestAnchor(landscapeX, landscapeY) : -1;
	if (na >= 0) {
		want.resize((size_t)xy::CELLS * xy::WAVE);
		for (int c = 0; c < xy::CELLS; c++)
			std::copy(prof.anchors[na].wave.begin(), prof.anchors[na].wave.end(), want.begin() + (size_t)c * xy::WAVE);
	}
	else
		want = view == 1 && haveCmp ? cmpSamples : mapSamples;
	if (want != stagedPreview || !previewBank) {
		stagedPreview = want;
		previewBank = audioStageLandscape(stagedPreview.data());
	}
}

double unitRandom(uint64_t &counter, uint64_t salt) {
	return (double)(seeds::mix(seeds::absorb(salt, counter++)) >> 11) * (1.0 / 9007199254740992.0);
}

/** The CV simulation: moves landscapeX / landscapeY at UI rate (the audio thread smooths the position) */
void runModulation(float dt) {
	bool any = circular || mods[0].shape || mods[1].shape;
	if (!any)
		return;
	float pos[2] = {posX / (N - 1), posY / (N - 1)};
	if (circular) {
		circlePhase = fmod(circlePhase + circleRate * dt, 1.0);
		pos[0] = circleX + circleRadius * (float)cos(2.0 * M_PI * circlePhase);
		pos[1] = circleY + circleRadius * (float)sin(2.0 * M_PI * circlePhase);
	}
	else
		for (int a = 0; a < 2; a++) {
			Mod &m = mods[a];
			if (!m.shape)
				continue;
			double prev = m.phase;
			m.phase = fmod(m.phase + m.rate * dt, 1.0);
			bool wrapped = m.phase < prev;
			double v = 0.0; // -1..1
			switch (m.shape) {
				case 1: v = sin(2.0 * M_PI * m.phase); break;
				case 2: v = 1.0 - 4.0 * fabs(m.phase - 0.5); break;
				case 3: v = 2.0 * m.phase - 1.0; break;
				case 4:
					if (wrapped)
						m.held = unitRandom(m.counter, 0x5348ull + a);
					v = 2.0 * m.held - 1.0;
					break;
				case 5: {
					double step = (unitRandom(m.counter, 0x5257ull + a) - 0.5) * 2.0 * m.rate * dt * 4.0;
					m.walk += step;
					if (m.walk > 1.0)
						m.walk = 2.0 - m.walk;
					if (m.walk < 0.0)
						m.walk = -m.walk;
					v = 2.0 * m.walk - 1.0;
					break;
				}
				case 6: { // attack 10 % of the period, exponential decay over the rest
					double t = m.phase;
					v = t < 0.1 ? t / 0.1 : exp(-(t - 0.1) * 5.0);
					v = 2.0 * v - 1.0;
					break;
				}
			}
			pos[a] = m.offset + 0.5f * m.depth * (float)v;
		}
	landscapeX = std::max(0.f, std::min(1.f, pos[0])) * (N - 1);
	landscapeY = std::max(0.f, std::min(1.f, pos[1])) * (N - 1);
	posX = landscapeX; // the X and Y sliders follow the simulated CV
	posY = landscapeY;
	trail.push_back(ImVec2(landscapeX, landscapeY));
	if (trail.size() > 150)
		trail.erase(trail.begin());
}

// ---------------------------------------------------------------------------------------------------------------------
// Generation

std::string dialogPathOverride;

std::string askProfilePath(osdialog_file_action action) {
	if (!dialogPathOverride.empty())
		return dialogPathOverride;
	char *p = osdialog_file(action, NULL, action == OSDIALOG_SAVE ? "landscape.xyprofile" : NULL, NULL);
	std::string r = p ? p : "";
	free(p);
	return r;
}

bool parseLadder(const char *text, std::vector<int> *out) {
	std::istringstream in(text);
	std::vector<int> v;
	int m;
	while (in >> m)
		v.push_back(m);
	if (v.empty() || !in.eof())
		return false;
	*out = v;
	return true;
}

bool generateInto(Host &h) {
	if (h.busy) {
		h.say("Wait for the running generation to finish", true);
		return false;
	}
	std::vector<std::string> problems;
	xy::Landscape l;
	if (!xy::generate(prof, seed, &l, &problems)) {
		std::string m = problems.empty() ? std::string("?") : problems[0];
		if (problems.size() > 1)
			m += " (and " + std::to_string(problems.size() - 1) + " more)";
		h.say("Can't generate the landscape: " + m, true);
		return false;
	}
	land = l;
	haveLand = true;
	sessionUsed = true;
	std::vector<bool> mask = xy::anchorMask(land);
	setMapSource(land.samples, prof.x, prof.y, "Generated landscape", &mask);
	// P2-1a: the same landscape without source transitions, for before/after maps and A/B audition
	haveCmp = false;
	if (!prof.anchors.empty() && prof.transition.mode != xy::T_ORIGINAL) {
		xy::Profile o = prof;
		o.transition.mode = xy::T_ORIGINAL;
		if (xy::generate(o, seed, &origLand, nullptr)) {
			std::vector<bool> om = xy::anchorMask(origLand);
			xy::analyse(origLand.samples, o.x, o.y, &cmpAn, &om);
			cmpSamples = origLand.samples;
			cmpLabel = "Original (no source transitions)";
			haveCmp = true;
		}
	}
	h.beginStaging();
	xy::StageOptions o;
	o.bank = targetBank;
	for (int s = 0; s < N; s++)
		o.locked[s] = h.locked && h.locked[targetBank][s];
	if (h.staged->pack[targetBank].empty())
		o.pack = prof.name;
	int n = xy::stage(land, prof, axisMap, o, h.staged);
	for (int s = 0; s < N; s++)
		if (!o.locked[s])
			h.wrote(targetBank, s);
	Record r;
	r.profileText = xy::saveProfile(prof);
	r.seed = seed;
	r.hash = land.hash();
	r.mapping = axisMap;
	pendingRecords[targetBank] = r;
	char t[600];
	snprintf(t, sizeof t, "Landscape staged in bank %c: %d tables (%d locked kept); abrupt transitions: %d within the "
		"landscape, %d out of the anchors%s; coherence %.3f. Review, then Commit to Card.", 'A' + targetBank, n, N - n,
		an.abruptCount, an.nearAnchorAbruptCount,
		haveCmp ? (" (Original: " + std::to_string(cmpAn.nearAnchorAbruptCount) + ")").c_str() : "", an.coherence);
	if (an.nearAnchorAbruptCount > 0)
		snprintf(t + strlen(t), sizeof t - strlen(t), " The anchors' neighbouring waves differ a lot, so the landscape "
			"can't follow them closely in every direction.");
	h.say(t, an.abruptCount > 0 || an.nearAnchorAbruptCount > 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Designer panel

void axisEditor(const char *name, xy::AxisConfig &a) {
	ImGui::PushID(name);
	ui::SectionHeading((std::string(name) + " AXIS").c_str());
	static const char *topo[xy::TOPOLOGY_COUNT] = {"Open", "Circular", "Mirrored", "Stepped"};
	int t = a.topology;
	if (seg((std::string("topology-") + name).c_str(), topo, xy::TOPOLOGY_COUNT, &t))
		a.topology = (xy::Topology)t;
	if (a.topology == xy::STEPPED)
		intSlider("##steps", "Plateaus", &a.steps, 2, 32);
	int remove = -1;
	for (size_t i = 0; i < a.assignments.size(); i++) {
		xy::Assignment &x = a.assignments[i];
		const xy::ParamInfo &pi = xy::paramInfo(x.param);
		ImGui::PushID((int)i);
		ImGui::Separator();
		int p = x.param;
		ImGui::PushItemWidth(std::max(140.f, ImGui::GetContentRegionAvailWidth() - buttonWidth("Remove") - 12.f));
		if (paramCombo("##param", &p)) {
			x.param = (xy::Param)p;
			const xy::ParamInfo &n = xy::paramInfo(x.param);
			x.lo = n.min;
			x.hi = n.max;
		}
		ImGui::PopItemWidth();
		ImGui::SameLine();
		if (uiButton("Remove"))
			remove = (int)i;
		float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
		char fmt[32];
		snprintf(fmt, sizeof fmt, "%%.2f%s%s", *pi.unit ? " " : "", pi.unit);
		ImGui::PushItemWidth(half);
		slider("##lo", "Start", &x.lo, pi.min, pi.max, fmt);
		ImGui::SameLine();
		slider("##hi", "End", &x.hi, pi.min, pi.max, fmt);
		slider("##range", "Range", &x.range, 0.f, 1.f, "%.2f");
		ImGui::SameLine();
		slider("##offset", "Offset", &x.offset, 0.f, 1.f, "%.2f");
		ImGui::PopItemWidth();
		static const char *curves[xy::CURVE_COUNT] = {"Linear", "Exp", "Log", "S", "Steps"};
		int c = x.curve;
		if (seg("curve", curves, xy::CURVE_COUNT, &c))
			x.curve = (xy::Curve)c;
		ImGui::SameLine(0, 12);
		ImGui::Checkbox("Reverse", &x.reversed);
		if (x.curve == xy::EXPONENTIAL || x.curve == xy::LOGARITHMIC || x.curve == xy::S_CURVE)
			slider("##shape", "Curve shape", &x.shape, 0.1f, 10.f, "%.1f");
		else if (x.curve == xy::CURVE_STEPS)
			intSlider("##csteps", "Steps", &x.steps, 2, 32);
		ImGui::PopID();
	}
	if (remove >= 0)
		a.assignments.erase(a.assignments.begin() + remove);
	if (uiButton((std::string("Add Parameter to ") + name).c_str())) {
		xy::Assignment x;
		x.param = xy::BRIGHTNESS;
		a.assignments.push_back(x);
	}
	ImGui::PopID();
}

void anchorsEditor(Host &h) {
	ui::SectionHeading("PROTECTED ANCHORS (PULL FROM EDITOR)");
	wrappedText(theme.textDim, "Anchors are waves from your captured sources placed on the grid. They are written bit for "
		"bit; the landscape is interpolated between them and processed less and less towards each one.");
	std::vector<int> ids = h.library ? h.library->ids() : std::vector<int>();
	if (ids.empty())
		wrappedText(warnColor(), "No captured sources yet: use Pull from Editor in the Sources panel.");
	else {
		if (std::find(ids.begin(), ids.end(), anchorSnapshot) == ids.end())
			anchorSnapshot = ids[0];
		std::vector<std::string> names;
		int sel = 0;
		for (size_t i = 0; i < ids.size(); i++) {
			const snap::Snapshot *s = h.library->get(ids[i]);
			names.push_back(s ? s->name + " (" + std::to_string(s->count()) + " waves)" : "?");
			if (ids[i] == anchorSnapshot)
				sel = (int)i;
		}
		std::vector<const char *> cn;
		for (const std::string &n : names)
			cn.push_back(n.c_str());
		ImGui::PushItemWidth(-1);
		if (ImGui::Combo("##anchorSource", &sel, cn.data(), (int)cn.size()))
			anchorSnapshot = ids[sel];
		ImGui::PopItemWidth();
		static const char *place[3] = {"One wave", "Along a row", "Along a column"};
		seg("placement", place, 3, &anchorPlacement);
		float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
		ImGui::PushItemWidth(half);
		if (anchorPlacement != 2)
			intSlider("##ay", "Y (row)", &anchorY, 0, N - 1);
		if (anchorPlacement == 0)
			ImGui::SameLine();
		if (anchorPlacement != 1)
			intSlider("##ax", "X (column)", &anchorX, 0, N - 1);
		ImGui::PopItemWidth();
		const snap::Snapshot *s = h.library->get(anchorSnapshot);
		if (anchorPlacement == 0 && s && s->count() > 1)
			intSlider("##aw", "Wave of the source", &anchorWave, 0, s->count() - 1);
		if (uiButton("Add Anchors"))
			scriptAnchors(anchorSnapshot, anchorPlacement, anchorX, anchorY, anchorWave);
	}
	static const char *interp[2] = {"Smooth", "Laplace"};
	int ip = prof.interpolation;
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Fill");
	ImGui::SameLine();
	if (seg("interpolation", interp, 2, &ip))
		prof.interpolation = (xy::Profile::Interpolation)ip;
	slider("##radius", "Processing radius", &prof.anchorRadius, 0.5f, 32.f, "%.1f cells");
	slider("##preserve", "Source preservation", &prof.base[xy::SOURCE_PRESERVE], 0.f, 1.f, "%.2f");
	if (!prof.anchors.empty()) {
		ImGui::Text("%d anchors", (int)prof.anchors.size());
		ImGui::SameLine();
		if (uiButton("Clear Anchors"))
			scriptClearAnchors();
		int remove = -1;
		for (size_t i = 0; i < prof.anchors.size() && i < 40; i++) {
			const xy::Anchor &a = prof.anchors[i];
			ImGui::PushID((int)i);
			ImGui::AlignFirstTextHeightToWidgets();
			ImGui::Text("X %d, Y %d: %s", a.x + 1, a.y + 1, a.name.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("x"))
				remove = (int)i;
			ImGui::PopID();
		}
		if (prof.anchors.size() > 40)
			ImGui::TextDisabled("... and %d more", (int)prof.anchors.size() - 40);
		if (remove >= 0)
			prof.anchors.erase(prof.anchors.begin() + remove);
	}
}

void characterEditor() {
	if (!header("Spectral character"))
		return;
	static const char *chars[xy::CHAR_COUNT] = {"Custom", "Deep", "Dark Analogue", "Warm", "Balanced", "Bright", "Aggressive",
		"Experimental"};
	int c = prof.characterProfile;
	if (seg("character", chars, xy::CHAR_COUNT, &c))
		xy::applyCharacter(&prof, (xy::CharacterProfile)c);
	const char *targets[xy::TM_COUNT];
	for (int t = 0; t < xy::TM_COUNT; t++)
		targets[t] = xy::targetName((xy::TargetMode)t);
	int tm = prof.target;
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Target Timbre Mode");
	ImGui::SameLine();
	ImGui::PushItemWidth(-1);
	if (ImGui::Combo("##target", &tm, targets, xy::TM_COUNT))
		xy::applyTarget(&prof, (xy::TargetMode)tm);
	ImGui::PopItemWidth();
	wrappedText(warnColor(), xy::targetNote(prof.target));
	intSlider("##bw", "Bandwidth (harmonics)", &prof.bandwidth, 1, xy::K);
	slider("##tilt", "Spectral tilt", &prof.base[xy::TILT], -12.f, 6.f, "%.1f dB/oct");
	slider("##roll", "Roll-off slope", &prof.base[xy::ROLLOFF], 0.f, 4.f, "%.2f");
	slider("##bright", "Roll-off corner (brightness)", &prof.base[xy::BRIGHTNESS], 0.f, 1.f, "%.2f");
	slider("##sat", "Saturation", &prof.base[xy::NONLINEAR], 0.f, 1.f, "%.2f");
	xy::Character &ch = prof.character;
	slider("##oe", "Odd / even balance", &ch.oddEven, -1.f, 1.f, "%.2f");
	slider("##sm", "Spectral smoothing", &ch.smoothing, 0.f, 4.f, "%.1f harmonics");
	ImGui::Checkbox("Keep spectral peaks", &ch.preservePeaks);
	slider("##ff", "Fundamental floor", &ch.fundamentalFloor, 0.f, 0.9f, "%.2f of the energy");
	slider("##rn", "Highest note (0: off)", &ch.registerNote, 0.f, 127.f, "MIDI %.0f");
	static const char *rates[2] = {"48 kHz (conservative)", "96 kHz (claimed, unmeasured)"};
	int rate = ch.registerRate > 72000.f ? 1 : 0;
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Rate");
	ImGui::SameLine();
	if (seg("rrate", rates, 2, &rate))
		ch.registerRate = rate ? 96000.f : 48000.f;
	slider("##evo", "Evolution scale", &prof.evolutionScale, 1.f, 4.f, "%.0f modes");
	static const char *levels[xy::LEVEL_COUNT] = {"Bank peak", "Wave peak"};
	int lv = prof.level;
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Level");
	ImGui::SameLine();
	if (seg("level", levels, xy::LEVEL_COUNT, &lv))
		prof.level = (xy::Level)lv;
	slider("##gslope", "Clip-guard gain slope (anchors)", &prof.gainSlopeDb, 0.f, 6.f, "%.1f dB/cell");
	wrappedText(theme.textDim, "Each control is independent and documented (ALGORITHMS.md section 16). No single number is "
		"a validated measure of harshness: the Crest and Odd/even maps, brightness and HF energy are descriptors.");
}

void ladderEditor() {
	if (!header("Harmonic Ladder"))
		return;
	static const char *layouts[xy::LADDER_LAYOUT_COUNT] = {"1-8", "Octaves", "Oct + fifths", "Series", "Custom"};
	static int layout = 0, seriesN = 8;
	if (seg("layout", layouts, xy::LADDER_LAYOUT_COUNT, &layout) && layout != xy::LL_CUSTOM) {
		prof.ladder = xy::ladderLayout((xy::LadderLayout)layout, seriesN);
		std::string t;
		for (int m : prof.ladder)
			t += (t.empty() ? "" : " ") + std::to_string(m);
		snprintf(ladderBuf, sizeof ladderBuf, "%s", t.c_str());
	}
	if (layout == xy::LL_SERIES && intSlider("##sn", "Series length", &seriesN, 2, 16))
		prof.ladder = xy::ladderLayout(xy::LL_SERIES, seriesN);
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Multipliers");
	ImGui::SameLine();
	ImGui::PushItemWidth(-1);
	if (ImGui::InputText("##ladder", ladderBuf, sizeof ladderBuf)) {
		std::vector<int> v;
		if (parseLadder(ladderBuf, &v))
			prof.ladder = v;
		layout = xy::LL_CUSTOM;
	}
	ImGui::PopItemWidth();
	static const char *blends[xy::LADDER_BLEND_COUNT] = {"Linear", "Equal power", "Energy"};
	int lb = prof.ladderBlend;
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Rung blend");
	ImGui::SameLine();
	if (seg("ladderblend", blends, xy::LADDER_BLEND_COUNT, &lb))
		prof.ladderBlend = (xy::LadderBlend)lb;
	for (int axis = 0; axis < 2; axis++)
		for (int plateaus = 1; plateaus >= 0; plateaus--) {
			char label[64];
			snprintf(label, sizeof label, "Harmonic Pitch on %c (%s)", axis ? 'Y' : 'X', plateaus ? "plateaus" : "continuous");
			if (axis || plateaus == 0)
				flow(buttonWidth(label));
			if (uiButton(label)) {
				xy::AxisConfig &a = axis ? prof.y : prof.x;
				for (size_t i = 0; i < a.assignments.size(); i++)
					if (a.assignments[i].param == xy::HARMONIC_PITCH) {
						a.assignments.erase(a.assignments.begin() + i);
						break;
					}
				xy::Assignment as;
				as.param = xy::HARMONIC_PITCH;
				as.lo = 0.f;
				as.hi = 1.f;
				as.curve = plateaus ? xy::CURVE_STEPS : xy::LINEAR;
				as.steps = std::max(2, (int)prof.ladder.size());
				a.assignments.push_back(as);
			}
		}
	wrappedText(theme.textDim, "Whole numbers only: a 256-sample wave repeats a whole number of times. Rungs share one "
		"phase map, so they don't cancel when blended; the fundamental floor never applies to rungs above x1.");
	for (const xy::RungInfo &r : xy::ladderReport(prof)) {
		char b[300];
		snprintf(b, sizeof b, "x%d: %d source harmonics; alias-free up to %.0f Hz (%s); sub square/sine/triangle %d:1 below "
			"its pitch, %s (derived, unmeasured)%s%s", r.multiple, r.sourceHarmonics, r.highestNoteHz,
			prof.character.registerRate > 72000.f ? "96 kHz" : "48 kHz", r.subRatio, r.interval.c_str(),
			r.warning.empty() ? "" : ". Warning: ", r.warning.c_str());
		wrappedText(r.warning.empty() ? theme.textDim : warnColor(), b);
	}
}

void transitionEditor() {
	ui::SectionHeading("SOURCE TRANSITION");
	xy::Transition &t = prof.transition;
	static const char *modes[xy::TRANSITION_MODE_COUNT] = {"Original", "Soft", "Medium", "Deep", "Adaptive", "Custom"};
	int m = t.mode;
	if (seg("transition", modes, xy::TRANSITION_MODE_COUNT, &m))
		t.mode = (xy::TransitionMode)m;
	if (t.mode != xy::T_ORIGINAL) {
		static const char *curves[xy::TRANSITION_CURVE_COUNT] = {"Raised cosine", "Smoothstep", "Linear", "Gaussian"};
		int c = t.curve;
		if (seg("tcurve", curves, xy::TRANSITION_CURVE_COUNT, &c))
			t.curve = (xy::TransitionCurve)c;
		float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
		if (t.mode == xy::T_CUSTOM) {
			ImGui::PushItemWidth(half);
			slider("##trx", "Influence X", &t.radiusX, 0.f, 16.f, "%.1f cells");
			ImGui::SameLine();
			slider("##try", "Influence Y", &t.radiusY, 0.f, 16.f, "%.1f cells");
			ImGui::PopItemWidth();
		}
		if (t.mode == xy::T_ADAPTIVE)
			slider("##tmax", "Adaptive: widest zone", &t.adaptiveMax, 1.f, 16.f, "%.1f cells");
		slider("##tam", "Source influence", &t.amount, 0.f, 1.f, "%.2f");
		ImGui::Checkbox("Preserve fundamental", &t.preserveFundamental);
		ImGui::SameLine();
		ImGui::Checkbox("Protect source gain", &t.protectGain);
	}
	wrappedText(theme.textDim, "How far each protected source passes its own spectrum on to the waves around it. The "
		"sources themselves are never changed; Original is P2-1's behaviour. The map's Compare switch shows (and plays) "
		"the result without transitions.");
	if (haveLand && !land.zoneY.empty() && t.mode != xy::T_ORIGINAL) {
		float zx = 0, zy = 0;
		for (size_t i = 0; i < land.zoneX.size(); i++) {
			zx = std::max(zx, land.zoneX[i]);
			zy = std::max(zy, land.zoneY[i]);
		}
		char b[160];
		snprintf(b, sizeof b, "Last run: widest zone X %.1f, Y %.1f cells; %d conflicting source pair(s)", zx, zy, land.conflicts);
		wrappedText(theme.textDim, b);
	}
}

void geneticEditor() {
	if (!header("Genetic mutation (Phase 1 engine)"))
		return;
	evo::Mutation &g = prof.genetic.settings;
	wrappedText(theme.textDim, "Spectral evolution (a parameter) only nudges levels and phases with smooth spatial noise. "
		"Genetic mutation runs the Phase 1 mutation engine down each column, with the same genes everywhere; its "
		"strength follows the Genetic mutation parameter across X (assign it to an axis or set its base value). "
		"Anchors are protected waves.");
	static const char *depths[3] = {"Subtle", "Moderate", "Aggressive"};
	static int depth = 1;
	if (seg("gdepth", depths, 3, &depth)) {
		evo::Mutation keep = g;
		g = depth == 0 ? evo::subtle() : depth == 1 ? evo::moderate() : evo::aggressive();
		g.waves = keep.waves;
		g.gain = keep.gain;
		g.preservation = keep.preservation;
		g.protectFundamental = keep.protectFundamental;
		g.protectedHarmonics = keep.protectedHarmonics;
	}
	float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	ImGui::PushItemWidth(half);
	slider("##ga", "Harmonic amplitude", &g.amplitude, 0.f, 1.f, "%.2f");
	ImGui::SameLine();
	slider("##gp", "Relative phase", &g.phase, 0.f, 1.f, "%.2f");
	slider("##ge", "Spectral envelope", &g.envelope, 0.f, 1.f, "%.2f");
	ImGui::SameLine();
	slider("##gt", "Spectral tilt", &g.tilt, 0.f, 1.f, "%.2f");
	slider("##gr", "Add / remove", &g.addRemove, 0.f, 1.f, "%.2f");
	ImGui::SameLine();
	slider("##gf", "Formants", &g.formant, 0.f, 1.f, "%.2f");
	slider("##gn", "Nonlinear", &g.nonlinear, 0.f, 1.f, "%.2f");
	ImGui::SameLine();
	slider("##gm", "Movement (along Y)", &g.movement, 0.f, 1.f, "%.2f");
	ImGui::PopItemWidth();
	slider("##gpres", "Source preservation", &g.preservation, 0.f, 1.f, "%.2f");
	ImGui::Checkbox("Protect the fundamental", &g.protectFundamental);
	slider("##gstr", "Strength (base value)", &prof.base[xy::GENETIC], 0.f, 1.f, "%.2f");
}

void hardwareEditor() {
	ui::SectionHeading("HARDWARE PROFILE");
	static const char *xs[2] = {"X selects the file", "X selects the wave"};
	int v = axisMap.xSelectsFile ? 0 : 1;
	if (seg("xselects", xs, 2, &v))
		axisMap.xSelectsFile = v == 0;
	ImGui::Checkbox("Reverse file order", &axisMap.reverseFile);
	ImGui::SameLine();
	ImGui::Checkbox("Reverse wave order", &axisMap.reverseWave);
	wrappedText(warnColor(), axisMap.verified ? "Mapping measured on the module." :
		"Unverified: which knob picks the file isn't documented. Keep this configurable until the measurement "
		"(docs/phase2/HARDWARE_MEASUREMENT.md, M1) is done.");
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------

void designerPanel(Host &h, float height) {
	ImGui::BeginChild("xydesigner", ImVec2(0, height), true);
	ImGui::TextColored(v4(theme.accent), "OSIRIS INTELLIGENCE  XY DESIGNER");
	wrappedText(theme.textDim, "A bank as one 32 x 32 landscape: every wave's sound follows the parameters you give the "
		"two axes. Software model; the module's own interpolation is not yet measured.");
	// Preset, bank, seed
	std::vector<std::string> names = xy::presetNames();
	std::vector<const char *> cn;
	for (const std::string &n : names)
		cn.push_back(n.c_str());
	ImGui::PushItemWidth(std::max(160.f, ImGui::GetContentRegionAvailWidth() - buttonWidth("Load Preset") - 12.f));
	ImGui::Combo("##preset", &presetSel, cn.data(), (int)cn.size());
	ImGui::PopItemWidth();
	ImGui::SameLine();
	if (uiButton("Load Preset")) {
		xy::Profile p = xy::preset(names[presetSel]);
		p.anchors = prof.anchors; // keep the anchors placed so far
		p.interpolation = prof.interpolation;
		p.anchorRadius = prof.anchorRadius;
		prof = p;
		sessionUsed = true;
	}
	if (uiButton("Load Profile File...")) {
		std::string path = askProfilePath(OSDIALOG_OPEN), err;
		if (!path.empty() && !loadProfileFile(path, &err) && h.say)
			h.say("Couldn't load the profile: " + err, true);
		else if (!path.empty() && h.say)
			h.say("Loaded profile " + prof.name, false);
	}
	flow(buttonWidth("Save Profile File..."));
	if (uiButton("Save Profile File...")) {
		std::string path = askProfilePath(OSDIALOG_SAVE);
		if (!path.empty() && h.say)
			h.say(saveProfileFile(path) ? "Saved the profile to " + path : "Couldn't save " + path, false);
	}
	static const char *banks[4] = {"Bank A", "Bank B", "Bank C", "Bank D"};
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Into");
	ImGui::SameLine();
	seg("xybank", banks, 4, &targetBank);
	if (seedShown != seed) {
		snprintf(seedBuf, sizeof seedBuf, "%s", seeds::toHex(seed).c_str());
		seedShown = seed;
	}
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Seed");
	ImGui::SameLine();
	ImGui::PushItemWidth(150);
	if (ImGui::InputText("##xyseed", seedBuf, sizeof seedBuf, ImGuiInputTextFlags_CharsHexadecimal |
		ImGuiInputTextFlags_CharsUppercase)) {
		uint64_t v;
		if (seeds::fromHex(seedBuf, &v)) {
			seed = v;
			seedShown = v;
		}
	}
	ImGui::PopItemWidth();
	flow(buttonWidth("New Seed"));
	if (uiButton("New Seed"))
		seed = seeds::fromEntropy();
	ImGui::Separator();
	axisEditor("X", prof.x);
	ImGui::Separator();
	axisEditor("Y", prof.y);
	ImGui::Separator();
	if (ImGui::CollapsingHeader("Base values (where no axis assigns)")) {
		for (int i = 0; i < xy::PARAM_COUNT; i++) {
			const xy::ParamInfo &pi = xy::paramInfo((xy::Param)i);
			char id[32], fmt[32];
			snprintf(id, sizeof id, "##base%d", i);
			snprintf(fmt, sizeof fmt, "%%.2f%s%s", *pi.unit ? " " : "", pi.unit);
			slider(id, pi.name, &prof.base[i], pi.min, pi.max, fmt);
		}
	}
	characterEditor();
	ladderEditor();
	ImGui::Separator();
	anchorsEditor(h);
	ImGui::Separator();
	transitionEditor();
	ImGui::Separator();
	geneticEditor();
	ImGui::Separator();
	hardwareEditor();
	std::vector<std::string> problems = xy::validate(prof);
	for (const std::string &p : problems)
		wrappedText(errorColor(), p);
	ImGui::EndChild();
}

void mapPanel(Host &h, float height) {
	ImGui::BeginChild("xymap", ImVec2(0, height), true);
	ImGui::TextColored(v4(theme.accent), "32 x 32 BANK MAP");
	ImGui::SameLine();
	ImGui::TextDisabled("%s", haveAnalysis ? (view == 1 && haveCmp ? cmpLabel.c_str() : analysisLabel.c_str()) :
		"nothing generated yet");
	const xy::Analysis &mA = view == 1 && haveCmp ? cmpAn : an;
	if (haveCmp) {
		static const char *views[2] = {"After (current)", "Before"};
		ImGui::AlignFirstTextHeightToWidgets();
		ImGui::TextDisabled("Compare");
		ImGui::SameLine();
		seg("view", views, 2, &view);
	}
	else
		view = 0;
	static const char *maps[xy::Analysis::MAP_COUNT] = {"Fundamental", "Brightness", "Complexity", "RMS",
		"Continuity", "HF energy", "Similarity", "Pitch", "Crest", "Odd/even"};
	seg("map", maps, xy::Analysis::MAP_COUNT, &mapKind);
	flow(ImGui::CalcTextSize("Abrupt edges").x + 40.f, 12.f);
	ImGui::Checkbox("Abrupt edges", &showEdges);
	if (uiButton("Analyse Staged Bank", ImVec2(0, 0), h.staging))
		scriptAnalyseStaged(h, targetBank);
	ImGui::SameLine();
	if (uiButton("Analyse Card Bank")) {
		pak::CardImage live = h.live();
		std::vector<float> s;
		bool present[N][N];
		xy::fromCard(live, targetBank, axisMap, &s, present);
		xy::AxisConfig o;
		setMapSource(s, o, o, std::string("Card bank ") + (char)('A' + targetBank) + " (open axes)");
	}

	// The map: square, as large as fits
	float avail = ImGui::GetContentRegionAvailWidth();
	// leave room below for the summary and the preview controls (about 330 px)
	float side = std::min(avail - 30.f, std::max(160.f, ImGui::GetContentRegionAvail().y - 360.f));
	side = std::max(side, 160.f);
	ImVec2 p0 = ImGui::GetCursorScreenPos() + ImVec2(24.f, 0.f);
	ImDrawList *dl = ImGui::GetWindowDrawList();
	float cell = side / N;
	if (haveAnalysis) {
		// colour scale from the 2nd to the 98th percentile, so a few extreme cells (an anchor row) don't flatten the rest
		std::vector<double> vals;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				vals.push_back(mA.map[mapKind][x][y]);
		std::sort(vals.begin(), vals.end());
		double lo = vals[(size_t)(0.02 * (vals.size() - 1))], hi = vals[(size_t)(0.98 * (vals.size() - 1))];
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++) {
				double t = hi > lo ? std::max(0.0, std::min(1.0, (mA.map[mapKind][x][y] - lo) / (hi - lo))) : 0.5;
				// dark blue -> teal -> yellow (perceptually ordered, readable on dark and light themes)
				float r = (float)(t < 0.5 ? 0.10 + 0.0 * t : 0.10 + 1.7 * (t - 0.5)),
					g = (float)(0.15 + 0.75 * t), b = (float)(t < 0.5 ? 0.45 + 0.2 * t : 0.55 - 0.9 * (t - 0.5));
				ImVec2 a = p0 + ImVec2(x * cell, (N - 1 - y) * cell);
				dl->AddRectFilled(a, a + ImVec2(cell, cell), ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1.f)));
			}
		if (showEdges)
			for (const xy::Edge &e : mA.edges) {
				if (!e.abrupt && !e.intentional)
					continue;
				if (e.dir != xy::DIR_X && e.dir != xy::DIR_Y)
					continue;
				ImU32 col = e.abrupt ? errorColor() : colAlpha(theme.text, 0.35f);
				if (e.dir == xy::DIR_X) {
					float xx = p0.x + (e.x + 1) * cell;
					float yy = p0.y + (N - 1 - e.y) * cell;
					dl->AddLine(ImVec2(xx, yy), ImVec2(xx, yy + cell), col, e.abrupt ? 2.5f : 1.f);
				}
				else {
					float xx = p0.x + e.x * cell;
					float yy = p0.y + (N - 1 - e.y) * cell;
					dl->AddLine(ImVec2(xx, yy), ImVec2(xx + cell, yy), col, e.abrupt ? 2.5f : 1.f);
				}
			}
		for (const xy::Anchor &a : prof.anchors)
			if (analysisLabel == "Generated landscape")
				ui::Diamond(dl, p0 + ImVec2((a.x + 0.5f) * cell, (N - 1 - a.y + 0.5f) * cell), cell * 0.45f, theme.accent);
	}
	else
		dl->AddRectFilled(p0, p0 + ImVec2(side, side), theme.control);
	dl->AddRect(p0, p0 + ImVec2(side, side), colAlpha(theme.text, 0.4f));
	// P2-6: smooth regions and the selection
	if (haveAnalysis && showRegions) {
		std::vector<int> labels;
		xy::smoothRegions(mA, regionPercentile, &labels);
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				if (labels[x * N + y] >= 0) {
					ImVec2 c0 = p0 + ImVec2(x * cell, (N - 1 - y) * cell);
					ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(1.f, 1.f, 1.f, 0.10f + 0.05f * (labels[x * N + y] % 4)));
					dl->AddRectFilled(c0 + ImVec2(cell * 0.3f, cell * 0.3f), c0 + ImVec2(cell * 0.7f, cell * 0.7f), col);
				}
	}
	for (int c : selCells) {
		int x = c / N, y = c % N;
		ImVec2 c0 = p0 + ImVec2(x * cell, (N - 1 - y) * cell);
		dl->AddRect(c0, c0 + ImVec2(cell, cell), IM_COL32(255, 255, 255, 200));
	}
	// P2-5: the CV path
	if (trail.size() > 1 && (circular || mods[0].shape || mods[1].shape)) {
		std::vector<ImVec2> pts;
		for (const ImVec2 &t : trail)
			pts.push_back(p0 + ImVec2((t.x + 0.5f) * cell, (N - 1 - t.y + 0.5f) * cell));
		dl->AddPolyline(pts.data(), (int)pts.size(), colAlpha(theme.accent, 0.8f), false, 1.5f, true);
	}
	// position marker
	ImVec2 m = p0 + ImVec2((landscapeX + 0.5f) * cell, (N - 1 - landscapeY + 0.5f) * cell);
	dl->AddCircle(m, std::max(4.f, cell * 0.6f), IM_COL32(255, 255, 255, 230), 16, 2.f);
	dl->AddCircle(m, std::max(5.f, cell * 0.6f + 1.5f), IM_COL32(0, 0, 0, 200), 16, 1.f);
	// axis labels
	dl->AddText(p0 + ImVec2(side * 0.5f - 20.f, side + 2.f), theme.textDim, "X ->");
	dl->AddText(p0 + ImVec2(-22.f, side * 0.5f), theme.textDim, "Y");
	ImGui::SetCursorScreenPos(p0);
	ImGui::InvisibleButton("##mapclick", ImVec2(side, side));
	bool hovered = ImGui::IsItemHovered();
	// P2-6: right-drag selects a rectangle of cells
	{
		ImVec2 mp = ImGui::GetIO().MousePos - p0;
		int cx = std::max(0, std::min(N - 1, (int)(mp.x / cell))), cy = std::max(0, std::min(N - 1, N - 1 - (int)(mp.y / cell)));
		if (hovered && ImGui::IsMouseClicked(1)) {
			rightDragging = true;
			dragX0 = cx;
			dragY0 = cy;
		}
		if (rightDragging) {
			scriptSelectRegion(dragX0, dragY0, cx, cy);
			if (!ImGui::IsMouseDown(1))
				rightDragging = false;
		}
	}
	if (ImGui::IsItemActive()) {
		ImVec2 mp = ImGui::GetIO().MousePos - p0;
		posX = std::max(0.f, std::min((float)(N - 1), mp.x / cell - 0.5f));
		posY = std::max(0.f, std::min((float)(N - 1), (N - 1) - (mp.y / cell - 0.5f)));
		landscapeX = posX;
		landscapeY = posY;
		circular = false;
		mods[0].shape = mods[1].shape = 0;
	}
	if (hovered && haveAnalysis) {
		ImVec2 mp = ImGui::GetIO().MousePos - p0;
		int cx = std::max(0, std::min(N - 1, (int)(mp.x / cell))), cy = std::max(0, std::min(N - 1, N - 1 - (int)(mp.y / cell)));
		int f, w;
		axisMap.toCard(cx, cy, &f, &w);
		const xy::CellFeatures &cf = mA.cells[cx][cy];
		ImGui::SetTooltip("X %d, Y %d -> file %d, wave %d (%s)\n%s: %.3g\nRMS %.1f dB, fundamental %.0f%%, centroid %.1f, "
			"pitch x%d", cx + 1, cy + 1, f + 1, w + 1, axisMap.verified ? "measured mapping" : "unverified mapping",
			xy::Analysis::mapName(mapKind), mA.map[mapKind][cx][cy], cf.rmsDb, 100.0 * cf.fundamentalShare, cf.centroid,
			cf.pitchMultiple);
	}
	ImGui::SetCursorScreenPos(ImVec2(p0.x - 24.f, p0.y + side + 18.f));
	if (haveAnalysis) {
		double lo = 1e30, hi = -1e30;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++) {
				lo = std::min(lo, mA.map[mapKind][x][y]);
				hi = std::max(hi, mA.map[mapKind][x][y]);
			}
		char t[300];
		snprintf(t, sizeof t, "%s: %.3g to %.3g (colours span the 2nd to 98th percentile, dark to bright). %s",
			xy::Analysis::mapName(mapKind), lo, hi, axisMap.describe().c_str());
		wrappedText(theme.textDim, t);
		if (ImGui::CollapsingHeader("Continuity summary", ImGuiTreeNodeFlags_DefaultOpen)) {
			for (size_t i = 0; i < mA.summary.size(); i++)
				wrappedText(theme.textDim, mA.summary[i]);
			if (view == 0)
				for (const std::string &line : diag.lines)
					wrappedText(theme.textDim, line);
			if (haveLand && view == 0 && analysisLabel == "Generated landscape")
				for (const std::string &n : land.notices)
					wrappedText(warnColor(), n);
		}
	}

	// P2-6: Sweet Spot Finder
	ImGui::Separator();
	if (header("Sweet Spot Finder")) {
		ImGui::Checkbox("Show smooth regions", &showRegions);
		ImGui::SameLine();
		ImGui::PushItemWidth(-1);
		slider("##rp", "Smoother than", &regionPercentile, 0.05f, 0.75f, "%.2f of edges");
		ImGui::PopItemWidth();
		if (uiButton("Select Largest Smooth Region", ImVec2(0, 0), haveAnalysis))
			scriptSelectLargestSmooth(regionPercentile);
		flow(buttonWidth("Clear Selection"));
		if (uiButton("Clear Selection", ImVec2(0, 0), !selCells.empty()))
			selCells.clear();
		flow(buttonWidth("Use Selection as Source"));
		if (uiButton("Use Selection as Source", ImVec2(0, 0), !selCells.empty()))
			scriptUseSelection(h);
		if (!selCells.empty()) {
			double rms = 0, cen = 0, cont = 0;
			for (int c : selCells) {
				rms += mA.cells[c / N][c % N].rmsDb / selCells.size();
				cen += mA.cells[c / N][c % N].centroid / selCells.size();
				cont += mA.map[xy::Analysis::MAP_CONTINUITY][c / N][c % N] / selCells.size();
			}
			char b[200];
			snprintf(b, sizeof b, "Selection: %d cells; mean RMS %.1f dB, centroid %.2f, continuity %.2f", (int)selCells.size(),
				rms, cen, cont);
			wrappedText(theme.textDim, b);
		}
		wrappedText(theme.textDim, "Right-drag on the map to select cells. A selection becomes a captured source (left panel): "
			"anchors here, or a source for genetic generation in Standard mode. Maps are descriptors, not a measure of musical "
			"quality.");
	}

	// P2-2: bank sorting
	ImGui::Separator();
	if (header("Intelligent bank sorting")) {
		const char *modes[bsort::MODE_COUNT];
		for (int m = 0; m < bsort::MODE_COUNT; m++)
			modes[m] = bsort::modeName((bsort::Mode)m);
		ImGui::PushItemWidth(-1);
		ImGui::Combo("##sortmode", &sortMode, modes, bsort::MODE_COUNT);
		ImGui::PopItemWidth();
		ImGui::Checkbox("Descending", &sortDescending);
		ImGui::SameLine();
		ImGui::Checkbox("Protect anchor slots", &sortProtectAnchors);
		ImGui::Checkbox("Allow sorting a coherent landscape", &sortAllowCoherent);
		if (sortMode == bsort::USER) {
			slider("##pb", "Brightness", &sortPri.brightness, -1.f, 1.f, "%.2f");
			slider("##pf", "Fundamental", &sortPri.fundamental, -1.f, 1.f, "%.2f");
			slider("##pc", "Complexity", &sortPri.complexity, -1.f, 1.f, "%.2f");
			slider("##pr", "RMS", &sortPri.rms, -1.f, 1.f, "%.2f");
			slider("##pp", "Harmonic pitch", &sortPri.pitch, -1.f, 1.f, "%.2f");
			slider("##ph", "HF energy", &sortPri.hf, -1.f, 1.f, "%.2f");
		}
		char sl[48];
		snprintf(sl, sizeof sl, "Sort Bank %c", 'A' + targetBank);
		if (uiButton(sl, ImVec2(0, 0), !h.busy))
			scriptSort(h, sortMode, sortAllowCoherent);
		wrappedText(theme.textDim, "Moves whole tables only: samples, names and provenance are kept exactly. Locked "
			"slots stay. Into the staged card: Commit, Discard, Undo and Redo as usual.");
		if (!sortNotes.empty())
			wrappedText(theme.text, sortNotes);
	}

	// Audition: the 32 x 32 bank preview
	ImGui::Separator();
	ImGui::TextDisabled("32 x 32 PREVIEW");
	ImGui::SameLine();
	wrappedText(warnColor(), "software approximation, not an Osiris emulation");
	bool playing = playEnabled;
	if (uiButton(playing ? "Stop##xy" : "Play##xy", ImVec2(70, 0), haveAnalysis, playing))
		playEnabled = !playEnabled;
	ImGui::SameLine();
	static const char *models[2] = {"Bilinear crossfade", "Nearest cell"};
	int mdl = landscapeStepped ? 1 : 0;
	if (seg("model", models, 2, &mdl))
		landscapeStepped = mdl == 1;
	static const char *hear[2] = {"Output", "Nearest anchor"};
	ImGui::AlignFirstTextHeightToWidgets();
	ImGui::TextDisabled("Hear");
	ImGui::SameLine();
	seg("xyhear", hear, 2, &hearSource);
	float half = (ImGui::GetContentRegionAvailWidth() - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
	ImGui::PushItemWidth(half);
	if (slider("##px", "X", &posX, 0.f, N - 1, "%.2f")) {
		landscapeX = posX;
		mods[0].shape = 0;
		circular = false;
	}
	ImGui::SameLine();
	if (slider("##py", "Y", &posY, 0.f, N - 1, "%.2f")) {
		landscapeY = posY;
		mods[1].shape = 0;
		circular = false;
	}
	slider("##pitch", "Pitch", &playFrequency, 20.f, 2000.f, "%.0f Hz", 3.f);
	ImGui::SameLine();
	slider("##vol", "Volume", &playVolume, -60.f, 0.f, "%.0f dB");
	ImGui::PopItemWidth();
	static const char *shapes[7] = {"Off", "Sine", "Tri", "Saw", "S&H", "Walk", "Env"};
	for (int a = 0; a < 2; a++) {
		ImGui::PushID(a);
		ImGui::AlignFirstTextHeightToWidgets();
		ImGui::TextDisabled(a ? "Y CV" : "X CV");
		ImGui::SameLine();
		if (seg(a ? "ymod" : "xmod", shapes, 7, &mods[a].shape) && mods[a].shape)
			circular = false;
		if (mods[a].shape) {
			float third = (ImGui::GetContentRegionAvailWidth() - 2 * ImGui::GetStyle().ItemSpacing.x) / 3.f;
			ImGui::PushItemWidth(third);
			slider("##rate", "Rate", &mods[a].rate, 0.01f, 20.f, "%.2f Hz", 3.f);
			ImGui::SameLine();
			slider("##depth", "Depth", &mods[a].depth, 0.f, 1.f, "%.2f");
			ImGui::SameLine();
			slider("##off", "Offset", &mods[a].offset, 0.f, 1.f, "%.2f");
			ImGui::PopItemWidth();
		}
		ImGui::PopID();
	}
	if (ImGui::Checkbox("Circular movement", &circular) && circular)
		mods[0].shape = mods[1].shape = 0;
	if (circular) {
		ImGui::SameLine();
		ImGui::PushItemWidth(-1);
		slider("##crate", "Rate", &circleRate, 0.01f, 10.f, "%.2f Hz", 3.f);
		ImGui::PopItemWidth();
		float third = (ImGui::GetContentRegionAvailWidth() - 2 * ImGui::GetStyle().ItemSpacing.x) / 3.f;
		ImGui::PushItemWidth(third);
		slider("##crad", "Radius", &circleRadius, 0.f, 0.5f, "%.2f");
		ImGui::SameLine();
		slider("##ccx", "Centre X", &circleX, 0.f, 1.f, "%.2f");
		ImGui::SameLine();
		slider("##ccy", "Centre Y", &circleY, 0.f, 1.f, "%.2f");
		ImGui::PopItemWidth();
	}
	ImGui::EndChild();
	runModulation(ImGui::GetIO().DeltaTime);
	updatePreview();
}

void actionRow(Host &h) {
	char label[48];
	snprintf(label, sizeof label, "Generate Landscape into Bank %c", 'A' + targetBank);
	if (uiButton(label, ImVec2(0, 0), !h.busy && xy::validate(prof).empty(), true))
		generateInto(h);
	ImGui::SameLine(0, 16);
	ImGui::AlignFirstTextHeightToWidgets();
	int locked = 0;
	for (int s = 0; s < N; s++)
		locked += h.locked && h.locked[targetBank][s];
	ImGui::TextDisabled("%s. Writes 32 tables (%d locked kept) into the staged card; nothing reaches the card until Commit.",
		axisMap.describe().c_str(), locked);
}

Bank *previewSource() {
	return previewBank;
}

void onCommitted(const pak::CardImage &) {
	previousCommitted = committed;
	for (auto &r : pendingRecords)
		committed[r.first] = r.second;
	pendingRecords.clear();
}

void onDiscarded() {
	pendingRecords.clear();
}

std::map<int, Record> redoCommitted;

void onUndone() {
	redoCommitted = committed;
	committed = previousCommitted;
}

void onRedone() {
	committed = redoCommitted;
}

bool used() {
	return sessionUsed;
}

// ---------------------------------------------------------------------------------------------------------------------
// Session text

static std::string mappingText(const xy::AxisMapping &m) {
	return std::to_string(m.xSelectsFile ? 1 : 0) + " " + std::to_string(m.reverseFile ? 1 : 0) + " " +
		std::to_string(m.reverseWave ? 1 : 0) + " " + std::to_string(m.verified ? 1 : 0);
}

std::string sessionText() {
	if (!sessionUsed)
		return std::string();
	std::ostringstream o;
	o << "xy-session 1\n";
	o << "bank " << targetBank << "\n";
	o << "seed " << seeds::toHex(seed) << "\n";
	o << "mapping " << mappingText(axisMap) << "\n";
	o << "profile-begin\n" << xy::saveProfile(prof) << "profile-end\n";
	for (const auto &r : committed) {
		o << "committed " << r.first << " " << seeds::toHex(r.second.seed) << " " << seeds::toHex(r.second.hash) << " "
		  << mappingText(r.second.mapping) << "\n";
		o << "profile-begin\n" << r.second.profileText << "profile-end\n";
	}
	for (const std::string &r : sortRecords)
		o << "sorted " << r << "\n";
	o << "end-session\n";
	return o.str();
}

bool loadSession(const std::string &text, std::string *error) {
	sortRecords.clear();
	haveCmp = false;
	if (text.empty()) {
		prof = xy::preset("Analogue Morph");
		committed.clear();
		previousCommitted.clear();
		pendingRecords.clear();
		axisMap = xy::AxisMapping();
		sessionUsed = false;
		haveLand = haveAnalysis = false;
		mapSamples.clear();
		return true;
	}
	std::istringstream in(text);
	std::string line;
	auto fail = [&](const std::string &why) {
		if (error)
			*error = why;
		return false;
	};
	if (!std::getline(in, line) || line != "xy-session 1")
		return fail("not an OSIRIS INTELLIGENCE session (or a newer version)");
	xy::Profile p;
	std::map<int, Record> recs;
	int bank = 0;
	uint64_t sd = 1;
	xy::AxisMapping mp;
	auto readMapping = [](std::istringstream &ls, xy::AxisMapping *m) {
		int a, b, c, d;
		if (!(ls >> a >> b >> c >> d))
			return false;
		m->xSelectsFile = a != 0;
		m->reverseFile = b != 0;
		m->reverseWave = c != 0;
		m->verified = d != 0;
		return true;
	};
	auto readProfile = [&](std::string *out) {
		std::string l, body;
		if (!std::getline(in, l) || l != "profile-begin")
			return false;
		while (std::getline(in, l) && l != "profile-end")
			body += l + "\n";
		*out = body;
		return true;
	};
	bool ended = false, haveProfile = false;
	while (std::getline(in, line)) {
		std::istringstream ls(line);
		std::string key;
		ls >> key;
		if (key == "bank")
			ls >> bank;
		else if (key == "seed") {
			std::string h;
			ls >> h;
			if (!seeds::fromHex(h, &sd))
				return fail("bad seed");
		}
		else if (key == "mapping") {
			if (!readMapping(ls, &mp))
				return fail("bad mapping");
		}
		else if (key == "profile-begin") {
			std::string body, l;
			while (std::getline(in, l) && l != "profile-end")
				body += l + "\n";
			std::string err;
			if (!xy::loadProfile(body, &p, &err))
				return fail("designer profile: " + err);
			haveProfile = true;
		}
		else if (key == "committed") {
			int b;
			std::string s1, s2;
			Record r;
			if (!(ls >> b >> s1 >> s2) || !seeds::fromHex(s1, &r.seed) || !seeds::fromHex(s2, &r.hash) ||
				!readMapping(ls, &r.mapping) || !readProfile(&r.profileText))
				return fail("bad committed record");
			xy::Profile check;
			std::string err;
			if (!xy::loadProfile(r.profileText, &check, &err))
				return fail("committed record: " + err);
			recs[b] = r;
		}
		else if (key == "sorted") {
			std::string rest;
			std::getline(ls, rest);
			sortRecords.push_back(rest.size() > 1 ? rest.substr(1) : rest);
		}
		else if (key == "end-session") {
			ended = true;
			break;
		}
	}
	if (!ended || !haveProfile)
		return fail("truncated session");
	prof = p;
	seed = sd;
	targetBank = std::max(0, std::min(3, bank));
	axisMap = mp;
	committed = recs;
	previousCommitted = recs;
	pendingRecords.clear();
	sessionUsed = true;
	haveLand = haveAnalysis = false;
	mapSamples.clear();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Script hooks

void scriptPreset(const std::string &name) {
	xy::Profile p = xy::preset(name);
	p.anchors = prof.anchors;
	prof = p;
	std::vector<std::string> names = xy::presetNames();
	for (size_t i = 0; i < names.size(); i++)
		if (names[i] == name)
			presetSel = (int)i;
	sessionUsed = true;
}

void scriptTargetBank(int bank) {
	targetBank = std::max(0, std::min(3, bank));
}

void scriptSeed(uint64_t s) {
	seed = s;
}

void scriptMapping(bool xSelectsFile, bool reverseFile, bool reverseWave) {
	axisMap.xSelectsFile = xSelectsFile;
	axisMap.reverseFile = reverseFile;
	axisMap.reverseWave = reverseWave;
}

bool scriptAnchors(int id, int placement, int x, int y, int wave) {
	const snap::Library *lib = wavpakLibraryForIntelligence();
	const snap::Snapshot *s = lib ? lib->get(id) : nullptr;
	if (!s || s->empty())
		return false;
	auto add = [&](int ax, int ay, int w) {
		for (size_t i = 0; i < prof.anchors.size(); i++)
			if (prof.anchors[i].x == ax && prof.anchors[i].y == ay) {
				prof.anchors.erase(prof.anchors.begin() + i); // the newest anchor on a cell wins
				break;
			}
		xy::Anchor a;
		a.x = ax;
		a.y = ay;
		a.wave.assign(s->wave(w), s->wave(w) + xy::WAVE);
		a.name = s->name + " wave " + std::to_string((s->indices.empty() ? w : s->indices[w]) + 1);
		a.fingerprint = snap::fingerprint(a.wave, std::vector<int>());
		a.snapshotId = id;
		a.snapshotWave = w;
		prof.anchors.push_back(a);
	};
	int n = s->count();
	if (placement == 0)
		add(x, y, std::max(0, std::min(n - 1, wave)));
	else
		for (int i = 0; i < N; i++) {
			// the snapshot's waves spread along the line (nearest wave), so a 32-wave table fills it exactly
			int w = n == 1 ? 0 : (int)lround((double)i * (n - 1) / (N - 1));
			if (placement == 1)
				add(i, y, w);
			else
				add(x, i, w);
		}
	sessionUsed = true;
	return true;
}

void scriptTransition(int mode) {
	prof.transition.mode = (xy::TransitionMode)std::max(0, std::min((int)xy::TRANSITION_MODE_COUNT - 1, mode));
}

bool scriptSort(Host &h, int mode, bool allowCoherent) {
	if (h.busy)
		return false;
	h.beginStaging();
	bsort::Options o;
	o.mode = (bsort::Mode)mode;
	o.descending = sortDescending;
	o.allowCoherent = allowCoherent;
	o.protectAnchors = sortProtectAnchors;
	o.priorities = sortPri;
	for (int s = 0; s < N; s++)
		o.locked[s] = h.locked && h.locked[targetBank][s];
	// before: the staged bank as a landscape (open axes), for the comparison maps
	std::vector<float> beforeSamples;
	bool present[N][N];
	xy::fromCard(*h.staged, targetBank, axisMap, &beforeSamples, present);
	bsort::Result r = bsort::plan(*h.staged, targetBank, o);
	sortNotes.clear();
	for (const std::string &n : r.notes)
		sortNotes += (sortNotes.empty() ? "" : "\n") + n;
	if (!r.changed) {
		h.say(r.notes.empty() ? std::string("Not sorted") : r.notes.back(), r.refused);
		return false;
	}
	bsort::apply(r, targetBank, h.staged);
	h.sorted(targetBank, r.order);
	std::string rec = std::string(1, (char)('A' + targetBank)) + " " + bsort::modeName(o.mode) + ":";
	for (int i = 0; i < N; i++)
		rec += " " + std::to_string(r.order[i] + 1);
	sortRecords.push_back(rec);
	sessionUsed = true;
	std::vector<float> after;
	xy::fromCard(*h.staged, targetBank, axisMap, &after, present);
	xy::AxisConfig open;
	setMapSource(after, open, open, std::string("Staged bank ") + (char)('A' + targetBank) + " after sorting");
	xy::analyse(beforeSamples, open, open, &cmpAn);
	cmpSamples = beforeSamples;
	cmpLabel = std::string("Staged bank ") + (char)('A' + targetBank) + " before sorting";
	haveCmp = true;
	mapKind = xy::Analysis::MAP_CONTINUITY;
	h.say(r.notes.back(), false);
	return true;
}

void scriptSortDescending(bool d) {
	sortDescending = d;
}

std::string lastSortNotes() {
	return sortNotes;
}

void scriptView(int v) {
	view = v ? 1 : 0;
	stagedPreview.clear();
}

const xy::Analysis &comparison() {
	return cmpAn;
}

bool haveComparison() {
	return haveCmp;
}

const xy::Landscape &originalLandscape() {
	return origLand;
}

void scriptSelectRegion(int x0, int y0, int x1, int y1) {
	selCells.clear();
	for (int x = std::min(x0, x1); x <= std::max(x0, x1); x++)
		for (int y = std::min(y0, y1); y <= std::max(y0, y1); y++)
			selCells.push_back(x * N + y);
}

bool scriptSelectLargestSmooth(double percentile) {
	if (!haveAnalysis)
		return false;
	const xy::Analysis &A = view == 1 && haveCmp ? cmpAn : an;
	std::vector<int> labels;
	std::vector<int> sizes = xy::smoothRegions(A, percentile, &labels);
	if (sizes.empty())
		return false;
	int best = (int)(std::max_element(sizes.begin(), sizes.end()) - sizes.begin());
	selCells.clear();
	for (int c = 0; c < xy::CELLS; c++)
		if (labels[c] == best)
			selCells.push_back(c);
	return true;
}

int scriptUseSelection(Host &h) {
	const std::vector<float> &src = view == 1 && haveCmp ? cmpSamples : mapSamples;
	if (selCells.empty() || src.size() != (size_t)xy::CELLS * xy::WAVE || !h.addSource)
		return 0;
	// row by row (X fastest), so a rectangle reads like a table
	std::vector<int> cells = selCells;
	std::sort(cells.begin(), cells.end(), [](int a, int b) {
		return a % N != b % N ? a % N < b % N : a / N < b / N;
	});
	std::vector<float> w;
	for (int c : cells)
		w.insert(w.end(), src.begin() + (size_t)c * xy::WAVE, src.begin() + (size_t)(c + 1) * xy::WAVE);
	char name[80];
	snprintf(name, sizeof name, "Region %d cells", (int)cells.size());
	int id = h.addSource(w, name);
	if (h.say)
		h.say(id ? std::string("The selection is a captured source now (") + name + ")" : "Couldn't use the selection", !id);
	return id;
}

int selectionSize() {
	return (int)selCells.size();
}

bool loadProfileFile(const std::string &path, std::string *error) {
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) {
		if (error)
			*error = "can't open " + path;
		return false;
	}
	std::string text;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, f)) > 0)
		text.append(buf, n);
	fclose(f);
	xy::Profile p;
	if (!xy::loadProfile(text, &p, error))
		return false;
	if (p.anchors.empty())
		p.anchors = prof.anchors;
	prof = p;
	sessionUsed = true;
	return true;
}

bool saveProfileFile(const std::string &path) {
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return false;
	std::string t = xy::saveProfile(prof);
	bool ok = fwrite(t.data(), 1, t.size(), f) == t.size();
	fclose(f);
	return ok;
}

void scriptDialogPath(const std::string &path) {
	dialogPathOverride = path;
}

void scriptOpenSections(bool open) {
	openAll = open;
}

void scriptClearAnchors() {
	prof.anchors.clear();
}

void scriptAnchorSource(int id) {
	anchorSnapshot = id;
}

bool scriptGenerate(Host &h) {
	return generateInto(h);
}

void scriptAudition(float x, float y, bool stepped) {
	posX = landscapeX = x;
	posY = landscapeY = y;
	landscapeStepped = stepped;
	circular = false;
	mods[0].shape = mods[1].shape = 0;
	hearSource = 0;
	updatePreview();
}

void scriptModulation(int axis, int shape, float rate, float depth, float offset) {
	Mod &m = mods[std::max(0, std::min(1, axis))];
	m.shape = shape;
	m.rate = rate;
	m.depth = depth;
	m.offset = offset;
	circular = false;
}

void scriptAnalyseStaged(Host &h, int bank) {
	if (!h.staging || !h.staged)
		return;
	std::vector<float> s;
	bool present[N][N];
	xy::fromCard(*h.staged, bank, axisMap, &s, present);
	bool generated = haveLand && s == land.samples;
	std::vector<bool> mask = generated ? xy::anchorMask(land) : std::vector<bool>();
	setMapSource(s, generated ? prof.x : xy::AxisConfig(), generated ? prof.y : xy::AxisConfig(),
		std::string("Staged bank ") + (char)('A' + bank) + (generated ? " (this landscape)" : " (open axes)"),
		generated ? &mask : nullptr);
}

const xy::Landscape &landscape() {
	return land;
}
const xy::Profile &profile() {
	return prof;
}
const xy::Analysis &analysis() {
	return an;
}
bool haveLandscape() {
	return haveLand;
}
const xy::AxisMapping &mapping() {
	return axisMap;
}

uint64_t reproduceCommitted(int bank, uint64_t *recordedHash) {
	auto it = committed.find(bank);
	if (it == committed.end())
		return 0;
	xy::Profile p;
	std::string err;
	if (!xy::loadProfile(it->second.profileText, &p, &err))
		return 0;
	xy::Landscape l;
	if (!xy::generate(p, it->second.seed, &l, nullptr))
		return 0;
	if (recordedHash)
		*recordedHash = it->second.hash;
	return l.hash();
}

int committedBankCount() {
	return (int)committed.size();
}

} // namespace intel
