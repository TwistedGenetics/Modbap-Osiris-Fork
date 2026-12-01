#include "wavpak_library.hpp"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>

namespace pak {

namespace {

const char *extension(ProfileLibrary::Kind k) {
	return k == ProfileLibrary::BANK ? ".wavpak-bank" : ".wavpak-pack";
}

bool readFile(const std::string &path, std::string *out) {
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return false;
	out->clear();
	char buf[8192];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		out->append(buf, n);
	fclose(f);
	return true;
}

bool writeFile(const std::string &path, const std::string &text) {
	// Written to a temporary file and moved into place, so a failed write never leaves half a profile
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
		::remove(tmp.c_str());
		return false;
	}
	return true;
}

bool fileExists(const std::string &path) {
	struct stat st;
	return stat(path.c_str(), &st) == 0;
}

void set(std::string *error, const std::string &e) {
	if (error)
		*error = e;
}

std::string lower(std::string s) {
	for (char &c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}

/** What a profile file is, and its name, from its contents */
bool parseAny(const std::string &text, ProfileLibrary::Kind *kind, std::string *name, PackProfile *pack, BankProfile *bank,
	std::string *error) {
	std::string e1, e2;
	PackProfile p;
	if (loadProfile(text, &p, &e1)) {
		*kind = ProfileLibrary::PACK;
		*name = p.name;
		if (pack)
			*pack = p;
		return true;
	}
	BankProfile b;
	if (loadBankProfile(text, &b, &e2)) {
		*kind = ProfileLibrary::BANK;
		*name = b.name;
		if (bank)
			*bank = b;
		return true;
	}
	set(error, "invalid: not a WavPak profile (" + (text.find("\npack ") != std::string::npos ? e1 : e2) + ")");
	return false;
}

} // namespace

ProfileLibrary::ProfileLibrary(const std::string &folder) : folder_(folder) {
	while (folder_.size() > 1 && folder_.back() == '/')
		folder_.pop_back();
}

bool ProfileLibrary::ensureFolder(std::string *error) const {
	// Each missing level in turn
	for (size_t i = 1; i <= folder_.size(); i++) {
		if (i == folder_.size() || folder_[i] == '/') {
			std::string part = folder_.substr(0, i);
			if (!fileExists(part) && mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) {
				set(error, "io: couldn't create " + part);
				return false;
			}
		}
	}
	return true;
}

std::string ProfileLibrary::pathFor(Kind kind, const std::string &name) const {
	std::string safe;
	for (char c : name) {
		bool ok = isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_' || c == '.' || c == '&' || c == '(' || c == ')';
		safe += ok ? c : '_';
	}
	while (!safe.empty() && (safe[0] == '.' || safe[0] == ' '))
		safe.erase(0, 1);
	if (safe.empty())
		safe = "Profile";
	return folder_ + "/" + safe.substr(0, 120) + extension(kind);
}

std::vector<ProfileLibrary::Entry> ProfileLibrary::list(Kind kind) const {
	std::vector<Entry> out;
	DIR *d = opendir(folder_.c_str());
	if (!d)
		return out;
	std::string ext = extension(kind);
	while (struct dirent *e = readdir(d)) {
		std::string n = e->d_name;
		if (n.size() <= ext.size() || n.compare(n.size() - ext.size(), ext.size(), ext) != 0 || n[0] == '.')
			continue;
		std::string path = folder_ + "/" + n, text, name;
		Kind k;
		if (readFile(path, &text) && parseAny(text, &k, &name, nullptr, nullptr, nullptr) && k == kind)
			out.push_back(Entry{kind, name, path});
	}
	closedir(d);
	std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) { return lower(a.name) < lower(b.name); });
	return out;
}

bool ProfileLibrary::exists(Kind kind, const std::string &name) const {
	return fileExists(pathFor(kind, name));
}

bool ProfileLibrary::saveBank(const std::string &name, const BankProfile &b, bool overwrite, std::string *error) const {
	if (name.empty()) {
		set(error, "invalid: a profile needs a name");
		return false;
	}
	if (!ensureFolder(error))
		return false;
	std::string path = pathFor(BANK, name);
	if (!overwrite && fileExists(path)) {
		set(error, "exists: a bank profile called \"" + name + "\" is already in the library");
		return false;
	}
	BankProfile x = b;
	x.name = name;
	x.sourceId = 0; // sources belong to projects
	if (!writeFile(path, saveBankProfile(x))) {
		set(error, "io: couldn't write " + path);
		return false;
	}
	return true;
}

