// Generation time per table, generator versions 1 and 2 (independent review response 03: Apple Silicon measurements).
//
//   timing      (prints per-recipe and overall times; one thread)
//
// Every recipe at its defaults with 8 seeds, repeated until each measurement takes at least 0.2 s, best of 3.

#include "generator.hpp"

#include <chrono>
#include <stdio.h>

static double msPerTable(int version, int type) {
	double best = 1e9;
	for (int trial = 0; trial < 3; trial++) {
		int n = 0;
		auto t0 = std::chrono::steady_clock::now();
		double elapsed = 0.0;
		do {
			for (int s = 0; s < 8; s++) {
				gen::Params p = gen::defaults((gen::Type)type);
				p.seed = 7 * s + 1;
				p.version = version;
				gen::generate(p);
				n++;
			}
			elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		} while (elapsed < 200.0);
		best = elapsed / n < best ? elapsed / n : best;
	}
	return best;
}

int main() {
	printf("%-9s %12s %12s\n", "recipe", "v1 ms/table", "v2 ms/table");
	double sum1 = 0.0, sum2 = 0.0;
	for (int t = 0; t < gen::TYPE_COUNT; t++) {
		double a = msPerTable(1, t), b = msPerTable(2, t);
		sum1 += a;
		sum2 += b;
		printf("%-9s %12.3f %12.3f\n", gen::typeName((gen::Type)t), a, b);
	}
	double m1 = sum1 / gen::TYPE_COUNT, m2 = sum2 / gen::TYPE_COUNT;
	printf("mean      %12.3f %12.3f\n", m1, m2);
	printf("128 tables (mean recipe): version 1 %.0f ms, version 2 %.0f ms\n", 128 * m1, 128 * m2);
	return 0;
}
