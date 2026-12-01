#include "generator.hpp"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cmath>
#include <utility>

#include "pffft/pffft.h"
#include "seeds.hpp"

namespace gen {

#ifdef WAVPAK_RESEARCH
namespace research {
int alignment = 0;
}
#endif

namespace {

const int N = wt::WAVE;   // samples per wave
const int H = MAX_HARMONIC;
const int OVER = 2048;    // oversampled length for recipes shaped in the time domain (FM, folding, clipping)
const float PI = 3.14159265358979f;
const float BASS_PHASE = -PI / 2; // fundamental as a sine starting at zero, rising
const float BASS_DOMINANCE = 1.3f; // the fundamental is at least this much louder than any other harmonic

/** Small deterministic random generator (same numbers on every platform). It can replay a recorded list of draws (the
genes of a mutated table) and record the draws it makes. */
struct Rng {
	uint64_t s;
	const std::vector<uint32_t> *replay;
	std::vector<uint32_t> *record;
	size_t pos;
	explicit Rng(uint64_t seed, const std::vector<uint32_t> *replay = NULL, std::vector<uint32_t> *record = NULL)
		: s(seed * 0x9E3779B97F4A7C15ull + 0x1234567ull), replay(replay), record(record), pos(0) {
		for (int i = 0; i < 4; i++)
			raw();
	}
	uint32_t raw() {
		// SplitMix64
		uint64_t z = (s += 0x9E3779B97F4A7C15ull);
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return (uint32_t)((z ^ (z >> 31)) >> 32);
	}
	uint32_t next() {
		uint32_t r = raw();
		if (replay && pos < replay->size())
			r = (*replay)[pos];
		pos++;
		if (record)
			record->push_back(r);
		return r;
	}
	float uniform() { return (next() >> 8) * (1.f / 16777216.f); } // 0..1
	float range(float a, float b) { return a + (b - a) * uniform(); }
	// Scaled from the top bits, so a slightly mutated draw only occasionally picks a different integer
	int integer(int a, int b) { return a + (int)(((uint64_t)next() * (uint64_t)(b - a + 1)) >> 32); }
	float gaussian() { return (uniform() + uniform() + uniform() - 1.5f) * 2.f; }
};

/** Harmonics 1..H; [0] is DC and always zero */
struct Spectrum {
	float amp[H + 1];
	float ph[H + 1];
	Spectrum() {
		memset(amp, 0, sizeof(amp));
		memset(ph, 0, sizeof(ph));
	}
};

struct Fft {
	PFFFT_Setup *setup;
	int n;
	explicit Fft(int n) : n(n) { setup = pffft_new_setup(n, PFFFT_REAL); }
	~Fft() { pffft_destroy_setup(setup); }
};

/** Sum of amp[k] cos(k theta + ph[k]), sampled `len` times over one cycle */
void toSamples(const Spectrum &s, float *out, int len) {
	Fft fft(len);
	std::vector<float> X(len, 0.f);
	for (int k = 1; k <= H; k++) {
		X[2 * k] = 0.5f * len * s.amp[k] * cosf(s.ph[k]);
		X[2 * k + 1] = 0.5f * len * s.amp[k] * sinf(s.ph[k]);
	}
	pffft_transform_ordered(fft.setup, X.data(), out, NULL, PFFFT_BACKWARD);
	for (int i = 0; i < len; i++)
		out[i] /= len;
}

/** One wave of N samples */
void toWave(const Spectrum &s, float *out) {
	toSamples(s, out, N);
}

/** Harmonics 1..H of a waveform sampled `len` times over one cycle (anything above H is dropped) */
void fromSamples(const float *y, int len, Spectrum &s) {
	Fft fft(len);
	std::vector<float> Y(len);
	pffft_transform_ordered(fft.setup, y, Y.data(), NULL, PFFFT_FORWARD);
	s = Spectrum();
	for (int k = 1; k <= H; k++) {
		float re = Y[2 * k], im = Y[2 * k + 1];
		s.amp[k] = 2.f * hypotf(re, im) / len;
		s.ph[k] = atan2f(im, re);
	}
}

// Version 2: double-precision versions of the two transforms above. A recipe measures each keyframe's harmonics from
// an oversampled waveform; in single precision the measured phases differ by about 1e-6 rad between builds (FFT
// rounding, fused multiply-adds), and the bass rule's time shift multiplies that by the harmonic number. Plain DFTs over
// harmonics 1..H with fixed twiddle tables: the same twiddles on every platform.
struct Twiddles {
	int len;
	std::vector<double> c, s;
	explicit Twiddles(int len) : len(len), c(len), s(len) {
		for (int i = 0; i < len; i++) {
			c[i] = cos(2.0 * M_PI * i / len);
			s[i] = sin(2.0 * M_PI * i / len);
		}
	}
};

const Twiddles &twiddles(int len) {
	// Thread-safe initialisation (C++11); the generator only uses these two lengths
	static const Twiddles over(OVER), wave(N);
	if (len == OVER)
		return over;
	if (len == N)
		return wave;
	static thread_local std::vector<Twiddles> other;
	for (const Twiddles &t : other)
		if (t.len == len)
			return t;
	other.push_back(Twiddles(len));
	return other.back();
}

/** In-place radix-2 complex FFT in double precision, with the fixed twiddle table (`len` a power of two). Forward uses
e^(-i...), inverse e^(+i...) without scaling. */
void fftPrecise(std::vector<double> &re, std::vector<double> &im, bool inverse) {
	int len = (int)re.size();
	const Twiddles &tw = twiddles(len);
	for (int i = 1, j = 0; i < len; i++) {
		int bit = len >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j) {
			std::swap(re[i], re[j]);
			std::swap(im[i], im[j]);
		}
	}
	for (int m = 2; m <= len; m <<= 1) {
		int step = len / m;
		for (int start = 0; start < len; start += m) {
			for (int j = 0; j < m / 2; j++) {
				double wr = tw.c[j * step], wi = inverse ? tw.s[j * step] : -tw.s[j * step];
				int a = start + j, b = a + m / 2;
				double tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
				re[b] = re[a] - tr;
				im[b] = im[a] - ti;
				re[a] += tr;
				im[a] += ti;
			}
		}
	}
}

/** fromSamples() in double precision */
void fromSamplesPrecise(const float *y, int len, Spectrum &s) {
	std::vector<double> re(y, y + len), im(len, 0.0);
	fftPrecise(re, im, false);
	s = Spectrum();
	for (int k = 1; k <= H; k++) {
		s.amp[k] = (float)(2.0 * hypot(re[k], im[k]) / len);
		s.ph[k] = (float)atan2(im[k], re[k]);
	}
}

/** toSamples() in double precision */
void toSamplesPrecise(const Spectrum &s, float *out, int len) {
	std::vector<double> re(len, 0.0), im(len, 0.0);
	for (int k = 1; k <= H; k++) {
		double cr = 0.5 * s.amp[k] * cos((double)s.ph[k]), ci = 0.5 * s.amp[k] * sin((double)s.ph[k]);
		re[k] = cr;
		im[k] = ci;
		re[len - k] = cr;
		im[len - k] = -ci;
	}
	fftPrecise(re, im, true);
	for (int n = 0; n < len; n++)
		out[n] = (float)re[n];
}

/** The analysis a recipe uses: double precision from version 2 */
void analyse(const float *y, int len, Spectrum &s, bool precise) {
	if (precise)
		fromSamplesPrecise(y, len, s);
	else
		fromSamples(y, len, s);
}

/** Smooth lowpass over harmonic numbers */
float lowpass(int k, float cutoff, float order = 4.f) {
	return 1.f / (1.f + powf(k / fmaxf(cutoff, 1.f), order));
}

/** Resonant lowpass (acid style) */
float resonant(int k, float cutoff, float q) {
	float x = k / fmaxf(cutoff, 1.f);
	return 1.f / sqrtf((1.f - x * x) * (1.f - x * x) + (x / q) * (x / q));
}

float gauss(float x, float centre, float width) {
	float d = (x - centre) / width;
	return expf(-d * d);
}

/** Soft clip / wavefold used for grit */
float fold(float x) {
	return sinf(x * PI * 0.5f);
}

/** Triangle wavefolder: reflects x back into -1..1 however far it goes */
float triFold(float x) {
	float y = fmodf(x + 1.f, 4.f);
	if (y < 0.f)
		y += 4.f;
	return y < 2.f ? y - 1.f : 3.f - y;
}

float spectrumRms(const Spectrum &s) {
	float sum = 0.f;
	for (int k = 1; k <= H; k++)
		sum += s.amp[k] * s.amp[k];
	return sqrtf(sum * 0.5f);
}

/** Saturates a keyframe (oversampled, from its harmonics) and band-limits it again */
void saturate(Spectrum &s, float amount, float cutoff, bool precise = false) {
	float w[N];
	toWave(s, w);
	float peak = 1e-9f;
	for (int n = 0; n < N; n++)
		peak = fmaxf(peak, fabsf(w[n]));
	std::vector<float> y(OVER);
	if (precise) {
		// Version 2: double precision throughout
		toSamplesPrecise(s, y.data(), OVER);
		for (int n = 0; n < OVER; n++)
			y[n] = (float)(sin((double)y[n] / peak * (1.0 + 1.5 * amount) * M_PI * 0.5) * peak);
	}
	else {
		toSamples(s, y.data(), OVER);
		for (int n = 0; n < OVER; n++)
			y[n] = fold(y[n] / peak * (1.f + 1.5f * amount)) * peak;
	}
	Spectrum t;
	analyse(y.data(), OVER, t, precise);
	for (int k = 1; k <= H; k++)
		t.amp[k] *= lowpass(k, cutoff);
	s = t;
}

/** Version 2 grit drive (Milestone 2, item 5): the saturated keyframe faded in as grit rises from 0, so grit 0 is the
clean keyframe and there's no step where saturation switches on (version 1 switches it on at grit 0.01, which the
boundary study measured as a jump). Above `fadeIn` it's the plain saturation, as in version 1. */
void drive(Spectrum &s, float amount, float cutoff, float fadeIn = 0.15f) {
	if (amount <= 0.f)
		return;
	Spectrum dry = s;
	saturate(s, amount, cutoff, true);
	double w = amount >= fadeIn ? 1.0 : (double)amount / fadeIn;
	w = w * w * (3.0 - 2.0 * w);
	if (w >= 1.0)
		return;
	for (int k = 1; k <= H; k++) {
		double re = (1.0 - w) * dry.amp[k] * cos((double)dry.ph[k]) + w * s.amp[k] * cos((double)s.ph[k]);
		double im = (1.0 - w) * dry.amp[k] * sin((double)dry.ph[k]) + w * s.amp[k] * sin((double)s.ph[k]);
		s.amp[k] = (float)sqrt(re * re + im * im);
		s.ph[k] = (float)atan2(im, re);
	}
}

/** A blend of two keyframes, t = 0..1. Crossfade mixes the waves (their harmonics as complex numbers); spectral mixes
the harmonic levels and turns each phase the short way round, which keeps the level up between out-of-phase waves. */
Spectrum blend(const Spectrum &a, const Spectrum &b, float t, wt::MorphMode mode, wt::PhaseRule rule) {
	Spectrum s;
	if (mode == wt::CROSSFADE) {
		for (int k = 1; k <= H; k++) {
			float re = (1.f - t) * a.amp[k] * cosf(a.ph[k]) + t * b.amp[k] * cosf(b.ph[k]);
			float im = (1.f - t) * a.amp[k] * sinf(a.ph[k]) + t * b.amp[k] * sinf(b.ph[k]);
			s.amp[k] = hypotf(re, im);
			s.ph[k] = atan2f(im, re);
		}
		// Thinned out (the harmonics cancel): use the spectral blend instead
		if (spectrumRms(s) >= 0.35f * fminf(spectrumRms(a), spectrumRms(b)))
			return s;
	}
	// Loudest harmonic of each side, for the version 2 rule's relative levels
	double maxA = 0.0, maxB = 0.0;
	for (int k = 1; k <= H; k++) {
		maxA = fmax(maxA, a.amp[k]);
		maxB = fmax(maxB, b.amp[k]);
	}
	for (int k = 1; k <= H; k++) {
		if (rule == wt::PHASE_POSITIVE_TIE) {
			double mag, ph;
			wt::interpolateHarmonic(a.amp[k], a.ph[k], maxA, b.amp[k], b.ph[k], maxB, t, &mag, &ph);
			s.amp[k] = (float)mag;
			s.ph[k] = (float)ph;
		}
		else {
			// version 1, unchanged
			s.amp[k] = (1.f - t) * a.amp[k] + t * b.amp[k];
			s.ph[k] = a.ph[k] + t * remainderf(b.ph[k] - a.ph[k], 2.f * PI);
		}
	}
	return s;
}

/** A value that wanders from keyframe to keyframe: `positions` evenly spread, random walk scaled by movement */
std::vector<float> wander(Rng &rng, int count, float start, float spread, float movement) {
	std::vector<float> v(count);
	float x = start;
	for (int i = 0; i < count; i++) {
		v[i] = x;
		x += rng.range(-1.f, 1.f) * spread * movement;
	}
	return v;
}

// Formants for vowels, as harmonic numbers of a 55 Hz bass note (F1, F2)
const float VOWELS[5][2] = {
	{300 / 55.f, 870 / 55.f},   // oo
	{500 / 55.f, 900 / 55.f},   // oh
	{700 / 55.f, 1150 / 55.f},  // ah
	{530 / 55.f, 1850 / 55.f},  // eh
	{270 / 55.f, 2300 / 55.f},  // ee
};

/** Adds a partial at a fractional harmonic number, shared between the two harmonics either side at constant energy, so
it glides from one to the next as its position changes instead of jumping. Below harmonic 1 or above H it's dropped. */
void addPartial(Spectrum &s, double kf, double level, const float *fixedPhase) {
	int k0 = (int)floor(kf);
	double f = kf - k0;
	const int ks[2] = {k0, k0 + 1};
	const double w[2] = {sqrt(1.0 - f), sqrt(f)};
	for (int i = 0; i < 2; i++) {
		int k = ks[i];
		if (k < 1 || k > H || w[i] == 0.0)
			continue;
		// Adds in phase with what's there: every partial on a harmonic uses the table's fixed phase for it
		s.ph[k] = fixedPhase[k];
		s.amp[k] += (float)(level * w[i]);
	}
}

/** Glassy, version 2 (Milestone 2, item 5). As version 1 (a few bell-like partials whose levels drift at their own
rates, the same random draws in the same order), with two changes:
- Partials sit at fractional positions shared between neighbouring harmonics (addPartial), so brightness, which sets
  how high they reach, moves them smoothly. Version 1 picks whole harmonics in a range set by brightness, so every step
  of the brightness slider moved partials to new harmonics: 90 jumps in the boundary study's 400-step sweep.
- Grit adds the sum and difference partials of every pair (ring-modulation products), so a hard strike is denser and
  more metallic. Version 1 scaled every partial alike, which normalisation undid (grit had no effect). */
void glassy(std::vector<Spectrum> &keys, Rng &rng, const float *fixedPhase, float b, float m, float g) {
	const int K = (int)keys.size();
	int partials = rng.integer(5, 9);
	double maxK = 12.0 + b * 90.0;
	std::vector<double> kf, level, rate, phase;
	kf.push_back(1.0);
	for (int j = 0; j < partials; j++)
		kf.push_back(3.0 + rng.uniform() * (maxK - 3.0));
	for (size_t j = 0; j < kf.size(); j++) {
		level.push_back(j == 0 ? 0.8 : rng.range(0.25f, 1.f) / sqrt(kf[j]));
		rate.push_back(rng.range(0.5f, 2.5f));
		phase.push_back(rng.range(0.f, 2.f * PI));
	}
	const size_t P = kf.size();
	std::vector<double> lv(P);
	for (int i = 0; i < K; i++) {
		double u = (double)i / (K - 1);
		Spectrum &s = keys[i];
		for (size_t j = 0; j < P; j++) {
			lv[j] = level[j] * (1.0 - m * 0.85 * (0.5 + 0.5 * sin(2.0 * M_PI * rate[j] * u + phase[j])));
			addPartial(s, kf[j], lv[j], fixedPhase);
		}
		if (g <= 0.f)
			continue;
		for (size_t j1 = 0; j1 < P; j1++) {
			for (size_t j2 = j1 + 1; j2 < P; j2++) {
				double a = 0.9 * g * sqrt(lv[j1] * lv[j2]);
				double sum = kf[j1] + kf[j2], diff = fabs(kf[j1] - kf[j2]);
				// Products far above the partials' own range are rolled off, so they stay glassy rather than hissy
				addPartial(s, sum, a / (1.0 + pow(sum / maxK, 6.0)), fixedPhase);
				addPartial(s, diff, 0.7 * a, fixedPhase);
			}
		}
	}
}

/** Sync, version 2 (Milestone 2, item 6). The same draws and the same ratio sweep as version 1, but the slave's
harmonics are worked out exactly (syncCoefficients) instead of measured from 2048 samples, which aliased: every jump in
the slave puts energy at every harmonic, and what lies above harmonic 1024 of the frame folded back onto the table at
-44 to -60 dBFS (tools/research/sync_reference.cpp).
Grit, saw and triangle: the fold as in version 1, applied to the slave rebuilt from its first SYNC_FOLD_HARMONICS
harmonics in the same 2048-point frame. Folding that band-limited slave aliases at about -120 dBFS; folding the full
slave can't be done without aliasing in a finite frame. The fold is faded in over grit 0..0.15 (version 1 switched it on
at grit 0.01).
Grit, square: version 1's fold turns the square's +-1 into a constant +-sin(a pi/2), a = 1 + 2 grit, which only changes
its level (undone by normalisation) until grit 0.5, where it's zero and the table is silent. Version 2 narrows the pulse
instead, from half the slave cycle at grit 0 to 15% at grit 1. */
const int SYNC_FOLD_HARMONICS = 255;

void syncPrecise(std::vector<Spectrum> &keys, int slave, float r0, const std::vector<float> &jitter, float m, float g,
	float cutoff) {
	const int K = (int)keys.size();
	const int L = SYNC_FOLD_HARMONICS;
	std::vector<double> cr(L + 1), ci(L + 1);
	for (int i = 0; i < K; i++) {
		double u = (double)i / (K - 1);
		double ratio = (double)r0 + u * (1.0 + 6.0 * (double)m) + 0.3 * fabs((double)jitter[i]);
		Spectrum &s = keys[i];
		s = Spectrum();
		if (slave == 1 || g <= 0.f) {
			double width = slave == 1 ? 0.5 - 0.35 * g : 0.5;
			syncCoefficients(slave, ratio, H + 1, cr.data(), ci.data(), width);
			for (int k = 1; k <= H; k++) {
				s.amp[k] = (float)(2.0 * hypot(cr[k], ci[k]));
				s.ph[k] = (float)atan2(ci[k], cr[k]);
			}
		}
		else {
			syncCoefficients(slave, ratio, L + 1, cr.data(), ci.data());
			// The slave from harmonics 1..L in the oversampled frame (its mean doesn't matter: the fold is odd, but the
			// slave's own mean is part of the waveform being folded, so it's kept)
			std::vector<double> re(OVER, 0.0), im(OVER, 0.0);
			for (int k = 1; k <= L; k++) {
				re[k] = cr[k];
				im[k] = ci[k];
				re[OVER - k] = cr[k];
				im[OVER - k] = -ci[k];
			}
			fftPrecise(re, im, true);
			double w = g >= 0.15f ? 1.0 : g / 0.15;
			w = w * w * (3.0 - 2.0 * w);
			double drive = (1.0 + 2.0 * g) * M_PI * 0.5;
			for (int n = 0; n < OVER; n++) {
				double v = re[n] + cr[0];
				re[n] = (1.0 - w) * v + w * sin(v * drive);
				im[n] = 0.0;
			}
			fftPrecise(re, im, false);
			for (int k = 1; k <= H; k++) {
				s.amp[k] = (float)(2.0 * hypot(re[k], im[k]) / OVER);
				s.ph[k] = (float)atan2(im[k], re[k]);
			}
		}
		// Half a cycle later, so the reset edge sits in the middle of the wave rather than on the loop point
		for (int k = 1; k <= H; k++) {
			s.amp[k] *= lowpass(k, cutoff);
			s.ph[k] = (float)remainder((double)s.ph[k] + k * M_PI, 2.0 * M_PI);
		}
	}
}

float peakOf(const float *w);

/** Item 9: raises each wave's fundamental until it carries at least `floor` of the wave's energy (harmonics 1..H). Only
the fundamental changes, by adding a sine in phase with it, so the rest of the wave is untouched. Where the
fundamental is too faint for its phase to mean anything (wt::harmonicReliability), the added sine leans towards the
bass phase instead, smoothly, so a fundamental fading in and out doesn't make the result jump. */
void applyFundamentalFloor(std::vector<float> &table, int W, float floor) {
	double f = floor > 0.9f ? 0.9 : (double)floor;
	for (int w = 0; w < W; w++) {
		float *wave = &table[(size_t)w * N];
		Spectrum s;
		fromSamplesPrecise(wave, N, s);
		double rest = 0.0, loudest = 0.0;
		for (int k = 2; k <= H; k++) {
			rest += (double)s.amp[k] * s.amp[k];
			loudest = fmax(loudest, s.amp[k]);
		}
		double a1 = s.amp[1];
		loudest = fmax(loudest, a1);
		double need = sqrt(f * rest / (1.0 - f));
		if (need <= a1 || loudest <= 0.0)
			continue;
		double c = wt::harmonicReliability(a1 / loudest);
		double re = c * cos((double)s.ph[1]) + (1.0 - c) * cos((double)BASS_PHASE);
		double im = c * sin((double)s.ph[1]) + (1.0 - c) * sin((double)BASS_PHASE);
		double len = sqrt(re * re + im * im);
		if (len < 1e-12) {
			re = cos((double)BASS_PHASE);
			im = sin((double)BASS_PHASE);
			len = 1.0;
		}
		// New fundamental: `need` along that direction; add the difference from the old one
		double nr = need * re / len - a1 * cos((double)s.ph[1]), ni = need * im / len - a1 * sin((double)s.ph[1]);
		double amp = sqrt(nr * nr + ni * ni), ph = atan2(ni, nr);
		for (int n = 0; n < N; n++)
			wave[n] += (float)(amp * cos(2.0 * M_PI * n / N + ph));
	}
}

/** Item 8: the version 2 level modes other than NORM_WAVE_PEAK */
void normaliseTable(std::vector<float> &table, int W, Normalise mode) {
	std::vector<double> peak(W), gainDb(W, 0.0);
	double tablePeak = 0.0;
	for (int w = 0; w < W; w++) {
		peak[w] = peakOf(&table[(size_t)w * N]);
		tablePeak = fmax(tablePeak, peak[w]);
	}
	if (mode == NORM_RMS || mode == NORM_FUNDAMENTAL) {
		// Level each wave measures: RMS, or the fundamental's amplitude (floored at a tenth of the wave's loudest
		// harmonic, so a wave with almost no fundamental isn't boosted without limit)
		std::vector<double> level(W);
		for (int w = 0; w < W; w++) {
			const float *wave = &table[(size_t)w * N];
			if (mode == NORM_RMS) {
				double sum = 0.0;
				for (int i = 0; i < N; i++)
					sum += (double)wave[i] * wave[i];
				level[w] = sqrt(sum / N);
			}
			else {
				Spectrum s;
				fromSamplesPrecise(wave, N, s);
				double loudest = 0.0;
				for (int k = 1; k <= H; k++)
					loudest = fmax(loudest, s.amp[k]);
				level[w] = fmax(s.amp[1], 0.1 * loudest);
			}
		}
		// Gains that would make every level equal; a silent wave takes its neighbour's
		bool any = false;
		for (int w = 0; w < W; w++) {
			if (level[w] > 1e-9) {
				gainDb[w] = -20.0 * log10(level[w]);
				any = true;
			}
			else
				gainDb[w] = w > 0 ? gainDb[w - 1] : NAN;
		}
		if (!any)
			return;
		for (int w = W - 1; w >= 0; w--) // a silent start takes the first real gain
			if (std::isnan(gainDb[w]))
				gainDb[w] = gainDb[w + 1];
		// At most NORM_SMOOTH_DB between neighbours. After the forward pass each wave is within range of the one before;
		// the backward pass then fixes each wave against the one after, which it has already settled, so every pair
		// ends within range.
		const double step = NORM_SMOOTH_DB;
		for (int w = 1; w < W; w++)
			gainDb[w] = fmin(fmax(gainDb[w], gainDb[w - 1] - step), gainDb[w - 1] + step);
		for (int w = W - 2; w >= 0; w--)
			gainDb[w] = fmin(fmax(gainDb[w], gainDb[w + 1] - step), gainDb[w + 1] + step);
	}
	// One more gain for the table: the loudest sample at PEAK (NORM_NONE: only if it would pass PEAK)
	double loudest = 0.0;
	for (int w = 0; w < W; w++)
		loudest = fmax(loudest, peak[w] * pow(10.0, gainDb[w] / 20.0));
	if (loudest <= 1e-9)
		return;
	double overall = PEAK / loudest;
	if (mode == NORM_NONE && overall > 1.0)
		overall = 1.0;
	for (int w = 0; w < W; w++) {
		double g = overall * pow(10.0, gainDb[w] / 20.0);
		float *wave = &table[(size_t)w * N];
		for (int i = 0; i < N; i++)
			wave[i] = (float)(wave[i] * g);
	}
}

/** Builds the keyframe spectra for one table */
std::vector<Spectrum> keyframeSpectra(const Params &p, Rng &rng) {
	// Version 2: harmonics measured, and the oversampled synthesis done, in double precision (cross-platform
	// reproducibility, independent review D4)
	const bool precise = p.version >= 2;
	int K = p.keyframes < 2 ? 2 : (p.keyframes > 8 ? 8 : p.keyframes);
	float b = p.brightness, m = p.movement, g = p.grit;
	std::vector<Spectrum> keys(K);

	// Phases fixed for the whole table (used by pads and leads so neighbouring keyframes don't cancel)
	float fixedPhase[H + 1];
	for (int k = 0; k <= H; k++)
		fixedPhase[k] = rng.range(-PI, PI);

	switch (p.type) {
	case SUB: {
		float h2 = rng.range(0.6f, 1.f), h3 = rng.range(0.4f, 1.f), h4 = rng.range(0.f, 1.f);
		std::vector<float> drift = wander(rng, K, 0.f, 0.6f, m);
		for (int i = 0; i < K; i++) {
			Spectrum &s = keys[i];
			float d = 1.f + drift[i];
			s.amp[1] = 1.f;
			s.amp[2] = fmaxf(0.f, (0.06f + 0.22f * b) * h2 * d);
			s.amp[3] = fmaxf(0.f, (0.03f + 0.12f * b) * h3 * (2.f - d));
			s.amp[4] = fmaxf(0.f, 0.08f * g * h4 * d);
			s.amp[5] = 0.04f * g * g;
			for (int k = 1; k <= 5; k++)
				s.ph[k] = BASS_PHASE + (k > 1 ? fixedPhase[k] * 0.3f : 0.f);
		}
		break;
	}
	case REESE: {
		// Two saws with a small phase offset between them that drifts across the table: the harmonics comb in and out
		// like detuned saws beating. The offset stays small so the fundamental never cancels.
		std::vector<float> delta = wander(rng, K, rng.range(0.02f, 0.08f), 0.18f, 0.3f + m);
		float cutoff = 6.f + powf(b, 1.5f) * 110.f;
		float mix = rng.range(0.7f, 1.f);
		for (int i = 0; i < K; i++) {
			Spectrum &s = keys[i];
			float dl = fabsf(delta[i]);
			for (int k = 1; k <= H; k++) {
				float re = cosf(-PI / 2) + mix * cosf(-PI / 2 + k * dl);
				float im = sinf(-PI / 2) + mix * sinf(-PI / 2 + k * dl);
				s.amp[k] = hypotf(re, im) / k * lowpass(k, cutoff);
				s.ph[k] = atan2f(im, re);
			}
			// Grit: a touch of saturation, done in the time domain then band-limited again
			if (precise)
				drive(s, g, cutoff * 1.3f);
			else if (g > 0.01f)
				saturate(s, g, cutoff * 1.3f, precise);
		}
		break;
	}
	case NEURO: {
		// FM into a wavefolder, then a formant bump that moves across the table
		int ratio = rng.integer(1, 3);
		std::vector<float> index = wander(rng, K, rng.range(0.6f, 1.6f), 1.2f, m);
		std::vector<float> formant = wander(rng, K, rng.range(6.f, 14.f), 8.f + 30.f * b, m);
		float drive = 1.f + 2.5f * g;
		float cutoff = 10.f + powf(b, 1.3f) * 110.f;
		for (int i = 0; i < K; i++) {
			std::vector<float> y(OVER);
			float I = fabsf(index[i]) * (0.6f + 1.8f * g);
			// The version 2 branch outside the loop, so version 1's loop is build 11's as written (under -ffast-math a
			// branch inside it changed how Apple clang compiled Bell's: see docs/wavpak/ALGORITHMS.md section 11)
			if (precise) {
				for (int n = 0; n < OVER; n++) {
					double th = 2.0 * M_PI * n / OVER;
					y[n] = (float)sin(sin(th + (double)I * sin(ratio * th)) * drive * M_PI * 0.5);
				}
			}
			else {
				for (int n = 0; n < OVER; n++) {
					float th = 2.f * PI * n / OVER;
					y[n] = fold(sinf(th + I * sinf(ratio * th)) * drive);
				}
			}
			analyse(y.data(), OVER, keys[i], precise);
			float fc = fmaxf(3.f, fabsf(formant[i]));
			for (int k = 1; k <= H; k++)
				keys[i].amp[k] *= (0.35f + 1.6f * gauss(k, fc, 2.f + fc * 0.25f)) * lowpass(k, cutoff);
		}
		break;
	}
	case WOBBLE: {
		// Vowel formants: each keyframe is a vowel, so the table "talks" as it morphs
		int vowel = rng.integer(0, 4);
		float shift = 0.6f + 0.8f * b;
		float odd = rng.range(0.f, 1.f);
		float f1 = VOWELS[vowel][0], f2 = VOWELS[vowel][1];
		for (int i = 0; i < K; i++) {
			if (i > 0) {
				// Move to another vowel; with little movement, only part of the way
				int step = 1 + (int)(m * 3.f * rng.uniform());
				vowel = (vowel + (rng.uniform() < 0.5f ? step : 5 - step)) % 5;
				float amount = 0.25f + 0.75f * m;
				f1 += (VOWELS[vowel][0] - f1) * amount;
				f2 += (VOWELS[vowel][1] - f2) * amount;
			}
			float F1 = f1 * shift, F2 = f2 * shift;
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float source = (1.f / k) * ((k % 2 == 0) ? (1.f - 0.7f * odd) : 1.f);
				float filter = 0.12f + 1.6f * gauss(k, F1, 1.5f + F1 * 0.2f) + 1.1f * gauss(k, F2, 2.f + F2 * 0.15f);
				s.amp[k] = source * filter * (1.f + g * 0.6f * (k % 2)) * lowpass(k, 20.f + 100.f * b);
				s.ph[k] = -PI / 2;
			}
		}
		break;
	}
	case HOOVER: {
		// Pulse width sweep plus a second, slightly different pulse (the "detuned" layer)
		std::vector<float> pw = wander(rng, K, rng.range(0.42f, 0.5f), 0.25f, m);
		float layer = 0.35f + 0.5f * rng.uniform();
		float offset = rng.range(0.05f, 0.3f);
		float cutoff = 18.f + powf(b, 1.2f) * 109.f;
		for (int i = 0; i < K; i++) {
			float w1 = fminf(0.5f, fmaxf(0.06f, fabsf(pw[i])));
			float w2 = fminf(0.5f, fmaxf(0.06f, w1 * (0.75f + 0.2f * m)));
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				// Pulse of width w: (2/(k pi)) sin(k pi w) cos(k(theta - pi w))
				float a1 = 2.f / (k * PI) * sinf(k * PI * w1), p1 = -k * PI * w1;
				float a2 = layer * 2.f / (k * PI) * sinf(k * PI * w2), p2 = -k * PI * w2 + k * offset * (1.f + m);
				float re = a1 * cosf(p1) + a2 * cosf(p2), im = a1 * sinf(p1) + a2 * sinf(p2);
				s.amp[k] = hypotf(re, im) * lowpass(k, cutoff);
				s.ph[k] = atan2f(im, re);
			}
			// Version 2: grit drives the two pulses into oversampled saturation (version 1 ignored grit here)
			if (precise)
				drive(s, g, fminf(cutoff * 1.3f, (float)H));
		}
		break;
	}
	case STAB: {
		// Bright and rich at the start, closing down quickly across the table
		float sq = rng.uniform();
		float cutoff0 = 24.f + powf(b, 1.1f) * 103.f;
		float res = 1.f + 0.8f * g;
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			float cutoff = 3.f + cutoff0 * expf(-u * (1.f + 4.f * m));
			Spectrum &s = keys[i];
			if (precise) {
				// Version 2: grit is resonance (a peak at the cutoff, up to 7x, as wide as the filter is high) and drive
				// (version 1's peak was 1.8x and two harmonics wide, which peak normalisation all but removed)
				float peak = 6.f * g, width = 1.5f + 0.08f * cutoff;
				for (int k = 1; k <= H; k++) {
					float saw = 1.f / k, square = (k % 2) ? 1.f / k : 0.f;
					s.amp[k] = ((1.f - sq) * saw + sq * square) * lowpass(k, cutoff) * (1.f + peak * gauss(k, cutoff, width));
					s.ph[k] = -PI / 2 + fixedPhase[k] * 0.15f;
				}
				drive(s, 0.7f * g, fminf(cutoff * 2.f + 8.f, (float)H));
				continue;
			}
			for (int k = 1; k <= H; k++) {
				float saw = 1.f / k, square = (k % 2) ? 1.f / k : 0.f;
				s.amp[k] = ((1.f - sq) * saw + sq * square) * lowpass(k, cutoff) * (1.f + (res - 1.f) * gauss(k, cutoff, 2.f));
				s.ph[k] = -PI / 2 + fixedPhase[k] * 0.15f;
			}
		}
		break;
	}
	case ACID: {
		bool square = rng.uniform() < 0.4f;
		std::vector<float> env = wander(rng, K, rng.range(0.2f, 0.6f), 0.5f, m);
		float q = 1.5f + 6.f * g;
		for (int i = 0; i < K; i++) {
			float e = fminf(1.f, fabsf(env[i]));
			float cutoff = 3.f + (6.f + 100.f * b) * e;
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float src = square ? ((k % 2) ? 1.f / k : 0.f) : 1.f / k;
				s.amp[k] = src * fminf(resonant(k, cutoff, q), 8.f) * lowpass(k, cutoff * 2.5f, 6.f);
				s.ph[k] = -PI / 2;
			}
		}
		break;
	}
	case WARM: {
		float tilt = rng.range(1.5f, 2.1f);
		std::vector<float> even = wander(rng, K, rng.range(0.4f, 1.f), 0.6f, m);
		float cutoff = 4.f + powf(b, 1.4f) * 40.f;
		float wobble[H + 1];
		for (int k = 0; k <= H; k++)
			wobble[k] = rng.range(0.8f, 1.2f);
		for (int i = 0; i < K; i++) {
			float ev = fminf(1.f, fabsf(even[i]));
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				s.amp[k] = powf((float)k, -tilt) * wobble[k] * ((k % 2 == 0) ? ev : 1.f) * lowpass(k, cutoff) * (1.f + 0.4f * g * gauss(k, 3.f, 1.5f));
				s.ph[k] = fixedPhase[k];
			}
		}
		break;
	}
	case GLASSY: {
		if (precise) {
			glassy(keys, rng, fixedPhase, b, m, g);
			break;
		}
		// A few bell-like partials whose levels drift at their own rates
		int partials = rng.integer(5, 9);
		int maxK = 12 + (int)(b * 90.f);
		std::vector<int> ks;
		std::vector<float> level, rate, phase;
		ks.push_back(1);
		for (int j = 0; j < partials; j++)
			ks.push_back(rng.integer(3, maxK));
		for (size_t j = 0; j < ks.size(); j++) {
			level.push_back(j == 0 ? 0.8f : rng.range(0.25f, 1.f) / sqrtf((float)ks[j]));
			rate.push_back(rng.range(0.5f, 2.5f));
			phase.push_back(rng.range(0.f, 2.f * PI));
		}
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			Spectrum &s = keys[i];
			for (size_t j = 0; j < ks.size(); j++) {
				float lv = level[j] * (1.f - m * 0.85f * (0.5f + 0.5f * sinf(2.f * PI * rate[j] * u + phase[j])));
				s.amp[ks[j]] += lv * (1.f + g * 0.5f);
				s.ph[ks[j]] = fixedPhase[ks[j]];
			}
		}
		break;
	}
	case TALKING: {
		// Walks through the vowels in order, so the table says a word as it morphs; three sharper formants than Wobble
		int start = rng.integer(0, 4);
		int dir = rng.uniform() < 0.5f ? 1 : 4; // forwards or backwards round the vowels
		float shift = 0.55f + 0.9f * b;
		float pulse = rng.uniform();
		float F3 = rng.range(2400.f, 2900.f) / 55.f;
		float span = 0.6f + 2.4f * m; // how many vowels the table passes through
		for (int i = 0; i < K; i++) {
			float x = span * i / (K - 1);
			int n = (int)floorf(x);
			float fr = x - n;
			int v0 = (start + dir * n) % 5, v1 = (v0 + dir) % 5;
			float F1 = (VOWELS[v0][0] + (VOWELS[v1][0] - VOWELS[v0][0]) * fr) * shift;
			float F2 = (VOWELS[v0][1] + (VOWELS[v1][1] - VOWELS[v0][1]) * fr) * shift;
			float f3 = F3 * shift;
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float source = (1.f / k) * ((k % 2 == 0) ? (1.f - 0.8f * pulse) : 1.f);
				float filter = 0.06f + 2.2f * gauss(k, F1, 1.f + F1 * 0.12f) + 1.6f * gauss(k, F2, 1.5f + F2 * 0.1f) +
					0.8f * gauss(k, f3, 3.f + f3 * 0.08f);
				s.amp[k] = source * filter * lowpass(k, 24.f + 100.f * b);
				s.ph[k] = -PI / 2;
			}
			if (precise)
				drive(s, g, 30.f + 97.f * b);
			else if (g > 0.01f)
				saturate(s, g, 30.f + 97.f * b, precise);
		}
		break;
	}
	case BELL: {
		// Two-operator FM at a whole-number ratio (so it still loops), with the index dying away like a struck bell
		static const int RATIOS[8][2] = {{1, 2}, {1, 3}, {2, 5}, {2, 7}, {3, 7}, {1, 4}, {3, 8}, {1, 5}};
		int r = rng.integer(0, 7);
		float c = (float)RATIOS[r][0], mo = (float)RATIOS[r][1];
		float I0 = 1.f + 5.f * b;
		std::vector<float> wobble = wander(rng, K, 1.f, 0.35f, m);
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			float I = I0 * fmaxf(0.05f, fabsf(wobble[i])) * expf(-u * 2.5f * m);
			float I2 = I * 0.5f * g; // grit: a second, octave-up modulator for a harsher strike
			std::vector<float> y(OVER);
			// Version 2 branch outside the loop: version 1's loop exactly as in build 11 (see Neuro)
			if (precise) {
				for (int n = 0; n < OVER; n++) {
					double th = 2.0 * M_PI * n / OVER;
					y[n] = (float)sin(c * th + (double)I * sin(mo * th) + (double)I2 * sin(2.0 * mo * th));
				}
			}
			else {
				for (int n = 0; n < OVER; n++) {
					float th = 2.f * PI * n / OVER;
					y[n] = sinf(c * th + I * sinf(mo * th) + I2 * sinf(2.f * mo * th));
				}
			}
			analyse(y.data(), OVER, keys[i], precise);
			for (int k = 1; k <= H; k++)
				keys[i].amp[k] *= lowpass(k, 30.f + 97.f * b);
		}
		break;
	}
	case PLUCK: {
		// A plucked string: bright at the start, the high harmonics dying away first. The pick position notches some out.
		float pick = rng.range(0.08f, 0.3f);
		float cutoff = 16.f + powf(b, 1.2f) * 111.f;
		float tilt = 1.3f - 0.5f * g; // grit: a harder pick
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float damp = expf(-u * (0.5f + 6.f * m) * powf(k / 12.f, 1.3f));
				float comb = 0.15f + 0.85f * fabsf(sinf(PI * k * pick));
				s.amp[k] = powf((float)k, -tilt) * comb * damp * lowpass(k, cutoff);
				s.ph[k] = -PI / 2 + fixedPhase[k] * 0.1f;
			}
		}
		break;
	}
	case SYNC: {
		// Hard sync: a second oscillator restarted every cycle, its pitch sweeping up across the table
		int slave = rng.integer(0, 2); // saw, square, triangle
		float r0 = rng.range(1.1f, 2.f);
		std::vector<float> jitter = wander(rng, K, 0.f, 0.5f, m);
		float cutoff = 20.f + powf(b, 1.2f) * 107.f;
		if (precise) {
			syncPrecise(keys, slave, r0, jitter, m, g, cutoff);
			break;
		}
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			float ratio = r0 + u * (1.f + 6.f * m) + 0.3f * fabsf(jitter[i]);
			std::vector<float> y(OVER);
			for (int n = 0; n < OVER; n++) {
				float ph = ratio * n / OVER;
				ph -= floorf(ph);
				float v = slave == 0 ? 1.f - 2.f * ph : (slave == 1 ? (ph < 0.5f ? 1.f : -1.f) : 1.f - 4.f * fabsf(ph - 0.5f));
				y[n] = g > 0.01f ? fold(v * (1.f + 2.f * g)) : v;
			}
			analyse(y.data(), OVER, keys[i], precise);
			// Half a cycle later, so the reset edge sits in the middle of the wave rather than on the loop point
			for (int k = 1; k <= H; k++) {
				keys[i].amp[k] *= lowpass(k, cutoff);
				keys[i].ph[k] = remainderf(keys[i].ph[k] + k * PI, 2.f * PI);
			}
		}
		break;
	}
	case FOLD: {
		// A sine or triangle driven harder and harder into a wavefolder (tearout / neuro leads)
		bool triangle = rng.uniform() < 0.4f;
		float bias = rng.range(0.f, 0.3f) * (0.3f + g); // asymmetry adds even harmonics
		std::vector<float> jitter = wander(rng, K, 0.f, 0.6f, m);
		float cutoff = 20.f + powf(b, 1.2f) * 107.f;
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			float drive = 1.f + (1.f + 7.f * m) * powf(u, 1.2f) + 0.4f * fabsf(jitter[i]);
			std::vector<float> y(OVER);
			// Version 2 branch outside the loop: version 1's loop exactly as in build 11 (see Neuro)
			if (precise) {
				for (int n = 0; n < OVER; n++) {
					double th = 2.0 * M_PI * n / OVER;
					double in = triangle ? triFold(4.f * n / OVER - 1.f) : sin(th);
					double x = in * drive + bias;
					y[n] = (float)((1.0 - g) * sin(x * M_PI * 0.5) + g * triFold((float)x));
				}
			}
			else {
				for (int n = 0; n < OVER; n++) {
					float th = 2.f * PI * n / OVER;
					float in = triangle ? triFold(4.f * n / OVER - 1.f) : sinf(th);
					float x = in * drive + bias;
					y[n] = (1.f - g) * sinf(x * PI * 0.5f) + g * triFold(x);
				}
			}
			analyse(y.data(), OVER, keys[i], precise);
			for (int k = 1; k <= H; k++)
				keys[i].amp[k] *= lowpass(k, cutoff);
		}
		break;
	}
	case CHOIR: {
		// Voices singing vowels: formants (for a note around 110 Hz) on a soft source, each harmonic's level drifting a
		// little like an ensemble
		int vowel = rng.integer(0, 4);
		float reg = 0.8f + 0.9f * b;
		for (int i = 0; i < K; i++) {
			if (i > 0 && rng.uniform() < 0.3f + 0.6f * m)
				vowel = (vowel + rng.integer(1, 4)) % 5;
			float F1 = VOWELS[vowel][0] * 0.5f * reg, F2 = VOWELS[vowel][1] * 0.5f * reg, F3 = 2700.f / 110.f * reg;
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float filter = 0.05f + 1.4f * gauss(k, F1, 1.f + F1 * 0.2f) + 1.f * gauss(k, F2, 1.2f + F2 * 0.15f) +
					0.5f * gauss(k, F3, 2.f + F3 * 0.1f);
				float ensemble = 1.f + 0.3f * rng.range(-1.f, 1.f) * (0.3f + m);
				float breath = 0.12f * g * lowpass(k, 60.f) * (k > 6);
				s.amp[k] = (powf((float)k, -1.1f) * filter + breath) * ensemble * lowpass(k, 10.f + 80.f * b);
				s.ph[k] = fixedPhase[k];
			}
		}
		break;
	}
	case STRINGS: {
		// An ensemble of slightly detuned saws (more voices and softer than a Reese) with a body resonance
		int voices = rng.integer(3, 5);
		float offset[5], drift[5];
		for (int v = 0; v < voices; v++) {
			offset[v] = rng.range(-1.f, 1.f) * 0.12f;
			drift[v] = rng.range(-1.f, 1.f) * 0.9f * m;
		}
		float body1 = rng.range(3.f, 8.f), body2 = rng.range(10.f, 20.f);
		float cutoff = 8.f + powf(b, 1.2f) * 60.f;
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			float swell = cutoff * (1.f + 1.2f * m * sinf(PI * u)); // opens up in the middle of the table, like a bow swell
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float re = 0.f, im = 0.f;
				for (int v = 0; v < voices; v++) {
					float ph = -PI / 2 + k * (offset[v] + drift[v] * u);
					re += cosf(ph);
					im += sinf(ph);
				}
				float body = 1.f + 0.5f * gauss(k, body1, 2.f) + 0.3f * gauss(k, body2, 4.f);
				s.amp[k] = hypotf(re, im) / voices / k * lowpass(k, swell) * body;
				s.ph[k] = remainderf(atan2f(im, re) + k * PI, 2.f * PI); // saw edges mid-wave, not on the loop point
			}
			if (precise)
				drive(s, g * 0.6f, cutoff * 1.5f, 0.09f);
			else if (g > 0.01f)
				saturate(s, g * 0.6f, cutoff * 1.5f, precise);
		}
		break;
	}
	case EVOLVING:
	default: {
		// Three or four broad spectral bumps that drift slowly across the table
		int bumps = rng.integer(3, 4);
		std::vector<float> centre, width, height, drift;
		for (int j = 0; j < bumps; j++) {
			centre.push_back(rng.range(1.f, 8.f + 40.f * b));
			width.push_back(rng.range(1.5f, 6.f));
			height.push_back(rng.range(0.4f, 1.f));
			drift.push_back(rng.range(-1.f, 1.f) * (4.f + 24.f * b));
		}
		for (int i = 0; i < K; i++) {
			float u = (float)i / (K - 1);
			Spectrum &s = keys[i];
			for (int k = 1; k <= H; k++) {
				float env = 0.08f;
				for (int j = 0; j < bumps; j++)
					env += height[j] * gauss(k, fmaxf(1.f, centre[j] + drift[j] * m * u), width[j]);
				s.amp[k] = env / powf((float)k, 0.8f) * lowpass(k, 6.f + 80.f * b) * (1.f + 0.3f * g * (k % 2));
				s.ph[k] = fixedPhase[k];
			}
		}
		break;
	}
	}

	// Start from the user's waves: the first keyframe is their wave, and each later one is more of the type's sound
	if (p.source.size() >= (size_t)N) {
		std::vector<Spectrum> src;
		for (size_t j = 0; j + N <= p.source.size(); j += N) {
			Spectrum s;
			analyse(&p.source[j], N, s, precise);
			float r = spectrumRms(s);
			if (r > 1e-4f) {
				for (int k = 1; k <= H; k++)
					s.amp[k] /= r;
				src.push_back(s);
			}
		}
		if (!src.empty()) {
			int S = (int)src.size();
			float mix = p.sourceMix < 0.f ? 0.f : (p.sourceMix > 1.f ? 1.f : p.sourceMix);
			for (int i = 0; i < K; i++) {
				const Spectrum &a = src[S == 1 ? 0 : (int)lroundf((float)i * (S - 1) / (K - 1))];
				Spectrum &key = keys[i];
				float r = spectrumRms(key);
				float t = mix * i / (K - 1);
				if (p.version >= 2) {
					// The shared phase rule (wt::interpolateHarmonic), as in the morphs. The version 1 blend below averages
					// unit phasors, which becomes rounding noise where the two phases are opposite (finding OS-014).
					double maxA = 0.0, maxKey = 0.0;
					for (int k = 1; k <= H; k++) {
						maxA = fmax(maxA, a.amp[k]);
						maxKey = fmax(maxKey, r > 1e-9f ? key.amp[k] / r : 0.f);
					}
					for (int k = 1; k <= H; k++) {
						float kb = r > 1e-9f ? key.amp[k] / r : 0.f;
						double mag, ph;
						wt::interpolateHarmonic(a.amp[k], a.ph[k], maxA, kb, key.ph[k], maxKey, t, &mag, &ph);
						key.amp[k] = (float)mag;
						key.ph[k] = (float)ph;
					}
					continue;
				}
				for (int k = 1; k <= H; k++) {
					float kb = r > 1e-9f ? key.amp[k] / r : 0.f;
					float re = (1.f - t) * cosf(a.ph[k]) + t * cosf(key.ph[k]);
					float im = (1.f - t) * sinf(a.ph[k]) + t * sinf(key.ph[k]);
					key.amp[k] = (1.f - t) * a.amp[k] + t * kb;
					key.ph[k] = (fabsf(re) + fabsf(im) > 1e-6f) ? atan2f(im, re) : key.ph[k];
				}
			}
		}
	}

	// Bass: the fundamental is a sine at the same phase on every keyframe (shift the whole wave in time so the shape is
	// kept), and stays the loudest harmonic, so the sub never thins out or cancels as the table morphs
	if (isBass(p.type)) {
#ifdef WAVPAK_RESEARCH
		// Research builds only (tools/research/alignment_study.cpp, review response 04 M2-2): alternative alignments.
		// 1: reliability-weighted, a faint fundamental's shift leaning on the previous keyframe's; 2: no alignment.
		double previousShift = 0.0;
		bool first = true;
#endif
		for (Spectrum &s : keys) {
#ifdef WAVPAK_RESEARCH
			if (research::alignment == 2)
				continue;
			if (research::alignment == 1 && precise) {
				double top = 0.0;
				for (int k = 1; k <= H; k++)
					top = fmax(top, s.amp[k]);
				double c = top > 0.0 ? wt::harmonicReliability(s.amp[1] / top) : 0.0;
				double own = remainder((double)BASS_PHASE - s.ph[1], 2.0 * M_PI);
				double shift = first ? own : previousShift + c * remainder(own - previousShift, 2.0 * M_PI);
				first = false;
				previousShift = shift;
				for (int k = 1; k <= H; k++)
					s.ph[k] = (float)remainder((double)s.ph[k] + k * shift, 2.0 * M_PI);
				if (s.amp[1] < 1e-6f)
					s.amp[1] = 1e-3f;
				goto dominance;
			}
#endif
			{
			if (s.amp[1] < 1e-6f)
				s.amp[1] = 1e-3f;
			float shift = BASS_PHASE - s.ph[1];
			if (precise) {
				// Version 2: k * shift reaches about 800 rad at k = 127, where a float step is 6e-5 rad
				for (int k = 1; k <= H; k++)
					s.ph[k] = (float)remainder((double)s.ph[k] + k * (double)shift, 2.0 * M_PI);
			}
			else {
				for (int k = 1; k <= H; k++)
					s.ph[k] = remainderf(s.ph[k] + k * shift, 2.f * PI);
			}
			s.ph[1] = BASS_PHASE;
			}
#ifdef WAVPAK_RESEARCH
		dominance:
#endif
			float maxOther = 0.f;
			for (int k = 2; k <= H; k++)
				maxOther = fmaxf(maxOther, s.amp[k]);
			if (s.amp[1] < BASS_DOMINANCE * maxOther) {
				float scale = s.amp[1] / (BASS_DOMINANCE * maxOther);
				for (int k = 2; k <= H; k++)
					s.amp[k] *= scale;
			}
		}
	}
	return keys;
}

