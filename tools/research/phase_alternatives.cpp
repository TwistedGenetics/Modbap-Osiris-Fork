// Alternatives to the version 2 phase rule near its edge (independent review response 04, M2-1).
//
//   phase_alternatives
//
// One harmonic morphed from A = 1 at phase 0 to B = r at phase phi, at morph position t. As phi sweeps through the
// ambiguous region (the difference near pi), each rule gives a harmonic m(phi) e^(i p(phi)). Measured on a fine sweep:
//   jump  the largest change of the complex result between neighbouring phi (1e-5 rad apart), relative to max(1, r):
//         a discontinuity shows as a jump that stays large however fine the sweep; a continuous rule's jump shrinks
//         with the step
//   slope the largest change per radian of phi (finite for continuous rules)
//   dip   the lowest level over the sweep, against the linear level (1 - t) + t r that magnitude interpolation keeps
// Rules:
//   v2         version 2 (wt::interpolateHarmonic): turn the short way, positive inside the tie zone
//   complex    real and imaginary parts interpolated (no phase decision at all)
//   blend(w)   version 2, crossfaded to complex interpolation as the difference comes within w of pi: continuous
//   energy(w)  blend(w) only for harmonics below 10% of the loudest; louder ones as version 2
//   tracked    the turn direction kept from the previous keyframe pair (phase trajectory tracking / unwrapping across
//              keyframes): here the previous pair turned the positive way
// The last two are discontinuous by construction for loud harmonics (energy) or move the edge rather than remove it
// (tracked: the edge is wherever the remembered direction stops being the shorter way by more than pi).
#include "wtprocess.hpp"

#include <complex>
#include <math.h>
#include <stdio.h>

typedef std::complex<double> C;

static C v2(double r, double phi, double t) {
	double m, p;
	wt::interpolateHarmonic(1.0, 0.0, 1.0, r, phi, 1.0, t, &m, &p);
	return std::polar(m, p);
}

static C cplx(double r, double phi, double t) {
	return (1.0 - t) * C(1.0, 0.0) + t * std::polar(r, phi);
}

static C blend(double r, double phi, double t, double width) {
	double d = fabs(remainder(phi, 2.0 * M_PI));
	double x = (d - (M_PI - width)) / width;
	double w = x <= 0.0 ? 0.0 : (x >= 1.0 ? 1.0 : x * x * (3.0 - 2.0 * x));
	return (1.0 - w) * v2(r, phi, t) + w * cplx(r, phi, t);
}

static C energy(double r, double phi, double t, double width, double level) {
	return level < 0.1 ? blend(r, phi, t, width) : v2(r, phi, t);
}

static C tracked(double r, double phi, double t) {
	// Previous pair turned positive: keep turning positive unless that's more than 1.5 pi
	double d = remainder(phi, 2.0 * M_PI);
	if (d < 0.0 && d + 2.0 * M_PI <= 1.5 * M_PI)
		d += 2.0 * M_PI;
	return std::polar((1.0 - t) + t * r, t * d);
}

template <class F>
static void measure(const char *name, F f, double r, double t, double from, double to) {
	const double h = 1e-5;
	double jump = 0.0, slope = 0.0, dip = 1e9, lin = (1.0 - t) + t * r;
	C prev = f(from);
	for (double phi = from + h; phi <= to; phi += h) {
		C now = f(phi);
		double d = std::abs(now - prev);
		jump = fmax(jump, d / fmax(1.0, r));
		slope = fmax(slope, d / h);
		dip = fmin(dip, std::abs(now) / lin);
		prev = now;
	}
	printf("  %-14s jump %8.5f   slope %10.1f   lowest level %6.3f of linear\n", name, jump, slope, dip);
}

int main() {
	for (double r : {1.0, 0.5}) {
		for (double t : {0.5, 0.25}) {
			printf("B at %.1f of A, t = %.2f, phi swept from 0.8 pi to 1.2 pi (through the edge and the tie zone)\n", r, t);
			double a = 0.8 * M_PI, b = 1.2 * M_PI;
			measure("v2", [&](double p) { return v2(r, p, t); }, r, t, a, b);
			measure("complex", [&](double p) { return cplx(r, p, t); }, r, t, a, b);
			for (double w : {0.05, 0.2, 0.5})
				measure(w == 0.05 ? "blend(0.05)" : (w == 0.2 ? "blend(0.2)" : "blend(0.5)"),
					[&](double p) { return blend(r, p, t, w); }, r, t, a, b);
			measure("energy(0.2) loud", [&](double p) { return energy(r, p, t, 0.2, 1.0); }, r, t, a, b);
			measure("tracked", [&](double p) { return tracked(r, p, t); }, r, t, 0.3 * M_PI, 1.7 * M_PI);
		}
	}
	// Where the edge cases actually sit in generated tables: the boundary study's census (milestone-2/boundary-study.txt)
	// found 6,693 of 307,961 reliable harmonics within 1e-2 rad of the edge. Under blend(w) every reliable harmonic within
	// w of pi loses level at mid-morph; the dip column above is that loss for an equal-level pair.
	return 0;
}
