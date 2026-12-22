// Self-check of the dialogue mixer inside DfxDsp: audio path, format changes, presets. AGPL-3.0.
// Usage: DfxDspTest "Movie Voice.fac" <writable directory>. Exit code 0 = pass.
// Built and run by .github/workflows/windows-build.yml; not part of DfxDsp.vcxproj.
#include "DfxDsp.h"
#include "voice/voice.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>
#include <vector>

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

typedef std::vector<float> Buffer; // interleaved

static Buffer makeSignal(int nch, int rate, int frames)
{
	Buffer b(static_cast<size_t>(nch) * frames);
	for (int i = 0; i < frames; i++)
		for (int c = 0; c < nch; c++)
			b[static_cast<size_t>(i) * nch + c] = 0.1f * static_cast<float>(std::sin(6.283185 * (300.0 + 170.0 * c) * i / rate));
	return b;
}

// Same call order as AudioPassthruPrivate::threadWorker(): format, then in-place processing, for every buffer.
static Buffer run(DfxDsp &dsp, Buffer b, int nch, int rate, int block)
{
	int frames = static_cast<int>(b.size()) / nch;
	for (int done = 0; done < frames; done += block)
	{
		int n = frames - done < block ? frames - done : block;
		short *p = reinterpret_cast<short *>(b.data() + static_cast<size_t>(done) * nch);
		dsp.setSignalFormat(32, nch, rate, 32);
		CHECK(dsp.processAudio(p, p, n, 0) == 0);
	}
	return b;
}

static Buffer runVoiceOnly(Buffer b, int nch, int rate, int block, float voice, float front, float back)
{
	fxvoice *v = fxvoice_new(rate);
	std::vector<Buffer> planes(nch, Buffer(block));
	std::vector<float *> channels(nch);
	int frames = static_cast<int>(b.size()) / nch;

	fxvoice_set_amount(v, voice);
	fxvoice_set_front(v, front);
	fxvoice_set_back(v, back);
	for (int c = 0; c < nch; c++)
		channels[c] = planes[c].data();
	for (int done = 0; done < frames; done += block)
	{
		int n = frames - done < block ? frames - done : block;
		float *p = b.data() + static_cast<size_t>(done) * nch;
		for (int i = 0; i < n * nch; i++)
			planes[i % nch][i / nch] = p[i];
		fxvoice_process(v, channels.data(), nch, n);
		for (int i = 0; i < n * nch; i++)
			p[i] = planes[i % nch][i / nch];
	}
	fxvoice_free(v);
	return b;
}

static float maxDiff(const Buffer &a, const Buffer &b)
{
	float d = 0.0f;
	for (size_t i = 0; i < a.size(); i++)
	{
		if (!std::isfinite(a[i]) || !std::isfinite(b[i]))
			return std::numeric_limits<float>::infinity();
		d = std::fmax(d, std::fabs(a[i] - b[i]));
	}
	return d;
}

static void setMix(DfxDsp &dsp, float voice, float front, float back)
{
	dsp.setEffectValue(DfxDsp::Voice, voice);
	dsp.setEffectValue(DfxDsp::Front, front);
	dsp.setEffectValue(DfxDsp::Back, back);
}

static bool near(float a, float b, float tolerance = 1e-3f)
{
	return std::fabs(a - b) <= tolerance;
}