float peakOf(const float *w) {
	float peak = 0.f;
	for (int i = 0; i < N; i++)
		peak = fmaxf(peak, fabsf(w[i]));
	return peak;
}

int keyframeCount(const Params &p, int W) {
	int K = p.keyframes < 2 ? 2 : (p.keyframes > 8 ? 8 : p.keyframes);
	return K > W ? W : K;
}

int waveCount(const Params &p) {
	return p.waves < 2 ? 2 : (p.waves > 4096 ? 4096 : p.waves);
}

/** Waves the keyframes sit on during the outward half of a ping-pong */
std::vector<int> pingPongKeys(int W, int K) {
	std::vector<int> at(K);
	for (int j = 0; j < K; j++)
		at[j] = (int)lroundf((float)j * (W / 2) / (K - 1));
	return at;
}

/** Where each wave sits between the keyframes, 0..K-1 (for every motion except the plain sweep) */
std::vector<float> motionPath(const Params &p, int W, int K) {
	std::vector<float> pos(W);
	switch (p.motion) {
	case PING_PONG: {
		// Out over the first half and back over the second, so the last wave sits next to the first. Every keyframe
		// lands on a whole wave, on the way out and again on the way back.
		std::vector<int> at = pingPongKeys(W, K);
		for (int w = 0; w < W; w++) {
			int x = w <= W / 2 ? w : W - w;
			int j = 0;
			while (j + 2 < K && x >= at[j + 1])
				j++;
			int span = at[j + 1] - at[j];
			pos[w] = j + (span > 0 ? (float)(x - at[j]) / span : 0.f);
		}
		break;
	}
	case STEPPED:
		for (int w = 0; w < W; w++)
			pos[w] = (float)((w * K / W) < K - 1 ? (w * K / W) : K - 1);
		break;
	case RANDOM_WALK: {
		// Its own random numbers, so mutating the sound doesn't change the path
		Rng walk(p.useSeed64 ? seeds::derive(p.seed64, seeds::WALK) : (((uint64_t)p.seed << 8) ^ (uint64_t)p.type) + 0xABCDEFull);
		float x = 0.f, v = 0.f, lo = 0.f, hi = 0.f;
		for (int w = 0; w < W; w++) {
			pos[w] = x;
			lo = fminf(lo, x);
			hi = fmaxf(hi, x);
			v = 0.8f * v + walk.range(-1.f, 1.f) * (0.4f + 0.8f * p.movement);
			x += v;
		}
		// Stretch it to visit the first and last keyframes
		for (int w = 0; w < W; w++)
			pos[w] = hi - lo > 1e-6f ? (pos[w] - lo) / (hi - lo) * (K - 1) : (float)w * (K - 1) / (W - 1);
		break;
	}
	default:
		for (int w = 0; w < W; w++)
			pos[w] = (float)w * (K - 1) / (W - 1);
		break;
	}
	return pos;
}

