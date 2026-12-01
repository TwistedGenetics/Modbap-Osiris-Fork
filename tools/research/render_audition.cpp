// Audition renders (independent review response 03, M1-2, and Milestone 2 items 5-9).
//
//   render_audition <output folder>
//
// Plays generated tables through a plain wavetable oscillator and writes 48 kHz 16-bit mono WAVs, plus index.txt listing
// every file. Three ways of playing a table:
//   static  one wave held (the middle of the table) for 2 s
//   slow    position swept from the first wave to the last over 6 s
//   fast    position swung back and forth at 2 Hz for 3 s (the kind of fast scan an LFO gives)
// Playback: linear interpolation within a wave and between neighbouring waves; tables here have at most 127 harmonics
// and are played at or below 110 Hz unless stated, so nothing aliases on playback (127 x 110 Hz = 14 kHz).
// Matched gain: every file is scaled to the same RMS (-18 dBFS), so a level difference can't pass for a sound difference;
// the scale applied is listed in index.txt. Files that are compared (v1 against v2 etc.) are rendered identically.
#include "generator.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>

static const int RATE = 48000;
static const int N = 256;
static FILE *indexFile;

static void writeWav(const std::string &path, const std::vector<float> &x) {
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) {
		fprintf(stderr, "can't write %s\n", path.c_str());
		return;
	}
	uint32_t bytes = (uint32_t)x.size() * 2, rate = RATE, byteRate = RATE * 2, fmtSize = 16, riffSize = 36 + bytes;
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

/** `position(t)` gives the table position 0..W-1 at time t (seconds) */
template <class Position>
static std::vector<float> play(const std::vector<float> &table, double hz, double seconds, Position position) {
	int W = (int)table.size() / N;
	std::vector<float> out((size_t)(seconds * RATE));
	double phase = 0.0;
	for (size_t n = 0; n < out.size(); n++) {
		double pos = position((double)n / RATE);
		pos = pos < 0.0 ? 0.0 : (pos > W - 1 ? W - 1 : pos);
		int w0 = (int)floor(pos), w1 = w0 + 1 < W ? w0 + 1 : w0;
		double wf = pos - w0, x = phase * N;
		int i0 = (int)floor(x), i1 = (i0 + 1) % N;
		double f = x - i0;
		double a = table[(size_t)w0 * N + i0] * (1.0 - f) + table[(size_t)w0 * N + i1] * f;
		double b = table[(size_t)w1 * N + i0] * (1.0 - f) + table[(size_t)w1 * N + i1] * f;
		out[n] = (float)(a * (1.0 - wf) + b * wf);
		phase += hz / RATE;
		phase -= floor(phase);
	}
	// 5 ms fades so the files don't click at the ends
	size_t fade = RATE / 200;
	for (size_t n = 0; n < fade && n < out.size(); n++) {
		float g = (float)n / fade;
		out[n] *= g;
		out[out.size() - 1 - n] *= g;
	}
	return out;
}

static void matchAndWrite(const std::string &folder, const std::string &name, std::vector<float> x, const char *what) {
	double sum = 0.0;
	for (float v : x)
		sum += (double)v * v;
	double rms = sqrt(sum / x.size()), target = pow(10.0, -18.0 / 20.0);
	double g = rms > 0.0 ? target / rms : 0.0, peak = 0.0;
	for (float &v : x) {
		v = (float)(v * g);
		peak = fmax(peak, fabs(v));
	}
	writeWav(folder + "/" + name + ".wav", x);
	fprintf(indexFile, "%-44s gain %+6.1f dB  peak %5.1f dBFS  %s\n", (name + ".wav").c_str(), 20.0 * log10(g),
		20.0 * log10(peak), what);
}

/** The three playbacks of one table */
static void renderThree(const std::string &folder, const std::string &name, const gen::Params &p, double hz,
	const std::string &what) {
	std::vector<float> table = gen::generate(p);
	double W = (double)(table.size() / N);
	matchAndWrite(folder, name + "_static", play(table, hz, 2.0, [&](double) { return 0.5 * (W - 1); }),
		(what + ", middle wave held").c_str());
	matchAndWrite(folder, name + "_slow", play(table, hz, 6.0, [&](double t) { return t / 6.0 * (W - 1); }),
		(what + ", slow scan first to last over 6 s").c_str());
	matchAndWrite(folder, name + "_fast", play(table, hz, 3.0, [&](double t) {
		return 0.5 * (W - 1) * (1.0 - cos(2.0 * M_PI * 2.0 * t));
	}), (what + ", fast scan back and forth at 2 Hz").c_str());
}

static void renderSlow(const std::string &folder, const std::string &name, const gen::Params &p, double hz,
	const std::string &what, double seconds = 4.0) {
	std::vector<float> table = gen::generate(p);
	double W = (double)(table.size() / N);
	matchAndWrite(folder, name, play(table, hz, seconds, [&](double t) { return t / seconds * (W - 1); }),
		(what + ", slow scan").c_str());
}

