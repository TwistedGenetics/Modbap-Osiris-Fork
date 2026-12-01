// Diagnostic WavPak for physical Osiris measurements (Phase 2, docs/phase2/HARDWARE_MEASUREMENT.md).
//
//   build/make_diagnostic_wavpak <output folder>
//
// Writes <output>/Osiris/A..D/Osiris_<bank>_DIAG_<n>.wav (16-bit, 44.1 kHz, mono, 32 x 256 frames, the app's exporter
// PCM rule) and <output>/manifest.json describing what every file and wave holds and what each measurement reads.
// All content is synthesised here from sines; nothing third-party.
//
// Bank A, orientation and mapping: wave w of file f = fundamental (0 dB) + a FILE marker at harmonic 2 + f and a WAVE
//   marker at harmonic 40 + w (both -12 dB). The spectrum of a recording names the file and the wave being played; at
//   an in-between position the two neighbouring markers' levels give the crossfade law; sweeping past an end shows
//   clamping (the last marker stays) or wrapping (the first marker appears).
// Bank B, interpolation and playback: phase pairs along each axis (inverted, quadrature, identical), a harmonic 1/2
//   alternation (crossfade law), single high harmonics (in-cycle interpolation, images and aliasing), a level
//   staircase, a silence boundary; the rest are marked reference sines.
// Bank C, harmonic pitch: ladder rungs x1 x2 x3 x4 x5 x6 x8 (shared phase map), a ladder across the wave axis, the same
//   with independent phases (control), the same timbre at 16/32/64/127 harmonics, sub-oscillator phase references.
// Bank D, XY continuity: a coherent landscape (Analogue Morph preset, X = file, Y = wave as written: if the module
//   turns out to be the other way round, the same pack still tests continuity, transposed).

#include "landscape.hpp"
#include "osiriscard.hpp"
#include "quality.hpp"
#include "seeds.hpp"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <string>
#include <vector>

static const int N = 32, W = 256;
static const double PI = 3.14159265358979323846;

struct Partial {
	int k;
	double amp, phase;
};

struct FileSpec {
	std::string id, description, measures;
	std::vector<std::vector<Partial>> waves; // 32 waves
	std::vector<float> samples;              // filled for bank D
	std::string waveNote;                    // describes how waves differ within the file
};

static std::vector<float> renderWave(const std::vector<Partial> &ps) {
	std::vector<float> w(W, 0.f);
	for (int i = 0; i < W; i++) {
		double s = 0.0;
		for (const Partial &p : ps)
			s += p.amp * sin(2.0 * PI * p.k * i / W + p.phase);
		w[i] = (float)s;
	}
	return w;
}

static double dbAmp(double db) { return pow(10.0, db / 20.0); }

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

static bool writeWav(const std::string &path, const std::vector<float> &x) {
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
	le(s, 44100 * 2, 4);
	le(s, 2, 2);
	le(s, 16, 2);
	s += "data";
	le(s, (uint32_t)data.size(), 4);
	s += data;
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return false;
	bool ok = fwrite(s.data(), 1, s.size(), f) == s.size();
	fclose(f);
	return ok;
}

static std::string jsonEscape(const std::string &s) {
	std::string o;
	for (char c : s) {
		if (c == '"' || c == '\\')
			o += '\\';
		o += c;
	}
	return o;
}

static std::string partialsJson(const std::vector<Partial> &ps) {
	std::string o = "[";
	char b[120];
	for (size_t i = 0; i < ps.size(); i++) {
		snprintf(b, sizeof b, "%s{\"harmonic\":%d,\"amplitude\":%.6f,\"phase\":%.6f}", i ? "," : "", ps[i].k, ps[i].amp,
			ps[i].phase);
		o += b;
	}
	return o + "]";
}