/** Old-sampler character on one wave: a lower rate (sample and hold) and fewer bits */
void applyVintage(float *wave, Vintage v) {
	int hold = 1, bits = 16;
	bool filter = false;
	switch (v) {
	case S950: hold = 2; bits = 12; filter = true; break;
	// Hold lengths divide 256, so every step is the same length
	case SP1200: hold = 4; bits = 12; break;
	case CRUSH: hold = 8; bits = 8; break;
	default: return;
	}
	float x[N], y[N];
	for (int i = 0; i < N; i++)
		x[i] = filter ? 0.25f * wave[(i + N - 1) % N] + 0.5f * wave[i] + 0.25f * wave[(i + 1) % N] : wave[i];
	float mean = 0.f;
	// The steps are centred on the loop point: the last and first samples share one flat step, so the loop never steps
	for (int i = 0; i < N; i++) {
		int j = ((i + hold / 2) / hold) * hold;
		y[i] = x[j % N];
		mean += y[i];
	}
	mean /= N;
	float peak = 1e-9f;
	for (int i = 0; i < N; i++) {
		y[i] -= mean;
		peak = fmaxf(peak, fabsf(y[i]));
	}
	float levels = (float)(1 << (bits - 1));
	// Fewer bits, then take out the small offset the rounding leaves (the steps stay evenly spaced)
	mean = 0.f;
	for (int i = 0; i < N; i++) {
		wave[i] = roundf(y[i] / peak * levels) / levels;
		mean += wave[i];
	}
	mean /= N;
	for (int i = 0; i < N; i++)
		wave[i] -= mean;
}

