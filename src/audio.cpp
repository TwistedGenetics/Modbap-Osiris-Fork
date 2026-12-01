// Audio output and the shared preview engine (OS-022).
//
// One oscillator plays one table at a time, for every screen: the editor, the SD Card page's audition, the Generate
// WavPak window, the generator and import previews. Screens don't hand the audio thread pointers of their own any
// more; each frame they *request* a source (audioRequestBank), and once per frame audioCommitSource() switches the
// oscillator to it under the device lock, with a short crossfade. Tables that aren't the editor's are copied into
// buffers the engine owns (audioStageTable), so nothing the audio thread reads can be freed or rewritten under it.
//
// The oscillator reads the source's processed waves (postSamples), resampled to the device rate by libsamplerate.
// It adds no DC and applies one gain, smoothed per sample, so volume changes, Play and Stop fade instead of clicking.
// This is a software preview: it is not an emulation of the Osiris hardware's oscillator.

#include "OsirisEdit.hpp"
#include <SDL.h>
#include <samplerate.h>

#include <string>
#include <vector>

float playVolume = -12.0;
float playFrequency = 220.0;
float playFrequencySmooth = playFrequency;
float playFineCents = 0.f;
bool playModeXY = false;
bool playEnabled = false;
bool morphInterpolate = true;
float morphX = 0.0;
float morphY = 0.0;
float morphZ = 0.0;
float morphZSpeed = 0.0;
int morphZDirection = 0; // 0 forward, 1 backward, 2 ping-pong
int playIndex = 0;
Bank *playingBank = &currentBank; // the source the audio thread plays (changed only by audioCommitSource)

static float morphXSmooth = morphX;
static float morphYSmooth = morphY;
static float morphZSmooth = morphZ;
static int pingPongSign = 1;
static SDL_AudioDeviceID audioDevice = 0;
static SDL_AudioSpec audioSpec;
static SRC_STATE *audioSrc = NULL;

// Crossfade between sources (in table-rate samples) and the smoothed output gain
static const int FADE_LEN = 512;
static Bank *fadeFrom = NULL;
static int fadeLeft = 0;
static float gainSmooth = 0.f;

// Requests from the UI, applied once per frame
static Bank *requested = &currentBank;

// Engine-owned table buffers: never the one playing or fading out when written
static const int CLIENTS = 3;
static Bank stageBanks[CLIENTS][3];

// Meters and diagnostics (written by the audio thread, read by the UI)
static volatile float meterPeak = 0.f, meterRms = 0.f;
static volatile Uint32 callbackCount = 0;
static volatile int clipCount = 0, nonFiniteCount = 0;
static std::string status = "Audio not started";
static bool deviceOk = false;
static std::string deviceLabel;
static Uint32 lastCallbackSeen = 0, lastCallbackTicks = 0;

// Capture of the callback's output, for the audio regression tests
static bool capturing = false;
static std::vector<float> captured;
static size_t captureLimit = 0;

// Phase 2: the 32 x 32 bank preview. Two engine-owned landscapes, each identified by a sentinel Bank (never read as a
// Bank), so the request / commit / crossfade machinery above works unchanged.
float landscapeX = 0.f, landscapeY = 0.f;
bool landscapeStepped = false;
static const int LCELLS = 32;
static Bank landscapeSentinel[2];
static std::vector<float> landscapeData[2];
static float landscapeXSmooth = 0.f, landscapeYSmooth = 0.f;

static float landscapeSample(int which, int index) {
	const std::vector<float> &d = landscapeData[which];
	if (d.size() != (size_t)LCELLS * LCELLS * WAVE_LEN)
		return 0.f;
	float x = clampf(landscapeXSmooth, 0.f, LCELLS - 1), y = clampf(landscapeYSmooth, 0.f, LCELLS - 1);
	if (landscapeStepped) {
		int xi = (int)roundf(x), yi = (int)roundf(y);
		return d[(size_t)(xi * LCELLS + yi) * WAVE_LEN + index];
	}
	int xi = std::min((int)x, LCELLS - 2), yi = std::min((int)y, LCELLS - 2);
	float xf = x - xi, yf = y - yi;
	float a = d[(size_t)(xi * LCELLS + yi) * WAVE_LEN + index], b = d[(size_t)((xi + 1) * LCELLS + yi) * WAVE_LEN + index];
	float c = d[(size_t)(xi * LCELLS + yi + 1) * WAVE_LEN + index], e = d[(size_t)((xi + 1) * LCELLS + yi + 1) * WAVE_LEN + index];
	return crossf(crossf(a, b, xf), crossf(c, e, xf), yf);
}

