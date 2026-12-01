#include "wavpak_export.hpp"
#include "osiriscard.hpp"
#include "quality.hpp"

#include <sndfile.h>
#include <stdio.h>

#include <set>

std::string ExportCheck::summary() const {
	char t[400];
	snprintf(t, sizeof(t), "%s: %d files (A %d, B %d, C %d, D %d); format errors %d, sample errors %d, name errors %d, "
		"missing %d, unexpected %d, re-import errors %d", ok ? "PASS" : "FAIL", files, perBank[0], perBank[1], perBank[2],
		perBank[3], formatErrors, sampleErrors, nameErrors, missing, unexpected, reimportErrors);
	return t;
}

ExportCheck checkExport(const osiris::Card &card, const std::string &osirisPath) {
	ExportCheck r;
	auto problem = [&](const std::string &p) {
		if (r.problems.size() < 20)
			r.problems.push_back(p);
	};
	for (int b = 0; b < osiris::BANKS; b++) {
		std::string dir = osirisPath + "/" + (char)('A' + b);
		std::set<std::string> expected;
		for (int s = 0; s < osiris::SLOTS; s++) {
			const osiris::Slot &slot = card.slots[b][s];
			if (!slot.filled)
				continue;
			std::string name = card.fileNameFor(b, s);
			expected.insert(name);
			std::string path = dir + "/" + name;
			SF_INFO info = {};
			SNDFILE *f = sf_open(path.c_str(), SFM_READ, &info);
			if (!f) {
				r.missing++;
				problem("missing " + path);
				continue;
			}
			r.files++;
			r.perBank[b]++;
			if (info.samplerate != 44100 || info.channels != 1 || info.frames != 32 * 256 ||
				(info.format & SF_FORMAT_TYPEMASK) != SF_FORMAT_WAV || (info.format & SF_FORMAT_SUBMASK) != SF_FORMAT_PCM_16) {
				r.formatErrors++;
				char t[200];
				snprintf(t, sizeof(t), "%s: %d Hz, %d channel(s), %lld frames, format 0x%X", name.c_str(), info.samplerate,
					info.channels, (long long)info.frames, info.format);
				problem(t);
			}
			std::vector<short> got((size_t)info.frames * std::max(1, info.channels));
			sf_readf_short(f, got.data(), info.frames);
			sf_close(f);
			std::vector<float> want = osiris::slotTo32(slot, osiris::FIX_RESAMPLE);
			int bad = 0;
			for (size_t i = 0; i < want.size() && i < got.size(); i++)
				bad += got[i] != qa::toPcm(want[i]);
			if (bad || got.size() != want.size()) {
				r.sampleErrors++;
				problem(name + ": " + std::to_string(bad) + " samples differ from the card");
			}
			int n = osiris::parseSlotNumber(name);
			if (n != s + 1) {
				r.nameErrors++;
				problem(name + ": numbered " + std::to_string(n) + ", slot " + std::to_string(s + 1));
			}
		}
		for (const std::string &path : osiris::listWavFiles(dir)) {
			std::string base = path.substr(path.find_last_of('/') + 1);
			if (!expected.count(base)) {
				r.unexpected++;
				problem("unexpected " + path);
			}
		}
	}
	// Re-import
	osiris::Card back;
	std::vector<std::string> messages;
	if (!osiris::openCard(back, osirisPath, messages)) {
		r.reimportErrors++;
		problem("re-import: no bank folders found");
	}
	else
		for (int b = 0; b < osiris::BANKS; b++)
			for (int s = 0; s < osiris::SLOTS; s++) {
				const osiris::Slot &x = card.slots[b][s], &y = back.slots[b][s];
				if (x.filled != y.filled) {
					r.reimportErrors++;
					problem(std::string("re-import: slot ") + (char)('A' + b) + std::to_string(s + 1) + " filled differs");
					continue;
				}
				if (!x.filled)
					continue;
				std::vector<float> want = osiris::slotTo32(x, osiris::FIX_RESAMPLE);
				int bad = (int)(y.samples.size() != want.size());
				for (size_t i = 0; !bad && i < want.size(); i++)
					bad += qa::toPcm(y.samples[i]) != qa::toPcm(want[i]);
				if (bad) {
					r.reimportErrors++;
					problem(std::string("re-import: slot ") + (char)('A' + b) + std::to_string(s + 1) + " differs");
				}
			}
	r.ok = !r.formatErrors && !r.sampleErrors && !r.nameErrors && !r.missing && !r.unexpected && !r.reimportErrors;
	return r;
}
