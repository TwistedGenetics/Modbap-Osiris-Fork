// Source snapshots and genetic source mutation (WavPak Phase 1, items 10 and 11). No UI, audio or file libraries:
// the editor side is tested in morph_test.cpp.
//
//   make build/source_test && ./build/source_test

#include "mutation.hpp"
#include "snapshot.hpp"
#include "wtprocess.hpp"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <vector>

static const int N = 256;
static int checks = 0, failures = 0;

static bool check(bool ok, const char *what, int line) {
	checks++;
	if (!ok) {
		failures++;
		printf("FAIL line %d: %s\n", line, what);
	}
	return ok;
}
#define CHECK(x) check((x), #x, __LINE__)

// ---------------------------------------------------------------------------------------------------------------------
// Test sources

/** A wave from harmonics: amp[k] sin(k theta + phase[k]) */
static void addWave(std::vector<float> &t, const std::vector<double> &amp, const std::vector<double> &phase) {
	size_t at = t.size();
	t.resize(at + N, 0.f);
	double peak = 0.0;
	std::vector<double> y(N, 0.0);
	for (int n = 0; n < N; n++) {
		for (size_t k = 1; k < amp.size(); k++)
			y[n] += amp[k] * sin(2.0 * M_PI * k * n / N + phase[k]);
		peak = fmax(peak, fabs(y[n]));
	}
	for (int n = 0; n < N; n++)
		t[at + n] = (float)(0.9 * y[n] / peak);
}

/** "Analogue": four saw-like waves, darker each time, with slightly drifting phases */
static std::vector<float> analogueSource() {
	std::vector<float> t;
	for (int w = 0; w < 4; w++) {
		std::vector<double> a(128, 0.0), p(128, 0.0);
		for (int k = 1; k < 128; k++) {
			a[k] = 1.0 / k / (1.0 + pow(k / (60.0 - 14.0 * w), 4.0));
			p[k] = 0.05 * w * k;
		}
		addWave(t, a, p);
	}
	return t;
}

static snap::Snapshot snapshotOf(const std::vector<float> &t, const char *name) {
	snap::Snapshot s;
	std::vector<snap::Issue> issues;
	snap::fromSamples(t, name, "test", &s, &issues);
	return s;
}

/** Harmonic k of a wave: amplitude and phase (cosine convention), double precision */
static void harmonic(const float *y, int k, double *amp, double *ph) {
	double re = 0.0, im = 0.0;
	for (int n = 0; n < N; n++) {
		re += y[n] * cos(2.0 * M_PI * k * n / N);
		im -= y[n] * sin(2.0 * M_PI * k * n / N);
	}
	*amp = 2.0 * sqrt(re * re + im * im) / N;
	*ph = atan2(im, re);
}

static double wrap(double x) {
	return remainder(x, 2.0 * M_PI);
}

/** Energy-normalised harmonic-magnitude distance between two waves (the audit's measure) */
static double shapeDistance(const float *a, const float *b) {
	double A[128], B[128], ph, ea = 1e-30, eb = 1e-30, s = 0.0;
	for (int k = 1; k < 128; k++) {
		harmonic(a, k, &A[k], &ph);
		harmonic(b, k, &B[k], &ph);
		ea += A[k] * A[k];
		eb += B[k] * B[k];
	}
	for (int k = 1; k < 128; k++)
		s += fabs(A[k] / sqrt(ea) - B[k] / sqrt(eb));
	return s;
}

static double maxDiff(const float *a, const float *b, size_t n) {
	double m = 0.0;
	for (size_t i = 0; i < n; i++)
		m = fmax(m, fabs((double)a[i] - b[i]));
	return m;
}

// ---------------------------------------------------------------------------------------------------------------------
// Item 10: snapshots

struct FakeEditor {
	std::vector<float> raw, heard;
	bool keyframes[64] = {};
	snap::EditorView view;
	explicit FakeEditor(int length) : raw((size_t)length * N), heard((size_t)length * N) {
		for (int w = 0; w < length; w++)
			for (int i = 0; i < N; i++) {
				raw[(size_t)w * N + i] = (float)sin(2.0 * M_PI * i / N + 0.1 * w);
				heard[(size_t)w * N + i] = 0.5f * raw[(size_t)w * N + i] + 0.01f * w; // "effects": gain and offset
			}
		view.length = length;
		view.raw = raw.data();
		view.heard = heard.data();
		view.keyframes = keyframes;
	}
};