bool audioIsLandscape(const Bank *source) {
	return source == &landscapeSentinel[0] || source == &landscapeSentinel[1];
}

static float sourceSample(Bank *bank, int index) {
	if (bank == &landscapeSentinel[0])
		return landscapeSample(0, index);
	if (bank == &landscapeSentinel[1])
		return landscapeSample(1, index);
	if (playModeXY) {
		int xi = morphXSmooth;
		float xf = morphXSmooth - xi;
		int yi = morphYSmooth;
		float yf = morphYSmooth - yi;
		float v0 = crossf(bank->waves[yi * BANK_GRID_WIDTH + xi].postSamples[index],
			bank->waves[yi * BANK_GRID_WIDTH + eucmodi(xi + 1, BANK_GRID_WIDTH)].postSamples[index], xf);
		float v1 = crossf(bank->waves[eucmodi(yi + 1, BANK_GRID_HEIGHT) * BANK_GRID_WIDTH + xi].postSamples[index],
			bank->waves[eucmodi(yi + 1, BANK_GRID_HEIGHT) * BANK_GRID_WIDTH + eucmodi(xi + 1, BANK_GRID_WIDTH)].postSamples[index], xf);
		return crossf(v0, v1, yf);
	}
	int zi = clampi((int)morphZSmooth, 0, BANK_LEN - 1);
	float zf = morphZSmooth - zi;
	return crossf(bank->waves[zi].postSamples[index], bank->waves[eucmodi(zi + 1, BANK_LEN)].postSamples[index], zf);
}

long srcCallback(void *cb_data, float **data) {
	float target = playEnabled ? powf(10.0, playVolume / 20.0) : 0.f;
	const int inLen = 64;
	static float in[inLen];
	for (int i = 0; i < inLen; i++) {
		if (morphInterpolate) {
			const float lambdaMorph = fminf(0.1 / playFrequency, 0.5);
			morphXSmooth = crossf(morphXSmooth, clampf(morphX, 0.0, BANK_GRID_WIDTH - 1), lambdaMorph);
			morphYSmooth = crossf(morphYSmooth, clampf(morphY, 0.0, BANK_GRID_HEIGHT - 1), lambdaMorph);
			morphZSmooth = crossf(morphZSmooth, clampf(morphZ, 0.0, BANK_LEN - 1), lambdaMorph);
		}
		else {
			morphXSmooth = roundf(morphX);
			morphYSmooth = roundf(morphY);
			morphZSmooth = roundf(morphZ);
		}
		{
			const float lambdaMorph = fminf(0.1 / playFrequency, 0.5);
			landscapeXSmooth = crossf(landscapeXSmooth, clampf(landscapeX, 0.f, LCELLS - 1), lambdaMorph);
			landscapeYSmooth = crossf(landscapeYSmooth, clampf(landscapeY, 0.f, LCELLS - 1), lambdaMorph);
		}
		int index = (playIndex + i) % WAVE_LEN;
		float v = sourceSample(playingBank, index);
		if (fadeLeft > 0 && fadeFrom) {
			float t = (float)fadeLeft / FADE_LEN;
			v = v * (1.f - t) + sourceSample(fadeFrom, index) * t;
			if (--fadeLeft == 0)
				fadeFrom = NULL;
		}
		// One-pole gain smoothing (about 5 ms at 220 Hz): Play, Stop and volume changes fade
		gainSmooth += (target - gainSmooth) * 0.004f;
		float y = v * gainSmooth;
		if (!(y == y)) {
			nonFiniteCount++;
			y = 0.f;
		}
		if (y > 1.f || y < -1.f)
			clipCount++;
		in[i] = clampf(y, -1.0, 1.0);
	}
	playIndex += inLen;
	playIndex %= WAVE_LEN;
	*data = in;
	return inLen;
}

