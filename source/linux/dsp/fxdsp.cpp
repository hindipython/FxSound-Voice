/* FxSound for Linux - C API (fxdsp.h) over the original DfxDsp engine. AGPL-3.0.
 * Does what DfxDspPrivate (dsp/DfxDspPrivate.cpp, DfxDspEq.cpp) does for processing,
 * without registry polling, presets, spectrum UI and Windows glue. */
#include "codedefs.h"
#include "dfxp.h"
#include "DfxSdk.h"
#include "GraphicEq.h"
#include "spectrum.h"
#include "u_dfxp.h"
#include "compat.h"
#include "fxdsp.h"
#include "../../dsp/voice/voice.h"

/* Defined in DfxDspEq.cpp on Windows; the FxSound app runs 10 bands by default. */
int DFXP_GRAPHIC_EQ_NUM_BANDS = FXDSP_EQ_BANDS;

static const unsigned BLOCK = 2048; /* frames per engine call; even, keeps >48 kHz decimation aligned */

/* Same as k10BandDefaultFreqs in GraphicEqSet.cpp (not exported there). */
static const float kFreq[FXDSP_EQ_BANDS] = { 62.5f, 115.734f, 214.311f, 396.85f, 734.867f,
	1360.79f, 2519.84f, 4666.12f, 8640.48f, 16000.0f };
static const int ENGINE_EFFECTS = FXDSP_VOICE; /* effects before it are engine knobs; voice runs ahead of the engine */
static const int kKnob[ENGINE_EFFECTS] = { DFX_UI_KNOB_FIDELITY, DFX_UI_KNOB_AMBIENCE,
	DFX_UI_KNOB_SURROUND, DFX_UI_KNOB_DYNAMIC_BOOST, DFX_UI_KNOB_BASS_BOOST };
static const int kButton[ENGINE_EFFECTS] = { DFX_UI_BUTTON_FIDELITY, DFX_UI_BUTTON_AMBIENCE,
	DFX_UI_BUTTON_SURROUND, DFX_UI_BUTTON_DYNAMIC_BOOST, DFX_UI_BUTTON_BASS_BOOST };

/* A setting that jumps is heard as a click, so the engine settings walk to a new value in STEPS steps of STEP frames (43 ms). */
static const unsigned STEP = 64, STEPS = 32;
/* On/off crossfades. Switched on, the engine first runs unheard until its delay lines hold current sound. */
static const unsigned FADE = 512, WARM = 4096;

enum { GAIN = FXDSP_NUM_EFFECTS, FREQ = GAIN + FXDSP_EQ_BANDS, NPAR = FREQ + FXDSP_EQ_BANDS }; /* effects, band gains, band freqs */

struct fxdsp {
	pt_reg reg;
	PT_HANDLE *h, *eq;
	fxvoice *voice;
	unsigned ratio; /* engine decimates by this above 48 kHz */
	/* Setters only store wanted values; process() applies them on the audio thread. */
	std::atomic<int> power;
	std::atomic<float> front, back;
	std::atomic<float> want[NPAR];
	float goal[NPAR], cur[NPAR]; /* where the walk ends; what the engine has now */
	unsigned left, phase; /* steps left; frames since the last step */
	unsigned mix, warm; /* wet share 0..FADE; frames left to run unheard */
	bool started;
	float fmin[FXDSP_EQ_BANDS], fmax[FXDSP_EQ_BANDS];
	float last[2]; /* last output frame, held for calls shorter than ratio */
	float buf[2 * BLOCK], vl[BLOCK], vr[BLOCK];
};

static float clampf(float v, float lo, float hi) { return v >= lo ? (v <= hi ? v : hi) : lo; } /* NaN -> lo */

static void set_effect(fxdsp *d, int e, float v)
{
	/* DfxDspPrivate::setEffectValue takes 0..10 and passes value/10 to the knob. */
	dfxpSetButtonValue(d->h, kButton[e], v != 0.0f);
	dfxpSetKnobValue(d->h, kKnob[e], v, false);
}

