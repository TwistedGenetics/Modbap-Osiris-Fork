#pragma once

/** Global library of user-defined WavPak profiles (response 07, M5-3): bank profiles and whole-pack presets kept in a
folder outside any project, so they can be reused across projects. Projects keep their own custom profiles too
(wavpak_session.hpp); this library is optional and separate.

Each entry is one file in the profile text format (wavpak.hpp): `<name>.wavpak-bank` or `<name>.wavpak-pack`, with
characters that aren't safe in file names replaced. The name shown is the one inside the file. Nothing is ever
overwritten unless the caller says so: save, rename, import and export report "exists" instead. No UI. */

#include "wavpak.hpp"

#include <string>
#include <vector>

namespace pak {

class ProfileLibrary {
public:
	enum Kind { BANK, PACK };
	struct Entry {
		Kind kind;
		std::string name, path;
	};
	/** Error codes in the error text's first word: "exists" (refused to overwrite), "missing", "invalid", "io" */
	explicit ProfileLibrary(const std::string &folder);
	const std::string &folder() const { return folder_; }
	/** Creates the folder if needed */
	bool ensureFolder(std::string *error) const;

	std::vector<Entry> list(Kind kind) const; // by name, case-insensitively
	bool exists(Kind kind, const std::string &name) const;

	bool saveBank(const std::string &name, const BankProfile &b, bool overwrite, std::string *error) const;
	bool savePack(const std::string &name, const PackProfile &p, bool overwrite, std::string *error) const;
	bool loadBank(const std::string &name, BankProfile *out, std::string *error) const;
	bool loadPack(const std::string &name, PackProfile *out, std::string *error) const;
	bool rename(Kind kind, const std::string &from, const std::string &to, bool overwrite, std::string *error) const;
	bool remove(Kind kind, const std::string &name, std::string *error) const;
	/** Copies an entry to a file anywhere */
	bool exportTo(Kind kind, const std::string &name, const std::string &path, bool overwrite, std::string *error) const;
	/** Adds a profile file from anywhere; its kind and name come from its contents. `kind` and `name` are set. */
	bool importFrom(const std::string &path, bool overwrite, Kind *kind, std::string *name, std::string *error) const;

	std::string pathFor(Kind kind, const std::string &name) const;

private:
	std::string folder_;
};

} // namespace pak
