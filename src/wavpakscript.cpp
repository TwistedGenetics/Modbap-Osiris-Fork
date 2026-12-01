// Automated end-to-end GUI run of the Generate WavPak window (Milestone 5), used in screenshot mode.
//
// Drives the real window through scripted clicks (uiscript.hpp): each click runs the button's own code, exactly as a
// mouse click would. Covers: opening the window from the SD Card page, the four-bank configuration, Pull from Editor,
// source preview, mutation and advanced DSP controls, generation with progress, unresolved-slot handling, auditioning,
// commit (with the replace confirmation), export to a folder through the SD Card page's export dialog (fresh, merge,
// backup, cancel), file-by-file validation and re-import, saving and reopening the project, regenerating from the
// reopened session, and Undo. Writes a report next to the screenshots. Never touches a mounted SD card: the export goes
// to OSIRIS_EXPORT_DIR (default: <screenshot dir>/export).

#include "OsirisEdit.hpp"
#include "cardio.hpp"
#include "cardpage.hpp"
#include "uiscript.hpp"
#include "wavpak.hpp"
#include "wavpak_card.hpp"
#include "wavpak_export.hpp"
#include "wavpak_session.hpp"
#include "wavpak_library.hpp"
#include "wavpakdialog.hpp"

#include "imgui.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

void uiSetPage(int page);

