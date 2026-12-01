// Bass phase alignment study (independent review response 04, M2-2). Research build only:
//
//   c++ -std=c++11 -O2 -DWAVPAK_RESEARCH -Isrc -Iext tools/research/alignment_study.cpp src/generator.cpp
//       src/seeds.cpp src/wtprocess.cpp PFFFT_OBJECT -o build/research/alignment_study
//
// Version 2 shifts every bass keyframe in time so its fundamental sits at -pi/2. When the fundamental is faint before
// that (Neuro, Talking), its phase can swing as a slider moves, and the whole keyframe shifts with it. This compares,
// on the boundary study's slider sweeps (400 steps, 5 seeds), three alignments:
//   0  version 2 as it is
//   1  reliability-weighted: a keyframe's shift moves from the previous keyframe's towards its own by the fundamental's
//      reliability (wt::harmonicReliability of its level against the loudest harmonic)
//   2  none (for reference: what alignment itself contributes)
// and reports steps larger than 0.25 (tables peak at 0.95), the median step, and how often the output differs from
// version 2 at all (variant 1 only changes keyframes whose fundamental is under 1e-3 of the loudest harmonic).
#include "generator.hpp"

#include <math.h>
#include <stdio.h>
#include <algorithm>
#include <vector>

namespace gen {
namespace research {
extern int alignment;
}
}

static double step(const std::vector<float> &a, const std::vector<float> &b) {
	double m = 0.0;
	for (size_t i = 0; i < a.size(); i++)
		m = fmax(m, fabs((double)a[i] - b[i]));
	return m;
}

int main() {
	const char *slider[3] = {"brightness", "movement", "grit"};
	printf("Bass alignment variants, slider sweeps 0..1 in 400 steps, seeds 1-5: steps > 0.25 (median step)\n");
	printf("%-8s %-11s %18s %18s %18s %14s\n", "recipe", "slider", "v2 as is", "reliability", "no alignment",
		"tables changed");
	for (gen::Type t : {gen::NEURO, gen::TALKING, gen::REESE, gen::WOBBLE}) {
		for (int sl = 0; sl < 3; sl++) {
			int big[3] = {0, 0, 0}, changed = 0, total = 0;
			std::vector<double> steps[3];
			for (uint32_t seed = 1; seed <= 5; seed++) {
				std::vector<float> prev[3];
				for (int i = 0; i <= 400; i++) {
					gen::Params p = gen::defaults(t);
					p.version = 2;
					p.seed = seed;
					float *v = sl == 0 ? &p.brightness : (sl == 1 ? &p.movement : &p.grit);
					*v = i / 400.f;
					std::vector<float> out[3];
					for (int a = 0; a < 3; a++) {
						gen::research::alignment = a;
						out[a] = gen::generate(p);
						if (!prev[a].empty()) {
							double s = step(prev[a], out[a]);
							steps[a].push_back(s);
							big[a] += s > 0.25;
						}
						prev[a] = out[a];
					}
					changed += out[1] != out[0];
					total++;
				}
			}
			printf("%-8s %-11s", gen::typeName(t), slider[sl]);
			for (int a = 0; a < 3; a++) {
				std::sort(steps[a].begin(), steps[a].end());
				printf(" %8d (%.4f)", big[a], steps[a][steps[a].size() / 2]);
			}
			printf(" %8d/%d\n", changed, total);
		}
	}
	gen::research::alignment = 0;
	return 0;
}