/** Nudges each random draw a little (reflecting at the ends, so a value near 1 doesn't jump to 0) */
void mutateGenes(std::vector<uint32_t> &genes, float amount, Rng &r) {
	for (uint32_t &g : genes) {
		if (r.uniform() >= 0.25f + 0.75f * amount)
			continue;
		// Small amounts mostly fine-tune; big ones can also flip choices like an FM ratio or a wave shape
		double u = g / 4294967296.0 + r.gaussian() * (0.05 * amount + 0.2 * amount * amount);
		if (u < 0.0)
			u = -u;
		if (u > 1.0)
			u = 2.0 - u;
		u = u < 0.0 ? 0.0 : (u > 0.9999999 ? 0.9999999 : u);
		g = (uint32_t)(u * 4294967296.0);
	}
}

float clamp01(float x) {
	return x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
}

std::vector<uint32_t> genesOf(const Params &p) {
	if (!p.genes.empty())
		return p.genes;
	std::vector<uint32_t> genes;
	generate(p, &genes);
	return genes;
}

} // namespace

void syncCoefficients(int shape, double ratio, int count, double *re, double *im, double width) {
	for (int k = 0; k < count; k++)
		re[k] = im[k] = 0.0;
	// Segments where the slave is a straight line v = alpha + beta x, x in [x0, x1)
	struct Seg { double x0, x1, alpha, beta; };
	std::vector<Seg> segs;
	for (int j = 0; j < ratio; j++) {
		// Slave phase ph = ratio x - j over this slave cycle
		double start = j / ratio, mid = (j + width) / ratio, end = (j + 1) / ratio;
		if (shape == 0)
			segs.push_back({start, end, 1.0 + 2.0 * j, -2.0 * ratio}); // 1 - 2 ph
		else if (shape == 1) {
			segs.push_back({start, mid, 1.0, 0.0});
			segs.push_back({mid, end, -1.0, 0.0});
		}
		else {
			// -1 + 2 ph / width rising, then 1 - 2 (ph - width) / (1 - width) falling
			double up = 2.0 / width, down = 2.0 / (1.0 - width);
			segs.push_back({start, mid, -1.0 - up * j, up * ratio});
			segs.push_back({mid, end, 1.0 + down * (j + width), -down * ratio});
		}
	}
	for (const Seg &s : segs) {
		double a = s.x0, b = s.x1 < 1.0 ? s.x1 : 1.0;
		if (b <= a)
			continue;
		// k = 0: the mean
		re[0] += s.alpha * (b - a) + 0.5 * s.beta * (b * b - a * a);
		for (int k = 1; k < count; k++) {
			// integral of (alpha + beta x) e^(-i w x), w = 2 pi k:
			//   alpha (e^(-iwa) - e^(-iwb)) / (iw) + beta [x e^(-iwx) / (-iw) + e^(-iwx) / w^2] from a to b
			double w = 2.0 * M_PI * k;
			double ca = cos(w * a), sa = -sin(w * a), cb = cos(w * b), sb = -sin(w * b); // e^(-iwa), e^(-iwb)
			// (e^(-iwa) - e^(-iwb)) / (iw) = -i (e^(-iwa) - e^(-iwb)) / w
			double dr = ca - cb, di = sa - sb;
			double r = s.alpha * di / w, i = -s.alpha * dr / w;
			// x e^(-iwx) / (-iw) = i x e^(-iwx) / w
			r += s.beta * (-(b * sb - a * sa) / w);
			i += s.beta * ((b * cb - a * ca) / w);
			r += s.beta * (cb - ca) / (w * w);
			i += s.beta * (sb - sa) / (w * w);
			re[k] += r;
			im[k] += i;
		}
	}
}

