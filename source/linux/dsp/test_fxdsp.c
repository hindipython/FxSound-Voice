/* FxSound for Linux - self-test and benchmark for libfxdsp. AGPL-3.0. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "fxdsp.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec * 1e-9;
}

/* 0: 1 kHz sine at -6 dBFS, 1: white noise at -6 dBFS (fixed seed), 2: silence */
static void gen(int kind, unsigned rate, float *l, float *r, unsigned n)
{
	unsigned s = 12345;
	for (unsigned i = 0; i < n; i++) {
		if (kind == 0) {
			l[i] = r[i] = 0.5f * (float)sin(2 * M_PI * 1000.0 * i / rate);
		} else if (kind == 1) {
			s = s * 1664525u + 1013904223u;
			l[i] = ((float)(s >> 8) / 8388608.0f - 1.0f) * 0.5f;
			s = s * 1664525u + 1013904223u;
			r[i] = ((float)(s >> 8) / 8388608.0f - 1.0f) * 0.5f;
		} else {
			l[i] = r[i] = 0.0f;
		}
	}
}

static fxdsp *make(unsigned rate)
{
	fxdsp *d = fxdsp_new(rate);
	if (!d)
		return NULL;
	for (int e = 0; e < FXDSP_NUM_EFFECTS; e++)
		fxdsp_set_effect(d, e, 0.5f);
	for (int b = 0; b < FXDSP_EQ_BANDS; b++)
		fxdsp_set_eq_gain(d, b, b & 1 ? -6.0f : 6.0f);
	return d;
}

static void run(fxdsp *d, const float *il, const float *ir, float *ol, float *orr, unsigned n, unsigned block)
{
	for (unsigned i = 0; i < n; i += block) {
		unsigned k = n - i < block ? n - i : block;
		fxdsp_process(d, il + i, ir + i, ol + i, orr + i, k);
	}
}

static void test_rate(unsigned rate)
{
	const unsigned n = rate * 2; /* 2 s */
	float *il = malloc(n * 4), *ir = malloc(n * 4), *rl = malloc(n * 4), *rr = malloc(n * 4);
	float *ol = malloc(n * 4), *orr = malloc(n * 4);
	unsigned ratio = rate > 48000 ? 2 : 1;

	for (int kind = 0; kind < 2; kind++) {
		const char *name = kind ? "noise" : "sine";
		gen(kind, rate, il, ir, n);

		/* reference: one big block */
		fxdsp *d = make(rate);
		CHECK(d, "%u: fxdsp_new", rate);
		if (!d)
			return;
		double t = now();
		run(d, il, ir, rl, rr, n, n);
		t = now() - t;
		float peak = 0, diff = 0;
		int finite = 1;
		for (unsigned i = 0; i < n; i++) {
			finite &= isfinite(rl[i]) && isfinite(rr[i]);
			peak = fmaxf(peak, fmaxf(fabsf(rl[i]), fabsf(rr[i])));
			diff = fmaxf(diff, fabsf(rl[i] - il[i]));
		}
		CHECK(finite, "%u %s: non-finite output", rate, name);
		CHECK(peak < 4.0f, "%u %s: peak %.3f", rate, name, peak);
		CHECK(diff > 0.01f, "%u %s: effects do nothing (max diff %g)", rate, name, diff);
		printf("%6u %-5s peak %.3f  %.0fx realtime\n", rate, name, peak, 2.0 / t);

		/* other block sizes must give the same samples */
		static const unsigned blocks[] = { 1, 64, 1024, 4096 };
		for (int b = 0; b < 4; b++) {
			fxdsp *e = make(rate);
			run(e, il, ir, ol, orr, n, blocks[b]);
			float md = 0;
			finite = 1;
			for (unsigned i = 0; i < n; i++) {
				finite &= isfinite(ol[i]) && isfinite(orr[i]);
				md = fmaxf(md, fmaxf(fabsf(ol[i] - rl[i]), fabsf(orr[i] - rr[i])));
			}
			CHECK(finite, "%u %s block %u: non-finite", rate, name, blocks[b]);
			if (blocks[b] % ratio == 0)
				CHECK(md == 0.0f, "%u %s block %u: max diff %g vs one block", rate, name, blocks[b], md);
			else
				printf("%6u %-5s block %u: max diff %g (decimation phase, expected)\n", rate, name, blocks[b], md);
			fxdsp_free(e);
		}

		/* in-place equals out-of-place */
		fxdsp *e = make(rate);
		memcpy(ol, il, n * 4);
		memcpy(orr, ir, n * 4);
		run(e, ol, orr, ol, orr, n, 256);
		fxdsp_free(e);
		e = make(rate);
		run(e, il, ir, rl, rr, n, 256);
		CHECK(!memcmp(ol, rl, n * 4) && !memcmp(orr, rr, n * 4), "%u %s: in-place differs", rate, name);
		fxdsp_free(e);

		/* bypass is bit-exact after the fade, also after processing and in place */
		fxdsp_set_power(d, 0);
		run(d, il, ir, ol, orr, 512, 100);
		run(d, il, ir, ol, orr, n, 333);
		CHECK(!memcmp(ol, il, n * 4) && !memcmp(orr, ir, n * 4), "%u %s: bypass not bit-exact", rate, name);
		memcpy(ol, il, n * 4);
		run(d, ol, ir, ol, orr, n, 1000);
		CHECK(!memcmp(ol, il, n * 4), "%u %s: in-place bypass not bit-exact", rate, name);
		fxdsp_free(d);
	}

	/* silence after signal must not get slower (denormals) */
	fxdsp *d = make(rate);
	gen(1, rate, il, ir, n);
	double ts = now();
	run(d, il, ir, ol, orr, n, 256);
	ts = now() - ts;
	gen(2, rate, il, ir, n);
	double tz = 0;
	for (int k = 0; k < 5; k++) { /* 10 s of silence, tails decay into the denormal range */
		double t = now();
		run(d, il, ir, ol, orr, n, 256);
		tz = fmax(tz, now() - t);
	}
	CHECK(tz < ts * 1.5 + 0.005, "%u: silence %.4fs vs signal %.4fs per 2 s", rate, tz, ts);
	printf("%6u silence %.1fx realtime (signal %.1fx)\n", rate, 2.0 / tz, 2.0 / ts);
	fxdsp_free(d);

	free(il), free(ir), free(rl), free(rr), free(ol), free(orr);
}

