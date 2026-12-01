// Automated end-to-end GUI run of the Generate WavPak window (Milestone 5), used in screenshot mode.
//
// Drives the real window through scripted clicks (uiscript.hpp): each click runs the button's own code, exactly as a
// mouse click would. Covers: opening the window from the SD Card page, the four-bank configuration, Pull from Editor,
// source preview, mutation and advanced DSP controls, generation with progress, unresolved-slot handling, auditioning,
// commit (with the replace confirmation), export to a folder through the SD Card page's export dialog (fresh, merge,
// backup, cancel), file-by-file validation and re-import, saving and reopening the project, regenerating from the
// reopened session, and Undo. Writes a report next to the screenshots. Never touches a mounted SD card: the export goes
// to OSIRIS_EXPORT_DIR (default: <screenshot dir>/export).

#include "OsirisEdit.hpp"
#include "cardio.hpp"
#include "cardpage.hpp"
#include "uiscript.hpp"
#include "wavpak.hpp"
#include "wavpak_card.hpp"
#include "wavpak_export.hpp"
#include "wavpak_session.hpp"
#include "wavpak_library.hpp"
#include "wavpakdialog.hpp"
#include "intelligence.hpp"
#include "landscape.hpp"
#include "seeds.hpp"

#include "imgui.h"
#include <SDL.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <complex>
#include <functional>
#include <math.h>
#include <set>
#include <sstream>
#include <string>
#include <vector>

void uiSetPage(int page);
snap::Library *wavpakLibraryForIntelligence();

