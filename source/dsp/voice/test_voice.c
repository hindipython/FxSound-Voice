/* FxSound - self-test and benchmark for voice.c. AGPL-3.0. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "voice.h"

#define PI 3.14159265358979323846
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static unsigned seed = 1;
static float noise(void)
{
	seed = seed * 1664525u + 1013904223u;
	return (float)(seed >> 8) / 8388608.0f - 1.0f;
}

static float *buf(unsigned n)
{
	float *p = (float *)calloc(n ? n : 1, sizeof *p);
	if (!p)
		exit(2);
	return p;
}

static void run(fxvoice *v, float *const *ch, unsigned nch, unsigned n, unsigned block)
{
	float *p[8];
	unsigned i, c;
	for (i = 0; i < n; i += block) {
		for (c = 0; c < nch; c++)
			p[c] = ch[c] + i;
		fxvoice_process(v, p, nch, n - i < block ? n - i : block);
	}
}

static double rms(const float *x, unsigned n)
{
	double s = 0;
	unsigned i;
	for (i = 0; i < n; i++)
		s += (double)x[i] * x[i];
	return sqrt(s / n) + 1e-12;
}

/* Gain in dB for a sine in the center (side = 0) or in the side signal (side = 1), after the glide */
static double gain(unsigned rate, double hz, int side, float amount, float front, float back)
{
	const unsigned n = rate;
	float *y[2];
	double in, out;
	unsigned i;
	fxvoice *v = fxvoice_new(rate);
	y[0] = buf(n), y[1] = buf(n);
	for (i = 0; i < n; i++) {
		y[0][i] = 0.05f * (float)sin(2 * PI * hz * i / rate);
		y[1][i] = side ? -y[0][i] : y[0][i];
	}
	in = rms(y[0] + n / 2, n / 2);
	fxvoice_set_amount(v, amount), fxvoice_set_front(v, front), fxvoice_set_back(v, back);
	run(v, y, 2, n, 480);
	out = rms(y[0] + n / 2, n / 2);
	fxvoice_free(v);
	free(y[0]), free(y[1]);
	return 20 * log10(out / in);
}

