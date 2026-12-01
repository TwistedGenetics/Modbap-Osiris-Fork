// WavPak engine measurements and example packs (Milestone 4: items 12-14, review response 05).
//
//   pack_study [output folder]
//
// 1. Near-duplicate calibration: for every recipe, the similarity score and phase-aligned correlation between
//    (a) a table and the same table with its brightness, movement and grit nudged by 0.02 (same seed): what a
//        near-duplicate looks like by construction;
//    (b) two tables of the same recipe from different seeds and parameters across the recipe's ranges: distinct.
//    The default threshold is chosen between the two distributions (ALGORITHMS.md section 13).
// 2. Full-pack performance (128 tables): random synthesis (the default pack), source mutation only, hybrid, the
//    default pack with diversity rejection off (analysis still runs) and with a demanding threshold (many retries).
//    Total time, time per candidate, the longest single step (the UI's slice budget), candidates and failures.
// 3. Diversity of the default pack: per bank, the nearest-neighbour score, and spread of centroid, odd/even balance,
//    fundamental share and spectral evolution across its tables.
// 4. With an output folder: example WavPaks written as an Osiris card (Osiris/A..D, 16-bit 44.1 kHz WAV, names as the
//    card exporter makes them) with each table's provenance and the generation statistics, for independent review.
#include "osiriscard.hpp"
#include "wavpak.hpp"
#include "seeds.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

static const int N = 256;

static double pct(std::vector<double> v, double p) {
	if (v.empty())
		return NAN;
	std::sort(v.begin(), v.end());
	return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))];
}

static std::vector<float> readWav16(const std::string &path) {
	std::vector<float> out;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return out;
	char id[4];
	uint32_t size;
	fseek(f, 12, SEEK_SET);
	while (fread(id, 1, 4, f) == 4 && fread(&size, 4, 1, f) == 1) {
		if (!memcmp(id, "data", 4)) {
			std::vector<int16_t> s(size / 2);
			if (fread(s.data(), 2, s.size(), f) == s.size())
				for (int16_t v : s)
					out.push_back(v / 32768.f);
			break;
		}
		fseek(f, size + (size & 1), SEEK_CUR);
	}
	fclose(f);
	return out;
}

static void writeWav(const std::string &path, const std::vector<float> &x) {
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	uint32_t bytes = (uint32_t)x.size() * 2, rate = 44100, byteRate = 88200, fmtSize = 16, riffSize = 36 + bytes;
	uint16_t pcm = 1, channels = 1, align = 2, bits = 16;
	fwrite("RIFF", 1, 4, f);
	fwrite(&riffSize, 4, 1, f);
	fwrite("WAVEfmt ", 1, 8, f);
	fwrite(&fmtSize, 4, 1, f);
	fwrite(&pcm, 2, 1, f);
	fwrite(&channels, 2, 1, f);
	fwrite(&rate, 4, 1, f);
	fwrite(&byteRate, 4, 1, f);
	fwrite(&align, 2, 1, f);
	fwrite(&bits, 2, 1, f);
	fwrite("data", 1, 4, f);
	fwrite(&bytes, 4, 1, f);
	for (int16_t v : qa::canonicalPcm(x))
		fwrite(&v, 2, 1, f);
	fclose(f);
}

struct Run {
	double ms = 0.0, worstStepMs = 0.0;
	std::vector<double> steps;
	pak::Stats stats;
	pak::CardImage card;
};

static Run generate(const pak::PackProfile &p, const snap::Library *lib) {
	Run r;
	pak::CardImage empty;
	auto t0 = std::chrono::steady_clock::now();
	pak::Engine e(p, lib, empty, pak::Request());
	for (const std::string &x : e.problems())
		printf("  problem: %s\n", x.c_str());
	for (;;) {
		auto s0 = std::chrono::steady_clock::now();
		bool more = e.step();
		double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count();
		r.worstStepMs = std::max(r.worstStepMs, ms);
		r.steps.push_back(ms);
		if (!more)
			break;
	}
	r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	r.stats = e.stats();
	r.card = e.staged();
	return r;
}