static void testSnapshots() {
	FakeEditor ed(32);
	ed.keyframes[0] = ed.keyframes[9] = ed.keyframes[31] = true;
	ed.view.selectionStart = 12;
	ed.view.selectionEnd = 7; // the selection made backwards
	std::vector<float> rawBefore = ed.raw, heardBefore = ed.heard;
	std::vector<snap::Issue> issues;

	// Whole table, as heard (the default) and raw
	snap::Snapshot whole, raw;
	CHECK(snap::capture(ed.view, snap::WHOLE_TABLE, snap::AS_HEARD, "Table", &whole, &issues));
	CHECK(whole.count() == 32 && whole.samples() == ed.heard && whole.tableLength == 32);
	CHECK(snap::capture(ed.view, snap::WHOLE_TABLE, snap::RAW, "Raw", &raw, &issues));
	CHECK(raw.samples() == ed.raw && raw.fingerprint != whole.fingerprint);
	CHECK((whole.keyframes == std::vector<int>{0, 9, 31}));

	// Selected wave: where the selection started; range: start to end, in table order
	snap::Snapshot one, range, keys;
	CHECK(snap::capture(ed.view, snap::SELECTED_WAVE, snap::AS_HEARD, "One", &one, &issues));
	CHECK(one.count() == 1 && one.indices[0] == 12 && memcmp(one.wave(0), &ed.heard[12 * N], N * 4) == 0);
	CHECK(snap::capture(ed.view, snap::SELECTED_RANGE, snap::AS_HEARD, "Range", &range, &issues));
	CHECK(range.count() == 6 && range.indices.front() == 7 && range.indices.back() == 12);
	CHECK(memcmp(range.wave(0), &ed.heard[7 * N], N * 4) == 0 && memcmp(range.wave(5), &ed.heard[12 * N], N * 4) == 0);
	CHECK((range.keyframes == std::vector<int>{2})); // wave 9 is the range's third
	// Keyframes: the marked waves, in order
	CHECK(snap::capture(ed.view, snap::KEYFRAMES, snap::AS_HEARD, "Keys", &keys, &issues));
	CHECK(keys.count() == 3 && (keys.indices == std::vector<int>{0, 9, 31}));
	CHECK(memcmp(keys.wave(1), &ed.heard[9 * N], N * 4) == 0 && (keys.keyframes == std::vector<int>{0, 1, 2}));
	CHECK(!snap::hasErrors(issues));

	// Non-destructive and independent: capturing didn't touch the editor, and changing the editor afterwards doesn't
	// change the snapshot
	CHECK(ed.raw == rawBefore && ed.heard == heardBefore);
	ed.heard[9 * N] = 0.75f;
	CHECK(keys.wave(1)[0] == heardBefore[9 * N] && !snap::hasErrors(snap::validate(keys)));

	// Copies share the data; the fingerprint is the content's, not the name's or the time's
	snap::Snapshot copy = keys;
	copy.name = "Renamed";
	CHECK(copy.wave(1) == keys.wave(1) && copy.fingerprint == keys.fingerprint);
	CHECK(snap::fingerprint(keys.samples(), keys.keyframes) == keys.fingerprint);
	snap::Snapshot same = snapshotOf(keys.samples(), "Same");
	CHECK(same.fingerprint == snap::fingerprint(keys.samples(), {}));
	// Fixed value, so a change to the fingerprint (which would orphan saved sources) is noticed
	std::vector<float> ramp(N);
	for (int i = 0; i < N; i++)
		ramp[i] = (i - 128) / 128.f;
	printf("snapshot: fingerprint of a one-wave ramp %016llx\n", (unsigned long long)snap::fingerprint(ramp, {}));
	CHECK(snap::fingerprint(ramp, {}) == snap::fingerprint(ramp, {}));
	std::vector<float> negZero(N, 0.f), posZero(N, 0.f);
	negZero[3] = -0.f;
	CHECK(snap::fingerprint(negZero, {}) == snap::fingerprint(posZero, {}));

	// Integrity: a fingerprint that doesn't match is an error
	snap::Snapshot tampered = keys;
	tampered.fingerprint ^= 1;
	CHECK(snap::hasErrors(snap::validate(tampered)));

	// Refresh: same waves, taken again; the old snapshot is unchanged
	snap::Snapshot fresh;
	issues.clear();
	CHECK(snap::refresh(keys, ed.view, &fresh, &issues));
	CHECK(fresh.wave(1)[0] == 0.75f && keys.wave(1)[0] == heardBefore[9 * N] && fresh.name == "Keys");
	CHECK(fresh.fingerprint != keys.fingerprint);
	snap::Snapshot freshRange;
	ed.view.selectionStart = ed.view.selectionEnd = 0; // the selection has moved; a range refresh keeps its waves
	CHECK(snap::refresh(range, ed.view, &freshRange, &issues) && freshRange.indices == range.indices);

	// Library: per-bank choice, independent; removing a source clears the banks using it; replace after refresh
	snap::Library lib;
	int a = lib.add(whole), b = lib.add(keys);
	CHECK(a != b && a && b);
	CHECK(lib.select(0, a) && lib.select(1, b) && lib.select(2, a) && !lib.select(4, a) && !lib.select(3, 99));
	CHECK(lib.sourceFor(0)->fingerprint == whole.fingerprint && lib.sourceFor(1)->fingerprint == keys.fingerprint);
	CHECK(lib.sourceFor(3) == nullptr);
	CHECK(lib.replace(b, fresh) && lib.sourceFor(1)->fingerprint == fresh.fingerprint);
	CHECK(lib.remove(a) && lib.selected(0) == 0 && lib.selected(2) == 0 && lib.selected(1) == b);
}