bool ProfileLibrary::savePack(const std::string &name, const PackProfile &p, bool overwrite, std::string *error) const {
	if (name.empty()) {
		set(error, "invalid: a preset needs a name");
		return false;
	}
	if (!ensureFolder(error))
		return false;
	std::string path = pathFor(PACK, name);
	if (!overwrite && fileExists(path)) {
		set(error, "exists: a pack preset called \"" + name + "\" is already in the library");
		return false;
	}
	PackProfile x = p;
	x.name = name;
	for (BankProfile &b : x.banks)
		b.sourceId = 0;
	if (!writeFile(path, saveProfile(x))) {
		set(error, "io: couldn't write " + path);
		return false;
	}
	return true;
}

bool ProfileLibrary::loadBank(const std::string &name, BankProfile *out, std::string *error) const {
	std::string text, e;
	if (!readFile(pathFor(BANK, name), &text)) {
		set(error, "missing: no bank profile called \"" + name + "\"");
		return false;
	}
	if (!loadBankProfile(text, out, &e)) {
		set(error, "invalid: " + e);
		return false;
	}
	return true;
}

bool ProfileLibrary::loadPack(const std::string &name, PackProfile *out, std::string *error) const {
	std::string text, e;
	if (!readFile(pathFor(PACK, name), &text)) {
		set(error, "missing: no pack preset called \"" + name + "\"");
		return false;
	}
	if (!loadProfile(text, out, &e)) {
		set(error, "invalid: " + e);
		return false;
	}
	return true;
}

bool ProfileLibrary::rename(Kind kind, const std::string &from, const std::string &to, bool overwrite, std::string *error) const {
	if (from == to)
		return true;
	std::string a = pathFor(kind, from), b = pathFor(kind, to);
	if (!fileExists(a)) {
		set(error, "missing: \"" + from + "\" isn't in the library");
		return false;
	}
	if (a != b && !overwrite && fileExists(b)) {
		set(error, "exists: \"" + to + "\" is already in the library");
		return false;
	}
	// Saved under the new name first, then the old file removed: a failure leaves the original in place
	bool ok;
	if (kind == BANK) {
		BankProfile p;
		ok = loadBank(from, &p, error) && saveBank(to, p, true, error);
	}
	else {
		PackProfile p;
		ok = loadPack(from, &p, error) && savePack(to, p, true, error);
	}
	if (ok && a != b)
		::remove(a.c_str());
	return ok;
}

bool ProfileLibrary::remove(Kind kind, const std::string &name, std::string *error) const {
	std::string path = pathFor(kind, name);
	if (!fileExists(path)) {
		set(error, "missing: \"" + name + "\" isn't in the library");
		return false;
	}
	if (::remove(path.c_str()) != 0) {
		set(error, "io: couldn't delete " + path);
		return false;
	}
	return true;
}

bool ProfileLibrary::exportTo(Kind kind, const std::string &name, const std::string &path, bool overwrite,
	std::string *error) const {
	std::string text;
	if (!readFile(pathFor(kind, name), &text)) {
		set(error, "missing: \"" + name + "\" isn't in the library");
		return false;
	}
	if (!overwrite && fileExists(path)) {
		set(error, "exists: " + path + " already exists");
		return false;
	}
	if (!writeFile(path, text)) {
		set(error, "io: couldn't write " + path);
		return false;
	}
	return true;
}

bool ProfileLibrary::importFrom(const std::string &path, bool overwrite, Kind *kind, std::string *name,
	std::string *error) const {
	std::string text;
	if (!readFile(path, &text)) {
		set(error, "missing: couldn't read " + path);
		return false;
	}
	PackProfile p;
	BankProfile b;
	if (!parseAny(text, kind, name, &p, &b, error))
		return false;
	return *kind == PACK ? savePack(*name, p, overwrite, error) : saveBank(*name, b, overwrite, error);
}

} // namespace pak
