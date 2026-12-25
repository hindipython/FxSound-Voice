// Self-check of the device handling and the capture loop against a fake WASAPI with a virtual clock. AGPL-3.0.
// Exit code 0 = pass. Not part of audiopassthru.vcxproj. Compile this file together with src/AudioPassthru/*.cpp and
// src/sndDevices/*.cpp, all with -DCoCreateInstance=TestCoCreateInstance -DSleep=TestSleep -DGetTickCount64=TestTickCount,
// and link the rest of audiopassthru. It deletes HKCU\Software\DFX, where FxSound keeps its last used devices.
#include "u_AudioPassthru.h"
#include "u_sndDevices.h"
#include "PolicyConfig.h"
#include "DfxDsp.h"
#include "reg.h"
#include <Functiondiscoverykeys_devpkey.h>
#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

// ---------------------------------------------------------------- the fake system
struct Dev { std::wstring id, name; DWORD state = DEVICE_STATE_ACTIVE; int rate = 48000, channels = 2; };
static std::vector<Dev> devs;
static std::wstring default_id;
static std::wstring gone;	// the state of this device can't be read
static int enumerations, set_formats, live;
static void (*on_default_set)();	// called after the default device has been set
static void (*on_sleep)();
static ULONGLONG now = 100000;		// ms

static const int RATE = 48000, PACKET = 480;
struct Stream { bool started = false; ULONGLONG t0 = 0; UINT32 size = 0; };
static Stream capture, render;
static long long captured_to, played;			// frame numbers
static std::deque<float> queue;					// frames waiting to be played, a frame carries its own number
static UINT32 played_steps;

static long long recorded() { return capture.started ? (long long)((now - capture.t0) / 10) * PACKET : 0; }
static void advance()	// playback takes 10 ms at a time
{
	if (!render.started) return;
	for (; render.t0 + 10 <= now; render.t0 += 10)
		for (int i = 0; i < PACKET && !queue.empty(); i++) { played = (long long)queue.front(); queue.pop_front(); }
}

extern "C" void WINAPI TestSleep(DWORD ms) { now += ms; advance(); if (on_sleep) on_sleep(); }
extern "C" ULONGLONG WINAPI TestTickCount() { return now; }

template <class I> struct Obj : I
{
	LONG refs = 1;
	Obj() { live++; }
	virtual ~Obj() { live--; }
	ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
	ULONG STDMETHODCALLTYPE Release() override { ULONG r = --refs; if (r == 0) delete this; return r; }
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **p) override { AddRef(); *p = this; return S_OK; }
};

static WAVEFORMATEXTENSIBLE *makeFormat(const Dev &d)
{
	auto f = (WAVEFORMATEXTENSIBLE *)CoTaskMemAlloc(sizeof(WAVEFORMATEXTENSIBLE));
	memset(f, 0, sizeof(*f));
	f->Format = { WAVE_FORMAT_EXTENSIBLE, (WORD)d.channels, (DWORD)d.rate, (DWORD)(d.rate * d.channels * 4), (WORD)(d.channels * 4), 32, 22 };
	f->dwChannelMask = d.channels == 2 ? 3 : 0;
	return f;
}

struct Capture : Obj<IAudioCaptureClient>
{
	std::vector<float> data;
	HRESULT STDMETHODCALLTYPE GetBuffer(BYTE **p, UINT32 *n, DWORD *flags, UINT64 *, UINT64 *) override
	{
		data.resize(PACKET * 2);
		for (int i = 0; i < PACKET * 2; i++) data[i] = (float)(captured_to + i / 2);
		*p = (BYTE *)data.data(); *n = PACKET; *flags = 0; return S_OK;
	}
	HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 n) override { captured_to += n; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetNextPacketSize(UINT32 *n) override
	{
		captured_to = (std::max)(captured_to, recorded() - (long long)capture.size);	// overflow loses the oldest
		*n = captured_to < recorded() ? PACKET : 0; return S_OK;
	}
};

struct Render : Obj<IAudioRenderClient>
{
	std::vector<float> data;
	HRESULT STDMETHODCALLTYPE GetBuffer(UINT32 n, BYTE **p) override { data.assign(n * 2, 0.f); *p = (BYTE *)data.data(); return S_OK; }
	HRESULT STDMETHODCALLTYPE ReleaseBuffer(UINT32 n, DWORD) override { for (UINT32 i = 0; i < n; i++) queue.push_back(data[i * 2]); return S_OK; }
};