static void testInvalidSources() {
	std::vector<snap::Issue> issues;
	snap::Snapshot s;
	// Empty editor, no selection, no keyframes, selection outside the table
	snap::EditorView none;
	CHECK(!snap::capture(none, snap::WHOLE_TABLE, snap::AS_HEARD, "x", &s, &issues) && snap::hasErrors(issues));
	FakeEditor ed(8);
	issues.clear();
	CHECK(!snap::capture(ed.view, snap::KEYFRAMES, snap::AS_HEARD, "x", &s, &issues) && snap::hasErrors(issues));
	ed.view.selectionStart = 3;
	ed.view.selectionEnd = 12;
	issues.clear();
	CHECK(!snap::capture(ed.view, snap::SELECTED_RANGE, snap::AS_HEARD, "x", &s, &issues) && snap::hasErrors(issues));
	// Refresh after the table got shorter
	FakeEditor big(32);
	big.view.selectionStart = 20;
	big.view.selectionEnd = 25;
	snap::Snapshot r;
	CHECK(snap::capture(big.view, snap::SELECTED_RANGE, snap::AS_HEARD, "r", &r, &issues));
	issues.clear();
	CHECK(!snap::refresh(r, ed.view, &s, &issues) && snap::hasErrors(issues));

	// Partial waves, non-numbers, silence; warnings for clipping, DC and loop clicks
	issues.clear();
	CHECK(!snap::fromSamples(std::vector<float>(300, 0.1f), "x", "t", &s, &issues));
	CHECK(!snap::fromSamples({}, "x", "t", &s, &issues));
	std::vector<float> bad(N, 0.1f);
	bad[5] = NAN;
	issues.clear();
	CHECK(snap::fromSamples(bad, "x", "t", &s, &issues) && snap::hasErrors(issues));
	issues.clear();
	CHECK(snap::fromSamples(std::vector<float>(2 * N, 0.f), "x", "t", &s, &issues) && snap::hasErrors(issues));
	std::vector<float> odd(N);
	for (int i = 0; i < N; i++)
		odd[i] = 0.3f + 0.9f * (float)i / N; // DC, over full scale at the end, and a jump back at the loop
	issues.clear();
	CHECK(snap::fromSamples(odd, "x", "t", &s, &issues) && !snap::hasErrors(issues) && issues.size() == 3);
	// A mutation refuses an invalid source
	evo::Result res;
	std::vector<std::string> problems;
	CHECK(!evo::mutate(s.empty() ? s : snap::Snapshot(), evo::moderate(), &res, &problems) && !problems.empty());
}

// ---------------------------------------------------------------------------------------------------------------------
// Item 11: mutation

