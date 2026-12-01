// WavPak and the card file layer (needs libsndfile and jansson, like the app): the exporter's 16-bit PCM against
// qa::toPcm (exact duplicates are judged on it), the osiris::Card adapter, and provenance in card projects.
//
//   make build/pcm_test && ./build/pcm_test

#include "cardio.hpp"
#include "quality.hpp"
#include "wavpak.hpp"
#include "wavpak_card.hpp"
#include "wavpak_export.hpp"
#include "wavpak_session.hpp"

#include <math.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <sys/stat.h>

#include <string>
#include <vector>

static int checks = 0, failures = 0;

static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}
#define CHECK(x) check((x), #x, __LINE__)

static std::string tempPath(const char *name) {
	const char *dir = getenv("TMPDIR");
	return std::string(dir ? dir : "/tmp") + "/" + name;
}

static void testExportPcm() {
	// Every kind of value: a fine sweep past full scale both ways, exact steps, half steps (ties), just past +-1
	std::vector<float> x;
	for (int i = 0; i < 32 * 256 - 64; i++)
		x.push_back(-1.25f + 2.5f * i / (32 * 256 - 65));
	float special[] = {1.f, -1.f, 0.f, -0.f, 1.00002f, -1.00002f, -1.00004f, -1.0001f, 0.5f / 32767.f, 1.5f / 32767.f,
		2.5f / 32767.f, -0.5f / 32767.f, -1.5f / 32767.f, 32766.5f / 32767.f, -32766.5f / 32767.f, 0.99999f, -0.99999f,
		1e-9f, -1e-9f, 0.25f, -0.25f, 0.333333f, -0.333333f, 0.7f};
	for (float v : special)
		x.push_back(v);
	x.resize(32 * 256, 0.123f);
	std::string path = tempPath("pcm_test_export.wav"), error;
	CHECK(osiris::writeWavetable(path, x, error));
	SF_INFO info = {};
	SNDFILE *sf = sf_open(path.c_str(), SFM_READ, &info);
	CHECK(sf != NULL && info.frames == (sf_count_t)x.size());
	std::vector<short> got(x.size());
	// Read the raw 16-bit values (no conversion: the file holds shorts)
	sf_command(sf, SFC_SET_NORM_DOUBLE, NULL, SF_FALSE);
	sf_read_short(sf, got.data(), (sf_count_t)got.size());
	sf_close(sf);
	unlink(path.c_str());
	std::vector<int16_t> want = qa::canonicalPcm(x);
	int differ = 0;
	for (size_t i = 0; i < x.size(); i++) {
		if (got[i] != want[i]) {
			if (differ < 10)
				printf("  pcm: %.9g exported as %d, qa::toPcm gives %d\n", x[i], got[i], want[i]);
			differ++;
		}
	}
	printf("pcm: %d of %zu samples differ between the exporter and qa::toPcm (%s)\n", differ, x.size(), sf_version_string());
	CHECK(differ == 0);
}

static void testAdapterAndProject() {
	osiris::Card card;
	card.pack[0] = "Pack";
	osiris::loadSlotFromSamples(card.slots[0][3], std::vector<float>(32 * 256, 0.1f).data(), 32, "Mine", "Editor");
	// Generate bank B into an image of the card, commit, write back
	pak::CardImage live = cardImage(card);
	pak::PackProfile p = pak::jungleDnbVol1();
	pak::Request req;
	req.banks[0] = req.banks[2] = req.banks[3] = false;
	pak::Transaction t(live);
	pak::Engine e(p, nullptr, live, req);
	while (e.step()) {
	}
	std::string error;
	CHECK(t.commit(live, e.staged(), &error));
	applyCardImage(live, card);
	CHECK(card.slots[0][3].name == "Mine" && card.slots[0][3].provenance.empty());
	CHECK(card.slots[1][0].filled && card.slots[1][0].provenance.find("bank=B") != std::string::npos);
	CHECK(cardImage(card).fingerprint() == live.fingerprint());

	// Projects keep provenance; one without it (as older versions saved) loads with none
	std::string path = tempPath("pcm_test.osiriscard");
	CHECK(osiris::saveProject(card, path, error));
	osiris::Card loaded;
	CHECK(osiris::loadProject(loaded, path, error));
	CHECK(loaded.slots[1][0].provenance == card.slots[1][0].provenance && loaded.slots[1][0].samples == card.slots[1][0].samples);
	CHECK(loaded.slots[0][3].provenance.empty() && loaded.slots[0][3].name == "Mine");
	// A project as older versions wrote it has no "provenance" key at all (they didn't know it); with every provenance
	// empty this version writes none either, so that's what this file is
	osiris::Card older = card;
	for (int b = 0; b < osiris::BANKS; b++)
		for (int s = 0; s < osiris::SLOTS; s++)
			older.slots[b][s].provenance.clear();
	CHECK(osiris::saveProject(older, path, error));
	FILE *f = fopen(path.c_str(), "rb");
	std::string text;
	char buf[65536];
	size_t n;
	while (f && (n = fread(buf, 1, sizeof(buf), f)) > 0)
		text.append(buf, n);
	if (f)
		fclose(f);
	CHECK(text.find("provenance") == std::string::npos);
	osiris::Card old;
	CHECK(osiris::loadProject(old, path, error));
	CHECK(old.slots[1][0].filled && old.slots[1][0].provenance.empty() && old.slots[1][0].samples == card.slots[1][0].samples);
	unlink(path.c_str());
}

