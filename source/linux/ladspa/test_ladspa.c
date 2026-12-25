/* Self-check: load plugin, check ports/defaults, bypass bit-exact, no NaN/Inf. */
#undef NDEBUG /* CMake Release defines it; keep checks */
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ladspa.h"
#include "fxdsp.h"

#define N 4096

int main(int argc, char **argv)
{
    void *so = dlopen(argc > 1 ? argv[1] : "./fxsound_ladspa.so", RTLD_NOW);
    if (!so) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    LADSPA_Descriptor_Function df = (LADSPA_Descriptor_Function)dlsym(so, "ladspa_descriptor");
    const LADSPA_Descriptor *d = df(0);
    assert(d && !df(1) && !strcmp(d->Label, "fxsound") && d->PortCount == 33);
    assert(!strcmp(d->PortNames[4], "power") && !strcmp(d->PortNames[5], "fidelity"));
    assert(!strcmp(d->PortNames[10], "voice") && !strcmp(d->PortNames[20], "eq10") && !strcmp(d->PortNames[30], "eqf10"));
    assert(!strcmp(d->PortNames[31], "front") && !strcmp(d->PortNames[32], "back"));
    float lo = d->PortRangeHints[21].LowerBound, hi = d->PortRangeHints[21].UpperBound;
    assert(lo * 0.5f + hi * 0.5f == fxdsp_default_eq_freq(0)); /* how PipeWire computes DEFAULT_MIDDLE */

    static float in_l[N], in_r[N], out_l[N], out_r[N], ctl[29];
    for (int i = 0; i < N; i++) { in_l[i] = sinf(i * 0.05f) * 0.9f; in_r[i] = cosf(i * 0.031f) * 0.9f; }
    in_l[7] = 1e-40f; /* denormal input */
    LADSPA_Handle h = d->instantiate(d, 48000);
    assert(h);
    float *bufs[4] = {in_l, in_r, out_l, out_r};
    for (unsigned long p = 0; p < 4; p++) d->connect_port(h, p, bufs[p]);
    for (unsigned long p = 4; p < 33; p++) d->connect_port(h, p, &ctl[p - 4]);

    /* bypass: bit-exact copy */
    ctl[0] = 0;
    d->run(h, N);
    assert(!memcmp(in_l, out_l, sizeof in_l) && !memcmp(in_r, out_r, sizeof in_r));

    /* all effects on, eq extremes, in-place, odd block sizes: output finite */
    ctl[0] = 1;
    for (int i = 1; i <= 6; i++) ctl[i] = 1;
    for (int i = 7; i < 17; i++) ctl[i] = (i & 1) ? 12 : -12;
    for (int i = 17; i < 27; i++) ctl[i] = fxdsp_default_eq_freq(i - 17);
    ctl[27] = 12; ctl[28] = -24; /* front, back */
    ctl[3] = NAN; /* NaN control must be ignored */
    for (unsigned long p = 0; p < 4; p++) d->connect_port(h, p, p & 1 ? in_r : in_l);
    for (int k = 0; k < 20; k++) {
        d->run(h, k == 3 ? 0 : 1 + (k * 37) % 1024);
        for (int i = 0; i < N; i++) assert(isfinite(in_l[i]) && isfinite(in_r[i]));
    }
    d->cleanup(h);

    /* rate the engine does not support: sound passes through instead of stopping */
    h = d->instantiate(d, 384000);
    assert(h);
    for (unsigned long p = 0; p < 4; p++) d->connect_port(h, p, bufs[p]);
    for (unsigned long p = 4; p < 33; p++) d->connect_port(h, p, &ctl[p - 4]);
    memset(out_l, 0, sizeof out_l);
    memset(out_r, 0, sizeof out_r);
    d->run(h, N);
    assert(!memcmp(in_l, out_l, sizeof in_l) && !memcmp(in_r, out_r, sizeof in_r));
    d->cleanup(h);
    puts("ladspa self-check ok");
    return 0;
}
