/* FxSound for Linux - LADSPA plugin over fxdsp. AGPL-3.0. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "ladspa.h"
#include "fxdsp.h"
#if defined(__SSE__)
#include <xmmintrin.h>
#endif

/* Port layout: 4 audio ports, then controls in contract order. */
enum { P_IN_L, P_IN_R, P_OUT_L, P_OUT_R, P_POWER, P_EFFECT, P_EQ = P_EFFECT + FXDSP_NUM_EFFECTS,
       P_EQF = P_EQ + FXDSP_EQ_BANDS, P_FRONT = P_EQF + FXDSP_EQ_BANDS, P_BACK, P_COUNT, N_CTL = P_COUNT - P_POWER };

typedef struct {
    fxdsp *d; /* NULL = sample rate not supported by the engine: pass the sound through */
    LADSPA_Data *port[P_COUNT];
    float last[N_CTL]; /* last applied control values; NAN = never applied */
} Fx;

static LADSPA_Handle instantiate(const LADSPA_Descriptor *desc, unsigned long rate)
{
    (void)desc;
    Fx *fx = calloc(1, sizeof *fx);
    if (!fx) return NULL;
    fx->d = fxdsp_new((unsigned)rate); /* failing here would mute PipeWire's node until the service restarts */
    for (int i = 0; i < N_CTL; i++) fx->last[i] = NAN;
    return fx;
}

static void connect_port(LADSPA_Handle h, unsigned long port, LADSPA_Data *buf)
{
    if (port < P_COUNT) ((Fx *)h)->port[port] = buf;
}

static void run(LADSPA_Handle h, unsigned long n)
{
    Fx *fx = h;
    if (!fx->d) {
        memmove(fx->port[P_OUT_L], fx->port[P_IN_L], n * sizeof(LADSPA_Data));
        memmove(fx->port[P_OUT_R], fx->port[P_IN_R], n * sizeof(LADSPA_Data));
        return;
    }
    for (int p = P_POWER; p < P_COUNT; p++) {
        float v = *fx->port[p];
        float *last = &fx->last[p - P_POWER];
        if (v == *last || v != v) continue; /* unchanged or NaN */
        *last = v;
        if (p == P_POWER) fxdsp_set_power(fx->d, v >= 0.5f);
        else if (p < P_EQ) fxdsp_set_effect(fx->d, p - P_EFFECT, v);
        else if (p < P_EQF) fxdsp_set_eq_gain(fx->d, p - P_EQ, v);
        else if (p < P_FRONT) fxdsp_set_eq_freq(fx->d, p - P_EQF, v);
        else if (p == P_FRONT) fxdsp_set_front(fx->d, v);
        else fxdsp_set_back(fx->d, v);
    }
#if defined(__SSE__)
    unsigned csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040); /* FTZ | DAZ */
#endif
    fxdsp_process(fx->d, fx->port[P_IN_L], fx->port[P_IN_R], fx->port[P_OUT_L], fx->port[P_OUT_R], (unsigned)n);
#if defined(__SSE__)
    _mm_setcsr(csr);
#endif
}

static void cleanup(LADSPA_Handle h)
{
    fxdsp_free(((Fx *)h)->d);
    free(h);
}

static const char *const names[P_COUNT] = {
    "In L", "In R", "Out L", "Out R", "power",
    "fidelity", "ambience", "surround", "dynboost", "bass", "voice",
    "eq1", "eq2", "eq3", "eq4", "eq5", "eq6", "eq7", "eq8", "eq9", "eq10",
    "eqf1", "eqf2", "eqf3", "eqf4", "eqf5", "eqf6", "eqf7", "eqf8", "eqf9", "eqf10",
    "front", "back",
};
static LADSPA_PortDescriptor pdesc[P_COUNT];
static LADSPA_PortRangeHint hints[P_COUNT];
static LADSPA_Descriptor desc;

#define BOUNDED (LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE)

__attribute__((visibility("default")))
const LADSPA_Descriptor *ladspa_descriptor(unsigned long index)
{
    if (index) return NULL;
    if (!desc.UniqueID) {
        for (int p = 0; p < P_COUNT; p++) {
            LADSPA_PortRangeHint *r = &hints[p];
            pdesc[p] = p < P_POWER ? LADSPA_PORT_AUDIO | (p < P_OUT_L ? LADSPA_PORT_INPUT : LADSPA_PORT_OUTPUT)
                                   : LADSPA_PORT_CONTROL | LADSPA_PORT_INPUT;
            if (p == P_POWER) {
                r->HintDescriptor = LADSPA_HINT_TOGGLED | LADSPA_HINT_DEFAULT_1;
            } else if (p >= P_EFFECT && p < P_EQ) {
                *r = (LADSPA_PortRangeHint){BOUNDED | LADSPA_HINT_DEFAULT_0, 0.0f, 1.0f};
            } else if (p >= P_EQ && p < P_EQF) {
                *r = (LADSPA_PortRangeHint){BOUNDED | LADSPA_HINT_DEFAULT_0, -12.0f, 12.0f};
            } else if (p >= P_FRONT) {
                *r = (LADSPA_PortRangeHint){BOUNDED | LADSPA_HINT_DEFAULT_0, -24.0f, 12.0f};
            } else if (p >= P_EQF) {
                /* LADSPA has no arbitrary default: middle of [0, 2f] is exactly f.
                 * Covers the band's own range (~f/1.4..f*1.4); fxdsp clamps the rest. */
                float f = fxdsp_default_eq_freq(p - P_EQF);
                *r = (LADSPA_PortRangeHint){BOUNDED | LADSPA_HINT_DEFAULT_MIDDLE, 0.0f, f * 2.0f};
            }
        }
        desc = (LADSPA_Descriptor){
            .UniqueID = 6074, /* shortcut: not registered with ladspa.org, register if published */
            .Label = "fxsound",
            .Properties = LADSPA_PROPERTY_HARD_RT_CAPABLE,
            .Name = "FxSound",
            .Maker = "FxSound for Linux",
            .Copyright = "AGPL-3.0",
            .PortCount = P_COUNT,
            .PortDescriptors = pdesc,
            .PortNames = names,
            .PortRangeHints = hints,
            .instantiate = instantiate,
            .connect_port = connect_port,
            .run = run,
            .cleanup = cleanup,
        };
    }
    return &desc;
}
