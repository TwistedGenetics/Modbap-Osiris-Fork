// Osiris DSP-Lab validation fixture package (WavPak Phase 1, Milestone 6, item 18).
//
//   make_fixtures <output folder> [--platform <label>]
//
// Writes an independent, reproducible set of test tables for an external validation system (Twisted Genetics
// DSP-Lab), with a machine-readable manifest (manifest.json) recording for every fixture: what it is, where it came
// from, every parameter and seed, the algorithm versions, the measurements it must give, the tolerances, and whether
// it is valid audio (positive) or a deliberately broken control (negative) and which defects it must be found to have.
//
// Every measurement is defined in tools/fixtures/FIXTURES.md and computed here from the exported 16-bit PCM (so an
// independent implementation reading the WAV can compute the same numbers); tools/fixtures/validate_fixtures.py is one
// such independent implementation (numpy), used by CI to check the package and its negative controls.
//
// Nothing here changes the generator: it calls the same code the app and the WavPak engine call.

#include "generator.hpp"
#include "mutation.hpp"
#include "quality.hpp"
#include "seeds.hpp"
#include "snapshot.hpp"
#include "wavpak.hpp"
#include "wavpak_session.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

static const int N = 256;
static const int WAVES = 32;
static const char *PACKAGE_VERSION = "1";

// ---------------------------------------------------------------------------------------------------------------------
// SHA-256 (FIPS 180-4), for the manifest's file hashes

namespace sha {
static const uint32_t K[64] = {0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
	0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
	0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138,
	0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70,
	0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
	0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa,
	0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
static uint32_t rotr(uint32_t x, int n) {
	return (x >> n) | (x << (32 - n));
}
std::string hex(const std::string &data) {
	uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
	std::string m = data;
	uint64_t bits = (uint64_t)data.size() * 8;
	m += (char)0x80;
	while (m.size() % 64 != 56)
		m += (char)0;
	for (int i = 7; i >= 0; i--)
		m += (char)(bits >> (8 * i));
	for (size_t off = 0; off < m.size(); off += 64) {
		uint32_t w[64];
		for (int i = 0; i < 16; i++)
			w[i] = (uint32_t)(uint8_t)m[off + 4 * i] << 24 | (uint32_t)(uint8_t)m[off + 4 * i + 1] << 16 |
				(uint32_t)(uint8_t)m[off + 4 * i + 2] << 8 | (uint32_t)(uint8_t)m[off + 4 * i + 3];
		for (int i = 16; i < 64; i++) {
			uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
			uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
		for (int i = 0; i < 64; i++) {
			uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25), ch = (e & f) ^ (~e & g);
			uint32_t t1 = hh + S1 + ch + K[i] + w[i];
			uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22), maj = (a & b) ^ (a & c) ^ (b & c);
			uint32_t t2 = S0 + maj;
			hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
		}
		h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
	}
	char out[65];
	for (int i = 0; i < 8; i++)
		snprintf(out + 8 * i, 9, "%08x", h[i]);
	return out;
}
} // namespace sha

// ---------------------------------------------------------------------------------------------------------------------
// JSON (written by hand: the manifest needs only objects, arrays, strings and numbers)

static std::string jstr(const std::string &s) {
	std::string o = "\"";
	for (char c : s) {
		if (c == '"' || c == '\\')
			o += '\\', o += c;
		else if ((unsigned char)c < 0x20) {
			char t[8];
			snprintf(t, sizeof(t), "\\u%04x", c);
			o += t;
		}
		else
			o += c;
	}
	return o + "\"";
}
static std::string jnum(double v) {
	if (!(v == v))
		return "null";
	char t[40];
	snprintf(t, sizeof(t), "%.17g", v);
	return t;
}
struct J {
	std::vector<std::pair<std::string, std::string>> kv;
	J &s(const std::string &k, const std::string &v) {
		kv.push_back({k, jstr(v)});
		return *this;
	}
	J &n(const std::string &k, double v) {
		kv.push_back({k, jnum(v)});
		return *this;
	}
	J &b(const std::string &k, bool v) {
		kv.push_back({k, v ? "true" : "false"});
		return *this;
	}
	J &raw(const std::string &k, const std::string &v) {
		kv.push_back({k, v});
		return *this;
	}
	std::string str(int indent = 0) const {
		std::string pad(indent + 2, ' '), end(indent, ' ');
		std::string o = "{";
		for (size_t i = 0; i < kv.size(); i++)
			o += (i ? ",\n" : "\n") + pad + jstr(kv[i].first) + ": " + kv[i].second;
		return o + (kv.empty() ? "}" : "\n" + end + "}");
	}
};
static std::string jarr(const std::vector<std::string> &items, int indent = 0) {
	if (items.empty())
		return "[]";
	std::string pad(indent + 2, ' '), end(indent, ' ');
	std::string o = "[";
	for (size_t i = 0; i < items.size(); i++)
		o += (i ? ",\n" : "\n") + pad + items[i];
	return o + "\n" + end + "]";
}
static std::string jstrs(const std::vector<std::string> &v) {
	std::string o = "[";
	for (size_t i = 0; i < v.size(); i++)
		o += (i ? ", " : "") + jstr(v[i]);
	return o + "]";
}

// ---------------------------------------------------------------------------------------------------------------------
// Measurements (FIXTURES.md, "Measurements"): from the 16-bit PCM, y = pcm / 32768, waves of 256 samples

struct Measures {
	double peak = 0, rmsDbfs = -400, dcDbfsMax = -400, fundShareMin = 1, fundShareMean = 0, centroidMean = 0,
		aboveLimitDb = -200, levelStepMaxDb = 0, wrapStepRatioMax = 0, fundPhaseJumpMax = 0;
	int fullScale = 0, silentWaves = 0;
	std::vector<std::vector<double>> mags; // per wave, X_1..X_127 (index 0 unused)
};

static double db20(double x) {
	return x > 0 ? 20.0 * log10(x) : -400.0;
}

