#include "wavpak_session.hpp"
#include "seeds.hpp"

#include <stdio.h>
#include <string.h>

#include <sstream>

// Session text format (version 1):
//   osiris-wavpak-session 1
//   algorithm <version>
//   fill <0|1|2>
//   profile                        then the pack profile text (wavpak.hpp), through its "end" line
//   custom <name>                  then a bank profile text, through its "end" line (any number)
//   source <id> <scope> <representation> <tableLength> <capturedAt> <fingerprint hex> <waves>
//   name <text>                    the source's name, origin, wave numbers and keyframe marks
//   origin <text>
//   indices <i>...
//   keyframes <k>...
//   samples <64 floats as 8 hex digits each, their bit patterns>   (waves x 4 lines)
//   bankSource <bank A-D> <source id, 0 for none>   (profiles are portable, so the source is chosen here)
//   locks <bank A-D> <32 characters, 0 or 1>
//   regen <bank A-D> <32 counts>
//   record-profile                 then a bank profile text, through its "end" line (TableRecord::profile counts these)
//   record <bank A-D> <slot 1-32> <profile> <master seed hex> <attempt> <strength scale bits hex> <source fingerprint hex>
//   archived <same as source>      followed by name/origin/indices/keyframes/samples, like a source
//   end-session
// Floats are written as their bit patterns so a reopened source is exactly the captured one.

