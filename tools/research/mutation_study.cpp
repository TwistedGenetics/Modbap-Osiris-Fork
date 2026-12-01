// Source mutation measurements and audition renders (Milestone 3, item 11; review response 04 M2-1).
//
//   mutation_study [audio folder]
//
// Sources (all distributed with this repository under its GPL licence, or generated):
//   analogue  catalog/01Analog: MOTM-300 saw, square and triangle (low), three single-cycle waves
//   fm        catalog/02FM: sine FM 1, 2, 3 and 5, four waves
//   reese     a version 2 Reese table (32 waves), seed 427
//   complex   banks/ROM A.wav, waves 1-32 (the imported factory bank shipped with the original editor)
//
// 1. For each source and each preset (subtle, moderate, aggressive), seed 1: how far the table moves from the source,
//    how smooth it scans, how steady the fundamental is, its level against the source, any notices, and the time taken.
// 2. Continuity under continuous setting changes (M2-1: are discontinuities a problem for mutation and evolution?):
//    each operation's strength, preservation and hybrid swept 0..1 in 200 steps on the moderate preset; steps larger
//    than 0.25 (tables peak near full scale) and the median step.
// With an audio folder, also writes 48 kHz WAVs of each source and its three mutations (slow scan, 55 or 110 Hz,
// matched to -18 dBFS RMS) and an index.
#include "mutation.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

static const int N = 256;