static Measures measure(const std::vector<int16_t> &pcm, int waves, int limit) {
	Measures m;
	std::vector<double> y(pcm.size());
	double sumsq = 0;
	for (size_t i = 0; i < pcm.size(); i++) {
		y[i] = pcm[i] / 32768.0;
		m.peak = std::max(m.peak, fabs(y[i]));
		sumsq += y[i] * y[i];
		m.fullScale += pcm[i] == 32767 || pcm[i] == -32768;
	}
	m.rmsDbfs = pcm.empty() ? -400 : db20(sqrt(sumsq / pcm.size()));
	int counted = 0;
	std::vector<double> rmsW(waves), phase(waves), share(waves);
	m.mags.assign(waves, std::vector<double>(128, 0.0));
	for (int w = 0; w < waves; w++) {
		const double *x = &y[(size_t)w * N];
		double mean = 0, peak = 0, ss = 0;
		for (int n = 0; n < N; n++) {
			mean += x[n];
			peak = std::max(peak, fabs(x[n]));
			ss += x[n] * x[n];
		}
		mean /= N;
		rmsW[w] = sqrt(ss / N);
		m.dcDbfsMax = std::max(m.dcDbfsMax, db20(fabs(mean)));
		if (peak < 1e-4)
			m.silentWaves++;
		double E = 0, kE = 0, above = 0, re1 = 0, im1 = 0;
		std::vector<double> e(128, 0.0);
		for (int k = 1; k <= 127; k++) {
			double re = 0, im = 0;
			for (int n = 0; n < N; n++) {
				double ph = 2.0 * M_PI * (double)((k * n) % N) / N;
				re += x[n] * cos(ph);
				im -= x[n] * sin(ph);
			}
			double X = 2.0 / N * sqrt(re * re + im * im);
			m.mags[w][k] = X;
			e[k] = X * X;
			E += e[k];
			kE += k * e[k];
			if (k > limit)
				above += e[k];
			if (k == 1)
				re1 = re, im1 = im;
		}
		phase[w] = atan2(im1, re1);
		share[w] = E > 0 ? e[1] / E : 0;
		if (E > 0) {
			m.fundShareMin = std::min(m.fundShareMin, share[w]);
			m.fundShareMean += share[w];
			m.centroidMean += kE / E;
			counted++;
			if (limit < 127)
				m.aboveLimitDb = std::max(m.aboveLimitDb, above > 0 ? 10.0 * log10(above / E) : -200.0);
		}
		double stepMax = 0;
		for (int n = 0; n + 1 < N; n++)
			stepMax = std::max(stepMax, fabs(x[n + 1] - x[n]));
		m.wrapStepRatioMax = std::max(m.wrapStepRatioMax, fabs(x[0] - x[N - 1]) / std::max(1e-12, stepMax));
	}
	if (counted) {
		m.fundShareMean /= counted;
		m.centroidMean /= counted;
	}
	else
		m.fundShareMin = 0;
	for (int w = 0; w + 1 < waves; w++) {
		if (rmsW[w] > 1e-4 && rmsW[w + 1] > 1e-4)
			m.levelStepMaxDb = std::max(m.levelStepMaxDb, fabs(db20(rmsW[w + 1] / rmsW[w])));
		if (share[w] > 0.1 && share[w + 1] > 0.1) {
			double d = fabs(phase[w + 1] - phase[w]);
			d = std::min(d, 2.0 * M_PI - d);
			m.fundPhaseJumpMax = std::max(m.fundPhaseJumpMax, d);
		}
	}
	return m;
}

/** Mean over waves of the L2 distance between the two tables' energy-normalised harmonic magnitude vectors (0..sqrt 2) */
static double spectralDistance(const Measures &a, const Measures &b) {
	size_t w = std::min(a.mags.size(), b.mags.size());
	double sum = 0;
	for (size_t i = 0; i < w; i++) {
		double na = 0, nb = 0, d = 0;
		for (int k = 1; k <= 127; k++)
			na += a.mags[i][k] * a.mags[i][k], nb += b.mags[i][k] * b.mags[i][k];
		na = sqrt(na), nb = sqrt(nb);
		for (int k = 1; k <= 127; k++) {
			double x = na > 0 ? a.mags[i][k] / na : 0, y = nb > 0 ? b.mags[i][k] / nb : 0;
			d += (x - y) * (x - y);
		}
		sum += sqrt(d);
	}
	return w ? sum / w : 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Files

static std::string outDir;

static void mkdirs(const std::string &path) {
	for (size_t i = 1; i <= path.size(); i++)
		if (i == path.size() || path[i] == '/')
			mkdir(path.substr(0, i).c_str(), 0755);
}

static std::string readAll(const std::string &path) {
	FILE *f = fopen(path.c_str(), "rb");
	std::string s;
	if (!f)
		return s;
	char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		s.append(buf, n);
	fclose(f);
	return s;
}

static void writeAll(const std::string &path, const std::string &data) {
	size_t slash = path.find_last_of('/');
	if (slash != std::string::npos)
		mkdirs(path.substr(0, slash));
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) {
		fprintf(stderr, "can't write %s\n", path.c_str());
		exit(1);
	}
	fwrite(data.data(), 1, data.size(), f);
	fclose(f);
}

static void le(std::string &s, uint32_t v, int bytes) {
	for (int i = 0; i < bytes; i++)
		s += (char)(v >> (8 * i));
}

/** A canonical RIFF/WAVE file: "fmt " (16 bytes, PCM) then "data"; little-endian integers */
static std::string wavBytes(const std::vector<int32_t> &frames, int channels, int bits, int rate) {
	std::string data;
	for (int32_t v : frames)
		for (int c = 0; c < channels; c++)
			le(data, (uint32_t)v, bits / 8);
	std::string s = "RIFF";
	le(s, 36 + (uint32_t)data.size(), 4);
	s += "WAVEfmt ";
	le(s, 16, 4);
	le(s, 1, 2);
	le(s, channels, 2);
	le(s, rate, 4);
	le(s, rate * channels * bits / 8, 4);
	le(s, channels * bits / 8, 2);
	le(s, bits, 2);
	s += "data";
	le(s, (uint32_t)data.size(), 4);
	return s + data;
}

// ---------------------------------------------------------------------------------------------------------------------
// Fixtures

struct Fixture {
	std::string id, category, description;
	bool positive = true;
	std::vector<float> table;            // the generator's float output (written as .f32)
	std::vector<std::string> defects;    // negative controls: what the validator must find
	J params, seeds, source;
	std::string generator = "none";      // "v1", "v2", "mutation", "hybrid", "wavpak", "derived", "pcm"
	int bandwidth = 127;                 // declared band limit (127: none)
	bool bandLimited = true;             // vintage tables alias on purpose
	bool phaseStable = false;            // bass with the fundamental's phase held
	bool levelChecked = true;
	bool platformStable = true;          // v1 uses float maths: same platform only
	// Format overrides (negative controls)
	int rate = 44100, channels = 1, bits = 16, frames = WAVES * N;
	bool roundInsteadOfFloor = false;    // wrong PCM rule
	std::string fileOverride;            // packs: where the WAV goes
	std::string wavPath, f32Path, wavSha, f32Sha;
	Measures m;
	std::vector<int16_t> pcm;
};

static std::vector<Fixture> fixtures;
static std::vector<std::string> pairs; // JSON objects
static std::vector<std::string> packs; // JSON objects
static std::string platformLabel = "unspecified";

static std::vector<int16_t> pcmOf(const std::vector<float> &t, bool round = false) {
	std::vector<int16_t> p(t.size());
	for (size_t i = 0; i < t.size(); i++) {
		if (!round)
			p[i] = qa::toPcm(t[i]);
		else {
			double v = std::max(-32768.0, std::min(32767.0, (double)lrint((double)t[i] * 32768.0)));
			p[i] = (int16_t)v;
		}
	}
	return p;
}

