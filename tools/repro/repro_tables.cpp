// Writes a fixed set of generated tables, for reproducibility checks (independent review response 02, D1 and D4).
//
//   repro_tables <v1|v2> <out.bin> <out-manifest.txt>
//
// out.bin: every table's samples as float32, one after another (32 x 256 per table unless the manifest says otherwise).
// The manifest has one line per table: its name, wave count and the 64-bit FNV-1a hash of its samples as the exporter
// writes them (16-bit, scaled by 32767, rounded, clipped). Hashes are for comparing runs; the floats are for measuring
// how far apart two runs are.
//
// "v1" uses only the generator API of build 11 (commit 87e70ad), so tools/repro/legacy_check.sh can compile this same
// file against that commit's generator (with -DREPRO_LEGACY_API) and require identical output. "v2" adds the same set at
// generator version 2, plus tables from 64-bit seeds.

#include "generator.hpp"
#ifndef REPRO_LEGACY_API
#include "mutation.hpp"
#include "seeds.hpp"
#include "wavpak.hpp"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

static const int N = 256;

static uint64_t hash16(const std::vector<float> &t) {
	uint64_t h = 0xcbf29ce484222325ULL;
	for (float x : t) {
		long v = lroundf(x * 32767.f);
		v = v < -32768 ? -32768 : (v > 32767 ? 32767 : v);
		uint16_t s = (uint16_t)(int16_t)v;
		h = (h ^ (s & 0xFF)) * 0x100000001b3ULL;
		h = (h ^ (s >> 8)) * 0x100000001b3ULL;
	}
	return h;
}

/** Two band-limited waves to start from */
static std::vector<float> sourceWaves() {
	std::vector<float> s(2 * N);
	for (int i = 0; i < N; i++) {
		double th = 2.0 * M_PI * i / N;
		s[i] = (float)(sin(th) + 0.3 * sin(3 * th + 1.0) + 0.1 * sin(5 * th));
		double saw = 0.0;
		for (int k = 1; k < 40; k++)
			saw += sin(k * th) / k;
		s[N + i] = (float)(0.5 * saw);
	}
	return s;
}

struct Writer {
	FILE *data, *manifest;
	int count = 0;
	void add(const std::string &name, const gen::Params &p) {
		addTable(name, gen::generate(p));
	}
	void addTable(const std::string &name, const std::vector<float> &t) {
		fwrite(t.data(), sizeof(float), t.size(), data);
		fprintf(manifest, "%s %d %016llx\n", name.c_str(), (int)(t.size() / N), (unsigned long long)hash16(t));
		count++;
	}
};