/* voice, front and back reach the audio: a voice must rise, wide noise must drop, and the levels survive a NaN */
static void test_voice_controls(void)
{
	enum { N = 3 * 48000 };
	static float il[N], ir[N], ol[N], orr[N];
	double e[5], ph = 0;
	for (int i = 0; i < N; i++) { /* gliding buzz, 4 syllables a second */
		double s = i / 48000.0;
		ph += 2 * M_PI * (130 + 25 * sin(2 * M_PI * 0.7 * s)) / 48000;
		il[i] = 0;
		for (int h = 1; h <= 12; h++)
			il[i] += (float)(0.01 * sin(h * ph) * pow(sin(4 * M_PI * s), 2));
		ir[i] = il[i];
	}
	for (int t = 0; t < 5; t++) {
		if (t == 2)
			gen(1, 48000, il, ir, N);
		fxdsp *d = fxdsp_new(48000);
		if (t == 1)
			fxdsp_set_effect(d, FXDSP_VOICE, 1.0f);
		if (t == 3)
			fxdsp_set_front(d, -24.0f), fxdsp_set_front(d, NAN);
		if (t == 4)
			fxdsp_set_back(d, -24.0f), fxdsp_set_back(d, NAN);
		run(d, il, ir, ol, orr, N, 256);
		fxdsp_free(d);
		e[t] = 0;
		for (int i = N / 2; i < N; i++)
			e[t] += ol[i] * ol[i];
	}
	printf("speech: voice %+.1f dB; wide noise: front %.1f dB, back %.1f dB\n", 10 * log10(e[1] / e[0]),
	       10 * log10(e[3] / e[2]), 10 * log10(e[4] / e[2]));
	CHECK(e[1] > 2 * e[0] && e[3] < 0.99 * e[2] && e[4] < 0.2 * e[2], "voice/front/back controls");
}

/* The words are lifted last: the exciter must not distort them more than without the lift, Dynamic Boost must not turn the rest down for them.
 * Two loud tones in the center are the words, a faint tone in the sides is the rest. */