static void test_rate(unsigned rate)
{
	static const unsigned blocks[] = { 1, 64, 333, 4096 };
	const unsigned n = 4 * rate, half = n / 2;
	float *x[2], *y[2], *z[2];
	fxvoice *v;
	unsigned i, c, k, bad, lat;
	double e, peak, step, t, lo, hi;
	for (c = 0; c < 2; c++) {
		x[c] = buf(n), y[c] = buf(n), z[c] = buf(n);
		for (i = 0; i < n; i++) /* quiet and loud seconds in turn */
			x[c][i] = (i / rate % 2 ? 0.3f : 0.003f) * noise();
	}
#define COPY(to, from) for (c = 0; c < 2; c++) memcpy(to[c], from[c], n * sizeof(float))

	/* neutral: bit for bit, also after the sliders went back */
	v = fxvoice_new(rate);
	COPY(y, x);
	run(v, y, 2, n, 512);
	CHECK(!memcmp(y[0], x[0], n * 4) && !memcmp(y[1], x[1], n * 4), "%u: neutral is not bit-exact", rate);
	fxvoice_set_amount(v, 1);
	run(v, y, 2, n, 512);
	fxvoice_set_amount(v, 0);
	COPY(y, x);
	run(v, y, 2, n, 512);
	CHECK(!memcmp(y[0] + half, x[0] + half, half * 4) && !memcmp(y[1] + half, x[1] + half, half * 4), "%u: not exact after the fade-out", rate);
	fxvoice_free(v);

	/* fixed levels: ten times louder in is ten times louder out, while there is headroom */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1), fxvoice_set_front(v, -3), fxvoice_set_back(v, -5);
	lat = fxvoice_latency(v);
	CHECK(lat <= rate / 40, "%u: latency %u frames", rate, lat);
	for (c = 0; c < 2; c++)
		for (i = 0; i < n; i++)
			y[c][i] = 0.1f * x[c][i];
	run(v, y, 2, n, 480);
	fxvoice_free(v);
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1), fxvoice_set_front(v, -3), fxvoice_set_back(v, -5);
	for (c = 0; c < 2; c++)
		for (i = 0; i < n; i++)
			z[c][i] = 0.01f * x[c][i];
	run(v, z, 2, n, 480);
	fxvoice_free(v);
	for (e = 0, c = 0; c < 2; c++)
		for (i = 0; i < n; i++)
			e = fmax(e, fabs(y[c][i] - 10 * z[c][i]));
	CHECK(e < 1e-4, "%u: levels depend on the loudness, off by %g", rate, e);

	/* words with pauses in between: the first sound gets the same level as the last one, and the pause does not matter */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1);
	for (i = 0; i < n; i++)
		y[0][i] = y[1][i] = z[0][i] = (i / (rate / 5) % 5 < 2 ? 0.05f : 0.0f) * (float)sin(2 * PI * 1000 * i / rate);
	run(v, y, 2, n, 480);
	for (lo = 1e9, hi = -1e9, i = rate; i + rate / 5 + lat <= n; i += rate / 5) {
		const double in = rms(z[0] + i, rate / 5);
		if (in > 1e-3) {
			t = 20 * log10(rms(y[0] + i + lat, rate / 5) / in);
			lo = fmin(lo, t), hi = fmax(hi, t);
		}
	}
	CHECK(hi - lo < 0.2 && lo > 17, "%u: words between %.2f and %.2f dB", rate, lo, hi);
	fxvoice_free(v);

	/* the rest gets one fixed step down (2 dB), the words are the same in both ears and only as loud as fits */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1);
	for (i = 0; i < n; i++)
		for (c = 0; c < 2; c++)
			y[c][i] = z[c][i] = 3 * x[c][i] + 0.03f * (float)sin(2 * PI * 1000 * i / rate);
	run(v, y, 2, n, 480);
	for (e = peak = 0, i = rate / 2; i < n; i++) {
		const double g = pow(10, -0.1), l = y[0][i] - g * z[0][i - lat], r = y[1][i] - g * z[1][i - lat];
		e = fmax(e, fabs(l - r));
		peak = fmax(peak, fmax(fabs(y[0][i]), fabs(y[1][i])));
	}
	CHECK(e < 1e-6 && peak <= 1, "%u: the rest changed by %g, peak %g", rate, e, peak);
	fxvoice_free(v);

	/* words that do not fit are turned down, not distorted: 200 Hz and 1 kHz stay two clean tones */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1);
	for (i = 0; i < n; i++)
		y[0][i] = y[1][i] = 0.3f * (float)(sin(2 * PI * 200 * i / rate) + sin(2 * PI * 1000 * i / rate));
	run(v, y, 2, n, 480);
	{
		double a[4] = { 0, 0, 0, 0 };
		const float *s = y[0] + n - rate;
		for (i = 0; i < rate; i++)
			for (k = 0; k < 4; k++)
				a[k] += s[i] * sin(2 * PI * (k < 2 ? 200 : 1000) * i / rate + k % 2 * PI / 2) * 2 / rate;
		t = sqrt((a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3]) / 2);
		e = sqrt(fmax(0, rms(s, rate) * rms(s, rate) - t * t)) / t;
		CHECK(e < 0.02, "%u: %.1f%% distortion", rate, 100 * e);
	}
	fxvoice_free(v);

	/* any block size gives the same sound */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1), fxvoice_set_front(v, -3), fxvoice_set_back(v, -5);
	COPY(y, x);
	run(v, y, 2, n, 480);
	fxvoice_free(v);
	for (k = 0; k < sizeof blocks / sizeof *blocks; k++) {
		v = fxvoice_new(rate);
		fxvoice_set_amount(v, 1), fxvoice_set_front(v, -3), fxvoice_set_back(v, -5);
		COPY(z, x);
		run(v, z, 2, n, blocks[k]);
		for (e = 0, i = 0; i < n; i++)
			e = fmax(e, fabs(z[0][i] - y[0][i]));
		CHECK(e < 1e-5, "%u: block %u differs by %g", rate, blocks[k], e);
		fxvoice_free(v);
	}

	/* what each slider does */
	{
		const double word = gain(rate, 1000, 0, 1, 0, 0), bass = gain(rate, 40, 0, 1, 0, 0), wide = gain(rate, 1000, 1, 1, 0, 0);
		const double mid = gain(rate, 1000, 0, 0.5f, 0, 0), front = gain(rate, 40, 0, 0, -12, 0), kept = gain(rate, 1000, 0, 0, -12, -12);
		const double back = gain(rate, 1000, 1, 0, 0, -12);
		printf("%6u voice 1: words %+.1f, bass %+.1f, wide %+.1f dB; voice 0.5: words %+.1f; front -12: bass %+.1f; back -12: wide %+.1f, words %+.1f\n",
			rate, word, bass, wide, mid, front, back, kept);
		CHECK(word > 17.5 && word < 19 && fabs(wide + 2) < 0.1 && bass < 2, "%u: voice slider", rate);
		CHECK(mid > 8 && mid < 9.5 && fabs(back + 12) < 0.1 && front < -9 && kept > -0.5 && kept < 0.1, "%u: sliders", rate);
	}

	/* loud input: finite, no overshoot; garbage must not stick */
	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1);
	fxvoice_set_amount(v, (float)NAN);
	fxvoice_set_front(v, 12), fxvoice_set_back(v, 12);
	for (c = 0; c < 2; c++)
		for (i = 0; i < n; i++)
			y[c][i] = i < half ? noise() : 0.0f;
	y[0][rate / 2] = (float)NAN, y[1][rate] = (float)INFINITY, y[0][rate + 9] = 1e30f;
	run(v, y, 2, n, 480);
	for (peak = 0, bad = 0, c = 0; c < 2; c++)
		for (i = 0; i < n; i++) {
			bad += !(fabs(y[c][i]) <= 1);
			peak = fmax(peak, fabs(y[c][i]));
		}
	CHECK(!bad && peak > 0.5, "%u: %u bad samples on loud input, peak %g", rate, bad, peak);
	CHECK(rms(y[0] + n - rate, rate) < 1e-9, "%u: silence is not silent", rate);
	fxvoice_free(v);

	/* no clicks: every slider moves every 0.1 s, a sine may not get steeper than its peak level allows */
	v = fxvoice_new(rate);
	for (i = 0; i < n; i++)
		y[0][i] = y[1][i] = 0.25f * (float)sin(2 * PI * 440 * i / rate);
	for (i = 0; i < n; i += k) {
		float *p[2];
		const unsigned q = i / (rate / 10);
		p[0] = y[0] + i, p[1] = y[1] + i;
		k = n - i < rate / 10 ? n - i : rate / 10;
		fxvoice_set_amount(v, q % 3 == 1 ? 1.0f : 0.0f);
		fxvoice_set_front(v, q % 3 == 2 ? -12.0f : 0.0f);
		fxvoice_process(v, p, 2, k);
	}
	for (step = peak = 0, i = 1; i < n; i++) {
		step = fmax(step, fabs(y[0][i] - y[0][i - 1]));
		peak = fmax(peak, fabs(y[0][i]));
	}
	CHECK(step < 1.2 * peak * 2 * PI * 440 / rate, "%u: click, step %g at peak %g", rate, step, peak);
	fxvoice_free(v);

	v = fxvoice_new(rate);
	fxvoice_set_amount(v, 1);
	t = (double)clock();
	run(v, x, 2, n, rate / 100);
	printf("%6u cost: %.3f%% of one core\n", rate, ((double)clock() - t) / CLOCKS_PER_SEC / 4 * 100);
	fxvoice_free(v);
	for (c = 0; c < 2; c++)
		free(x[c]), free(y[c]), free(z[c]);
}

