#include "quality.hpp"
#include "seeds.hpp"

#include <math.h>
#include <cmath>
#include <string.h>

#include <algorithm>

namespace qa {

int16_t toPcm(float x) {
	// libsndfile 1.2.2, src/pcm.c, f2les_clip_array (16-bit WAV from floats, clipping on, as writeWavetable writes):
	// scaled by 2^31 in float, clipped, rounded to a 32-bit integer by lrintf, then the top 16 bits kept (an arithmetic
	// shift: a floor at 16 bits). Measured against the real exporter by tests/pcm_test.cpp.
	if (!(x == x))
		return 0;
	float scaled = x * (8.0f * 0x10000000);
	if (scaled >= (1.0 * 0x7FFFFFFF))
		return 32767;
	if (scaled <= (-8.0 * 0x10000000))
		return -32768;
	int value = (int)lrintf(scaled);
	return (int16_t)(value >> 16);
}

std::vector<int16_t> canonicalPcm(const std::vector<float> &table) {
	std::vector<int16_t> out(table.size());
	for (size_t i = 0; i < table.size(); i++)
		out[i] = toPcm(table[i]);
	return out;
}

uint64_t pcmHash(const std::vector<int16_t> &pcm) {
	uint64_t h = seeds::absorb(0x50434D3136000000ULL, (uint64_t)pcm.size()); // "PCM16"
	for (size_t i = 0; i < pcm.size(); i += 4) {
		uint64_t word = 0;
		for (size_t j = 0; j < 4 && i + j < pcm.size(); j++)
			word |= (uint64_t)(uint16_t)pcm[i + j] << (16 * j);
		h = seeds::absorb(h, word);
	}
	return h;
}

namespace {

/** Harmonics 1..H of one 256-sample wave, double precision (radix-2 FFT, fixed twiddles) */
struct Wave {
	double amp[H + 1], ph[H + 1], energy;
};

struct Twiddles {
	double c[WAVE], s[WAVE];
	Twiddles() {
		for (int i = 0; i < WAVE; i++) {
			c[i] = cos(2.0 * M_PI * i / WAVE);
			s[i] = sin(2.0 * M_PI * i / WAVE);
		}
	}
};

void fft256(double *re, double *im) {
	static const Twiddles tw; // initialised once, thread-safely (C++11)
	const double *c = tw.c, *s = tw.s;
	for (int i = 1, j = 0; i < WAVE; i++) {
		int bit = WAVE >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j) {
			std::swap(re[i], re[j]);
			std::swap(im[i], im[j]);
		}
	}
	for (int m = 2; m <= WAVE; m <<= 1) {
		int step = WAVE / m;
		for (int start = 0; start < WAVE; start += m)
			for (int j = 0; j < m / 2; j++) {
				double wr = c[j * step], wi = -s[j * step];
				int a = start + j, b = a + m / 2;
				double tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
				re[b] = re[a] - tr;
				im[b] = im[a] - ti;
				re[a] += tr;
				im[a] += ti;
			}
	}
}

Wave analyseWave(const float *y) {
	double re[WAVE], im[WAVE];
	for (int i = 0; i < WAVE; i++) {
		re[i] = y[i];
		im[i] = 0.0;
	}
	fft256(re, im);
	Wave w;
	w.energy = 0.0;
	w.amp[0] = w.ph[0] = 0.0;
	for (int k = 1; k <= H; k++) {
		w.amp[k] = 2.0 * sqrt(re[k] * re[k] + im[k] * im[k]) / WAVE;
		w.ph[k] = atan2(im[k], re[k]);
		w.energy += w.amp[k] * w.amp[k];
	}
	return w;
}

double wrap(double x) {
	return remainder(x, 2.0 * M_PI);
}

/** Energy share per harmonic (sums to 1) */
void distribution(const Wave &w, double *p) {
	p[0] = 0.0;
	for (int k = 1; k <= H; k++)
		p[k] = w.energy > 0.0 ? w.amp[k] * w.amp[k] / w.energy : 0.0;
}

double shape(const Wave &a, const Wave &b) {
	double s = 0.0, ea = sqrt(a.energy) + 1e-300, eb = sqrt(b.energy) + 1e-300;
	for (int k = 1; k <= H; k++)
		s += fabs(a.amp[k] / ea - b.amp[k] / eb);
	return s;
}

/** The wave moved in time so its reference harmonic is at phase 0: the fundamental if it's at least 5% of the
loudest harmonic, otherwise the loudest (then the shift is only defined up to 1/k of a cycle). Unit energy. */
void alignedWave(const Wave &w, float *out) {
	int ref = 1;
	double top = 0.0;
	for (int k = 1; k <= H; k++)
		if (w.amp[k] > top) {
			top = w.amp[k];
			ref = k;
		}
	if (w.amp[1] >= 0.05 * top)
		ref = 1;
	double shift = top > 0.0 ? -w.ph[ref] / ref : 0.0;
	// Inverse FFT of the shifted spectrum (conjugate-symmetric, so the result is real): y[n] = sum a_k cos(...)
	double re[WAVE], im[WAVE];
	for (int i = 0; i < WAVE; i++)
		re[i] = im[i] = 0.0;
	for (int k = 1; k <= H; k++) {
		double ph = w.ph[k] + k * shift;
		re[k] = 0.5 * w.amp[k] * cos(ph);
		im[k] = 0.5 * w.amp[k] * sin(ph);
		re[WAVE - k] = re[k];
		im[WAVE - k] = -im[k];
	}
	// inverse transform = conjugate, forward transform, conjugate
	for (int i = 0; i < WAVE; i++)
		im[i] = -im[i];
	fft256(re, im);
	double e = 0.0;
	for (int n = 0; n < WAVE; n++)
		e += re[n] * re[n];
	double g = e > 0.0 ? 1.0 / sqrt(e) : 0.0;
	for (int n = 0; n < WAVE; n++)
		out[n] = (float)(re[n] * g);
}

} // namespace