const char *typeName(Type t) {
	static const char *names[TYPE_COUNT] = {"Sub", "Reese", "Neuro", "Wobble", "Hoover", "Stab", "Acid", "Warm", "Glassy", "Evolving",
		"Talking", "Bell", "Pluck", "Sync", "Fold", "Choir", "Strings"};
	return (t >= 0 && t < TYPE_COUNT) ? names[t] : "Table";
}

const char *typeBlurb(Type t) {
	switch (t) {
	case SUB: return "clean sub: a sine with a little 2nd and 3rd harmonic";
	case REESE: return "detuned-saw style beating that phases across the table";
	case NEURO: return "FM into a wavefolder with a moving formant";
	case WOBBLE: return "vowel-like formant sweeps that talk as the table morphs";
	case HOOVER: return "pulse-width and detune sweep";
	case STAB: return "bright and rich, closing down quickly";
	case ACID: return "saw or square with a moving resonant peak";
	case WARM: return "soft, mostly low harmonics";
	case GLASSY: return "sparse, bell-like high partials";
	case EVOLVING: return "slow spectral drift";
	case TALKING: return "talking bass: walks through the vowels like it's saying a word";
	case BELL: return "FM bell: metallic partials that ring and die away";
	case PLUCK: return "plucked string: bright attack, highs dying away first";
	case SYNC: return "hard sync: a tearing sweep as the synced pitch rises";
	case FOLD: return "wavefolder driven harder and harder: tearout and neuro leads";
	case CHOIR: return "voices singing vowels, with a slow ensemble drift";
	case STRINGS: return "detuned saw ensemble with a body resonance";
	default: return "";
	}
}

