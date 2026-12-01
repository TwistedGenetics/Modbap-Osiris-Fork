// Hard sync validation (Milestone 2, item 6).
//
//   sync_reference
//
// 1. The closed-form coefficients (gen::syncCoefficients) against a numerical reference: the slave sampled 2^20 times
//    per cycle at sample midpoints, harmonics 1..127 by direct summation. Sampling error at that rate is far below
//    anything a 16-bit table can hold.
// 2. Version 1's method (the slave sampled 2048 times, then harmonics 1..127) against the closed form: what aliasing
//    costs. Everything above harmonic 1024 of the 2048-point frame folds back onto harmonics; the slave's jumps put
//    energy at every harmonic, falling as 1/k, so some always lands on 1..127.
// 3. Grit: the fold applied in a 2048-point frame to the slave rebuilt from its first L harmonics (version 2), against
//    the same fold done at 2^18 points (reference): how much the fold itself aliases at L = 127, 255, 511, 1023, and
//    how far each is from folding the ideal (unlimited) slave.
// Errors are harmonic amplitude errors in dB relative to full scale, worst harmonic in 1..127, worst over the cases.
// 4. The square in the fold: a square only takes the values +-1, so the fold sin(a v pi/2), a = 1 + 2 grit, turns it
//    into a constant +-sin(a pi/2), which is zero at grit 0.5: version 1's square Sync goes silent there (and peak
//    normalisation then amplifies rounding noise). Version 2 doesn't fold the square; grit narrows its pulse instead.
#include "generator.hpp"

#include <math.h>
#include <stdio.h>
#include <vector>

static const int H = 127;
static const char *SHAPE[3] = {"saw", "square", "triangle"};

static double slave(int shape, double ratio, double x) {
	double ph = ratio * x;
	ph -= floor(ph);
	return shape == 0 ? 1.0 - 2.0 * ph : (shape == 1 ? (ph < 0.5 ? 1.0 : -1.0) : 1.0 - 4.0 * fabs(ph - 0.5));
}

/** Harmonics 1..H of y (len samples over a cycle) as complex c_k, by recurrence-free direct summation in blocks */
static void harmonics(const std::vector<double> &y, std::vector<double> &re, std::vector<double> &im) {
	int len = (int)y.size();
	re.assign(H + 1, 0.0);
	im.assign(H + 1, 0.0);
	std::vector<double> c(len), s(len);
	for (int n = 0; n < len; n++) {
		c[n] = cos(2.0 * M_PI * n / len);
		s[n] = sin(2.0 * M_PI * n / len);
	}
	for (int k = 1; k <= H; k++) {
		double r = 0.0, i = 0.0;
		for (int n = 0, idx = 0; n < len; n++, idx = (idx + k) % len) {
			r += y[n] * c[idx];
			i -= y[n] * s[idx];
		}
		re[k] = r / len;
		im[k] = i / len;
	}
}

static double db(double x) {
	return 20.0 * log10(x > 1e-300 ? x : 1e-300);
}

/** Worst harmonic amplitude error 2|a_k - b_k| over k = 1..H, relative to full scale (the slave and the fold both swing
+-1). Full scale rather than the largest harmonic: some folds cancel almost completely (see section 3). */
static double worstError(const std::vector<double> &ar, const std::vector<double> &ai, const std::vector<double> &br,
	const std::vector<double> &bi) {
	double worst = 0.0;
	for (int k = 1; k <= H; k++)
		worst = fmax(worst, 2.0 * hypot(ar[k] - br[k], ai[k] - bi[k]));
	return worst;
}

/** The slave from its first L harmonics (closed form), sampled len times */
static std::vector<double> rebuild(int shape, double ratio, int L, int len) {
	std::vector<double> re(L + 1), im(L + 1), y(len, 0.0), c(len), s(len);
	gen::syncCoefficients(shape, ratio, L + 1, re.data(), im.data());
	for (int n = 0; n < len; n++) {
		c[n] = cos(2.0 * M_PI * n / len);
		s[n] = sin(2.0 * M_PI * n / len);
	}
	for (int n = 0; n < len; n++) {
		double v = re[0];
		for (int k = 1, idx = n; k <= L; k++, idx = (idx + n) % len)
			v += 2.0 * (re[k] * c[idx] - im[k] * s[idx]);
		y[n] = v;
	}
	return y;
}

static void fold(std::vector<double> &y, double grit) {
	for (double &v : y)
		v = sin(v * (1.0 + 2.0 * grit) * M_PI * 0.5);
}

/** One grit case: worst fold aliasing at L harmonics (2048 points against 2^18), and the worst difference from folding
the unlimited slave (2^18 points, midpoint samples) */
static void foldCase(int shape, double r, double g, int L, double *alias, double *limit) {
	const int FREF = 1 << 18;
	std::vector<double> lo = rebuild(shape, r, L, 2048), hi = rebuild(shape, r, L, FREF), ideal(FREF);
	for (int n = 0; n < FREF; n++)
		ideal[n] = slave(shape, r, (n + 0.5) / FREF);
	fold(lo, g);
	fold(hi, g);
	fold(ideal, g);
	std::vector<double> ar, ai, br, bi, cr, ci;
	harmonics(lo, ar, ai);
	harmonics(hi, br, bi);
	harmonics(ideal, cr, ci);
	for (int k = 1; k <= H; k++) {
		double w = M_PI * k / FREF, x = cr[k], y = ci[k];
		cr[k] = x * cos(w) + y * sin(w);
		ci[k] = y * cos(w) - x * sin(w);
	}
	*alias = fmax(*alias, worstError(ar, ai, br, bi));
	*limit = fmax(*limit, worstError(br, bi, cr, ci));
}