/** Applies the detectors (FIXTURES.md, "Detectors") and returns the defects found */
static std::vector<std::string> detect(const Fixture &f) {
	std::vector<std::string> d;
	if (f.rate != 44100)
		d.push_back("wrong_sample_rate");
	if (f.channels != 1)
		d.push_back("wrong_channels");
	if (f.bits != 16)
		d.push_back("wrong_bit_depth");
	if (f.frames != WAVES * N)
		d.push_back("wrong_length");
	bool finite = true;
	for (float x : f.table)
		finite = finite && std::isfinite(x);
	if (!finite)
		d.push_back("non_finite");
	if (f.bits == 16 && f.channels == 1 && finite) {
		std::vector<int16_t> rule = pcmOf(f.table);
		if (rule != f.pcm)
			d.push_back("pcm_rule");
	}
	if (f.m.fullScale > 0)
		d.push_back("clipping");
	if (f.m.dcDbfsMax > -60.0)
		d.push_back("dc_offset");
	if (f.m.silentWaves > 0)
		d.push_back("silent_waves");
	if (f.m.wrapStepRatioMax > 4.0)
		d.push_back("loop_discontinuity");
	if (f.bandLimited && f.bandwidth < 127 && f.m.aboveLimitDb > -60.0)
		d.push_back("energy_above_bandwidth");
	if (f.phaseStable && f.m.fundPhaseJumpMax > 0.5)
		d.push_back("fundamental_phase_jump");
	if (f.levelChecked && f.m.levelStepMaxDb > 12.0)
		d.push_back("level_step");
	return d;
}

static void finish(Fixture &f) {
	std::string base = f.category + "/" + f.id.substr(f.id.find('/') + 1);
	// The PCM: 16-bit by the exporter's rule (or a deliberate deviation); other formats are written from it
	f.pcm = pcmOf(f.table, f.roundInsteadOfFloor);
	std::vector<int16_t> pcm = f.pcm;
	pcm.resize(f.frames < (int)pcm.size() ? f.frames : pcm.size());
	std::vector<int32_t> frames;
	for (int16_t v : pcm)
		frames.push_back(f.bits == 24 ? (int32_t)v * 256 : v);
	f.wavPath = f.fileOverride.empty() ? "wav/" + base + ".wav" : f.fileOverride;
	std::string wav = wavBytes(frames, f.channels, f.bits, f.rate);
	writeAll(outDir + "/" + f.wavPath, wav);
	f.wavSha = sha::hex(wav);
	std::string raw(reinterpret_cast<const char *>(f.table.data()), f.table.size() * sizeof(float));
	f.f32Path = "f32/" + base + ".f32";
	writeAll(outDir + "/" + f.f32Path, raw);
	f.f32Sha = sha::hex(raw);
	f.m = measure(pcm, (int)pcm.size() / N, f.bandwidth); // what the file holds
	std::vector<std::string> found = detect(f);
	std::sort(found.begin(), found.end());
	std::vector<std::string> want = f.defects;
	std::sort(want.begin(), want.end());
	if (found != want) {
		fprintf(stderr, "fixture %s: detectors found [", f.id.c_str());
		for (auto &x : found)
			fprintf(stderr, " %s", x.c_str());
		fprintf(stderr, " ], expected [");
		for (auto &x : want)
			fprintf(stderr, " %s", x.c_str());
		fprintf(stderr, " ] (dc %.1f dB, wrap %.2f, above %.1f dB, phase %.3f, step %.1f dB)\n", f.m.dcDbfsMax,
			f.m.wrapStepRatioMax, f.m.aboveLimitDb, f.m.fundPhaseJumpMax, f.m.levelStepMaxDb);
		exit(2);
	}
}

static Fixture &add(const std::string &category, const std::string &name, const std::string &description) {
	fixtures.push_back(Fixture());
	Fixture &f = fixtures.back();
	f.id = category + "/" + name;
	f.category = category;
	f.description = description;
	return f;
}

static J paramsJson(const gen::Params &p) {
	J j;
	j.s("type", gen::typeName(p.type)).n("version", p.version).n("brightness", p.brightness).n("movement", p.movement)
		.n("grit", p.grit).n("keyframes", p.keyframes).s("morph", p.morph == wt::SPECTRAL ? "spectral" : "crossfade")
		.n("waves", p.waves).s("motion", gen::motionName(p.motion)).s("vintage", gen::vintageName(p.vintage))
		.n("bandwidth", p.bandwidth).s("normalise", gen::normaliseName(p.normalise)).n("fundamental_floor", p.fundamentalFloor);
	return j;
}

static J seedsJson(const gen::Params &p) {
	J j;
	if (p.useSeed64)
		j.s("seed64", seeds::toHex(p.seed64));
	else
		j.n("seed", p.seed);
	return j;
}

static Fixture &synth(const std::string &category, const std::string &name, const gen::Params &p, const std::string &d) {
	Fixture &f = add(category, name, d);
	f.table = gen::generate(p);
	f.params = paramsJson(p);
	f.seeds = seedsJson(p);
	f.source.s("type", "synthesis");
	f.generator = p.version == 1 ? "v1" : "v2";
	f.bandwidth = p.version >= 2 ? p.bandwidth : 127;
	f.bandLimited = p.vintage == gen::VINTAGE_OFF;
	// Version 1 uses the platform's float maths; vintage quantisation can land on the neighbouring level on another
	// platform (whole levels, ALGORITHMS.md section 15): both are compared on the same platform only
	f.platformStable = p.version >= 2 && p.vintage == gen::VINTAGE_OFF;
	return f;
}

static gen::Params v2(gen::Type t, uint32_t seed = 427) {
	gen::Params p = gen::defaults(t);
	p.version = 2;
	p.waves = WAVES;
	p.seed = seed;
	return p;
}

static snap::Snapshot snapshotOf(const std::vector<float> &t, const std::string &name) {
	snap::Snapshot s;
	std::vector<snap::Issue> issues;
	snap::fromSamples(t, name, "fixture", &s, &issues);
	return s;
}

static J mutationJson(const evo::Mutation &m) {
	J j;
	static const char *gains[4] = {"source level", "source RMS", "source peak", "normalised"};
	std::string ph;
	for (size_t i = 0; i < m.protectedHarmonics.size(); i++)
		ph += (i ? "," : "") + std::to_string(m.protectedHarmonics[i]);
	j.n("amplitude", m.amplitude).n("phase", m.phase).n("envelope", m.envelope).n("tilt", m.tilt)
		.n("add_remove", m.addRemove).n("formant", m.formant).n("nonlinear", m.nonlinear).n("movement", m.movement)
		.n("hybrid", m.hybrid).s("hybrid_type", gen::typeName(m.hybridType)).n("preservation", m.preservation)
		.b("protect_fundamental", m.protectFundamental).s("protected_harmonics", ph).b("protect_keyframes", m.protectKeyframes)
		.s("gain", gains[m.gain]).n("waves", m.waves).n("bandwidth", m.bandwidth).n("fundamental_floor", m.fundamentalFloor);
	return j;
}

