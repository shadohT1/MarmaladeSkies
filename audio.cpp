#define WIN32_LEAN_AND_MEAN
#include "audio.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#pragma comment(lib, "ole32.lib")

// Windows build 20348+ process loopback definitions, declared locally
// so this builds cleanly regardless of Windows SDK header version.
enum MS_AUDIOCLIENT_ACTIVATION_TYPE {
	MS_AUDIOCLIENT_ACTIVATION_TYPE_DEFAULT = 0,
	MS_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK = 1
};
enum MS_PROCESS_LOOPBACK_MODE {
	MS_PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE = 0,
	MS_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE = 1
};
struct MS_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS {
	DWORD TargetProcessId;
	MS_PROCESS_LOOPBACK_MODE ProcessLoopbackMode;
};
struct MS_AUDIOCLIENT_ACTIVATION_PARAMS {
	MS_AUDIOCLIENT_ACTIVATION_TYPE ActivationType;
	union {
		MS_AUDIOCLIENT_PROCESS_LOOPBACK_PARAMS ProcessLoopbackParams;
	};
};

static const wchar_t* VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK_STR = L"VAD\\Process_Loopback";
static const REFERENCE_TIME WASAPI_BUFFER_DURATION = 1000000; // 100 ms (100-ns units)

typedef HRESULT(WINAPI* ActivateAudioInterfaceAsyncFn)(
	LPCWSTR deviceInterfacePath,
	REFIID riid,
	PROPVARIANT* activationParams,
	IActivateAudioInterfaceCompletionHandler* completionHandler,
	IActivateAudioInterfaceAsyncOperation** activationOperation);

// Load mmdevapi.dll once and keep it pinned so COM objects returned by
// ActivateAudioInterfaceAsync never outlive the module reference.
static ActivateAudioInterfaceAsyncFn getActivateAudioInterfaceAsync() {
	static bool loaded = false;
	static ActivateAudioInterfaceAsyncFn fn = NULL;
	if (!loaded) {
		loaded = true;
		HMODULE mmdev = LoadLibraryA("mmdevapi.dll");
		if (mmdev) {
			fn = (ActivateAudioInterfaceAsyncFn)GetProcAddress(mmdev, "ActivateAudioInterfaceAsync");
		}
	}
	return fn;
}

// Watches for default render endpoint changes (e.g. speakers -> headphones) so
// default-device loopback automatically reattaches to the active output device.
class DefaultDeviceNotifier : public IMMNotificationClient {
public:
	DefaultDeviceNotifier() : ref_(1), changes_(0) {}
	unsigned int changes() const { return changes_.load(std::memory_order_acquire); }

	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = InterlockedDecrement(&ref_);
		if (r == 0) delete this;
		return r;
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		if (!ppv) return E_POINTER;
		if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
			*ppv = static_cast<IMMNotificationClient*>(this);
			AddRef();
			return S_OK;
		}
		*ppv = NULL;
		return E_NOINTERFACE;
	}

	HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
		if (flow == eRender && role == eConsole) {
			changes_.fetch_add(1, std::memory_order_release);
		}
		return S_OK;
	}

private:
	LONG ref_;
	std::atomic<unsigned int> changes_;
};

static DefaultDeviceNotifier* defaultDeviceNotifier() {
	// Keep one reference for the process. A failed unregistration can leave the OS
	// holding a callback pointer, so the callback also owns its change counter.
	static DefaultDeviceNotifier* const notifier = new DefaultDeviceNotifier();
	return notifier;
}