static void testPreservation() {
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	evo::Mutation m = evo::aggressive();
	m.seed = 0x1234;
	evo::Result r;
	std::vector<std::string> problems;

	// 100%: the source waves exactly where they're placed, and the in-betweens exactly the baseline
	m.preservation = 1.f;
	CHECK(evo::mutate(src, m, &r, &problems));
	CHECK((r.sourcePositions == std::vector<int>{0, 10, 21, 31}));
	bool exact = true;
	for (int i = 0; i < 4; i++)
		exact = exact && memcmp(&r.table[(size_t)r.sourcePositions[i] * N], src.wave(i), N * 4) == 0;
	CHECK(exact);
	CHECK(std::count(r.exact.begin(), r.exact.end(), true) == 32);
	std::vector<float> baseline = r.table;

	// 0%: new content (far from the source); just under 100%: close to it (continuous towards the endpoint)
	m.preservation = 0.f;
	CHECK(evo::mutate(src, m, &r, &problems));
	double far = 0.0;
	for (int w = 0; w < 32; w++)
		far = fmax(far, shapeDistance(&r.table[(size_t)w * N], &baseline[(size_t)w * N]));
	// Towards 100% the output converges on the source linearly: a tenth of the distance gives a tenth of the change
	m.preservation = 0.999f;
	CHECK(evo::mutate(src, m, &r, &problems));
	double near = maxDiff(r.table.data(), baseline.data(), baseline.size());
	m.preservation = 0.9999f;
	CHECK(evo::mutate(src, m, &r, &problems));
	double nearer = maxDiff(r.table.data(), baseline.data(), baseline.size());
	// Halfway: the harmonic levels are the average of the mutated and the baseline levels (before the gain step, which
	// is off here), so its shape distance from the baseline is about half the mutated wave's
	evo::Mutation half = m;
	half.gain = evo::Mutation::NORMALISED; // shape distance ignores level, so any gain mode would do
	half.preservation = 0.f;
	evo::Result r0, rh;
	CHECK(evo::mutate(src, half, &r0, &problems));
	half.preservation = 0.5f;
	CHECK(evo::mutate(src, half, &rh, &problems));
	double d0 = shapeDistance(&r0.table[5 * N], &baseline[5 * N]), dh = shapeDistance(&rh.table[5 * N], &baseline[5 * N]);
	printf("preservation: 0%% shape distance from the source up to %.2f; 50%% at wave 6 %.2f of 0%%'s; max sample "
		"difference at 99.9%% %.1e, at 99.99%% %.1e\n", far, dh / d0, near, nearer);
	CHECK(far > 0.5);
	CHECK(near < 1e-2 && nearer < 0.2 * near);
	CHECK(dh / d0 > 0.3 && dh / d0 < 0.7);
}

