// Global WavPak profile library (response 07, M5-3): save, list, load, rename, delete, export, import, overwrite
// protection. Uses a temporary folder. No UI, audio or file libraries.

#include "wavpak_library.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(x) check((x), #x, __LINE__)
static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}

static bool startsWith(const std::string &s, const char *p) {
	return s.compare(0, strlen(p), p) == 0;
}

int main() {
	const char *tmp = getenv("TMPDIR");
	std::string root = std::string(tmp ? tmp : "/tmp") + "/wavpak_library_test";
	system(("rm -rf '" + root + "'").c_str());
	pak::ProfileLibrary lib(root + "/nested/WavPak Profiles");
	std::string e;
	using K = pak::ProfileLibrary;

	CHECK(lib.list(K::BANK).empty() && lib.list(K::PACK).empty()); // no folder yet: empty, no error
	pak::BankProfile neuro = pak::bankProfile("Neurofunk");
	neuro.mutation = pak::EXPERIMENTAL;
	neuro.protectedHarmonics = {2, 5};
	neuro.strength = {0.7314159f, 1.2718281f};
	neuro.sourceId = 7;
	CHECK(lib.saveBank("My Neuro", neuro, false, &e));
	CHECK(lib.saveBank("Sub / Low: \"deep\"", pak::bankProfile("Sub Bass"), false, &e)); // unsafe characters
	pak::PackProfile pack = pak::jungleDnbVol1();
	pack.masterSeed = 0x0123456789ABCDEFULL;
	CHECK(lib.savePack("Jungle Set", pack, false, &e));

	// Listed by kind, with the names inside the files
	std::vector<K::Entry> banks = lib.list(K::BANK), packs = lib.list(K::PACK);
	CHECK(banks.size() == 2 && banks[0].name == "My Neuro" && banks[1].name == "Sub / Low: \"deep\"");
	CHECK(packs.size() == 1 && packs[0].name == "Jungle Set");

	// Loaded exactly (settings, the name; sources aren't kept: they belong to projects)
	pak::BankProfile back;
	CHECK(lib.loadBank("My Neuro", &back, &e));
	CHECK(back.name == "My Neuro" && back.mutation == pak::EXPERIMENTAL && back.protectedHarmonics == neuro.protectedHarmonics &&
		back.strength.lo == neuro.strength.lo && back.strength.hi == neuro.strength.hi && back.sourceId == 0);
	pak::PackProfile pb;
	CHECK(lib.loadPack("Jungle Set", &pb, &e) && pb.masterSeed == pack.masterSeed && pb.banks[2].name == pack.banks[2].name);

	// Overwrite protection
	CHECK(!lib.saveBank("My Neuro", pak::bankProfile("Techstep"), false, &e) && startsWith(e, "exists"));
	CHECK(lib.loadBank("My Neuro", &back, &e) && back.mutation == pak::EXPERIMENTAL); // untouched
	CHECK(lib.saveBank("My Neuro", pak::bankProfile("Techstep"), true, &e)); // explicit overwrite
	CHECK(lib.loadBank("My Neuro", &back, &e) && back.mutation != pak::EXPERIMENTAL);

	// Rename: refuses an existing name unless told; keeps the original if refused
	CHECK(!lib.rename(K::BANK, "My Neuro", "Sub / Low: \"deep\"", false, &e) && startsWith(e, "exists"));
	CHECK(lib.exists(K::BANK, "My Neuro"));
	CHECK(lib.rename(K::BANK, "My Neuro", "Techstep Mine", false, &e));
	CHECK(!lib.exists(K::BANK, "My Neuro") && lib.exists(K::BANK, "Techstep Mine"));
	CHECK(lib.loadBank("Techstep Mine", &back, &e) && back.name == "Techstep Mine");
	CHECK(!lib.rename(K::BANK, "Nothing", "X", false, &e) && startsWith(e, "missing"));

	// Export, delete, import back
	std::string out = root + "/exported.wavpak-bank";
	CHECK(lib.exportTo(K::BANK, "Techstep Mine", out, false, &e));
	CHECK(!lib.exportTo(K::BANK, "Techstep Mine", out, false, &e) && startsWith(e, "exists"));
	CHECK(lib.remove(K::BANK, "Techstep Mine", &e) && !lib.exists(K::BANK, "Techstep Mine"));
	CHECK(!lib.remove(K::BANK, "Techstep Mine", &e) && startsWith(e, "missing"));
	K::Kind kind;
	std::string name;
	CHECK(lib.importFrom(out, false, &kind, &name, &e) && kind == K::BANK && name == "Techstep Mine");
	CHECK(!lib.importFrom(out, false, &kind, &name, &e) && startsWith(e, "exists"));
	// A pack preset is recognised as one
	std::string packOut = root + "/set.wavpak-pack";
	CHECK(lib.exportTo(K::PACK, "Jungle Set", packOut, false, &e) && lib.remove(K::PACK, "Jungle Set", &e));
	CHECK(lib.importFrom(packOut, false, &kind, &name, &e) && kind == K::PACK && name == "Jungle Set");
	// Anything else is refused and nothing is added
	FILE *f = fopen((root + "/junk.txt").c_str(), "w");
	if (f) {
		fputs("hello\n", f);
		fclose(f);
	}
	CHECK(!lib.importFrom(root + "/junk.txt", false, &kind, &name, &e) && startsWith(e, "invalid"));
	CHECK(lib.list(K::BANK).size() == 2 && lib.list(K::PACK).size() == 1);
	printf("library: %zu bank profiles and %zu pack presets in %s\n", lib.list(K::BANK).size(), lib.list(K::PACK).size(),
		lib.folder().c_str());
	system(("rm -rf '" + root + "'").c_str());
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
