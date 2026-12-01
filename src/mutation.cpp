#include "mutation.hpp"
#include "seeds.hpp"
#include "wtprocess.hpp"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace evo {

namespace {

const int N = 256;     // samples per wave
const int H = 127;     // harmonics the mutation works on
const int OVER = 2048; // oversampled frame for the nonlinear operation

// ---------------------------------------------------------------------------------------------------------------------
// Random numbers: SplitMix64, integer only, so the draws are the same on every platform. Each operation has its own
// stream (seeds::absorb of the seed and the operation's tag), so turning one operation up or down never changes what
// another one draws.

struct Rng {
	uint64_t state;
	explicit Rng(uint64_t s) : state(s) {}
	uint64_t next() { return seeds::mix(state += 0x9E3779B97F4A7C15ULL); }
	/** 0..1, 53 bits */
	double uniform() { return (double)(next() >> 11) * (1.0 / 9007199254740992.0); }
	double signedUniform() { return 2.0 * uniform() - 1.0; }
};

enum Op : uint64_t {
	OP_AMPLITUDE = 1, OP_PHASE, OP_ENVELOPE, OP_TILT, OP_ADD_REMOVE, OP_FORMANT, OP_NONLINEAR, OP_HYBRID
};

Rng stream(uint64_t seed, Op op) {
	return Rng(seeds::derive(seed, seeds::MUTATION, 2, -1, -1, -1, (int)op));
}

/** A smooth random curve over the table, -1..1: one value for the whole table, and `knots` random values spread over it
that `movement` (0..1) blends in. Cosine interpolation between knots, so it's smooth (continuous slope at the knots
too: zero). The draws don't depend on movement. */
struct Curve {
	static const int KNOTS = 4;
	double base, knot[KNOTS];
	explicit Curve(Rng &r) {
		base = r.signedUniform();
		for (double &k : knot)
			k = r.signedUniform();
	}
	double at(double u, double movement) const {
		double x = u * (KNOTS - 1);
		int i = (int)floor(x);
		if (i >= KNOTS - 1)
			i = KNOTS - 2;
		if (i < 0)
			i = 0;
		double f = x - i, s = 0.5 - 0.5 * cos(M_PI * f);
		double moving = knot[i] * (1.0 - s) + knot[i + 1] * s;
		return base * (1.0 - movement) + moving * movement;
	}
};

double smoothstep(double x) {
	x = x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
	return x * x * (3.0 - 2.0 * x);
}

// ---------------------------------------------------------------------------------------------------------------------
// Harmonics in double precision: amp[k] cos(k theta + ph[k]), k = 1..H, as in the generator. Plain DFTs with fixed
// twiddle tables (the same tables on every platform).

struct Spectrum {
	double amp[H + 1], ph[H + 1];
	Spectrum() {
		memset(amp, 0, sizeof(amp));
		memset(ph, 0, sizeof(ph));
	}
};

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
	static const Twiddles wave(N), over(OVER);
	return len == N ? wave : over;
}