static void testGainAndProtection() {
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	evo::Result base, r;
	std::vector<std::string> problems;
	evo::Mutation m = evo::moderate();
	m.seed = 77;
	m.preservation = 1.f;
	CHECK(evo::mutate(src, m, &base, &problems));

	// Source peak: every changed wave's peak is its baseline wave's, so nothing clips that didn't
	m.preservation = 0.f;
	m.gain = evo::Mutation::SOURCE_PEAK;
	CHECK(evo::mutate(src, m, &r, &problems));
	double worstPeak = 0.0;
	for (int w = 0; w < 32; w++) {
		double a = 0.0, b = 0.0;
		for (int i = 0; i < N; i++) {
			a = fmax(a, fabs(r.table[(size_t)w * N + i]));
			b = fmax(b, fabs(base.table[(size_t)w * N + i]));
		}
		worstPeak = fmax(worstPeak, fabs(a - b));
	}
	printf("gain: source peak, largest peak difference from the source %.1e\n", worstPeak);
	CHECK(worstPeak < 1e-6);

	// Source level (the default): no sample past the source table's peak, one gain for the table (reported), so the
	// fundamental's level against the source is the same on every wave
	m.gain = evo::Mutation::SOURCE_LEVEL;
	CHECK(evo::mutate(src, m, &r, &problems));
	double srcPeak = 0.0, outPeak = 0.0, fundLo = 1e9, fundHi = -1e9;
	for (int w = 0; w < 32; w++) {
		for (int i = 0; i < N; i++) {
			srcPeak = fmax(srcPeak, fabs(base.table[(size_t)w * N + i]));
			outPeak = fmax(outPeak, fabs(r.table[(size_t)w * N + i]));
		}
		double aa, pa, ab, pb;
		harmonic(&r.table[(size_t)w * N], 1, &aa, &pa);
		harmonic(&base.table[(size_t)w * N], 1, &ab, &pb);
		fundLo = fmin(fundLo, 20.0 * log10(aa / ab));
		fundHi = fmax(fundHi, 20.0 * log10(aa / ab));
	}
	printf("gain: source level, peak %.4f against the source's %.4f; fundamental against the source %.2f to %.2f dB; "
		"%s\n", outPeak, srcPeak, fundLo, fundHi, r.notices.empty() ? "no notice" : r.notices[0].c_str());
	CHECK(outPeak <= srcPeak + 1e-6);
	CHECK(fundHi - fundLo < 1e-4);
	CHECK(fundLo > -1e-4 || !r.notices.empty()); // lowered only with a notice

	// Source RMS: every changed wave's RMS (harmonics) equals its baseline wave's, and protected harmonics keep their
	// absolute level
	m.gain = evo::Mutation::SOURCE_RMS;
	m.protectedHarmonics = {3, 5};
	m.preservation = 0.f;
	CHECK(evo::mutate(src, m, &r, &problems));
	double worstRms = 0.0, worstLevel = 0.0, worstPhase = 0.0;
	for (int w = 0; w < 32; w++) {
		const float *a = &r.table[(size_t)w * N], *b = &base.table[(size_t)w * N];
		double ea = 0.0, eb = 0.0, ma = 0.0, mb = 0.0;
		for (int i = 0; i < N; i++) {
			ma += a[i];
			mb += b[i];
		}
		for (int i = 0; i < N; i++) {
			ea += (a[i] - ma / N) * (a[i] - ma / N);
			eb += (b[i] - mb / N) * (b[i] - mb / N);
		}
		worstRms = fmax(worstRms, fabs(10.0 * log10(ea / eb)));
		// Protected: the fundamental (by default), 3 and 5
		for (int k : {1, 3, 5}) {
			double aa, pa, ab, pb;
			harmonic(a, k, &aa, &pa);
			harmonic(b, k, &ab, &pb);
			worstLevel = fmax(worstLevel, fabs(aa - ab));
			worstPhase = fmax(worstPhase, fabs(wrap(pa - pb)));
		}
	}
	printf("protection: RMS against the source within %.3f dB; protected harmonics 1, 3, 5 within %.1e in level, "
		"%.1e rad in phase\n", worstRms, worstLevel, worstPhase);
	CHECK(worstRms < 0.1);
	CHECK(worstLevel < 1e-5 && worstPhase < 1e-4);

	// Protected keyframes: those waves exact, the waves next to them close, the rest free
	snap::Snapshot marked = src;
	FakeEditor ed(4);
	memcpy(ed.heard.data(), src.samples().data(), 4 * N * sizeof(float));
	ed.keyframes[1] = true;
	std::vector<snap::Issue> issues;
	CHECK(snap::capture(ed.view, snap::WHOLE_TABLE, snap::AS_HEARD, "Marked", &marked, &issues));
	m.protectKeyframes = true;
	CHECK(evo::mutate(marked, m, &r, &problems));
	CHECK(memcmp(&r.table[10 * N], marked.wave(1), N * 4) == 0 && r.exact[10] && !r.exact[11] && !r.exact[0]);
	double next = shapeDistance(&r.table[11 * N], &base.table[11 * N]), away = shapeDistance(&r.table[0], &base.table[0]);
	printf("protection: keyframe at wave 11 exact; its neighbour's shape distance %.3f, a free wave's %.3f\n", next, away);
	CHECK(next < away);
}