int main(int argc, char **argv) {
	if (argc < 4 || (strcmp(argv[1], "v1") && strcmp(argv[1], "v2"))) {
		fprintf(stderr, "usage: repro_tables <v1|v2> <out.bin> <out-manifest.txt>\n");
		return 2;
	}
	bool v2 = !strcmp(argv[1], "v2");
#ifdef REPRO_LEGACY_API
	if (v2) {
		fprintf(stderr, "this build has the legacy API only\n");
		return 2;
	}
#endif
	Writer w;
	w.data = fopen(argv[2], "wb");
	w.manifest = fopen(argv[3], "w");
	if (!w.data || !w.manifest) {
		fprintf(stderr, "can't write the output files\n");
		return 1;
	}

	static const char *variants[] = {"defaults", "max", "otherMorph", "waves64", "pingpong", "stepped", "randomwalk",
		"s950", "sp1200", "crush", "source", "mutated", "bred"};
	const uint32_t seedList[] = {1, 427, 2024, 9999};
	for (int type = 0; type < gen::TYPE_COUNT; type++)
		for (uint32_t seed : seedList)
			for (int v = 0; v < (int)(sizeof(variants) / sizeof(variants[0])); v++) {
				gen::Params p = gen::defaults((gen::Type)type);
				p.seed = seed;
#ifndef REPRO_LEGACY_API
				if (v2)
					p.version = 2;
#endif
				switch (v) {
				case 1: p.brightness = 1.f; p.movement = 1.f; p.grit = 1.f; p.keyframes = 8; break;
				case 2: p.morph = p.morph == wt::SPECTRAL ? wt::CROSSFADE : wt::SPECTRAL; break;
				case 3: p.waves = 64; p.keyframes = 7; break;
				case 4: p.motion = gen::PING_PONG; break;
				case 5: p.motion = gen::STEPPED; break;
				case 6: p.motion = gen::RANDOM_WALK; p.movement = 1.f; break;
				case 7: p.vintage = gen::S950; break;
				case 8: p.vintage = gen::SP1200; break;
				case 9: p.vintage = gen::CRUSH; break;
				case 10: p.source = sourceWaves(); p.sourceMix = 0.6f; break;
				case 11: p = gen::mutate(p, 0.5f, seed + 1); break;
				case 12: p = gen::breed(gen::mutate(p, 0.5f, seed + 2), gen::mutate(p, 0.5f, seed + 3), 0.5f, seed); break;
				default: break;
				}
				char name[96];
				snprintf(name, sizeof(name), "%s/%u/%s", gen::typeName((gen::Type)type), seed, variants[v]);
				w.add(name, p);
			}

#ifndef REPRO_LEGACY_API
	// Version 2 only: tables from 64-bit seeds, as the WavPak generator will make them
	if (v2) {
		const uint64_t master = 0x0123456789ABCDEFULL;
		for (int type = 0; type < gen::TYPE_COUNT; type++)
			for (int slot = 0; slot < 4; slot++) {
				gen::Params p = gen::defaults((gen::Type)type);
				p.version = 2;
				p.setSeed64(seeds::derive(master, seeds::SYNTH, 2, slot % 4, slot, 0, type));
				if (slot == 3)
					p.motion = gen::RANDOM_WALK;
				char name[96];
				snprintf(name, sizeof(name), "%s/seed64-%s", gen::typeName((gen::Type)type), seeds::toHex(p.seed64).c_str());
				w.add(name, p);
			}
		// Milestone 2 options (items 7-9): bandwidth profile, the level modes, the fundamental floor
		static const char *options[] = {"bw32", "tablePeak", "rms", "fundamental", "none", "floor30"};
		for (int type = 0; type < gen::TYPE_COUNT; type++)
			for (int o = 0; o < 6; o++) {
				gen::Params p = gen::defaults((gen::Type)type);
				p.version = 2;
				p.movement = 1.f;
				switch (o) {
				case 0: p.bandwidth = 32; break;
				case 1: p.normalise = gen::NORM_TABLE_PEAK; break;
				case 2: p.normalise = gen::NORM_RMS; break;
				case 3: p.normalise = gen::NORM_FUNDAMENTAL; break;
				case 4: p.normalise = gen::NORM_NONE; break;
				default: p.fundamentalFloor = 0.3f; break;
				}
				char name[96];
				snprintf(name, sizeof(name), "%s/427/%s", gen::typeName((gen::Type)type), options[o]);
				w.add(name, p);
			}
		// Milestone 3: source mutation (item 11). Sources: the two waves above, one wave of them, and a version 2 Reese
		// table; every preset, plus hybrid synthesis and protections.
		gen::Params reese = gen::defaults(gen::REESE);
		reese.version = 2;
		std::vector<float> two = sourceWaves(), one(two.begin(), two.begin() + N);
		struct Src {
			const char *name;
			std::vector<float> samples;
		} sources[] = {{"two", two}, {"one", one}, {"reese", gen::generate(reese)}};
		for (const Src &src : sources) {
			snap::Snapshot snapshot;
			snap::fromSamples(src.samples, src.name, "repro", &snapshot, NULL);
			for (int v = 0; v < 6; v++) {
				evo::Mutation m = v == 0 ? evo::subtle() : (v == 1 ? evo::moderate() : evo::aggressive());
				m.seed = seeds::derive(0x0123456789ABCDEFULL, seeds::MUTATION, 2, -1, v, 0, -1);
				const char *tag[] = {"subtle", "moderate", "aggressive", "hybrid", "protected", "normalised"};
				if (v == 3) {
					m.hybrid = 0.7f;
					m.hybridType = gen::NEURO;
				}
				if (v == 4) {
					m.protectedHarmonics = {2, 3};
					m.protectedWaves = {0};
					m.preservation = 0.2f;
				}
				if (v == 5) {
					m.gain = evo::Mutation::NORMALISED;
					m.waves = 64;
				}
				evo::Result r;
				std::vector<std::string> problems;
				if (!evo::mutate(snapshot, m, &r, &problems)) {
					fprintf(stderr, "mutation %s/%s refused: %s\n", src.name, tag[v], problems[0].c_str());
					return 1;
				}
				w.addTable(std::string("Mutation/") + src.name + "/" + tag[v], r.table);
			}
		}
		// Milestone 4: whole packs through the bank engine (item 12), so acceptance and retry decisions are compared
		// across platforms too. The default pack, and the same with every bank from one source (mutation and hybrid).
		pak::PackProfile packs[2] = {pak::jungleDnbVol1(), pak::jungleDnbVol1()};
		snap::Library lib;
		snap::Snapshot packSource;
		snap::fromSamples(sourceWaves(), "two", "repro", &packSource, NULL);
		int id = lib.add(packSource);
		for (int b = 0; b < 4; b++) {
			packs[1].banks[b].source = b % 2 ? pak::HYBRID : pak::SOURCE;
			packs[1].banks[b].sourceId = id;
			packs[1].banks[b].tables = 8;
			packs[1].banks[b].exactCounts = false;
			for (pak::Recipe &r : packs[1].banks[b].recipes)
				r.weight = 1.f;
		}
		const char *packName[2] = {"Pack", "SourcePack"};
		for (int k = 0; k < 2; k++) {
			pak::CardImage empty;
			pak::Engine e(packs[k], &lib, empty, pak::Request());
			while (e.step()) {
			}
			for (int b = 0; b < 4; b++)
				for (int s = 0; s < packs[k].banks[b].tables; s++) {
					const pak::CardSlot &slot = e.staged().slots[b][s];
					char name[96];
					snprintf(name, sizeof(name), "%s/%c/%02d%s", packName[k], 'A' + b, s + 1, slot.filled ? "" : "/failed");
					w.addTable(name, slot.filled ? slot.samples : std::vector<float>((size_t)32 * N, 0.f));
				}
		}
	}
#endif
	fclose(w.data);
	fclose(w.manifest);
	printf("%d tables written\n", w.count);
	return 0;
}