/** In-place radix-2 complex FFT, double precision, fixed twiddle table (as the generator's fftPrecise). Forward uses
e^(-i...), inverse e^(+i...), no scaling. */
void fft(std::vector<double> &re, std::vector<double> &im, bool inverse) {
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

template <class T>
void analyse(const T *y, int len, Spectrum *s) {
	std::vector<double> re(y, y + len), im(len, 0.0);
	fft(re, im, false);
	for (int k = 1; k <= H; k++) {
		s->amp[k] = 2.0 * sqrt(re[k] * re[k] + im[k] * im[k]) / len;
		s->ph[k] = atan2(im[k], re[k]);
	}
}

void synthesise(const Spectrum &s, int len, double *y) {
	std::vector<double> re(len, 0.0), im(len, 0.0);
	for (int k = 1; k <= H; k++) {
		double cr = 0.5 * s.amp[k] * cos(s.ph[k]), ci = 0.5 * s.amp[k] * sin(s.ph[k]);
		re[k] = cr;
		im[k] = ci;
		re[len - k] = cr;
		im[len - k] = -ci;
	}
	fft(re, im, true);
	for (int n = 0; n < len; n++)
		y[n] = re[n];
}

double loudest(const Spectrum &s) {
	double m = 0.0;
	for (int k = 1; k <= H; k++)
		m = fmax(m, s.amp[k]);
	return m;
}

double energy(const Spectrum &s) {
	double e = 0.0;
	for (int k = 1; k <= H; k++)
		e += s.amp[k] * s.amp[k];
	return e;
}

/** The version 2 spectral morph between two spectra, harmonic by harmonic (t = 0: a, 1: b) */
Spectrum morph(const Spectrum &a, const Spectrum &b, double t) {
	Spectrum o;
	double ma = loudest(a), mb = loudest(b);
	for (int k = 1; k <= H; k++)
		wt::interpolateHarmonic(a.amp[k], a.ph[k], ma, b.amp[k], b.ph[k], mb, t, &o.amp[k], &o.ph[k]);
	return o;
}

double peakOf(const float *w) {
	double p = 0.0;
	for (int i = 0; i < N; i++)
		p = fmax(p, fabs(w[i]));
	return p;
}

// ---------------------------------------------------------------------------------------------------------------------
// The operations' random choices, drawn once per table

struct Draws {
	std::vector<Curve> amplitude, phase; // one per harmonic
	std::vector<Curve> envelope;         // four cosine terms
	Curve *tilt = nullptr;
	struct Change {
		bool remove, add;
		double at, level, phase; // where across the table it happens (with movement), level of an added harmonic
	};
	std::vector<Change> change;          // per harmonic
	struct Peak {
		double centre;                   // log2 harmonic number
		Curve *drift;
	};
	std::vector<Peak> formants;
	Curve *drive = nullptr;
	std::vector<Curve> keep;             // owns the curves pointed to above

	Draws(uint64_t seed) {
		Rng ra = stream(seed, OP_AMPLITUDE), rp = stream(seed, OP_PHASE), re = stream(seed, OP_ENVELOPE),
			rt = stream(seed, OP_TILT), rc = stream(seed, OP_ADD_REMOVE), rf = stream(seed, OP_FORMANT),
			rn = stream(seed, OP_NONLINEAR);
		for (int k = 0; k <= H; k++) {
			amplitude.push_back(Curve(ra));
			phase.push_back(Curve(rp));
		}
		for (int j = 0; j < 4; j++)
			envelope.push_back(Curve(re));
		keep.reserve(8);
		keep.push_back(Curve(rt));
		for (int j = 0; j < 3; j++)
			keep.push_back(Curve(rf));
		keep.push_back(Curve(rn));
		tilt = &keep[0];
		for (int j = 0; j < 3; j++)
			formants.push_back(Peak{1.0 + rf.uniform() * 5.0, &keep[1 + j]}); // harmonics 2 to 64
		drive = &keep[4];
		for (int k = 0; k <= H; k++) {
			double r = rc.uniform();
			Change c;
			c.remove = r < 0.3;
			c.add = r >= 0.7;
			c.at = rc.uniform();
			c.level = 0.3 + 0.7 * rc.uniform();
			c.phase = M_PI * rc.signedUniform();
			change.push_back(c);
		}
	}
};

/** How far a harmonic change has happened at u: all of it with no movement; with movement, a fade centred on its own
point across the table */
double changeAmount(double u, double at, double movement) {
	if (movement <= 0.0)
		return 1.0;
	double width = 0.25;
	double sharp = smoothstep((u - at * movement) / width + 0.5);
	return (1.0 - movement) + movement * sharp;
}

/** Applies the operations to one wave's spectrum */
Spectrum mutateSpectrum(const Spectrum &base, double u, const Mutation &m, const Draws &d, const Spectrum *recipe) {
	Spectrum s = base;
	double mv = m.movement < 0.f ? 0.0 : (m.movement > 1.f ? 1.0 : m.movement);
	double top = loudest(base);
	for (int k = 1; k <= H; k++) {
		double lk = log2((double)k), db = 0.0;
		db += m.tilt * 6.0 * d.tilt->at(u, mv) * lk;
		double env = 0.0;
		for (int j = 0; j < 4; j++)
			env += d.envelope[j].at(u, mv) * cos(M_PI * (j + 1) * lk / 7.0);
		db += m.envelope * 12.0 * env * 0.5;
		for (const Draws::Peak &p : d.formants) {
			double centre = p.centre + mv * 1.5 * p.drift->at(u, 1.0);
			double x = (lk - centre) / 0.25;
			db += m.formant * 18.0 * exp(-x * x);
		}
		db += m.amplitude * 12.0 * d.amplitude[k].at(u, mv);
		s.amp[k] *= pow(10.0, db / 20.0);
		s.ph[k] += m.phase * M_PI * d.phase[k].at(u, mv) * (k > 1);
	}
	// Harmonics fading out, and silent ones fading in (at a level taken from their neighbours)
	if (m.addRemove > 0.f) {
		Spectrum before = s;
		for (int k = 2; k <= H; k++) {
			const Draws::Change &c = d.change[k];
			double amount = changeAmount(u, c.at, mv) * m.addRemove;
			bool silent = base.amp[k] < 1e-4 * top;
			if (c.remove && !silent)
				s.amp[k] = before.amp[k] * (1.0 - amount);
			else if (c.add && silent) {
				double nb = 0.5 * (before.amp[k - 1] + (k < H ? before.amp[k + 1] : before.amp[k - 1]));
				if (nb < 1e-4 * top)
					nb = top / k; // nothing either side: a 1/k level
				// Added as a phasor on top of what's there, so the faint original fades rather than jumps
				double re = s.amp[k] * cos(s.ph[k]) + amount * c.level * nb * cos(c.phase);
				double im = s.amp[k] * sin(s.ph[k]) + amount * c.level * nb * sin(c.phase);
				s.amp[k] = sqrt(re * re + im * im);
				s.ph[k] = atan2(im, re);
			}
		}
	}
	// Hybrid: towards the recipe's wave along the version 2 morph (recipe levels matched to this wave's energy first)
	if (recipe && m.hybrid > 0.f) {
		double t = m.hybrid * ((1.0 - mv) + mv * u);
		Spectrum r = *recipe;
		double er = energy(r), es = energy(s);
		if (er > 0.0) {
			double g = sqrt(es / er);
			for (int k = 1; k <= H; k++)
				r.amp[k] *= g;
		}
		s = morph(s, r, t);
	}
	// Nonlinear: oversampled sine fold, faded in from nothing over the first 0.15 of strength
	if (m.nonlinear > 0.f) {
		std::vector<double> y(OVER);
		synthesise(s, OVER, y.data());
		double peak = 0.0;
		for (double v : y)
			peak = fmax(peak, fabs(v));
		if (peak > 0.0) {
			double drive = 1.0 + 3.0 * m.nonlinear * (0.5 + 0.5 * d.drive->at(u, mv));
			double w = smoothstep(m.nonlinear / 0.15);
			for (double &v : y)
				v = (1.0 - w) * v + w * sin(v / peak * drive * M_PI * 0.5) * peak;
			analyse(y.data(), OVER, &s);
		}
	}
	return s;
}

} // namespace