// Minimal COM completion handler for ActivateAudioInterfaceAsync.
class LoopbackActivateHandler : public IActivateAudioInterfaceCompletionHandler {
public:
	LoopbackActivateHandler() : ref_(1), hr_(E_FAIL), client_(NULL) {
		event_ = CreateEventW(NULL, TRUE, FALSE, NULL);
	}
	~LoopbackActivateHandler() {
		if (client_) client_->Release();
		if (event_) CloseHandle(event_);
	}

	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
	ULONG STDMETHODCALLTYPE Release() override {
		ULONG r = InterlockedDecrement(&ref_);
		if (r == 0) delete this;
		return r;
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		if (!ppv) return E_POINTER;
		if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
			*ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
			AddRef();
			return S_OK;
		}
		if (riid == __uuidof(IAgileObject)) {
			*ppv = static_cast<IUnknown*>(this);
			AddRef();
			return S_OK;
		}
		*ppv = NULL;
		return E_NOINTERFACE;
	}

	HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
		HRESULT actHr = E_FAIL;
		IUnknown* unk = NULL;
		HRESULT hr = op->GetActivateResult(&actHr, &unk);
		if (SUCCEEDED(hr) && SUCCEEDED(actHr) && unk) {
			hr_ = unk->QueryInterface(__uuidof(IAudioClient), (void**)&client_);
			unk->Release();
		} else {
			hr_ = FAILED(hr) ? hr : actHr;
		}
		if (event_) SetEvent(event_);
		return S_OK;
	}

	bool wait(HANDLE stopEvent, DWORD ms, IAudioClient** outClient) {
		if (!event_) return false;
		HANDLE events[] = { stopEvent, event_ };
		if (WaitForMultipleObjects(2, events, FALSE, ms) != WAIT_OBJECT_0 + 1) return false;
		if (FAILED(hr_) || !client_) return false;
		*outClient = client_;
		client_->AddRef();
		return true;
	}

private:
	LONG ref_;
	HANDLE event_;
	HRESULT hr_;
	IAudioClient* client_;
};

static void fillStereo48kFloat(WAVEFORMATEX* fmt) {
	memset(fmt, 0, sizeof(*fmt));
	fmt->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
	fmt->nChannels = 2;
	fmt->nSamplesPerSec = 48000;
	fmt->wBitsPerSample = 32;
	fmt->nBlockAlign = (fmt->nChannels * fmt->wBitsPerSample) / 8;
	fmt->nAvgBytesPerSec = fmt->nSamplesPerSec * fmt->nBlockAlign;
}

// Try process-tree exclusion loopback (ignores Tribes.exe audio).
static bool createProcessExcludeClient(HANDLE stopEvent, IAudioClient** outClient, WAVEFORMATEX* outFmt) {
	ActivateAudioInterfaceAsyncFn fn = getActivateAudioInterfaceAsync();
	if (!fn) return false;

	MS_AUDIOCLIENT_ACTIVATION_PARAMS params;
	memset(&params, 0, sizeof(params));
	params.ActivationType = MS_AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
	params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
	params.ProcessLoopbackParams.ProcessLoopbackMode = MS_PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

	PROPVARIANT prop;
	memset(&prop, 0, sizeof(prop));
	prop.vt = VT_BLOB;
	prop.blob.cbSize = sizeof(params);
	prop.blob.pBlobData = (BYTE*)&params;

	LoopbackActivateHandler* handler = new LoopbackActivateHandler();
	IActivateAudioInterfaceAsyncOperation* asyncOp = NULL;
	HRESULT hr = fn(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK_STR, __uuidof(IAudioClient), &prop, handler, &asyncOp);

	bool ok = false;
	IAudioClient* client = NULL;
	if (SUCCEEDED(hr) && handler->wait(stopEvent, 1500, &client)) {
		// Process loopback does not support GetMixFormat; specify IEEE float stereo 48 kHz.
		fillStereo48kFloat(outFmt);

		hr = client->Initialize(
			AUDCLNT_SHAREMODE_SHARED,
			AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
			WASAPI_BUFFER_DURATION,
			0,
			outFmt,
			NULL);
		if (SUCCEEDED(hr)) {
			*outClient = client;
			ok = true;
		} else {
			client->Release();
		}
	}

	if (asyncOp) asyncOp->Release();
	handler->Release();
	return ok;
}

