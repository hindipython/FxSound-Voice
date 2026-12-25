/* FxSound - dialogue mixer: separate levels for speech, front sounds and background sounds. Shared by Linux and Windows. AGPL-3.0. */
#ifndef FXVOICE_H
#define FXVOICE_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct fxvoice fxvoice;

/* Not real-time safe: allocate/free. rate in Hz (16000..192000). NULL on failure. */
fxvoice *fxvoice_new(unsigned rate);
void fxvoice_free(fxvoice *v);

/* Everything below is real-time safe: no alloc, no locks, no I/O. */

/* Speech against the rest: 0 = off, 1 = strongest. Clamped; NaN ignored.
 * At 1: the speech band of the center (120 Hz .. 12 kHz) +20 dB (17 dB below 1.2 kHz), everything else -2 dB.
 * Only the lift itself gives way when the sum would pass 0 dBFS, so run this last:
 * an exciter after it distorts the lifted words, a limiter after it turns everything down for them. */
void fxvoice_set_amount(fxvoice *v, float amount);
/* Level of non-speech sounds, -24..12 dB, 0 = unchanged. Clamped; NaN ignored.
 * front: stereo = the center outside of the speech band; 5.1/7.1 = FL FR.
 * back: stereo = wide/diffuse sounds (an estimate, stereo has no real rear); 5.1/7.1 = side and rear channels. */
void fxvoice_set_front(fxvoice *v, float db);
void fxvoice_set_back(fxvoice *v, float db);
/* With amount = 0, front = 0 and back = 0 the output is bit-identical to the input once the fade-out ends. */

/* In place, non-interleaved float [-1,1], any n including 0.
 * nch: 2 = FL FR; 6 and 8 = WAVE order (FL FR FC LFE ...), where FC carries the dialogue.
 * Any other nch passes through unchanged. */
void fxvoice_process(fxvoice *v, float *const *ch, unsigned nch, unsigned n);

/* Delay in frames added while any of the three is not neutral. */
unsigned fxvoice_latency(const fxvoice *v);

#ifdef __cplusplus
}
#endif
#endif
