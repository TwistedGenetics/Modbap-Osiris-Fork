// Phase 2, P2-1: the coherent 32 x 32 landscape (landscape.hpp). Presets, determinism, bandwidth, topologies,
// continuity analysis with negative controls, closed-form checks, Laplace interpolation, protected anchors,
// physical axis mapping, card staging with locked files, transactions, profile text. No UI, audio or file libraries.
//
//   build/landscape_test [evidence folder]   (with a folder: writes per-preset maps, edges and a summary as CSV/text)

#include "landscape.hpp"
#include "quality.hpp"
#include "seeds.hpp"
#include "snapshot.hpp"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <string>
#include <vector>

static int checks = 0, failures = 0;
#define CHECK(x) check((x), #x, __LINE__)
static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}

using namespace xy;

static std::vector<float> sineWave(int k, double phase, double amp = 0.8) {
	std::vector<float> w(WAVE);
	for (int i = 0; i < WAVE; i++)
		w[i] = (float)(amp * sin(2.0 * M_PI * k * i / WAVE + phase));
	return w;
}

static Anchor anchorAt(int x, int y, const std::vector<float> &w, const char *name) {
	Anchor a;
	a.x = x;
	a.y = y;
	a.wave = w;
	a.name = name;
	a.fingerprint = snap::fingerprint(w, std::vector<int>());
	return a;
}

static Assignment assign(Param p, float lo, float hi) {
	Assignment a;
	a.param = p;
	a.lo = lo;
	a.hi = hi;
	return a;
}

static bool sameWave(const float *a, const float *b) { return memcmp(a, b, WAVE * sizeof(float)) == 0; }

static double maxAbove(const float *w, int k0) {
	CellFeatures f = analyseWave(w);
	double amax = 0.0, above = 0.0;
	for (int k = 1; k <= K; k++) {
		amax = std::max(amax, f.amp[k]);
		if (k > k0)
			above = std::max(above, f.amp[k]);
	}
	return amax > 0.0 ? above / amax : 0.0;
}