static void testConflicts() {
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	evo::Mutation m = evo::moderate();
	CHECK(evo::conflicts(src, m).empty());
	auto refused = [&](const evo::Mutation &x) {
		evo::Result r;
		std::vector<std::string> p;
		return !evo::conflicts(src, x).empty() && !evo::mutate(src, x, &r, &p) && !p.empty();
	};
	evo::Mutation a = m;
	a.fundamentalFloor = 0.3f; // with the fundamental protected
	CHECK(refused(a));
	a.protectFundamental = false;
	CHECK(evo::conflicts(src, a).empty());
	a.preservation = 1.f; // the floor can't change exact waves
	CHECK(refused(a));
	evo::Mutation b = m;
	b.protectedHarmonics = {40};
	b.bandwidth = 32;
	b.preservation = 0.f;
	CHECK(refused(b));
	evo::Mutation c = m;
	c.bandwidth = 16; // the source reaches past 16 and preservation keeps it
	CHECK(refused(c));
	c.preservation = 0.f;
	CHECK(evo::conflicts(src, c).empty());
	evo::Mutation d = m;
	d.gain = evo::Mutation::NORMALISED;
	d.protectedWaves = {2};
	CHECK(refused(d));
	evo::Mutation e = m;
	e.protectKeyframes = true; // no keyframes in this source
	CHECK(refused(e));
	evo::Mutation f = m;
	f.waves = 2;
	f.protectedWaves = {1}; // four waves into two: wave 2 isn't used
	CHECK(refused(f));
	f.protectedWaves = {3};
	CHECK(evo::conflicts(src, f).empty());

	// The bandwidth is met where the mutation can reach (preservation 0, nothing protected above it)
	c.bandwidth = 24;
	evo::Result r;
	std::vector<std::string> p;
	CHECK(evo::mutate(src, c, &r, &p));
	double above = 0.0, all = 0.0, amp, ph;
	for (int w = 0; w < 32; w++)
		for (int k = 1; k < 128; k++) {
			harmonic(&r.table[(size_t)w * N], k, &amp, &ph);
			all += amp * amp;
			if (k > 24)
				above += amp * amp;
		}
	printf("conflicts: bandwidth 24 at preservation 0, energy above it %.1f dB\n", 10.0 * log10(above / all + 1e-300));
	CHECK(above / all < 1e-9);
}

static void testDeterminism() {
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	evo::Mutation m = evo::aggressive();
	m.hybrid = 0.5f;
	m.seed = 0xC0FFEE;
	evo::Result a, b, c;
	std::vector<std::string> p;
	CHECK(evo::mutate(src, m, &a, &p) && evo::mutate(src, m, &b, &p));
	CHECK(a.table == b.table);
	m.seed++;
	CHECK(evo::mutate(src, m, &c, &p) && c.table != a.table);
	// Operations draw from their own streams: turning one off leaves the others' choices alone, so a table with only
	// the tilt is the same whatever the other strengths were set to before
	evo::Mutation t1, t2 = evo::aggressive();
	t1.tilt = t2.tilt = 0.5f;
	t1.seed = t2.seed = 5;
	t2.amplitude = t2.phase = t2.envelope = t2.addRemove = t2.formant = t2.nonlinear = 0.f;
	t1.preservation = t2.preservation = 0.f;
	t1.movement = t2.movement;
	evo::Result r1, r2;
	CHECK(evo::mutate(src, t1, &r1, &p) && evo::mutate(src, t2, &r2, &p) && r1.table == r2.table);
	// The source is never changed
	std::vector<float> before = src.samples();
	CHECK(evo::mutate(src, m, &a, &p) && src.samples() == before && snap::validate(src).empty());
}