Mutation subtle() {
	Mutation m;
	m.amplitude = 0.15f;
	m.phase = 0.05f;
	m.envelope = 0.15f;
	m.tilt = 0.1f;
	m.formant = 0.f;
	m.movement = 0.3f;
	m.preservation = 0.6f;
	return m;
}

Mutation moderate() {
	Mutation m;
	m.amplitude = 0.35f;
	m.phase = 0.2f;
	m.envelope = 0.4f;
	m.tilt = 0.3f;
	m.addRemove = 0.2f;
	m.formant = 0.3f;
	m.nonlinear = 0.15f;
	m.movement = 0.5f;
	m.preservation = 0.3f;
	return m;
}

Mutation aggressive() {
	Mutation m;
	m.amplitude = 0.7f;
	m.phase = 0.6f;
	m.envelope = 0.8f;
	m.tilt = 0.6f;
	m.addRemove = 0.6f;
	m.formant = 0.7f;
	m.nonlinear = 0.6f;
	m.movement = 0.8f;
	m.preservation = 0.f;
	return m;
}

void placement(int S, int W, std::vector<int> *used, std::vector<int> *positions) {
	used->clear();
	positions->clear();
	if (S <= 0 || W <= 0)
		return;
	if (S == 1 || W == 1) {
		used->push_back(0);
		positions->push_back(0);
		return;
	}
	int count = S <= W ? S : W;
	for (int i = 0; i < count; i++) {
		used->push_back(S <= W ? i : (int)lround((double)i * (S - 1) / (W - 1)));
		positions->push_back(S <= W ? (int)lround((double)i * (W - 1) / (S - 1)) : i);
	}
}