// Standard default-device WASAPI loopback (captures all system audio).
// Prefers AUTOCONVERTPCM to 48 kHz stereo float (fixes 96/192 kHz DACs, 7.1 headsets,
// and 24/32-bit int PCM in one step), falling back to native GetMixFormat if needed.
static bool createDefaultLoopbackClient(IMMDeviceEnumerator* enumerator, IAudioClient** outClient, WAVEFORMATEX* outFmt) {
	if (!enumerator) return false;

	IMMDevice* device = NULL;
	HRESULT hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
	if (FAILED(hr) || !device) return false;

	// Attempt 1: 48 kHz stereo 32-bit IEEE float via WASAPI's built-in resampler/downmixer.
	IAudioClient* client = NULL;
	hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&client);
	if (SUCCEEDED(hr) && client) {
		WAVEFORMATEX targetFmt;
		fillStereo48kFloat(&targetFmt);
		hr = client->Initialize(
			AUDCLNT_SHAREMODE_SHARED,
			AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
			WASAPI_BUFFER_DURATION,
			0,
			&targetFmt,
			NULL);
		if (SUCCEEDED(hr)) {
			device->Release();
			*outFmt = targetFmt;
			*outClient = client;
			return true;
		}
		client->Release();
		client = NULL;
	}

	// Attempt 2: Native mix format fallback (older Windows / drivers rejecting AUTOCONVERTPCM).
	hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&client);
	device->Release();
	if (FAILED(hr) || !client) return false;

	WAVEFORMATEX* mixFmt = NULL;
	hr = client->GetMixFormat(&mixFmt);
	if (FAILED(hr) || !mixFmt) {
		client->Release();
		return false;
	}

	WAVEFORMATEXTENSIBLE fmtEx;
	memset(&fmtEx, 0, sizeof(fmtEx));
	if (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFmt->cbSize >= 22) {
		memcpy(&fmtEx, mixFmt, sizeof(fmtEx));
		*outFmt = *mixFmt;
		if (IsEqualGUID(fmtEx.SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
			outFmt->wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
		else if (IsEqualGUID(fmtEx.SubFormat, KSDATAFORMAT_SUBTYPE_PCM))
			outFmt->wFormatTag = WAVE_FORMAT_PCM;
	} else {
		*outFmt = *mixFmt;
	}

	hr = client->Initialize(
		AUDCLNT_SHAREMODE_SHARED,
		AUDCLNT_STREAMFLAGS_LOOPBACK,
		WASAPI_BUFFER_DURATION,
		0,
		mixFmt,
		NULL);
	CoTaskMemFree(mixFmt);

	if (FAILED(hr)) {
		client->Release();
		return false;
	}
	*outClient = client;
	return true;
}

static bool startCapture(HANDLE stopEvent, IAudioClient*& client, IAudioCaptureClient*& capture) {
	if (WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
		HRESULT hr = client->GetService(__uuidof(IAudioCaptureClient), (void**)&capture);
		if (SUCCEEDED(hr) && capture && WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
			if (SUCCEEDED(client->Start())) return true;
		}
	}
	if (capture) capture->Release();
	client->Release();
	capture = NULL;
	client = NULL;
	return false;
}

// ---------------------------------------------------------------------------------------
// Precomputed Hann window & 1024-pt radix-2 Cooley-Tukey FFT twiddles (N = 1024)

static float gHannWin[1024];
static float gTwiddleR[512];
static float gTwiddleI[512];
static bool gFftTablesReady = false;

static void ensureFftTables() {
	if (gFftTablesReady) return;
	const double PI = 3.14159265358979323846;
	for (int i = 0; i < 1024; i++) {
		gHannWin[i] = (float)(0.5 * (1.0 - cos((2.0 * PI * (double)i) / 1023.0)));
	}
	for (int k = 0; k < 512; k++) {
		double ang = -2.0 * PI * (double)k / 1024.0;
		gTwiddleR[k] = (float)cos(ang);
		gTwiddleI[k] = (float)sin(ang);
	}
	gFftTablesReady = true;
}

static void fft1024(float* re, float* im) {
	const int N = 1024;
	// Bit-reversal permutation
	for (int i = 1, j = 0; i < N; i++) {
		int bit = N >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			float tr = re[i]; re[i] = re[j]; re[j] = tr;
			float ti = im[i]; im[i] = im[j]; im[j] = ti;
		}
	}
	for (int len = 2; len <= N; len <<= 1) {
		int half = len >> 1;
		int step = N / len;
		for (int i = 0; i < N; i += len) {
			int twIdx = 0;
			for (int j = 0; j < half; j++) {
				float wR = gTwiddleR[twIdx];
				float wI = gTwiddleI[twIdx];
				twIdx += step;
				int u = i + j;
				int v = u + half;
				float vr = re[v] * wR - im[v] * wI;
				float vi = re[v] * wI + im[v] * wR;
				re[v] = re[u] - vr;
				im[v] = im[u] - vi;
				re[u] += vr;
				im[u] += vi;
			}
		}
	}
}

// ---------------------------------------------------------------------------------------
// AudioCapture

static const int FFT_HOP = 512;
static const DWORD AUDIO_STALE_MS = 150;

static inline float clampf(float x, float lo, float hi) {
	return x < lo ? lo : (x > hi ? hi : x);
}

static inline float expSmoothFactor(float dt, float rate) {
	return 1.0f - expf(-dt * rate);
}