static void test_voice_is_last(void)
{
	enum { N = 48000, T = 3 };
	static const double hz[T] = { 3000, 3410, 9000 };
	static float il[2 * N], ir[2 * N], ol[2 * N], orr[2 * N];
	double rest[2], dist[2];
	for (int i = 0; i < 2 * N; i++) {
		const float m = 0.07f * (float)(sin(2 * M_PI * hz[0] * i / N) + sin(2 * M_PI * hz[1] * i / N)), s = 0.001f * (float)sin(2 * M_PI * hz[2] * i / N);
		il[i] = m + s, ir[i] = m - s;
	}
	for (int t = 0; t < 2; t++) {
		double a[T][2] = { { 0 } }, all = 0, tones;
		fxdsp *d = fxdsp_new(48000);
		fxdsp_set_effect(d, FXDSP_FIDELITY, 0.9f), fxdsp_set_effect(d, FXDSP_DYNBOOST, 0.27f), fxdsp_set_effect(d, FXDSP_VOICE, (float)t);
		run(d, il, ir, ol, orr, 2 * N, 480);
		fxdsp_free(d);
		for (int i = N; i < 2 * N; i++) {
			const double m = 0.5 * (ol[i] + orr[i]), s = 0.5 * (ol[i] - orr[i]);
			all += 2 * m * m / N;
			for (int k = 0; k < T; k++) {
				a[k][0] += 2 * (k < 2 ? m : s) * sin(2 * M_PI * hz[k] * i / N) / N;
				a[k][1] += 2 * (k < 2 ? m : s) * cos(2 * M_PI * hz[k] * i / N) / N;
			}
		}
		tones = a[0][0] * a[0][0] + a[0][1] * a[0][1] + a[1][0] * a[1][0] + a[1][1] * a[1][1];
		dist[t] = 100 * sqrt(fmax(0, all - tones) / tones);
		rest[t] = 10 * log10(a[2][0] * a[2][0] + a[2][1] * a[2][1]);
	}
	printf("voice 0 and 1: two tones distorted %.1f%% and %.1f%%, the rest %+.2f dB\n", dist[0], dist[1], rest[1] - rest[0]);
	CHECK(dist[1] < dist[0] + 2 && fabs(rest[1] - rest[0] + 2) < 0.1, "something after the voice effect reacts to the lift");
}

/* A setting changed under a playing 1 kHz tone must not jump: for a clean sine x[i+1] - 2cos(w)x[i] + x[i-1] is 0. */
static void test_no_clicks(void)
{
	enum { N = 48000, B = 1024 };
	static float il[2 * N], ir[2 * N], ol[2 * N], orr[2 * N];
	const double c = 2 * cos(2 * M_PI * 1000 / 48000);
	gen(0, 48000, il, ir, 2 * N);
	for (int i = 0; i < 2 * N; i++)
		il[i] *= 0.4f, ir[i] *= 0.4f;
	for (int t = 0; t < 4 + FXDSP_NUM_EFFECTS; t++) { /* off, on, eq gain, eq freq, each effect */
		fxdsp *d = t < 2 ? make(48000) : fxdsp_new(48000);
		if (t == 3)
			fxdsp_set_eq_gain(d, 4, 12);
		run(d, il, ir, ol, orr, N, B);
		if (t == 1) {
			fxdsp_set_power(d, 0);
			run(d, il, ir, ol, orr, N, B);
		}
		if (t < 2)
			fxdsp_set_power(d, t);
		else if (t == 2)
			fxdsp_set_eq_gain(d, 4, 12);
		else if (t == 3)
			fxdsp_set_eq_freq(d, 4, 900);
		else
			fxdsp_set_effect(d, t - 4, t - 4 == FXDSP_DYNBOOST ? 0.5f : 1); /* a jump of 40 dB is a bang, however smooth */
		run(d, il + N, ir + N, ol + N, orr + N, N, B);
		fxdsp_free(d);
		double m = 0;
		for (int i = N - 1; i < N + N / 5; i++)
			m = fmax(m, fabs(ol[i + 1] - c * ol[i] + ol[i - 1]));
		CHECK(m < 0.06, "click %.3f in case %d", m, t); /* was up to 0.4 (1.3 with the voice delay) */
	}
}

int main(void)
{
	CHECK(!fxdsp_new(8000) && !fxdsp_new(400000), "unsupported rates must fail");
	fxdsp *d = fxdsp_new(48000);
	CHECK(d, "new 48000");
	fxdsp_process(d, NULL, NULL, NULL, NULL, 0);
	fxdsp_set_effect(d, 99, 1.0f);
	fxdsp_set_eq_gain(d, -1, 1.0f);
	fxdsp_set_effect(d, 0, NAN);
	fxdsp_set_eq_freq(d, 0, 1e9f);
	float x[4] = { 0.1f, -0.1f, 0.2f, -0.2f }, y[4];
	fxdsp_process(d, x, x, y, y + 2, 2);
	CHECK(isfinite(y[0]) && isfinite(y[3]), "clamped setters");
	fxdsp_free(d);
	CHECK(fxdsp_default_eq_freq(0) == 62.5f && fxdsp_default_eq_freq(9) == 16000.0f && fxdsp_default_eq_freq(10) == 0.0f,
	      "default eq freq");

	test_voice_controls();
	test_voice_is_last();
	test_no_clicks();
	test_rate(44100);
	test_rate(48000);
	test_rate(96000);
	printf(fails ? "%d FAILED\n" : "OK\n", fails);
	return fails != 0;
}