int main() {
	const double ratios[] = {1.1, 1.5, 2.0, 2.37, 3.0, 4.6, 7.9, 9.3};
	const int REF = 1 << 20;

	printf("== 1. Closed form against the slave sampled 2^20 times per cycle (harmonics 1-127) ==\n");
	double worstAll = 0.0;
	for (int shape = 0; shape < 3; shape++) {
		double worst = 0.0;
		for (double r : ratios) {
			std::vector<double> y(REF), nr, ni, cr(H + 1), ci(H + 1);
			for (int n = 0; n < REF; n++)
				y[n] = slave(shape, r, (n + 0.5) / REF) ; // midpoints: no sample sits on a jump
			harmonics(y, nr, ni);
			// midpoint sampling delays by half a sample: undo it
			for (int k = 1; k <= H; k++) {
				double w = M_PI * k / REF, a = nr[k], b = ni[k];
				nr[k] = a * cos(w) + b * sin(w);
				ni[k] = b * cos(w) - a * sin(w);
			}
			gen::syncCoefficients(shape, r, H + 1, cr.data(), ci.data());
			worst = fmax(worst, worstError(cr, ci, nr, ni));
		}
		worstAll = fmax(worstAll, worst);
		printf("  %-8s worst difference %.1f dBFS\n", SHAPE[shape], db(worst));
	}

	printf("\n== 2. Version 1's sampled slave (2048 points) against the closed form: aliasing ==\n");
	for (int shape = 0; shape < 3; shape++) {
		double worst = 0.0;
		for (double r : ratios) {
			std::vector<double> y(2048), nr, ni, cr(H + 1), ci(H + 1);
			for (int n = 0; n < 2048; n++)
				y[n] = slave(shape, r, (double)n / 2048);
			harmonics(y, nr, ni);
			gen::syncCoefficients(shape, r, H + 1, cr.data(), ci.data());
			worst = fmax(worst, worstError(nr, ni, cr, ci));
		}
		printf("  %-8s worst aliasing %.1f dBFS\n", SHAPE[shape], db(worst));
	}

	printf("\n== 3. Grit (the fold) in a 2048-point frame, slave rebuilt from L harmonics ==\n");
	printf("  aliasing: against the same fold at 2^18 points; band limit: against folding the unlimited slave\n");
	const int Ls[] = {127, 255, 511, 1023};
	for (int L : Ls) {
		double alias = 0.0, limit = 0.0;
		for (int shape : {0, 2}) // saw, triangle (the square: section 4)
			for (double r : {1.5, 2.37, 4.6, 7.9})
				for (double g : {0.25, 0.5, 1.0})
					foldCase(shape, r, g, L, &alias, &limit);
		printf("  L = %4d  fold aliasing %.1f dBFS   difference from folding the unlimited slave %.1f dBFS\n", L, db(alias),
			db(limit));
	}

	printf("\n== 4. Square slave through version 1's fold: level of harmonics 1-127 against grit ==\n");
	for (double g : {0.0, 0.25, 0.45, 0.5, 0.55, 0.75, 1.0}) {
		std::vector<double> y(2048), re, im;
		for (int n = 0; n < 2048; n++)
			y[n] = sin(slave(1, 2.37, (double)n / 2048) * (1.0 + 2.0 * g) * M_PI * 0.5);
		harmonics(y, re, im);
		double e = 0.0;
		for (int k = 1; k <= H; k++)
			e += 2.0 * (re[k] * re[k] + im[k] * im[k]);
		printf("  grit %.2f  RMS %.1f dBFS\n", g, 10.0 * log10(e > 1e-300 ? e : 1e-300));
	}

	printf("\n== 5. Pulse and skewed triangle (version 2 grit on the square): closed form against 2^20 samples ==\n");
	double worstPulse = 0.0;
	for (int shape : {1, 2})
		for (double width : {0.15, 0.3, 0.5, 0.7})
			for (double r : {1.1, 2.37, 7.9}) {
				std::vector<double> y(REF), nr, ni, cr(H + 1), ci(H + 1);
				for (int n = 0; n < REF; n++) {
					double ph = r * (n + 0.5) / REF;
					ph -= floor(ph);
					y[n] = shape == 1 ? (ph < width ? 1.0 : -1.0)
					                  : (ph < width ? -1.0 + 2.0 * ph / width : 1.0 - 2.0 * (ph - width) / (1.0 - width));
				}
				harmonics(y, nr, ni);
				for (int k = 1; k <= H; k++) {
					double w = M_PI * k / REF, a = nr[k], b = ni[k];
					nr[k] = a * cos(w) + b * sin(w);
					ni[k] = b * cos(w) - a * sin(w);
				}
				gen::syncCoefficients(shape, r, H + 1, cr.data(), ci.data(), width);
				worstPulse = fmax(worstPulse, worstError(cr, ci, nr, ni));
			}
	printf("  worst difference %.1f dBFS\n", db(worstPulse));
	// The 2^20-point reference itself aliases a little at the jumps (about -100 dB); continuous shapes agree to rounding
	return worstAll < 1e-4 && worstPulse < 1e-4 ? 0 : 1;
}