int main(int argc, char **argv) {
	std::string folder = argc > 1 ? argv[1] : ".";
	indexFile = fopen((folder + "/index.txt").c_str(), "w");
	if (!indexFile)
		return 1;
	fprintf(indexFile, "Audition renders, 48 kHz 16-bit mono, every file at -18 dBFS RMS (gain applied is listed).\n"
		"Generated by tools/research/render_audition.cpp. Recipe defaults, seed 427 unless stated.\n\n");

	// M1-2: version 1 against version 2, the four recipes the review named, at 55 Hz (A1)
	fprintf(indexFile, "== M1-2: version 1 against version 2 (55 Hz) ==\n");
	for (gen::Type t : {gen::NEURO, gen::TALKING, gen::REESE, gen::SUB}) {
		for (int version = 1; version <= 2; version++) {
			gen::Params p = gen::defaults(t);
			p.version = version;
			std::string name = std::string("m1_") + gen::typeName(t) + "_v" + std::to_string(version);
			renderThree(folder, name, p, 55.0, std::string(gen::typeName(t)) + " version " + std::to_string(version));
		}
	}

	// Item 5: grit, version 1 against version 2, grit 0 and 1
	fprintf(indexFile, "\n== Item 5: grit (110 Hz) ==\n");
	for (gen::Type t : {gen::HOOVER, gen::STAB, gen::GLASSY}) {
		for (int version = 1; version <= 2; version++) {
			for (float g : {0.f, 1.f}) {
				gen::Params p = gen::defaults(t);
				p.version = version;
				p.grit = g;
				char name[64];
				snprintf(name, sizeof(name), "item5_%s_v%d_grit%d", gen::typeName(t), version, (int)g);
				char what[96];
				snprintf(what, sizeof(what), "%s version %d grit %.0f", gen::typeName(t), version, g);
				renderSlow(folder, name, p, 110.0, what);
			}
		}
	}

	// Item 6: Sync at grit 0 (the table's own aliasing in version 1, about -44 to -60 dBFS: subtle, heard best as a
	// faint inharmonic shimmer during the scan), then the square slave through grit 0.5, where version 1 goes silent
	fprintf(indexFile, "\n== Item 6: hard sync (110 Hz) ==\n");
	for (int version = 1; version <= 2; version++) {
		gen::Params p = gen::defaults(gen::SYNC);
		p.version = version;
		p.grit = 0.f;
		renderSlow(folder, "item6_Sync_v" + std::to_string(version) + "_grit0", p, 110.0,
			"Sync grit 0, version " + std::to_string(version));
	}
	{
		// Seeds whose slave is the square: version 1 Sync tables at grit 0.5 are near-silent before normalisation
		uint32_t seed = 0;
		for (uint32_t s = 1; s < 200 && !seed; s++) {
			gen::Params p = gen::defaults(gen::SYNC);
			p.seed = s;
			p.grit = 0.5f;
			std::vector<float> a = gen::generate(p);
			p.grit = 0.45f;
			std::vector<float> b = gen::generate(p);
			double d = 0.0;
			for (size_t i = 0; i < a.size(); i++)
				d = fmax(d, fabs(a[i] - b[i]));
			if (d > 1.0)
				seed = s;
		}
		for (int version = 1; version <= 2; version++) {
			gen::Params p = gen::defaults(gen::SYNC);
			p.version = version;
			p.seed = seed;
			p.grit = 0.5f;
			renderSlow(folder, "item6_SyncSquare_v" + std::to_string(version) + "_grit050", p, 110.0,
				"Sync, square slave (seed " + std::to_string(seed) + "), grit 0.5, version " + std::to_string(version));
		}
	}

	// Item 7: bandwidth profiles on a bright Hoover, played at the highest note each one suits at 48 kHz
	fprintf(indexFile, "\n== Item 7: bandwidth profiles (each at its highest alias-free note at 48 kHz) ==\n");
	for (int limit : gen::BANDWIDTH_PROFILES) {
		gen::Params p = gen::defaults(gen::HOOVER);
		p.version = 2;
		p.brightness = 1.f;
		p.bandwidth = limit;
		double hz = 24000.0 / limit;
		renderSlow(folder, "item7_Hoover_bw" + std::to_string(limit), p, hz,
			"Hoover brightness 1, " + std::to_string(limit) + " harmonics, " + std::to_string((int)hz) + " Hz");
	}
	{
		// And the reason for profiles: the full table at the 16-harmonic profile's note aliases on playback
		gen::Params p = gen::defaults(gen::HOOVER);
		p.version = 2;
		p.brightness = 1.f;
		renderSlow(folder, "item7_Hoover_bw127_at1500Hz", p, 1500.0,
			"Hoover brightness 1, all 127 harmonics at 1500 Hz (aliases on playback, for comparison)");
	}

	// Item 8: normalisation modes, Neuro at full movement (levels vary most)
	fprintf(indexFile, "\n== Item 8: normalisation (Neuro, movement 1, 55 Hz). Matched RMS over the file, so what differs is\n"
		"how the level moves across the scan ==\n");
	for (int m = 0; m < gen::NORM_COUNT; m++) {
		gen::Params p = gen::defaults(gen::NEURO);
		p.version = 2;
		p.movement = 1.f;
		p.normalise = (gen::Normalise)m;
		std::string mode = gen::normaliseName((gen::Normalise)m);
		std::string tag = mode;
		for (char &c : tag)
			c = c == ' ' ? '_' : c;
		renderSlow(folder, "item8_Neuro_" + tag, p, 55.0, "Neuro movement 1, normalise " + mode, 6.0);
	}

	// Item 9: fundamental floor, Neuro and Wobble (their thinnest waves have 20-22% of their energy in the fundamental)
	fprintf(indexFile, "\n== Item 9: fundamental floor (55 Hz) ==\n");
	for (gen::Type t : {gen::NEURO, gen::WOBBLE}) {
		for (float floor : {0.f, 0.4f}) {
			gen::Params p = gen::defaults(t);
			p.version = 2;
			p.fundamentalFloor = floor;
			char name[64], what[96];
			snprintf(name, sizeof(name), "item9_%s_floor%02d", gen::typeName(t), (int)lroundf(floor * 100));
			snprintf(what, sizeof(what), "%s, fundamental floor %s", gen::typeName(t), floor > 0.f ? "0.4" : "off");
			renderSlow(folder, name, p, 55.0, what, 6.0);
		}
	}
	fclose(indexFile);
	return 0;
}