/** The source waves that must come out exactly */
static std::vector<int> protectedSourceWaves(const snap::Snapshot &source, const Mutation &m) {
	std::vector<int> p = m.protectedWaves;
	if (m.protectKeyframes)
		p.insert(p.end(), source.keyframes.begin(), source.keyframes.end());
	std::sort(p.begin(), p.end());
	p.erase(std::unique(p.begin(), p.end()), p.end());
	return p;
}

std::vector<std::string> conflicts(const snap::Snapshot &source, const Mutation &m) {
	std::vector<std::string> c;
	int S = source.count();
	if (m.waves < 1 || m.waves > 64)
		c.push_back("The table must have 1 to 64 waves");
	if (m.preservation < 0.f || m.preservation > 1.f)
		c.push_back("Preservation must be between 0 and 1");
	if (m.bandwidth < 1 || m.bandwidth > H)
		c.push_back("Bandwidth must be 1 to 127 harmonics");
	if (m.fundamentalFloor < 0.f || m.fundamentalFloor > 0.9f)
		c.push_back("The fundamental floor must be between 0 and 0.9");
	std::vector<int> used, positions;
	placement(S, m.waves, &used, &positions);
	std::vector<int> prot = protectedSourceWaves(source, m);
	for (int p : prot) {
		if (p < 0 || p >= S)
			c.push_back("Protected wave " + std::to_string(p + 1) + " isn't in the source");
		else if (S > 1 && std::find(used.begin(), used.end(), p) == used.end())
			c.push_back("Protected wave " + std::to_string(p + 1) + " doesn't fit: the source has more waves than the "
				"table (" + std::to_string(S) + " into " + std::to_string(m.waves) + "). Use more waves or protect fewer.");
	}
	if (m.protectKeyframes && source.keyframes.empty())
		c.push_back("Protect keyframes is on, but the source has no keyframes marked");
	for (int k : m.protectedHarmonics) {
		if (k < 1 || k > H)
			c.push_back("Protected harmonic " + std::to_string(k) + " is outside 1-127");
		else if (k > m.bandwidth)
			c.push_back("Harmonic " + std::to_string(k) + " is protected but above the bandwidth (" +
				std::to_string(m.bandwidth) + "). Raise the bandwidth or unprotect it.");
	}
	bool exactWaves = !prot.empty() || m.preservation >= 1.f;
	if (m.fundamentalFloor > 0.f) {
		bool fundamentalKept = m.protectFundamental ||
			std::find(m.protectedHarmonics.begin(), m.protectedHarmonics.end(), 1) != m.protectedHarmonics.end();
		if (fundamentalKept)
			c.push_back("A fundamental floor would change the protected fundamental. Turn one of them off.");
		if (exactWaves)
			c.push_back("A fundamental floor can't change waves that are kept exactly (protected waves or 100% "
				"preservation). Turn the floor off or the protection down.");
	}
	if (m.gain == Mutation::NORMALISED && exactWaves)
		c.push_back("Normalising would change waves that are kept exactly. Keep the source's level, or unprotect them.");
	// Preserved source content above the bandwidth: the limit can't hold without changing what's preserved
	if (m.bandwidth < H && m.preservation > 0.f && S > 0) {
		double worst = 0.0;
		for (int w = 0; w < S; w++) {
			Spectrum s;
			analyse(source.wave(w), N, &s);
			double all = energy(s), above = 0.0;
			for (int k = m.bandwidth + 1; k <= H; k++)
				above += s.amp[k] * s.amp[k];
			if (all > 0.0)
				worst = fmax(worst, above / all);
		}
		if (worst > 1e-6)
			c.push_back("The source has harmonics above the bandwidth (" + std::to_string(m.bandwidth) +
				") that preservation keeps. Set preservation to 0 or raise the bandwidth.");
	}
	return c;
}