namespace {

struct Step {
	std::function<void()> act;
	std::function<bool()> ready;
	std::string shot;
};

std::vector<Step> steps;
size_t current = 0;
bool acted = false;
int waited = 0, settled = 0;
std::string outDir, exportDir;
std::ostringstream report;
int failures = 0;
pak::CardImage beforeCommit, afterCommit;
std::string listingBefore;
uint64_t editorBefore = 0;

uint64_t editorFingerprint() {
	uint64_t h = 1469598103934665603ULL;
	for (int w = 0; w < BANK_LEN; w++)
		for (int i = 0; i < WAVE_LEN; i++) {
			uint32_t bits;
			memcpy(&bits, &currentBank.waves[w].samples[i], 4);
			h = (h ^ bits) * 1099511628211ULL;
			memcpy(&bits, &currentBank.waves[w].postSamples[i], 4);
			h = (h ^ bits) * 1099511628211ULL;
		}
	return h;
}

void check(bool ok, const std::string &what) {
	report << (ok ? "PASS  " : "FAIL  ") << what << "\n";
	if (!ok)
		failures++;
}

std::string listing(const std::string &dir) {
	// Every file under dir with its size, sorted (to see that Cancel changed nothing)
	std::vector<std::string> out;
	std::function<void(const std::string &)> walk = [&](const std::string &d) {
		DIR *h = opendir(d.c_str());
		if (!h)
			return;
		while (struct dirent *e = readdir(h)) {
			std::string n = e->d_name;
			if (n == "." || n == "..")
				continue;
			std::string p = d + "/" + n;
			struct stat st;
			if (stat(p.c_str(), &st) != 0)
				continue;
			if (S_ISDIR(st.st_mode))
				walk(p);
			else
				out.push_back(p + " " + std::to_string((long long)st.st_size));
		}
		closedir(h);
	};
	walk(dir);
	std::sort(out.begin(), out.end());
	std::string s;
	for (const std::string &x : out)
		s += x + "\n";
	return s;
}

void click(const char *label) {
	uiScriptQueue(label);
}

bool idle() {
	return uiScriptIdle();
}

void add(std::function<void()> act, std::function<bool()> ready, const std::string &shot = "") {
	steps.push_back(Step{act, ready, shot});
}

void auditNow(const std::string &shot) {
	std::vector<std::string> problems = uiAuditProblems();
	report << "      layout " << shot << ": " << uiAuditCount() << " buttons, " << problems.size() << " problems\n";
	for (const std::string &p : problems)
		report << "        " << p << "\n";
	if (!problems.empty())
		failures++;
}


// ---------------------------------------------------------------------------------------------------------------------
// Audio path tests (OS-022): the audio callback's own output, captured while the real buttons drive playback

struct AudioMeasure {
	size_t n = 0;
	double peak = 0, rmsDb = -400, dc = 0, f0 = 0, f0Blind = 0, comb = 0, periodicity = 0, centroidStd = 0;
	int clipped = 0, nonFinite = 0, zeroRun = 0;
	std::vector<double> harm; // harmonics 1..16 at f0, normalised
	bool silent() const { return rmsDb < -90.0; }
};

std::ostringstream audioCsv;
bool alwaysReady() {
	return true;
}
int audioCaptures = 0;

std::vector<double> harmonicsAt(const std::vector<float> &x, size_t start, size_t len, double f0, int sr) {
	std::vector<double> h(17, 0.0);
	double norm = 0;
	for (int k = 1; k <= 16; k++) {
		double re = 0, im = 0, w = 2.0 * M_PI * k * f0 / sr;
		for (size_t n = 0; n < len && start + n < x.size(); n++) {
			re += x[start + n] * cos(w * n);
			im -= x[start + n] * sin(w * n);
		}
		h[k] = sqrt(re * re + im * im);
		norm += h[k] * h[k];
	}
	norm = sqrt(norm);
	for (double &v : h)
		v = norm > 0 ? v / norm : 0;
	return h;
}

/** Harmonics 1..16 of one wave of a table (as the preview spreads the table over BANK_LEN waves), normalised */
std::vector<double> tableHarmonics(const std::vector<float> &table, int waves, float z) {
	float pos = BANK_LEN > 1 ? z * (waves - 1) / (BANK_LEN - 1) : 0.f;
	int a = (int)floorf(pos), c = std::min(a + 1, waves - 1);
	float t = pos - a;
	std::vector<double> h(17, 0.0);
	double norm = 0;
	for (int k = 1; k <= 16; k++) {
		double re = 0, im = 0;
		for (int i = 0; i < WAVE_LEN; i++) {
			double v = table[(size_t)a * WAVE_LEN + i] * (1 - t) + table[(size_t)c * WAVE_LEN + i] * t;
			re += v * cos(2 * M_PI * k * i / WAVE_LEN);
			im -= v * sin(2 * M_PI * k * i / WAVE_LEN);
		}
		h[k] = sqrt(re * re + im * im);
		norm += h[k] * h[k];
	}
	norm = sqrt(norm);
	for (double &v : h)
		v = norm > 0 ? v / norm : 0;
	return h;
}

double cosine(const std::vector<double> &a, const std::vector<double> &b) {
	double s = 0;
	for (size_t k = 1; k < a.size() && k < b.size(); k++)
		s += a[k] * b[k];
	return s;
}

double captureExpectF0 = 220.0;
std::vector<float> lastCapture;

AudioMeasure analyseAudio(const std::vector<float> &x, int sr, double expectF0) {
	AudioMeasure m;
	m.n = x.size();
	double ss = 0, sum = 0;
	int run = 0;
	for (float v : x) {
		if (!(v == v) || v > 1e30f || v < -1e30f) {
			m.nonFinite++;
			continue;
		}
		m.peak = std::max(m.peak, (double)fabsf(v));
		ss += (double)v * v;
		sum += v;
		m.clipped += fabsf(v) >= 0.999f;
		run = v == 0.f ? run + 1 : 0;
		m.zeroRun = std::max(m.zeroRun, run);
	}
	m.rmsDb = x.empty() || ss <= 0 ? -400.0 : 10.0 * log10(ss / x.size());
	m.dc = x.empty() ? 0 : sum / x.size();
	if (m.silent() || x.size() < 12000)
		return m;
	// Fundamental. The comb test: the share of the signal's energy that lies on the harmonics of a frequency f
	// (+-1 FFT bin, Hann window). A table played at f puts all its energy there, whatever its harmonic content (a table
	// without a fundamental still has its period); at the wrong pitch most energy falls between the teeth. f0 is the
	// frequency within 15% of the requested pitch that gathers the most energy, and comb_fraction how much: that's
	// how pitch is verified, since a strong upper harmonic can mislead a blind estimator. The blind estimate (the
	// lowest-lag autocorrelation peak) is reported too.
	size_t start = 2048;
	const size_t L = 16384;
	if (x.size() < start + L)
		return m;
	std::vector<std::complex<double>> F(L);
	for (size_t n = 0; n < L; n++)
		F[n] = x[start + n] * (0.5 - 0.5 * cos(2 * M_PI * n / (L - 1)));
	for (size_t i = 1, j = 0; i < L; i++) {
		size_t bit = L >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
			std::swap(F[i], F[j]);
	}
	for (size_t len = 2; len <= L; len <<= 1) {
		std::complex<double> wl = std::polar(1.0, -2 * M_PI / len);
		for (size_t i = 0; i < L; i += len) {
			std::complex<double> w(1);
			for (size_t j = 0; j < len / 2; j++) {
				std::complex<double> u = F[i + j], v = F[i + j + len / 2] * w;
				F[i + j] = u + v;
				F[i + j + len / 2] = u - v;
				w *= wl;
			}
		}
	}
	std::vector<double> P(L / 2);
	double total = 0;
	for (size_t k = 1; k < L / 2; k++)
		total += P[k] = std::norm(F[k]);
	double binHz = (double)sr / L;
	auto comb = [&](double f) {
		double got = 0;
		for (int h = 1; h * f < sr / 2.0 - 2 * binHz; h++) {
			int c = (int)lround(h * f / binHz);
			for (int b = std::max(1, c - 1); b <= std::min((int)L / 2 - 1, c + 1); b++)
				got += P[b];
		}
		return total > 0 ? got / total : 0;
	};
	if (expectF0 > 0) {
		double bestF = expectF0, bestC = -1;
		for (double f = expectF0 * 0.85; f <= expectF0 * 1.15; f += 0.02) {
			double c = comb(f);
			if (c > bestC + 1e-12)
				bestC = c, bestF = f;
		}
		m.f0 = bestF;
		m.comb = bestC;
	}
	{
		// Blind: autocorrelation, the smallest lag nearly as correlated as the best
		int lo = sr / 2000, hi = sr / 20;
		size_t len = 8192;
		std::vector<double> r(hi + 2, 0.0);
		double e0 = 0;
		for (size_t n = 0; n < len; n++)
			e0 += (double)x[start + n] * x[start + n];
		int best = lo;
		for (int l = lo; l <= hi; l++) {
			double c = 0, e1 = 0;
			for (size_t n = 0; n < len; n++) {
				c += (double)x[start + n] * x[start + n + l];
				e1 += (double)x[start + n + l] * x[start + n + l];
			}
			r[l] = c / sqrt(std::max(1e-30, e0 * e1));
			if (r[l] > r[best])
				best = l;
		}
		for (int l = lo + 1; l < best; l++)
			if (r[l] > 0.97 * r[best] && r[l] >= r[l - 1] && r[l] >= r[l + 1]) {
				best = l;
				break;
			}
		m.f0Blind = (double)sr / best;
		if (m.f0 <= 0)
			m.f0 = m.f0Blind;
	}
	// Periodicity: correlation between the signal and itself one period later
	{
		double lag = sr / m.f0;
		int l = (int)lround(lag);
		double c = 0, e0 = 0, e1 = 0;
		for (size_t n = 0; n < 8192; n++) {
			double a0 = x[start + n], a1 = x[start + n + l];
			c += a0 * a1, e0 += a0 * a0, e1 += a1 * a1;
		}
		m.periodicity = c / sqrt(std::max(1e-30, e0 * e1));
	}
	size_t periods = (size_t)std::max(1.0, floor(8192.0 / (sr / m.f0)));
	m.harm = harmonicsAt(x, start, (size_t)llround(periods * sr / m.f0), m.f0, sr);
	// Spectral centroid of harmonics 1..16 per 2048-sample frame: moves when the table is scanned
	std::vector<double> cs;
	for (size_t f = start; f + 2048 <= x.size(); f += 2048) {
		std::vector<double> h = harmonicsAt(x, f, 2048, m.f0, sr);
		double num = 0, den = 0;
		for (int k = 1; k <= 16; k++)
			num += k * h[k] * h[k], den += h[k] * h[k];
		cs.push_back(den > 0 ? num / den : 0);
	}
	double mean = 0, var = 0;
	for (double c : cs)
		mean += c / cs.size();
	for (double c : cs)
		var += (c - mean) * (c - mean) / cs.size();
	m.centroidStd = sqrt(var);
	return m;
}

void saveCapture(const std::string &name, const std::vector<float> &x, int sr) {
	std::string path = outDir + "/audio/" + name + ".wav";
	mkdir((outDir + "/audio").c_str(), 0755);
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		return;
	uint32_t dataBytes = (uint32_t)x.size() * 2;
	auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
	auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
	fwrite("RIFF", 1, 4, f);
	u32(36 + dataBytes);
	fwrite("WAVEfmt ", 1, 8, f);
	u32(16), u16(1), u16(1), u32(sr), u32(sr * 2), u16(2), u16(16);
	fwrite("data", 1, 4, f);
	u32(dataBytes);
	for (float v : x) {
		float c = std::max(-1.f, std::min(1.f, v == v ? v : 0.f));
		int16_t s = (int16_t)lrintf(c * 32767.f);
		fwrite(&s, 2, 1, f);
	}
	fclose(f);
}

std::string fmtAudio(const AudioMeasure &m) {
	char t[300];
	snprintf(t, sizeof(t), "peak %.3f, RMS %.1f dBFS, DC %.5f, f0 %.2f Hz (energy on its harmonics %.4f; blind estimate "
		"%.2f Hz), periodicity %.4f, clipped %d, non-finite %d, longest zero run %d, centroid std %.3f, %zu samples", m.peak,
		m.rmsDb, m.dc, m.f0, m.comb, m.f0Blind, m.periodicity, m.clipped, m.nonFinite, m.zeroRun, m.centroidStd, m.n);
	return t;
}

/** Three steps: set up (then settle), capture `seconds` of the callback's output, then analyse it */
void addCapture(const std::string &name, std::function<void()> setup, std::function<void(const AudioMeasure &)> analyse,
	double seconds = 0.45, const std::string &shot = "") {
	add(setup, [] { return idle() && ++waited > 10; }, shot);
	add([seconds] { audioCaptureStart((size_t)(std::max(8000, audioSampleRate()) * seconds)); },
		[seconds] { return audioCaptureSize() >= (size_t)(std::max(8000, audioSampleRate()) * seconds); }, "");
	add([name, analyse] {
		std::vector<float> x = audioCaptureTake();
		int sr = audioSampleRate();
		AudioMeasure m = analyseAudio(x, sr, captureExpectF0);
		lastCapture = x;
		saveCapture(name, x, sr);
		audioCaptures++;
		audioCsv << name << "," << m.n << "," << m.peak << "," << m.rmsDb << "," << m.dc << "," << m.f0 << "," << m.comb << ","
		         << m.f0Blind << "," << m.periodicity
		         << "," << m.clipped << "," << m.nonFinite << "," << m.zeroRun << "," << m.centroidStd << "\n";
		report << "      audio " << name << ": " << fmtAudio(m) << "\n";
		analyse(m);
	}, alwaysReady, "");
}

/** Plays card slot (b, s) through the SD Card page's own Play button, at wave z, 220 Hz, -12 dB, no scan */
float chosenZ = 0.f;

void auditionSlot(int b, int s, float z = 0.f) {
	uiSetPage(5);
	cardSelect(b, s);
	// z < 0: the table's loudest wave (a table made from a source can carry the source's silent waves: here the
	// editor's, which the legacy screenshot pages blank in the full run)
	if (z < 0.f) {
		const osiris::Slot &slot = cardGet()->slots[b][s];
		int best = 0;
		double bestE = -1;
		for (int w = 0; w < slot.waveCount; w++) {
			double e = 0;
			for (int i = 0; i < WAVE_LEN; i++)
				e += slot.samples[(size_t)w * WAVE_LEN + i] * slot.samples[(size_t)w * WAVE_LEN + i];
			if (e > bestE)
				bestE = e, best = w;
		}
		z = slot.waveCount > 1 ? (float)best * (BANK_LEN - 1) / (slot.waveCount - 1) : 0.f;
	}
	chosenZ = z;
	playFrequency = 220.f;
	playFineCents = 0.f;
	playVolume = -12.f;
	captureExpectF0 = 220.0;
	morphZSpeed = 0.f;
	morphZ = z;
	morphInterpolate = true;
	if (!playEnabled)
		click("Play##audition");
}

/** The audition plays (b, s): not silent, at the pitch, continuous, and the slot's own wave */
void expectSlot(const AudioMeasure &m, int b, int s, const std::string &what, float z = 0.f, double f0 = 220.0) {
	if (z < 0.f)
		z = chosenZ;
	const osiris::Slot &slot = cardGet()->slots[b][s];
	std::vector<double> want = tableHarmonics(slot.samples, slot.waveCount, z);
	double match = m.harm.empty() ? 0 : cosine(m.harm, want);
	char t[300];
	snprintf(t, sizeof(t), "%s (%c%d %s): audible, %.2f Hz (want %.2f; %.4f of the energy on its harmonics), wave match "
		"%.4f, no clipping, no invalid samples, no dropouts", what.c_str(), 'A' + b, s + 1, slot.name.c_str(), m.f0, f0,
		m.comb, match);
	bool ok = !m.silent() && fabs(m.f0 / f0 - 1.0) < 0.005 && m.comb > 0.98 && match > 0.99 && m.clipped == 0 &&
		m.nonFinite == 0 && m.zeroRun < 64 && m.periodicity > 0.95 && fabs(m.dc) < 0.01;
	check(ok, t);
	if (!ok) {
		// What the audition thought it was doing
		int bad = 0;
		double peak = 0;
		for (float v : slot.samples) {
			bad += !(v == v) || v > 1e30f || v < -1e30f;
			peak = std::max(peak, (double)fabsf(v));
		}
		report << "        diagnostics: playEnabled " << playEnabled << ", audition problem \"" << cardAuditionProblem()
		       << "\", slot filled " << slot.filled << ", waves " << slot.waveCount << ", samples " << slot.samples.size()
		       << ", non-finite " << bad << ", table peak " << peak << ", output " << audioStatus() << ", volume "
		       << playVolume << ", morphZ " << morphZ << "\n";
		saveCapture(std::string("failed-slot-") + (char)('A' + b) + std::to_string(s + 1) + "-table", slot.samples, 44100);
	}
}

Bank savedEditor;
AudioMeasure lastLoud;
std::vector<double> otherWave;

void addAudioSteps(const std::string &phase) {
	if (phase == "demo") {
		add([] {
			report << "\nAudio path tests (OS-022): " << audioStatus() << "\n";
			check(audioOk(), "an audio output is open (" + audioStatus() + ")");
			cardSetAuditionOnSelect(false);
			playEnabled = false;
		}, alwaysReady, "");
		// The defect as reported: the SD Card page's transport played the editor's table, which is empty on a fresh
		// install (no autosave). Recreated through the same path: an empty editor table, played.
		addCapture("reported-defect-empty-editor", [] {
			savedEditor = currentBank;
			currentBank.clear();
			uiSetPage(0);
			playEnabled = true;
		}, [](const AudioMeasure &m) {
			check(m.silent(), "reported defect reproduced: playing the editor's empty table gives digital silence");
		});
		add([] {
			playEnabled = false;
			currentBank = savedEditor;
		}, [] { return ++waited > 10; }, "");
		// Negative control: the test must see silence when nothing is playing
		addCapture("negative-control-stopped", [] { uiSetPage(5); playEnabled = false; }, [](const AudioMeasure &m) {
			check(m.silent() && m.peak == 0.0, "negative control: stopped playback is detected as silent");
		});
		addCapture("bank-a-imported", [] { auditionSlot(0, 2); }, [](const AudioMeasure &m) {
			expectSlot(m, 0, 2, "imported table, bank A");
			lastLoud = m;
		}, 0.45, "audio-01-sdcard-playing");
		addCapture("bank-b-imported", [] { auditionSlot(1, 4); }, [](const AudioMeasure &m) {
			expectSlot(m, 1, 4, "imported table, bank B (switched while playing)");
			const osiris::Slot &a = cardGet()->slots[0][2];
			double other = cosine(m.harm, tableHarmonics(a.samples, a.waveCount, 0.f));
			check(other < 0.99, "switching slots changed the sound (match to the previous slot " + std::to_string(other) + ")");
		});
		addCapture("bank-c-64-waves", [] { auditionSlot(2, 1, 9.f); }, [](const AudioMeasure &m) {
			expectSlot(m, 2, 1, "64-wave imported table, bank C, position 9", 9.f);
		});
		addCapture("pitch-110", [] { auditionSlot(0, 2); playFrequency = 110.f; captureExpectF0 = 110.0; }, [](const AudioMeasure &m) {
			expectSlot(m, 0, 2, "pitch 110 Hz", 0.f, 110.0);
			// Negative control for the pitch measurement: the same audio measured against a semitone higher is rejected
			AudioMeasure w = analyseAudio(lastCapture, audioSampleRate(), 110.0 * pow(2.0, 1.0 / 12.0));
			check(fabs(w.f0 / (110.0 * pow(2.0, 1.0 / 12.0)) - 1.0) > 0.005,
				"negative control: 110 Hz playback measured against 116.5 Hz is detected as the wrong pitch (" + std::to_string(w.f0) + " Hz)");
		});
		addCapture("pitch-440-fine+50", [] { auditionSlot(0, 2); playFrequency = 440.f; playFineCents = 50.f; captureExpectF0 = 440.0 * pow(2.0, 50.0 / 1200.0); },
			[](const AudioMeasure &m) {
				expectSlot(m, 0, 2, "pitch 440 Hz + 50 cents", 0.f, 440.0 * pow(2.0, 50.0 / 1200.0));
			});
		addCapture("volume-minus-24", [] { auditionSlot(0, 2); playVolume = -24.f; }, [](const AudioMeasure &m) {
			double drop = lastLoud.rmsDb - m.rmsDb;
			check(fabs(drop - 12.0) < 0.3, "volume -24 dB against -12 dB: RMS " + std::to_string(drop) + " dB lower (want 12)");
		});
		static double scanOffStd = 0;
		addCapture("scan-off", [] { auditionSlot(2, 0, 20.f); }, [](const AudioMeasure &m) {
			scanOffStd = m.centroidStd;
			check(!m.silent() && m.centroidStd < 0.1, "scanning off: the spectrum stays put (centroid std " + std::to_string(m.centroidStd) + ")");
		}, 0.8);
		addCapture("scan-2hz-ping-pong", [] { auditionSlot(2, 0, 20.f); morphZSpeed = 2.f; morphZDirection = 2; }, [](const AudioMeasure &m) {
			check(!m.silent() && m.centroidStd > 0.3 && m.centroidStd > 5 * scanOffStd,
				"scanning at 2 Hz (ping-pong): the spectrum moves (centroid std " + std::to_string(m.centroidStd) + ")");
		}, 0.8);
		addCapture("scan-2hz-backward", [] { auditionSlot(2, 0, 20.f); morphZSpeed = 2.f; morphZDirection = 1; }, [](const AudioMeasure &m) {
			check(!m.silent() && m.centroidStd > 0.3, "scanning backward: the spectrum moves (centroid std " + std::to_string(m.centroidStd) + ")");
			morphZSpeed = 0.f;
			morphZDirection = 0;
		}, 0.8);
		addCapture("stopped-after-play", [] { auditionSlot(0, 2); click("Stop##audition"); }, [](const AudioMeasure &m) {
			check(m.silent(), "Stop ends audible playback");
		});
		addCapture("empty-slot", [] { uiSetPage(5); cardSelect(3, 0); playEnabled = true; }, [](const AudioMeasure &m) {
			check(m.silent() && cardAuditionProblem().find("Empty slot") == 0,
				"an empty slot plays nothing and says so (\"" + cardAuditionProblem() + "\")");
		});
		addCapture("invalid-slot", [] {
			osiris::Slot *d = cardSlot(3, 1);
			d->filled = true;
			d->waveCount = 32;
			d->name = "Broken";
			d->samples.assign(32 * WAVE_LEN, 0.5f);
			d->samples[100] = NAN;
			uiSetPage(5);
			cardSelect(3, 1);
			playEnabled = true;
		}, [](const AudioMeasure &m) {
			check(m.silent() && m.nonFinite == 0 && cardAuditionProblem().find("Invalid waveform data") == 0,
				"a slot with invalid samples is refused, plays nothing and says so (\"" + cardAuditionProblem() + "\")");
			cardSlot(3, 1)->clear();
		});
		addCapture("after-screen-switch", [] {
			playEnabled = false;
			uiSetPage(0);
		}, [](const AudioMeasure &) {});
		addCapture("back-on-sdcard", [] { auditionSlot(1, 4); }, [](const AudioMeasure &m) {
			expectSlot(m, 1, 4, "after the Editor page and back");
		});
		addCapture("device-reopened", [] {
			auditionSlot(1, 4);
			audioOpen(-1); // the device closed and opened again, as when the output changes
		}, [](const AudioMeasure &m) {
			expectSlot(m, 1, 4, "after the output device was reopened");
			check(audioOk(), "the reopened device reports itself ready: " + audioStatus());
		});
		add([] { playEnabled = false; }, [] { return ++waited > 10; }, "");
	}
	else if (phase == "generated") {
		addCapture("generated-synthesis-bank-b", [] { auditionSlot(1, 6); }, [](const AudioMeasure &m) {
			expectSlot(m, 1, 6, "generated table (random synthesis)");
		}, 0.45, "audio-02-sdcard-generated");
		addCapture("generated-mutation-bank-c", [] { auditionSlot(2, 6, -1.f); }, [](const AudioMeasure &m) {
			expectSlot(m, 2, 6, "genetically mutated table (source mutation), its loudest wave", -1.f);
		});
		addCapture("generated-hybrid-bank-d", [] { auditionSlot(3, 6, -1.f); }, [](const AudioMeasure &m) {
			expectSlot(m, 3, 6, "hybrid table, its loudest wave", -1.f);
		});
		addCapture("generated-bank-a", [] { auditionSlot(0, 6); }, [](const AudioMeasure &m) {
			expectSlot(m, 0, 6, "generated table, bank A");
		});
		add([] { playEnabled = false; }, [] { return ++waited > 10; }, "");
	}
	else if (phase == "reopened") {
		addCapture("reopened-project", [] { auditionSlot(1, 9); }, [](const AudioMeasure &m) {
			expectSlot(m, 1, 9, "after the project was reopened");
		});
		add([] { playEnabled = false; }, [] { return ++waited > 10; }, "");
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Phase 2, P2-1: OSIRIS INTELLIGENCE (XY designer, anchors from Pull from Editor, axis mapping, staging with a locked
// slot, the 32 x 32 preview through the real audio callback, commit, project round trip, exact reproduction, undo),
// and the legacy 8 x 8 editor preview still working.

/** Harmonics 1..16 of one 256-sample wave, normalised */
std::vector<double> waveHarmonics(const float *w) {
	std::vector<double> h(17, 0.0);
	double norm = 0;
	for (int k = 1; k <= 16; k++) {
		double re = 0, im = 0;
		for (int i = 0; i < WAVE_LEN; i++) {
			re += w[i] * cos(2 * M_PI * k * i / WAVE_LEN);
			im -= w[i] * sin(2 * M_PI * k * i / WAVE_LEN);
		}
		h[k] = sqrt(re * re + im * im);
		norm += h[k] * h[k];
	}
	norm = sqrt(norm);
	for (double &v : h)
		v = norm > 0 ? v / norm : 0;
	return h;
}

pak::CardImage p2Before, p2Staged;
int p2SourcesBefore = 0;
int p2Snapshot = 0;
uint64_t p2Hash = 0;

void addIntelligenceSteps() {
	auto always = [] { return true; };
	add([] {
		report << "\nPhase 2, P2-1: OSIRIS INTELLIGENCE\n";
		uiSetPage(5);
		click("Generate WavPak...");
	}, [] { return idle() && wavpakDialogOpen(); }, "");
	add([] {
		// The same source on every run: the test bank, reloaded into the editor (the legacy screenshot pages of the
		// full run blank some of the editor's waves, which would change the landscape from one run type to another)
		const char *bank = getenv("OSIRIS_SCREENSHOT_BANK");
		int n = currentBank.loadWAV(bank ? bank : "banks/ROM A.wav");
		report << "      editor reloaded from the test bank for the Phase 2 source (" << n << " waves)\n";
		wavpakSetMode(0);
		wavpakSetBankTab(0);
		click("scope:Table");
		click("rep:As heard");
		click("PULL FROM EDITOR");
	}, idle, "");
	add([] {
		// a slot to protect: B3
		wavpakSelect(1, 2);
		osiris::Card *c = cardGet();
		if (!cardImage(*c).slots[1][2].filled)
			report << "      (B3 is empty on the card; the lock still has to keep it empty)\n";
		click("Lock Slot");
	}, idle, "");
	add([] { click("mode:OSIRIS INTELLIGENCE"); }, idle, "p2-01-intelligence-mode");
	add([] {
		snap::Library *lib = wavpakLibraryForIntelligence();
		std::vector<int> ids = lib->ids();
		p2Snapshot = ids.empty() ? 0 : ids.back();
		check(p2Snapshot != 0, "a captured source is available for anchors");
		intel::scriptPreset("Analogue Morph");
		intel::scriptSeed(0x0123456789ABCDEFull);
		intel::scriptMapping(true, false, false);
		click("Load Preset");
		click("xybank:Bank B");
		click("topology-Y:Mirrored");
		click("Add Parameter to X");
		intel::scriptAnchorSource(p2Snapshot); // the source just captured (the full run has an older one too)
		click("placement:Along a row");
		click("Add Anchors");
	}, idle, "p2-02-designer-anchors");
	add([] {
		const xy::Profile &p = intel::profile();
		check(p.y.topology == xy::MIRRORED, "designer: the Y axis topology button set Mirrored");
		check(p.x.assignments.size() == 2, "designer: Add Parameter to X added an assignment (" +
			std::to_string(p.x.assignments.size()) + ")");
		const snap::Snapshot *sn = wavpakLibraryForIntelligence()->get(p2Snapshot);
		bool exact = sn && p.anchors.size() == 32;
		for (size_t i = 0; exact && i < p.anchors.size(); i++) {
			int w = sn->count() == 1 ? 0 : (int)lround((double)p.anchors[i].x * (sn->count() - 1) / 31);
			exact = p.anchors[i].y == 0 && memcmp(p.anchors[i].wave.data(), sn->wave(w), 256 * sizeof(float)) == 0;
		}
		check(exact, "Pull from Editor: the captured table placed along row Y = 1 as 32 protected anchors, bit for bit");
		// the mirrored Y axis would make row 32 the same as row 1, which already holds anchors: back to open
		click("topology-Y:Open");
		p2Before = wavpakStagedImage();
		click("Generate Landscape into Bank B");
	}, idle, "p2-03-landscape-generated");
	add([] {
		check(wavpakStaging() && intel::haveLandscape(), "the landscape was generated into the staged card");
		pak::CardImage st = wavpakStagedImage();
		p2Staged = st;
		const xy::Landscape &l = intel::landscape();
		const xy::AxisMapping &m = intel::mapping();
		int same = 0, written = 0;
		for (int f = 0; f < 32; f++) {
			if (f == 2)
				continue;
			written += st.slots[1][f].filled && st.slots[1][f].provenance.find("xy=1") == 0;
			for (int w = 0; w < 32; w++) {
				int x, y;
				m.fromCard(f, w, &x, &y);
				same += memcmp(&st.slots[1][f].samples[(size_t)w * 256], l.wave(x, y), 256 * sizeof(float)) == 0;
			}
		}
		check(written == 31 && same == 31 * 32, "staged bank B: 31 files written through the axis mapping (X = file), "
			"every wave where the mapping puts it (" + std::to_string(same) + " of 992)");
		check(st.slots[1][2].samples == p2Before.slots[1][2].samples && st.slots[1][2].name == p2Before.slots[1][2].name,
			"the locked slot B3 was left as it was");
		bool anchorsExact = true;
		for (const xy::Anchor &a : intel::profile().anchors) {
			int f, w;
			m.toCard(a.x, a.y, &f, &w);
			if (f == 2)
				continue;
			anchorsExact = anchorsExact && memcmp(&st.slots[1][f].samples[(size_t)w * 256], a.wave.data(), 256 * 4) == 0;
		}
		check(anchorsExact, "every protected anchor is in the staged card bit for bit");
		check(cardImage(*cardGet()).fingerprint() == p2Before.fingerprint() || !wavpakStaging(),
			"generating changed nothing on the live card");
		const xy::Analysis &an = intel::analysis();
		report << "      analysis: ";
		for (const std::string &line : an.summary)
			report << line << "; ";
		report << "\n";
		check(an.abruptCount == 0, "no abrupt transitions within the generated landscape (" + std::to_string(an.abruptCount) +
			"; reported separately: " + std::to_string(an.nearAnchorAbruptCount) + " steps out of the anchor row, " +
			std::to_string(an.anchorAbruptCount) + " between anchors: the captured table's waves differ a lot from one "
			"to the next)");
		FILE *f = fopen((outDir + "/p2-landscape-edges.csv").c_str(), "w");
		if (f) {
			fputs(xy::edgesCsv(an).c_str(), f);
			fclose(f);
		}
		f = fopen((outDir + "/p2-landscape-maps.csv").c_str(), "w");
		if (f) {
			fputs(xy::mapsCsv(an).c_str(), f);
			fclose(f);
		}
		p2Hash = l.hash();
		// the mapping: X = wave stages the transpose
		intel::scriptMapping(false, false, false);
		click("Generate Landscape into Bank B");
	}, idle, "");
	add([] {
		pak::CardImage st = wavpakStagedImage();
		const xy::Landscape &l = intel::landscape();
		int same = 0;
		for (int f = 0; f < 32; f++)
			for (int w = 0; w < 32; w++)
				if (f != 2)
					same += memcmp(&st.slots[1][f].samples[(size_t)w * 256], l.wave(w, f), 256 * sizeof(float)) == 0;
		check(same == 31 * 32, "mapping X = wave: the same landscape staged transposed (" + std::to_string(same) + " of 992)");
		intel::scriptMapping(true, false, false);
		click("Generate Landscape into Bank B");
		click("map:Continuity");
	}, idle, "p2-04-continuity-map");
	// The 32 x 32 preview through the real audio callback: a cell's own wave, the bilinear midpoint, the anchors
	addCapture("p2-preview-cell", [] {
		playVolume = -12.f;
		playFrequency = 220.f;
		playFineCents = 0.f;
		captureExpectF0 = 220.0;
		intel::scriptAudition(20.f, 25.f, true);
		playEnabled = true;
	}, [](const AudioMeasure &m) {
		const xy::Landscape &l = intel::landscape();
		double own = cosine(m.harm, waveHarmonics(l.wave(20, 25)));
		double far = cosine(m.harm, waveHarmonics(l.wave(2, 3)));
		check(!m.silent() && fabs(m.f0 / 220.0 - 1) < 0.005 && m.comb > 0.98 && own > 0.99 && m.clipped == 0 &&
			m.nonFinite == 0, "32 x 32 preview plays cell X 21, Y 26 (nearest-cell model): match " + std::to_string(own));
		check(far < own, "negative control: a distant cell matches less (" + std::to_string(far) + ")");
	});
	addCapture("p2-preview-bilinear", [] { intel::scriptAudition(20.5f, 25.f, false); }, [](const AudioMeasure &m) {
		const xy::Landscape &l = intel::landscape();
		std::vector<float> mid(256);
		for (int i = 0; i < 256; i++)
			mid[i] = 0.5f * (l.wave(20, 25)[i] + l.wave(21, 25)[i]);
		double match = cosine(m.harm, waveHarmonics(mid.data()));
		check(!m.silent() && match > 0.99, "32 x 32 preview, bilinear model at X 21.5: the crossfade of its two "
			"neighbours (match " + std::to_string(match) + ")");
	});
	addCapture("p2-preview-anchor", [] { intel::scriptAudition(31.f, 0.f, true); }, [](const AudioMeasure &m) {
		const xy::Profile &p = intel::profile();
		double match = 0;
		for (const xy::Anchor &a : p.anchors)
			if (a.x == 31 && a.y == 0)
				match = cosine(m.harm, waveHarmonics(a.wave.data()));
		check(!m.silent() && match > 0.99, "32 x 32 preview plays the protected anchor at X 32, Y 1 (match " +
			std::to_string(match) + ")");
	});
	addCapture("p2-preview-cv", [] {
		intel::scriptAudition(10.f, 10.f, false);
		intel::scriptModulation(0, 1, 2.0f, 0.8f, 0.5f);
		intel::scriptModulation(1, 5, 1.0f, 0.6f, 0.5f);
	}, [](const AudioMeasure &m) {
		check(!m.silent() && m.clipped == 0 && m.nonFinite == 0 && m.zeroRun < 64,
			"CV simulation (sine on X, random walk on Y): continuous output, no clipping or invalid samples");
	}, 1.0, "p2-05-cv-simulation");
	add([] {
		intel::scriptModulation(0, 0, 0.f, 0.f, 0.5f);
		intel::scriptModulation(1, 0, 0.f, 0.f, 0.5f);
		playEnabled = false;
		click("Commit to Card");
	}, idle, "");
	add([] { click("Replace and Commit"); }, idle, "");
	add([] {
		pak::CardImage live = cardImage(*cardGet());
		bool same = true;
		for (int f = 0; f < 32; f++)
			same = same && live.slots[1][f].samples == p2Staged.slots[1][f].samples;
		check(same && live.slots[1][0].provenance.find("xy=1") == 0, "Commit put the landscape bank on the card, with provenance");
		check(intel::committedBankCount() >= 1, "the commit recorded how bank B was made");
		std::string path = outDir + "/p2-project.osiriscard", error;
		check(cardSaveProjectTo(path, &error), "project saved with its OSIRIS INTELLIGENCE session " + error);
		check(cardGet()->intelligence.find("xy-session 1") == 0, "the project holds the intelligence session");
		check(cardOpenProjectFrom(path, &error), "project reopened " + error);
		uint64_t recorded = 0, again = intel::reproduceCommitted(1, &recorded);
		check(again != 0 && again == recorded && recorded == p2Hash, "bank B reproduces exactly from the reopened project "
			"(landscape " + seeds::toHex(again) + ")");
		click("Undo Commit");
	}, idle, "p2-06-after-undo");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == p2Before.fingerprint(), "Undo Commit put the card back as it was");
		// sparse anchors: three single waves of the captured table
		intel::scriptClearAnchors();
		check(intel::scriptAnchors(p2Snapshot, 0, 4, 4, 0) && intel::scriptAnchors(p2Snapshot, 0, 27, 6, 10) &&
			intel::scriptAnchors(p2Snapshot, 0, 15, 26, 20), "three single-wave anchors placed");
		click("Generate Landscape into Bank B");
	}, idle, "p2-07-sparse-anchors");
	add([] {
		const xy::Analysis &an = intel::analysis();
		check(an.abruptCount == 0 && an.nearAnchorAbruptCount == 0, "sparse anchors: no abrupt transitions, in the "
			"landscape or out of the anchors (" + std::to_string(an.abruptCount) + ", " +
			std::to_string(an.nearAnchorAbruptCount) + "); coherence " + std::to_string(an.coherence));
		click("Discard");
	}, idle, "");
	add([] {
		check(!wavpakStaging() && cardImage(*cardGet()).fingerprint() == p2Before.fingerprint(),
			"Discard left the card unchanged");
		// P2-1a: the ROM A row again, Original then Adaptive source transitions
		intel::scriptClearAnchors();
		intel::scriptAnchors(p2Snapshot, 1, 0, 0, 0);
		click("transition:Original");
		click("Generate Landscape into Bank B");
	}, idle, "");
	static int p2OriginalNear = 0;
	add([] {
		p2OriginalNear = intel::analysis().nearAnchorAbruptCount;
		report << "      Original: " << p2OriginalNear << " abrupt steps out of the anchor row, "
		       << intel::analysis().abruptCount << " within the landscape\n";
		click("transition:Adaptive");
		click("Generate Landscape into Bank B");
	}, idle, "p2-09-transition-adaptive");
	add([] {
		const xy::Analysis &an = intel::analysis();
		check(an.abruptCount == 0 && an.nearAnchorAbruptCount < p2OriginalNear / 2, "P2-1a Adaptive transitions: " +
			std::to_string(an.nearAnchorAbruptCount) + " abrupt steps out of the anchor row (Original " +
			std::to_string(p2OriginalNear) + "), " + std::to_string(an.abruptCount) + " within the landscape");
		check(intel::haveComparison() && intel::comparison().nearAnchorAbruptCount == p2OriginalNear,
			"the Before view is the Original result");
		pak::CardImage st = wavpakStagedImage();
		bool exact = true;
		for (const xy::Anchor &a : intel::profile().anchors) {
			int f, w;
			intel::mapping().toCard(a.x, a.y, &f, &w);
			if (f != 2)
				exact = exact && memcmp(&st.slots[1][f].samples[(size_t)w * 256], a.wave.data(), 256 * 4) == 0;
		}
		check(exact, "P2-1a: every protected source wave is still bit for bit in the staged card");
		click("view:Before");
	}, idle, "p2-10-transition-before");
	addCapture("p2-transition-before", [] {
		playVolume = -12.f;
		playFrequency = 220.f;
		captureExpectF0 = 220.0;
		intel::scriptAudition(10.f, 2.f, true);
		intel::scriptView(1);
		playEnabled = true;
	}, [](const AudioMeasure &m) {
		double match = cosine(m.harm, waveHarmonics(intel::originalLandscape().wave(10, 2)));
		check(!m.silent() && match > 0.99, "A/B audition, Before: plays the Original landscape (match " + std::to_string(match) + ")");
	});
	addCapture("p2-transition-after", [] { intel::scriptView(0); }, [](const AudioMeasure &m) {
		double match = cosine(m.harm, waveHarmonics(intel::landscape().wave(10, 2)));
		double other = cosine(waveHarmonics(intel::landscape().wave(10, 2)), waveHarmonics(intel::originalLandscape().wave(10, 2)));
		check(!m.silent() && match > 0.99 && other < 0.999, "A/B audition, After: plays the smoothed landscape (match " +
			std::to_string(match) + "; the two differ there: " + std::to_string(other) + ")");
	});
	// P2-2: sorting the staged landscape bank (regenerated without anchors: every file holding an anchor wave is
	// protected from sorting, which the unit tests cover)
	add([] {
		playEnabled = false;
		intel::scriptClearAnchors();
		click("Generate Landscape into Bank B");
	}, idle, "");
	add([] {
		check(!wavpakIntelligenceSort(1 /* brightness */, false) && intel::lastSortNotes().find("coherent") != std::string::npos,
			"P2-2: sorting a coherent landscape is refused by default");
		p2Staged = wavpakStagedImage();
		intel::scriptSortDescending(true); // bright to dark: the reverse of how this landscape runs
		check(wavpakIntelligenceSort(1, true), "P2-2: allowed explicitly, brightness order (descending) applied");
		intel::scriptSortDescending(false);
	}, idle, "p2-11-sorted-brightness");
	add([] {
		pak::CardImage st = wavpakStagedImage();
		std::vector<uint64_t> a, b;
		for (int f = 0; f < 32; f++) {
			if (p2Staged.slots[1][f].filled)
				a.push_back(qa::pcmHash(qa::canonicalPcm(p2Staged.slots[1][f].samples)));
			if (st.slots[1][f].filled)
				b.push_back(qa::pcmHash(qa::canonicalPcm(st.slots[1][f].samples)));
		}
		std::sort(a.begin(), a.end());
		std::sort(b.begin(), b.end());
		check(a == b, "P2-2: every table kept exactly, none lost or duplicated");
		check(st.slots[1][2].samples == p2Staged.slots[1][2].samples, "P2-2: the locked slot B3 kept its table");
		check(intel::lastSortNotes().find("degraded") != std::string::npos || intel::lastSortNotes().find("->") != std::string::npos,
			"P2-2: before/after numbers reported: " + intel::lastSortNotes().substr(0, 160));
		check(wavpakIntelligenceSort(6 /* smooth XY */, true), "P2-2: smooth-XY sorting finds a better order again");
		click("map:Continuity");
	}, idle, "p2-12-sorted-smooth");
	add([] {
		p2Staged = wavpakStagedImage();
		click("Commit to Card");
	}, idle, "");
	add([] { click("Replace and Commit"); }, idle, "");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == p2Staged.fingerprint(), "P2-2: the sorted bank committed");
		click("Undo Commit");
	}, idle, "");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == p2Before.fingerprint(), "P2-2: Undo restores the original bank exactly");
		click("Redo Commit");
	}, idle, "");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == p2Staged.fingerprint(), "Redo puts the sorted bank back");
		click("Undo Commit");
	}, idle, "");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == p2Before.fingerprint(), "and Undo again restores the original");
		// P2-3: a spectral character profile
		intel::scriptOpenSections(true);
		click("character:Warm");
		click("Generate Landscape into Bank B");
	}, idle, "p2-13-character-warm");
	add([] {
		check(intel::profile().characterProfile == xy::CHAR_WARM && intel::profile().bandwidth == 64,
			"P2-3: the Warm profile set the character controls (bandwidth 64)");
		double above = 0;
		const xy::Landscape &l = intel::landscape();
		for (int c = 0; c < xy::CELLS; c++) {
			xy::CellFeatures f = xy::analyseWave(&l.samples[(size_t)c * 256]);
			double mx = 0;
			for (int k = 1; k <= 127; k++)
				mx = std::max(mx, f.amp[k]);
			for (int k = 65; k <= 127; k++)
				above = std::max(above, mx > 0 ? f.amp[k] / mx : 0.0);
		}
		check(above < 1e-4, "P2-3: nothing above the profile's bandwidth in the generated landscape");
		// P2-4: octave ladder on Y, plateaus
		click("layout:Octaves");
		click("Harmonic Pitch on Y (plateaus)");
		click("Generate Landscape into Bank B");
	}, idle, "p2-14-ladder-octaves");
	add([] {
		const std::vector<int> &lad = intel::profile().ladder;
		check(lad == std::vector<int>({1, 2, 4, 8}), "P2-4: the Octaves layout set the ladder to 1 2 4 8");
		const xy::Landscape &l = intel::landscape();
		int wrong = 0;
		for (int y = 0; y < 32; y++) {
			int r = std::min(3, (int)floor((double)y / 31 * 4));
			wrong += xy::analyseWave(l.wave(16, y)).pitchMultiple % lad[r] != 0;
		}
		check(wrong == 0, "P2-4: every plateau has its rung's pitch multiple (" + std::to_string(wrong) + " wrong)");
		// P2-6: the largest smooth region becomes a captured source
		click("Select Largest Smooth Region");
	}, idle, "p2-15-sweet-spot");
	add([] {
		check(intel::selectionSize() >= 4, "P2-6: a smooth region was selected (" + std::to_string(intel::selectionSize()) + " cells)");
		p2SourcesBefore = (int)wavpakLibraryForIntelligence()->ids().size();
		click("Use Selection as Source");
	}, idle, "");
	add([] {
		std::vector<int> ids = wavpakLibraryForIntelligence()->ids();
		const snap::Snapshot *sn = ids.empty() ? nullptr : wavpakLibraryForIntelligence()->get(ids.back());
		check((int)ids.size() == p2SourcesBefore + 1 && sn && sn->count() == intel::selectionSize(),
			"P2-6: the selection is a captured source with one wave per cell");
		// P2-7: a reference analysis's suggested profile, loaded through the designer's own button; then saved
		std::string path = outDir + "/p2-reference.xyprofile";
		FILE *f = fopen(path.c_str(), "w");
		if (f) {
			fputs("xy-profile 1\nname Reference: test\nbase tilt -2.5\nbase brightness 0.4\nbandwidth 96\nend\n", f);
			fclose(f);
		}
		intel::scriptDialogPath(path);
		click("Load Profile File...");
	}, idle, "");
	add([] {
		const xy::Profile &p = intel::profile();
		check(p.name == "Reference: test" && fabsf(p.base[xy::TILT] + 2.5f) < 1e-6f && p.bandwidth == 96,
			"P2-7: a reference analysis profile loads through Load Profile File");
		intel::scriptDialogPath(outDir + "/p2-saved.xyprofile");
		click("Save Profile File...");
	}, idle, "");
	add([] {
		std::string err;
		xy::Profile before = intel::profile();
		check(intel::loadProfileFile(outDir + "/p2-saved.xyprofile", &err) && xy::saveProfile(intel::profile()) ==
			xy::saveProfile(before), "P2-7: Save Profile File writes a profile that loads back identically " + err);
		intel::scriptDialogPath("");
		intel::scriptOpenSections(false);
		click("Discard");
	}, idle, "");
	add([] {
		wavpakSetMode(0);
		click("Close");
	}, [] { return idle() && !wavpakDialogOpen(); }, "");
	// The legacy 8 x 8 editor preview is unchanged and still available
	static int legacyWave = 0;
	addCapture("p2-legacy-8x8", [] {
		uiSetPage(2); // the Grid XY View page: the legacy 8 x 8 preview of the editor's bank
		// the loudest of the editor's waves (the legacy screenshot pages blank some), as a grid cell
		double best = -1;
		for (int w = 0; w < BANK_LEN; w++) {
			double e = 0;
			for (int i = 0; i < WAVE_LEN; i++)
				e += currentBank.waves[w].postSamples[i] * currentBank.waves[w].postSamples[i];
			if (e > best)
				best = e, legacyWave = w;
		}
		playModeXY = true;
		morphInterpolate = true;
		morphX = (float)(legacyWave % BANK_GRID_WIDTH);
		morphY = (float)(legacyWave / BANK_GRID_WIDTH);
		playFrequency = 220.f;
		captureExpectF0 = 220.0;
		playEnabled = true;
	}, [](const AudioMeasure &m) {
		const float *w = currentBank.waves[legacyWave].postSamples;
		double match = cosine(m.harm, waveHarmonics(w));
		check(!m.silent() && match > 0.99 && !audioIsLandscape(audioPlayingBank()),
			"legacy 8 x 8 editor XY preview still plays the editor's grid (wave " + std::to_string(legacyWave + 1) +
			": match " + std::to_string(match) + ")");
	}, 0.45, "p2-08-legacy-grid-xy");
	add([] {
		playEnabled = false;
		playModeXY = false;
	}, always, "");
}

