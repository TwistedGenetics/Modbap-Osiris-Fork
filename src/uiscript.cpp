#include "uiscript.hpp"
#include "theme.hpp"

#include "imgui.h"
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui_internal.h"

#include <deque>

static std::deque<std::string> queue;
static std::vector<UiScriptEvent> events;
static std::vector<UiAuditItem> audit, lastAudit;

void uiScriptQueue(const std::string &label) {
	queue.push_back(label);
}

void uiScriptClear() {
	queue.clear();
}

bool uiScriptIdle() {
	return queue.empty();
}

bool uiScriptClick(const char *label, bool enabled) {
	if (queue.empty() || queue.front() != label)
		return false;
	ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
	ImVec2 d = ImGui::GetIO().DisplaySize;
	ImGuiWindow *w = ImGui::GetCurrentWindow();
	ImRect clip = w->ClipRect;
	bool visible = a.x >= -0.5f && a.y >= -0.5f && b.x <= d.x + 0.5f && b.y <= d.y + 0.5f && clip.Contains(ImRect(a, b));
	// A window appearing (auto-sized popups) isn't laid out on its first frames: wait for the button to be on screen,
	// as a person would, and only report it if it never is
	static int notVisible = 0;
	if (!visible) {
		// Scrolled out of view inside a scrolling panel: scroll to it, as a person would
		bool vertical = a.x >= clip.Min.x - 0.5f && b.x <= clip.Max.x + 0.5f;
		if (vertical && ImGui::GetScrollMaxY() > 0.f)
			ImGui::SetScrollFromPosY(a.y - w->Pos.y + (b.y - a.y) * 0.5f, 0.5f);
		if (++notVisible < 30)
			return false;
	}
	notVisible = 0;
	queue.pop_front();
	events.push_back(UiScriptEvent{label, enabled, visible, a.x, a.y, b.x, b.y});
	return enabled;
}

const std::vector<UiScriptEvent> &uiScriptLog() {
	return events;
}

void uiAuditRecord(const char *label, bool textCut) {
	ImGuiWindow *w = ImGui::GetCurrentWindow();
	audit.push_back(UiAuditItem{label, ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), w->ClipRect.Min, w->ClipRect.Max,
		w->RootWindow ? w->RootWindow->ID : w->ID, textCut});
}

void uiAuditNewFrame() {
	lastAudit.swap(audit);
	audit.clear();
}

int uiAuditCount() {
	return (int)lastAudit.size();
}

std::vector<std::string> uiAuditProblems() {
	std::vector<std::string> out;
	ImVec2 d = ImGui::GetIO().DisplaySize;
	auto visible = [](const UiAuditItem &i) {
		return i.max.x > i.clipMin.x && i.min.x < i.clipMax.x && i.max.y > i.clipMin.y && i.min.y < i.clipMax.y;
	};
	for (size_t i = 0; i < lastAudit.size(); i++) {
		const UiAuditItem &x = lastAudit[i];
		if (!visible(x))
			continue; // scrolled out of view: fine
		// Cut off sideways by its own region, or running off the display
		if (x.min.x < x.clipMin.x - 0.5f || x.max.x > x.clipMax.x + 0.5f)
			out.push_back("\"" + x.label + "\" is cut off at the side of its panel");
		if (x.textCut)
			out.push_back("\"" + x.label + "\" doesn't fit its button");
		if (x.max.x > d.x + 0.5f || x.max.y > d.y + 0.5f || x.min.x < -0.5f || x.min.y < -0.5f)
			out.push_back("\"" + x.label + "\" runs off the window");
		for (size_t j = i + 1; j < lastAudit.size(); j++) {
			const UiAuditItem &y = lastAudit[j];
			if (!visible(y) || y.root != x.root)
				continue;
			// What's actually drawn: each button clipped by its own panel
			ImVec2 xa = ImVec2(std::max(x.min.x, x.clipMin.x), std::max(x.min.y, x.clipMin.y));
			ImVec2 xb = ImVec2(std::min(x.max.x, x.clipMax.x), std::min(x.max.y, x.clipMax.y));
			ImVec2 ya = ImVec2(std::max(y.min.x, y.clipMin.x), std::max(y.min.y, y.clipMin.y));
			ImVec2 yb = ImVec2(std::min(y.max.x, y.clipMax.x), std::min(y.max.y, y.clipMax.y));
			float ox = std::min(xb.x, yb.x) - std::max(xa.x, ya.x);
			float oy = std::min(xb.y, yb.y) - std::max(xa.y, ya.y);
			if (ox > 1.f && oy > 1.f)
				out.push_back("\"" + x.label + "\" overlaps \"" + y.label + "\"");
		}
	}
	return out;
}

bool uiButton(const char *label, ImVec2 size, bool enabled, bool accent) {
	int colors = 0;
	if (accent && enabled) {
		ImGui::PushStyleColor(ImGuiCol_Button, ImGui::ColorConvertU32ToFloat4(colAlpha(theme.accent, 0.24f)));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::ColorConvertU32ToFloat4(colAlpha(theme.accent, 0.34f)));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::ColorConvertU32ToFloat4(colAlpha(theme.accent, 0.44f)));
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme.modern ? theme.accent : theme.text));
		colors = 4;
	}
	if (!enabled)
		ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.4f);
	bool pressed = ImGui::Button(label, size);
	if (!enabled)
		ImGui::PopStyleVar();
	if (colors)
		ImGui::PopStyleColor(colors);
	float room = ImGui::GetItemRectSize().x - ImGui::GetStyle().FramePadding.x * 2.f;
	uiAuditRecord(label, ImGui::CalcTextSize(label, NULL, true).x > room + 0.5f);
	bool scripted = uiScriptClick(label, enabled);
	return (pressed && enabled) || scripted;
}