static void report(const char *what, const Run &r) {
	const pak::Stats &s = r.stats;
	printf("%-34s %6.0f ms %5.2f ms/cand  step p50 %4.1f p99 %4.1f max %4.1f ms  cand %4d  accepted %3d  failed %2d  "
		"rejected %3d (exact %d, near %d, invalid %d)\n", what, r.ms, r.ms / std::max(1, s.candidates), pct(r.steps, 0.5),
		pct(r.steps, 0.99), r.worstStepMs,
		s.candidates, s.accepted, s.failed, s.rejected, s.exactDuplicates, s.nearDuplicates, s.invalid);
}

static void writePack(const std::string &root, const std::string &name, const pak::PackProfile &p, const Run &r) {
	std::string dir = root + "/" + name;
	mkdir(dir.c_str(), 0755);
	mkdir((dir + "/Osiris").c_str(), 0755);
	FILE *prov = fopen((dir + "/provenance.txt").c_str(), "w");
	for (int b = 0; b < pak::BANKS; b++) {
		std::string bank = dir + "/Osiris/" + std::string(1, osiris::bankLetter(b));
		mkdir(bank.c_str(), 0755);
		for (int s = 0; s < pak::SLOTS; s++) {
			const pak::CardSlot &slot = r.card.slots[b][s];
			if (!slot.filled)
				continue;
			std::string file = osiris::fileName(b, name, slot.name, s + 1, false);
			writeWav(bank + "/" + file, slot.samples);
			fprintf(prov, "%s\t%s\t%s\n", file.c_str(), slot.name.c_str(), slot.provenance.c_str());
		}
	}
	fclose(prov);
	FILE *st = fopen((dir + "/statistics.txt").c_str(), "w");
	const pak::Stats &s = r.stats;
	fprintf(st, "Pack: %s\nMaster seed: %s\nGenerator version: %d\nRequested %d, accepted %d, failed %d\n"
		"Candidates %d, rejected %d (exact duplicates %d, near-duplicates %d, invalid %d), retries %d\n"
		"Generation time %.0f ms (this machine, one thread)\n\n", p.name.c_str(), seeds::toHex(s.masterSeed).c_str(),
		s.version, s.requested, s.accepted, s.failed, s.candidates, s.rejected, s.exactDuplicates, s.nearDuplicates,
		s.invalid, s.retries, r.ms);
	for (int b = 0; b < pak::BANKS; b++) {
		const pak::BankStats &k = s.bank[b];
		fprintf(st, "Bank %c (%s): requested %d, accepted %d, failed %d, candidates %d, source tables %d\n  recipes:",
			'A' + b, p.banks[b].name.c_str(), k.requested, k.accepted, k.failed, k.candidates, k.sourceTables);
		for (int t = 0; t < gen::TYPE_COUNT; t++)
			if (k.recipeCounts[t])
				fprintf(st, " %s %d", gen::typeName((gen::Type)t), k.recipeCounts[t]);
		fprintf(st, "\n  mean distance to the nearest other table in the bank (diagnostic): %.3f\n", k.nearestScoreMean);
	}
	fprintf(st, "\nWarnings:\n");
	for (const std::string &w : s.warnings)
		fprintf(st, "  %s\n", w.c_str());
	fprintf(st, "\nProfile:\n%s", pak::saveProfile(p).c_str());
	fclose(st);
}

