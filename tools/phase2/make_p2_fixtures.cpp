// Phase 2 fixture package (P2-7): machine-readable fixtures for an independent validator (and, if authorised
// separately, DSP-Lab). Not added to DSP-Lab.
//
//   build/make_p2_fixtures <folder>
//
// Writes <folder>/manifest.json and <folder>/tables/*.wav (16-bit, 44.1 kHz header, 32 x 256 per file) and
// <folder>/raw/*.f32 (the float samples). Categories (spec section 15): continuity, axis mapping, harmonic ladder,
// bandwidth, phase stability, RMS continuity, sorting, anchor preservation, determinism, export integrity, hardware
// comparison. Each has positive and negative controls; tools/phase2/validate_p2_fixtures.py checks them with its own
// numpy implementation.

#include "banksort.hpp"
#include "landscape.hpp"
#include "quality.hpp"
#include "seeds.hpp"
#include "snapshot.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <vector>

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

static std::string root;
static std::string items; // manifest entries

static void mkdirs(const std::string &p) {
	std::string cur;
	for (size_t i = 0; i < p.size(); i++) {
		cur += p[i];
		if (p[i] == '/' || i + 1 == p.size())
			mkdir(cur.c_str(), 0755);
	}
}

static void le(std::string &s, uint32_t v, int bytes) {
	for (int i = 0; i < bytes; i++)
		s += (char)(v >> (8 * i));
}

static std::string wavBytes(const std::vector<float> &x) {
	std::string data;
	for (float v : x)
		le(data, (uint16_t)qa::toPcm(v), 2);
	std::string s = "RIFF";
	le(s, 36 + (uint32_t)data.size(), 4);
	s += "WAVEfmt ";
	le(s, 16, 4);
	le(s, 1, 2);
	le(s, 1, 2);
	le(s, 44100, 4);
	le(s, 88200, 4);
	le(s, 2, 2);
	le(s, 16, 2);
	s += "data";
	le(s, (uint32_t)data.size(), 4);
	return s + data;
}

static void put(const std::string &path, const std::string &bytes) {
	FILE *f = fopen((root + "/" + path).c_str(), "wb");
	if (f) {
		fwrite(bytes.data(), 1, bytes.size(), f);
		fclose(f);
	}
}

/** One table (32 waves) as WAV and f32; returns its manifest object */
static std::string table(const std::string &id, const std::vector<float> &x) {
	std::string wav = wavBytes(x);
	std::string raw((const char *)x.data(), x.size() * sizeof(float));
	put("tables/" + id + ".wav", wav);
	put("raw/" + id + ".f32", raw);
	return "{\"wav\": \"tables/" + id + ".wav\", \"wav_sha256\": \"" + sha::hex(wav) + "\", \"f32\": \"raw/" + id +
		".f32\", \"f32_sha256\": \"" + sha::hex(raw) + "\", \"waves\": " + std::to_string(x.size() / 256) + "}";
}

/** A landscape as 32 files (columns, X = file) */
static std::string landscapeFiles(const std::string &id, const std::vector<float> &s, const xy::AxisMapping &m) {
	std::string o = "[";
	for (int f = 0; f < 32; f++) {
		std::vector<float> t(32 * 256);
		for (int w = 0; w < 32; w++) {
			int x, y;
			m.fromCard(f, w, &x, &y);
			std::copy(s.begin() + (size_t)(x * 32 + y) * 256, s.begin() + (size_t)(x * 32 + y + 1) * 256, t.begin() + w * 256);
		}
		o += (f ? ", " : "") + table(id + "-f" + std::to_string(f + 1), t);
	}
	return o + "]";
}

static void item(const std::string &json) {
	items += (items.empty() ? "    " : ",\n    ") + json;
}