Group typeGroup(Type t) {
	if (t <= WOBBLE || t == TALKING)
		return BASS;
	if (t <= ACID || (t >= BELL && t <= FOLD))
		return LEAD;
	return PAD;
}

std::vector<Type> typesIn(Group g) {
	std::vector<Type> types;
	static const Type order[TYPE_COUNT] = {SUB, REESE, NEURO, WOBBLE, TALKING, HOOVER, STAB, ACID, BELL, PLUCK, SYNC, FOLD,
		WARM, GLASSY, EVOLVING, CHOIR, STRINGS};
	for (int i = 0; i < TYPE_COUNT; i++)
		if (typeGroup(order[i]) == g)
			types.push_back(order[i]);
	return types;
}

const char *motionName(Motion m) {
	static const char *names[MOTION_COUNT] = {"Sweep", "Ping-pong", "Stepped", "Random walk"};
	return (m >= 0 && m < MOTION_COUNT) ? names[m] : "";
}

const char *vintageName(Vintage v) {
	static const char *names[VINTAGE_COUNT] = {"Off", "S950", "SP1200", "Crush"};
	return (v >= 0 && v < VINTAGE_COUNT) ? names[v] : "";
}

double bandwidthGain(int k, int limit) {
	if (limit >= MAX_HARMONIC)
		return 1.0;
	if (limit < 1)
		limit = 1;
	// Taper from 3/4 of the limit to just past it, so harmonic `limit` itself is still (faintly) there
	double start = 0.75 * limit, end = limit + 1.0;
	if (k <= start)
		return 1.0;
	if (k >= end)
		return 0.0;
	return 0.5 * (1.0 + cos(M_PI * (k - start) / (end - start)));
}

