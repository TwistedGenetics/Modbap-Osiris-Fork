#include "wtprocess.hpp"

#include <math.h>
#include <string.h>

#include "pffft/pffft.h"

namespace wt {

float blankThreshold() {
	return powf(10.f, BLANK_DB / 20.f);
}

bool isBlank(const float *wave) {
	float threshold = blankThreshold();
	for (int i = 0; i < WAVE; i++)
		if (fabsf(wave[i]) >= threshold)
			return false;
	return true;
}

// Cycle, Normalize and the final clip are the editor's own maths (Wave::updatePost calls these)

void cycleWave(float *out) {
	float start = out[0];
	float end = out[WAVE - 1] / (WAVE - 1) * WAVE;
	for (int i = 0; i < WAVE; i++)
		out[i] -= (end - start) * (i - WAVE / 2) / WAVE;
}

void normalizeWave(float *out) {
	float max = -INFINITY;
	float min = INFINITY;
	for (int i = 0; i < WAVE; i++) {
		if (out[i] > max)
			max = out[i];
		if (out[i] < min)
			min = out[i];
	}
	if (max - min >= 1e-6) {
		for (int i = 0; i < WAVE; i++)
			out[i] = (out[i] - min) / (max - min) * 2.f - 1.f;
	}
	else {
		memset(out, 0, sizeof(float) * WAVE);
	}
}

void clipWave(float *out) {
	for (int i = 0; i < WAVE; i++)
		out[i] = out[i] < -1.f ? -1.f : (out[i] > 1.f ? 1.f : out[i]);
}

void processTable(float *samples, int waveCount, bool cycle, bool normalize) {
	for (int w = 0; w < waveCount; w++) {
		float *wave = samples + w * WAVE;
		if (cycle)
			cycleWave(wave);
		if (normalize)
			normalizeWave(wave);
		clipWave(wave);
	}
}

float rms(const float *wave) {
	double sum = 0.0;
	for (int i = 0; i < WAVE; i++)
		sum += (double)wave[i] * wave[i];
	return (float)sqrt(sum / WAVE);
}

////////////////////
// Blank detection
////////////////////

bool BlankReport::hasEdgeRuns() const {
	for (const Run &r : runs)
		if (r.before < 0 || r.after < 0)
			return true;
	return false;
}

std::string BlankReport::describe(const Run &run) {
	std::string s = (run.first == run.last) ? "wave " + std::to_string(run.first + 1)
		: "waves " + std::to_string(run.first + 1) + "-" + std::to_string(run.last + 1);
	if (run.before >= 0 && run.after >= 0)
		s += " (between " + std::to_string(run.before + 1) + " and " + std::to_string(run.after + 1) + ")";
	else if (run.before < 0 && run.after >= 0)
		s += " (at the start, before " + std::to_string(run.after + 1) + ")";
	else if (run.before >= 0)
		s += " (at the end, after " + std::to_string(run.before + 1) + ")";
	return s;
}

BlankReport findBlanks(const float *samples, int waveCount, int sourceWaves) {
	BlankReport r;
	int checked = waveCount;
	if (sourceWaves >= 0 && sourceWaves < waveCount) {
		checked = sourceWaves;
		r.paddedFrom = sourceWaves;
	}
	r.waveCount = checked;
	for (int w = 0; w < checked; w++)
		if (isBlank(samples + w * WAVE))
			r.blank.push_back(w);
	r.blankCount = (int)r.blank.size();
	r.allBlank = checked > 0 && r.blankCount == checked;
	if (r.allBlank || r.blankCount == 0)
		return r;

	for (size_t i = 0; i < r.blank.size();) {
		size_t j = i;
		while (j + 1 < r.blank.size() && r.blank[j + 1] == r.blank[j] + 1)
			j++;
		Run run;
		run.first = r.blank[i];
		run.last = r.blank[j];
		run.before = run.first > 0 ? run.first - 1 : -1;
		run.after = run.last < checked - 1 ? run.last + 1 : -1;
		r.runs.push_back(run);
		i = j + 1;
	}
	return r;
}

////////////////////
// Morphing
////////////////////

/** pffft ordered real FFT of one wave: out[0] = DC, out[1] = Nyquist, then (re, im) for bins 1..WAVE/2-1 */
struct Fft {
	PFFFT_Setup *setup;
	Fft() { setup = pffft_new_setup(WAVE, PFFFT_REAL); }
	~Fft() { pffft_destroy_setup(setup); }
	void forward(const float *in, float *out) { pffft_transform_ordered(setup, in, out, NULL, PFFFT_FORWARD); }
	void inverse(const float *in, float *out) {
		pffft_transform_ordered(setup, in, out, NULL, PFFFT_BACKWARD);
		for (int i = 0; i < WAVE; i++)
			out[i] /= WAVE;
	}
};

double phaseStep(double phA, double phB, double tolerance) {
	const double TWO_PI = 2.0 * M_PI;
	// Wrap into [-pi, pi)
	double d = phB - phA;
	d -= TWO_PI * floor((d + M_PI) / TWO_PI);
	// Near-opposite phases (either side of pi) turn the positive way
	if (d < -(M_PI - fmin(tolerance, M_PI)))
		d += TWO_PI;
	return d;
}

double harmonicReliability(double r) {
	if (r <= PHASE_RELIABLE_LOW)
		return 0.0;
	if (r >= PHASE_RELIABLE_HIGH)
		return 1.0;
	double x = (log(r) - log(PHASE_RELIABLE_LOW)) / (log(PHASE_RELIABLE_HIGH) - log(PHASE_RELIABLE_LOW));
	return x * x * (3.0 - 2.0 * x);
}

double tieTolerance(double rA, double rB) {
	const double tiny = 1e-30;
	return fmin(M_PI / 2, PHASE_TIE_TOLERANCE + PHASE_NOISE * (1.0 / fmax(rA, tiny) + 1.0 / fmax(rB, tiny)));
}

void interpolateHarmonic(double magA, double phA, double maxA, double magB, double phB, double maxB, double t, double *mag,
	double *ph) {
	double rA = maxA > 0.0 ? magA / maxA : 0.0, rB = maxB > 0.0 ? magB / maxB : 0.0;
	double c = harmonicReliability(fmin(rA, rB));
	// Spectral: levels move linearly, the phase turns by d
	double specMag = magA + (magB - magA) * t, specPh = phA;
	if (c > 0.0)
		specPh = phA + phaseStep(phA, phB, tieTolerance(rA, rB)) * t;
	if (c >= 1.0) {
		*mag = specMag;
		*ph = specPh;
		return;
	}
	// Crossfade: the two harmonics as complex numbers
	double re = (1.0 - t) * magA * cos(phA) + t * magB * cos(phB);
	double im = (1.0 - t) * magA * sin(phA) + t * magB * sin(phB);
	if (c > 0.0) {
		re = c * specMag * cos(specPh) + (1.0 - c) * re;
		im = c * specMag * sin(specPh) + (1.0 - c) * im;
	}
	*mag = hypot(re, im);
	*ph = (re == 0.0 && im == 0.0) ? phA : atan2(im, re);
}

// Version 2's spectral morph works in double precision throughout, so that rounding differences between builds
// (single-precision FFTs, fused multiply-add or not) stay far below one 16-bit step (D4). A plain DFT with a
// precomputed table: 256 points is small enough, and the same table gives the same twiddles everywhere.
namespace {

const int HALF = WAVE / 2;

struct Twiddles {
	double c[WAVE], s[WAVE];
	Twiddles() {
		for (int i = 0; i < WAVE; i++) {
			c[i] = cos(2.0 * M_PI * i / WAVE);
			s[i] = sin(2.0 * M_PI * i / WAVE);
		}
	}
};

const Twiddles &twiddles() {
	static const Twiddles t; // thread-safe initialisation (C++11)
	return t;
}

struct DSpectrum {
	double re[HALF + 1], im[HALF + 1];
};

void dft(const float *x, DSpectrum &out) {
	const Twiddles &tw = twiddles();
	for (int k = 0; k <= HALF; k++) {
		double re = 0.0, im = 0.0;
		for (int n = 0; n < WAVE; n++) {
			int i = (k * n) % WAVE;
			re += x[n] * tw.c[i];
			im -= x[n] * tw.s[i];
		}
		out.re[k] = re;
		out.im[k] = im;
	}
}

void idft(const DSpectrum &in, float *out) {
	const Twiddles &tw = twiddles();
	for (int n = 0; n < WAVE; n++) {
		double v = in.re[0] + ((n & 1) ? -in.re[HALF] : in.re[HALF]);
		for (int k = 1; k < HALF; k++) {
			int i = (k * n) % WAVE;
			v += 2.0 * (in.re[k] * tw.c[i] - in.im[k] * tw.s[i]);
		}
		out[n] = (float)(v / WAVE);
	}
}

/** The version 2 spectral blend of two spectra */
void blendSpectra(const DSpectrum &a, const DSpectrum &b, double t, DSpectrum &out) {
	// DC and Nyquist are real: blend directly
	out.re[0] = a.re[0] + (b.re[0] - a.re[0]) * t;
	out.im[0] = 0.0;
	out.re[HALF] = a.re[HALF] + (b.re[HALF] - a.re[HALF]) * t;
	out.im[HALF] = 0.0;
	double maxA = 0.0, maxB = 0.0;
	for (int k = 1; k < HALF; k++) {
		maxA = fmax(maxA, hypot(a.re[k], a.im[k]));
		maxB = fmax(maxB, hypot(b.re[k], b.im[k]));
	}
	for (int k = 1; k < HALF; k++) {
		double magA = hypot(a.re[k], a.im[k]), magB = hypot(b.re[k], b.im[k]), mag, ph;
		interpolateHarmonic(magA, atan2(a.im[k], a.re[k]), maxA, magB, atan2(b.im[k], b.re[k]), maxB, t, &mag, &ph);
		out.re[k] = mag * cos(ph);
		out.im[k] = mag * sin(ph);
	}
}

} // namespace

void morph(const float *a, const float *b, float t, MorphMode mode, float *out, PhaseRule rule) {
	// The ends are the neighbours themselves, exactly
	if (t <= 0.f || t >= 1.f) {
		memcpy(out, t <= 0.f ? a : b, sizeof(float) * WAVE);
		return;
	}
	if (mode == CROSSFADE) {
		for (int i = 0; i < WAVE; i++)
			out[i] = a[i] + (b[i] - a[i]) * t;
		return;
	}
	if (rule == PHASE_POSITIVE_TIE) {
		DSpectrum sa, sb, so;
		dft(a, sa);
		dft(b, sb);
		blendSpectra(sa, sb, t, so);
		idft(so, out);
		return;
	}

	Fft fft;
	float fa[WAVE], fb[WAVE], fo[WAVE];
	fft.forward(a, fa);
	fft.forward(b, fb);
	// DC and Nyquist are real: blend directly
	fo[0] = fa[0] + (fb[0] - fa[0]) * t;
	fo[1] = fa[1] + (fb[1] - fa[1]) * t;
	for (int k = 1; k < WAVE / 2; k++) {
		float ar = fa[2 * k], ai = fa[2 * k + 1];
		float br = fb[2 * k], bi = fb[2 * k + 1];
		float magA = hypotf(ar, ai), magB = hypotf(br, bi);
		float mag = magA + (magB - magA) * t;
		// Phase: take the shorter way round; if one side is silent use the other side's phase
		float phA = atan2f(ai, ar), phB = atan2f(bi, br);
		if (magA < 1e-9f)
			phA = phB;
		if (magB < 1e-9f)
			phB = phA;
		// The original rule, unchanged (PHASE_LEGACY; version 2 returned above)
		float d = phB - phA;
		while (d > (float)M_PI)
			d -= 2.f * (float)M_PI;
		while (d < -(float)M_PI)
			d += 2.f * (float)M_PI;
		float ph = phA + d * t;
		fo[2 * k] = mag * cosf(ph);
		fo[2 * k + 1] = mag * sinf(ph);
	}
	fft.inverse(fo, out);
}

int fillBlanks(float *samples, int waveCount, const BlankReport &report, MorphMode mode, EdgeMode edges) {
	if (!report.any())
		return 0;
	int n = report.waveCount; // padding is never filled
	int filled = 0;
	float tmp[WAVE];

	// Inner runs: morph from the wave before to the wave after
	for (const Run &run : report.runs) {
		if (run.before < 0 || run.after < 0)
			continue;
		const float *a = samples + run.before * WAVE;
		const float *b = samples + run.after * WAVE;
		int span = run.after - run.before;
		for (int w = run.first; w <= run.last; w++) {
			morph(a, b, (float)(w - run.before) / span, mode, tmp);
			memcpy(samples + w * WAVE, tmp, sizeof(tmp));
			filled++;
		}
	}
	if (edges == EDGE_LEAVE)
		return filled;

	// Edge runs
	const Run *lead = NULL, *trail = NULL;
	for (const Run &run : report.runs) {
		if (run.before < 0)
			lead = &run;
		else if (run.after < 0)
			trail = &run;
	}
	if (!lead && !trail)
		return filled;
	int firstFilled = lead ? lead->last + 1 : 0;
	int lastFilled = trail ? trail->first - 1 : n - 1;

	if (edges == EDGE_HOLD) {
		if (lead)
			for (int w = lead->first; w <= lead->last; w++, filled++)
				memcpy(samples + w * WAVE, samples + firstFilled * WAVE, sizeof(float) * WAVE);
		if (trail)
			for (int w = trail->first; w <= trail->last; w++, filled++)
				memcpy(samples + w * WAVE, samples + lastFilled * WAVE, sizeof(float) * WAVE);
		return filled;
	}

	// Wrap: the trailing and leading runs form one gap that goes from the last filled wave, round the end of the
	// table, to the first filled wave
	int trailLen = trail ? trail->length() : 0;
	int leadLen = lead ? lead->length() : 0;
	int gap = trailLen + leadLen;
	std::vector<float> a(samples + lastFilled * WAVE, samples + (lastFilled + 1) * WAVE);
	std::vector<float> b(samples + firstFilled * WAVE, samples + (firstFilled + 1) * WAVE);
	for (int j = 0; j < gap; j++) {
		int w = (j < trailLen) ? trail->first + j : lead->first + (j - trailLen);
		morph(a.data(), b.data(), (float)(j + 1) / (gap + 1), mode, tmp);
		memcpy(samples + w * WAVE, tmp, sizeof(tmp));
		filled++;
	}
	return filled;
}

////////////////////
// Keyframe morph
////////////////////

float curve(Curve c, float t) {
	t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
	switch (c) {
	case EASE_IN:
		return t * t;
	case EASE_OUT:
		return 1.f - (1.f - t) * (1.f - t);
	case S_CURVE:
		return t * t * (3.f - 2.f * t);
	default:
		return t;
	}
}

std::vector<int> keyframesFor(int waveCount, const bool *marked, int selStart, int selEnd) {
	std::vector<int> keys;
	if (selStart > selEnd) {
		int tmp = selStart;
		selStart = selEnd;
		selEnd = tmp;
	}
	bool range = selStart < selEnd && selStart >= 0 && selEnd < waveCount;
	int lo = range ? selStart : 0;
	int hi = range ? selEnd : waveCount - 1;
	for (int w = lo; w <= hi; w++) {
		bool key = marked && marked[w];
		if (range && (w == lo || w == hi))
			key = true;
		if (key)
			keys.push_back(w);
	}
	return keys;
}

std::vector<Segment> segmentsFor(const std::vector<int> &keyframes) {
	std::vector<Segment> segments;
	for (size_t i = 0; i + 1 < keyframes.size(); i++) {
		Segment seg;
		seg.from = keyframes[i];
		seg.to = keyframes[i + 1];
		if (seg.count() > 0)
			segments.push_back(seg);
	}
	return segments;
}

int morphKeyframes(float *samples, int waveCount, const std::vector<int> &keyframes, MorphMode mode, Curve c,
	PhaseRule rule) {
	int written = 0;
	float tmp[WAVE];
	for (const Segment &seg : segmentsFor(keyframes)) {
		if (seg.from < 0 || seg.to >= waveCount)
			continue;
		// Copies, so the keyframes stay exactly as they were
		std::vector<float> a(samples + seg.from * WAVE, samples + (seg.from + 1) * WAVE);
		std::vector<float> b(samples + seg.to * WAVE, samples + (seg.to + 1) * WAVE);
		int span = seg.to - seg.from;
		if (rule == PHASE_POSITIVE_TIE && mode == SPECTRAL) {
			// Same result as morph() wave by wave, with each keyframe's spectrum computed once
			DSpectrum sa, sb, so;
			dft(a.data(), sa);
			dft(b.data(), sb);
			for (int w = seg.from + 1; w < seg.to; w++) {
				float t = curve(c, (float)(w - seg.from) / span);
				if (t <= 0.f || t >= 1.f) {
					memcpy(samples + w * WAVE, t <= 0.f ? a.data() : b.data(), sizeof(tmp));
				}
				else {
					blendSpectra(sa, sb, t, so);
					idft(so, samples + w * WAVE);
				}
				written++;
			}
			continue;
		}
		for (int w = seg.from + 1; w < seg.to; w++) {
			morph(a.data(), b.data(), curve(c, (float)(w - seg.from) / span), mode, tmp, rule);
			memcpy(samples + w * WAVE, tmp, sizeof(tmp));
			written++;
		}
	}
	return written;
}

} // namespace wt