struct Client : Obj<IAudioClient>
{
	Dev d; Stream *s = nullptr;
	HRESULT STDMETHODCALLTYPE Initialize(AUDCLNT_SHAREMODE, DWORD flags, REFERENCE_TIME t, REFERENCE_TIME, const WAVEFORMATEX *f, LPCGUID) override
	{
		s = (flags & AUDCLNT_STREAMFLAGS_LOOPBACK) ? &capture : &render;
		*s = Stream(); s->size = (UINT32)(t * f->nSamplesPerSec / 10000000); return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32 *n) override { *n = s->size; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32 *n) override { advance(); *n = (UINT32)queue.size(); return S_OK; }
	HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE, const WAVEFORMATEX *, WAVEFORMATEX **) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX **f) override { *f = (WAVEFORMATEX *)makeFormat(d); return S_OK; }
	HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME *, REFERENCE_TIME *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE Start() override { s->started = true; s->t0 = now; return S_OK; }
	HRESULT STDMETHODCALLTYPE Stop() override { s->started = false; return S_OK; }
	HRESULT STDMETHODCALLTYPE Reset() override { return S_OK; }
	HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetService(REFIID iid, void **p) override
	{
		if (iid == __uuidof(IAudioCaptureClient)) *p = static_cast<IAudioCaptureClient *>(new Capture);
		else *p = static_cast<IAudioRenderClient *>(new Render);
		return S_OK;
	}
};

