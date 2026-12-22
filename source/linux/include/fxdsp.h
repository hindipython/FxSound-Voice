/* FxSound for Linux - C API over the original DfxDsp engine. AGPL-3.0. */
#ifndef FXDSP_H
#define FXDSP_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct fxdsp fxdsp;

enum { FXDSP_FIDELITY, FXDSP_AMBIENCE, FXDSP_SURROUND, FXDSP_DYNBOOST, FXDSP_BASS, FXDSP_VOICE, FXDSP_NUM_EFFECTS };
#define FXDSP_EQ_BANDS 10

/* Not real-time safe: allocate/free. rate in Hz (44100, 48000, 96000...). NULL on failure. */
fxdsp *fxdsp_new(unsigned rate);
void fxdsp_free(fxdsp *d);

/* Real-time safe: no alloc, no locks, no I/O. Stereo, non-interleaved float [-1,1].
 * In-place allowed (in == out). n can be any size, including 0. */
void fxdsp_process(fxdsp *d, const float *in_l, const float *in_r, float *out_l, float *out_r, unsigned n);

/* Real-time safe setters; out-of-range values are clamped. Cheap when value is unchanged. */
void fxdsp_set_power(fxdsp *d, int on);                 /* 0 = bypass (bit-exact copy after an 11 ms fade) */
void fxdsp_set_effect(fxdsp *d, int effect, float v);   /* 0..1 */
void fxdsp_set_front(fxdsp *d, float db);               /* near-center non-speech sounds, -24..12 dB, 0 = unchanged */
void fxdsp_set_back(fxdsp *d, float db);                /* wide/diffuse sounds, -24..12 dB, 0 = unchanged */
void fxdsp_set_eq_gain(fxdsp *d, int band, float db);   /* band 0..9, -12..12 dB */
void fxdsp_set_eq_freq(fxdsp *d, int band, float hz);   /* band 0..9, clamped to band range */

/* Default center frequency of a band, Hz (for UI and plugin port defaults). */
float fxdsp_default_eq_freq(int band);

#ifdef __cplusplus
}
#endif
#endif