Features analyse(const std::vector<float> &table) {
	Features f;
	f.samples = table.size();
	f.waves = (int)(table.size() / WAVE);
	for (float v : table)
		if (!std::isfinite(v))
			f.finite = false;
	f.pcm = canonicalPcm(table);
	f.hash = pcmHash(f.pcm);
	if (!f.finite || f.waves == 0 || table.size() % WAVE)
		return f;
	const int W = f.waves;
	std::vector<Wave> waves(W);
	double sum2 = 0.0, worstDc = 0.0;
	f.meanSpectrum.assign(H + 1, 0.0);
	f.aboveLimit.assign(H + 1, 0.0);
	std::vector<double> rmsDb(W);
	for (int w = 0; w < W; w++) {
		const float *y = &table[(size_t)w * WAVE];
		double peak = 0.0, mean = 0.0, s2 = 0.0;
		for (int i = 0; i < WAVE; i++) {
			peak = fmax(peak, fabs(y[i]));
			mean += y[i];
			s2 += (double)y[i] * y[i];
			f.clipped += fabs(y[i]) > 1.0;
		}
		mean /= WAVE;
		f.peak = fmax(f.peak, peak);
		sum2 += s2;
		worstDc = fmax(worstDc, fabs(mean));
		f.silentWaves += peak < 1e-4;
		rmsDb[w] = 10.0 * log10(s2 / WAVE + 1e-30);
		waves[w] = analyseWave(y);
		double p[H + 1];
		distribution(waves[w], p);
		double cum = 0.0;
		for (int k = H; k >= 1; k--) {
			f.aboveLimit[k - 1] = fmax(f.aboveLimit[k - 1], cum + p[k]);
			cum += p[k];
		}
		// aboveLimit[L] = share above harmonic L; fill index H (nothing above)
		for (int k = 1; k <= H; k++)
			f.meanSpectrum[k] += p[k] / W;
		double share = p[1];
		f.fundShareMin = w == 0 ? share : fmin(f.fundShareMin, share);
		f.fundShareMean += share / W;
	}
	// aboveLimit was filled as "share at and above k+1" into index k: that is the share above k. Index H is 0.
	f.aboveLimit[H] = 0.0;
	f.rms = sqrt(sum2 / table.size());
	f.crestDb = f.rms > 0.0 ? 20.0 * log10(f.peak / f.rms) : 0.0;
	f.dcDbfs = 20.0 * log10(worstDc + 1e-20);

	double lo = 1e9, hi = -1e9;
	for (int w = 0; w < W; w++) {
		lo = fmin(lo, rmsDb[w]);
		hi = fmax(hi, rmsDb[w]);
	}
	f.rmsRangeDb = hi - lo;
	f.rmsPath = rmsDb;
	for (int w = 1; w < W; w++) {
		f.rmsStepMaxDb = fmax(f.rmsStepMaxDb, fabs(rmsDb[w] - rmsDb[w - 1]));
		double d = shape(waves[w - 1], waves[w]);
		f.continuityMax = fmax(f.continuityMax, d);
		f.continuityMean += d / (W - 1);
		double top = 0.0, prevTop = 0.0;
		for (int k = 1; k <= H; k++) {
			top = fmax(top, waves[w].amp[k]);
			prevTop = fmax(prevTop, waves[w - 1].amp[k]);
		}
		if (waves[w].amp[1] > 1e-3 * top && waves[w - 1].amp[1] > 1e-3 * prevTop)
			f.fundPhaseStepMax = fmax(f.fundPhaseStepMax, fabs(wrap(waves[w].ph[1] - waves[w - 1].ph[1])));
		double pa[H + 1], pb[H + 1];
		distribution(waves[w - 1], pa);
		distribution(waves[w], pb);
		double flux = 0.0;
		for (int k = 1; k <= H; k++)
			flux += fabs(pb[k] - pa[k]);
		f.evolution += flux / (W - 1);
	}
	f.loopDistance = W > 1 ? shape(waves[W - 1], waves[0]) : 0.0;

	double cum = 0.0, odd = 0.0, even = 0.0;
	for (int k = 1; k <= H; k++) {
		f.centroid += k * f.meanSpectrum[k];
		(k % 2 ? odd : even) += f.meanSpectrum[k];
	}
	for (int k = 1; k <= H; k++) {
		f.spread += (k - f.centroid) * (k - f.centroid) * f.meanSpectrum[k];
		cum += f.meanSpectrum[k];
		if (f.rolloff == 0.0 && cum >= 0.85)
			f.rolloff = k;
	}
	f.spread = sqrt(f.spread);
	f.oddEvenDb = 10.0 * log10((odd + 1e-12) / (even + 1e-12));
	for (int w = 0; w < W; w++) {
		double c = 0.0, p[H + 1];
		distribution(waves[w], p);
		for (int k = 1; k <= H; k++)
			c += k * p[k];
		f.centroidPath.push_back(c);
	}
	int frames[3] = {0, W / 2, W - 1};
	f.aligned.assign(3 * WAVE, 0.f);
	for (int i = 0; i < 3; i++) {
		const Wave &w = waves[frames[i]];
		alignedWave(w, &f.aligned[i * WAVE]);
		double top = 0.0;
		for (int k = 1; k <= H; k++)
			top = fmax(top, w.amp[k]);
		for (int k = 2; k <= 16; k++) {
			bool meaningful = w.amp[1] >= 0.05 * top && w.amp[k] >= 0.01 * top;
			f.relPhase.push_back(meaningful ? wrap(w.ph[k] - k * w.ph[1]) : NAN);
		}
	}
	return f;
}