static int bassBinEnd(int sampleRate) {
	float binHz = fmaxf((float)sampleRate / 1024.0f, 1.0f);
	return (int)clampf(250.0f / binHz, 2.0f, 507.0f);
}

AudioCapture::AudioCapture()
	: thread_(NULL), stopEvent_(NULL), stopping_(false), startPending_(false),
	  workerFailed_(false), restartRequested_(false), excludeSelf_(true), ring_{}, ringWrite_(0),
	  samplesToAnalysis_(FFT_HOP), avgRawBass_(0.01f), latest_{}, pendingBeat_(0.0f),
	  generation_(0), analysisSeq_(0), lastPacketTick_(0), hasPacket_(false), sampleRate_(48000),
	  cached_{}, lastGeneration_(0), lastAnalysisSeq_(0), lastStale_(true),
	  smoothFft_{}, peakGain_(0.25f), beatValue_(0.0f),
	  bassSmooth_(0.0f), midSmooth_(0.0f), trebleSmooth_(0.0f), energySmooth_(0.0f),
	  bassTime_(0.0), midTime_(0.0), trebleTime_(0.0), beatTime_(0.0) {
	InitializeCriticalSection(&lock_);
	strcpy_s(status_, "not started");
}

AudioCapture::~AudioCapture() {
	// Intentionally empty: gAudio is a static global whose destructor runs under the
	// OS loader lock during DLL_PROCESS_DETACH. Waiting on thread_ or deleting lock_
	// here causes loader-lock deadlocks / teardown hazards; the OS reclaims resources
	// on process exit. Game-thread shutdown uses stop() explicitly.
}

void AudioCapture::start(bool excludeGameAudio) {
	setExcludeGameAudio(excludeGameAudio);
	if (!thread_ || stopping_ || workerFailed_.load(std::memory_order_acquire) ||
		WaitForSingleObject(thread_, 0) == WAIT_OBJECT_0) {
		startPending_ = true;
	}
	service();
}

void AudioCapture::stop() {
	startPending_ = false;
	if (!thread_) return;
	if (!stopping_) {
		stopping_ = true;
		SetEvent(stopEvent_);
		setStatus("WASAPI stopping");
	}
	service();
}

void AudioCapture::service() {
	if (thread_) {
		if (!stopping_ && !startPending_ && !workerFailed_.load(std::memory_order_acquire)) return;
		if (WaitForSingleObject(thread_, 0) != WAIT_OBJECT_0) return;
		CloseHandle(thread_);
		CloseHandle(stopEvent_);
		thread_ = NULL;
		stopEvent_ = NULL;
		if (stopping_) setStatus("stopped");
		stopping_ = false;
	}
	if (!startPending_) return;
	startPending_ = false;
	ensureFftTables();
	workerFailed_.store(false, std::memory_order_release);
	restartRequested_.store(false, std::memory_order_release);
	stopEvent_ = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!stopEvent_) {
		setStatus("WASAPI stop event creation failed");
		return;
	}
	setStatus("WASAPI starting");
	thread_ = CreateThread(NULL, 0, threadProc, this, 0, NULL);
	if (!thread_) {
		CloseHandle(stopEvent_);
		stopEvent_ = NULL;
		setStatus("WASAPI worker creation failed");
	}
}

void AudioCapture::setExcludeGameAudio(bool exclude) {
	bool prev = excludeSelf_.exchange(exclude, std::memory_order_acq_rel);
	if (prev != exclude) {
		restartRequested_.store(true, std::memory_order_release);
	}
}

void AudioCapture::statusText(char* out, size_t outSize) const {
	if (!out || outSize == 0) return;
	EnterCriticalSection(&lock_);
	strncpy_s(out, outSize, status_, _TRUNCATE);
	LeaveCriticalSection(&lock_);
}

void AudioCapture::setStatus(const char* status, HANDLE unlessStopped) {
	EnterCriticalSection(&lock_);
	if (!unlessStopped || WaitForSingleObject(unlessStopped, 0) == WAIT_TIMEOUT) {
		strncpy_s(status_, status, _TRUNCATE);
	}
	LeaveCriticalSection(&lock_);
}

DWORD WINAPI AudioCapture::threadProc(LPVOID param) {
	AudioCapture* self = (AudioCapture*)param;
	const HANDLE stopEvent = self->stopEvent_;
	HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if (FAILED(co)) {
		self->setStatus("WASAPI COM initialization failed", stopEvent);
		self->workerFailed_.store(true, std::memory_order_release);
		return 0;
	}
	self->runLoop(stopEvent);
	CoUninitialize();
	return 0;
}