/* Take one step towards the wanted values; true while there are more to take. */
static bool apply(fxdsp *d)
{
	/* smooths by itself */
	fxvoice_set_amount(d->voice, d->want[FXDSP_VOICE].load(std::memory_order_relaxed));
	fxvoice_set_front(d->voice, d->front.load(std::memory_order_relaxed));
	fxvoice_set_back(d->voice, d->back.load(std::memory_order_relaxed));
	for (int i = 0; i < NPAR; i++) {
		float v = d->want[i].load(std::memory_order_relaxed);
		if (i == FXDSP_DYNBOOST) /* its limiter would take the lift of the voice back: make room */
			v *= 1 - 0.5f * d->want[FXDSP_VOICE].load(std::memory_order_relaxed);
		if (v != d->goal[i] && i != FXDSP_VOICE) {
			d->goal[i] = v;
			d->left = d->started ? STEPS : 1;
		}
	}
	if (!d->left)
		return false;
	for (int i = 0; i < NPAR; i++) {
		if (d->cur[i] == d->goal[i])
			continue;
		float v = d->cur[i] = d->left > 1 ? d->cur[i] + (d->goal[i] - d->cur[i]) / d->left : d->goal[i];
		if (i < GAIN)
			set_effect(d, i, v);
		else if (i < FREQ)
			dfxpEqSetBandBoostCut(d->h, DFXP_STORAGE_TYPE_MEMORY, i - GAIN + 1, v);
		else
			GraphicEqSetBandFreq(d->eq, i - FREQ + 1, v);
	}
	return --d->left;
}