namespace {

struct Step {
	std::function<void()> act;
	std::function<bool()> ready;
	std::string shot;
};

std::vector<Step> steps;
size_t current = 0;
bool acted = false;
int waited = 0, settled = 0;
std::string outDir, exportDir;
std::ostringstream report;
int failures = 0;
pak::CardImage beforeCommit, afterCommit;
std::string listingBefore;
uint64_t editorBefore = 0;

uint64_t editorFingerprint() {
	uint64_t h = 1469598103934665603ULL;
	for (int w = 0; w < BANK_LEN; w++)
		for (int i = 0; i < WAVE_LEN; i++) {
			uint32_t bits;
			memcpy(&bits, &currentBank.waves[w].samples[i], 4);
			h = (h ^ bits) * 1099511628211ULL;
			memcpy(&bits, &currentBank.waves[w].postSamples[i], 4);
			h = (h ^ bits) * 1099511628211ULL;
		}
	return h;
}

void check(bool ok, const std::string &what) {
	report << (ok ? "PASS  " : "FAIL  ") << what << "\n";
	if (!ok)
		failures++;
}

std::string listing(const std::string &dir) {
	// Every file under dir with its size, sorted (to see that Cancel changed nothing)
	std::vector<std::string> out;
	std::function<void(const std::string &)> walk = [&](const std::string &d) {
		DIR *h = opendir(d.c_str());
		if (!h)
			return;
		while (struct dirent *e = readdir(h)) {
			std::string n = e->d_name;
			if (n == "." || n == "..")
				continue;
			std::string p = d + "/" + n;
			struct stat st;
			if (stat(p.c_str(), &st) != 0)
				continue;
			if (S_ISDIR(st.st_mode))
				walk(p);
			else
				out.push_back(p + " " + std::to_string((long long)st.st_size));
		}
		closedir(h);
	};
	walk(dir);
	std::sort(out.begin(), out.end());
	std::string s;
	for (const std::string &x : out)
		s += x + "\n";
	return s;
}

void click(const char *label) {
	uiScriptQueue(label);
}

bool idle() {
	return uiScriptIdle();
}

void add(std::function<void()> act, std::function<bool()> ready, const std::string &shot = "") {
	steps.push_back(Step{act, ready, shot});
}

void auditNow(const std::string &shot) {
	std::vector<std::string> problems = uiAuditProblems();
	report << "      layout " << shot << ": " << uiAuditCount() << " buttons, " << problems.size() << " problems\n";
	for (const std::string &p : problems)
		report << "        " << p << "\n";
	if (!problems.empty())
		failures++;
}

void build() {
	const char *e = getenv("OSIRIS_EXPORT_DIR");
	exportDir = e ? e : outDir + "/export";
	// The profile library goes into the output folder, never the user's own
	if (!getenv("OSIRIS_PROFILE_LIBRARY"))
		setenv("OSIRIS_PROFILE_LIBRARY", (outDir + "/profile-library").c_str(), 1);
	system(("rm -rf '" + std::string(getenv("OSIRIS_PROFILE_LIBRARY")) + "'").c_str());
	mkdir(exportDir.c_str(), 0755);
	ImVec2 d = ImGui::GetIO().DisplaySize;
	report << "Generate WavPak: automated GUI run at " << (int)d.x << "x" << (int)d.y << "\n";
	report << "export folder: " << exportDir << " (a plain folder; no SD card is touched)\n\n";
	auto always = [] { return true; };

	add([] { uiSetPage(5); }, always, "wavpak-01-sdcard-button");
	add([] { click("Generate WavPak..."); }, [] { return idle() && wavpakDialogOpen(); }, "wavpak-02-window");
	add([] { wavpakSetBankTab(1); }, always, "wavpak-03-four-bank-config");
	add([] {
		editorBefore = editorFingerprint();
		wavpakSetBankTab(0);
		click("scope:Table");
		click("rep:As heard");
		click("PULL FROM EDITOR");
	}, idle, "wavpak-04-pull-from-editor");
	add([] {
		check(editorFingerprint() == editorBefore, "Pull from Editor left the editor's waves unchanged");
		click("Audition Source");
	}, idle, "wavpak-05-source-preview");
	add([] {
		// Bank C: variations of the source (Moderate); bank D: hybrid; one source for both
		wavpakSetBankTab(2);
		click("C##use");
		click("mode:Moderate");
	}, idle, "");
	add([] {
		wavpakSetBankTab(3);
		click("D##use");
		click("mode:Hybrid");
	}, idle, "");
	add([] {
		wavpakScrollToSection(1);
		click("diversity:Strict");
	}, idle, "");
	add([] { wavpakSetBankTab(2); }, always, "wavpak-06-mutation-controls");
	add([] {
		wavpakOpenSections();
		wavpakScrollToSection(3);
	}, always, "wavpak-07-advanced-dsp");
	add([] {
		wavpakSetBankTab(0);
		wavpakSelect(0, 0);
		click("Lock Slot");
		click("fill:Replace (except locked)");
		wavpakSetFrameBudget(2.0);
		click("Generate All 128");
	}, [] { return idle(); }, "");
	add([] {}, [] { return wavpakRunning() && ++waited > 6; }, "wavpak-08-progress");
	add([] { wavpakSetFrameBudget(50.0); waited = 0; }, [] { return !wavpakRunning(); }, "wavpak-09-pack-generated");
	add([] {
		int u = wavpakUnresolvedCount();
		report << "      unresolved after generating: " << u << "\n";
		wavpakFirstUnresolved();
	}, always, "wavpak-10-unresolved");
	add([] { click("Retry Unresolved"); }, [] { return idle() && !wavpakRunning(); }, "");
	add([] {
		report << "      unresolved after one retry: " << wavpakUnresolvedCount() << "\n";
		if (wavpakUnresolvedCount())
			click("Retry Stronger");
	}, [] { return idle() && !wavpakRunning(); }, "");
	add([] {
		report << "      unresolved after Retry Stronger: " << wavpakUnresolvedCount() << "\n";
		if (wavpakUnresolvedCount())
			click("Accept Best Valid");
	}, idle, "");
	add([] {
		if (wavpakUnresolvedCount())
			click("Leave Them Empty");
	}, idle, "");
	add([] {
		check(wavpakUnresolvedCount() == 0, "every unresolved slot was resolved by a user action (retry, accept best valid, leave)");
		wavpakSelect(2, 4);
		playEnabled = false;
		click("hear:B: Generated");
		click("Play");
		morphZSpeed = 0.6f;
	}, idle, "wavpak-11-audition");
	add([] {
		playEnabled = false;
		morphZSpeed = 0.f;
		beforeCommit = cardImage(*cardGet());
		click("Commit to Card");
	}, idle, "wavpak-12-commit-confirm");
	add([] { click("Replace and Commit"); }, idle, "");
	add([] {
		afterCommit = cardImage(*cardGet());
		osiris::Card *c = cardGet();
		check(c->filledCount() == 128, "the card holds 128 tables after Commit (" + std::to_string(c->filledCount()) + ")");
		check(beforeCommit.slots[0][0].filled && beforeCommit.slots[0][0].samples == afterCommit.slots[0][0].samples &&
			beforeCommit.slots[0][0].name == afterCommit.slots[0][0].name, "the locked slot A1 kept its table");
		click("Close");
	}, [] { return idle() && !wavpakDialogOpen(); }, "wavpak-13-sdcard-with-pack");

	// Export through the SD Card page's dialog
	add([] {
		std::string cmd = "rm -rf '" + exportDir + "/Osiris' '" + exportDir + "'/Osiris_backup_*";
		system(cmd.c_str());
		click("Export to SD Card...");
	}, idle, "");
	add([] { cardScriptExportTo(exportDir, 0); }, always, "wavpak-14-export-dialog");
	add([] { click("  Export  "); }, idle, "wavpak-15-export-summary");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		check(r.ok && r.written == 128, "export wrote 128 files (" + std::to_string(r.written) + ")");
		check(c.ok, "exported folder: " + c.summary());
		for (const std::string &p : c.problems)
			report << "        " << p << "\n";
		click("OK##summary");
	}, idle, "");
	// Cancel: nothing changes
	add([] {
		listingBefore = listing(exportDir);
		click("Export to SD Card...");
	}, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 0);
		click("Cancel##export");
	}, idle, "");
	add([] { check(listing(exportDir) == listingBefore, "Cancel in the export dialog changed nothing on disk"); }, always, "");
	// Merge
	add([] { click("Export to SD Card..."); }, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 1);
		click("  Export  ");
		click("OK##summary");
	}, idle, "");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		check(r.ok && !r.moved.empty(), "merge export: " + std::to_string(r.moved.size()) + " replaced files moved to " + r.backupPath);
		check(c.ok, "after merge: " + c.summary());
	}, always, "");
	// Backup
	add([] { click("Export to SD Card..."); }, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 0);
		click("  Export  ");
		click("OK##summary");
	}, idle, "");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		ExportCheck old = checkExport(*cardGet(), r.backupPath);
		check(r.ok && !r.backupPath.empty(), "backup export: previous folder kept as " + r.backupPath);
		check(c.ok && old.ok, "after backup: new folder " + c.summary() + "; backup " + old.summary());
	}, always, "");
	// Project: save, reopen, regenerate from the reopened session
	add([] {
		std::string path = exportDir + "/WavPak.osiriscard", error;
		check(cardSaveProjectTo(path, &error), "project saved with its WavPak session " + error);
		osiris::Card saved = *cardGet();
		check(cardOpenProjectFrom(path, &error), "project reopened " + error);
		check(cardImage(*cardGet()).fingerprint() == cardImage(saved).fingerprint(), "reopened card is identical");
		pak::Session s;
		check(pak::loadSession(cardGet()->wavpak, &s, &error), "the session in the project loads " + error);
		// Regenerate with the reopened session from the card as it was before generating (same locks, same seed): every
		// table of the first run (attempt below 1000: not a retry or regeneration, not accepted by override) must come
		// out identical
		bool all[4] = {true, true, true, true};
		pak::Request req = s.request(all);
		req.fill = pak::Request::REPLACE;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++)
				req.regeneration[b][i] = 0;
		pak::Engine e(s.profile, &s.library, beforeCommit, req);
		check(e.problems().empty(), "the reopened session can be regenerated");
		while (e.step()) {
		}
		int same = 0, compared = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++) {
				const osiris::Slot &x = cardGet()->slots[b][i];
				size_t at = x.provenance.find(" attempt=");
				if (!x.filled || at == std::string::npos || atoi(x.provenance.c_str() + at + 9) >= 1000 ||
					x.provenance.find("user-override") != std::string::npos)
					continue;
				compared++;
				same += e.staged().slots[b][i].samples == x.samples && e.staged().slots[b][i].provenance == x.provenance;
			}
		report << "      regenerated from the reopened session: " << same << " of " << compared
		       << " first-run tables identical (samples and provenance)\n";
		check(compared > 0 && same == compared, "regenerating from the reopened project reproduces every first-run table");
		// Response 07, M5-2: every table the window made, retries, Retry Stronger and accepted best candidates included,
		// reproduces exactly from its record in the reopened project
		int records = 0, exact = 0, strong = 0, overrides = 0, retries = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++) {
				if (!s.records[b][i].used)
					continue;
				records++;
				const osiris::Slot &x = cardGet()->slots[b][i];
				strong += s.records[b][i].strengthScale != 1.f;
				overrides += x.provenance.find("user-override") != std::string::npos;
				retries += s.records[b][i].attempt >= 1000;
				pak::Candidate c;
				std::string why;
				if (s.reproduceSlot(b, i, &c, &why) && c.table == x.samples)
					exact++;
				else
					report << "        " << (char)('A' + b) << i + 1 << " not reproduced " << why << "\n";
			}
		report << "      reproduced from records: " << exact << " of " << records << " tables (" << retries
		       << " from retries, " << strong << " Retry Stronger, " << overrides << " accepted best candidates)\n";
		int generated = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++)
				generated += cardGet()->slots[b][i].provenance.find("wavpak=1") != std::string::npos;
		check(records == generated && exact == records, "every generated table on the card reproduces exactly from the reopened project");
	}, always, "");
	// Undo the commit from the window
	add([] { click("Generate WavPak..."); }, [] { return idle() && wavpakDialogOpen(); }, "");
	add([] { click("Undo Commit"); }, idle, "wavpak-16-after-undo");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == beforeCommit.fingerprint(), "Undo Commit put the card back as it was before generating");
		check(editorFingerprint() == editorBefore, "the editor's waves are unchanged after the whole run");
	}, always, "");
	// Response 07, M5-3: the global profile library
	add([] {
		wavpakSetBankTab(0);
		wavpakLibraryScript("GUI Test Bank", nullptr, nullptr, 0);
		click("Profile Library...");
		click("Save Bank A to Library");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank"), "library: bank A saved as \"GUI Test Bank\"");
		click("Save Bank A to Library"); // again: must ask before overwriting
	}, idle, "wavpak-17-library-overwrite-prompt");
	add([] {
		check(wavpakLibraryMessage().find("Overwrite it?") != std::string::npos, "library: saving over an existing profile asks first");
		click("Overwrite");
	}, idle, "");
	add([] {
		wavpakLibrarySelect("GUI Test Bank");
		wavpakLibraryScript(nullptr, "GUI Test Bank 2", nullptr, -1);
		click("Rename");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2") && !lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank"),
			"library: renamed");
		std::string path = outDir + "/exported.wavpak-bank";
		remove(path.c_str());
		wavpakLibrarySelect("GUI Test Bank 2");
		wavpakLibraryScript(nullptr, nullptr, path.c_str(), -1);
		click("Export...");
	}, idle, "");
	add([] {
		FILE *f = fopen((outDir + "/exported.wavpak-bank").c_str(), "rb");
		check(f != nullptr, "library: exported to a file");
		if (f)
			fclose(f);
		wavpakLibrarySelect("GUI Test Bank 2");
		click("Delete");
		click("Confirm Delete");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(!lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2"), "library: deleted after confirmation");
		click("Import...");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2"), "library: imported back from the exported file");
		wavpakLibraryScript("GUI Test Pack", nullptr, "", 1);
		click("Save Pack as Preset");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::PACK, "GUI Test Pack"), "library: pack preset saved");
		wavpakLibrarySelect("GUI Test Pack");
		click("Load Pack Preset");
	}, idle, "wavpak-18-library-pack-preset");
	add([] {
		check(wavpakLibraryMessage().find("Loaded pack preset") != std::string::npos, "library: pack preset loaded into the window");
		wavpakLibraryScript(nullptr, nullptr, nullptr, 0);
		click("Close##library");
	}, idle, "");
	add([] { click("Close"); }, [] { return idle() && !wavpakDialogOpen(); }, "");
}

} // namespace

