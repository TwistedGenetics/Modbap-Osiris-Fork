#pragma once

/** Scripted clicks for automated GUI tests (screenshot mode only; nothing is queued in normal use).

A test queues a button's label; the button reports itself as pressed the next time it is drawn, so the button's own
code runs exactly as if it had been clicked. Every scripted click is logged with where the button was on screen and
whether it was visible and enabled, so a button that is never drawn, is disabled, or is off screen shows up as a test
failure ("dead button"). Buttons drawn through uiButton() are also recorded for a layout audit: overlapping buttons
and buttons cut off by the display. */

#include "imgui.h"

#include <string>
#include <vector>

void uiScriptQueue(const std::string &label);
bool uiScriptIdle();
/** Drops anything still queued (a step that timed out) */
void uiScriptClear();
/** Call right after drawing a button; true if it is the queued one (and consumes it) */
bool uiScriptClick(const char *label, bool enabled = true);

struct UiScriptEvent {
	std::string label;
	bool enabled, visible;
	float x0, y0, x1, y1;
};
const std::vector<UiScriptEvent> &uiScriptLog();

/** Layout audit of the buttons drawn this frame (uiButton) */
struct UiAuditItem {
	std::string label;
	ImVec2 min, max, clipMin, clipMax;
	unsigned root; // the top-level window it's in: only buttons in the same window are checked for overlap
	bool textCut;  // the label is wider than the button
};
void uiAuditRecord(const char *label, bool textCut = false);
void uiAuditNewFrame();
/** Overlapping visible buttons, and visible buttons that run past the display or their clip rectangle */
std::vector<std::string> uiAuditProblems();
int uiAuditCount();

/** A button that can be greyed out, highlighted (accent), scripted and audited */
bool uiButton(const char *label, ImVec2 size = ImVec2(0, 0), bool enabled = true, bool accent = false);