extern "C" {

fxdsp *fxdsp_new(unsigned rate)
{
	if (rate < 16000 || rate > 192000) /* engine passes other rates through untouched */
		return NULL;
	fxdsp *d = new (std::nothrow) fxdsp();
	if (!d)
		return NULL;
	d->ratio = rate > 48000 ? (rate < 192000 ? 2 : 4) : 1;
	pt_reg_use(&d->reg);
	d->voice = fxvoice_new(rate);
	bool ok = d->voice && dfxpInit(&d->h, (wchar_t *)L"DFX", 23, 14, 1, IS_FALSE, IS_FALSE, 0, IS_FALSE, IS_FALSE, IS_FALSE, NULL) == OKAY
		&& dfxpUniversalSetSignalFormat(d->h, 32, 2, (int)rate, 32) == OKAY
		&& dfxpEqGetGraphicEqHdl(d->h, &d->eq) == OKAY && d->eq;
	if (ok) /* spectrum only feeds the Windows UI meter and costs ~16% CPU per buffer */
		spectrumFreeUp(&((struct dfxpHdlType *)d->h)->spectrum.spectrum_hdl);
	for (int b = 0; ok && b < FXDSP_EQ_BANDS; b++)
		ok = GraphicEqGetBandFrequencyRange(d->eq, b + 1, &d->fmin[b], &d->fmax[b]) == OKAY
			&& GraphicEqGetBandCenterFrequency(d->eq, b + 1, &d->cur[FREQ + b]) == OKAY;
	for (int b = 0; b < FXDSP_EQ_BANDS; b++)
		d->want[FREQ + b] = d->goal[FREQ + b] = d->cur[FREQ + b];
	for (int e = 0; ok && e < ENGINE_EFFECTS; e++)
		set_effect(d, e, 0.0f);
	d->power = 1;
	pt_reg_use(NULL);
	if (!ok) {
		fxdsp_free(d);
		return NULL;
	}
	return d;
}

void fxdsp_free(fxdsp *d)
{
	if (!d)
		return;
	pt_reg_use(&d->reg);
	if (d->h)
		dfxpQuit(&d->h);
	fxvoice_free(d->voice);
	pt_reg_use(NULL);
	delete d;
}

void fxdsp_process(fxdsp *d, const float *il, const float *ir, float *ol, float *orr, unsigned n)
{
	const bool on = d->power.load(std::memory_order_relaxed);
	if (!d->started && n)
		d->mix = on ? FADE : 0;
	if (!on && !d->mix) {
		if (ol != il)
			memmove(ol, il, n * sizeof *il);
		if (orr != ir)
			memmove(orr, ir, n * sizeof *ir);
		d->warm = WARM;
		d->started |= n > 0;
		return;
	}
#if defined(__SSE__)
	unsigned csr = __builtin_ia32_stmxcsr();
	__builtin_ia32_ldmxcsr(csr | 0x8040); /* FTZ | DAZ: engine feedback loops decay into denormals */
#endif
	pt_reg_use(&d->reg);
	while (n) {
		unsigned k = n < BLOCK ? n : BLOCK;
		if (d->phase || apply(d)) { /* walking: stop at the next step, wherever the caller's blocks end */
			if (k > STEP - d->phase)
				k = STEP - d->phase;
			d->phase = (d->phase + k) % STEP;
		}
		d->started = true;
		float *b = d->buf;
		float *v[2] = { d->vl, d->vr };
		memcpy(d->vl, il, k * sizeof *il);
		memcpy(d->vr, ir, k * sizeof *ir);
		fxvoice_process(d->voice, v, 2, k);
		for (unsigned i = 0; i < k; i++) {
			b[2 * i] = d->vl[i];
			b[2 * i + 1] = d->vr[i];
		}
		if (k >= d->ratio) {
			dfxpUniversalModifySamples(d->h, (short *)b, (short *)b, (int)k, IS_FALSE);
			d->last[0] = b[2 * k - 2];
			d->last[1] = b[2 * k - 1];
		} else {
			/* Engine would read before the buffer here (Comwave.cpp leftover fill); hold like it does. */
			for (unsigned i = 0; i < k; i++) {
				b[2 * i] = d->last[0];
				b[2 * i + 1] = d->last[1];
			}
		}
		for (unsigned i = 0; i < k; i++) {
			float dl = il[i], dr = ir[i], g = 1;
			if (d->warm)
				d->warm--, g = 0;
			else if (on ? d->mix < FADE : d->mix > 0)
				g = (float)(on ? d->mix++ : d->mix--) / FADE;
			else if (!on)
				g = 0;
			ol[i] = g == 1 ? b[2 * i] : g == 0 ? dl : dl + g * (b[2 * i] - dl);
			orr[i] = g == 1 ? b[2 * i + 1] : g == 0 ? dr : dr + g * (b[2 * i + 1] - dr);
		}
		il += k, ir += k, ol += k, orr += k, n -= k;
	}
	pt_reg_use(NULL);
#if defined(__SSE__)
	__builtin_ia32_ldmxcsr(csr);
#endif
}

void fxdsp_set_power(fxdsp *d, int on) { d->power.store(on != 0, std::memory_order_relaxed); }

void fxdsp_set_effect(fxdsp *d, int effect, float v)
{
	if (effect >= 0 && effect < FXDSP_NUM_EFFECTS)
		d->want[effect].store(clampf(v, 0.0f, 1.0f), std::memory_order_relaxed);
}

void fxdsp_set_front(fxdsp *d, float db)
{
	if (db == db)
		d->front.store(clampf(db, -24.0f, 12.0f), std::memory_order_relaxed);
}

void fxdsp_set_back(fxdsp *d, float db)
{
	if (db == db)
		d->back.store(clampf(db, -24.0f, 12.0f), std::memory_order_relaxed);
}

void fxdsp_set_eq_gain(fxdsp *d, int band, float db)
{
	if (band >= 0 && band < FXDSP_EQ_BANDS)
		d->want[GAIN + band].store(clampf(db, -12.0f, 12.0f), std::memory_order_relaxed);
}

void fxdsp_set_eq_freq(fxdsp *d, int band, float hz)
{
	if (band >= 0 && band < FXDSP_EQ_BANDS)
		d->want[FREQ + band].store(clampf(hz, d->fmin[band], d->fmax[band]), std::memory_order_relaxed);
}

float fxdsp_default_eq_freq(int band) { return band >= 0 && band < FXDSP_EQ_BANDS ? kFreq[band] : 0.0f; }
}