void AudioCapture::resetCaptureHistory(int sampleRate) {
	memset(ring_, 0, sizeof(ring_));
	ringWrite_ = 0;
	samplesToAnalysis_ = FFT_HOP;
	avgRawBass_ = 0.01f;
	EnterCriticalSection(&lock_);
	latest_ = {};
	pendingBeat_ = 0.0f;
	hasPacket_ = false;
	sampleRate_ = sampleRate;
	++generation_;
	LeaveCriticalSection(&lock_);
}

void AudioCapture::resetRenderHistory() {
	cached_ = {};
	memset(smoothFft_, 0, sizeof(smoothFft_));
	peakGain_ = 0.25f;
	beatValue_ = 0.0f;
	bassSmooth_ = 0.0f;
	midSmooth_ = 0.0f;
	trebleSmooth_ = 0.0f;
	energySmooth_ = 0.0f;
}

void AudioCapture::pushMonoSamples(const float* samples, int count) {
	if (count <= 0) return;
	const ULONGLONG now = GetTickCount64();
	if (hasPacket_ && now - lastPacketTick_ > AUDIO_STALE_MS) resetCaptureHistory(sampleRate_);

	AnalysisFrame frame;
	bool analyzed = false;
	float strongestKick = 0.0f;
	for (int i = 0; i < count; i++) {
		// Keep downmix headroom while bounding out-of-range driver float samples.
		ring_[ringWrite_] = isfinite(samples[i]) ? clampf(samples[i], -64.0f, 64.0f) : 0.0f;
		ringWrite_ = (ringWrite_ + 1) & 1023;
		if (--samplesToAnalysis_ != 0) continue;
		samplesToAnalysis_ = FFT_HOP;

		float re[1024];
		float im[1024] = {};
		float sumSq = 0.0f;
		for (int j = 0; j < 1024; j++) {
			float sample = ring_[(ringWrite_ + j) & 1023];
			re[j] = sample * gHannWin[j];
			if (j >= 512) {
				frame.wave[j - 512] = sample;
				sumSq += sample * sample;
			}
		}
		frame.rms = sqrtf(sumSq * (1.0f / 512.0f));
		fft1024(re, im);
		for (int bin = 0; bin < 512; bin++) {
			frame.magnitude[bin] = sqrtf(re[bin] * re[bin] + im[bin] * im[bin]) * (2.0f / 1024.0f);
		}

		const int bassEnd = bassBinEnd(sampleRate_);
		float bass = 0.0f;
		for (int bin = 1; bin <= bassEnd; bin++) bass += frame.magnitude[bin];
		bass /= (float)bassEnd;
		const float hopSeconds = (float)FFT_HOP / (float)sampleRate_;
		avgRawBass_ += (bass - avgRawBass_) * expSmoothFactor(hopSeconds, 2.2f);
		const float ratio = bass / fmaxf(avgRawBass_, 0.002f);
		if (bass > 0.003f && ratio > 1.35f) {
			strongestKick = fmaxf(strongestKick, clampf((ratio - 1.35f) * 1.1f, 0.0f, 1.0f));
		}
		analyzed = true;
	}
	EnterCriticalSection(&lock_);
	if (analyzed) {
		latest_ = frame;
		pendingBeat_ = fmaxf(pendingBeat_, strongestKick);
		++analysisSeq_;
	}
	lastPacketTick_ = now;
	hasPacket_ = true;
	LeaveCriticalSection(&lock_);
}

static inline float downmixChannels(const float* frame, int ch) {
	if (ch <= 1) return frame[0];
	if (ch == 2) return 0.5f * (frame[0] + frame[1]);
	// Avoid -12 dB attenuation on 5.1/7.1 headsets where channels 2..7 are often silent.
	float sum = 0.5f * (frame[0] + frame[1]);
	for (int c = 2; c < ch; c++) sum += 0.25f * frame[c];
	return sum;
}