/** One frame of the scripted run. Returns true when finished; sets `shot` when a screenshot should be taken now. */
bool wavpakScriptStep(const char *dir, std::string *shot) {
	shot->clear();
	if (steps.empty()) {
		outDir = dir;
		build();
	}
	if (current >= steps.size()) {
		// Dead buttons: every scripted click must have been delivered to a visible, enabled button
		for (const UiScriptEvent &e : uiScriptLog())
			if (!e.enabled || !e.visible) {
				report << "FAIL  scripted click on \"" << e.label << "\": " << (e.enabled ? "" : "disabled ")
				       << (e.visible ? "" : "not fully visible") << "\n";
				failures++;
			}
		report << "\n" << uiScriptLog().size() << " scripted clicks delivered to visible, enabled buttons\n";
		report << (failures ? "RESULT: FAIL (" + std::to_string(failures) + ")" : std::string("RESULT: PASS")) << "\n";
		std::string path = std::string(dir) + "/wavpak-gui-report.txt";
		FILE *f = fopen(path.c_str(), "w");
		if (f) {
			fputs(report.str().c_str(), f);
			fclose(f);
		}
		printf("%s", report.str().c_str());
		return true;
	}
	Step &s = steps[current];
	if (!acted) {
		s.act();
		acted = true;
		waited = 0;
		settled = 0;
		return false;
	}
	if (++settled > 600 && !s.ready()) {
		report << "FAIL  step " << current << " never became ready (a click wasn't delivered?)\n";
		failures++;
		// Drop anything still queued so the run can continue
		uiScriptClear();
		current++;
		acted = false;
		return false;
	}
	if (!s.ready())
		return false;
	// Let the frame settle after the action before the screenshot
	static int after = 0;
	if (!s.shot.empty() && ++after < 12)
		return false;
	after = 0;
	if (!s.shot.empty()) {
		*shot = s.shot;
		auditNow(s.shot);
	}
	current++;
	acted = false;
	return false;
}

int wavpakScriptFailures() {
	return failures;
}