void build() {
	const char *e = getenv("OSIRIS_EXPORT_DIR");
	exportDir = e ? e : outDir + "/export";
	// The profile library goes into the output folder, never the user's own
	if (!getenv("OSIRIS_PROFILE_LIBRARY"))
		setenv("OSIRIS_PROFILE_LIBRARY", (outDir + "/profile-library").c_str(), 1);
	system(("rm -rf '" + std::string(getenv("OSIRIS_PROFILE_LIBRARY")) + "'").c_str());
	mkdir(exportDir.c_str(), 0755);
	ImVec2 d = ImGui::GetIO().DisplaySize;
	report << "Generate WavPak: automated GUI run at " << (int)d.x << "x" << (int)d.y << "\n";
	report << "export folder: " << exportDir << " (a plain folder; no SD card is touched)\n\n";
	auto always = [] { return true; };

	addAudioSteps("demo");
	if (getenv("OSIRIS_SCREENSHOT_AUDIO_ONLY"))
		return;
	if (getenv("OSIRIS_SCREENSHOT_P2_ONLY")) {
		addIntelligenceSteps();
		return;
	}
	add([] { uiSetPage(5); }, always, "wavpak-01-sdcard-button");
	add([] { click("Generate WavPak..."); }, [] { return idle() && wavpakDialogOpen(); }, "wavpak-02-window");
	add([] { wavpakSetBankTab(1); }, always, "wavpak-03-four-bank-config");
	add([] {
		editorBefore = editorFingerprint();
		wavpakSetBankTab(0);
		click("scope:Table");
		click("rep:As heard");
		click("PULL FROM EDITOR");
	}, idle, "wavpak-04-pull-from-editor");
	add([] {
		check(editorFingerprint() == editorBefore, "Pull from Editor left the editor's waves unchanged");
		click("Audition Source");
	}, idle, "wavpak-05-source-preview");
	add([] {
		// Bank C: variations of the source (Moderate); bank D: hybrid; one source for both
		wavpakSetBankTab(2);
		click("C##use");
		click("mode:Moderate");
	}, idle, "");
	add([] {
		wavpakSetBankTab(3);
		click("D##use");
		click("mode:Hybrid");
	}, idle, "");
	add([] {
		wavpakScrollToSection(1);
		click("diversity:Strict");
	}, idle, "");
	add([] { wavpakSetBankTab(2); }, always, "wavpak-06-mutation-controls");
	add([] {
		wavpakOpenSections();
		wavpakScrollToSection(3);
	}, always, "wavpak-07-advanced-dsp");
	add([] {
		wavpakSetBankTab(0);
		wavpakSelect(0, 0);
		click("Lock Slot");
		click("fill:Replace (except locked)");
		wavpakSetFrameBudget(2.0);
		click("Generate All 128");
	}, [] { return idle(); }, "");
	add([] {}, [] { return wavpakRunning() && ++waited > 6; }, "wavpak-08-progress");
	add([] { wavpakSetFrameBudget(50.0); waited = 0; }, [] { return !wavpakRunning(); }, "wavpak-09-pack-generated");
	add([] {
		int u = wavpakUnresolvedCount();
		report << "      unresolved after generating: " << u << "\n";
		wavpakFirstUnresolved();
	}, always, "wavpak-10-unresolved");
	add([] { click("Retry Unresolved"); }, [] { return idle() && !wavpakRunning(); }, "");
	add([] {
		report << "      unresolved after one retry: " << wavpakUnresolvedCount() << "\n";
		if (wavpakUnresolvedCount())
			click("Retry Stronger");
	}, [] { return idle() && !wavpakRunning(); }, "");
	add([] {
		report << "      unresolved after Retry Stronger: " << wavpakUnresolvedCount() << "\n";
		if (wavpakUnresolvedCount())
			click("Accept Best Valid");
	}, idle, "");
	add([] {
		if (wavpakUnresolvedCount())
			click("Leave Them Empty");
	}, idle, "");
	add([] {
		check(wavpakUnresolvedCount() == 0, "every unresolved slot was resolved by a user action (retry, accept best valid, leave)");
		wavpakSelect(2, 4);
		playEnabled = false;
		click("hear:B: Generated");
		click("Play");
		morphZSpeed = 0.6f;
	}, idle, "wavpak-11-audition");
	addCapture("wavpak-window-generated", [] { morphZSpeed = 0.f; morphZ = 0.f; playFrequency = 220.f; playFineCents = 0.f; captureExpectF0 = 220.0; playEnabled = true; },
		[](const AudioMeasure &m) {
			std::vector<float> t = wavpakAuditionTable();
			double match = m.harm.empty() || t.empty() ? 0 : cosine(m.harm, tableHarmonics(t, (int)t.size() / WAVE_LEN, 0.f));
			check(!m.silent() && match > 0.99 && fabs(m.f0 / 220.0 - 1) < 0.005 && m.comb > 0.98,
				"Generate WavPak window, B: Generated plays the staged table (match " + std::to_string(match) + ")");
		});
	addCapture("wavpak-window-source", [] { click("hear:A: Source"); }, [](const AudioMeasure &m) {
		std::vector<float> t = wavpakAuditionTable();
		double match = m.harm.empty() || t.empty() ? 0 : cosine(m.harm, tableHarmonics(t, (int)t.size() / WAVE_LEN, 0.f));
		check(!m.silent() && match > 0.99, "Generate WavPak window, A: Source plays the source (match " + std::to_string(match) + ")");
	});
	add([] {
		playEnabled = false;
		morphZSpeed = 0.f;
		beforeCommit = cardImage(*cardGet());
		click("Commit to Card");
	}, idle, "wavpak-12-commit-confirm");
	add([] { click("Replace and Commit"); }, idle, "");
	add([] {
		afterCommit = cardImage(*cardGet());
		osiris::Card *c = cardGet();
		check(c->filledCount() == 128, "the card holds 128 tables after Commit (" + std::to_string(c->filledCount()) + ")");
		check(beforeCommit.slots[0][0].filled && beforeCommit.slots[0][0].samples == afterCommit.slots[0][0].samples &&
			beforeCommit.slots[0][0].name == afterCommit.slots[0][0].name, "the locked slot A1 kept its table");
		click("Close");
	}, [] { return idle() && !wavpakDialogOpen(); }, "wavpak-13-sdcard-with-pack");
	addAudioSteps("generated");

	// Export through the SD Card page's dialog
	add([] {
		std::string cmd = "rm -rf '" + exportDir + "/Osiris' '" + exportDir + "'/Osiris_backup_*";
		system(cmd.c_str());
		click("Export to SD Card...");
	}, idle, "");
	add([] { cardScriptExportTo(exportDir, 0); }, always, "wavpak-14-export-dialog");
	add([] { click("  Export  "); }, idle, "wavpak-15-export-summary");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		check(r.ok && r.written == 128, "export wrote 128 files (" + std::to_string(r.written) + ")");
		check(c.ok, "exported folder: " + c.summary());
		for (const std::string &p : c.problems)
			report << "        " << p << "\n";
		click("OK##summary");
	}, idle, "");
	// Cancel: nothing changes
	add([] {
		listingBefore = listing(exportDir);
		click("Export to SD Card...");
	}, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 0);
		click("Cancel##export");
	}, idle, "");
	add([] { check(listing(exportDir) == listingBefore, "Cancel in the export dialog changed nothing on disk"); }, always, "");
	// Merge
	add([] { click("Export to SD Card..."); }, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 1);
		click("  Export  ");
		click("OK##summary");
	}, idle, "");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		check(r.ok && !r.moved.empty(), "merge export: " + std::to_string(r.moved.size()) + " replaced files moved to " + r.backupPath);
		check(c.ok, "after merge: " + c.summary());
	}, always, "");
	// Backup
	add([] { click("Export to SD Card..."); }, idle, "");
	add([] {
		cardScriptExportTo(exportDir, 0);
		click("  Export  ");
		click("OK##summary");
	}, idle, "");
	add([] {
		const osiris::ExportResult &r = cardLastExport();
		ExportCheck c = checkExport(*cardGet(), r.osirisPath);
		ExportCheck old = checkExport(*cardGet(), r.backupPath);
		check(r.ok && !r.backupPath.empty(), "backup export: previous folder kept as " + r.backupPath);
		check(c.ok && old.ok, "after backup: new folder " + c.summary() + "; backup " + old.summary());
	}, always, "");
	// Project: save, reopen, regenerate from the reopened session
	add([] {
		std::string path = exportDir + "/WavPak.osiriscard", error;
		check(cardSaveProjectTo(path, &error), "project saved with its WavPak session " + error);
		osiris::Card saved = *cardGet();
		check(cardOpenProjectFrom(path, &error), "project reopened " + error);
		check(cardImage(*cardGet()).fingerprint() == cardImage(saved).fingerprint(), "reopened card is identical");
		pak::Session s;
		check(pak::loadSession(cardGet()->wavpak, &s, &error), "the session in the project loads " + error);
		// Regenerate with the reopened session from the card as it was before generating (same locks, same seed): every
		// table of the first run (attempt below 1000: not a retry or regeneration, not accepted by override) must come
		// out identical
		bool all[4] = {true, true, true, true};
		pak::Request req = s.request(all);
		req.fill = pak::Request::REPLACE;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++)
				req.regeneration[b][i] = 0;
		pak::Engine e(s.profile, &s.library, beforeCommit, req);
		check(e.problems().empty(), "the reopened session can be regenerated");
		while (e.step()) {
		}
		int same = 0, compared = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++) {
				const osiris::Slot &x = cardGet()->slots[b][i];
				size_t at = x.provenance.find(" attempt=");
				if (!x.filled || at == std::string::npos || atoi(x.provenance.c_str() + at + 9) >= 1000 ||
					x.provenance.find("user-override") != std::string::npos)
					continue;
				compared++;
				same += e.staged().slots[b][i].samples == x.samples && e.staged().slots[b][i].provenance == x.provenance;
			}
		report << "      regenerated from the reopened session: " << same << " of " << compared
		       << " first-run tables identical (samples and provenance)\n";
		check(compared > 0 && same == compared, "regenerating from the reopened project reproduces every first-run table");
		// Response 07, M5-2: every table the window made, retries, Retry Stronger and accepted best candidates included,
		// reproduces exactly from its record in the reopened project
		int records = 0, exact = 0, strong = 0, overrides = 0, retries = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++) {
				if (!s.records[b][i].used)
					continue;
				records++;
				const osiris::Slot &x = cardGet()->slots[b][i];
				strong += s.records[b][i].strengthScale != 1.f;
				overrides += x.provenance.find("user-override") != std::string::npos;
				retries += s.records[b][i].attempt >= 1000;
				pak::Candidate c;
				std::string why;
				if (s.reproduceSlot(b, i, &c, &why) && c.table == x.samples)
					exact++;
				else
					report << "        " << (char)('A' + b) << i + 1 << " not reproduced " << why << "\n";
			}
		report << "      reproduced from records: " << exact << " of " << records << " tables (" << retries
		       << " from retries, " << strong << " Retry Stronger, " << overrides << " accepted best candidates)\n";
		int generated = 0;
		for (int b = 0; b < 4; b++)
			for (int i = 0; i < 32; i++)
				generated += cardGet()->slots[b][i].provenance.find("wavpak=1") != std::string::npos;
		check(records == generated && exact == records, "every generated table on the card reproduces exactly from the reopened project");
	}, always, "");
	addAudioSteps("reopened");
	// Undo the commit from the window
	add([] { click("Generate WavPak..."); }, [] { return idle() && wavpakDialogOpen(); }, "");
	add([] { click("Undo Commit"); }, idle, "wavpak-16-after-undo");
	add([] {
		check(cardImage(*cardGet()).fingerprint() == beforeCommit.fingerprint(), "Undo Commit put the card back as it was before generating");
		check(editorFingerprint() == editorBefore, "the editor's waves are unchanged after the whole run");
	}, always, "");
	// Response 07, M5-3: the global profile library
	add([] {
		wavpakSetBankTab(0);
		wavpakLibraryScript("GUI Test Bank", nullptr, nullptr, 0);
		click("Profile Library...");
		click("Save Bank A to Library");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank"), "library: bank A saved as \"GUI Test Bank\"");
		click("Save Bank A to Library"); // again: must ask before overwriting
	}, idle, "wavpak-17-library-overwrite-prompt");
	add([] {
		check(wavpakLibraryMessage().find("Overwrite it?") != std::string::npos, "library: saving over an existing profile asks first");
		click("Overwrite");
	}, idle, "");
	add([] {
		wavpakLibrarySelect("GUI Test Bank");
		wavpakLibraryScript(nullptr, "GUI Test Bank 2", nullptr, -1);
		click("Rename");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2") && !lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank"),
			"library: renamed");
		std::string path = outDir + "/exported.wavpak-bank";
		remove(path.c_str());
		wavpakLibrarySelect("GUI Test Bank 2");
		wavpakLibraryScript(nullptr, nullptr, path.c_str(), -1);
		click("Export...");
	}, idle, "");
	add([] {
		FILE *f = fopen((outDir + "/exported.wavpak-bank").c_str(), "rb");
		check(f != nullptr, "library: exported to a file");
		if (f)
			fclose(f);
		wavpakLibrarySelect("GUI Test Bank 2");
		click("Delete");
		click("Confirm Delete");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(!lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2"), "library: deleted after confirmation");
		click("Import...");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::BANK, "GUI Test Bank 2"), "library: imported back from the exported file");
		wavpakLibraryScript("GUI Test Pack", nullptr, "", 1);
		click("Save Pack as Preset");
	}, idle, "");
	add([] {
		pak::ProfileLibrary lib(wavpakLibraryFolder());
		check(lib.exists(pak::ProfileLibrary::PACK, "GUI Test Pack"), "library: pack preset saved");
		wavpakLibrarySelect("GUI Test Pack");
		click("Load Pack Preset");
	}, idle, "wavpak-18-library-pack-preset");
	add([] {
		check(wavpakLibraryMessage().find("Loaded pack preset") != std::string::npos, "library: pack preset loaded into the window");
		wavpakLibraryScript(nullptr, nullptr, nullptr, 0);
		click("Close##library");
	}, idle, "");
	add([] { click("Close"); }, [] { return idle() && !wavpakDialogOpen(); }, "");
	addIntelligenceSteps();
}

} // namespace