int harmonicsForNote(float midiNote, float sampleRate) {
	double f0 = 440.0 * pow(2.0, (midiNote - 69.0) / 12.0);
	double h = floor(0.5 * sampleRate / f0);
	return h < 1.0 ? 1 : (h > MAX_HARMONIC ? MAX_HARMONIC : (int)h);
}

int bandwidthForNote(float midiNote, float sampleRate) {
	int h = harmonicsForNote(midiNote, sampleRate), best = BANDWIDTH_PROFILES[0];
	for (int profile : BANDWIDTH_PROFILES)
		if (profile <= h)
			best = profile;
	return best;
}

const char *normaliseName(Normalise n) {
	switch (n) {
	case NORM_WAVE_PEAK: return "Wave peak";
	case NORM_TABLE_PEAK: return "Table peak";
	case NORM_RMS: return "Smoothed RMS";
	case NORM_FUNDAMENTAL: return "Fundamental";
	case NORM_NONE: return "None";
	default: return "";
	}
}

double fundamentalShare(const float *wave) {
	Spectrum s;
	fromSamplesPrecise(wave, N, s);
	double total = 0.0;
	for (int k = 1; k <= H; k++)
		total += (double)s.amp[k] * s.amp[k];
	return total > 0.0 ? (double)s.amp[1] * s.amp[1] / total : 0.0;
}

bool sameParams(const Params &a, const Params &b) {
	return a.type == b.type && a.brightness == b.brightness && a.movement == b.movement && a.grit == b.grit &&
		a.keyframes == b.keyframes && a.morph == b.morph && a.seed == b.seed && a.waves == b.waves && a.motion == b.motion &&
		a.vintage == b.vintage && a.source == b.source && a.sourceMix == b.sourceMix && a.genes == b.genes &&
		a.generation == b.generation && a.version == b.version && a.useSeed64 == b.useSeed64 &&
		(!a.useSeed64 || a.seed64 == b.seed64) && a.bandwidth == b.bandwidth && a.normalise == b.normalise &&
		a.fundamentalFloor == b.fundamentalFloor;
}

const char *groupName(Group g) {
	return g == BASS ? "Bass" : (g == LEAD ? "Lead" : "Pad");
}

bool isBass(Type t) {
	return typeGroup(t) == BASS;
}