static void writeFile(const std::string &path, const std::string &text) {
	FILE *f = fopen(path.c_str(), "w");
	if (f) {
		fputs(text.c_str(), f);
		fclose(f);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// P2-1a..e (engineering response 09)

static std::vector<float> romA() {
	std::vector<float> out;
	FILE *f = fopen("banks/ROM A.wav", "rb");
	if (!f)
		return out;
	std::vector<unsigned char> d(70000);
	size_t n = fread(d.data(), 1, d.size(), f);
	fclose(f);
	for (size_t i = 44; i + 1 < n; i += 2)
		out.push_back((int16_t)(d[i] | d[i + 1] << 8) / 32768.f);
	return out;
}

struct Measures {
	int within = 0, near = 0, between = 0;
	double maxDist = 0, maxRms = 0, maxFund = 0, worstDip = 0, diversity = 0, ms = 0;
	bool exact = true;
};

static Measures measure(const Profile &p, Landscape *l, uint64_t seed) {
	Measures m;
	clock_t t0 = clock();
	generate(p, seed, l, nullptr);
	m.ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
	std::vector<bool> mask = anchorMask(*l);
	static Analysis an;
	analyse(l->samples, p.x, p.y, &an, &mask);
	m.within = an.abruptCount;
	m.near = an.nearAnchorAbruptCount;
	m.between = an.anchorAbruptCount;
	m.diversity = an.diversity;
	for (const Edge &e : an.edges) {
		if (e.betweenAnchors || e.intentional)
			continue;
		m.maxDist = std::max(m.maxDist, e.distance);
		if (e.dir == DIR_X || e.dir == DIR_Y) {
			m.maxRms = std::max(m.maxRms, fabs(e.rmsDeltaDb));
			m.maxFund = std::max(m.maxFund, fabs(e.fundamentalDeltaDb));
		}
		m.worstDip = std::min(m.worstDip, e.crossfadeDipDb);
	}
	for (const Anchor &a : p.anchors)
		m.exact = m.exact && sameWave(l->wave(a.x, a.y), a.wave.data());
	return m;
}

static void responseNine(const std::string &evidence) {
	const uint64_t seed = 0x0123456789ABCDEFull;
	std::vector<float> rom = romA();
	if (!CHECK(rom.size() >= 64 * 256))
		return;
	int romWaves = (int)(rom.size() / 256);
	auto romWave = [&](int w) { return std::vector<float>(rom.begin() + (size_t)w * 256, rom.begin() + (size_t)(w + 1) * 256); };
	// The difficult-source fixture: the ROM A table along row Y = 1, as the GUI run places it
	Profile base = preset("Analogue Morph");
	base.x.assignments.push_back(Assignment());
	for (int x = 0; x < N; x++) {
		Anchor a = anchorAt(x, 0, romWave(x), "ROM A"); // the editor's 32 waves, as the GUI run captures them
		base.anchors.push_back(a);
	}
	std::string table = "mode\twithin\tout_of_anchors\tbetween_anchors\tmax_distance\tmax_rms_step_db\tmax_fundamental_step_db\tworst_dip_db\tdiversity\tms\tanchors_exact\n";
	printf("\nP2-1a, ROM A row (Analogue Morph):\n%-9s %6s %6s %6s %8s %8s %8s %8s %8s %7s\n", "mode", "within", "out", "betw.",
		"maxDist", "maxRMS", "maxFund", "dip", "divers.", "ms");
	Measures ref;
	Landscape orig, l;
	for (int mode = T_ORIGINAL; mode <= T_ADAPTIVE; mode++) {
		Profile p = base;
		p.transition.mode = (TransitionMode)mode;
		Measures m = measure(p, mode == T_ORIGINAL ? &orig : &l, seed);
		if (mode == T_ORIGINAL)
			ref = m;
		CHECK(m.exact); // protected sources bit for bit, in every mode
		// narrow zones (Soft, Medium) spread a large source mismatch over few cells, so some steps stay abrupt; the
		// wide ones (Deep, Adaptive) leave none within the landscape
		if (mode == T_ORIGINAL || mode == T_DEEP || mode == T_ADAPTIVE)
			CHECK(m.within == 0);
		else
			CHECK(m.within + m.near < ref.near);
		printf("%-9s %6d %6d %6d %8.2f %8.2f %8.2f %8.2f %8.2f %7.1f\n", transitionModeName((TransitionMode)mode), m.within,
			m.near, m.between, m.maxDist, m.maxRms, m.maxFund, m.worstDip, m.diversity, m.ms);
		char row[300];
		snprintf(row, sizeof row, "%s\t%d\t%d\t%d\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.1f\t%d\n", transitionModeName((TransitionMode)mode),
			m.within, m.near, m.between, m.maxDist, m.maxRms, m.maxFund, m.worstDip, m.diversity, m.ms, m.exact);
		table += row;
		if (mode == T_ADAPTIVE) {
			CHECK(m.near < ref.near / 2);       // far fewer abrupt steps out of the source row
			CHECK(m.diversity > 0.8 * ref.diversity); // not bought by flattening the landscape
			// the zones are directional: none along the row (its neighbours are sources), some across it
			bool directional = true;
			for (size_t a = 0; a < l.zoneX.size(); a++)
				directional = directional && l.zoneX[a] == 0.f && l.zoneY[a] >= 1.f;
			CHECK(directional);
		}
		if (mode == T_DEEP) {
			Profile q = p;
			q.gainSlopeDb = 0.f;
			Profile o = base;
			o.transition.mode = T_ORIGINAL;
			o.gainSlopeDb = 0.f;
			Landscape a, b;
			generate(q, seed, &a, nullptr);
			generate(o, seed, &b, nullptr);
			int outside = 0, same = 0;
			for (int x = 0; x < N; x++)
				for (int y = 0; y < N; y++)
					if (a.cells[x][y].sourceInfluence == 0.f && !a.cells[x][y].anchor) {
						outside++;
						same += sameWave(a.wave(x, y), b.wave(x, y));
					}
			CHECK(outside > 0 && same == outside); // beyond the zones the landscape is exactly the Original's
			printf("  deep: %d cells outside the zones, %d identical to Original (the parameter progression is untouched)\n",
				outside, same);
		}
	}
	printf("  P2-1 reported 91 steps out of the anchor row in the GUI run; here Original gives %d\n", ref.near);
	if (!evidence.empty())
		writeFile(evidence + "/p2-1a-rom-a-row.tsv", table);

	// Opposing phases: a sine and an inverted sine three cells apart: no cancellation between them
	{
		Profile p = preset("Analogue Morph");
		p.transition.mode = T_DEEP;
		p.anchors.push_back(anchorAt(10, 10, sineWave(1, 0.0), "sine"));
		p.anchors.push_back(anchorAt(13, 10, sineWave(1, M_PI), "inverted"));
		Landscape l2;
		Measures m = measure(p, &l2, seed);
		double worst = 0.0;
		for (int x = 11; x <= 12; x++)
			worst = std::min(worst, analyseWave(l2.wave(x, 10)).rmsDb - analyseWave(l2.wave(10, 10)).rmsDb);
		CHECK(m.exact && worst > -6.0);
		printf("P2-1a opposing phases: level between them %.2f dB re the source (no cancellation)\n", worst);
	}
	// Silent source frames: no zone, and they don't silence their neighbours
	{
		Profile p = preset("Analogue Morph");
		p.transition.mode = T_DEEP;
		p.anchors.push_back(anchorAt(8, 8, std::vector<float>(WAVE, 0.f), "silent"));
		p.anchors.push_back(anchorAt(20, 20, romWave(3), "rom"));
		Landscape l2;
		Measures m = measure(p, &l2, seed);
		bool notice = false;
		for (const std::string &n : l2.notices)
			notice = notice || n.find("silent") != std::string::npos;
		CHECK(m.exact && notice && l2.zoneX[0] == 0.f && analyseWave(l2.wave(9, 8)).rmsDb > -40.0);
	}
	// Conflicting protected regions: two very different sources close together
	{
		Profile p = preset("Analogue Morph");
		p.transition.mode = T_DEEP;
		std::vector<float> bright(WAVE);
		for (int i = 0; i < WAVE; i++)
			bright[i] = (float)(0.7 * (2.0 * ((i * 37) % WAVE) / WAVE - 1.0));
		p.anchors.push_back(anchorAt(10, 10, sineWave(1, 0.0), "sine"));
		p.anchors.push_back(anchorAt(14, 12, bright, "bright"));
		Landscape l2;
		Measures m = measure(p, &l2, seed);
		bool notice = false;
		for (const std::string &n : l2.notices)
			notice = notice || n.find("overlapping transition zones") != std::string::npos;
		CHECK(m.exact && l2.conflicts >= 1 && notice);
	}
	// Multiple sparse anchors, adaptive: still no abrupt edges anywhere
	{
		Profile p = preset("Analogue Morph");
		p.anchors.push_back(anchorAt(4, 4, romWave(0), "a"));
		p.anchors.push_back(anchorAt(27, 6, romWave(10), "b"));
		p.anchors.push_back(anchorAt(15, 26, romWave(20), "c"));
		Landscape l2;
		Measures m = measure(p, &l2, seed);
		CHECK(m.exact && m.within == 0 && m.near == 0);
	}
	// Intentional harmonic-ladder steps are not smoothed away
	{
		Profile p = preset("Harmonic Ladder");
		p.base[SOURCE_PRESERVE] = 0.f;
		p.anchors.push_back(anchorAt(5, 5, sineWave(1, 0.0), "sine"));
		Profile o = p;
		o.transition.mode = T_ORIGINAL;
		p.transition.mode = T_DEEP;
		Landscape a, b;
		generate(p, seed, &a, nullptr);
		generate(o, seed, &b, nullptr);
		static Analysis aa, ab;
		analyse(a.samples, p.x, p.y, &aa);
		analyse(b.samples, o.x, o.y, &ab);
		int differ = 0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				differ += analyseWave(a.wave(x, y)).pitchMultiple != analyseWave(b.wave(x, y)).pitchMultiple;
		CHECK(aa.intentionalCount == ab.intentionalCount && differ == 0);
	}

	// P2-1b: the clip guard's gain between neighbours, per wave against the smoothed envelope
	{
		Profile p = base;
		p.transition.mode = T_ORIGINAL;
		p.gainSlopeDb = 0.f;
		Landscape a, b;
		generate(p, seed, &a, nullptr);
		p.gainSlopeDb = 0.5f;
		generate(p, seed, &b, nullptr);
		double peak = 0.0;
		for (float v : b.samples)
			peak = std::max(peak, (double)fabs(v));
		CHECK(b.maxGainStepDb <= 0.5 * sqrt(2.0) + 1e-9 && peak <= 1.0);
		printf("P2-1b: clip-guard gain step between neighbours: per wave %.2f dB, envelope (0.5 dB/cell) %.2f dB\n",
			a.maxGainStepDb, b.maxGainStepDb);
		if (!evidence.empty()) {
			char t[200];
			snprintf(t, sizeof t, "per_wave_max_gain_step_db\t%.4f\nenvelope_max_gain_step_db\t%.4f\n", a.maxGainStepDb,
				b.maxGainStepDb);
			writeFile(evidence + "/p2-1b-gain-steps.tsv", t);
		}
	}

	// P2-1c: landscape diagnostics, with negative controls
	{
		Profile p = preset("Analogue Morph");
		Landscape l2;
		generate(p, seed, &l2, nullptr);
		AxisMapping m;
		static Analysis an;
		analyse(l2.samples, p.x, p.y, &an);
		Diagnostics d = diagnose(l2.samples, p.x, p.y, m, an);
		CHECK(d.duplicateFiles == 0 && d.repeatedRows == 0 && d.repeatedColumns == 0 && d.staticCells == 0);
		// mirrored X: repeated files, all explained
		Profile q = p;
		q.x.topology = MIRRORED;
		generate(q, seed, &l2, nullptr);
		analyse(l2.samples, q.x, q.y, &an);
		d = diagnose(l2.samples, q.x, q.y, m, an);
		CHECK(d.duplicateFiles == 0 && d.intentionalDuplicateFiles >= 15 && d.intentionalRepeats >= 15);
		// stepped X: plateaus, not static regions
		q = p;
		q.x.topology = STEPPED;
		generate(q, seed, &l2, nullptr);
		analyse(l2.samples, q.x, q.y, &an);
		d = diagnose(l2.samples, q.x, q.y, m, an);
		CHECK(d.plateauCells > 0 && d.staticCells == 0 && d.duplicateFiles == 0);
		// negative controls: a copied file, and a static block
		generate(p, seed, &l2, nullptr);
		for (int y = 0; y < N; y++)
			memcpy(l2.wave(20, y), l2.wave(5, y), WAVE * sizeof(float));
		for (int x = 10; x < 16; x++)
			for (int y = 10; y < 16; y++)
				memcpy(l2.wave(x, y), l2.wave(10, 10), WAVE * sizeof(float));
		analyse(l2.samples, p.x, p.y, &an);
		d = diagnose(l2.samples, p.x, p.y, m, an);
		CHECK(d.duplicateFiles >= 1 && d.repeatedColumns >= 1 && d.largestStaticRegion >= 30);
		for (const std::string &s : d.lines)
			printf("  diagnostics (negative control): %s\n", s.c_str());
	}

	// P2-1d: genetic mutation (Phase 1 engine) in the landscape
	{
		Profile p = preset("Analogue Morph");
		p.level = WAVE_PEAK; // so a column the mutation doesn't touch can be compared exactly
		Landscape a, b, c;
		generate(p, seed, &a, nullptr);
		p.x.assignments.push_back(assign(GENETIC, 0.f, 1.f));
		CHECK(generate(p, seed, &b, nullptr));
		generate(p, seed, &c, nullptr);
		CHECK(b.samples == c.samples); // deterministic
		bool col0 = true, changed = false;
		for (int y = 0; y < N; y++) {
			col0 = col0 && sameWave(a.wave(0, y), b.wave(0, y));
			changed = changed || !sameWave(a.wave(31, y), b.wave(31, y));
		}
		CHECK(col0 && changed); // strength 0 at X = 1 leaves it as it was; full strength at X = 32 changes it
		static Analysis an;
		analyse(b.samples, p.x, p.y, &an);
		CHECK(an.abruptCount == 0);
		printf("P2-1d genetic mutation across X: abrupt %d, coherence %.4f (without: %.4f)\n", an.abruptCount, an.coherence,
			0.0);
		// anchors stay exact under mutation
		p.anchors.push_back(anchorAt(28, 9, romWave(5), "rom"));
		Landscape d;
		Measures m = measure(p, &d, seed);
		CHECK(m.exact);
	}

	// P2-1e: harmonic-ladder blends; where the -4.4 dB dips are
	{
		Profile p = preset("Harmonic Ladder");
		Landscape l2;
		generate(p, seed, &l2, nullptr);
		static Analysis an;
		analyse(l2.samples, p.x, p.y, &an);
		double worst[DIRECTION_COUNT] = {0, 0, 0, 0};
		int worstRung = 0;
		for (const Edge &e : an.edges)
			if (!e.intentional && e.crossfadeDipDb < worst[e.dir]) {
				worst[e.dir] = e.crossfadeDipDb;
				if (e.crossfadeDipDb <= an.worstDipDb + 1e-9)
					worstRung = an.cells[e.x][e.y].pitchMultiple;
			}
		printf("P2-1e worst dips (non-intentional edges): X %.2f, Y %.2f, diagonals %.2f / %.2f dB; worst at rung x%d\n",
			worst[0], worst[1], worst[2], worst[3], worstRung);
		// continuous ladder (no step curve): the level across a rung change for each blend
		std::string t = "blend\tmin_level_db_between_rungs\tmax_level_step_db\n";
		for (int b = 0; b < LADDER_BLEND_COUNT; b++) {
			Profile q = p;
			q.y.assignments[0].curve = LINEAR;
			q.ladderBlend = (LadderBlend)b;
			q.level = WAVE_PEAK;
			q.level = BANK_PEAK;
			generate(q, seed, &l2, nullptr);
			double lo = 0.0, step = 0.0;
			int x = 20;
			double r0 = analyseWave(l2.wave(x, 0)).rmsDb;
			for (int y = 0; y < N; y++) {
				double r = analyseWave(l2.wave(x, y)).rmsDb;
				lo = std::min(lo, r - r0);
				if (y)
					step = std::max(step, fabs(r - analyseWave(l2.wave(x, y - 1)).rmsDb));
			}
			printf("P2-1e %-20s level along Y (X 21): lowest %.2f dB re rung x1, largest step %.2f dB\n",
				ladderBlendName((LadderBlend)b), lo, step);
			char row[120];
			snprintf(row, sizeof row, "%s\t%.3f\t%.3f\n", ladderBlendName((LadderBlend)b), lo, step);
			t += row;
			if (b == LADDER_ENERGY)
				CHECK(step < 0.5);
		}
		if (!evidence.empty())
			writeFile(evidence + "/p2-1e-ladder-blend.tsv", t);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// P2-3 spectral character, P2-4 harmonic ladder controls, P2-6 smooth regions

static void milestones3to6(const std::string &evidence) {
	const uint64_t seed = 0x0123456789ABCDEFull;
	// odd/even balance
	{
		Profile p = preset("Analogue Morph");
		p.bandwidth = 64;
		p.character.oddEven = 1.f; // even harmonics (k >= 2) removed
		Landscape l;
		CHECK(generate(p, seed, &l, nullptr));
		double worst = 0.0;
		for (int x = 0; x < N; x += 5)
			for (int y = 0; y < N; y += 5) {
				CellFeatures f = analyseWave(l.wave(x, y));
				double even = 0.0;
				for (int k = 2; k <= K; k += 2)
					even += f.amp[k] * f.amp[k];
				worst = std::max(worst, even / f.energy);
			}
		CHECK(worst < 1e-9);
		p.character.oddEven = -1.f; // odd harmonics k >= 3 removed
		generate(p, seed, &l, nullptr);
		worst = 0.0;
		for (int x = 0; x < N; x += 5)
			for (int y = 0; y < N; y += 5) {
				CellFeatures f = analyseWave(l.wave(x, y));
				double odd = 0.0;
				for (int k = 3; k <= K; k += 2)
					odd += f.amp[k] * f.amp[k];
				worst = std::max(worst, odd / f.energy);
			}
		CHECK(worst < 1e-9);
	}
	// fundamental floor, except on ladder rungs above x1
	{
		Profile p = preset("Analogue Morph");
		p.character.fundamentalFloor = 0.5f;
		Landscape l;
		generate(p, seed, &l, nullptr);
		double least = 1.0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				least = std::min(least, analyseWave(l.wave(x, y)).fundamentalShare);
		CHECK(least >= 0.5 - 1e-3);
		Profile h = preset("Harmonic Ladder");
		h.character.fundamentalFloor = 0.5f;
		generate(h, seed, &l, nullptr);
		CHECK(analyseWave(l.wave(10, 31)).pitchMultiple == 8); // the x8 rung keeps its pitch
	}
	// register-aware bandwidth: nothing at or above half the rate at the highest note
	{
		Profile p = preset("Bright" == std::string("") ? "Analogue Morph" : "Analogue Morph");
		p.character.registerNote = 84.f; // C6, 1046.5 Hz
		p.character.registerRate = 48000.f;
		Landscape l;
		generate(p, seed, &l, nullptr);
		int kmax = (int)floor(24000.0 / (440.0 * pow(2.0, (84 - 69) / 12.0)));
		double worst = 0.0;
		for (int x = 0; x < N; x += 3)
			for (int y = 0; y < N; y += 3)
				worst = std::max(worst, maxAbove(l.wave(x, y), kmax));
		CHECK(worst < 1e-4 && kmax == 22);
	}
	// smoothing reduces the level jaggedness across harmonics; character profiles all generate within the bandwidth
	{
		Profile p = preset("Metallic Percussion");
		Landscape a, b;
		generate(p, seed, &a, nullptr);
		p.character.smoothing = 2.f;
		p.character.preservePeaks = false;
		generate(p, seed, &b, nullptr);
		auto rough = [&](const Landscape &l) {
			double r = 0.0;
			for (int x = 0; x < N; x += 4)
				for (int y = 0; y < N; y += 4) {
					CellFeatures f = analyseWave(l.wave(x, y));
					double mx = 0.0;
					for (int k = 1; k <= 64; k++)
						mx = std::max(mx, f.amp[k]);
					for (int k = 1; k < 64; k++)
						r += fabs(20 * log10(std::max(f.amp[k] / mx, 1e-6)) - 20 * log10(std::max(f.amp[k + 1] / mx, 1e-6)));
				}
			return r;
		};
		double ra = rough(a), rb = rough(b);
		CHECK(rb < 0.8 * ra); // the density mask's holes are kept by design (floor -120 dB)
		printf("P2-3 smoothing (sigma 2): harmonic-level jaggedness %.0f -> %.0f\n", ra, rb);
		std::string t = "profile\tbandwidth\tcentroid_mean\thf_share_mean\tcrest_db_mean\todd_even_db_mean\n";
		for (int c = CHAR_DEEP; c < CHAR_COUNT; c++) {
			Profile q = preset("Analogue Morph");
			applyCharacter(&q, (CharacterProfile)c);
			CHECK(validate(q).empty());
			Landscape l;
			CHECK(generate(q, seed, &l, nullptr));
			double cen = 0, hf = 0, crest = 0, oe = 0, above = 0;
			for (int x = 0; x < N; x++)
				for (int y = 0; y < N; y++) {
					CellFeatures f = analyseWave(l.wave(x, y));
					cen += f.centroid / CELLS, hf += f.hfShare / CELLS, crest += f.crestDb / CELLS, oe += f.oddEvenDb / CELLS;
					above = std::max(above, maxAbove(l.wave(x, y), q.bandwidth));
				}
			CHECK(above < 1e-4);
			static Analysis can;
			analyse(l.samples, q.x, q.y, &can);
			if (!CHECK(can.abruptCount == 0))
				printf("  %s: %d abrupt\n", characterName((CharacterProfile)c), can.abruptCount);
			char row[200];
			snprintf(row, sizeof row, "%s\t%d\t%.2f\t%.4f\t%.2f\t%.2f\n", characterName((CharacterProfile)c), q.bandwidth, cen,
				hf, crest, oe);
			t += row;
			printf("P2-3 %-14s bandwidth %3d, centroid %.2f, HF share %.4f, crest %.2f dB, odd/even %.2f dB\n",
				characterName((CharacterProfile)c), q.bandwidth, cen, hf, crest, oe);
		}
		if (!evidence.empty())
			writeFile(evidence + "/p2-3-character-profiles.tsv", t);
		// targets: settings only, valid
		for (int t2 = 0; t2 < TM_COUNT; t2++) {
			Profile q = preset("Analogue Morph");
			applyTarget(&q, (TargetMode)t2);
			CHECK(validate(q).empty() && std::string(targetNote((TargetMode)t2)).size() > 5);
		}
		// descriptors: a sine's crest factor is 3.01 dB
		CHECK(fabs(analyseWave(sineWave(1, 0.0).data()).crestDb - 3.0103) < 0.01);
		// profile text keeps the character
		Profile q = preset("Analogue Morph");
		applyCharacter(&q, CHAR_WARM);
		applyTarget(&q, TM_SUB);
		q.character.oddEven = 0.25f;
		q.character.registerNote = 72.f;
		Profile r;
		std::string err;
		CHECK(loadProfile(saveProfile(q), &r, &err) && saveProfile(r) == saveProfile(q));
	}
	// P2-4: layouts and the rung report
	{
		CHECK(ladderLayout(LL_OCTAVES, 0) == std::vector<int>({1, 2, 4, 8}));
		CHECK(ladderLayout(LL_SERIES, 5) == std::vector<int>({1, 2, 3, 4, 5}));
		Profile p = preset("Harmonic Ladder");
		std::vector<RungInfo> rep = ladderReport(p);
		CHECK(rep.size() == 7 && rep[6].multiple == 8 && rep[6].sourceHarmonics == 15 && rep[2].subRatio == 6 &&
			rep[2].interval == "two octaves and a fifth" && rep[0].interval == "an octave");
		p.bandwidth = 24;
		rep = ladderReport(p);
		CHECK(!rep[6].warning.empty()); // x8 keeps 3 harmonics
		for (const RungInfo &r : ladderReport(preset("Harmonic Ladder")))
			printf("P2-4 rung x%d: %d source harmonics, alias-free to %.0f Hz at 48 kHz, sub at %d:1 (%s)%s\n", r.multiple,
				r.sourceHarmonics, r.highestNoteHz, r.subRatio, r.interval.c_str(), r.warning.empty() ? "" : " - warning");
		// every layout generates with the right pitch multiples on its plateaus
		for (int L = LL_LADDER; L <= LL_SERIES; L++) {
			Profile q = preset("Harmonic Ladder");
			q.ladder = ladderLayout((LadderLayout)L, 6);
			q.y.assignments[0].steps = (int)q.ladder.size();
			Landscape l;
			CHECK(generate(q, seed, &l, nullptr));
			int wrong = 0;
			for (int y = 0; y < N; y++) {
				int r = (int)floor((double)y / (N - 1) * q.ladder.size());
				r = std::min(r, (int)q.ladder.size() - 1);
				wrong += analyseWave(l.wave(12, y)).pitchMultiple % q.ladder[r] != 0 ? 1 : 0;
			}
			CHECK(wrong == 0);
		}
	}
	// P2-6: smooth regions
	{
		Profile p = preset("Controlled Chaos");
		Landscape l;
		generate(p, seed, &l, nullptr);
		static Analysis an;
		analyse(l.samples, p.x, p.y, &an);
		std::vector<int> labels;
		std::vector<int> sizes = smoothRegions(an, 0.5, &labels);
		int total = 0;
		for (int s : sizes)
			total += s;
		CHECK(!sizes.empty() && total > 0);
		printf("P2-6 Controlled Chaos: %zu smooth regions (median-distance edges), %d cells\n", sizes.size(), total);
	}
}

int main(int argc, char **argv) {
	std::string evidence = argc > 1 ? argv[1] : "";
	std::string summary;
	const uint64_t seed = 0x0123456789ABCDEFull;

	// ---------------------------------------------------------------------------------------------------------------
	// Every preset: validates, generates, finite, within peak, deterministic; analysis
	printf("%-22s %8s %8s %8s %6s %6s %9s %s\n", "preset", "ms", "divers.", "coher.", "abrupt", "intent", "worstDip",
		"hash");
	for (const std::string &name : presetNames()) {
		Profile p = preset(name);
		CHECK(validate(p).empty());
		Landscape a, b;
		clock_t t0 = clock();
		std::vector<std::string> problems;
		bool ok = generate(p, seed, &a, &problems);
		double ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC;
		CHECK(ok);
		CHECK(generate(p, seed, &b, &problems));
		CHECK(a.samples == b.samples); // bit for bit
		bool finite = true;
		double peak = 0.0;
		for (float s : a.samples) {
			finite = finite && std::isfinite(s);
			peak = std::max(peak, (double)fabs(s));
		}
		CHECK(finite);
		CHECK(peak <= PEAK + 1e-6 && peak > 0.1);
		static Analysis an, an2;
		analyse(a.samples, p.x, p.y, &an);
		analyse(a.samples, p.x, p.y, &an2);
		CHECK(an.diversity == an2.diversity && an.coherence == an2.coherence && an.edges.size() == an2.edges.size());
		// no unintended abrupt transitions in any preset at its defaults
		if (!CHECK(an.abruptCount == 0))
			for (const Edge &e : an.edges)
				if (e.abrupt)
					printf("  %s: abrupt at %d,%d dir %d distance %.2f mag %.2f rms %.2f corr %.3f\n", name.c_str(), e.x,
						e.y, e.dir, e.distance, e.magnitudeDb, e.rmsDeltaDb, e.alignedCorrelation);
		if (an.worstDipDb < -20.0)
			for (const Edge &e : an.edges)
				if (e.crossfadeDipDb == an.worstDipDb)
					printf("  worst dip at %d,%d dir %d intentional %d\n", e.x, e.y, e.dir, e.intentional);
		printf("%-22s %8.1f %8.2f %8.3f %6d %6d %9.1f %s\n", name.c_str(), ms, an.diversity, an.coherence, an.abruptCount,
			an.intentionalCount, an.worstDipDb, seeds::toHex(a.hash()).c_str());
		char line[400];
		snprintf(line, sizeof line, "%s\tms=%.1f\tdiversity=%.3f\tcoherence=%.4f\tabrupt=%d\tintentional=%d\tworstDip=%.2f\thash=%s\tX: %s\tY: %s\n",
			name.c_str(), ms, an.diversity, an.coherence, an.abruptCount, an.intentionalCount, an.worstDipDb,
			seeds::toHex(a.hash()).c_str(), describeAxis(p.x).c_str(), describeAxis(p.y).c_str());
		summary += line;
		for (const std::string &n : a.notices)
			summary += "  notice: " + n + "\n";
		if (!evidence.empty()) {
			// every preset's landscape as exported PCM, appended in preset order (for the cross-platform comparison)
			FILE *pf = fopen((evidence + "/landscapes.pcm").c_str(), name == presetNames()[0] ? "wb" : "ab");
			if (pf) {
				std::vector<int16_t> pcm = qa::canonicalPcm(a.samples);
				fwrite(pcm.data(), 2, pcm.size(), pf);
				fclose(pf);
			}
			std::string slug;
			for (char c : name)
				slug += isalnum((unsigned char)c) ? (char)tolower(c) : '-';
			writeFile(evidence + "/" + slug + "-maps.csv", mapsCsv(an));
			writeFile(evidence + "/" + slug + "-edges.csv", edgesCsv(an));
			writeFile(evidence + "/" + slug + ".profile", saveProfile(p));
		}
	}

	// Seeded content changes with the seed; a seed-free field doesn't
	{
		Profile p = preset("Organic Evolution");
		Landscape a, b;
		generate(p, 1, &a, nullptr);
		generate(p, 2, &b, nullptr);
		CHECK(a.samples != b.samples);
		Profile q = preset("Analogue Morph");
		generate(q, 1, &a, nullptr);
		generate(q, 2, &b, nullptr);
		CHECK(a.samples == b.samples); // no seeded parameter in use: the field alone decides
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Bandwidth: nothing above the limit, including the nonlinear (16x rendered) presets
	for (const char *name : {"FM Matrix", "Neuro Matrix", "Controlled Chaos", "Vintage Digital", "Bristol Rollers"}) {
		Profile p = preset(name);
		p.bandwidth = 32;
		Landscape l;
		CHECK(generate(p, seed, &l, nullptr));
		double worst = 0.0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				worst = std::max(worst, maxAbove(l.wave(x, y), 32));
		if (!CHECK(worst < 1e-4))
			printf("  %s: %.3g above harmonic 32\n", name, worst);
		double alias = 0.0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				alias = std::max(alias, l.cells[x][y].alias);
		printf("bandwidth 32, %s: max level above harmonic 32 = %.2g; max 16x-render energy above harmonic 1024 = %.2g\n",
			name, worst, alias);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Topologies
	{
		Profile p = preset("Analogue Morph");
		p.x.topology = MIRRORED;
		Landscape l;
		generate(p, seed, &l, nullptr);
		bool mirrored = true;
		for (int y = 0; y < N; y++)
			for (int x = 0; x < N; x++)
				mirrored = mirrored && sameWave(l.wave(x, y), l.wave(N - 1 - x, y));
		CHECK(mirrored); // out and back: both ends (and every symmetric pair) the same wave

		p = preset("Analogue Morph");
		p.y.topology = CIRCULAR;
		generate(p, seed, &l, nullptr);
		static Analysis an;
		analyse(l.samples, p.x, p.y, &an);
		int wraps = 0;
		double wrapMax = 0.0;
		for (const Edge &e : an.edges)
			if (e.wrap) {
				wraps++;
				wrapMax = std::max(wrapMax, e.distance);
			}
		CHECK(wraps == N);
		CHECK(wrapMax <= an.maxDistance[DIR_Y] + 1e-9); // the wrap is no worse than any other Y step
		CHECK(an.abruptCount == 0);

		p = preset("Analogue Morph");
		p.x.topology = STEPPED;
		p.x.steps = 4;
		generate(p, seed, &l, nullptr);
		analyse(l.samples, p.x, p.y, &an);
		bool plateaus = true;
		for (int x = 0; x < N - 1; x++)
			if (!p.x.stepBoundary(x))
				plateaus = plateaus && sameWave(l.wave(x, 5), l.wave(x + 1, 5));
		CHECK(plateaus);
		CHECK(an.intentionalCount > 0);
		CHECK(an.abruptCount == 0); // the jumps are reported as intentional, not as defects
		// open: no wrap edges
		p = preset("Analogue Morph");
		generate(p, seed, &l, nullptr);
		analyse(l.samples, p.x, p.y, &an);
		int anyWrap = 0;
		for (const Edge &e : an.edges)
			anyWrap += e.wrap;
		CHECK(anyWrap == 0);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Negative control: a row of unrelated waves in a smooth landscape is found
	{
		Profile p = preset("Analogue Morph");
		Landscape l;
		generate(p, seed, &l, nullptr);
		uint64_t h = 99;
		for (int y = 0; y < N; y++) {
			float *w = l.wave(16, y);
			for (int i = 0; i < WAVE; i++)
				w[i] = (float)(0.9 * ((seeds::mix(seeds::absorb(h, (uint64_t)(y * WAVE + i))) >> 40) / 8388608.0 - 1.0));
		}
		static Analysis an;
		analyse(l.samples, p.x, p.y, &an);
		int onRow = 0, elsewhere = 0;
		for (const Edge &e : an.edges)
			if (e.abrupt && e.dir == DIR_X) {
				if (e.x == 15 || e.x == 16)
					onRow++;
				else
					elsewhere++;
			}
		CHECK(onRow >= N); // both sides of the row, most cells
		CHECK(elsewhere == 0);
		printf("negative control (noise row at x = 17): %d abrupt X edges at the row, %d elsewhere\n", onRow, elsewhere);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Closed forms
	{
		std::vector<float> s = sineWave(1, 0.0), inv = sineWave(1, M_PI), cosw = sineWave(1, M_PI / 2);
		CHECK(crossfadeDipDb(s.data(), inv.data()) <= -100.0);
		CHECK(fabs(crossfadeDipDb(s.data(), s.data())) < 1e-9);
		CHECK(fabs(crossfadeDipDb(s.data(), cosw.data()) - 10.0 * log10(0.5)) < 1e-6);
		CellFeatures f = analyseWave(sineWave(3, 0.3).data());
		CHECK(f.pitchMultiple == 3 && fabs(f.amp[3] - 0.8) < 1e-5 && fabs(f.ph[3] - 0.3) < 1e-5);
		std::vector<float> two(WAVE);
		for (int i = 0; i < WAVE; i++)
			two[i] = (float)(0.5 * sin(2 * M_PI * 2 * i / WAVE) + 0.3 * sin(2 * M_PI * 6 * i / WAVE));
		CHECK(analyseWave(two.data()).pitchMultiple == 2);
		CHECK(fabs(analyseWave(two.data()).centroid - (2 * 0.25 + 6 * 0.09) / 0.34) < 1e-6);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Laplace interpolation: two full columns of anchors give an exactly linear field (zero-gradient top and bottom)
	{
		std::vector<std::pair<int, int>> pos;
		for (int y = 0; y < N; y++)
			pos.push_back(std::make_pair(0, y));
		for (int y = 0; y < N; y++)
			pos.push_back(std::make_pair(N - 1, y));
		std::vector<std::vector<double>> W;
		laplaceWeights(pos, false, false, &W);
		double worst = 0.0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++) {
				double right = 0.0;
				for (int a = N; a < 2 * N; a++)
					right += W[a][x * N + y];
				worst = std::max(worst, fabs(right - (double)x / (N - 1)));
			}
		CHECK(worst < 1e-6);
		printf("Laplace: two anchor columns -> linear field, max error %.2g\n", worst);
		// weights sum to 1 and stay within 0..1 (maximum principle)
		pos = {{3, 4}, {20, 9}, {11, 28}};
		laplaceWeights(pos, true, false, &W);
		bool bounded = true;
		for (int c = 0; c < CELLS; c++) {
			double s = 0.0;
			for (size_t a = 0; a < W.size(); a++) {
				s += W[a][c];
				bounded = bounded && W[a][c] >= -1e-9 && W[a][c] <= 1.0 + 1e-9;
			}
			bounded = bounded && fabs(s - 1.0) < 1e-9;
		}
		CHECK(bounded);
		smoothWeights(pos, true, false, &W);
		bounded = true;
		for (int c = 0; c < CELLS; c++) {
			double s = 0.0;
			for (size_t a = 0; a < W.size(); a++) {
				s += W[a][c];
				bounded = bounded && W[a][c] >= 0.0 && W[a][c] <= 1.0;
			}
			bounded = bounded && fabs(s - 1.0) < 1e-9;
		}
		CHECK(bounded && W[1][20 * N + 9] == 1.0 && W[0][20 * N + 9] == 0.0);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Protected anchors
	{
		Profile p = preset("Analogue Morph");
		std::vector<float> saw(WAVE), sq = sineWave(1, 0.0), odd(WAVE);
		for (int i = 0; i < WAVE; i++) {
			saw[i] = (float)(0.7 * (2.0 * i / WAVE - 1.0));
			odd[i] = (float)(0.6 * sin(2 * M_PI * i / WAVE) + 0.2 * sin(2 * M_PI * 3 * i / WAVE + 1.0) +
				0.12345678 * sin(2 * M_PI * 7 * i / WAVE));
		}
		p.anchors.push_back(anchorAt(2, 3, saw, "saw"));
		p.anchors.push_back(anchorAt(29, 3, sq, "sine"));
		p.anchors.push_back(anchorAt(16, 28, odd, "odd"));
		Landscape l;
		CHECK(generate(p, seed, &l, nullptr));
		for (const Anchor &a : p.anchors)
			CHECK(sameWave(l.wave(a.x, a.y), a.wave.data()) && l.cells[a.x][a.y].anchor &&
				l.cells[a.x][a.y].amount == 0.f);
		// next to an anchor, the processing amount is small and the sound is close to the anchor's
		CHECK(l.cells[3][3].amount < 0.02f && l.cells[16][10].amount > 0.3f);
		static Analysis an;
		analyse(l.samples, p.x, p.y, &an);
		if (!CHECK(an.abruptCount == 0))
			for (const Edge &e : an.edges)
				if (e.abrupt)
					printf("  anchors: abrupt at %d,%d dir %d distance %.2f mag %.2f rms %.2f corr %.3f\n", e.x, e.y, e.dir,
						e.distance, e.magnitudeDb, e.rmsDeltaDb, e.alignedCorrelation);
		// staged on a card, the anchor's samples are exported unchanged (PCM equal)
		pak::CardImage card;
		AxisMapping m;
		StageOptions o;
		o.bank = 1;
		CHECK(stage(l, p, m, o, &card) == N);
		int f, w;
		m.toCard(16, 28, &f, &w);
		std::vector<float> got(card.slots[1][f].samples.begin() + (size_t)w * WAVE,
			card.slots[1][f].samples.begin() + (size_t)(w + 1) * WAVE);
		CHECK(qa::canonicalPcm(got) == qa::canonicalPcm(odd));
		// full source preservation: every cell is the anchors' interpolation; two identical anchors fill the grid
		Profile q;
		q.x.assignments.clear();
		q.y.assignments.clear();
		q.base[SOURCE_PRESERVE] = 1.f;
		q.anchors.push_back(anchorAt(0, 0, odd, "a"));
		q.anchors.push_back(anchorAt(31, 31, odd, "b"));
		CHECK(generate(q, seed, &l, nullptr));
		double worst = 0.0;
		for (int x = 0; x < N; x++)
			for (int y = 0; y < N; y++)
				for (int i = 0; i < WAVE; i++)
					worst = std::max(worst, (double)fabs(l.wave(x, y)[i] - odd[i]));
		CHECK(worst < 1e-5);
		printf("anchors: identical anchors with full preservation fill the grid to within %.2g\n", worst);
		// the Laplace option: a whole table along column x = 0 and another along x = 31 (exact for lines)
		Profile lp = preset("Analogue Morph");
		lp.interpolation = Profile::LAPLACE;
		lp.transition.mode = T_ORIGINAL; // P2-1's interpolation on its own
		lp.base[SOURCE_PRESERVE] = 1.f;
		for (int y = 0; y < N; y++) {
			lp.anchors.push_back(anchorAt(0, y, sineWave(1, 0.0, 0.5), "left"));
			lp.anchors.push_back(anchorAt(N - 1, y, sineWave(1, 0.0, 0.9), "right"));
		}
		CHECK(generate(lp, seed, &l, nullptr));
		// power interpolation: each harmonic's power is linear across the grid
		double lerr = 0.0;
		for (int x = 0; x < N; x++) {
			double want = 0.25 + (0.81 - 0.25) * x / (N - 1);
			double a = analyseWave(l.wave(x, 9)).amp[1];
			lerr = std::max(lerr, fabs(a * a - want));
		}
		CHECK(lerr < 1e-5);
		// many different anchors don't cancel each other: energy stays between theirs
		Profile many = preset("Analogue Morph");
		many.transition.mode = T_ORIGINAL;
		many.base[SOURCE_PRESERVE] = 1.f;
		for (int x = 0; x < N; x++)
			many.anchors.push_back(anchorAt(x, 0, sineWave(1 + x % 7, 0.3 * x, 0.6), "row"));
		CHECK(generate(many, seed, &l, nullptr));
		double rmsFar = analyseWave(l.wave(16, 31)).rmsDb, rmsAnchor = analyseWave(l.wave(16, 0)).rmsDb;
		CHECK(rmsFar > rmsAnchor - 6.0 && rmsFar < rmsAnchor + 1.0); // within the clip guard's reduction
		printf("anchors: a row of 32 different anchors; far from them the level is %.2f dB (anchors %.2f dB)\n", rmsFar,
			rmsAnchor);
		// anchors that clash are refused
		Profile bad = p;
		bad.anchors.push_back(anchorAt(2, 3, sq, "clash"));
		bad.anchors.push_back(anchorAt(40, 3, sq, "outside"));
		std::vector<std::string> problems;
		CHECK(!generate(bad, seed, &l, &problems) && problems.size() == 2);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Physical axis mapping and staging
	{
		Profile p = preset("Dark Reese Evolution");
		Landscape l;
		generate(p, seed, &l, nullptr);
		pak::CardImage a, b;
		AxisMapping xf, yf;
		yf.xSelectsFile = false;
		StageOptions o;
		o.bank = 2;
		o.pack = "XYTEST";
		stage(l, p, xf, o, &a);
		stage(l, p, yf, o, &b);
		bool transposed = true;
		for (int f = 0; f < N; f++)
			for (int w = 0; w < N; w++)
				transposed = transposed &&
					memcmp(&a.slots[2][f].samples[(size_t)w * WAVE], &b.slots[2][w].samples[(size_t)f * WAVE],
						WAVE * sizeof(float)) == 0;
		CHECK(transposed);
		CHECK(a.pack[2] == "XYTEST" && a.slots[2][0].waveCount == N && a.slots[2][0].provenance.find("xy=1") == 0);
		CHECK(a.slots[2][0].provenance.find("unverified") != std::string::npos);
		// reading the card back through the same mapping gives the landscape again, for every mapping
		for (int mode = 0; mode < 8; mode++) {
			AxisMapping m;
			m.xSelectsFile = mode & 1;
			m.reverseFile = (mode & 2) != 0;
			m.reverseWave = (mode & 4) != 0;
			pak::CardImage c;
			stage(l, p, m, o, &c);
			std::vector<float> back;
			bool present[N][N];
			fromCard(c, 2, m, &back, present);
			CHECK(back == l.samples && present[0][0] && present[31][31]);
		}
		// locked files are left as they were
		pak::CardImage c;
		c.slots[2][5].filled = true;
		c.slots[2][5].name = "Mine";
		c.slots[2][5].samples.assign(N * WAVE, 0.25f);
		StageOptions lo = o;
		lo.locked[5] = true;
		CHECK(stage(l, p, xf, lo, &c) == N - 1);
		CHECK(c.slots[2][5].name == "Mine" && c.slots[2][5].samples[100] == 0.25f);
		// a transaction commits the staged bank and undoes it
		pak::CardImage live;
		live.slots[0][0].filled = true;
		live.slots[0][0].samples.assign(N * WAVE, 0.1f);
		pak::Transaction t(live);
		pak::CardImage staged = live;
		StageOptions so;
		so.bank = 0;
		stage(l, p, xf, so, &staged);
		std::string err;
		uint64_t before = live.fingerprint();
		CHECK(t.commit(live, staged, &err) && live.fingerprint() == staged.fingerprint());
		CHECK(t.undo(live, &err) && live.fingerprint() == before);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Harmonic ladder: plateaus on the ladder's rungs have that pitch multiple; rung energy loss is reported
	{
		Profile p = preset("Harmonic Ladder");
		p.base[ROLLOFF] = 0.f; // bright and flat: the x8 rung can't hold it
		p.base[TILT] = 3.f;
		Landscape l;
		CHECK(generate(p, seed, &l, nullptr));
		int rungs[7] = {1, 2, 3, 4, 5, 6, 8}, wrong = 0, tested = 0;
		for (int y = 0; y < N; y++) {
			int q = (int)floor((double)y / (N - 1) * 7);
			if (q > 6)
				q = 6;
			for (int x = 0; x < N; x++) {
				tested++;
				if (analyseWave(l.wave(x, y)).pitchMultiple != rungs[q])
					wrong++;
			}
		}
		CHECK(wrong == 0);
		printf("harmonic ladder: %d cells checked, %d with the wrong pitch multiple\n", tested, wrong);
		bool notice = false;
		for (const std::string &n : l.notices)
			notice = notice || n.find("x8") != std::string::npos;
		CHECK(notice); // a saw at x8 keeps only 15 of its harmonics
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Profile text: round trip (bit-identical landscape), corruption and truncation refused
	{
		Profile p = preset("Warm Atmospheric");
		p.x.assignments[0].reversed = true;
		p.x.assignments[0].curve = S_CURVE;
		p.x.assignments[0].shape = 4.1234567f;
		p.anchors.push_back(anchorAt(7, 9, sineWave(2, 0.5, 0.33333334), "Editor wave 3"));
		std::string text = saveProfile(p);
		Profile q;
		std::string err;
		CHECK(loadProfile(text, &q, &err));
		CHECK(saveProfile(q) == text);
		Landscape a, b;
		generate(p, seed, &a, nullptr);
		generate(q, seed, &b, nullptr);
		CHECK(a.samples == b.samples);
		std::string bad = text;
		size_t at = bad.find("anchor-wave ") + 20;
		bad[at] = bad[at] == '0' ? '1' : '0';
		CHECK(!loadProfile(bad, &q, &err) && err.find("corrupted") != std::string::npos);
		CHECK(!loadProfile(text.substr(0, text.size() / 2), &q, &err));
		CHECK(!loadProfile("hello\n", &q, &err));
	}

	responseNine(evidence);
	milestones3to6(evidence);
	if (!evidence.empty())
		writeFile(evidence + "/presets.txt", summary);
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