std::vector<Finding> check(const Features &f, const Requirements &r) {
	std::vector<Finding> out;
	// soft: a failure that becomes a warning (vintage or source content)
	auto add = [&](bool soft, const char *c, const std::string &m) {
		out.push_back(Finding{soft ? Finding::WARN : Finding::FAIL, c, m});
	};
	auto fail = [&](const char *c, const std::string &m) { add(false, c, m); };
	char text[200];
	if (!f.finite) {
		fail("finite", "The table has samples that aren't numbers");
		return out;
	}
	if (f.samples % WAVE || f.waves != r.waves) {
		snprintf(text, sizeof(text), "%zu samples: expected %d waves of %d", f.samples, r.waves, WAVE);
		fail("structure", text);
		return out;
	}
	if (f.clipped) {
		snprintf(text, sizeof(text), "%d samples beyond full scale would clip on export", f.clipped);
		add(r.fromSource, "clipping", text);
	}
	if (f.silentWaves && !r.allowSilentWaves) {
		snprintf(text, sizeof(text), "%d silent wave%s", f.silentWaves, f.silentWaves == 1 ? "" : "s");
		add(r.fromSource, "silence", text);
	}
	if (f.dcDbfs > r.dcMaxDbfs) {
		snprintf(text, sizeof(text), "DC offset %.1f dBFS (limit %.0f)", f.dcDbfs, r.dcMaxDbfs);
		add(r.vintage || r.fromSource, "dc", text);
	}
	if (r.bandwidth < H) {
		double above = f.aboveLimit[r.bandwidth];
		double db = 10.0 * log10(above + 1e-30);
		if (db > r.bandwidthToleranceDb) {
			snprintf(text, sizeof(text), "%.1f dB of a wave's energy above harmonic %d (tolerance %.0f dB)", db,
				r.bandwidth, r.bandwidthToleranceDb);
			add(r.vintage || r.fromSource, "bandwidth", text);
		}
	}
	if (r.fundShareMin > 0.0 && f.fundShareMin < r.fundShareMin - 1e-3) {
		snprintf(text, sizeof(text), "fundamental share %.3f below the floor %.3f", f.fundShareMin, r.fundShareMin);
		fail("fundamental", text);
	}
	if (r.fundPhaseStability && f.fundPhaseStepMax > r.fundPhaseStepMax) {
		snprintf(text, sizeof(text), "fundamental phase moves %.2f rad between neighbouring waves (limit %.2f)",
			f.fundPhaseStepMax, r.fundPhaseStepMax);
		fail("fundamental phase", text);
	}
	if (f.rmsStepMaxDb > r.rmsStepMaxDb) {
		snprintf(text, sizeof(text), "level steps %.1f dB between neighbouring waves (limit %.0f)", f.rmsStepMaxDb,
			r.rmsStepMaxDb);
		add(r.fromSource, "rms", text);
	}
	if (f.continuityMax > r.continuityMax) {
		snprintf(text, sizeof(text), "neighbouring waves differ by %.2f in shape (limit %.2f)", f.continuityMax,
			r.continuityMax);
		add(r.fromSource, "continuity", text);
	}
	return out;
}