/* 5.1 and 7.1: FC carries the words, FL FR are front, the last channels are back */
static void test_surround(unsigned nch)
{
	const unsigned rate = 48000, n = rate;
	float *x[8], *y[8];
	unsigned c, i;
	fxvoice *v = fxvoice_new(rate);
	for (c = 0; c < nch; c++) {
		x[c] = buf(n), y[c] = buf(n);
		for (i = 0; i < n; i++)
			x[c][i] = 0.05f * (float)sin(2 * PI * 1000 * i / rate);
		memcpy(y[c], x[c], n * 4);
	}
	fxvoice_set_amount(v, 1), fxvoice_set_front(v, -3), fxvoice_set_back(v, -12);
	run(v, y, nch, n, 480);
	for (c = 0; c < nch; c++) {
		const double g = 20 * log10(rms(y[c] + n / 2, n / 2) / rms(x[c] + n / 2, n / 2));
		const double want = c < 2 ? -5 : c == 2 ? 18.3 : c == 3 ? -2 : -14;
		CHECK(fabs(g - want) < 0.3, "%u channels: channel %u gain %.1f dB, not %.1f", nch, c, g, want);
	}
	memcpy(y[0], x[0], n * 4);
	fxvoice_process(v, y, 1, n);
	fxvoice_process(v, y, 2, 0);
	CHECK(!memcmp(y[0], x[0], n * 4), "mono must pass through");
	fxvoice_free(v);
	for (c = 0; c < nch; c++)
		free(x[c]), free(y[c]);
}

int main(void)
{
	static const unsigned rates[] = { 32000, 44100, 48000, 88200, 96000, 176400, 192000 };
	unsigned i;
	CHECK(!fxvoice_new(8000) && !fxvoice_new(400000), "unsupported rates must fail");
	fxvoice_free(NULL);
	for (i = 0; i < sizeof rates / sizeof *rates; i++)
		test_rate(rates[i]);
	test_surround(6);
	test_surround(8);
	if (fails)
		printf("%d FAILED\n", fails);
	else
		printf("OK\n");
	return fails != 0;
}