/** Milestone 5: a complete 128-table WavPak through the exporter (fresh, backup, merge, cancel), validated file by
file and re-imported; the session kept in the project, reopened and regenerated */
static void testFullPackExport() {
	pak::Session session;
	session.profile = pak::jungleDnbVol1();
	osiris::Card card;
	for (int b = 0; b < 4; b++)
		card.pack[b] = "TGJungle";
	pak::CardImage live = cardImage(card);
	bool all[4] = {true, true, true, true};
	pak::Engine e(session.profile, &session.library, live, session.request(all));
	while (e.step()) {
	}
	// Unresolved slots: the best structurally valid candidate, accepted explicitly, so the pack is complete
	for (int b = 0; b < 4; b++)
		for (int s = 0; s < 32; s++)
			if (e.outcome(b, s).status == pak::SlotOutcome::FAILED)
				e.acceptBest(b, s);
	pak::Transaction t(live);
	std::string error;
	CHECK(t.commit(live, e.staged(), &error));
	applyCardImage(live, card);
	printf("export: %d tables generated (%d accepted after review)\n", card.filledCount(), e.stats().accepted);
	CHECK(card.filledCount() == 128);

	std::string root = tempPath("wavpak_export_test");
	system(("rm -rf '" + root + "'").c_str());
	mkdir(root.c_str(), 0755);
	osiris::ExportOptions options;
	osiris::ExportResult r = osiris::exportCard(card, root, options);
	CHECK(r.ok && r.written == 128 && r.backupPath.empty());
	ExportCheck c = checkExport(card, r.osirisPath);
	printf("export: fresh: %s\n", c.summary().c_str());
	for (const std::string &p : c.problems)
		printf("  %s\n", p.c_str());
	CHECK(c.ok && c.files == 128 && c.perBank[0] == 32 && c.perBank[3] == 32);

	// Cancel: an Osiris folder exists, nothing is touched
	osiris::Card other = card;
	other.slots[0][0].samples.assign(32 * 256, 0.25f);
	options.existing = osiris::ExportOptions::CANCEL;
	r = osiris::exportCard(other, root, options);
	CHECK(r.cancelled && checkExport(card, r.osirisPath).ok);
	// Backup: the old folder is renamed, the new one is complete
	options.existing = osiris::ExportOptions::BACKUP;
	r = osiris::exportCard(other, root, options);
	CHECK(r.ok && !r.backupPath.empty() && checkExport(other, r.osirisPath).ok && checkExport(card, r.backupPath).ok);
	// Merge: files in the bank folders that clash with a slot number are moved aside, then the card is written
	FILE *stray = fopen((r.osirisPath + "/B/Old_5.wav").c_str(), "wb");
	if (stray)
		fclose(stray);
	options.existing = osiris::ExportOptions::MERGE;
	r = osiris::exportCard(card, root, options);
	ExportCheck merged = checkExport(card, r.osirisPath);
	bool strayMoved = false;
	for (const std::string &m : r.moved)
		strayMoved = strayMoved || m == "B/Old_5.wav";
	// Every file numbered like a new slot (the previous export's 128 and the stray) goes to the backup folder
	CHECK(r.ok && strayMoved && r.moved.size() == 129 && !r.backupPath.empty() && merged.ok);
	printf("export: cancel, backup and merge checked (merge moved %zu files aside)\n", r.moved.size());
	system(("rm -rf '" + root + "'").c_str());

	// The session in the project: reopen and regenerate gives the same card
	card.wavpak = pak::saveSession(session);
	std::string path = tempPath("wavpak_session_test.osiriscard");
	CHECK(osiris::saveProject(card, path, error));
	osiris::Card reopened;
	CHECK(osiris::loadProject(reopened, path, error) && reopened.wavpak == card.wavpak);
	pak::Session back;
	CHECK(pak::loadSession(reopened.wavpak, &back, &error));
	pak::Engine again(back.profile, &back.library, cardImage(osiris::Card()), back.request(all));
	while (again.step()) {
	}
	pak::Engine first(session.profile, &session.library, cardImage(osiris::Card()), session.request(all));
	while (first.step()) {
	}
	CHECK(again.staged().fingerprint() == first.staged().fingerprint());
	unlink(path.c_str());
}

int main() {
	testExportPcm();
	testAdapterAndProject();
	testFullPackExport();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