bool failed(const std::vector<Finding> &findings) {
	for (const Finding &f : findings)
		if (f.severity == Finding::FAIL)
			return true;
	return false;
}

static std::vector<double> resample(const std::vector<double> &x, int n) {
	std::vector<double> y(n);
	for (int i = 0; i < n; i++) {
		double pos = x.size() > 1 ? (double)i * (x.size() - 1) / (n - 1) : 0.0;
		int a = (int)floor(pos), b = std::min(a + 1, (int)x.size() - 1);
		y[i] = x[a] + (x[b] - x[a]) * (pos - a);
	}
	return y;
}

Similarity compare(const Features &a, const Features &b) {
	Similarity s;
	s.exact = a.hash == b.hash && a.pcm == b.pcm;
	if (a.meanSpectrum.empty() || b.meanSpectrum.empty())
		return s;
	for (int k = 1; k <= H; k++)
		s.spectral += fabs(a.meanSpectrum[k] - b.meanSpectrum[k]);
	s.centroid = fabs(a.centroid - b.centroid);
	s.spread = fabs(a.spread - b.spread);
	s.rolloff = fabs(a.rolloff - b.rolloff);
	s.oddEvenDb = fabs(a.oddEvenDb - b.oddEvenDb);
	s.fundShare = fabs(a.fundShareMean - b.fundShareMean);
	double corr = 0.0;
	for (int i = 0; i < 3; i++) {
		double d = 0.0;
		for (int n = 0; n < WAVE; n++)
			d += (double)a.aligned[i * WAVE + n] * b.aligned[i * WAVE + n];
		corr += d / 3.0;
	}
	s.correlation = corr;
	int count = 0;
	for (size_t i = 0; i < a.relPhase.size() && i < b.relPhase.size(); i++) {
		if (a.relPhase[i] == a.relPhase[i] && b.relPhase[i] == b.relPhase[i]) {
			s.relPhase += fabs(wrap(a.relPhase[i] - b.relPhase[i]));
			count++;
		}
	}
	s.relPhase = count ? s.relPhase / count : 0.0;
	s.evolution = fabs(a.evolution - b.evolution);
	std::vector<double> ca = resample(a.centroidPath, 32), cb = resample(b.centroidPath, 32);
	std::vector<double> ra = resample(a.rmsPath, 32), rb = resample(b.rmsPath, 32);
	double dc = 0.0, dr = 0.0;
	for (int i = 0; i < 32; i++) {
		dc += fabs((ca[i] - a.centroid) - (cb[i] - b.centroid)) / 32.0; // the path's shape, not its offset
		dr += fabs((ra[i] - ra[0]) - (rb[i] - rb[0])) / 32.0;
	}
	s.trajectory = dc / 10.0 + dr / 6.0;
	// Combined distance: each term scaled to about 1 for clearly different tables, weighted towards the spectrum and the
	// phase-aligned shape (what is heard first), then the motion. Provisional weights.
	auto clip = [](double x) { return x > 1.0 ? 1.0 : x; };
	s.score = 0.35 * clip(s.spectral / 0.5) + 0.25 * clip((1.0 - s.correlation) / 0.2) + 0.1 * clip(s.centroid / 8.0) +
		0.1 * clip(s.oddEvenDb / 6.0) + 0.1 * clip(s.evolution / 0.1) + 0.1 * clip(s.trajectory / 1.0);
	return s;
}

bool nearDuplicate(const Similarity &s, const DiversitySettings &d) {
	return s.exact || (s.score < d.nearScore && s.correlation > d.nearCorrelation);
}

} // namespace qa