static Fixture &mutated(const std::string &category, const std::string &name, const snap::Snapshot &src,
	const std::string &srcId, const evo::Mutation &m, const std::string &d) {
	evo::Result r;
	std::vector<std::string> problems;
	if (!evo::mutate(src, m, &r, &problems)) {
		fprintf(stderr, "mutation for %s refused: %s\n", name.c_str(), problems.empty() ? "?" : problems[0].c_str());
		exit(1);
	}
	Fixture &f = add(category, name, d);
	f.table = r.table;
	f.params = mutationJson(m);
	f.seeds.s("seed64", seeds::toHex(m.seed));
	f.source.s("type", m.hybrid > 0 ? "hybrid" : "mutation").s("parent", srcId)
		.s("parent_fingerprint", seeds::toHex(src.fingerprint)).n("parent_waves", src.count());
	f.generator = m.hybrid > 0 ? "hybrid" : "mutation";
	f.bandwidth = m.bandwidth;
	return f;
}

static std::string pairJson(const std::string &kind, const Fixture &a, const Fixture &b, const std::string &expect,
	const std::string &note) {
	int maxDiff = 0;
	for (size_t i = 0; i < a.pcm.size() && i < b.pcm.size(); i++)
		maxDiff = std::max(maxDiff, abs((int)a.pcm[i] - (int)b.pcm[i]));
	qa::Similarity s = qa::compare(qa::analyse(a.table), qa::analyse(b.table));
	J j;
	j.s("kind", kind).s("a", a.id).s("b", b.id).s("note", note);
	J ex;
	ex.b("pcm_identical", a.pcm == b.pcm).n("max_abs_diff_lsb", maxDiff).n("spectral_distance", spectralDistance(a.m, b.m));
	if (!expect.empty())
		ex.raw("verdict", jstr(expect));
	j.raw("expected", ex.str(4));
	J eng;
	eng.b("exact", s.exact).n("score", s.score).n("correlation", s.correlation).b("near_duplicate_balanced",
		qa::nearDuplicate(s, qa::DiversitySettings()));
	j.raw("engine", eng.str(4));
	j.raw("tolerances", J().n("max_abs_diff_lsb", 0).n("spectral_distance", 1e-6).str(4));
	return j.str(2);
}