/** One frame of the scripted run. Returns true when finished; sets `shot` when a screenshot should be taken now. */
bool wavpakScriptStep(const char *dir, std::string *shot) {
	shot->clear();
	if (steps.empty()) {
		outDir = dir;
		build();
	}
	if (current >= steps.size()) {
		// Dead buttons: every scripted click must have been delivered to a visible, enabled button
		for (const UiScriptEvent &e : uiScriptLog())
			if (!e.enabled || !e.visible) {
				report << "FAIL  scripted click on \"" << e.label << "\": " << (e.enabled ? "" : "disabled ")
				       << (e.visible ? "" : "not fully visible") << "\n";
				failures++;
			}
		report << "\n" << uiScriptLog().size() << " scripted clicks delivered to visible, enabled buttons\n";
		report << (failures ? "RESULT: FAIL (" + std::to_string(failures) + ")" : std::string("RESULT: PASS")) << "\n";
		if (audioCaptures) {
			std::string csv = std::string(dir) + "/audio/measurements.csv";
			FILE *c = fopen(csv.c_str(), "w");
			if (c) {
				fputs("capture,samples,peak,rms_dbfs,dc,f0_hz,comb_fraction,f0_blind_hz,periodicity,clipped,non_finite,longest_zero_run,centroid_std\n", c);
				fputs(audioCsv.str().c_str(), c);
				fclose(c);
			}
		}
		std::string path = std::string(dir) + "/wavpak-gui-report.txt";
		FILE *f = fopen(path.c_str(), "w");
		if (f) {
			fputs(report.str().c_str(), f);
			fclose(f);
		}
		printf("%s", report.str().c_str());
		return true;
	}
	Step &s = steps[current];
	if (!acted) {
		if (getenv("OSIRIS_SCRIPT_TRACE"))
			printf("step %zu at %u ms\n", current, SDL_GetTicks());
		s.act();
		acted = true;
		waited = 0;
		settled = 0;
		return false;
	}
	if (++settled > 600 && !s.ready()) {
		report << "FAIL  step " << current << " never became ready (a click wasn't delivered?)\n";
		failures++;
		// Drop anything still queued so the run can continue
		uiScriptClear();
		current++;
		acted = false;
		return false;
	}
	if (!s.ready())
		return false;
	// Let the frame settle after the action before the screenshot
	static int after = 0;
	if (!s.shot.empty() && ++after < 12)
		return false;
	after = 0;
	if (!s.shot.empty()) {
		*shot = s.shot;
		auditNow(s.shot);
	}
	current++;
	acted = false;
	return false;
}

int wavpakScriptFailures() {
	return failures;
}