static std::string readFile(const std::wstring &path)
{
	std::ifstream f(path.c_str());
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

// Another preset in the middle of a sound must not pop.
static void checkPresetSwitch(DfxDsp &dsp, std::wstring dir)
{
	for (float gain : { 6.0f, -6.0f })
	{
		for (int b = 0; b < 10; b++)
			dsp.setEqBandBoostCut(b, gain);
		CHECK(dsp.savePreset(gain > 0.0f ? L"Loud" : L"Quiet", dir) == 0);
	}
	CHECK(dsp.loadPreset(dir + L"\\Loud.fac") == 0);

	Buffer sine = makeSignal(2, 48000, 4800);
	run(dsp, sine, 2, 48000, 480);
	std::atomic<bool> stop{ false };
	float previous[2] = {}, steady = 0.0f, worst = 0.0f;
	std::atomic<bool> switching{ false };
	std::thread audio([&] {
		auto next = std::chrono::steady_clock::now();
		for (int block = 0; !stop; block++)
		{
			Buffer out = run(dsp, Buffer(sine.begin() + block % 10 * 960, sine.begin() + block % 10 * 960 + 960), 2, 48000, 480);
			float &jump = switching ? worst : steady;
			for (int i = 0; i < 960; i++)
			{
				if (block > 0)
					jump = (std::max)(jump, std::fabs(out[i] - previous[i % 2]));
				previous[i % 2] = out[i];
			}
			std::this_thread::sleep_until(next += std::chrono::milliseconds(10));
		}
	});
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	switching = true;
	for (int i = 0; i < 20; i++)
	{
		CHECK(dsp.loadPreset(dir + (i % 2 ? L"\\Loud.fac" : L"\\Quiet.fac")) == 0);
		std::this_thread::sleep_for(std::chrono::milliseconds(120));
	}
	stop = true;
	audio.join();
	printf("preset switch: biggest step %g, without a switch %g\n", worst, steady);
	CHECK(steady > 0.0f && worst < steady * 1.3f);
}

// The equalizer keeps what the user set, whatever the audio thread does meanwhile.
static void checkEqualizer(DfxDsp &dsp)
{
	Buffer sine = makeSignal(2, 48000, 4800), silence(sine.size());
	dsp.eqOn(true);
	dsp.setNumBands(10);
	for (int b = 0; b < 10; b++)
		dsp.setEqBandBoostCut(b, 0.0f);
	run(dsp, sine, 2, 48000, 480);

	// Slider moves while sound plays: every value must stick.
	std::atomic<bool> stop{ false };
	std::thread audio([&] { while (!stop) run(dsp, sine, 2, 48000, 480); });
	int lost = 0;
	for (int i = 0; i < 300; i++)
	{
		float gain = (i % 23) - 11.0f;
		dsp.setEqBandBoostCut(i % 10, gain);
		std::this_thread::sleep_for(std::chrono::milliseconds(3));
		lost += !near(dsp.getEqBandBoostCut(i % 10), gain);
	}
	stop = true;
	audio.join();
	printf("equalizer: %d of 300 slider moves lost\n", lost);
	CHECK(lost == 0);

	// A new number of bands carries the curve over: the treble boost stays in the treble.
	for (int b = 0; b < 10; b++)
		dsp.setEqBandBoostCut(b, b == 9 ? 6.0f : 0.0f);
	run(dsp, sine, 2, 48000, 480);
	dsp.setNumBands(31);
	run(dsp, sine, 2, 48000, 480);
	printf("10 to 31 bands: band 10 %g dB, band 31 %g dB\n", dsp.getEqBandBoostCut(9), dsp.getEqBandBoostCut(30));
	CHECK(near(dsp.getEqBandBoostCut(9), 0.0f) && near(dsp.getEqBandBoostCut(30), 6.0f));
	dsp.setNumBands(10);

	// Filter Q keeps the band frequencies and acts at once, also at the engine's default rate of 44100 Hz.
	dsp.setEqBandFrequency(9, 13500.0f);
	dsp.setEqBandBoostCut(1, 12.0f);
	Buffer in = makeSignal(2, 44100, 22050), narrow, wide;
	dsp.setFilterQ(3.0f);
	run(dsp, in, 2, 44100, 441);
	narrow = run(dsp, in, 2, 44100, 441);
	dsp.setFilterQ(1.0f);
	run(dsp, in, 2, 44100, 441);
	wide = run(dsp, in, 2, 44100, 441);
	Buffer zero(in.size());
	printf("filter Q: band 10 at %g Hz, peak %g with Q 3, %g with Q 1\n", dsp.getEqBandFrequency(9), maxDiff(narrow, zero), maxDiff(wide, zero));
	CHECK(near(dsp.getEqBandFrequency(9), 13500.0f));
	CHECK(maxDiff(narrow, zero) < 0.9f * maxDiff(wide, zero));

	// A headset at 16 kHz cannot play the top bands, but must not erase their settings.
	dsp.setEqBandBoostCut(9, 6.0f);
	run(dsp, makeSignal(2, 16000, 1600), 2, 16000, 160);
	run(dsp, sine, 2, 48000, 480);
	printf("after a 16 kHz device: band 10 %g dB\n", dsp.getEqBandBoostCut(9));
	CHECK(near(dsp.getEqBandBoostCut(9), 6.0f));

	// A band that comes back from 0 dB must not replay the sound it was switched off with.
	for (int b = 0; b < 10; b++)
		dsp.setEqBandBoostCut(b, 0.0f);
	run(dsp, silence, 2, 48000, 480);
	dsp.setEqBandBoostCut(0, 12.0f);
	Buffer loud(9600);
	for (size_t i = 0; i < loud.size(); i++)
		loud[i] = 0.5f * static_cast<float>(std::sin(6.283185 * 60.0 * (i / 2) / 48000));
	run(dsp, loud, 2, 48000, 480);
	dsp.setEqBandBoostCut(0, 0.0f);
	for (int i = 0; i < 20; i++)
		run(dsp, silence, 2, 48000, 480);
	dsp.setEqBandBoostCut(0, 12.0f);
	float click = maxDiff(run(dsp, silence, 2, 48000, 480), silence);
	printf("band back from 0 dB in silence: peak %g\n", click);
	CHECK(click < 1e-4f);
	dsp.setEqBandBoostCut(0, 0.0f);

	// The same for the effects.
	for (auto effect : { DfxDsp::Fidelity, DfxDsp::Ambience, DfxDsp::Surround, DfxDsp::DynamicBoost, DfxDsp::Bass })
	{
		dsp.setEffectValue(effect, 8.0f);
		run(dsp, loud, 2, 48000, 480);
		dsp.setEffectValue(effect, 0.0f);
		for (int i = 0; i < 20; i++)
			run(dsp, silence, 2, 48000, 480);
		dsp.setEffectValue(effect, 8.0f);
		click = maxDiff(run(dsp, silence, 2, 48000, 480), silence);
		dsp.setEffectValue(effect, 0.0f);
		printf("effect %d back from 0 in silence: peak %g\n", effect, click);
		CHECK(click < 1e-3f);
	}
}

int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	std::string preset_arg = argv[1], dir_arg = argv[2];
	std::wstring preset(preset_arg.begin(), preset_arg.end()), dir(dir_arg.begin(), dir_arg.end());

	DfxDsp dsp;
	for (int e = 0; e < DfxDsp::NumEffects; e++)
		dsp.setEffectValue(static_cast<DfxDsp::Effect>(e), 0.0f);
	dsp.eqOn(false);
	dsp.powerOn(true);

	// The engine alone is not transparent (36 frames of delay, gain 0.966), so compare with the same engine fed by a separate fxvoice.
	// Rates and channel counts change on the fly; the 88200 Hz buffer in between restarts the engine and the mixer.
	const struct { int nch, rate; } formats[] = { { 2, 48000 }, { 6, 48000 }, { 8, 48000 }, { 2, 44100 }, { 2, 96000 }, { 2, 192000 }, { 4, 48000 }, { 2, 48000 } };
	for (auto &f : formats)
	{
		Buffer in = makeSignal(f.nch, f.rate, f.rate / 2);

		setMix(dsp, 0.0f, 0.0f, 0.0f);
		run(dsp, makeSignal(2, 88200, 480), 2, 88200, 480);
		Buffer neutral = run(dsp, in, f.nch, f.rate, 256);
		run(dsp, makeSignal(2, 88200, 480), 2, 88200, 480);
		Buffer expected = run(dsp, runVoiceOnly(in, f.nch, f.rate, 256, 0.7f, -6.0f, -12.0f), f.nch, f.rate, 256);

		setMix(dsp, 7.0f, -6.0f, -12.0f);
		run(dsp, makeSignal(2, 88200, 480), 2, 88200, 480);
		Buffer mixed = run(dsp, in, f.nch, f.rate, 256);

		float error = maxDiff(mixed, expected), effect = maxDiff(mixed, neutral);
		printf("%d ch %6d Hz: error %g, effect %g\n", f.nch, f.rate, error, effect);
		CHECK(error < 1e-6f);
		CHECK(f.nch == 4 ? effect == 0.0f : effect > 0.01f);

		// Power off must end up as the input again.
		dsp.powerOn(false);
		run(dsp, in, f.nch, f.rate, 480);
		CHECK(maxDiff(run(dsp, in, f.nch, f.rate, 480), in) < 1e-6f);
		dsp.powerOn(true);
	}

	// Odd block sizes, and bad samples must not stick.
	for (int block : { 1, 7, 441, 4096, 20000 })
		CHECK(std::isfinite(maxDiff(run(dsp, makeSignal(2, 48000, 24000), 2, 48000, block), makeSignal(2, 48000, 24000))));

	// Preset round trip: Movie Voice, our save, our export, and an old preset without the new lines.
	CHECK(dsp.loadPreset(preset) == 0);
	float voice = dsp.getEffectValue(DfxDsp::Voice), front = dsp.getEffectValue(DfxDsp::Front), back = dsp.getEffectValue(DfxDsp::Back);
	printf("Movie Voice: voice %g, front %g dB, back %g dB\n", voice, front * 10, back * 10);
	CHECK(voice >= 0.0f && voice <= 1.0f);

	setMix(dsp, 6.0f, -5.0f, -11.0f);
	CHECK(dsp.savePreset(L"Test Mix", dir) == 0);
	std::string saved = readFile(dir + L"\\Test Mix.fac");
	CHECK(saved.find("76: Main 2\n") != std::string::npos);
	CHECK(saved.size() > 60 && saved.find("Boost/Cut\n-5: Front Level\n-11: Back Level\n") != std::string::npos);

	setMix(dsp, 0.0f, 0.0f, 0.0f);
	CHECK(dsp.exportPreset(dir + L"\\Test Mix.fac", L"Test Export", dir) == 0);
	CHECK(dsp.getEffectValue(DfxDsp::Voice) == 0.0f && dsp.getEffectValue(DfxDsp::Front) == 0.0f && dsp.getEffectValue(DfxDsp::Back) == 0.0f);
	CHECK(dsp.loadPreset(dir + L"\\Test Export.fac") == 0);
	CHECK(near(dsp.getEffectValue(DfxDsp::Voice), 0.6f, 0.005f));
	CHECK(near(dsp.getEffectValue(DfxDsp::Front), -0.5f));
	CHECK(near(dsp.getEffectValue(DfxDsp::Back), -1.1f));

	std::ofstream(( dir + L"\\Old.fac").c_str()) << saved.substr(0, saved.find("-5: Front Level"));
	CHECK(dsp.loadPreset(dir + L"\\Old.fac") == 0);
	CHECK(dsp.getEffectValue(DfxDsp::Front) == 0.0f && dsp.getEffectValue(DfxDsp::Back) == 0.0f);

	std::ofstream((dir + L"\\Bad.fac").c_str()) << saved.substr(0, saved.find("-5: Front Level")) << "nan: Front Level\n-99: Back Level\n";
	CHECK(dsp.loadPreset(dir + L"\\Bad.fac") == 0);
	CHECK(dsp.getEffectValue(DfxDsp::Front) == 0.0f && near(dsp.getEffectValue(DfxDsp::Back), -2.4f));

	checkEqualizer(dsp);
	checkPresetSwitch(dsp, dir);

	printf(failures ? "%d check(s) failed\n" : "all checks passed\n", failures);
	return failures != 0;
}