/** 16-bit mono PCM WAV, whole file */
static std::vector<float> readWav(const std::string &path) {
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

static void harmonics(const float *y, double *amp, double *ph) {
	for (int k = 1; k < 128; k++) {
		double re = 0.0, im = 0.0;
		for (int n = 0; n < N; n++) {
			re += y[n] * cos(2.0 * M_PI * k * n / N);
			im -= y[n] * sin(2.0 * M_PI * k * n / N);
		}
		amp[k] = 2.0 * sqrt(re * re + im * im) / N;
		ph[k] = atan2(im, re);
	}
}

static double shapeDistance(const float *a, const float *b) {
	double A[128], B[128], p[128], ea = 1e-30, eb = 1e-30, s = 0.0;
	harmonics(a, A, p);
	harmonics(b, B, p);
	for (int k = 1; k < 128; k++) {
		ea += A[k] * A[k];
		eb += B[k] * B[k];
	}
	for (int k = 1; k < 128; k++)
		s += fabs(A[k] / sqrt(ea) - B[k] / sqrt(eb));
	return s;
}

static double rms(const float *y) {
	double s = 0.0;
	for (int i = 0; i < N; i++)
		s += (double)y[i] * y[i];
	return sqrt(s / N);
}

// ---------------------------------------------------------------------------------------------------------------------
// Audio (as render_audition.cpp)

static void writeWav(const std::string &path, const std::vector<float> &x) {
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	uint32_t bytes = (uint32_t)x.size() * 2, rate = 48000, byteRate = 96000, fmtSize = 16, riffSize = 36 + bytes;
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
	for (float v : x) {
		double s = v * 32767.0;
		int16_t i = (int16_t)lrint(s > 32767.0 ? 32767.0 : (s < -32768.0 ? -32768.0 : s));
		fwrite(&i, 2, 1, f);
	}
	fclose(f);
}

static void render(const std::string &folder, FILE *index, const std::string &name, const std::vector<float> &table,
	double hz, const std::string &what) {
	const int RATE = 48000;
	const double seconds = 6.0;
	int W = (int)table.size() / N;
	std::vector<float> out((size_t)(seconds * RATE));
	double phase = 0.0, sum = 0.0;
	for (size_t n = 0; n < out.size(); n++) {
		double pos = (double)n / out.size() * (W - 1);
		int w0 = (int)floor(pos), w1 = w0 + 1 < W ? w0 + 1 : w0;
		double wf = pos - w0, x = phase * N;
		int i0 = (int)floor(x), i1 = (i0 + 1) % N;
		double f = x - i0;
		double a = table[(size_t)w0 * N + i0] * (1.0 - f) + table[(size_t)w0 * N + i1] * f;
		double b = table[(size_t)w1 * N + i0] * (1.0 - f) + table[(size_t)w1 * N + i1] * f;
		out[n] = (float)(a * (1.0 - wf) + b * wf);
		sum += (double)out[n] * out[n];
		phase += hz / RATE;
		phase -= floor(phase);
	}
	double g = pow(10.0, -18.0 / 20.0) / sqrt(sum / out.size()), peak = 0.0;
	size_t fade = RATE / 200;
	for (size_t n = 0; n < out.size(); n++) {
		double e = n < fade ? (double)n / fade : (n >= out.size() - fade ? (double)(out.size() - 1 - n) / fade : 1.0);
		out[n] = (float)(out[n] * g * e);
		peak = fmax(peak, fabs(out[n]));
	}
	writeWav(folder + "/" + name + ".wav", out);
	fprintf(index, "%-34s gain %+6.1f dB  peak %5.1f dBFS  %s\n", (name + ".wav").c_str(), 20.0 * log10(g),
		20.0 * log10(peak), what.c_str());
}

// ---------------------------------------------------------------------------------------------------------------------

struct Source {
	const char *name;
	snap::Snapshot snapshot;
	double hz;
};

int main(int argc, char **argv) {
	std::vector<Source> sources;
	auto add = [&](const char *name, const std::vector<float> &samples, double hz) {
		snap::Snapshot s;
		std::vector<snap::Issue> issues;
		if (samples.empty() || !snap::fromSamples(samples, name, "study", &s, &issues)) {
			printf("%s: source not available\n", name);
			return;
		}
		sources.push_back(Source{name, s, hz});
	};
	std::vector<float> analogue, fm;
	for (const char *f : {"catalog/01Analog/04MOTM-300 Saw Low.wav", "catalog/01Analog/06MOTM-300 Square Low.wav",
		     "catalog/01Analog/02MOTM-300 Tri Low.wav"}) {
		std::vector<float> w = readWav(f);
		if (w.size() == (size_t)N)
			analogue.insert(analogue.end(), w.begin(), w.end());
	}
	for (const char *f : {"catalog/02FM/00Sine FM 1.wav", "catalog/02FM/01Sine FM 2.wav", "catalog/02FM/02Sine FM 3.wav",
		     "catalog/02FM/03Sine FM 5.wav"}) {
		std::vector<float> w = readWav(f);
		if (w.size() == (size_t)N)
			fm.insert(fm.end(), w.begin(), w.end());
	}
	gen::Params reese = gen::defaults(gen::REESE);
	reese.version = 2;
	std::vector<float> rom = readWav("banks/ROM A.wav");
	if (rom.size() >= (size_t)32 * N)
		rom.resize((size_t)32 * N);
	add("analogue", analogue, 110.0);
	add("fm", fm, 110.0);
	add("reese", gen::generate(reese), 55.0);
	add("complex", rom, 110.0);

	const char *presetName[3] = {"subtle", "moderate", "aggressive"};
	evo::Mutation presets[3] = {evo::subtle(), evo::moderate(), evo::aggressive()};

	printf("== 1. Presets on each source (seed 1, 32 waves) ==\n");
	printf("%-9s %-10s %9s %9s %13s %11s %10s %8s  %s\n", "source", "preset", "from src", "max from", "neighbour",
		"fund range", "RMS vs src", "ms", "notices");
	FILE *index = NULL;
	std::string folder = argc > 1 ? argv[1] : "";
	if (!folder.empty()) {
		index = fopen((folder + "/index.txt").c_str(), "w");
		fprintf(index, "Source mutation renders, 48 kHz 16-bit mono, slow scan over 6 s, matched to -18 dBFS RMS.\n"
			"Generated by tools/research/mutation_study.cpp. Seed 1, 32 waves. The _source file is the source itself\n"
			"(preservation 1: its waves placed across the table, spectral morph between them).\n\n");
	}
	for (const Source &src : sources) {
		evo::Mutation keep;
		keep.preservation = 1.f;
		evo::Result base;
		std::vector<std::string> problems;
		evo::mutate(src.snapshot, keep, &base, &problems);
		double baseFundLo = 1e9, baseFundHi = -1e9, baseNeighbour = 0.0;
		for (int w = 0; w < 32; w++) {
			if (w)
				baseNeighbour = fmax(baseNeighbour, shapeDistance(&base.table[(size_t)(w - 1) * N], &base.table[(size_t)w * N]));
			double a[128], p[128];
			harmonics(&base.table[(size_t)w * N], a, p);
			baseFundLo = fmin(baseFundLo, 20.0 * log10(a[1] + 1e-12));
			baseFundHi = fmax(baseFundHi, 20.0 * log10(a[1] + 1e-12));
		}
		if (index)
			render(folder, index, std::string(src.name) + "_source", base.table, src.hz,
				std::string(src.name) + " source (" + std::to_string(src.snapshot.count()) + " waves)");
		for (int i = 0; i < 3; i++) {
			evo::Mutation m = presets[i];
			m.seed = 1;
			evo::Result r;
			problems.clear();
			auto t0 = std::chrono::steady_clock::now();
			bool ok = evo::mutate(src.snapshot, m, &r, &problems);
			double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			if (!ok) {
				printf("%-9s %-10s refused: %s\n", src.name, presetName[i], problems[0].c_str());
				continue;
			}
			double mean = 0.0, most = 0.0, neighbour = 0.0, fundLo = 1e9, fundHi = -1e9, level = 0.0;
			for (int w = 0; w < 32; w++) {
				const float *y = &r.table[(size_t)w * N], *b = &base.table[(size_t)w * N];
				double d = shapeDistance(y, b);
				mean += d / 32;
				most = fmax(most, d);
				if (w)
					neighbour = fmax(neighbour, shapeDistance(&r.table[(size_t)(w - 1) * N], y));
				double a[128], p[128];
				harmonics(y, a, p);
				fundLo = fmin(fundLo, 20.0 * log10(a[1] + 1e-12));
				fundHi = fmax(fundHi, 20.0 * log10(a[1] + 1e-12));
				level = fmax(level, fabs(20.0 * log10((rms(y) + 1e-12) / (rms(b) + 1e-12))));
			}
			printf("%-9s %-10s %9.3f %9.3f %6.3f/%6.3f %5.2f/%5.2f %10.2f %8.1f  %s\n", src.name, presetName[i], mean,
				most, neighbour, baseNeighbour, fundHi - fundLo, baseFundHi - baseFundLo, level, ms,
				r.notices.empty() ? "" : r.notices[0].c_str());
			if (index)
				render(folder, index, std::string(src.name) + "_" + presetName[i], r.table, src.hz,
					std::string(src.name) + ", " + presetName[i] + " mutation");
		}
	}
	if (index && !sources.empty()) {
		// Hybrid synthesis: the analogue source turning into a version 2 Neuro across the table
		evo::Mutation h = evo::subtle();
		h.seed = 1;
		h.hybrid = 1.f;
		h.hybridType = gen::NEURO;
		h.movement = 1.f;
		h.preservation = 0.f;
		evo::Result r;
		std::vector<std::string> problems;
		if (evo::mutate(sources[0].snapshot, h, &r, &problems))
			render(folder, index, "analogue_hybrid_neuro", r.table, 55.0,
				"analogue source, subtle mutation, hybrid into a version 2 Neuro across the table (55 Hz)");
	}
	printf("(from src: mean shape distance from the source table; neighbour: largest shape distance between neighbouring\n"
		"waves, mutated/source; fund range: fundamental level range across the table, dB, mutated/source; RMS vs src:\n"
		"largest wave RMS change, dB; ms: one table, this machine, one thread)\n");
	if (index)
		fclose(index);

	printf("\n== 2. Continuity: settings swept 0..1 in 200 steps (moderate preset, seed 1): steps > 0.25 (median) ==\n");
	const char *names[] = {"amplitude", "phase", "envelope", "tilt", "addRemove", "formant", "nonlinear", "movement",
		"hybrid", "preservation"};
	printf("%-13s", "setting");
	for (const Source &src : sources)
		printf(" %16s", src.name);
	printf("\n");
	for (int op = 0; op < 10; op++) {
		printf("%-13s", names[op]);
		for (const Source &src : sources) {
			std::vector<float> prev;
			std::vector<double> steps;
			int big = 0;
			for (int i = 0; i <= 200; i++) {
				evo::Mutation m = evo::moderate();
				m.seed = 1;
				float *f[] = {&m.amplitude, &m.phase, &m.envelope, &m.tilt, &m.addRemove, &m.formant, &m.nonlinear,
					&m.movement, &m.hybrid, &m.preservation};
				*f[op] = i / 200.f;
				evo::Result r;
				std::vector<std::string> problems;
				if (!evo::mutate(src.snapshot, m, &r, &problems))
					continue;
				if (!prev.empty()) {
					double s = 0.0;
					for (size_t j = 0; j < prev.size(); j++)
						s = fmax(s, fabs((double)prev[j] - r.table[j]));
					steps.push_back(s);
					big += s > 0.25;
				}
				prev = r.table;
			}
			std::sort(steps.begin(), steps.end());
			printf("    %4d (%.4f)", big, steps.empty() ? 0.0 : steps[steps.size() / 2]);
		}
		printf("\n");
	}
	return 0;
}