namespace pak {

int algorithmVersion() {
	return 2;
}

int Session::recordProfile(const BankProfile &b) {
	BankProfile x = b;
	x.sourceId = 0;
	std::string text = saveBankProfile(x);
	for (size_t i = 0; i < recordProfiles.size(); i++)
		if (saveBankProfile(recordProfiles[i]) == text)
			return (int)i;
	recordProfiles.push_back(x);
	return (int)recordProfiles.size() - 1;
}

const snap::Snapshot *Session::findSource(uint64_t fingerprint) const {
	for (int id : library.ids())
		if (library.get(id)->fingerprint == fingerprint)
			return library.get(id);
	for (const snap::Snapshot &a : archive)
		if (a.fingerprint == fingerprint)
			return &a;
	return nullptr;
}

TableRecord Session::recordFor(const PackProfile &profile, int bank, const SlotOutcome &o, int attempt) {
	TableRecord r;
	r.used = true;
	r.profile = recordProfile(profile.banks[bank]);
	r.masterSeed = profile.masterSeed;
	r.attempt = attempt;
	r.strengthScale = o.plan.strengthScale;
	if (o.plan.kind == SlotPlan::MUTATE) {
		const snap::Snapshot *src = library.get(profile.banks[bank].sourceId);
		r.source = src ? src->fingerprint : 0;
	}
	return r;
}

void Session::recordRun(const Engine &engine, TableRecord into[BANKS][SLOTS]) {
	for (int b = 0; b < BANKS; b++)
		for (int i = 0; i < SLOTS; i++) {
			const SlotOutcome &o = engine.outcome(b, i);
			if (o.status == SlotOutcome::ACCEPTED && o.acceptedAttempt >= 0)
				into[b][i] = recordFor(engine.profile(), b, o, o.acceptedAttempt);
		}
}

void Session::archiveIfUsed(const snap::Snapshot &s, bool needed) {
	bool used = needed;
	for (int b = 0; b < BANKS; b++)
		for (int i = 0; i < SLOTS; i++)
			used = used || (records[b][i].used && records[b][i].source == s.fingerprint);
	if (!used)
		return;
	for (const snap::Snapshot &a : archive)
		if (a.fingerprint == s.fingerprint)
			return;
	archive.push_back(s);
}

bool Session::reproduceSlot(int b, int s, Candidate *out, std::string *error) const {
	const TableRecord &r = records[b][s];
	if (!r.used || r.profile < 0 || r.profile >= (int)recordProfiles.size()) {
		if (error)
			*error = "no record for this slot";
		return false;
	}
	const snap::Snapshot *src = nullptr;
	if (r.source) {
		src = findSource(r.source);
		if (!src) {
			if (error)
				*error = "the source " + seeds::toHex(r.source) + " is missing";
			return false;
		}
	}
	*out = reproduce(recordProfiles[r.profile], r.masterSeed, b, s, r.attempt, r.strengthScale, src);
	if (!out->ok && error)
		*error = out->error;
	return out->ok;
}

Request Session::request(const bool banks[BANKS]) const {
	Request r;
	r.fill = fill;
	for (int b = 0; b < BANKS; b++) {
		r.banks[b] = banks[b];
		for (int s = 0; s < SLOTS; s++) {
			r.locked[b][s] = locked[b][s];
			r.regeneration[b][s] = regeneration[b][s];
		}
	}
	return r;
}

static std::string oneLine(std::string s) {
	for (char &c : s)
		if (c == '\n' || c == '\r')
			c = ' ';
	return s;
}

std::string saveSession(const Session &s) {
	std::ostringstream o;
	o << "osiris-wavpak-session 1\nalgorithm " << algorithmVersion() << "\nfill " << (int)s.fill << "\nprofile\n"
	  << saveProfile(s.profile);
	for (const auto &c : s.customProfiles)
		o << "custom " << oneLine(c.first) << "\n" << saveBankProfile(c.second);
	auto writeSnapshot = [&](const char *keyword, int id, const snap::Snapshot *x) {
		o << keyword << " " << id << " " << (int)x->scope << " " << (int)x->representation << " " << x->tableLength << " "
		  << (long long)x->capturedAt << " " << seeds::toHex(x->fingerprint) << " " << x->count() << "\n";
		o << "name " << oneLine(x->name) << "\norigin " << oneLine(x->origin) << "\nindices";
		for (int i : x->indices)
			o << " " << i;
		o << "\nkeyframes";
		for (int k : x->keyframes)
			o << " " << k;
		o << "\n";
		const std::vector<float> &v = x->samples();
		char hex[9];
		for (size_t i = 0; i < v.size(); i += 64) {
			o << "samples ";
			for (size_t j = i; j < i + 64 && j < v.size(); j++) {
				uint32_t bits;
				memcpy(&bits, &v[j], 4);
				snprintf(hex, sizeof(hex), "%08X", bits);
				o << hex;
			}
			o << "\n";
		}
	};
	for (int id : s.library.ids())
		writeSnapshot("source", id, s.library.get(id));
	for (size_t i = 0; i < s.archive.size(); i++)
		writeSnapshot("archived", (int)i + 1, &s.archive[i]);
	for (const BankProfile &p : s.recordProfiles)
		o << "record-profile\n" << saveBankProfile(p);
	for (int b = 0; b < BANKS; b++)
		for (int i = 0; i < SLOTS; i++) {
			const TableRecord &r = s.records[b][i];
			if (!r.used)
				continue;
			uint32_t bits;
			memcpy(&bits, &r.strengthScale, 4);
			char hex[9];
			snprintf(hex, sizeof(hex), "%08X", bits);
			o << "record " << (char)('A' + b) << " " << i + 1 << " " << r.profile << " " << seeds::toHex(r.masterSeed) << " "
			  << r.attempt << " " << hex << " " << seeds::toHex(r.source) << "\n";
		}
	for (int b = 0; b < BANKS; b++) {
		o << "bankSource " << (char)('A' + b) << " " << s.profile.banks[b].sourceId << "\n";
		o << "locks " << (char)('A' + b) << " ";
		for (int i = 0; i < SLOTS; i++)
			o << (s.locked[b][i] ? '1' : '0');
		o << "\nregen " << (char)('A' + b);
		for (int i = 0; i < SLOTS; i++)
			o << " " << s.regeneration[b][i];
		o << "\n";
	}
	o << "end-session\n";
	return o.str();
}

namespace {

struct PendingSource {
	int id = 0, waves = 0;
	bool archived = false;
	uint64_t fingerprint = 0;
	snap::Snapshot snapshot;
	std::vector<float> samples;
};

bool finishSource(PendingSource &p, Session *out, std::string *error) {
	if (!p.id)
		return true;
	if ((int)p.samples.size() != p.waves * snap::WAVE) {
		*error = "source " + std::to_string(p.id) + " is incomplete";
		return false;
	}
	p.snapshot.setSamples(p.samples);
	p.snapshot.fingerprint = snap::fingerprint(p.samples, p.snapshot.keyframes);
	if (p.snapshot.fingerprint != p.fingerprint) {
		*error = "source " + std::to_string(p.id) + " (\"" + p.snapshot.name + "\") doesn't match its fingerprint";
		return false;
	}
	if (p.archived) {
		out->archive.push_back(p.snapshot);
		p = PendingSource();
		return true;
	}
	if (!out->library.restore(p.id, p.snapshot)) {
		*error = "source " + std::to_string(p.id) + " appears twice";
		return false;
	}
	p = PendingSource();
	return true;
}

int bankLetter(const std::string &s) {
	return s.size() == 1 && s[0] >= 'A' && s[0] <= 'D' ? s[0] - 'A' : -1;
}

} // namespace

bool loadSession(const std::string &text, Session *out, std::string *errorOut) {
	std::string scratch;
	std::string *error = errorOut ? errorOut : &scratch;
	Session s;
	std::istringstream lines(text);
	std::string line;
	int lineNo = 0;
	bool header = false, ended = false, haveProfile = false;
	PendingSource pending;
	auto fail = [&](const std::string &why) {
		*error = "line " + std::to_string(lineNo) + ": " + why;
		return false;
	};
	auto rest = [](std::istringstream &in) {
		std::string r;
		std::getline(in, r);
		size_t a = r.find_first_not_of(' ');
		return a == std::string::npos ? std::string() : r.substr(a);
	};
	// A profile embedded in the session runs through its "end" line
	auto readBlock = [&](std::string *block) {
		std::string l;
		while (std::getline(lines, l)) {
			lineNo++;
			if (!l.empty() && l.back() == '\r')
				l.pop_back();
			*block += l + "\n";
			if (l == "end")
				return true;
		}
		return false;
	};
	while (std::getline(lines, line)) {
		lineNo++;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty())
			continue;
		std::istringstream in(line);
		std::string key;
		in >> key;
		if (!header) {
			int v = 0;
			in >> v;
			if (key != "osiris-wavpak-session" || v != 1)
				return fail("not an Osiris WavPak session (version 1)");
			header = true;
			continue;
		}
		if (key != "name" && key != "origin" && key != "indices" && key != "keyframes" && key != "samples" &&
			!finishSource(pending, &s, error))
			return false;
		if (key == "algorithm")
			in >> s.savedAlgorithm;
		else if (key == "fill") {
			int f = 0;
			in >> f;
			if (f < 0 || f > 2)
				return fail("bad fill mode");
			s.fill = (Request::Fill)f;
		}
		else if (key == "profile") {
			std::string block, e;
			if (!readBlock(&block))
				return fail("the profile has no end");
			if (!loadProfile(block, &s.profile, &e))
				return fail("profile: " + e);
			haveProfile = true;
		}
		else if (key == "custom") {
			std::string name = rest(in), block, e;
			BankProfile b;
			if (!readBlock(&block))
				return fail("custom profile \"" + name + "\" has no end");
			if (!loadBankProfile(block, &b, &e))
				return fail("custom profile \"" + name + "\": " + e);
			s.customProfiles.push_back(std::make_pair(name, b));
		}
		else if (key == "source" || key == "archived") {
			pending.archived = key == "archived";
			int scope, rep;
			long long at;
			std::string fp;
			in >> pending.id >> scope >> rep >> pending.snapshot.tableLength >> at >> fp >> pending.waves;
			if (in.fail() || pending.id <= 0 || scope < 0 || scope >= snap::SCOPE_COUNT || rep < 0 || rep > 1 ||
				pending.waves <= 0 || !seeds::fromHex(fp, &pending.fingerprint))
				return fail("bad source");
			pending.snapshot.scope = (snap::Scope)scope;
			pending.snapshot.representation = (snap::Representation)rep;
			pending.snapshot.capturedAt = at;
		}
		else if (key == "name" || key == "origin" || key == "indices" || key == "keyframes" || key == "samples") {
			if (!pending.id)
				return fail("\"" + key + "\" outside a source");
			if (key == "name")
				pending.snapshot.name = rest(in);
			else if (key == "origin")
				pending.snapshot.origin = rest(in);
			else if (key == "indices" || key == "keyframes") {
				std::vector<int> &v = key == "indices" ? pending.snapshot.indices : pending.snapshot.keyframes;
				int i;
				while (in >> i)
					v.push_back(i);
			}
			else {
				std::string hex;
				in >> hex;
				if (hex.size() % 8)
					return fail("bad samples");
				for (size_t i = 0; i < hex.size(); i += 8) {
					uint32_t bits = 0;
					for (int j = 0; j < 8; j++) {
						char c = hex[i + j];
						int d = c >= '0' && c <= '9' ? c - '0' : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1);
						if (d < 0)
							return fail("bad samples");
						bits = bits << 4 | (uint32_t)d;
					}
					float f;
					memcpy(&f, &bits, 4);
					pending.samples.push_back(f);
				}
			}
		}
		else if (key == "record-profile") {
			std::string block, e;
			BankProfile b;
			if (!readBlock(&block))
				return fail("record profile has no end");
			if (!loadBankProfile(block, &b, &e))
				return fail("record profile: " + e);
			s.recordProfiles.push_back(b);
		}
		else if (key == "record") {
			std::string bank, seed, scale, fp;
			int slot = 0;
			TableRecord r;
			in >> bank >> slot >> r.profile >> seed >> r.attempt >> scale >> fp;
			int b = bankLetter(bank);
			uint64_t scaleBits = 0;
			if (in.fail() || b < 0 || slot < 1 || slot > SLOTS || r.profile < 0 || !seeds::fromHex(seed, &r.masterSeed) ||
				!seeds::fromHex(fp, &r.source) || !seeds::fromHex(scale, &scaleBits))
				return fail("bad record");
			uint32_t bits = (uint32_t)scaleBits;
			memcpy(&r.strengthScale, &bits, 4);
			r.used = true;
			s.records[b][slot - 1] = r;
		}
		else if (key == "bankSource") {
			std::string bank;
			int id = -1;
			in >> bank >> id;
			int b = bankLetter(bank);
			if (b < 0 || id < 0)
				return fail("bad bank source");
			s.profile.banks[b].sourceId = id;
		}
		else if (key == "locks") {
			std::string bank, marks;
			in >> bank >> marks;
			int b = bankLetter(bank);
			if (b < 0 || marks.size() != (size_t)SLOTS)
				return fail("bad locks");
			for (int i = 0; i < SLOTS; i++)
				s.locked[b][i] = marks[i] == '1';
		}
		else if (key == "regen") {
			std::string bank;
			in >> bank;
			int b = bankLetter(bank);
			if (b < 0)
				return fail("bad regen");
			for (int i = 0; i < SLOTS; i++)
				in >> s.regeneration[b][i];
			if (in.fail())
				return fail("bad regen");
		}
		else if (key == "end-session") {
			ended = true;
			break;
		}
		else
			return fail("unknown setting \"" + key + "\"");
	}
	if (!header)
		return fail("empty");
	if (!ended)
		return fail("the session has no end (truncated?)");
	if (!haveProfile)
		return fail("no profile");
	for (int b = 0; b < BANKS; b++)
		for (int i = 0; i < SLOTS; i++) {
			const TableRecord &r = s.records[b][i];
			if (r.used && (r.profile >= (int)s.recordProfiles.size() || (r.source && !s.findSource(r.source)))) {
				*error = "the record for " + std::string(1, (char)('A' + b)) + std::to_string(i + 1) +
					" refers to settings or a source the session doesn't have";
				return false;
			}
		}
	// Banks point at sources the session has
	for (int b = 0; b < BANKS; b++) {
		int id = s.profile.banks[b].sourceId;
		if (id && !s.library.get(id)) {
			*error = std::string("bank ") + (char)('A' + b) + " uses source " + std::to_string(id) +
				", which the session doesn't have";
			return false;
		}
		s.library.select(b, id);
	}
	*out = s;
	return true;
}

} // namespace pak
