// Audio held back as long as frame generation holds the picture back. With frames generated in between, each real frame is shown about half a
// frame later than the game presented it; sound isn't, so in cutscenes voices would run ahead of lips. Everything the game plays goes through
// Windows' shared audio (WASAPI: IAudioRenderClient, also under XAudio2 and Wwise), so a short delay line there moves it all together.
//   hooks   The vtables of Windows' audio client classes (shared by every instance in the process): IAudioClient::Initialize and GetService tell
//           which format each output has, IAudioRenderClient::GetBuffer / ReleaseBuffer carry the samples. Nothing of the game is changed.
//   delay   Each output: a FIFO of the samples written. Changes of the delay (frames generated or not) fade out and in over 2 ms: no click.
#pragma once
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <cstring>
#include <cmath>
#pragma comment(lib, "ole32.lib")

static std::atomic<float> g_audio_delay_ms{ 0 };   // wanted now: 0 = none
struct audio_line
{
	// fmt: 1 = float32, 2 = int16, 0 = unknown (left alone)
	int fmt = 0; uint32_t ch = 0, rate = 0, frame_bytes = 0; uint32_t delay = 0;   // in frames
	std::vector<uint8_t> fifo; BYTE *data = nullptr; uint32_t asked = 0;
	void set_format(const WAVEFORMATEX *f)
	{
		fmt = 0; if (!f) return;
		const bool ext = f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22;
		const GUID sub = ext ? reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(f)->SubFormat : GUID{};
		const bool is_float = f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (ext && sub == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
		const bool is_pcm = f->wFormatTag == WAVE_FORMAT_PCM || (ext && sub == KSDATAFORMAT_SUBTYPE_PCM);
		if (is_float && f->wBitsPerSample == 32) fmt = 1; else if (is_pcm && f->wBitsPerSample == 16) fmt = 2;
		ch = f->nChannels; rate = f->nSamplesPerSec; frame_bytes = f->nBlockAlign;
		if (!ch || !rate || frame_bytes != ch * (fmt == 1 ? 4u : 2u)) fmt = 0;
	}
	void fade(uint8_t *p, uint32_t frames, bool in) const   // linear, over the frames given
	{
		for (uint32_t i = 0; i < frames; ++i)
		{
			const float g = in ? (i + 0.5f) / frames : 1 - (i + 0.5f) / frames;
			for (uint32_t c = 0; c < ch; ++c)
			{
				uint8_t *s = p + (size_t(i) * ch + c) * (fmt == 1 ? 4 : 2);
				if (fmt == 1) { float v; memcpy(&v, s, 4); v *= g; memcpy(s, &v, 4); }
				else { int16_t v; memcpy(&v, s, 2); v = static_cast<int16_t>(v * g); memcpy(s, &v, 2); }
			}
		}
	}
	float at(const uint8_t *s) const { if (fmt == 1) { float v; memcpy(&v, s, 4); return v; } int16_t v; memcpy(&v, s, 2); return v; }
	void put(uint8_t *s, float v) const { if (fmt == 1) memcpy(s, &v, 4); else { const int16_t q = static_cast<int16_t>(std::fmax(-32768.0f, std::fmin(32767.0f, v))); memcpy(s, &q, 2); } }
	// n frames the game wrote at p (or silence): out go the ones from `delay` frames ago. A change of the delay crossfades from the old stream to
	// the new over 2 ms, and where held-back sound starts after the inserted silence it fades in. True: p now holds sound (not silence).
	bool run(uint8_t *p, uint32_t n, bool silent, float want_ms)
	{
		const uint32_t want = static_cast<uint32_t>(std::lround(std::fmax(0.0f, std::fmin(want_ms, 250.0f)) * rate / 1000.0f));
		if (want == 0 && delay == 0) return !silent;
		const size_t nb = size_t(n) * frame_bytes, at0 = fifo.size(); fifo.resize(at0 + nb);
		if (silent) memset(fifo.data() + at0, 0, nb); else memcpy(fifo.data() + at0, p, nb);
		std::vector<uint8_t> old; const uint32_t f = std::min(n, std::max(1u, rate / 500));
		if (want != delay)
		{
			old.assign(nb, 0); memcpy(old.data(), fifo.data(), std::min(nb, fifo.size()));
			if (want > delay) { const size_t gap = size_t(want - delay) * frame_bytes; fifo.insert(fifo.begin(), gap, 0); fade(fifo.data() + gap, uint32_t(std::min<size_t>(f, (fifo.size() - gap) / frame_bytes)), true); }
			else fifo.erase(fifo.begin(), fifo.begin() + std::min(fifo.size(), size_t(delay - want) * frame_bytes));
			delay = want;
		}
		const size_t ready = std::min(nb, fifo.size());
		memset(p, 0, nb); memcpy(p, fifo.data(), ready); fifo.erase(fifo.begin(), fifo.begin() + ready);
		if (!old.empty())
			for (uint32_t i = 0; i < f; ++i) { const float g = (i + 0.5f) / f; for (uint32_t c = 0; c < ch; ++c) { const size_t o = (size_t(i) * ch + c) * (fmt == 1 ? 4 : 2); put(p + o, at(old.data() + o) * (1 - g) + at(p + o) * g); } }
		return true;
	}
};

static struct
{
	std::mutex m; std::unordered_map<void *, WAVEFORMATEX *> client_fmt; std::unordered_map<void *, audio_line> lines; WAVEFORMATEX *mix = nullptr;
	bool hooked = false; std::atomic<uint64_t> delayed{ 0 };
	HRESULT(STDMETHODCALLTYPE *init)(IAudioClient *, AUDCLNT_SHAREMODE, DWORD, REFERENCE_TIME, REFERENCE_TIME, const WAVEFORMATEX *, LPCGUID) = nullptr;
	HRESULT(STDMETHODCALLTYPE *service)(IAudioClient *, REFIID, void **) = nullptr;
	HRESULT(STDMETHODCALLTYPE *get)(IAudioRenderClient *, UINT32, BYTE **) = nullptr;
	HRESULT(STDMETHODCALLTYPE *rel)(IAudioRenderClient *, UINT32, DWORD) = nullptr;
} au;

static WAVEFORMATEX *au_copy(const WAVEFORMATEX *f)
{
	if (!f) return nullptr; const size_t n = sizeof(WAVEFORMATEX) + f->cbSize; auto *c = static_cast<WAVEFORMATEX *>(malloc(n)); if (c) memcpy(c, f, n); return c;
}
static HRESULT STDMETHODCALLTYPE au_init(IAudioClient *c, AUDCLNT_SHAREMODE m, DWORD fl, REFERENCE_TIME b, REFERENCE_TIME p, const WAVEFORMATEX *f, LPCGUID g)
{
	const HRESULT hr = au.init(c, m, fl, b, p, f, g);
	if (SUCCEEDED(hr) && m == AUDCLNT_SHAREMODE_SHARED) { std::lock_guard<std::mutex> k(au.m); auto &s = au.client_fmt[c]; free(s); s = au_copy(f); }
	return hr;
}
static HRESULT STDMETHODCALLTYPE au_service(IAudioClient *c, REFIID id, void **out)
{
	const HRESULT hr = au.service(c, id, out);
	if (SUCCEEDED(hr) && out && *out && id == __uuidof(IAudioRenderClient))
	{
		std::lock_guard<std::mutex> k(au.m); const auto it = au.client_fmt.find(c);
		au.lines[*out] = audio_line(); au.lines[*out].set_format(it != au.client_fmt.end() ? it->second : au.mix);
	}
	return hr;
}
static HRESULT STDMETHODCALLTYPE au_get(IAudioRenderClient *r, UINT32 n, BYTE **data)
{
	const HRESULT hr = au.get(r, n, data);
	if (SUCCEEDED(hr) && data) { std::lock_guard<std::mutex> k(au.m); auto it = au.lines.find(r); if (it == au.lines.end()) { it = au.lines.emplace(r, audio_line()).first; it->second.set_format(au.mix); } it->second.data = *data; it->second.asked = n; }
	return hr;
}
static HRESULT STDMETHODCALLTYPE au_rel(IAudioRenderClient *r, UINT32 n, DWORD flags)
{
	{
		std::lock_guard<std::mutex> k(au.m); const auto it = au.lines.find(r);
		if (it != au.lines.end() && it->second.fmt && it->second.data && n && n <= it->second.asked)
		{
			const float want = g_audio_delay_ms.load(std::memory_order_relaxed);
			if (want > 0 || it->second.delay)
			{
				if (it->second.run(it->second.data, n, (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0, want)) flags &= ~static_cast<DWORD>(AUDCLNT_BUFFERFLAGS_SILENT);
				if (it->second.delay) ++au.delayed;
			}
			it->second.data = nullptr;
		}
	}
	return au.rel(r, n, flags);
}
template <class F> static bool au_patch(void *obj, int slot, void *mine, F &orig)
{
	void **vt = *static_cast<void ***>(obj); DWORD old = 0;
	if (vt[slot] == mine) return true;
	if (!VirtualProtect(&vt[slot], sizeof(void *), PAGE_READWRITE, &old)) return false;
	orig = reinterpret_cast<F>(vt[slot]); vt[slot] = mine; VirtualProtect(&vt[slot], sizeof(void *), old, &old); return true;
}
// Once: with an audio client of our own on the default output, find Windows' vtables and put the hooks in. False: no audio output, nothing changed.
static bool audio_delay_install()
{
	if (au.hooked) return true;
	const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	IMMDeviceEnumerator *e = nullptr; IMMDevice *d = nullptr; IAudioClient *c = nullptr; IAudioRenderClient *r = nullptr; WAVEFORMATEX *mix = nullptr; bool ok = false;
	if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e))) && SUCCEEDED(e->GetDefaultAudioEndpoint(eRender, eConsole, &d)) &&
		SUCCEEDED(d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&c))) && SUCCEEDED(c->GetMixFormat(&mix)) &&
		SUCCEEDED(c->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, mix, nullptr)) && SUCCEEDED(c->GetService(IID_PPV_ARGS(&r))))
	{
		std::lock_guard<std::mutex> k(au.m); au.mix = au_copy(mix);
		ok = au_patch(c, 3, reinterpret_cast<void *>(&au_init), au.init) && au_patch(c, 14, reinterpret_cast<void *>(&au_service), au.service) &&
			au_patch(r, 3, reinterpret_cast<void *>(&au_get), au.get) && au_patch(r, 4, reinterpret_cast<void *>(&au_rel), au.rel);
	}
	if (mix) CoTaskMemFree(mix); if (r) r->Release(); if (c) c->Release(); if (d) d->Release(); if (e) e->Release();
	if (SUCCEEDED(co)) CoUninitialize();
	au.hooked = ok; return ok;
}
