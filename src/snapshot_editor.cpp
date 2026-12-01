#include "OsirisEdit.hpp"
#include "snapshot_editor.hpp"

#include <string.h>

/** The editor's state as plain arrays (copies: Wave keeps raw and processed samples side by side) */
struct EditorArrays {
	std::vector<float> raw, heard;
	bool keyframes[MAX_BANK_LEN];
	snap::EditorView view;

	EditorArrays() : raw((size_t)BANK_LEN * WAVE_LEN), heard((size_t)BANK_LEN * WAVE_LEN) {
		for (int w = 0; w < BANK_LEN; w++) {
			memcpy(&raw[(size_t)w * WAVE_LEN], currentBank.waves[w].samples, sizeof(float) * WAVE_LEN);
			memcpy(&heard[(size_t)w * WAVE_LEN], currentBank.waves[w].postSamples, sizeof(float) * WAVE_LEN);
			keyframes[w] = currentBank.keyframes[w];
		}
		view.length = BANK_LEN;
		view.raw = raw.data();
		view.heard = heard.data();
		view.keyframes = keyframes;
		view.selectionStart = selectedId;
		view.selectionEnd = lastSelectedId;
	}
};

bool editorCapture(snap::Scope scope, snap::Representation representation, const std::string &name, snap::Snapshot *out,
	std::vector<snap::Issue> *issues) {
	EditorArrays a;
	return snap::capture(a.view, scope, representation, name, out, issues);
}

bool editorRefresh(const snap::Snapshot &old, snap::Snapshot *out, std::vector<snap::Issue> *issues) {
	EditorArrays a;
	return snap::refresh(old, a.view, out, issues);
}
