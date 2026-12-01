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
		Analysis an, an2;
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
		Analysis an;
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
		Analysis an;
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
		Analysis an;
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

	if (!evidence.empty())
		writeFile(evidence + "/presets.txt", summary);
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