struct Volume : Obj<IAudioEndpointVolume>
{
	HRESULT STDMETHODCALLTYPE RegisterControlChangeNotify(IAudioEndpointVolumeCallback *c) override { c->AddRef(); return S_OK; }
	HRESULT STDMETHODCALLTYPE UnregisterControlChangeNotify(IAudioEndpointVolumeCallback *c) override { c->Release(); return S_OK; }
	HRESULT STDMETHODCALLTYPE GetChannelCount(UINT *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetMasterVolumeLevel(float, LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE SetMasterVolumeLevelScalar(float, LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE GetMasterVolumeLevel(float *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetMasterVolumeLevelScalar(float *v) override { *v = 1; return S_OK; }
	HRESULT STDMETHODCALLTYPE SetChannelVolumeLevel(UINT, float, LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE SetChannelVolumeLevelScalar(UINT, float, LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE GetChannelVolumeLevel(UINT, float *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetChannelVolumeLevelScalar(UINT, float *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetMute(BOOL, LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE GetMute(BOOL *m) override { *m = FALSE; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetVolumeStepInfo(UINT *, UINT *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE VolumeStepUp(LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE VolumeStepDown(LPCGUID) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetVolumeRange(float *, float *, float *) override { return E_NOTIMPL; }
};

struct Props : Obj<IPropertyStore>
{
	Dev d;
	HRESULT STDMETHODCALLTYPE GetCount(DWORD *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetAt(DWORD, PROPERTYKEY *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetValue(REFPROPERTYKEY key, PROPVARIANT *v) override
	{
		if (key == PKEY_AudioEndpoint_FormFactor) { v->vt = VT_UI4; v->uintVal = Speakers; return S_OK; }
		v->vt = VT_LPWSTR; v->pwszVal = (LPWSTR)CoTaskMemAlloc((d.name.size() + 1) * sizeof(wchar_t));
		wcscpy(v->pwszVal, d.name.c_str()); return S_OK;
	}
	HRESULT STDMETHODCALLTYPE SetValue(REFPROPERTYKEY, REFPROPVARIANT) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE Commit() override { return S_OK; }
};

struct Device : Obj<IMMDevice>
{
	Dev d;
	HRESULT STDMETHODCALLTYPE Activate(REFIID iid, DWORD, PROPVARIANT *, void **p) override
	{
		if (d.state != DEVICE_STATE_ACTIVE) { *p = nullptr; return AUDCLNT_E_DEVICE_INVALIDATED; }
		if (iid == __uuidof(IAudioClient)) { auto c = new Client; c->d = d; *p = static_cast<IAudioClient *>(c); }
		else *p = static_cast<IAudioEndpointVolume *>(new Volume);
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD, IPropertyStore **p) override { auto s = new Props; s->d = d; *p = s; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetId(LPWSTR *p) override
	{
		*p = (LPWSTR)CoTaskMemAlloc((d.id.size() + 1) * sizeof(wchar_t)); wcscpy(*p, d.id.c_str()); return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetState(DWORD *s) override { if (d.id == gone) return E_FAIL; *s = d.state; return S_OK; }
};
static IMMDevice *makeDevice(const Dev &d) { auto p = new Device; p->d = d; return p; }

struct Collection : Obj<IMMDeviceCollection>
{
	std::vector<Dev> list = devs;
	HRESULT STDMETHODCALLTYPE GetCount(UINT *n) override { *n = (UINT)list.size(); return S_OK; }
	HRESULT STDMETHODCALLTYPE Item(UINT i, IMMDevice **p) override { *p = makeDevice(list[i]); return S_OK; }
};

struct Enumerator : Obj<IMMDeviceEnumerator>
{
	HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow, DWORD, IMMDeviceCollection **p) override { enumerations++; *p = new Collection; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow, ERole, IMMDevice **p) override
	{
		for (auto &d : devs) if (d.id == default_id) { *p = makeDevice(d); return S_OK; }
		*p = nullptr; return E_FAIL;
	}
	HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR, IMMDevice **) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient *) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient *) override { return S_OK; }
};

struct Policy : Obj<IPolicyConfigVista>
{
	HRESULT GetMixFormat(PCWSTR, WAVEFORMATEX **) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR id, INT, WAVEFORMATEXTENSIBLE **f) override
	{
		for (auto &d : devs) if (d.id == id) { *f = makeFormat(d); return S_OK; }
		return E_FAIL;
	}
	HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR id, WAVEFORMATEXTENSIBLE *f, WAVEFORMATEXTENSIBLE *) override
	{
		set_formats++;
		for (auto &d : devs) if (d.id == id) { d.rate = f->Format.nSamplesPerSec; d.channels = f->Format.nChannels; }
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, struct DeviceShareMode *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, struct DeviceShareMode *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY &, PROPVARIANT *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY &, PROPVARIANT *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole) override { default_id = id; if (on_default_set) on_default_set(); return S_OK; }
	HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) override { return E_NOTIMPL; }
};

extern "C" HRESULT WINAPI TestCoCreateInstance(REFCLSID, LPUNKNOWN, DWORD, REFIID iid, LPVOID *p)
{
	if (iid == __uuidof(IPolicyConfigVista)) *p = static_cast<IPolicyConfigVista *>(new Policy);
	else *p = static_cast<IMMDeviceEnumerator *>(new Enumerator);
	return S_OK;
}

int DfxDsp::setSignalFormat(int, int, int, int) { return 0; }
int DfxDsp::processAudio(short *, short *, int, int) { return 0; }

// ---------------------------------------------------------------- the checks
static sndDevicesHdlType h;
static PT_HANDLE *hp = (PT_HANDLE *)&h;
static const wchar_t *SPEAKERS = L"{spk}", *HEADPHONES = L"{hp}", *DFX = L"{dfx}";

static void setup(DWORD headphones_state, const wchar_t *default_device)
{
	devs = { { SPEAKERS, L"Speakers" }, { HEADPHONES, L"Headphones", headphones_state }, { DFX, L"FxSound Speakers (FxSound Audio Enhancer)" } };
	default_id = default_device;
	on_default_set = nullptr; on_sleep = nullptr; gone.clear();
	now += 100000; capture = render = Stream(); captured_to = played = 0; queue.clear();
}

static int reinit()
{
	int real, enabled, status;
	int ret = sndDevicesReInit(hp, SND_DEVICES_INIT_FOR_PROCESSING, &real, &enabled, &status);
	return ret != OKAY ? 1000 : status;
}

static void step()
{
	float *buffer; int n, flag; WAVEFORMATEX *f;
	sndDevicesDoCapture(hp, &buffer, &n, &f, &flag);
	CHECK(flag == SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS);
	sndDevicesDoPlayback(hp, &flag);
	CHECK(flag == SND_DEVICES_CAPTURE_PLAYBACK_SUCCESS);
}
static void run(ULONGLONG ms) { for (ULONGLONG end = now + ms; now < end;) step(); }
static int delayMs() { advance(); return (int)((recorded() - played) * 1000 / RATE); }

static void defaultChanged() { h.DeviceEvents.OnDefaultDeviceChanged(eRender, eMultimedia, SPEAKERS); }

int main()
{
	int status, flag;
	setvbuf(stdout, NULL, _IONBF, 0);
	setup(DEVICE_STATE_ACTIVE, HEADPHONES);
	CHECK(sndDevicesInit(hp, NULL, SND_DEVICES_INIT_FOR_PROCESSING, 0, &status) == OKAY && status == 0);
	CHECK(h.pwszID[h.playbackDeviceNum] == std::wstring(HEADPHONES) && default_id == DFX);

	// The headphones are pulled out: they stay listed, but the sound has to go to the speakers.
	devs[1].state = DEVICE_STATE_UNPLUGGED;
	sndDevicesRestoreDefaultDevice(hp, &flag);
	default_id = DFX;
	status = reinit();
	printf("unplugged headphones: status %d, playback %d (0 = speakers)\n", status, h.playbackDeviceNum);
	CHECK(status == 0 && h.playbackDeviceNum == 0);
	default_id = DFX;
	sndDevicesWriteToRegistry(hp, REG_CURRENT_USER, (wchar_t *)SND_DEVICES_REGISTRY_MOST_RECENT_PLAYBACK_WIDE, (wchar_t *)HEADPHONES);
	sndDevicesRestoreDefaultDevice(hp, &flag);
	CHECK(default_id == SPEAKERS);

	// The app deletes these registry keys on its first run after an update: stay on the device in use, and give it back on exit.
	setup(DEVICE_STATE_ACTIVE, HEADPHONES);
	reinit();
	RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\DFX");
	reinit();
	printf("registry deleted: playback %d (1 = headphones)\n", h.playbackDeviceNum);
	CHECK(h.playbackDeviceNum == 1);
	RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\DFX");
	sndDevicesRestoreDefaultDevice(hp, &flag);
	CHECK(default_id == HEADPHONES);

	// Nothing but unplugged devices.
	setup(DEVICE_STATE_UNPLUGGED, DFX);
	devs[0].state = DEVICE_STATE_UNPLUGGED; default_id = DFX;
	status = reinit();
	printf("everything unplugged: status %d\n", status);
	CHECK(status == SND_DEVICES_DEVICE_NOT_PRESENT);

	// The format of the FxSound device is only set when it differs, setting it interrupts whatever plays.
	setup(DEVICE_STATE_ACTIVE, DFX);
	reinit(); set_formats = 0; reinit(); reinit();
	printf("same format again: set %d times\n", set_formats);
	CHECK(set_formats == 0);
	devs[0].rate = devs[1].rate = 44100; reinit();
	CHECK(set_formats == 1 && devs[2].rate == 44100);

	// Another device becomes the default while the reinit runs: the thread must not start as if nothing happened.
	setup(DEVICE_STATE_ACTIVE, DFX);
	on_default_set = defaultChanged;
	reinit();
	on_default_set = nullptr;
	sndDevicesStartStopCapture(hp, SND_DEVICES_START_CAPTURE);
	printf("default changed during reinit: stop flag %d\n", h.stopAudioCaptureAndPlaybackLoop);
	CHECK(h.stopAudioCaptureAndPlaybackLoop == 1);
	// A change before the devices are listed is already in the list.
	on_sleep = defaultChanged;
	reinit();
	on_sleep = nullptr;
	sndDevicesStartStopCapture(hp, SND_DEVICES_START_CAPTURE);
	CHECK(h.stopAudioCaptureAndPlaybackLoop == 0);

	// The delay after the audio thread was held up must be the same as before.
	for (int stall : { 90, 120, 150, 400 })
	{
		setup(DEVICE_STATE_ACTIVE, DFX);
		reinit();
		sndDevicesStartStopCapture(hp, SND_DEVICES_START_CAPTURE);
		run(3000);
		int before = delayMs();
		TestSleep(stall);
		run(3000);
		printf("held up for %d ms: delay %d ms before, %d ms after\n", stall, before, delayMs());
		CHECK(delayMs() <= before + 10);
	}

	// Nothing leaks.
	setup(DEVICE_STATE_ACTIVE, DFX);
	for (int i = 0; i < 6; i++) { devs.push_back({ L"{x" + std::to_wstring(i) + L"}", L"X" }); }
	reinit(); reinit(); int once = live; for (int i = 0; i < 20; i++) reinit();
	printf("COM objects: %d, after 20 more reinits %d\n", once, live);
	CHECK(live == once);
	// A device that goes away while it is listed does not take the others with it.
	setup(DEVICE_STATE_ACTIVE, DFX);
	gone = HEADPHONES;
	CHECK(reinit() == 0 && h.playbackDeviceNum == 0);

	// A lasting error (the registry can't be written): few retries, and Windows plays through the real device meanwhile.
	setup(DEVICE_STATE_ACTIVE, HEADPHONES);
	static AudioPassthruPrivate passthru;
	CHECK(passthru.init() == OKAY && default_id == DFX);
	HKEY key;
	RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\DFX");
	RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DFX", 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &key, NULL);
	enumerations = 0;
	for (int i = 0; i < 300; i++) { now += 100; passthru.processTimer(); }
	printf("failing for 30 s: %d device scans, default device %ls\n", enumerations, default_id.c_str());
	CHECK(enumerations <= 10 && default_id == HEADPHONES);
	RegCloseKey(key);
	RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\DFX");

	// Only the default playback device counts: another microphone or call device must not change what FxSound takes for it.
	setup(DEVICE_STATE_ACTIVE, DFX);
	reinit();
	h.DeviceEvents.OnDefaultDeviceChanged(eCapture, eMultimedia, L"{mic}");
	int after_mic = h.defaultDeviceNum;
	h.DeviceEvents.OnDefaultDeviceChanged(eRender, eCommunications, SPEAKERS);
	printf("default device %d, after another microphone %d, after another call device %d\n", h.dfxDeviceNum, after_mic, h.defaultDeviceNum);
	CHECK(after_mic == h.dfxDeviceNum && h.defaultDeviceNum == h.dfxDeviceNum);
	h.DeviceEvents.OnDefaultDeviceChanged(eRender, eMultimedia, SPEAKERS);
	CHECK(h.defaultDeviceNum == 0);

	// A new mono device is not used, and FxSound must not be taken for the new device instead: it would play into itself.
	setup(DEVICE_STATE_ACTIVE, DFX);
	devs.insert(devs.begin() + 2, { { L"{a}", L"A" }, { L"{b}", L"B" } });
	reinit();
	devs.erase(devs.begin() + 2, devs.begin() + 4);
	default_id = DFX; reinit(); reinit();
	devs.insert(devs.begin() + 2, { L"{mono}", L"Mono", DEVICE_STATE_ACTIVE, 48000, 1 });
	status = reinit();
	printf("new mono device: status %d, playback %d, FxSound %d\n", status, h.playbackDeviceNum, h.dfxDeviceNum);
	CHECK(status == 0 && h.playbackDeviceNum >= 0 && h.playbackDeviceNum < 2);

	// The headphones were swapped for others at once (dock, sleep). The next new device is the one to use, not those.
	setup(DEVICE_STATE_ACTIVE, DFX);
	reinit(); reinit();
	devs[1] = { L"{hp2}", L"Other headphones" };
	reinit(); reinit();
	devs.push_back({ L"{new}", L"New" });
	reinit();
	printf("new device after a swap: playback %d (3 = the new one)\n", h.playbackDeviceNum);
	CHECK(h.playbackDeviceNum == 3);

	// More devices than there is room for.
	setup(DEVICE_STATE_ACTIVE, DFX);
	for (int i = 0; i < 80; i++) { devs.push_back({ L"{x" + std::to_wstring(i) + L"}", L"X" }); }
	int num; BOOL changed = TRUE;
	sndDevices_GetAll(hp, &num);
	sndCheckDeviceChanges(hp, &changed);
	printf("83 devices: %d listed, changed %d\n", num, changed);
	CHECK(num == SND_DEVICES_MAX_NUM_DEVICES && !changed);

	printf(failures ? "%d FAILED\n" : "all passed\n", failures);
	ExitProcess(failures != 0);
}