// ---------------------------------------------------------------------------------------------------------------------

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: make_fixtures <output folder> [--platform <label>]\n");
		return 1;
	}
	outDir = argv[1];
	fixtures.reserve(4096); // references into it stay valid
	for (int i = 2; i + 1 < argc; i++)
		if (!strcmp(argv[i], "--platform"))
			platformLabel = argv[i + 1];
	mkdirs(outDir);

	// 1. All 17 recipes, version 2, two seeds each
	for (int t = 0; t < gen::TYPE_COUNT; t++)
		for (uint32_t seed : {427u, 9001u}) {
			gen::Params p = v2((gen::Type)t, seed);
			char name[64];
			snprintf(name, sizeof(name), "%s-v2-seed%u", gen::typeName((gen::Type)t), seed);
			Fixture &f = synth("recipe", name, p, std::string("Recipe ") + gen::typeName((gen::Type)t) +
				", version 2 defaults, seed " + std::to_string(seed));
			f.phaseStable = gen::isBass((gen::Type)t) && p.morph == wt::SPECTRAL;
			finish(f);
		}
	// 2. Version 1 against version 2, every recipe, same parameters
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		gen::Params p = gen::defaults((gen::Type)t);
		p.version = 1;
		p.waves = WAVES;
		p.seed = 427;
		char name[64];
		snprintf(name, sizeof(name), "%s-v1-seed427", gen::typeName((gen::Type)t));
		Fixture &f = synth("v1", name, p, std::string("Recipe ") + gen::typeName((gen::Type)t) +
			", version 1 (build 11 behaviour), seed 427");
		finish(f);
		Fixture *b = nullptr;
		for (Fixture &x : fixtures)
			if (x.id == std::string("recipe/") + gen::typeName((gen::Type)t) + "-v2-seed427")
				b = &x;
		pairs.push_back(pairJson("v1_v2", fixtures.back(), *b, "",
			"Version 1 against version 2 with the same parameters and seed: the corrections in ALGORITHMS.md sections 1-8"));
	}
	// 3. Harmonic bandwidth profiles
	for (gen::Type t : {gen::REESE, gen::HOOVER, gen::GLASSY})
		for (int bw : gen::BANDWIDTH_PROFILES) {
			gen::Params p = v2(t);
			p.bandwidth = bw;
			char name[64];
			snprintf(name, sizeof(name), "%s-bw%d", gen::typeName(t), bw);
			Fixture &f = synth("bandwidth", name, p, "Bandwidth profile " + std::to_string(bw) +
				": no energy above harmonic " + std::to_string(bw) + " (raised-cosine taper over the top quarter)");
			finish(f);
		}
	// 4. Normalisation modes
	for (gen::Type t : {gen::NEURO, gen::EVOLVING})
		for (int n = 0; n < gen::NORM_COUNT; n++) {
			gen::Params p = v2(t);
			p.normalise = (gen::Normalise)n;
			std::string nm = gen::normaliseName((gen::Normalise)n);
			for (char &c : nm)
				c = c == ' ' ? '-' : (char)tolower((unsigned char)c);
			Fixture &f = synth("normalisation", std::string(gen::typeName(t)) + "-" + nm, p,
				std::string("Normalisation: ") + gen::normaliseName((gen::Normalise)n));
			f.levelChecked = false; // level is what these vary
			finish(f);
		}
	// 5. Fundamental energy protection (floor)
	for (float floorV : {0.f, 0.3f, 0.6f}) {
		gen::Params p = v2(gen::NEURO);
		p.fundamentalFloor = floorV;
		char name[64];
		snprintf(name, sizeof(name), "Neuro-floor%.1f", floorV);
		Fixture &f = synth("fundamental", name, p, "Fundamental floor " + std::to_string(floorV).substr(0, 3) +
			": every wave's harmonic-1 share of energy at least this (fund_share_min)");
		f.phaseStable = true;
		finish(f);
	}
	// 6. Hard sync (closed-form, version 2)
	for (float bright : {0.2f, 0.5f, 0.9f}) {
		gen::Params p = v2(gen::SYNC);
		p.brightness = bright;
		char name[64];
		snprintf(name, sizeof(name), "Sync-bright%.1f", bright);
		Fixture &f = synth("sync", name, p, "Hard sync in closed form (no aliasing); brightness sets the slave ratio");
		finish(f);
	}
	{
		gen::Params p = v2(gen::SYNC);
		p.bandwidth = 32;
		Fixture &f = synth("sync", "Sync-bw32", p, "Hard sync limited to 32 harmonics");
		finish(f);
	}
	// 7. Nonlinear processing: grit (fold, FM, saturation) in the generator, and the mutation's nonlinear operation
	for (gen::Type t : {gen::FOLD, gen::NEURO})
		for (float grit : {0.f, 0.5f, 1.f}) {
			gen::Params p = v2(t);
			p.grit = grit;
			char name[64];
			snprintf(name, sizeof(name), "%s-grit%.1f", gen::typeName(t), grit);
			Fixture &f = synth("nonlinear", name, p, "Grit (nonlinear processing) " + std::to_string(grit).substr(0, 3));
			f.phaseStable = gen::isBass(t);
			finish(f);
		}
	// 8. Vintage processing (aliasing on purpose: not band-limited)
	for (gen::Type t : {gen::REESE, gen::HOOVER})
		for (int v = 1; v < gen::VINTAGE_COUNT; v++) {
			gen::Params p = v2(t);
			p.vintage = (gen::Vintage)v;
			Fixture &f = synth("vintage", std::string(gen::typeName(t)) + "-" + gen::vintageName((gen::Vintage)v), p,
				std::string("Vintage ") + gen::vintageName((gen::Vintage)v) + ": reduced bit depth and rate, aliasing on purpose");
			f.levelChecked = false;
			finish(f);
		}
	// Sources for mutation: a 32-wave table and a single wave, made by the generator (so they are reproducible)
	gen::Params srcP = v2(gen::TALKING, 1234);
	std::vector<float> srcTable = gen::generate(srcP);
	Fixture &srcF = synth("source", "Talking-table", srcP, "Source for the mutation fixtures: 32 waves (a captured editor table)");
	finish(srcF);
	std::string srcId = srcF.id;
	snap::Snapshot src = snapshotOf(srcTable, "Talking source");
	snap::Snapshot one = snapshotOf(std::vector<float>(srcTable.begin(), srcTable.begin() + N), "One wave");
	// 9. Genetic source mutation: presets and each operation alone
	struct Op {
		const char *name;
		float evo::Mutation::*field;
	} ops[8] = {{"amplitude", &evo::Mutation::amplitude}, {"phase", &evo::Mutation::phase},
		{"envelope", &evo::Mutation::envelope}, {"tilt", &evo::Mutation::tilt}, {"add-remove", &evo::Mutation::addRemove},
		{"formant", &evo::Mutation::formant}, {"nonlinear", &evo::Mutation::nonlinear}, {"movement", &evo::Mutation::movement}};
	evo::Mutation presets[3] = {evo::subtle(), evo::moderate(), evo::aggressive()};
	const char *presetNames[3] = {"subtle", "moderate", "aggressive"};
	for (int i = 0; i < 3; i++) {
		evo::Mutation m = presets[i];
		m.waves = WAVES;
		m.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, i);
		Fixture &f = mutated("mutation", std::string("preset-") + presetNames[i], src, srcId, m,
			std::string("Mutation preset ") + presetNames[i] + " of the Talking source");
		f.levelChecked = false;
		finish(f);
	}
	for (int i = 0; i < 8; i++) {
		evo::Mutation m;
		m.preservation = 0.f;
		m.*(ops[i].field) = 0.8f;
		m.waves = WAVES;
		m.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, 10 + i);
		Fixture &f = mutated(i == 6 ? "nonlinear" : "mutation", std::string("op-") + ops[i].name, src, srcId, m,
			std::string("Mutation with only the ") + ops[i].name + " operation (0.8)");
		f.levelChecked = false;
		finish(f);
	}
	{
		evo::Mutation m = evo::moderate();
		m.waves = WAVES;
		m.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, 30);
		m.protectedHarmonics = {2, 3, 5};
		m.gain = evo::Mutation::SOURCE_RMS;
		Fixture &f = mutated("mutation", "protected-2-3-5-rms", src, srcId, m,
			"Moderate with harmonics 2, 3 and 5 protected and the source's RMS kept");
		f.levelChecked = false;
		finish(f);
		evo::Mutation w = evo::moderate();
		w.waves = WAVES;
		w.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, 31);
		Fixture &g = mutated("mutation", "one-wave-source", one, srcId + " (wave 1)", w,
			"Moderate from a single-wave source: the wave fills the table");
		g.levelChecked = false;
		finish(g);
	}
	// 10. Source preservation: 0, 0.5, 1 (1 is the source itself)
	Fixture *preserved1 = nullptr;
	for (float pr : {0.f, 0.5f, 1.f}) {
		evo::Mutation m = evo::moderate();
		m.preservation = pr;
		m.waves = WAVES;
		m.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, 40);
		char name[32];
		snprintf(name, sizeof(name), "preservation%.1f", pr);
		Fixture &f = mutated("preservation", name, src, srcId, m,
			"Moderate mutation with preservation " + std::string(name + 12) + (pr == 1.f ? " (the source exactly)" : ""));
		f.levelChecked = false;
		finish(f);
		if (pr == 1.f)
			preserved1 = &fixtures.back();
	}
	{
		Fixture *s = nullptr;
		for (Fixture &x : fixtures)
			if (x.id == srcId)
				s = &x;
		pairs.push_back(pairJson("preservation", *preserved1, *s, "pcm_identical",
			"Preservation 1 gives the source back exactly"));
	}
	// 11. Hybrid synthesis
	for (gen::Type t : {gen::REESE, gen::CHOIR})
		for (float h : {0.3f, 0.8f}) {
			evo::Mutation m = evo::moderate();
			m.hybrid = h;
			m.hybridType = t;
			m.waves = WAVES;
			m.seed = seeds::derive(0x4F534952495346ULL, seeds::MUTATION, 2, -1, 50 + (int)(h * 10));
			char name[64];
			snprintf(name, sizeof(name), "%s-hybrid%.1f", gen::typeName(t), h);
			Fixture &f = mutated("hybrid", name, src, srcId, m, "Hybrid synthesis: the mutated source towards the " +
				std::string(gen::typeName(t)) + " recipe, amount " + std::string(name).substr(std::string(name).size() - 3));
			f.levelChecked = false;
			finish(f);
		}
	// 12. Exact duplicates
	{
		Fixture *base = nullptr;
		for (Fixture &x : fixtures)
			if (x.id == "recipe/Reese-v2-seed427")
				base = &x;
		std::vector<float> t = base->table;
		Fixture &same = add("duplicate", "Reese-copy", "An exact copy of recipe/Reese-v2-seed427");
		same.table = t;
		same.source.s("type", "derived").s("parent", base->id).s("change", "none");
		same.generator = "derived";
		finish(same);
		// Below half a step: same PCM (floor), different floats
		std::vector<float> u = t;
		for (float &x : u)
			x = qa::toPcm(x) / 32768.f + 0.1f / 32768.f;
		Fixture &sub = add("duplicate", "Reese-sub-lsb", "recipe/Reese-v2-seed427 on the 16-bit grid plus 0.1 step: same PCM");
		sub.table = u;
		sub.source.s("type", "derived").s("parent", base->id).s("change", "each sample placed on its 16-bit step plus 0.1 step");
		sub.generator = "derived";
		finish(sub);
		std::vector<float> v = t;
		v[1000] += 3.0f / 32768.f;
		Fixture &one3 = add("duplicate", "Reese-one-sample", "recipe/Reese-v2-seed427 with one sample 3 steps higher");
		one3.table = v;
		one3.source.s("type", "derived").s("parent", base->id).s("change", "sample 1000 + 3 steps");
		one3.generator = "derived";
		finish(one3);
		Fixture &b0 = *base;
		Fixture *f1 = nullptr, *f2 = nullptr, *f3 = nullptr;
		for (Fixture &x : fixtures) {
			if (x.id == "duplicate/Reese-copy")
				f1 = &x;
			if (x.id == "duplicate/Reese-sub-lsb")
				f2 = &x;
			if (x.id == "duplicate/Reese-one-sample")
				f3 = &x;
		}
		pairs.push_back(pairJson("exact_duplicate", b0, *f1, "duplicate", "Identical tables"));
		pairs.push_back(pairJson("exact_duplicate", b0, *f2, "duplicate", "Different floats, same exported PCM: a duplicate"));
		pairs.push_back(pairJson("exact_duplicate", b0, *f3, "not_duplicate", "One sample differs by 3 steps: not a duplicate"));
	}
	// 13. Near-duplicates: the same recipe and seed with the sliders nudged by 0.02 (near), and a different seed (distinct)
	for (gen::Type t : {gen::REESE, gen::WARM, gen::BELL}) {
		gen::Params a = v2(t, 777), b = a, c = v2(t, 4242);
		b.brightness = std::min(1.f, a.brightness + 0.02f);
		b.movement = std::min(1.f, a.movement + 0.02f);
		b.grit = std::min(1.f, a.grit + 0.02f);
		std::string n = gen::typeName(t);
		Fixture &fa = synth("near", n + "-a", a, "Near-duplicate test: base");
		fa.phaseStable = gen::isBass(t);
		finish(fa);
		Fixture &fb = synth("near", n + "-nudged", b, "Near-duplicate test: brightness, movement and grit +0.02");
		fb.phaseStable = gen::isBass(t);
		finish(fb);
		Fixture &fc = synth("near", n + "-other-seed", c, "Near-duplicate test: same recipe, another seed");
		fc.phaseStable = gen::isBass(t);
		finish(fc);
		size_t i = fixtures.size();
		pairs.push_back(pairJson("near_duplicate", fixtures[i - 3], fixtures[i - 2], "near",
			"Nudged by 0.02: expected to be near (spectral_distance well below the other-seed pair)"));
		pairs.push_back(pairJson("near_duplicate", fixtures[i - 3], fixtures[i - 1], "distinct", "Different seeds: distinct"));
	}
	// 14. Exported PCM: the exporter's rule (libsndfile 1.2.2, 16-bit floor) on values that test it
	{
		std::vector<float> x;
		for (int i = 0; i < WAVES * N; i++) {
			float v;
			int k = i % 8;
			double ramp = -1.1 + 2.2 * i / (WAVES * N - 1);
			if (k == 0)
				v = (float)ramp;                                  // sweep past full scale both ways
			else if (k == 1)
				v = (float)((int)(ramp * 32768) / 32768.0);        // exact steps
			else if (k == 2)
				v = (float)(((int)(ramp * 32768) + 0.5) / 32768.0); // half steps
			else if (k == 3)
				v = (float)(((int)(ramp * 32768) - 0.25) / 32768.0);
			else if (k == 4)
				v = 1.0f + 1e-6f * (i % 5);                       // at and just past +1
			else if (k == 5)
				v = -1.0f - 1e-6f * (i % 5);
			else if (k == 6)
				v = (float)(1e-9 * ((i % 7) - 3));                // around zero
			else
				v = (float)(0.95 * sin(2 * M_PI * i / N));
			x.push_back(v);
		}
		Fixture &f = add("pcm", "exporter-rule", "Float values chosen to test the 16-bit export rule (floor at 16 bits, "
			"clipping, ties, near zero); the WAV is what the exporter writes for the .f32");
		f.table = x;
		f.source.s("type", "pcm-test").s("rule", "libsndfile 1.2.2 f2les_clip_array: lrintf(x * 2^31) >> 16, clipped");
		f.generator = "pcm";
		f.bandLimited = false;
		f.levelChecked = false;
		f.defects = {"clipping", "dc_offset"}; // a test signal, not a wavetable: these are properties, not faults
		f.positive = true; // valid PCM; the defects are properties of the signal, listed so a validator agrees
		finish(f);
	}

	// 15. Negative controls: each breaks one thing a validator must find
	auto base = [&](const char *id) -> std::vector<float> {
		for (Fixture &x : fixtures)
			if (x.id == id)
				return x.table;
		fprintf(stderr, "no %s\n", id);
		exit(1);
	};
	auto negative = [&](const std::string &name, const std::string &d, const std::vector<float> &t,
		std::vector<std::string> defects, const char *parent) -> Fixture & {
		Fixture &f = add("negative", name, d);
		f.positive = false;
		f.table = t;
		f.defects = defects;
		f.generator = "derived";
		f.source.s("type", "derived").s("parent", parent);
		return f;
	};
	{
		std::vector<float> t = base("recipe/Reese-v2-seed427");
		for (float &x : t)
			x = x * 0.9f + 0.01f;
		finish(negative("dc-offset", "A 0.01 (-40 dBFS) DC offset", t, {"dc_offset"}, "recipe/Reese-v2-seed427"));
	}
	{
		std::vector<float> t = base("recipe/Hoover-v2-seed427");
		for (float &x : t)
			x = std::max(-1.f, std::min(1.f, x * 1.6f));
		finish(negative("clipping", "Scaled by 1.6 and hard clipped (the waveform is asymmetric, so clipping also leaves a DC offset)", t, {"clipping", "dc_offset"}, "recipe/Hoover-v2-seed427"));
	}
	{
		std::vector<float> t = base("recipe/Warm-v2-seed427");
		for (int w = 10; w < 14; w++)
			for (int n = 0; n < N; n++)
				t[w * N + n] = 0.f;
		finish(negative("silent-waves", "Waves 11-14 silent", t, {"silent_waves"}, "recipe/Warm-v2-seed427"));
	}
	{
		std::vector<float> t = base("recipe/Sub-v2-seed427");
		for (int n = 0; n < N; n++)
			t[16 * N + n] = (float)(0.9 * sin(2 * M_PI * 1.3 * n / N)); // 1.3 cycles: a jump at the loop point
		Fixture &f = negative("loop-discontinuity", "Wave 17 replaced by 1.3 cycles of a sine (a click at its loop point)", t,
			{"loop_discontinuity", "fundamental_phase_jump", "dc_offset"}, "recipe/Sub-v2-seed427");
		f.phaseStable = true;
		finish(f);
	}
	{
		std::vector<float> t = base("recipe/Sub-v2-seed427");
		for (int n = 0; n < N; n++)
			t[16 * N + n] = -t[16 * N + n];
		Fixture &f = negative("phase-jump", "Wave 17 inverted: the fundamental's phase jumps by pi in a bass table", t,
			{"fundamental_phase_jump"}, "recipe/Sub-v2-seed427");
		f.phaseStable = true;
		finish(f);
	}
	{
		std::vector<float> t = base("recipe/Neuro-v2-seed427");
		for (int n = 0; n < N; n++)
			t[20 * N + n] *= 0.1f;
		finish(negative("level-step", "Wave 21 at -20 dB", t, {"level_step"}, "recipe/Neuro-v2-seed427"));
	}
	{
		// Claims 32 harmonics but carries the full-band table (harmonics up to 127: aliasing at high notes)
		std::vector<float> t = base("recipe/Hoover-v2-seed427");
		Fixture &f = negative("above-bandwidth", "Labelled with bandwidth 32 but holds harmonics up to 127", t,
			{"energy_above_bandwidth"}, "recipe/Hoover-v2-seed427");
		f.bandwidth = 32;
		finish(f);
	}
	{
		std::vector<float> t = base("recipe/Reese-v2-seed427");
		t[5000] = NAN;
		t[5001] = INFINITY;
		finish(negative("non-finite", "Two non-finite samples in the float table (NaN, +Inf); the WAV has 0 and full scale",
			t, {"non_finite", "clipping", "dc_offset"}, "recipe/Reese-v2-seed427"));
	}
	{
		std::vector<float> t = base("recipe/Reese-v2-seed427");
		Fixture &f = negative("pcm-rounded", "Exported with rounding instead of the exporter's floor (half a step off)", t,
			{"pcm_rule"}, "recipe/Reese-v2-seed427");
		f.roundInsteadOfFloor = true;
		finish(f);
	}
	{
		std::vector<float> t = base("recipe/Reese-v2-seed427");
		Fixture &f = negative("wrong-length", "8,191 frames (one short)", t, {"wrong_length"}, "recipe/Reese-v2-seed427");
		f.frames = WAVES * N - 1;
		finish(f);
		Fixture &g = negative("wrong-rate", "48 kHz header", t, {"wrong_sample_rate"}, "recipe/Reese-v2-seed427");
		g.rate = 48000;
		finish(g);
		Fixture &h = negative("stereo", "Two channels", t, {"wrong_channels"}, "recipe/Reese-v2-seed427");
		h.channels = 2;
		finish(h);
		Fixture &k = negative("24-bit", "24-bit PCM", t, {"wrong_bit_depth"}, "recipe/Reese-v2-seed427");
		k.bits = 24;
		finish(k);
	}

	// 16. Complete WavPaks (Osiris card layout) and a broken one
	auto pack = [&](const std::string &id, const pak::PackProfile &p, const snap::Library *lib, const std::string &d,
		int breakMode) {
		pak::CardImage empty;
		pak::Engine e(p, lib, empty, pak::Request());
		if (!e.problems().empty()) {
			fprintf(stderr, "pack %s: %s\n", id.c_str(), e.problems()[0].c_str());
			exit(1);
		}
		while (e.step()) {
		}
		pak::CardImage card = e.staged();
		for (int b = 0; b < 4; b++)
			for (int s = 0; s < 32; s++)
				if (e.outcome(b, s).status == pak::SlotOutcome::FAILED)
					e.acceptBest(b, s);
		card = e.staged();
		std::vector<std::string> files;
		std::vector<std::string> expectDefects;
		int count = 0;
		for (int b = 0; b < 4; b++)
			for (int s = 0; s < 32; s++) {
				const pak::CardSlot &slot = card.slots[b][s];
				if (!slot.filled)
					continue;
				std::vector<float> t = slot.samples;
				std::string fileName = "Osiris_" + std::string(1, (char)('A' + b)) + "_Pack_" + std::to_string(s + 1) + ".wav";
				if (breakMode == 1 && b == 3 && s == 31)
					continue; // a missing file
				if (breakMode == 1 && b == 2 && s == 5)
					t = card.slots[2][4].samples; // a duplicate
				count++;
				Fixture &f = add("pack", id + "-" + std::string(1, (char)('A' + b)) + std::to_string(s + 1),
					d + ": bank " + std::string(1, (char)('A' + b)) + " slot " + std::to_string(s + 1));
				f.table = t;
				f.generator = "wavpak";
				f.fileOverride = "packs/" + id + "/Osiris/" + std::string(1, (char)('A' + b)) + "/" + fileName;
				f.source.s("type", "wavpak").s("provenance", slot.provenance);
				f.seeds.s("master", seeds::toHex(p.masterSeed));
				f.params.s("pack", id).n("bank", b).n("slot", s + 1);
				f.bandwidth = p.banks[b].bandwidth;
				f.bandLimited = slot.provenance.find("vintage=Off") != std::string::npos ||
					slot.provenance.find("kind=synth") == std::string::npos;
				f.platformStable = f.bandLimited;
				f.levelChecked = false; // the engine's quality check is the one that applies (and is recorded)
				finish(f);
				files.push_back(jstr(f.wavPath));
			}
		if (breakMode == 1)
			expectDefects = {"pack_missing_file", "pack_exact_duplicate"};
		J j;
		j.s("id", id).s("description", d).s("root", "packs/" + id + "/Osiris").b("positive", breakMode == 0)
			.s("master_seed", seeds::toHex(p.masterSeed)).n("files", count).raw("expected_defects", jstrs(expectDefects))
			.raw("layout", J().n("banks", 4).n("files_per_bank", 32).s("name_pattern", "Osiris_<A-D>_<pack>_<1-32>.wav")
				.n("frames", 8192).n("sample_rate", 44100).n("bits", 16).n("channels", 1).str(4))
			.raw("engine_statistics", J().n("accepted", e.stats().accepted).n("candidates", e.stats().candidates)
				.n("failed_before_review", e.stats().failed).str(4))
			.raw("wav_files", jarr(files, 4));
		packs.push_back(j.str(2));
	};
	pak::PackProfile vol1 = pak::jungleDnbVol1();
	pack("vol1", vol1, nullptr, "Default pack (Jungle & DnB Vol. 1), random synthesis", 0);
	snap::Library lib;
	pak::PackProfile srcPack = pak::jungleDnbVol1();
	srcPack.masterSeed = 0x4F53495249534650ULL;
	int sid = lib.add(src);
	srcPack.banks[0].source = pak::SOURCE, srcPack.banks[0].mutation = pak::SUBTLE;
	srcPack.banks[1].source = pak::SOURCE, srcPack.banks[1].mutation = pak::MODERATE;
	srcPack.banks[2].source = pak::HYBRID;
	srcPack.banks[3].source = pak::SOURCE, srcPack.banks[3].mutation = pak::EXPERIMENTAL;
	for (pak::BankProfile &b : srcPack.banks)
		b.sourceId = sid;
	pack("source", srcPack, &lib, "One source (the Talking table) in every bank: subtle, moderate, hybrid, experimental", 0);
	pak::PackProfile broken = vol1;
	broken.masterSeed ^= 0xFF;
	pack("broken", broken, nullptr, "Negative control: a pack with D32 missing and C6 a copy of C5", 1);

	// Manifest
	std::vector<std::string> items;
	int positives = 0, negatives = 0;
	std::map<std::string, int> perCategory;
	for (const Fixture &f : fixtures) {
		f.positive ? positives++ : negatives++;
		perCategory[f.category]++;
		J j;
		j.s("id", f.id).s("category", f.category).s("description", f.description).b("positive", f.positive);
		j.raw("files", J().s("wav", f.wavPath).s("wav_sha256", f.wavSha).s("f32", f.f32Path).s("f32_sha256", f.f32Sha).str(4));
		j.raw("format", J().n("sample_rate", f.rate).n("channels", f.channels).n("bits", f.bits).n("frames", f.frames)
			.n("waves", (double)f.table.size() / N).n("wave_length", N).str(4));
		j.raw("source", f.source.str(4)).raw("parameters", f.params.str(4)).raw("seeds", f.seeds.str(4));
		j.raw("algorithm", J().s("generator", f.generator).n("generator_version", f.generator == "v1" ? 1 : 2)
			.n("wavpak_version", pak::algorithmVersion()).s("pcm_rule", "libsndfile-1.2.2-floor16").str(4));
		j.raw("checks", J().n("declared_bandwidth", f.bandwidth).b("band_limited", f.bandLimited).b("phase_stable", f.phaseStable)
			.b("level_checked", f.levelChecked).b("platform_stable", f.platformStable).str(4));
		J ex;
		ex.n("peak", f.m.peak).n("rms_dbfs", f.m.rmsDbfs).n("dc_dbfs_max", f.m.dcDbfsMax).n("full_scale_samples", f.m.fullScale)
			.n("silent_waves", f.m.silentWaves).n("fund_share_min", f.m.fundShareMin).n("fund_share_mean", f.m.fundShareMean)
			.n("centroid_mean", f.m.centroidMean).n("above_limit_db", f.m.aboveLimitDb).n("level_step_max_db", f.m.levelStepMaxDb)
			.n("wrap_step_ratio_max", f.m.wrapStepRatioMax).n("fund_phase_jump_max", f.m.fundPhaseJumpMax);
		j.raw("expected", ex.str(4));
		j.raw("defects", jstrs(f.defects));
		if (f.positive && f.generator != "pcm" && f.generator != "derived") {
			qa::Features q = qa::analyse(f.table);
			j.raw("engine_measurements", J().n("crest_db", q.crestDb).n("continuity_max", q.continuityMax)
				.n("rolloff", q.rolloff).n("odd_even_db", q.oddEvenDb).n("evolution", q.evolution).str(4));
		}
		items.push_back(j.str(2));
	}
	J tol;
	tol.n("peak", 1e-9).n("rms_dbfs", 1e-6).n("dc_dbfs_max", 1e-6).n("full_scale_samples", 0).n("silent_waves", 0)
		.n("fund_share_min", 1e-7).n("fund_share_mean", 1e-7).n("centroid_mean", 1e-6).n("above_limit_db", 1e-4)
		.n("level_step_max_db", 1e-6).n("wrap_step_ratio_max", 1e-6).n("fund_phase_jump_max", 1e-6);
	J xtol;
	xtol.n("max_abs_diff_lsb", 1).n("peak", 2.0 / 32768).n("rms_dbfs", 0.01).n("fund_share_min", 1e-3).n("fund_share_mean", 1e-3)
		.n("centroid_mean", 0.05).n("level_step_max_db", 0.05).n("fund_phase_jump_max", 0.01).n("spectral_distance", 1e-3);
	J det;
	det.s("wrong_sample_rate", "format sample rate != 44100").s("wrong_channels", "channels != 1").s("wrong_bit_depth", "bits != 16")
		.s("wrong_length", "frames != 8192").s("non_finite", "the .f32 holds NaN or infinity")
		.s("pcm_rule", "16-bit mono WAV samples differ from the exporter's rule applied to the .f32")
		.s("clipping", "any sample at 32767 or -32768").s("dc_offset", "dc_dbfs_max > -60")
		.s("silent_waves", "silent_waves > 0").s("loop_discontinuity", "wrap_step_ratio_max > 4")
		.s("energy_above_bandwidth", "band_limited, declared_bandwidth < 127 and above_limit_db > -60")
		.s("fundamental_phase_jump", "phase_stable and fund_phase_jump_max > 0.5 rad")
		.s("level_step", "level_checked and level_step_max_db > 12")
		.s("pack_missing_file", "a pack bank folder holds fewer than 32 files, or a slot number is missing")
		.s("pack_exact_duplicate", "two files in a pack have identical PCM");
	std::string cats;
	for (auto &c : perCategory)
		cats += std::string(cats.empty() ? "" : ", ") + jstr(c.first) + ": " + std::to_string(c.second);
	std::ostringstream o;
	o << "{\n  \"package\": \"osiris-wavpak-fixtures\",\n  \"package_version\": " << PACKAGE_VERSION
	  << ",\n  \"generated_on\": " << jstr(platformLabel) << ",\n  \"command\": "
	  << jstr("make fixtures FIXTURES=<folder> (tools/fixtures/make_fixtures <folder> --platform <label>)")
	  << ",\n  \"conventions\": " << J().s("measurements", "tools/fixtures/FIXTURES.md").s("pcm", "y = pcm / 32768")
	  .n("wave_length", N).n("waves", WAVES).s("harmonics", "1..127, X_k = 2/256 |DFT_k|").str(2)
	  << ",\n  \"tolerances\": " << tol.str(2) << ",\n  \"cross_platform_tolerances\": " << xtol.str(2)
	  << ",\n  \"detectors\": " << det.str(2) << ",\n  \"counts\": {" << cats << "},\n  \"positives\": " << positives
	  << ",\n  \"negatives\": " << negatives << ",\n  \"fixtures\": " << jarr(items, 2) << ",\n  \"pairs\": " << jarr(pairs, 2)
	  << ",\n  \"packs\": " << jarr(packs, 2) << "\n}\n";
	writeAll(outDir + "/manifest.json", o.str());
	printf("fixtures: %zu (%d positive, %d negative), %zu pairs, %zu packs -> %s/manifest.json\n", fixtures.size(), positives,
		negatives, pairs.size(), packs.size(), outDir.c_str());
	for (auto &c : perCategory)
		printf("  %-14s %d\n", c.first.c_str(), c.second);
	return 0;
}