static std::string q(const std::string &s) { return "\"" + s + "\""; }

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <folder>\n", argv[0]);
		return 2;
	}
	root = argv[1];
	mkdirs(root + "/tables");
	mkdirs(root + "/raw");
	const uint64_t seed = 0x0123456789ABCDEFull;
	xy::AxisMapping xf;
	xy::AxisMapping yf;
	yf.xSelectsFile = false;

	// Continuity: a smooth landscape (positive) and the same with a noise column (negative: must be found at file 17)
	xy::Landscape l;
	xy::generate(xy::preset("Analogue Morph"), seed, &l, nullptr);
	item("{\"id\": \"continuity-smooth\", \"category\": \"continuity\", \"positive\": true, \"files\": " +
		landscapeFiles("continuity-smooth", l.samples, xf) + ", \"expect\": {\"abrupt_files\": []}}");
	std::vector<float> noisy = l.samples;
	for (int y = 0; y < 32; y++)
		for (int i = 0; i < 256; i++)
			noisy[(size_t)(16 * 32 + y) * 256 + i] = (float)(0.9 * ((seeds::mix(seeds::absorb(99, (uint64_t)(y * 256 + i))) >> 40) / 8388608.0 - 1.0));
	item("{\"id\": \"continuity-noise-file\", \"category\": \"continuity\", \"positive\": false, \"files\": " +
		landscapeFiles("continuity-noise", noisy, xf) + ", \"expect\": {\"abrupt_files\": [17]}}");

	// Axis mapping: the same landscape staged X = file and X = wave: file f wave w of one is file w wave f of the other
	item("{\"id\": \"mapping-x-wave\", \"category\": \"axis_mapping\", \"positive\": true, \"files\": " +
		landscapeFiles("mapping-x-wave", l.samples, yf) + ", \"expect\": {\"transpose_of\": \"continuity-smooth\"}}");

	// Harmonic ladder: rungs on Y plateaus (X = wave so each file is one Y row): expected pitch multiple per file
	{
		xy::Profile p = xy::preset("Harmonic Ladder");
		xy::Landscape h;
		xy::generate(p, seed, &h, nullptr);
		std::string exp = "[";
		int rungs[7] = {1, 2, 3, 4, 5, 6, 8};
		for (int y = 0; y < 32; y++)
			exp += (y ? ", " : "") + std::to_string(rungs[std::min(6, (int)floor((double)y / 31 * 7))]);
		exp += "]";
		item("{\"id\": \"ladder-rungs\", \"category\": \"harmonic_ladder\", \"positive\": true, \"files\": " +
			landscapeFiles("ladder", h.samples, yf) + ", \"expect\": {\"pitch_multiple_per_file\": " + exp + "}}");
	}
	// Bandwidth: FM Matrix limited to 32 harmonics (positive) and a control with harmonic 40 added (negative)
	{
		xy::Profile p = xy::preset("FM Matrix");
		p.bandwidth = 32;
		xy::Landscape b;
		xy::generate(p, seed, &b, nullptr);
		item("{\"id\": \"bandwidth-32\", \"category\": \"bandwidth\", \"positive\": true, \"files\": " +
			landscapeFiles("bandwidth-32", b.samples, xf) + ", \"expect\": {\"max_harmonic\": 32, \"tolerance_db\": -80}}");
		std::vector<float> bad = b.samples;
		for (int i = 0; i < 256; i++)
			bad[(size_t)(5 * 32 + 5) * 256 + i] += (float)(0.05 * sin(2 * M_PI * 40 * i / 256.0));
		item("{\"id\": \"bandwidth-violation\", \"category\": \"bandwidth\", \"positive\": false, \"files\": " +
			landscapeFiles("bandwidth-bad", bad, xf) + ", \"expect\": {\"max_harmonic\": 32, \"tolerance_db\": -80, "
			"\"violating_file\": 6}}");
	}
	// Phase stability: neighbouring waves in phase (no dip) and a control with one inverted wave (cancels midway)
	{
		std::vector<float> t(32 * 256), u;
		for (int w = 0; w < 32; w++)
			for (int i = 0; i < 256; i++)
				t[w * 256 + i] = (float)(0.6 * sin(2 * M_PI * i / 256.0) + 0.2 * sin(2 * M_PI * 3 * i / 256.0 + 0.01 * w));
		u = t;
		for (int i = 0; i < 256; i++)
			u[10 * 256 + i] = -u[10 * 256 + i];
		item("{\"id\": \"phase-stable\", \"category\": \"phase_stability\", \"positive\": true, \"table\": " + table("phase-stable", t) +
			", \"expect\": {\"worst_dip_db_above\": -1.0}}");
		item("{\"id\": \"phase-inverted\", \"category\": \"phase_stability\", \"positive\": false, \"table\": " +
			table("phase-inverted", u) + ", \"expect\": {\"dip_at_wave\": 10, \"dip_db_below\": -40.0}}");
	}
	// RMS continuity: a 1 dB/wave fade (positive: no step above 1.5 dB) and a 12 dB step (negative)
	{
		std::vector<float> t(32 * 256), u;
		for (int w = 0; w < 32; w++)
			for (int i = 0; i < 256; i++)
				t[w * 256 + i] = (float)(0.9 * pow(10.0, -w / 20.0) * sin(2 * M_PI * i / 256.0));
		u = t;
		for (int w = 20; w < 32; w++)
			for (int i = 0; i < 256; i++)
				u[w * 256 + i] *= 0.25f;
		item("{\"id\": \"rms-fade\", \"category\": \"rms_continuity\", \"positive\": true, \"table\": " + table("rms-fade", t) +
			", \"expect\": {\"max_step_db\": 1.5}}");
		item("{\"id\": \"rms-step\", \"category\": \"rms_continuity\", \"positive\": false, \"table\": " + table("rms-step", u) +
			", \"expect\": {\"step_at_wave\": 20, \"step_db_above\": 10.0}}");
	}
	// Sorting: a shuffled bank, its sorted order (smooth XY, slots 1, 18 and 32 locked), and the permutation
	{
		pak::CardImage c;
		for (int f = 0; f < 32; f++) {
			pak::CardSlot &s = c.slots[0][f];
			s.filled = true;
			s.waveCount = 32;
			s.samples.resize(32 * 256);
			int src = (f * 13 + 5) % 32; // a fixed shuffle
			for (int w = 0; w < 32; w++)
				std::copy(l.wave(src, w), l.wave(src, w) + 256, s.samples.begin() + w * 256);
			s.name = "T" + std::to_string(src + 1);
		}
		bsort::Options o;
		o.mode = bsort::SMOOTH_XY;
		o.locked[0] = o.locked[17] = o.locked[31] = true;
		bsort::Result r = bsort::plan(c, 0, o);
		pak::CardImage sorted = c;
		bsort::apply(r, 0, &sorted);
		std::string before = "[", after = "[", order = "[";
		for (int f = 0; f < 32; f++) {
			before += (f ? ", " : "") + table("sort-before-f" + std::to_string(f + 1), c.slots[0][f].samples);
			after += (f ? ", " : "") + table("sort-after-f" + std::to_string(f + 1), sorted.slots[0][f].samples);
			order += (f ? ", " : "") + std::to_string(r.order[f] + 1);
		}
		char nums[200];
		snprintf(nums, sizeof nums, "\"cost_before\": %.6f, \"cost_after\": %.6f", r.costBefore, r.costAfter);
		item("{\"id\": \"sorting-smooth-xy\", \"category\": \"sorting\", \"positive\": true, \"before\": " + before + "], \"after\": " +
			after + "], \"expect\": {\"order\": " + order + "], \"locked\": [1, 18, 32], " + nums + "}}");
	}
	// Anchor preservation: a landscape with three anchors (their raw waves stored) and a control with one changed
	{
		xy::Profile p = xy::preset("Analogue Morph");
		std::string anchors = "[";
		for (int a = 0; a < 3; a++) {
			xy::Anchor an;
			an.x = 4 + 11 * a;
			an.y = 3 + 9 * a;
			an.wave.resize(256);
			for (int i = 0; i < 256; i++)
				an.wave[i] = (float)(0.5 * sin(2 * M_PI * (a + 1) * i / 256.0 + a) + 0.2 * sin(2 * M_PI * (2 * a + 3) * i / 256.0));
			an.fingerprint = snap::fingerprint(an.wave, std::vector<int>());
			p.anchors.push_back(an);
			put("raw/anchor" + std::to_string(a) + ".f32", std::string((const char *)an.wave.data(), 256 * 4));
			anchors += std::string(a ? ", " : "") + "{\"file\": " + std::to_string(an.x + 1) + ", \"wave\": " +
				std::to_string(an.y + 1) + ", \"f32\": \"raw/anchor" + std::to_string(a) + ".f32\"}";
		}
		anchors += "]";
		xy::Landscape la;
		xy::generate(p, seed, &la, nullptr);
		item("{\"id\": \"anchors\", \"category\": \"anchor_preservation\", \"positive\": true, \"files\": " +
			landscapeFiles("anchors", la.samples, xf) + ", \"expect\": {\"anchors\": " + anchors + "}}");
		std::vector<float> bad = la.samples;
		bad[(size_t)(4 * 32 + 3) * 256 + 7] += 1e-3f;
		item("{\"id\": \"anchors-modified\", \"category\": \"anchor_preservation\", \"positive\": false, \"files\": " +
			landscapeFiles("anchors-bad", bad, xf) + ", \"expect\": {\"anchors\": " + anchors + ", \"modified_file\": 5}}");
	}
	// Determinism: the same seed twice (identical), another seed (different)
	{
		xy::Profile p = xy::preset("Organic Evolution");
		xy::Landscape a, b, c;
		xy::generate(p, 1, &a, nullptr);
		xy::generate(p, 1, &b, nullptr);
		xy::generate(p, 2, &c, nullptr);
		item("{\"id\": \"determinism\", \"category\": \"determinism\", \"positive\": true, \"runs\": [" +
			table("det-seed1-run1", std::vector<float>(a.samples.begin(), a.samples.begin() + 32 * 256)) + ", " +
			table("det-seed1-run2", std::vector<float>(b.samples.begin(), b.samples.begin() + 32 * 256)) + ", " +
			table("det-seed2", std::vector<float>(c.samples.begin(), c.samples.begin() + 32 * 256)) +
			"], \"expect\": {\"identical\": [0, 1], \"different\": [0, 2]}}");
	}
	// Hardware comparison: the diagnostic pack's measurement is a separate procedure (HARDWARE_MEASUREMENT.md); its
	// analysis is validated by tools/hardware/analyse.py selftest. Recorded here as a pointer, not a fixture.
	item("{\"id\": \"hardware-comparison\", \"category\": \"hardware_comparison\", \"positive\": true, \"procedure\": "
		"\"docs/phase2/HARDWARE_MEASUREMENT.md\", \"selftest\": \"python3 tools/hardware/analyse.py selftest "
		"<diagnostic folder>\", \"expect\": {\"hypotheses_recovered\": 4}}");

	std::string manifest = "{\n  \"package\": \"Osiris Phase 2 fixtures\",\n  \"generator\": \"tools/phase2/make_p2_fixtures.cpp\",\n"
		"  \"landscape_version\": " + std::to_string(xy::LANDSCAPE_VERSION) + ",\n  \"seed\": \"0123456789ABCDEF\",\n"
		"  \"format\": \"WAV 16-bit PCM (the app's exporter rule), 32 waves x 256 samples per table; f32 little-endian raw\",\n"
		"  \"fixtures\": [\n" + items + "\n  ]\n}\n";
	put("manifest.json", manifest);
	printf("wrote the Phase 2 fixture package to %s\n", root.c_str());
	return 0;
}