bool mutate(const snap::Snapshot &source, const Mutation &m, Result *out, std::vector<std::string> *problems) {
	std::vector<std::string> bad;
	for (const snap::Issue &i : snap::validate(source))
		if (i.severity == snap::Issue::ERROR)
			bad.push_back(i.message);
	if (bad.empty())
		bad = conflicts(source, m);
	if (!bad.empty()) {
		if (problems)
			problems->insert(problems->end(), bad.begin(), bad.end());
		return false;
	}
	const int S = source.count(), W = m.waves;
	Result r;
	std::vector<int> used;
	placement(S, W, &used, &r.sourcePositions);
	if (S > W)
		r.notices.push_back("The source has " + std::to_string(S) + " waves and the table " + std::to_string(W) +
			": an even spread of " + std::to_string(W) + " source waves is used");

	// 1. Baseline
	std::vector<float> base((size_t)W * N);
	if (S == 1) {
		for (int w = 0; w < W; w++)
			memcpy(&base[(size_t)w * N], source.wave(0), sizeof(float) * N);
		r.sourcePositions.clear();
		for (int w = 0; w < W; w++)
			r.sourcePositions.push_back(w);
	}
	else {
		for (size_t i = 0; i < used.size(); i++)
			memcpy(&base[(size_t)r.sourcePositions[i] * N], source.wave(used[i]), sizeof(float) * N);
		wt::morphKeyframes(base.data(), W, r.sourcePositions, wt::SPECTRAL, wt::LINEAR, wt::PHASE_POSITIVE_TIE);
	}

	// Protection weight per wave: 1 at a protected wave, falling to 0 over a few waves either side
	std::vector<double> guard(W, 0.0);
	std::vector<int> prot = protectedSourceWaves(source, m);
	int radius = std::max(2, W / 8);
	for (int p : prot) {
		std::vector<int> at;
		if (S == 1)
			for (int w = 0; w < W; w++)
				at.push_back(w);
		else
			for (size_t i = 0; i < used.size(); i++)
				if (used[i] == p)
					at.push_back(r.sourcePositions[i]);
		for (int q : at)
			for (int w = 0; w < W; w++) {
				double dist = fabs((double)(w - q)) / radius;
				if (dist < 1.0)
					guard[w] = fmax(guard[w], 0.5 + 0.5 * cos(M_PI * dist));
			}
	}

	// Recipe for hybrid synthesis: a version 2 table from its own seed stream
	std::vector<float> recipe;
	if (m.hybrid > 0.f) {
		gen::Params p = gen::defaults(m.hybridType);
		p.version = 2;
		p.waves = W < 16 ? 16 : W; // the generator's table sizes; resampled to W below by position
		p.setSeed64(seeds::derive(m.seed, seeds::MUTATION, 2, -1, -1, -1, (int)OP_HYBRID));
		recipe = gen::generate(p);
	}

	Draws d(m.seed);
	std::vector<bool> keep(H + 1, false);
	keep[1] = m.protectFundamental;
	for (int k : m.protectedHarmonics)
		keep[k] = true;

	r.table.assign((size_t)W * N, 0.f);
	r.exact.assign(W, false);
	for (int w = 0; w < W; w++) {
		const float *b = &base[(size_t)w * N];
		float *o = &r.table[(size_t)w * N];
		double pw = m.preservation + (1.0 - m.preservation) * guard[w];
		if (pw >= 1.0) {
			memcpy(o, b, sizeof(float) * N);
			r.exact[w] = true;
			continue;
		}
		double u = W > 1 ? (double)w / (W - 1) : 0.0;
		Spectrum sb;
		analyse(b, N, &sb);
		// What the harmonics 1..127 don't carry: DC, harmonic 128, rounding
		double synth[N], residual[N];
		synthesise(sb, N, synth);
		for (int i = 0; i < N; i++)
			residual[i] = b[i] - synth[i];

		Spectrum rs, *recipeSpectrum = nullptr;
		if (!recipe.empty()) {
			int RW = (int)(recipe.size() / N);
			int rw = W > 1 ? (int)lround(u * (RW - 1)) : 0;
			analyse(&recipe[(size_t)rw * N], N, &rs);
			recipeSpectrum = &rs;
		}
		Spectrum mut = mutateSpectrum(sb, u, m, d, recipeSpectrum);
		for (int k = 1; k <= H; k++) {
			if (keep[k]) {
				mut.amp[k] = sb.amp[k];
				mut.ph[k] = sb.ph[k];
			}
			else
				mut.amp[k] *= gen::bandwidthGain(k, m.bandwidth);
		}
		Spectrum o2 = morph(mut, sb, pw);
		// Protected harmonics exactly as the baseline (the morph of two equal values could round)
		double kept = 0.0, free = 0.0;
		for (int k = 1; k <= H; k++) {
			if (keep[k]) {
				o2.amp[k] = sb.amp[k];
				o2.ph[k] = sb.ph[k];
				kept += o2.amp[k] * o2.amp[k];
			}
			else
				free += o2.amp[k] * o2.amp[k];
		}
		// Source gain: the wave's harmonic energy back to the baseline's, by scaling only the unprotected harmonics
		if ((m.gain == Mutation::SOURCE_RMS || m.gain == Mutation::SOURCE_LEVEL) && free > 0.0) {
			double room = energy(sb) - kept;
			double g = room > 0.0 ? sqrt(room / free) : 0.0;
			for (int k = 1; k <= H; k++)
				if (!keep[k])
					o2.amp[k] *= g;
		}
		double y[N];
		synthesise(o2, N, y);
		for (int i = 0; i < N; i++)
			o[i] = (float)(y[i] + pw * residual[i]);
	}

	// Fundamental floor (only reachable with the fundamental unprotected and no exact waves: see conflicts())
	if (m.fundamentalFloor > 0.f) {
		double f = m.fundamentalFloor;
		for (int w = 0; w < W; w++) {
			float *o = &r.table[(size_t)w * N];
			Spectrum s;
			analyse(o, N, &s);
			double rest = energy(s) - s.amp[1] * s.amp[1], need = sqrt(f * rest / (1.0 - f));
			if (need <= s.amp[1] || rest <= 0.0)
				continue;
			double c = wt::harmonicReliability(s.amp[1] / loudest(s)), target = -M_PI / 2;
			double re = c * cos(s.ph[1]) + (1.0 - c) * cos(target), im = c * sin(s.ph[1]) + (1.0 - c) * sin(target);
			double len = sqrt(re * re + im * im);
			if (len < 1e-12) {
				re = 0.0;
				im = -1.0;
				len = 1.0;
			}
			double nr = need * re / len - s.amp[1] * cos(s.ph[1]), ni = need * im / len - s.amp[1] * sin(s.ph[1]);
			double amp = sqrt(nr * nr + ni * ni), ph = atan2(ni, nr);
			for (int n = 0; n < N; n++)
				o[n] += (float)(amp * cos(2.0 * M_PI * n / N + ph));
		}
	}

	// Level. SOURCE_RMS and SOURCE_LEVEL kept each wave's harmonic energy above. SOURCE_RMS only reports waves that pass
	// full scale; SOURCE_LEVEL brings the table under the source's peak with one gain; SOURCE_PEAK and NORMALISED scale
	// each changed wave.
	double sourcePeak = 0.0, loudestOut = 0.0;
	for (int w = 0; w < W; w++) {
		sourcePeak = fmax(sourcePeak, peakOf(&base[(size_t)w * N]));
		if (!r.exact[w])
			loudestOut = fmax(loudestOut, peakOf(&r.table[(size_t)w * N]));
	}
	if (m.gain == Mutation::SOURCE_LEVEL && loudestOut > sourcePeak && loudestOut > 0.0) {
		double g = sourcePeak / loudestOut;
		for (int w = 0; w < W; w++) {
			if (r.exact[w])
				continue;
			double gw = 1.0 + (g - 1.0) * (1.0 - guard[w]);
			float *o = &r.table[(size_t)w * N];
			for (int i = 0; i < N; i++)
				o[i] = (float)(o[i] * gw);
		}
		char text[200];
		snprintf(text, sizeof(text), "Levels lowered by %.1f dB to stay within the source's peak; protected harmonics "
			"are that much lower than the source's (on every changed wave alike)", -20.0 * log10(g));
		r.notices.push_back(text);
	}
	int over = 0;
	for (int w = 0; w < W; w++) {
		if (r.exact[w])
			continue;
		float *o = &r.table[(size_t)w * N];
		double now = peakOf(o);
		if (m.gain == Mutation::SOURCE_RMS) {
			over += now > 1.0;
			continue;
		}
		if (m.gain == Mutation::SOURCE_LEVEL || now <= 1e-12)
			continue;
		double want = m.gain == Mutation::SOURCE_PEAK ? peakOf(&base[(size_t)w * N]) : gen::PEAK;
		double g = want / now;
		for (int i = 0; i < N; i++)
			o[i] = (float)(o[i] * g);
	}
	if (over)
		r.notices.push_back(std::to_string(over) + (over == 1 ? " wave peaks" : " waves peak") +
			" beyond full scale and will clip when exported. Lower the mutation, or use Source level.");
	*out = r;
	return true;
}

} // namespace evo