static std::vector<Partial> marked(double ref, int f) {
	// reference sine with a quiet file marker (-24 dB) so filler files are identifiable
	return {{1, ref, 0.0}, {2 + f, ref * dbAmp(-24.0), 0.0}};
}

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <output folder>\n", argv[0]);
		return 2;
	}
	std::string out = argv[1];
	const double base = 0.6;
	std::vector<FileSpec> banks[4];

	// Bank A: orientation and mapping markers
	for (int f = 0; f < N; f++) {
		FileSpec s;
		s.id = "A" + std::to_string(f + 1);
		s.description = "Fundamental + file marker at harmonic " + std::to_string(2 + f) +
			" + wave marker at harmonic 40 + wave index (markers -12 dB)";
		s.measures = "M1 orientation, file-to-coordinate mapping, boundary; M2 crossfade law per axis";
		for (int w = 0; w < N; w++)
			s.waves.push_back({{1, base, 0.0}, {2 + f, base * dbAmp(-12.0), 0.0}, {40 + w, base * dbAmp(-12.0), 0.0}});
		s.waveNote = "wave w (1-32) has its marker at harmonic 39 + w";
		banks[0].push_back(s);
	}

	// Bank B: interpolation and playback
	for (int f = 0; f < N; f++) {
		FileSpec s;
		s.id = "B" + std::to_string(f + 1);
		std::vector<std::vector<Partial>> &wv = s.waves;
		for (int w = 0; w < N; w++) {
			bool odd = w & 1;
			switch (f) {
				case 0:
					wv.push_back({{1, base, odd ? PI : 0.0}});
					s.description = "Wave axis: sine alternating with the inverted sine";
					s.measures = "M3: a time-domain crossfade cancels midway (dip to silence); a spectral one doesn't";
					break;
				case 1:
					wv.push_back({{1, base, odd ? PI / 2 : 0.0}});
					s.description = "Wave axis: sine alternating with the quadrature (cosine) sine";
					s.measures = "M3: a linear time-domain crossfade dips 3.0 dB midway";
					break;
				case 2:
					wv.push_back({{1, base, 0.0}});
					s.description = "Reference: the same sine on every wave";
					s.measures = "Level reference for B1, B2, B4 and the file-axis pairs (B5-B8)";
					break;
				case 3:
					wv.push_back({{odd ? 2 : 1, base, 0.0}});
					s.description = "Wave axis: harmonic 1 alternating with harmonic 2";
					s.measures = "M2: the two partials' levels between waves give the crossfade law (linear, equal power, stepped)";
					break;
				case 4: case 6:
					wv.push_back({{1, base, 0.0}});
					s.description = "File axis pair: sine (files B5 and B7)";
					s.measures = "M3 on the file axis: B5 -> B6 inverted, B7 -> B8 quadrature";
					break;
				case 5:
					wv.push_back({{1, base, PI}});
					s.description = "File axis pair: inverted sine";
					s.measures = "M3 on the file axis (between B5 and B6)";
					break;
				case 7:
					wv.push_back({{1, base, PI / 2}});
					s.description = "File axis pair: quadrature sine";
					s.measures = "M3 on the file axis (between B7 and B8)";
					break;
				case 8: case 9: case 10: {
					int k = f == 8 ? 100 : (f == 9 ? 127 : 64);
					wv.push_back({{k, base, 0.0}});
					s.description = "Single harmonic " + std::to_string(k) + " on every wave";
					s.measures = "M4: in-cycle interpolation, images and aliasing at f0 = 110, 440, 880, 1760 Hz";
					break;
				}
				case 11: {
					std::vector<Partial> saw;
					for (int k = 1; k <= 127; k++)
						saw.push_back({k, base * 0.5 / k * 1.6, 0.0});
					wv.push_back(saw);
					s.description = "Full-bandwidth saw (harmonics 1-127) on every wave";
					s.measures = "M4: aliasing against pitch; the effective sample rate";
					break;
				}
				case 12:
					wv.push_back(w < 16 ? std::vector<Partial>() : std::vector<Partial>{{1, base, 0.0}});
					s.description = "Waves 1-16 silent, 17-32 sine";
					s.measures = "Boundary between silence and sound (how silent waves are played and crossfaded)";
					break;
				case 13:
					wv.push_back({{1, base * dbAmp(-(double)w), 0.0}});
					s.description = "Level staircase: wave w at -(w - 1) dB";
					s.measures = "Level law along the wave axis; amplitude resolution at each Fidelity setting (M7)";
					break;
				default:
					wv.push_back(marked(base, f));
					s.description = "Reference sine with a file marker at harmonic " + std::to_string(2 + f) + " (-24 dB)";
					s.measures = "Filler: identifies the file";
					break;
			}
		}
		s.waveNote = f < 4 || f == 12 || f == 13 ? "waves differ as described" : "all waves identical";
		banks[1].push_back(s);
	}

	// Bank C: harmonic ladder and pitch accuracy
	const int rungs[7] = {1, 2, 3, 4, 5, 6, 8};
	auto ladderWave = [&](int m, int maxK, bool sharedPhase, uint64_t seed) {
		std::vector<Partial> ps;
		for (int k = 1; k * m <= 127 && k <= maxK; k++) {
			int h = k * m;
			double phase = sharedPhase ? 0.0 : 2.0 * PI * (double)(seeds::mix(seeds::absorb(seed, (uint64_t)h)) >> 11) /
				9007199254740992.0;
			ps.push_back({h, base * 0.9 / k, phase});
		}
		return ps;
	};
	for (int f = 0; f < N; f++) {
		FileSpec s;
		s.id = "C" + std::to_string(f + 1);
		if (f < 7) {
			int m = rungs[f];
			for (int w = 0; w < N; w++)
				s.waves.push_back(ladderWave(m, 127, true, 1));
			s.description = "Ladder rung x" + std::to_string(m) + ": a saw-like spectrum moved to multiples of " +
				std::to_string(m) + " (kept harmonics: " + std::to_string(127 / m) + ")";
			s.measures = "Harmonic pitch accuracy: the perceived pitch should be " + std::to_string(m) + " x f0 (M6 with the sub)";
			s.waveNote = "all waves identical";
		}
		else if (f == 7 || f == 8) {
			bool shared = f == 7;
			for (int w = 0; w < N; w++) {
				int q = w * 7 / N;
				s.waves.push_back(ladderWave(rungs[q], 127, shared, 2));
			}
			s.description = std::string("Ladder across the wave axis (x1 to x8, plateaus of 4-5 waves), ") +
				(shared ? "shared phases" : "independent random phases (control)");
			s.measures = "Crossfades between rungs: chord or glide, and level dips (shared against independent phases)";
			s.waveNote = "wave w is rung x[1,2,3,4,5,6,8][floor(7 (w-1) / 32)]";
		}
		else if (f >= 9 && f <= 12) {
			int kmax = f == 9 ? 16 : (f == 10 ? 32 : (f == 11 ? 64 : 127));
			for (int w = 0; w < N; w++)
				s.waves.push_back(ladderWave(1, kmax, true, 3));
			s.description = "Saw-like spectrum with " + std::to_string(kmax) + " harmonics";
			s.measures = "Register-specific bandwidth: aliasing against pitch for each harmonic count (M4)";
			s.waveNote = "all waves identical";
		}
		else if (f >= 13 && f <= 16) {
			double ph = (f - 13) * PI / 2;
			for (int w = 0; w < N; w++)
				s.waves.push_back({{1, base, ph}});
			char b[80];
			snprintf(b, sizeof b, "Sine at phase %d degrees", (f - 13) * 90);
			s.description = b;
			s.measures = "Sub-oscillator phase relation to the main wave (M6: record main and sub outputs together)";
			s.waveNote = "all waves identical";
		}
		else {
			for (int w = 0; w < N; w++)
				s.waves.push_back(marked(base, f));
			s.description = "Reference sine with a file marker at harmonic " + std::to_string(2 + f) + " (-24 dB)";
			s.measures = "Filler: identifies the file";
			s.waveNote = "all waves identical";
		}
		banks[2].push_back(s);
	}

	// Bank D: a coherent landscape, written X = file, Y = wave
	{
		xy::Profile p = xy::preset("Analogue Morph");
		xy::Landscape l;
		std::vector<std::string> problems;
		if (!xy::generate(p, 0x0D1A600000000001ull, &l, &problems)) {
			fprintf(stderr, "landscape: %s\n", problems.empty() ? "?" : problems[0].c_str());
			return 1;
		}
		xy::AxisMapping m;
		for (int f = 0; f < N; f++) {
			FileSpec s;
			s.id = "D" + std::to_string(f + 1);
			s.description = "Analogue Morph landscape column " + std::to_string(f + 1) +
				" (X: triangle -> square; Y: brightness 0.2 -> 0.9)";
			s.measures = "XY continuity on the module: sweep both knobs; listen for steps, dips or clicks";
			s.waveNote = "landscape cells (x = file, y = wave)";
			for (int w = 0; w < N; w++) {
				int x, y;
				m.fromCard(f, w, &x, &y);
				s.samples.insert(s.samples.end(), l.wave(x, y), l.wave(x, y) + W);
			}
			banks[3].push_back(s);
		}
	}

	// Write
	std::string manifest = "{\n  \"pack\": \"DIAG\",\n  \"generator\": \"tools/hardware/make_diagnostic_wavpak.cpp\",\n"
		"  \"format\": \"16-bit PCM, 44.1 kHz header, mono, 32 waves x 256 samples per file\",\n"
		"  \"phase_convention\": \"wave(n) = sum amplitude * sin(2 pi harmonic n / 256 + phase), n = 0..255\",\n"
		"  \"files\": [\n";
	int written = 0;
	for (int b = 0; b < 4; b++) {
		std::string folder = out + "/Osiris/" + std::string(1, osiris::bankLetter(b));
		mkdirs(folder);
		for (int f = 0; f < N; f++) {
			FileSpec &s = banks[b][f];
			std::vector<float> table;
			if (!s.samples.empty())
				table = s.samples;
			else {
				// one gain per file so its waves keep their relative levels; peak 0.9
				for (auto &ps : s.waves) {
					std::vector<float> w = renderWave(ps);
					table.insert(table.end(), w.begin(), w.end());
				}
				double pk = 0.0;
				for (float v : table)
					pk = std::max(pk, (double)fabs(v));
				if (pk > 0.0)
					for (float &v : table)
						v = (float)(v * 0.9 / pk);
			}
			std::string name = osiris::fileName(b, "DIAG", "", f + 1, false);
			if (!writeWav(folder + "/" + name, table)) {
				fprintf(stderr, "can't write %s\n", name.c_str());
				return 1;
			}
			written++;
			manifest += std::string(written > 1 ? ",\n" : "") + "    {\"id\": \"" + s.id + "\", \"bank\": \"" +
				std::string(1, osiris::bankLetter(b)) + "\", \"slot\": " + std::to_string(f + 1) + ", \"file\": \"" +
				name + "\", \"description\": \"" + jsonEscape(s.description) + "\", \"measures\": \"" +
				jsonEscape(s.measures) + "\", \"waves\": \"" + jsonEscape(s.waveNote) + "\"";
			if (s.samples.empty()) {
				manifest += ", \"partials\": [";
				for (int w = 0; w < N; w++)
					manifest += (w ? "," : "") + partialsJson(s.waves[w]);
				manifest += "]";
			}
			std::vector<int16_t> pcm = qa::canonicalPcm(table);
			manifest += ", \"pcm_hash\": \"" + seeds::toHex(qa::pcmHash(pcm)) + "\"}";
		}
	}
	manifest += "\n  ]\n}\n";
	FILE *mf = fopen((out + "/manifest.json").c_str(), "w");
	if (!mf)
		return 1;
	fputs(manifest.c_str(), mf);
	fclose(mf);
	printf("wrote %d files and manifest.json to %s\n", written, out.c_str());
	return 0;
}