Params defaults(Type t) {
	Params p;
	p.type = t;
	p.morph = isBass(t) ? wt::SPECTRAL : wt::CROSSFADE;
	switch (t) {
	case SUB: p.brightness = 0.3f; p.movement = 0.3f; p.grit = 0.1f; p.keyframes = 3; break;
	case REESE: p.brightness = 0.6f; p.movement = 0.6f; p.grit = 0.2f; p.keyframes = 5; break;
	case NEURO: p.brightness = 0.6f; p.movement = 0.7f; p.grit = 0.6f; p.keyframes = 6; break;
	case WOBBLE: p.brightness = 0.5f; p.movement = 0.7f; p.grit = 0.3f; p.keyframes = 5; break;
	case HOOVER: p.brightness = 0.7f; p.movement = 0.6f; p.grit = 0.2f; p.keyframes = 4; break;
	case STAB: p.brightness = 0.8f; p.movement = 0.5f; p.grit = 0.3f; p.keyframes = 4; break;
	case ACID: p.brightness = 0.6f; p.movement = 0.7f; p.grit = 0.5f; p.keyframes = 6; break;
	case WARM: p.brightness = 0.35f; p.movement = 0.4f; p.grit = 0.1f; p.keyframes = 4; break;
	case GLASSY: p.brightness = 0.6f; p.movement = 0.5f; p.grit = 0.1f; p.keyframes = 5; break;
	case EVOLVING: p.brightness = 0.5f; p.movement = 0.8f; p.grit = 0.2f; p.keyframes = 6; break;
	case TALKING: p.brightness = 0.5f; p.movement = 0.7f; p.grit = 0.3f; p.keyframes = 6; break;
	case BELL: p.brightness = 0.6f; p.movement = 0.6f; p.grit = 0.2f; p.keyframes = 4; break;
	case PLUCK: p.brightness = 0.8f; p.movement = 0.6f; p.grit = 0.3f; p.keyframes = 4; break;
	case SYNC: p.brightness = 0.7f; p.movement = 0.6f; p.grit = 0.2f; p.keyframes = 5; break;
	case FOLD: p.brightness = 0.6f; p.movement = 0.7f; p.grit = 0.4f; p.keyframes = 5; break;
	case CHOIR: p.brightness = 0.5f; p.movement = 0.5f; p.grit = 0.2f; p.keyframes = 5; break;
	case STRINGS: p.brightness = 0.5f; p.movement = 0.5f; p.grit = 0.2f; p.keyframes = 4; break;
	default: break;
	}
	return p;
}

std::vector<float> generate(const Params &p, std::vector<uint32_t> *genesOut) {
	int W = waveCount(p);
	if (genesOut)
		genesOut->clear();
	// Only the seed and type pick the random choices, so the sliders adjust the same table rather than reshuffling it
	Rng rng(p.useSeed64 ? p.seed64 : ((uint64_t)p.seed << 8) ^ (uint64_t)p.type, p.genes.empty() ? NULL : &p.genes, genesOut);
	// Version 2 onwards: opposite-phase harmonics turn a fixed way instead of the way rounding happens to pick
	wt::PhaseRule rule = p.version >= 2 ? wt::PHASE_POSITIVE_TIE : wt::PHASE_LEGACY;
	std::vector<Spectrum> spectra = keyframeSpectra(p, rng);
	int K = keyframeCount(p, W);
	// Version 2: bandwidth profile (item 7). On the keyframes, so every wave between them is limited too (both morphs
	// and every motion only mix harmonics the keyframes have).
	if (p.version >= 2 && p.bandwidth < H) {
		for (Spectrum &s : spectra)
			for (int k = 1; k <= H; k++)
				s.amp[k] = (float)(s.amp[k] * bandwidthGain(k, p.bandwidth));
	}

	std::vector<float> table((size_t)W * N, 0.f);
	if (p.motion == SWEEP) {
		std::vector<int> positions = keyframePositions(p);
		for (int i = 0; i < K; i++)
			toWave(spectra[i], &table[(size_t)positions[i] * N]);
		wt::morphKeyframes(table.data(), W, positions, p.morph, wt::LINEAR, rule);

		// A crossfade can thin out between keyframes whose harmonics are out of phase. Where that happens, redo the
		// segment as a spectral morph, which keeps the level.
		if (p.morph == wt::CROSSFADE) {
			for (const wt::Segment &seg : wt::segmentsFor(positions)) {
				float floor = 0.35f * fminf(wt::rms(&table[(size_t)seg.from * N]), wt::rms(&table[(size_t)seg.to * N]));
				bool thin = false;
				for (int w = seg.from + 1; w < seg.to && !thin; w++)
					thin = wt::rms(&table[(size_t)w * N]) < floor;
				if (thin) {
					std::vector<int> pair;
					pair.push_back(seg.from);
					pair.push_back(seg.to);
					wt::morphKeyframes(table.data(), W, pair, wt::SPECTRAL, wt::LINEAR, rule);
				}
			}
		}
	}
	else {
		std::vector<float> path = motionPath(p, W, K);
		for (int w = 0; w < W; w++) {
			float x = path[w] < 0.f ? 0.f : (path[w] > K - 1 ? (float)(K - 1) : path[w]);
			int i0 = (int)floorf(x);
			if (i0 > K - 2)
				i0 = K - 2;
			float t = x - i0;
			Spectrum s = t < 1e-6f ? spectra[i0] : (t > 1.f - 1e-6f ? spectra[i0 + 1] : blend(spectra[i0], spectra[i0 + 1], t, p.morph, rule));
			toWave(s, &table[(size_t)w * N]);
		}
	}

	if (p.version >= 2 && p.fundamentalFloor > 0.f)
		applyFundamentalFloor(table, W, p.fundamentalFloor);

	// Old-sampler character, then the same peak on every wave
	for (int w = 0; w < W; w++) {
		float *wave = &table[(size_t)w * N];
		applyVintage(wave, p.vintage);
		if (p.version >= 2 && p.normalise != NORM_WAVE_PEAK)
			continue;
		float peak = peakOf(wave);
		float scale = peak > 1e-9f ? PEAK / peak : 0.f;
		for (int i = 0; i < N; i++)
			wave[i] *= scale;
	}
	if (p.version >= 2 && p.normalise != NORM_WAVE_PEAK)
		normaliseTable(table, W, p.normalise);
	return table;
}

std::vector<int> keyframePositions(const Params &p) {
	int W = waveCount(p), K = keyframeCount(p, W);
	std::vector<int> positions;
	if (p.motion == SWEEP) {
		for (int i = 0; i < K; i++)
			positions.push_back((K == 1) ? 0 : (int)lroundf((float)i * (W - 1) / (K - 1)));
	}
	else if (p.motion == PING_PONG) {
		std::vector<int> at = pingPongKeys(W, K);
		positions = at;
		for (int j = K - 2; j >= 1; j--) // and again on the way back
			if (W - at[j] < W && W - at[j] > at[K - 1])
				positions.push_back(W - at[j]);
	}
	return positions;
}

Params mutate(const Params &parent, float amount, uint32_t seed) {
	Params c = parent;
	amount = clamp01(amount);
	c.genes = genesOf(parent);
	Rng r((uint64_t)seed * 2654435761ull + 99u);
	mutateGenes(c.genes, amount, r);
	c.brightness = clamp01(c.brightness + r.range(-1.f, 1.f) * 0.12f * amount);
	c.movement = clamp01(c.movement + r.range(-1.f, 1.f) * 0.12f * amount);
	c.grit = clamp01(c.grit + r.range(-1.f, 1.f) * 0.12f * amount);
	c.generation = parent.generation + 1;
	return c;
}

Params breed(const Params &a, const Params &b, float amount, uint32_t seed) {
	Params c = a;
	std::vector<uint32_t> ga = genesOf(a), gb = genesOf(b);
	if (b.type != a.type)
		gb = ga; // different recipes draw different things: only the sliders cross over
	Rng r((uint64_t)seed * 2246822519ull + 7u);
	size_t n = ga.size() > gb.size() ? ga.size() : gb.size();
	c.genes.resize(n);
	for (size_t i = 0; i < n; i++) {
		bool fromA = r.uniform() < 0.5f;
		if (i >= gb.size())
			fromA = true;
		if (i >= ga.size())
			fromA = false;
		c.genes[i] = fromA ? ga[i] : gb[i];
	}
	mutateGenes(c.genes, clamp01(amount) * 0.3f, r);
	float t = r.uniform();
	c.brightness = a.brightness + (b.brightness - a.brightness) * t;
	t = r.uniform();
	c.movement = a.movement + (b.movement - a.movement) * t;
	t = r.uniform();
	c.grit = a.grit + (b.grit - a.grit) * t;
	c.generation = (a.generation > b.generation ? a.generation : b.generation) + 1;
	return c;
}

std::string tableName(const Params &p) {
	char buf[64];
	if (p.useSeed64)
		snprintf(buf, sizeof(buf), "%s_%04X", typeName(p.type), (unsigned)(p.seed64 >> 48));
	else
		snprintf(buf, sizeof(buf), "%s_%04u", typeName(p.type), (unsigned)(p.seed % 10000));
	std::string name = buf;
	if (p.generation > 0)
		name += "_g" + std::to_string(p.generation);
	if (p.vintage != VINTAGE_OFF)
		name += std::string("_") + vintageName(p.vintage);
	return name;
}

uint32_t nextSeed(uint32_t previous) {
	Rng rng(previous + 1);
	return rng.next() % 10000;
}

void analyse(const float *wave, float *amp, float *phase) {
	static Fft fft(N);
	float X[N];
	pffft_transform_ordered(fft.setup, wave, X, NULL, PFFFT_FORWARD);
	amp[0] = fabsf(X[0]) / N;
	phase[0] = 0.f;
	amp[N / 2] = fabsf(X[1]) / N;
	phase[N / 2] = 0.f;
	for (int k = 1; k < N / 2; k++) {
		amp[k] = 2.f * hypotf(X[2 * k], X[2 * k + 1]) / N;
		phase[k] = atan2f(X[2 * k + 1], X[2 * k]);
	}
}

} // namespace gen