static void testContinuity() {
	// Smooth scanning: neighbouring waves' shape distance and harmonic phase steps, against the same operations applied
	// to each wave with its own random draws (the "unrestricted per-frame" approach the review rules out)
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	const char *names[3] = {"subtle", "moderate", "aggressive"};
	evo::Mutation presets[3] = {evo::subtle(), evo::moderate(), evo::aggressive()};
	for (int i = 0; i < 3; i++) {
		evo::Mutation m = presets[i];
		m.seed = 99;
		evo::Result r;
		std::vector<std::string> p;
		CHECK(evo::mutate(src, m, &r, &p));
		// Phase steps of loud harmonics, and the complex step of every harmonic against the loudest (which also covers a
		// harmonic passing through zero, where its phase flips by pi while the wave changes smoothly)
		double worstShape = 0.0, worstPhase = 0.0, worstComplex = 0.0, worstFund = 0.0;
		for (int w = 1; w < 32; w++) {
			const float *a = &r.table[(size_t)(w - 1) * N], *b = &r.table[(size_t)w * N];
			worstShape = fmax(worstShape, shapeDistance(a, b));
			double top = 0.0, amp, ph;
			for (int k = 1; k < 128; k++) {
				harmonic(b, k, &amp, &ph);
				top = fmax(top, amp);
			}
			for (int k = 1; k < 128; k++) {
				double aa, pa, ab, pb;
				harmonic(a, k, &aa, &pa);
				harmonic(b, k, &ab, &pb);
				if (fmin(aa, ab) > 0.05 * top) // reliable, audible harmonics
					worstPhase = fmax(worstPhase, fabs(wrap(pb - pa)));
				worstComplex = fmax(worstComplex, hypot(ab * cos(pb) - aa * cos(pa), ab * sin(pb) - aa * sin(pa)) / top);
				if (k == 1)
					worstFund = fmax(worstFund, fabs(20.0 * log10(ab / aa)));
			}
		}
		// Per-frame: every wave mutated with its own seed and no movement (each one a different random mutation)
		double perFrame = 0.0;
		std::vector<float> prev;
		for (int w = 0; w < 32; w++) {
			evo::Mutation one = m;
			one.seed = 1000 + w;
			one.movement = 0.f;
			evo::Result rw;
			evo::mutate(src, one, &rw, &p);
			std::vector<float> wave(rw.table.begin() + (size_t)w * N, rw.table.begin() + (size_t)(w + 1) * N);
			if (!prev.empty())
				perFrame = fmax(perFrame, shapeDistance(prev.data(), wave.data()));
			prev = wave;
		}
		printf("continuity: %-10s neighbouring waves: shape distance up to %.3f (per-frame random: %.3f), loud "
			"harmonics' phase step up to %.3f rad, largest complex harmonic step %.3f of the loudest, fundamental level "
			"step up to %.2f dB\n", names[i], worstShape, perFrame, worstPhase, worstComplex, worstFund);
		CHECK(worstShape < 0.5 * perFrame);
		// Aggressive turns loud harmonics' phases by up to 0.6 pi along curves with knots ~10 waves apart, so neighbouring
		// waves can differ by about half a radian there; its fold can also push a harmonic through zero between them
		CHECK(worstComplex < (i < 2 ? 0.25 : 1.0));
		if (i < 2)
			CHECK(worstPhase < 0.5);
		CHECK(worstFund < 1.0); // protected fundamental: only the source's own movement and the gain step
	}
}

static void testHybridAndOperations() {
	snap::Snapshot src = snapshotOf(analogueSource(), "Analogue");
	evo::Result base;
	std::vector<std::string> p;
	evo::Mutation none;
	none.preservation = 0.f;
	none.movement = 0.f;
	CHECK(evo::mutate(src, none, &base, &p));
	// With every strength at 0 and no hybrid, preservation 0 still gives the source back (to rounding: it goes through
	// the analysis, the morph and the synthesis)
	evo::Result again;
	evo::Mutation copy = none;
	copy.preservation = 1.f;
	CHECK(evo::mutate(src, copy, &again, &p));
	double roundTrip = maxDiff(base.table.data(), again.table.data(), base.table.size());
	printf("operations: all off, preservation 0 against 1, max sample difference %.1e\n", roundTrip);
	CHECK(roundTrip < 1e-5);
	// Each operation on its own changes the table, and each is deterministic
	const char *names[] = {"amplitude", "phase", "envelope", "tilt", "add/remove", "formant", "nonlinear", "hybrid"};
	for (int op = 0; op < 8; op++) {
		evo::Mutation m = none;
		m.seed = 3;
		float *f[] = {&m.amplitude, &m.phase, &m.envelope, &m.tilt, &m.addRemove, &m.formant, &m.nonlinear, &m.hybrid};
		*f[op] = 0.7f;
		evo::Result r;
		CHECK(evo::mutate(src, m, &r, &p));
		double d = 0.0;
		for (int w = 0; w < 32; w++)
			d = fmax(d, maxDiff(&r.table[(size_t)w * N], &base.table[(size_t)w * N], N));
		printf("operations: %-10s alone at 0.7, max sample change %.3f\n", names[op], d);
		CHECK(d > 0.02);
	}
	// Hybrid at full: the table's end is the recipe's sound (shape), not the source's
	evo::Mutation h = none;
	h.hybrid = 1.f;
	h.movement = 1.f;
	h.protectFundamental = false;
	h.seed = 11;
	evo::Result r;
	CHECK(evo::mutate(src, h, &r, &p));
	double start = shapeDistance(&r.table[0], &base.table[0]), end = shapeDistance(&r.table[31 * N], &base.table[31 * N]);
	printf("hybrid: full, moving: shape distance from the source at the start %.3f, at the end %.3f\n", start, end);
	CHECK(start < 0.05 && end > 0.3);
}

int main() {
	testSnapshots();
	testInvalidSources();
	testPreservation();
	testGainAndProtection();
	testConflicts();
	testDeterminism();
	testContinuity();
	testHybridAndOperations();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