void audioCallback(void *userdata, Uint8 *stream, int len) {
	float *out = (float *)stream;
	int outLen = len / sizeof(float);
	callbackCount++;
	bool sounding = playEnabled || gainSmooth > 1e-5f;
	if (sounding) {
		const float lambdaFrequency = 0.5;
		playFrequency = clampf(playFrequency, 1.0, 10000.0);
		float target = clampf(playFrequency * powf(2.f, playFineCents / 1200.f), 1.f, 12000.f);
		playFrequencySmooth = powf(playFrequencySmooth, 1.0 - lambdaFrequency) * powf(target, lambdaFrequency);
		double ratio = (double)audioSpec.freq / WAVE_LEN / playFrequencySmooth;
		long got = src_callback_read(audioSrc, ratio, outLen, out);
		for (long i = got < 0 ? 0 : got; i < outLen; i++)
			out[i] = 0.f;
		// Scan through the table
		if (playEnabled && !playModeXY && morphZSpeed > 0.f) {
			float deltaZ = clampf(morphZSpeed * outLen / audioSpec.freq, 0.f, 1.f) * (BANK_LEN - 1);
			float top = BANK_LEN - 1;
			if (morphZDirection == 0) {
				morphZ += deltaZ;
				if (morphZ >= top) {
					morphZ = fmodf(morphZ, top);
					morphZSmooth = morphZ;
				}
			}
			else if (morphZDirection == 1) {
				morphZ -= deltaZ;
				if (morphZ < 0.f) {
					morphZ = fmodf(morphZ + top * 4.f, top);
					morphZSmooth = morphZ;
				}
			}
			else {
				morphZ += deltaZ * pingPongSign;
				if (morphZ >= top) {
					morphZ = top - (morphZ - top);
					pingPongSign = -1;
				}
				if (morphZ <= 0.f) {
					morphZ = -morphZ;
					pingPongSign = 1;
				}
				morphZ = clampf(morphZ, 0.f, top);
			}
		}
	}
	else {
		for (int i = 0; i < outLen; i++)
			out[i] = 0.0;
		fadeFrom = NULL;
		fadeLeft = 0;
	}
	// Meters
	float peak = 0.f;
	double ss = 0.0;
	for (int i = 0; i < outLen; i++) {
		peak = fmaxf(peak, fabsf(out[i]));
		ss += (double)out[i] * out[i];
	}
	meterPeak = peak;
	meterRms = outLen ? (float)sqrt(ss / outLen) : 0.f;
	if (capturing) {
		size_t room = captureLimit > captured.size() ? captureLimit - captured.size() : 0;
		captured.insert(captured.end(), out, out + std::min((size_t)outLen, room));
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Sources

void audioLock() {
	if (audioDevice > 0)
		SDL_LockAudioDevice(audioDevice);
}

void audioUnlock() {
	if (audioDevice > 0)
		SDL_UnlockAudioDevice(audioDevice);
}

void audioRequestBank(Bank *bank) {
	requested = bank ? bank : &currentBank;
}

void audioCommitSource() {
	if (requested == playingBank)
		return;
	audioLock();
	if (gainSmooth > 1e-5f) {
		fadeFrom = playingBank;
		fadeLeft = FADE_LEN;
	}
	playingBank = requested;
	audioUnlock();
}

Bank *audioStageTable(const float *samples, int waves, int client) {
	// Each client (screen) has its own buffers, so one screen never overwrites what another shows; of those, one that
	// is neither playing, fading out nor requested
	client = clampi(client, 0, CLIENTS - 1);
	Bank *b = &stageBanks[client][0];
	for (int k = 0; k < 3; k++) {
		Bank *c = &stageBanks[client][k];
		if (c != playingBank && c != fadeFrom && c != requested) {
			b = c;
			break;
		}
	}
	// Spread the table's waves over the editor's bank length (linear between neighbours)
	std::vector<float> bank((size_t)BANK_LEN * WAVE_LEN, 0.f);
	for (int w = 0; w < BANK_LEN && waves > 0; w++) {
		float pos = BANK_LEN > 1 ? (float)w * (waves - 1) / (BANK_LEN - 1) : 0.f;
		int a = (int)floorf(pos), c = std::min(a + 1, waves - 1);
		float t = pos - a;
		for (int i = 0; i < WAVE_LEN; i++)
			bank[(size_t)w * WAVE_LEN + i] = samples[(size_t)a * WAVE_LEN + i] * (1.f - t) + samples[(size_t)c * WAVE_LEN + i] * t;
	}
	audioLock(); // the buffer may still be referenced as a fade source an instant ago
	b->clear();
	b->setSamples(bank.data());
	audioUnlock();
	return b;
}

Bank *audioStageLandscape(const float *samples) {
	// the landscape that is neither playing, fading out nor requested
	int which = 0;
	for (int k = 0; k < 2; k++) {
		Bank *c = &landscapeSentinel[k];
		if (c != playingBank && c != fadeFrom && c != requested) {
			which = k;
			break;
		}
	}
	std::vector<float> copy(samples, samples + (size_t)LCELLS * LCELLS * WAVE_LEN);
	audioLock();
	landscapeData[which].swap(copy);
	audioUnlock();
	return &landscapeSentinel[which];
}

// ---------------------------------------------------------------------------------------------------------------------
// Device

int audioGetDeviceCount() {
	return SDL_GetNumAudioDevices(0);
}

const char *audioGetDeviceName(int deviceId) {
	return SDL_GetAudioDeviceName(deviceId, 0);
}

void audioClose() {
	if (audioDevice > 0) {
		SDL_CloseAudioDevice(audioDevice);
		audioDevice = 0;
	}
	deviceOk = false;
}

/** if deviceId is -1, the default audio device is chosen */
void audioOpen(int deviceId) {
	audioClose();
	SDL_AudioSpec spec;
	memset(&spec, 0, sizeof(spec));
	spec.freq = 44100;
	spec.format = AUDIO_F32;
	spec.channels = 1;
	spec.samples = 1024;
	spec.callback = audioCallback;
	const char *driver = SDL_GetCurrentAudioDriver();
	if (!driver) {
		status = std::string("No audio driver: ") + SDL_GetError();
		return;
	}
	int count = SDL_GetNumAudioDevices(0);
	const char *deviceName = deviceId >= 0 ? SDL_GetAudioDeviceName(deviceId, 0) : NULL;
	// Float mono at the device's own rate; SDL converts to whatever channels and format the device has (built-in
	// speakers, headphones and USB interfaces on Core Audio all present stereo or more)
	audioDevice = SDL_OpenAudioDevice(deviceName, 0, &spec, &audioSpec, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
	if (audioDevice <= 0) {
		audioDevice = 0;
		if (count == 0)
			status = "No audio output device found";
		else
			status = std::string("Couldn't open the audio device") + (deviceName ? std::string(" \"") + deviceName + "\"" : "") +
				": " + SDL_GetError();
		return;
	}
	if (audioSpec.freq < 8000 || audioSpec.freq > 384000) {
		audioClose();
		status = "Unsupported audio configuration: " + std::to_string(audioSpec.freq) + " Hz";
		return;
	}
	deviceOk = true;
	deviceLabel = deviceName ? deviceName : (count > 0 && SDL_GetAudioDeviceName(0, 0) ? "default output" : "default output");
	char t[200];
	snprintf(t, sizeof(t), "%s (%s), %d Hz", deviceLabel.c_str(), driver, audioSpec.freq);
	status = t;
	lastCallbackSeen = callbackCount;
	lastCallbackTicks = SDL_GetTicks();
	SDL_PauseAudioDevice(audioDevice, 0);
}

void audioInit() {
	assert(!audioSrc);
	int err;
	audioSrc = src_callback_new(srcCallback, SRC_SINC_FASTEST, 1, &err, NULL);
	assert(audioSrc);
	audioOpen(-1);
}

void audioDestroy() {
	audioClose();
	src_delete(audioSrc);
}

void audioHandleEvent(const union SDL_Event &e) {
	if (e.type == SDL_AUDIODEVICEREMOVED && !e.adevice.iscapture && audioDevice > 0 && e.adevice.which == audioDevice) {
		audioOpen(-1);
		status = (deviceOk ? "The output device was removed; now on the default device: " : "The output device was removed: ") + status;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Diagnostics

bool audioOk() {
	return deviceOk;
}

std::string audioStatus() {
	// A stream that stopped calling back while the device is open has failed
	if (deviceOk) {
		Uint32 now = SDL_GetTicks();
		if (callbackCount != lastCallbackSeen) {
			lastCallbackSeen = callbackCount;
			lastCallbackTicks = now;
		}
		else if (now - lastCallbackTicks > 1500)
			return "Audio stream failure: the device has stopped requesting audio (" + deviceLabel + ")";
	}
	return status;
}

bool audioStreamStalled() {
	return audioStatus().compare(0, 20, "Audio stream failure") == 0;
}

int audioSampleRate() {
	return deviceOk ? audioSpec.freq : 0;
}

float audioMeterPeak() {
	return meterPeak;
}

float audioMeterRms() {
	return meterRms;
}

int audioClipCount() {
	return clipCount;
}

int audioNonFiniteCount() {
	return nonFiniteCount;
}

Bank *audioPlayingBank() {
	return playingBank;
}

void audioCaptureStart(size_t maxSamples) {
	audioLock();
	captured.clear();
	captureLimit = maxSamples;
	capturing = true;
	audioUnlock();
}

size_t audioCaptureSize() {
	audioLock();
	size_t n = captured.size();
	audioUnlock();
	return n;
}

std::vector<float> audioCaptureTake() {
	audioLock();
	std::vector<float> v;
	v.swap(captured);
	capturing = false;
	audioUnlock();
	return v;
}
