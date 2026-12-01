// pffft accuracy under a build configuration (OS-018): forward real transforms of 256 and 2048 points against a
// double-precision DFT, and forward + inverse round trips. Errors relative to the largest bin / the signal's peak.
//
//   fft_accuracy
#include "pffft/pffft.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>

int main() {
	for (int n : {256, 2048}) {
		PFFFT_Setup *s = pffft_new_setup(n, PFFFT_REAL);
		float *x = (float *)pffft_aligned_malloc(n * sizeof(float)), *y = (float *)pffft_aligned_malloc(n * sizeof(float)),
			*z = (float *)pffft_aligned_malloc(n * sizeof(float));
		double worstFwd = 0.0, worstTrip = 0.0;
		unsigned state = 12345;
		for (int trial = 0; trial < 50; trial++) {
			for (int i = 0; i < n; i++) {
				state = state * 1664525u + 1013904223u;
				x[i] = (float)((state >> 8) / 16777216.0 * 2.0 - 1.0);
			}
			pffft_transform_ordered(s, x, y, NULL, PFFFT_FORWARD);
			pffft_transform_ordered(s, y, z, NULL, PFFFT_BACKWARD);
			double top = 0.0, err = 0.0, peak = 0.0, trip = 0.0;
			for (int k = 0; k <= n / 2; k++) {
				double re = 0.0, im = 0.0;
				for (int i = 0; i < n; i++) {
					re += x[i] * cos(2.0 * M_PI * k * i / n);
					im -= x[i] * sin(2.0 * M_PI * k * i / n);
				}
				// ordered layout: y[0] = DC, y[1] = Nyquist, then (re, im) pairs
				double gr = k == 0 ? y[0] : (k == n / 2 ? y[1] : y[2 * k]), gi = (k == 0 || k == n / 2) ? 0.0 : y[2 * k + 1];
				top = fmax(top, hypot(re, im));
				err = fmax(err, hypot(gr - re, gi - im));
			}
			for (int i = 0; i < n; i++) {
				peak = fmax(peak, fabs(x[i]));
				trip = fmax(trip, fabs(z[i] / n - x[i]));
			}
			worstFwd = fmax(worstFwd, err / top);
			worstTrip = fmax(worstTrip, trip / peak);
		}
		printf("pffft %4d points: forward against a double DFT %.1f dB, forward+inverse round trip %.1f dB\n", n,
			20.0 * log10(worstFwd), 20.0 * log10(worstTrip));
		pffft_aligned_free(x);
		pffft_aligned_free(y);
		pffft_aligned_free(z);
		pffft_destroy_setup(s);
	}
	return 0;
}