void AudioCapture::runLoop(HANDLE stopEvent) {
	float monoBuf[2048];

	IMMDeviceEnumerator* enumerator = NULL;
	DefaultDeviceNotifier* notifier = NULL;
	bool registered = false;
	ULONGLONG notifyRetryTick = 0;
	auto retryNotificationRegistration = [&]() {
		if (registered || !enumerator) return;
		const ULONGLONG now = GetTickCount64();
		if (now < notifyRetryTick) return;
		notifyRetryTick = now + 1000;
		notifier = defaultDeviceNotifier();
		registered = SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(notifier));
	};

	while (WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
		restartRequested_.store(false, std::memory_order_release);

		IAudioClient* client = NULL;
		WAVEFORMATEX fmt = {};

		IAudioCaptureClient* capture = NULL;
		const bool wantExclude = excludeSelf_.load(std::memory_order_acquire);
		const bool excluded = wantExclude && createProcessExcludeClient(stopEvent, &client, &fmt) &&
			startCapture(stopEvent, client, capture);
		unsigned int endpointChanges = 0;

		if (!excluded) {
			if (WaitForSingleObject(stopEvent, 0) != WAIT_TIMEOUT) break;
			if (!enumerator) {
				HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
					__uuidof(IMMDeviceEnumerator), (void**)&enumerator);
				if (FAILED(hr)) enumerator = NULL;
			}
			retryNotificationRegistration();
			if (notifier) endpointChanges = notifier->changes();
			if (!createDefaultLoopbackClient(enumerator, &client, &fmt) ||
				!startCapture(stopEvent, client, capture)) {
				if (WaitForSingleObject(stopEvent, 0) != WAIT_TIMEOUT) break;
				setStatus("WASAPI capture startup failed (retrying)", stopEvent);
				if (WaitForSingleObject(stopEvent, 1000) != WAIT_TIMEOUT) break;
				continue;
			}
		}

		const int ch = (fmt.nChannels > 0) ? fmt.nChannels : 2;
		const bool isFloat32 = (fmt.wFormatTag == WAVE_FORMAT_IEEE_FLOAT && fmt.wBitsPerSample == 32);
		const bool isPcm16 = (fmt.wFormatTag == WAVE_FORMAT_PCM && fmt.wBitsPerSample == 16);
		const bool isPcm24 = (fmt.wFormatTag == WAVE_FORMAT_PCM && fmt.wBitsPerSample == 24);
		const bool isPcm32 = (fmt.wFormatTag == WAVE_FORMAT_PCM && fmt.wBitsPerSample == 32);
		const bool formatSupported = isFloat32 || isPcm16 || isPcm24 || isPcm32;
		const int sampleRate = (int)fmt.nSamplesPerSec > 0 ? (int)fmt.nSamplesPerSec : 48000;
		resetCaptureHistory(sampleRate);

		char status[sizeof(status_)];
		if (formatSupported) {
			const char* mode = excluded ? "loopback (Tribes SFX excluded)" :
				(wantExclude ? "system loopback fallback (includes Tribes SFX)" : "system loopback");
			snprintf(status, sizeof(status), "WASAPI %s (%d Hz, %d ch, %d-bit)",
				mode, sampleRate, (int)fmt.nChannels, (int)fmt.wBitsPerSample);
		} else {
			snprintf(status, sizeof(status), "WASAPI unsupported format (tag=%u, %d-bit, %d ch)",
				(unsigned)fmt.wFormatTag, (int)fmt.wBitsPerSample, (int)fmt.nChannels);
		}
		setStatus(status, stopEvent);

		HRESULT hr = S_OK;
		while (WaitForSingleObject(stopEvent, 8) == WAIT_TIMEOUT) {
			if (restartRequested_.load(std::memory_order_acquire))
				break;
			if (!excluded) {
				const bool wasRegistered = registered;
				retryNotificationRegistration();
				// Reopen once if tracking recovered, since a change may have gone unreported.
				if (!wasRegistered && registered) break;
				if (notifier && notifier->changes() != endpointChanges) break;
			}

			UINT32 packetFrames = 0;
			hr = capture->GetNextPacketSize(&packetFrames);
			if (FAILED(hr))
				break; // Device changed or invalidated -> re-init

			while (packetFrames > 0 && WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
				BYTE* data = NULL;
				UINT32 frames = 0;
				DWORD flags = 0;
				hr = capture->GetBuffer(&data, &frames, &flags, NULL, NULL);
				if (FAILED(hr))
					break;
				if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) resetCaptureHistory(sampleRate);

				UINT32 offset = 0;
				while (offset < frames) {
					UINT32 chunk = frames - offset;
					if (chunk > 2048) chunk = 2048;

					if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data || !formatSupported) {
						memset(monoBuf, 0, chunk * sizeof(float));
					} else if (isFloat32) {
						const float* src = (const float*)data + offset * ch;
						for (UINT32 i = 0; i < chunk; i++) {
							monoBuf[i] = downmixChannels(src + i * ch, ch);
						}
					} else if (isPcm16) {
						const int16_t* src = (const int16_t*)data + offset * ch;
						for (UINT32 i = 0; i < chunk; i++) {
							float s = 0.0f;
							const int16_t* f = src + i * ch;
							if (ch <= 1) {
								s = (float)f[0] * (1.0f / 32768.0f);
							} else {
								s = 0.5f * ((float)f[0] + (float)f[1]) * (1.0f / 32768.0f);
								for (int c = 2; c < ch; c++) s += 0.25f * (float)f[c] * (1.0f / 32768.0f);
							}
							monoBuf[i] = s;
						}
					} else if (isPcm24) {
						const BYTE* src = data + (size_t)offset * (size_t)ch * 3u;
						for (UINT32 i = 0; i < chunk; i++) {
							const BYTE* f = src + (size_t)i * (size_t)ch * 3u;
							auto read24 = [](const BYTE* p) -> float {
								int32_t v = (int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24));
								return (float)v * (1.0f / 2147483648.0f);
							};
							float s = 0.0f;
							if (ch <= 1) {
								s = read24(f);
							} else {
								s = 0.5f * (read24(f) + read24(f + 3));
								for (int c = 2; c < ch; c++) s += 0.25f * read24(f + c * 3);
							}
							monoBuf[i] = s;
						}
					} else if (isPcm32) {
						const int32_t* src = (const int32_t*)data + offset * ch;
						for (UINT32 i = 0; i < chunk; i++) {
							const int32_t* f = src + i * ch;
							float s = 0.0f;
							if (ch <= 1) {
								s = (float)f[0] * (1.0f / 2147483648.0f);
							} else {
								s = 0.5f * ((float)f[0] + (float)f[1]) * (1.0f / 2147483648.0f);
								for (int c = 2; c < ch; c++) s += 0.25f * (float)f[c] * (1.0f / 2147483648.0f);
							}
							monoBuf[i] = s;
						}
					}

					pushMonoSamples(monoBuf, (int)chunk);
					offset += chunk;
				}

				hr = capture->ReleaseBuffer(frames);
				if (FAILED(hr)) break;
				hr = capture->GetNextPacketSize(&packetFrames);
				if (FAILED(hr))
					break;
			}
			if (FAILED(hr))
				break;
		}

		resetCaptureHistory(sampleRate);
		client->Stop();
		capture->Release();
		client->Release();
		if (FAILED(hr) && WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
			setStatus("WASAPI capture interrupted (retrying)", stopEvent);
			if (WaitForSingleObject(stopEvent, 500) != WAIT_TIMEOUT) break;
		}
	}

	if (registered) enumerator->UnregisterEndpointNotificationCallback(notifier);
	if (enumerator) enumerator->Release();
}

