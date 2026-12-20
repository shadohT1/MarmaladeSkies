// Exercise production DSP and lifecycle without changing the user's endpoints.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <initializer_list>
#include <stddef.h>
#define private public
#include "../audio.h"
#undef private
#include "../audio.cpp"
#include <assert.h>

static void checkSignal(AudioCapture& audio, int fps) {
	audio.resetCaptureHistory(48000);
	AudioSnapshot snap = {};
	float chunk[2400] = {};
	int offset = 0;
	float peak = 0;
	// 10 ms bass burst, entirely between draws at 20 Hz, followed by silence.
	for (int frame = 1; frame <= fps; ++frame) {
		const int end = frame * 48000 / fps;
		for (int i = offset; i < end; ++i)
			chunk[i-offset] = (i < 480) ? sinf(i * 0.01309f) : 0.0f;
		audio.pushMonoSamples(chunk, end - offset);
		audio.updateSnapshot(1.0 / fps, 1, 1, snap);
		peak = fmaxf(peak, snap.beat);
		offset = end;
	}
	printf("%d FPS: burst peak %.4f, after silence %.4f\n", fps, peak, snap.beat);
	assert(peak == 1 && snap.beat < 0.01f);
}

static void checkHistory(AudioCapture& audio) {
	AudioSnapshot s = {};
	float block[1024];
	for (float gain : { 0.001f, 0.9f }) {
		audio.resetCaptureHistory(48000);
		for (int i = 0; i < 1024; ++i) block[i] = gain * sinf(i * 0.0122718463f);
		audio.pushMonoSamples(block, 1024);
		audio.updateSnapshot(0.05, 1, 1, s);
		assert(s.bass > 0 && s.bass <= 1 && s.energy > 0 && s.energy <= 1);
		assert(s.tex[0][2] > 0);
		if (gain < 0.01f) assert(s.beat == 0);
		else assert(s.beat == 1);
	}
	audio.updateSnapshot(0.05, 1, 1, s);
	assert(fabsf(s.beat - expf(-0.26f)) < 0.0001f); // no retrigger on cached data
	float clock = s.bassTime;
	audio.resetCaptureHistory(96000);
	audio.updateSnapshot(0.05, 1, 1, s);
	assert(s.bassTime > clock && s.sampleRate == 96000);
	assert(!s.beat && !s.bass && !s.energy && s.tex[1][0] == 128 && s.tex[0][2] == 0);
	block[0] = NAN;
	block[999] = INFINITY;
	audio.pushMonoSamples(block, 1024);
	audio.updateSnapshot(0.01, 1, 1, s);
	assert(isfinite(s.bass) && isfinite(s.energy) && isfinite(s.beatTime));
	audio.lastPacketTick_ -= 200;
	audio.updateSnapshot(0.01, 1, 1, s);
	assert(!s.beat && !s.bass && !s.energy && s.tex[1][0] == 128);
}

// Music reaction 0: a loud beat moves nothing; the clocks keep their base pace.
static void checkNoReaction(AudioCapture& audio) {
	AudioSnapshot s = {};
	float block[1024];
	audio.resetCaptureHistory(48000);
	audio.updateSnapshot(0.05, 0, 1, s);
	const float clock = s.bassTime;
	for (int i = 0; i < 1024; ++i) block[i] = 0.9f * sinf(i * 0.0122718463f);
	audio.pushMonoSamples(block, 1024);
	audio.updateSnapshot(0.05, 0, 1, s);
	printf("gain 0: bass %.4f energy %.4f beat %.4f fft %d wave %d\n", s.bass, s.energy, s.beat, s.tex[0][2], s.tex[1][100]);
	assert(!s.beat && !s.bass && !s.energy && s.tex[0][2] == 0 && s.tex[1][100] == 128);
	assert(fabsf(s.bassTime - clock - 0.05f * 0.28f) < 1e-4f);
}

static DWORD WINAPI stalledWorker(void* release) {
	return WaitForSingleObject((HANDLE)release, 10000);
}

static void checkShutdown(AudioCapture& audio) {
	HANDLE release = CreateEventW(NULL, TRUE, FALSE, NULL);
	HANDLE stop = audio.stopEvent_ = CreateEventW(NULL, TRUE, FALSE, NULL);
	HANDLE worker = audio.thread_ = CreateThread(NULL, 0, stalledWorker, release, 0, NULL);
	assert(worker && release && stop);
	for (int i = 0; i < 32; ++i) {
		audio.stop();
		audio.start(true);
		audio.service();
		assert(audio.thread_ == worker && audio.stopEvent_ == stop && audio.startPending_);
		assert(WaitForSingleObject(stop, 0) == WAIT_OBJECT_0);
	}
	audio.stop(); // last request cancels the queued restart
	SetEvent(release);
	assert(WaitForSingleObject(worker, 2000) == WAIT_OBJECT_0);
	audio.service();
	assert(!audio.thread_ && !audio.stopEvent_ && !audio.startPending_);
	CloseHandle(release);
}

// Optional local WASAPI smoke. No sample data is logged or saved.
static void checkDevice(AudioCapture& audio) {
	char status[128] = {};
	for (int stage = 0; stage < 4; ++stage) {
		EnterCriticalSection(&audio.lock_);
		unsigned int before = audio.generation_;
		LeaveCriticalSection(&audio.lock_);
		if (stage == 0) audio.start(false);
		if (stage == 1) defaultDeviceNotifier()->OnDefaultDeviceChanged(eRender, eConsole, NULL);
		if (stage == 2) audio.setExcludeGameAudio(true);
		if (stage == 3) {
			for (int i = 0; i < 16; ++i) {
				audio.stop();
				audio.start(false);
			}
		}
		bool ready = false;
		for (int i = 0; i < 500 && !ready; ++i) {
			Sleep(10);
			audio.service();
			EnterCriticalSection(&audio.lock_);
			ready = audio.generation_ - before >= (stage ? 2u : 1u) &&
				!audio.stopping_ && strstr(audio.status_, "loopback");
			LeaveCriticalSection(&audio.lock_);
		}
		audio.statusText(status, sizeof(status));
		printf("WASAPI stage %d: %s\n", stage, status);
		assert(ready);
	}
	audio.stop();
	for (int i = 0; i < 500 && audio.thread_; ++i) {
		Sleep(10);
		audio.service();
	}
	assert(!audio.thread_ && !audio.stopEvent_);
}

int main(int argc, char** argv) {
	ensureFftTables();
	AudioCapture audio;
	for (int fps : {20, 60, 300, 1000, 2500}) checkSignal(audio, fps);
	checkHistory(audio);
	checkNoReaction(audio);
	checkShutdown(audio);
	if (argc == 2 && !strcmp(argv[1], "--device")) checkDevice(audio);
	puts("Audio checks passed");
	return 0;
}