int main(int argc, char **argv) {
	std::string out = argc > 1 ? argv[1] : "";

	printf("== 1. Near-duplicate calibration (score; aligned correlation) ==\n");
	printf("%-9s %28s %34s\n", "", "nudged 0.02 (near): p50 / p95", "distinct seeds: p1 / p5 / p50");
	std::vector<double> allNear, allFar, nearCorr, farCorr;
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		pak::Recipe r = pak::recipeDefaults((gen::Type)t);
		std::vector<double> nearS, farS;
		for (int i = 0; i < 30; i++) {
			double u[3] = {(i * 0.618034) - floor(i * 0.618034), (i * 0.414214) - floor(i * 0.414214),
				(i * 0.732051) - floor(i * 0.732051)};
			gen::Params a = gen::defaults((gen::Type)t);
			a.version = 2;
			a.brightness = r.brightness.lo + (r.brightness.hi - r.brightness.lo) * (float)u[0];
			a.movement = r.movement.lo + (r.movement.hi - r.movement.lo) * (float)u[1];
			a.grit = r.grit.lo + (r.grit.hi - r.grit.lo) * (float)u[2];
			a.keyframes = (r.keyMin + r.keyMax) / 2;
			a.setSeed64(seeds::derive(1, seeds::SYNTH, 2, 0, i, 0, t));
			gen::Params n = a;
			n.brightness = std::min(1.f, n.brightness + 0.02f);
			n.movement = std::min(1.f, n.movement + 0.02f);
			n.grit = std::min(1.f, n.grit + 0.02f);
			gen::Params d = a;
			d.setSeed64(seeds::derive(2, seeds::SYNTH, 2, 0, i, 0, t));
			double v = (i * 0.381966) - floor(i * 0.381966);
			d.brightness = r.brightness.lo + (r.brightness.hi - r.brightness.lo) * (float)v;
			qa::Features fa = qa::analyse(gen::generate(a));
			qa::Similarity sn = qa::compare(fa, qa::analyse(gen::generate(n)));
			qa::Similarity sd = qa::compare(fa, qa::analyse(gen::generate(d)));
			nearS.push_back(sn.score);
			farS.push_back(sd.score);
			nearCorr.push_back(sn.correlation);
			farCorr.push_back(sd.correlation);
		}
		allNear.insert(allNear.end(), nearS.begin(), nearS.end());
		allFar.insert(allFar.end(), farS.begin(), farS.end());
		printf("%-9s %18.3f / %.3f %22.3f / %.3f / %.3f\n", gen::typeName((gen::Type)t), pct(nearS, 0.5),
			pct(nearS, 0.95), pct(farS, 0.01), pct(farS, 0.05), pct(farS, 0.5));
	}
	printf("all       %18.3f / %.3f %22.3f / %.3f / %.3f\n", pct(allNear, 0.5), pct(allNear, 0.95), pct(allFar, 0.01),
		pct(allFar, 0.05), pct(allFar, 0.5));
	printf("aligned correlation: nudged p5 %.3f, distinct p50 %.3f p95 %.3f\n", pct(nearCorr, 0.05), pct(farCorr, 0.5),
		pct(farCorr, 0.95));
	for (double th : {0.03, 0.05, 0.08}) {
		int caught = 0, wrong = 0;
		for (size_t i = 0; i < allNear.size(); i++)
			caught += allNear[i] < th;
		for (double x : allFar)
			wrong += x < th;
		printf("threshold %.2f: catches %.0f%% of nudged pairs, flags %.1f%% of distinct pairs\n", th,
			100.0 * caught / allNear.size(), 100.0 * wrong / allFar.size());
	}

	printf("\n== 2. Full pack (128 tables), one thread ==\n");
	snap::Library lib;
	std::vector<float> analogue;
	for (const char *f : {"catalog/01Analog/04MOTM-300 Saw Low.wav", "catalog/01Analog/06MOTM-300 Square Low.wav",
		     "catalog/01Analog/02MOTM-300 Tri Low.wav"}) {
		std::vector<float> w = readWav16(f);
		if (w.size() == (size_t)N)
			analogue.insert(analogue.end(), w.begin(), w.end());
	}
	snap::Snapshot src;
	std::vector<snap::Issue> issues;
	if (!snap::fromSamples(analogue, "Analogue", "catalog/01Analog", &src, &issues)) {
		printf("analogue source missing (run from the repository root)\n");
		return 1;
	}
	int sid = lib.add(src);
	std::vector<float> rom = readWav16("banks/ROM A.wav");
	if (rom.size() > (size_t)32 * N)
		rom.resize((size_t)32 * N);
	snap::Snapshot romSrc;
	snap::fromSamples(rom, "ROM_A", "banks/ROM A.wav", &romSrc, &issues);
	int romId = lib.add(romSrc);
	gen::Params reese = gen::defaults(gen::REESE);
	reese.version = 2;
	snap::Snapshot reeseSrc, bellSrc;
	snap::fromSamples(gen::generate(reese), "Reese", "generator", &reeseSrc, &issues);
	gen::Params bell = gen::defaults(gen::BELL);
	bell.version = 2;
	bell.waves = 16;
	std::vector<float> bellT = gen::generate(bell);
	bellT.resize(4 * N); // four waves, as a captured range would be
	snap::fromSamples(bellT, "Bell_range", "generator", &bellSrc, &issues);
	int reeseId = lib.add(reeseSrc), bellId = lib.add(bellSrc);

	pak::PackProfile def = pak::jungleDnbVol1();
	Run synth = generate(def, nullptr);
	report("random synthesis (default pack)", synth);

	pak::PackProfile mut = def;
	mut.name = "One source";
	for (pak::BankProfile &b : mut.banks) {
		b.source = pak::SOURCE;
		b.sourceId = sid;
	}
	mut.banks[0].mutation = pak::SUBTLE;
	mut.banks[2].mutation = pak::AGGRESSIVE;
	Run mutation = generate(mut, &lib);
	report("source mutation only (one source)", mutation);

	pak::PackProfile hyb = def;
	hyb.name = "Hybrid";
	for (pak::BankProfile &b : hyb.banks) {
		b.source = pak::HYBRID;
		b.sourceId = sid;
	}
	Run hybrid = generate(hyb, &lib);
	report("hybrid (one source, bank recipes)", hybrid);

	pak::PackProfile mixed = def;
	mixed.name = "Four sources";
	int ids[4] = {reeseId, sid, bellId, romId};
	for (int b = 0; b < 4; b++)
		mixed.banks[b].sourceId = ids[b];
	mixed.banks[0].source = pak::MIXED;
	mixed.banks[0].sourceCount = 12;
	mixed.banks[0].recipes = {pak::recipeDefaults(gen::NEURO), pak::recipeDefaults(gen::TALKING), pak::recipeDefaults(gen::SUB)};
	mixed.banks[0].recipes[0].count = 8;
	mixed.banks[0].recipes[1].count = 8;
	mixed.banks[0].recipes[2].count = 4;
	mixed.banks[1].source = pak::HYBRID;
	mixed.banks[2].source = pak::SOURCE;
	mixed.banks[2].mutation = pak::AGGRESSIVE;
	mixed.banks[3].source = pak::SOURCE;
	mixed.banks[3].mutation = pak::SUBTLE;
	Run four = generate(mixed, &lib);
	report("four sources, mixed modes", four);

	pak::PackProfile off = def;
	for (pak::BankProfile &b : off.banks)
		b.diversity.rejectExact = b.diversity.rejectNear = false;
	Run noDiv = generate(off, nullptr);
	report("default, diversity rejection off", noDiv);

	pak::PackProfile hard = def;
	for (pak::BankProfile &b : hard.banks)
		b.diversity.nearScore = 0.25;
	Run strict = generate(hard, nullptr);
	report("default, demanding threshold 0.25", strict);

	printf("\n== 3. Diversity of the default pack (per bank, across its tables) ==\n");
	printf("%-24s %22s %16s %16s %16s %16s\n", "bank", "nearest: min/p10/p50", "centroid p10-p90", "odd/even dB",
		"fund share", "evolution");
	for (int b = 0; b < 4; b++) {
		std::vector<qa::Features> fs;
		for (int s = 0; s < 32; s++)
			if (synth.card.slots[b][s].filled)
				fs.push_back(qa::analyse(synth.card.slots[b][s].samples));
		std::vector<double> nearest, cen, oe, fund, evo;
		for (size_t i = 0; i < fs.size(); i++) {
			double m = 1e9;
			for (size_t j = 0; j < fs.size(); j++)
				if (i != j)
					m = std::min(m, qa::compare(fs[i], fs[j]).score);
			nearest.push_back(m);
			cen.push_back(fs[i].centroid);
			oe.push_back(fs[i].oddEvenDb);
			fund.push_back(fs[i].fundShareMean);
			evo.push_back(fs[i].evolution);
		}
		printf("%-24s %6.3f/%6.3f/%6.3f %7.1f - %6.1f %7.1f - %6.1f %7.2f - %6.2f %7.3f - %6.3f\n",
			def.banks[b].name.c_str(), pct(nearest, 0.0), pct(nearest, 0.1), pct(nearest, 0.5), pct(cen, 0.1),
			pct(cen, 0.9), pct(oe, 0.1), pct(oe, 0.9), pct(fund, 0.1), pct(fund, 0.9), pct(evo, 0.1), pct(evo, 0.9));
	}
	printf("\nWarnings, default pack:\n");
	for (const std::string &w : synth.stats.warnings)
		printf("  %s\n", w.c_str());

	if (!out.empty()) {
		mkdir(out.c_str(), 0755);
		writePack(out, "TG_Jungle_DnB_Vol1", def, synth);
		writePack(out, "One_Source_Analogue", mut, mutation);
		writePack(out, "Four_Sources_Mixed", mixed, four);
		printf("\nExample packs written to %s\n", out.c_str());
	}
	return 0;
}