void AudioCapture::updateSnapshot(double dt, float gain, float speed, AudioSnapshot& out) {
	if (!isfinite(dt) || dt < 0.0) dt = 0.0;
	if (dt > 0.1) dt = 0.1;
	const float fdt = (float)dt;
	gain = clampf(isfinite(gain) ? gain : 1.0f, 0.0f, 10.0f); // 0: the music moves nothing
	speed = isfinite(speed) ? fmaxf(speed, 0.0f) : 1.0f;

	EnterCriticalSection(&lock_);
	const bool stale = stopping_ || !hasPacket_ || GetTickCount64() - lastPacketTick_ > AUDIO_STALE_MS;
	const int sampleRate = sampleRate_;
	const bool reset = generation_ != lastGeneration_ || (stale && !lastStale_);
	if (reset) resetRenderHistory();
	if (!stale && (reset || analysisSeq_ != lastAnalysisSeq_)) cached_ = latest_;
	const float newKick = stale || gain <= 0.0f ? 0.0f : pendingBeat_;
	pendingBeat_ = 0.0f;
	lastGeneration_ = generation_;
	lastAnalysisSeq_ = analysisSeq_;
	lastStale_ = stale;
	LeaveCriticalSection(&lock_);

	const float rms = cached_.rms;

	// Fast attack, slow release AGC (framerate-independent exponential smoothing)
	float targetPeak = rms * 2.5f;
	float agcAlpha = expSmoothFactor(fdt, (targetPeak > peakGain_) ? 8.0f : 0.4f);
	peakGain_ += (targetPeak - peakGain_) * agcAlpha;
	if (peakGain_ < 0.03f) peakGain_ = 0.03f; // noise floor

	float normScale = (gain / peakGain_) * 0.55f;

	// Convert FFT magnitudes to perceptual dB-like [0..1] scale
	float attack = expSmoothFactor(fdt, 28.0f);
	float release = expSmoothFactor(fdt, 8.5f);

	for (int i = 0; i < 512; i++) {
		// Slight high-frequency tilt compensation so treble stays visible
		float tilt = 1.0f + 2.5f * ((float)i / 512.0f);
		float scaled = cached_.magnitude[i] * normScale * tilt * 6.0f;
		// Soft log compression
		float v = logf(1.0f + scaled * 4.0f) * 0.45f;
		v = clampf(v, 0.0f, 1.0f);

		float cur = smoothFft_[i];
		smoothFft_[i] = cur + (v - cur) * (v > cur ? attack : release);
		out.tex[0][i] = (unsigned char)(clampf(smoothFft_[i], 0.0f, 1.0f) * 255.0f + 0.5f);

		float wv = clampf(cached_.wave[i] * normScale * 0.85f + 0.5f, 0.0f, 1.0f);
		out.tex[1][i] = (unsigned char)(wv * 255.0f + 0.5f);
	}

	// Band averages using actual sample rate (safely clamped to valid bin indices)
	float binHz = fmaxf((float)sampleRate / 1024.0f, 1.0f);
	int bassEnd = bassBinEnd(sampleRate);
	int midEnd = (int)(2200.0f / binHz);
	int trebleEnd = (int)(12000.0f / binHz);
	if (midEnd <= bassEnd) midEnd = bassEnd + 2;
	if (midEnd > 509) midEnd = 509;
	if (trebleEnd <= midEnd) trebleEnd = midEnd + 1;
	if (trebleEnd > 511) trebleEnd = 511;

	float bass = 0.0f, mid = 0.0f, treble = 0.0f;
	for (int i = 1; i <= bassEnd; i++) bass += smoothFft_[i];
	bass /= (float)bassEnd;
	for (int i = bassEnd + 1; i <= midEnd; i++) mid += smoothFft_[i];
	mid /= (float)(midEnd - bassEnd);
	for (int i = midEnd + 1; i <= trebleEnd; i++) treble += smoothFft_[i];
	treble /= (float)(trebleEnd - midEnd);

	float energy = clampf(rms * normScale * 1.4f, 0.0f, 1.0f);

	// Asymmetric attack/release band smoothing (framerate-independent)
	float bandAtk = expSmoothFactor(fdt, 22.0f);
	float bandRel = expSmoothFactor(fdt, 5.5f);
	bassSmooth_ += (bass - bassSmooth_) * (bass > bassSmooth_ ? bandAtk : bandRel);
	midSmooth_ += (mid - midSmooth_) * (mid > midSmooth_ ? bandAtk : bandRel);
	trebleSmooth_ += (treble - trebleSmooth_) * (treble > trebleSmooth_ ? bandAtk : bandRel);
	energySmooth_ += (energy - energySmooth_) * (energy > energySmooth_ ? bandAtk : bandRel);

	// Decay the displayed pulse, then apply the strongest new sample-driven kick once.
	beatValue_ = fmaxf(beatValue_ * expf(-fdt * 5.2f), newKick);

	// Audio-integrated clocks accumulated in double with dt * speed (never teleports on SetSpeed)
	double sdt = dt * (double)speed;
	bassTime_ += sdt * (0.28 + (double)bassSmooth_ * 2.4 + (double)beatValue_ * 1.6);
	midTime_ += sdt * (0.25 + (double)midSmooth_ * 2.1);
	trebleTime_ += sdt * (0.25 + (double)trebleSmooth_ * 2.2);
	beatTime_ += sdt * (0.15 + (double)beatValue_ * 3.4);

	out.bass = bassSmooth_;
	out.mid = midSmooth_;
	out.treble = trebleSmooth_;
	out.energy = energySmooth_;
	out.beat = beatValue_;
	out.bassTime = (float)fmin(bassTime_, (double)FLT_MAX);
	out.midTime = (float)fmin(midTime_, (double)FLT_MAX);
	out.trebleTime = (float)fmin(trebleTime_, (double)FLT_MAX);
	out.beatTime = (float)fmin(beatTime_, (double)FLT_MAX);
	out.sampleRate = sampleRate;
}
