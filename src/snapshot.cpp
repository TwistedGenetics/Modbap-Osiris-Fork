#include "snapshot.hpp"
#include "seeds.hpp"

#include <math.h>
#include <string.h>
#include <time.h>

#include <algorithm>

namespace snap {

const char *scopeName(Scope s) {
	switch (s) {
	case WHOLE_TABLE: return "Whole table";
	case SELECTED_WAVE: return "Selected wave";
	case SELECTED_RANGE: return "Selected range";
	case KEYFRAMES: return "Keyframes";
	default: return "";
	}
}

uint64_t fingerprint(const std::vector<float> &samples, const std::vector<int> &keyframes) {
	uint64_t h = seeds::absorb(0x536E617073686F74ULL, (uint64_t)samples.size()); // "Snapshot"
	for (float v : samples) {
		uint32_t bits;
		memcpy(&bits, &v, 4);
		if ((bits & 0x7FFFFFFFu) == 0)
			bits = 0; // -0 and +0 are the same sample (on the bits: -ffast-math would drop a float comparison)
		h = seeds::absorb(h, bits);
	}
	h = seeds::absorb(h, (uint64_t)keyframes.size());
	for (int k : keyframes)
		h = seeds::absorb(h, (uint64_t)(int64_t)k);
	return h;
}

static void issue(std::vector<Issue> *issues, Issue::Severity s, const std::string &m) {
	if (issues)
		issues->push_back(Issue{s, m});
}

bool hasErrors(const std::vector<Issue> &issues) {
	for (const Issue &i : issues)
		if (i.severity == Issue::ERROR)
			return true;
	return false;
}

std::vector<Issue> validate(const Snapshot &s) {
	std::vector<Issue> out;
	const std::vector<float> &x = s.samples();
	if (x.empty()) {
		issue(&out, Issue::ERROR, "The source has no waves");
		return out;
	}
	if (x.size() % WAVE) {
		issue(&out, Issue::ERROR, "The source isn't a whole number of 256-sample waves");
		return out;
	}
	for (float v : x) {
		if (!std::isfinite(v)) {
			issue(&out, Issue::ERROR, "The source has a sample that isn't a number");
			return out;
		}
	}
	if (fingerprint(x, s.keyframes) != s.fingerprint)
		issue(&out, Issue::ERROR, "The source's data doesn't match its fingerprint (it has been changed or damaged)");
	for (int k : s.keyframes)
		if (k < 0 || k >= s.count())
			issue(&out, Issue::ERROR, "A keyframe mark is outside the source");

	int silent = 0, loud = 0, offset = 0, clicks = 0;
	for (int w = 0; w < s.count(); w++) {
		const float *y = s.wave(w);
		double peak = 0.0, mean = 0.0;
		for (int i = 0; i < WAVE; i++) {
			peak = fmax(peak, fabs(y[i]));
			mean += y[i];
		}
		mean /= WAVE;
		if (peak < 1e-6) {
			silent++;
			continue;
		}
		loud += peak > 1.0;
		offset += fabs(mean) > 0.05;
		// A loop click: the jump from the last sample to the first, against the wave's largest step inside
		double largest = 0.0;
		for (int i = 1; i < WAVE; i++)
			largest = fmax(largest, fabs(y[i] - y[i - 1]));
		clicks += fabs(y[0] - y[WAVE - 1]) > fmax(0.25, 2.0 * largest);
	}
	auto count = [](int n, const char *one, const char *many) {
		return std::to_string(n) + " " + (n == 1 ? one : many);
	};
	if (silent == s.count())
		issue(&out, Issue::ERROR, "Every wave in the source is silent");
	else if (silent)
		issue(&out, Issue::WARNING, count(silent, "wave is", "waves are") + " silent");
	if (loud)
		issue(&out, Issue::WARNING, count(loud, "wave goes", "waves go") + " beyond full scale");
	if (offset)
		issue(&out, Issue::WARNING, count(offset, "wave has", "waves have") + " a DC offset");
	if (clicks)
		issue(&out, Issue::WARNING, count(clicks, "wave clicks", "waves click") + " at the loop point");
	return out;
}

static void finish(Snapshot *s, std::vector<float> samples, std::vector<Issue> *issues) {
	s->setSamples(std::move(samples));
	s->fingerprint = fingerprint(s->samples(), s->keyframes);
	s->capturedAt = (int64_t)time(NULL);
	std::vector<Issue> found = validate(*s);
	if (issues)
		issues->insert(issues->end(), found.begin(), found.end());
}

/** The waves `indices` of the view, copied */
static bool take(const EditorView &view, Scope scope, Representation rep, const std::vector<int> &indices,
	const std::string &name, Snapshot *out, std::vector<Issue> *issues) {
	const float *src = rep == RAW ? view.raw : view.heard;
	if (!src || view.length <= 0) {
		issue(issues, Issue::ERROR, "The editor has no waves");
		return false;
	}
	if (indices.empty()) {
		issue(issues, Issue::ERROR, scope == KEYFRAMES ? "No waves are marked as keyframes" : "Nothing is selected");
		return false;
	}
	for (int i : indices) {
		if (i < 0 || i >= view.length) {
			issue(issues, Issue::ERROR, "The selection is outside the table");
			return false;
		}
	}
	Snapshot s;
	s.name = name;
	s.origin = "Editor";
	s.scope = scope;
	s.representation = rep;
	s.tableLength = view.length;
	s.indices = indices;
	if (view.keyframes)
		for (size_t j = 0; j < indices.size(); j++)
			if (view.keyframes[indices[j]])
				s.keyframes.push_back((int)j);
	std::vector<float> samples(indices.size() * WAVE);
	for (size_t j = 0; j < indices.size(); j++)
		memcpy(&samples[j * WAVE], src + (size_t)indices[j] * WAVE, sizeof(float) * WAVE);
	finish(&s, std::move(samples), issues);
	*out = s;
	return true;
}

static std::vector<int> indicesFor(const EditorView &view, Scope scope) {
	std::vector<int> idx;
	int a = std::min(view.selectionStart, view.selectionEnd), b = std::max(view.selectionStart, view.selectionEnd);
	switch (scope) {
	case WHOLE_TABLE:
		for (int i = 0; i < view.length; i++)
			idx.push_back(i);
		break;
	case SELECTED_WAVE:
		idx.push_back(view.selectionStart);
		break;
	case SELECTED_RANGE:
		for (int i = a; i <= b; i++)
			idx.push_back(i);
		break;
	case KEYFRAMES:
		if (view.keyframes)
			for (int i = 0; i < view.length; i++)
				if (view.keyframes[i])
					idx.push_back(i);
		break;
	default:
		break;
	}
	return idx;
}

bool capture(const EditorView &view, Scope scope, Representation representation, const std::string &name,
	Snapshot *out, std::vector<Issue> *issues) {
	return take(view, scope, representation, indicesFor(view, scope), name, out, issues);
}

bool fromSamples(const std::vector<float> &samples, const std::string &name, const std::string &origin, Snapshot *out,
	std::vector<Issue> *issues) {
	if (samples.empty() || samples.size() % WAVE) {
		issue(issues, Issue::ERROR, samples.empty() ? "The source has no waves"
		                                            : "The source isn't a whole number of 256-sample waves");
		return false;
	}
	Snapshot s;
	s.name = name;
	s.origin = origin;
	s.tableLength = (int)(samples.size() / WAVE);
	for (int i = 0; i < s.tableLength; i++)
		s.indices.push_back(i);
	finish(&s, samples, issues);
	*out = s;
	return true;
}

bool refresh(const Snapshot &old, const EditorView &view, Snapshot *out, std::vector<Issue> *issues) {
	if (old.origin != "Editor") {
		issue(issues, Issue::ERROR, "This source didn't come from the editor");
		return false;
	}
	// The whole table and keyframes are taken as they are now; a selection keeps its wave numbers
	std::vector<int> idx = old.scope == WHOLE_TABLE || old.scope == KEYFRAMES ? indicesFor(view, old.scope) : old.indices;
	return take(view, old.scope, old.representation, idx, old.name, out, issues);
}

int Library::add(const Snapshot &s) {
	entries.push_back(Entry{nextId, s});
	return nextId++;
}

bool Library::restore(int id, const Snapshot &s) {
	if (id <= 0 || get(id))
		return false;
	entries.push_back(Entry{id, s});
	if (id >= nextId)
		nextId = id + 1;
	return true;
}

bool Library::replace(int id, const Snapshot &s) {
	for (Entry &e : entries) {
		if (e.id == id) {
			e.snapshot = s;
			return true;
		}
	}
	return false;
}

bool Library::remove(int id) {
	for (size_t i = 0; i < entries.size(); i++) {
		if (entries[i].id == id) {
			entries.erase(entries.begin() + i);
			for (int &b : bankSource)
				if (b == id)
					b = 0;
			return true;
		}
	}
	return false;
}

const Snapshot *Library::get(int id) const {
	for (const Entry &e : entries)
		if (e.id == id)
			return &e.snapshot;
	return nullptr;
}

std::vector<int> Library::ids() const {
	std::vector<int> v;
	for (const Entry &e : entries)
		v.push_back(e.id);
	return v;
}

bool Library::select(int bank, int id) {
	if (bank < 0 || bank >= BANKS || (id != 0 && !get(id)))
		return false;
	bankSource[bank] = id;
	return true;
}

int Library::selected(int bank) const {
	return bank >= 0 && bank < BANKS ? bankSource[bank] : 0;
}

const Snapshot *Library::sourceFor(int bank) const {
	return get(selected(bank));
}

} // namespace snap
