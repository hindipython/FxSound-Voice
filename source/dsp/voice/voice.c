/* FxSound - dialogue mixer. See voice.h. AGPL-3.0.
 *
 * STFT (sqrt-Hann, 75% overlap) splits the sound into two parts that sum to the input:
 *   center = the part equal in L and R (Wiener gain from the L/R cross-spectrum), where films keep the words,
 *   back   = input - center.
 * In 5.1/7.1 the center is FC, FL FR are front, side and rear channels are back.
 * Every part gets a fixed gain. Nothing here listens for speech or levels it: that is heard as a floating volume.
 * The voice slider adds lifted words to the input and turns the rest down by a small fixed step. Where the sum would pass 0 dBFS the lift
 * gives way, never the rest: that is heard as pumping.
 * shortcut: music in the center rises with the words, telling them apart needs a detector that floats.
 * A limiter guards 0 dBFS when front or back are raised. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "voice.h"

#define MAXN 4096 /* frame at 192 kHz */
#define MAXB (MAXN / 2 + 1)
#define MAXCH 8
#define EPS 1e-12f
#define LIFT 20.0f /* amount 1: words up, dB */
#define ROOM 2.0f /* amount 1: the rest down, dB: a steady step nobody hears as a cut */

struct fxvoice {
	unsigned rate, n, hop, bins;
	float want[3], cur[3]; /* amount, front dB, back dB */
	unsigned nch, pos, warm; /* warm: hops left until the delayed path is filled */
	unsigned silent; /* hops of silence in the analysed channels, up to a whole frame */
	int live;
	float mix; /* 0 = dry, 1 = processed */
	float win[MAXN];
	float tw[2 * MAXN]; /* per radix-4 stage: re, im of w^k, w^2k, w^3k; one pair for a last radix-2 stage */
	float zr[MAXN + 1], zi[MAXN + 1], yr[MAXN], yi[MAXN]; /* spectrum in (first bin again at the end), spectrum out */
	unsigned short rev[MAXN];
	float in[MAXCH][MAXN], ola[2][MAXN], out[MAXCH][MAXN / 4];
	float pll[MAXB], prr[MAXB], plr[MAXB];
	float words[MAXB]; /* 0..1: how much of a bin belongs to the speech band */
	float lift[MAXB]; /* words[] with less of the lows: the shape of what the voice slider adds */
	float gm[MAXB], gw[MAXB]; /* what the center gets on top of its channel gain: from front/back, from the voice slider */
	float gch[MAXCH], glast[MAXCH], gnext[MAXCH]; /* gain of every channel: now, one hop ago, one hop ahead (ola[] lags by a hop) */
	float lim, lim_up; /* gain that keeps front and back under 0 dBFS */
	float fit, fit_up; /* share of the lift that fits */
	float ms30, ms35; /* one-pole coefficients per hop */
};

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static float db2lin(float db) { return (float)pow(10.0, db / 20.0); }

static void reset(fxvoice *v, unsigned nch)
{
	unsigned k, c;
	v->nch = nch;
	v->pos = 0;
	v->warm = 4;
	v->silent = 0;
	v->mix = 0.0f;
	memset(v->in, 0, sizeof v->in);
	memset(v->ola, 0, sizeof v->ola);
	memset(v->out, 0, sizeof v->out);
	for (k = 0; k < MAXB; k++)
		v->pll[k] = v->prr[k] = v->plr[k] = EPS;
	for (c = 0; c < 3; c++)
		v->cur[c] = v->want[c];
	for (c = 0; c < MAXCH; c++)
		v->gch[c] = v->glast[c] = v->gnext[c] = 1.0f;
	v->lim = v->fit = 1.0f;
}

fxvoice *fxvoice_new(unsigned rate)
{
	const double pi = 3.14159265358979323846;
	double hop_s;
	unsigned i, j, k, bit;
	float *w;
	fxvoice *v;
	if (rate < 16000 || rate > 192000)
		return NULL;
	v = (fxvoice *)calloc(1, sizeof *v);
	if (!v)
		return NULL;
	v->rate = rate;
	for (v->n = 256; v->n * 2 <= rate / 40; v->n *= 2) /* longest power of two within 25 ms */
		;
	v->hop = v->n / 4;
	v->bins = v->n / 2 + 1;
	hop_s = (double)v->hop / rate;
	for (i = 0; i < v->n; i++) {
		/* analysis * synthesis = Hann; its 4 overlaps sum to 2, 1/n belongs to the inverse FFT */
		v->win[i] = (float)sqrt(0.5 - 0.5 * cos(2 * pi * i / v->n));
		for (j = 0, bit = 1; bit < v->n; bit <<= 1)
			j = j << 1 | ((i & bit) != 0);
		v->rev[i] = (unsigned short)j;
	}
	for (w = v->tw, i = 4; i < v->n; i *= 4) {
		const unsigned radix = i * 4 <= v->n ? 4 : 2;
		for (j = 1; j < radix; j++, w += 2 * i)
			for (k = 0; k < i; k++) {
				w[k] = (float)cos(2 * pi * j * k / (radix * i));
				w[k + i] = (float)-sin(2 * pi * j * k / (radix * i));
			}
	}
	for (k = 0; k < v->bins; k++) {
		const double f = (double)k * rate / v->n, h = f * f / (120.0 * 120.0), t = f * f / (12000.0 * 12000.0), s = f * f / (1200.0 * 1200.0);
		v->words[k] = (float)(h * h / (1 + h * h) / (1 + t * t));
		/* 0.7 below 1.2 kHz: the lows of a voice take the headroom, the highs carry the clarity */
		v->lift[k] = v->words[k] * (float)(0.7 + 0.3 * s * s / (1 + s * s));
	}
	v->lim_up = 1.0f - (float)exp(-1.0 / (0.1 * rate));
	v->fit_up = 1.0f - (float)exp(-1.0 / (0.03 * rate));
	v->ms30 = 1.0f - (float)exp(-hop_s / 0.03);
	v->ms35 = 1.0f - (float)exp(-hop_s / 0.035);
	reset(v, 0);
	return v;
}

void fxvoice_free(fxvoice *v) { free(v); }

static void set(float *p, float x, float lo, float hi)
{
	if (x == x)
		*p = clampf(x, lo, hi);
}

void fxvoice_set_amount(fxvoice *v, float a) { set(&v->want[0], a, 0.0f, 1.0f); }
void fxvoice_set_front(fxvoice *v, float db) { set(&v->want[1], db, -24.0f, 12.0f); }
void fxvoice_set_back(fxvoice *v, float db) { set(&v->want[2], db, -24.0f, 12.0f); }
unsigned fxvoice_latency(const fxvoice *v) { return v->n; }

/* The butterflies are functions only for __restrict: with it gcc, clang and MSVC may vectorize the loops. */
static void radix4(unsigned q, const float *__restrict w, float *__restrict ar, float *__restrict ai, float *__restrict br, float *__restrict bi,
	float *__restrict cr, float *__restrict ci, float *__restrict dr, float *__restrict di)
{
	unsigned k;
	for (k = 0; k < q; k++) {
		const float xr = br[k] * w[k + 2 * q] - bi[k] * w[k + 3 * q], xi = br[k] * w[k + 3 * q] + bi[k] * w[k + 2 * q];
		const float yr = cr[k] * w[k] - ci[k] * w[k + q], yi = cr[k] * w[k + q] + ci[k] * w[k];
		const float zr = dr[k] * w[k + 4 * q] - di[k] * w[k + 5 * q], zi = dr[k] * w[k + 5 * q] + di[k] * w[k + 4 * q];
		const float er = ar[k] + xr, ei = ai[k] + xi, fr = ar[k] - xr, fi = ai[k] - xi;
		const float gr = yr + zr, gi = yi + zi, hr = yr - zr, hi = yi - zi;
		ar[k] = er + gr, ai[k] = ei + gi;
		br[k] = fr + hi, bi[k] = fi - hr;
		cr[k] = er - gr, ci[k] = ei - gi;
		dr[k] = fr - hi, di[k] = fi + hr;
	}
}

static void radix2(unsigned q, const float *__restrict w, float *__restrict ar, float *__restrict ai, float *__restrict br, float *__restrict bi)
{
	unsigned k;
	for (k = 0; k < q; k++) {
		const float xr = br[k] * w[k] - bi[k] * w[k + q], xi = br[k] * w[k + q] + bi[k] * w[k];
		br[k] = ar[k] - xr, bi[k] = ai[k] - xi;
		ar[k] += xr, ai[k] += xi;
	}
}

/* Forward complex FFT in place, input in bit-reversed order. With re and im swapped it is the inverse one. */
static void fft(const fxvoice *v, float *re, float *im)
{
	const float *w = v->tw;
	unsigned i, q;
	for (i = 0; i < v->n; i += 4) {
		float *r = re + i, *m = im + i;
		const float er = r[0] + r[1], ei = m[0] + m[1], fr = r[0] - r[1], fi = m[0] - m[1];
		const float gr = r[2] + r[3], gi = m[2] + m[3], hr = r[2] - r[3], hi = m[2] - m[3];
		r[0] = er + gr, m[0] = ei + gi;
		r[1] = fr + hi, m[1] = fi - hr;
		r[2] = er - gr, m[2] = ei - gi;
		r[3] = fr - hi, m[3] = fi + hr;
	}
	for (q = 4; q * 4 <= v->n; w += 6 * q, q *= 4)
		for (i = 0; i < v->n; i += 4 * q)
			radix4(q, w, re + i, im + i, re + i + q, im + i + q, re + i + 2 * q, im + i + 2 * q, re + i + 3 * q, im + i + 3 * q);
	if (q < v->n)
		radix2(q, w, re, im, re + q, im + q);
}

/* Smooths the L/R spectra and sets gm[], gw[]. A function only for __restrict, like radix4(). */
static void center(unsigned n, float a, float words, float front, float back, const float *__restrict band, const float *__restrict lift, const float *__restrict zr, const float *__restrict zi,
	float *__restrict pll, float *__restrict prr, float *__restrict plr, float *__restrict gm, float *__restrict gw)
{
	unsigned k;
	for (k = 0; k <= n / 2; k++) {
		const float pr = zr[k], pi = zi[k], qr = zr[n - k], qi = zi[n - k];
		const float lr = 0.5f * (pr + qr), li = 0.5f * (pi - qi);
		const float rr = 0.5f * (pi + qi), ri = 0.5f * (qr - pr);
		float gc, both;
		pll[k] += a * (lr * lr + li * li + EPS - pll[k]); /* EPS: no denormals */
		prr[k] += a * (rr * rr + ri * ri + EPS - prr[k]);
		plr[k] += a * (lr * rr + li * ri + EPS - plr[k]);
		both = plr[k] > 0.0f ? plr[k] : 0.0f;
		gc = both / (0.25f * (pll[k] + prr[k]) + 0.5f * both);
		gc = gc < 1.0f ? gc * gc : 1.0f; /* squared: less of the wide sound leaks into the center */
		gm[k] = gc * (front + band[k] * (1.0f - front) - back);
		gw[k] = gc * lift[k] * (words - 1.0f);
	}
}

/* From the spectrum z = L + jR work out gm[], gw[] and the per-channel gains. */
static void analyse(fxvoice *v)
{
	const float rest = -ROOM * v->cur[0];
	float front = db2lin(rest + v->cur[1]), back = db2lin(rest + v->cur[2]);
	unsigned c;
	for (c = 0; c < v->nch; c++) {
		v->glast[c] = v->gch[c];
		v->gch[c] = v->gnext[c];
		v->gnext[c] = v->nch == 2 ? back : c < 2 ? front : c < 4 ? db2lin(rest) : back;
	}
	if (v->nch > 2)
		front = back = db2lin(rest); /* FC: "front" is FL FR here */
	center(v->n, v->ms35, db2lin(LIFT * v->cur[0]), front, back, v->words, v->lift, v->zr, v->zi, v->pll, v->prr, v->plr, v->gm, v->gw);
}

/* Keep |x| <= 1 over the finished hop. The gain slides down ahead of a peak, as far ahead as the hop reaches. */
static void limit(fxvoice *v)
{
	const unsigned h = v->hop;
	const float down = 4.0f / (float)h;
	float need[MAXN / 4], g = 1.0f;
	unsigned i, c;
	int over = 0;
	for (c = 0; c < v->nch; c++)
		for (i = 0; i < h; i++)
			over |= fabsf(v->out[c][i]) > 0.9999f;
	if (!over && v->lim == 1.0f)
		return;
	for (i = h; i-- > 0;) {
		float p = 0.0f;
		for (c = 0; c < v->nch; c++)
			if (fabsf(v->out[c][i]) > p)
				p = fabsf(v->out[c][i]);
		g = g + down < 1.0f ? g + down : 1.0f;
		if (p * g > 0.9999f)
			g = 0.9999f / p;
		need[i] = g;
	}
	for (i = 0; i < h; i++) {
		v->lim += v->lim_up * (1.0f - v->lim);
		if (need[i] < v->lim)
			v->lim = need[i];
		if (v->lim < 1.0f)
			for (c = 0; c < v->nch; c++)
				v->out[c][i] *= v->lim;
	}
}

/* Add the lift of the words to channels a and b, only as much as fits under the ceiling: the rest is never turned down for it. */
static void add_words(fxvoice *v, unsigned a, unsigned b)
{
	const unsigned h = v->hop;
	const float top = 0.9999f, *w = v->ola[1];
	float down = 4.0f / (float)h;
	float need[MAXN / 4], g = 1.0f;
	unsigned i;
	for (i = 0; i < h; i++) {
		const float up = fmaxf(v->out[a][i], v->out[b][i]), lo = fminf(v->out[a][i], v->out[b][i]);
		const float room = w[i] > 0.0f ? top - up : top + lo, e = fabsf(w[i]);
		need[i] = e <= room ? 1.0f : room > 0.0f ? room / e : 0.0f;
		down = fmaxf(down, (v->fit - need[i]) / (float)(i + 1)); /* a peak early in the hop: slide from where the last hop ended */
	}
	for (i = h; i-- > 0;)
		need[i] = g = fminf(g + down, need[i]);
	for (i = 0; i < h; i++) {
		/* S-shaped: a plain release climbs back between the peaks of a low voice, that is 11% distortion */
		v->fit += v->fit_up * (v->fit + 0.02f) * (1.0f - v->fit);
		if (need[i] < v->fit)
			v->fit = need[i];
		v->out[a][i] += w[i] * v->fit;
		if (b != a)
			v->out[b][i] += w[i] * v->fit;
	}
}

static void frame(fxvoice *v)
{
	const unsigned n = v->n, h = v->hop;
	const float norm = 0.5f / (float)n, glide = v->ms30;
	const unsigned ca = v->nch == 2 ? 0 : 2, cb = v->nch == 2 ? 1 : 2;
	unsigned i, k, c;

	for (c = 0; c < 3; c++)
		v->cur[c] += glide * (v->want[c] - v->cur[c]);
	for (i = n - h; i < n && fabsf(v->in[ca][i]) < 1e-9f && fabsf(v->in[cb][i]) < 1e-9f; i++) /* the engine leaves 1e-26 in silence */
		;
	v->silent = i < n ? 0 : v->silent < 4 ? v->silent + 1 : 4;
	if (v->silent < 4) {
		for (i = 0; i < n; i++) {
			const unsigned j = v->rev[i];
			v->zr[i] = v->in[ca][j] * v->win[j];
			v->zi[i] = v->in[cb][j] * v->win[j];
		}
		fft(v, v->zr, v->zi);
		v->zr[n] = v->zr[0];
		v->zi[n] = v->zi[0];
	} else { /* the whole frame is silent: no transforms, only the levels move on */
		memset(v->zr, 0, sizeof v->zr);
		memset(v->zi, 0, sizeof v->zi);
	}
	analyse(v);
	if (v->silent < 4) {
		for (k = 0; k < v->bins; k++) {
			const unsigned j = n - k, a = v->rev[k], b = v->rev[j & (n - 1)];
			const float pr = v->zr[k], pi = v->zi[k], qr = v->zr[j], qi = v->zi[j];
			/* M = (L + R) / 2; both parts are real signals, so one transform carries them as gm M + j gw M */
			const float mr = 0.25f * (pr + qr + pi + qi), mi = 0.25f * (pi - qi + qr - pr);
			v->yr[b] = mr * v->gm[k] + mi * v->gw[k];
			v->yi[b] = mr * v->gw[k] - mi * v->gm[k];
			v->yr[a] = mr * v->gm[k] - mi * v->gw[k]; /* the later one counts for k = 0 and n / 2, where a == b */
			v->yi[a] = mr * v->gw[k] + mi * v->gm[k];
		}
		fft(v, v->yi, v->yr);
		for (i = 0; i < n; i++) {
			v->ola[0][i] += v->yr[i] * v->win[i] * norm;
			v->ola[1][i] += v->yi[i] * v->win[i] * norm;
		}
	}
	for (c = 0; c < v->nch; c++)
		for (i = 0; i < h; i++)
			v->out[c][i] = v->in[c][i] * (v->glast[c] + (v->gch[c] - v->glast[c]) * (float)(i + 1) / (float)h)
				+ (c == ca || c == cb ? v->ola[0][i] : 0.0f);
	limit(v);
	add_words(v, ca, cb);
	for (c = 0; c < 2; c++) {
		memmove(v->ola[c], v->ola[c] + h, (n - h) * sizeof(float));
		memset(v->ola[c] + n - h, 0, h * sizeof(float));
	}
	for (c = 0; c < v->nch; c++)
		memmove(v->in[c], v->in[c] + h, (n - h) * sizeof(float));
}

void fxvoice_process(fxvoice *v, float *const *ch, unsigned nch, unsigned n)
{
	unsigned i, c, k, done = 0;
	const int on = v->want[0] != 0.0f || v->want[1] != 0.0f || v->want[2] != 0.0f;
	const float step = 1.0f / (0.03f * (float)v->rate);
	if (nch != 2 && nch != 6 && nch != 8)
		return;
	if (nch != v->nch) {
		reset(v, nch);
		v->live = 0;
	}
	while (done < n) {
		if (!v->live) {
			if (!on)
				return;
			reset(v, nch);
			v->live = 1;
		}
		k = v->hop - v->pos;
		if (k > n - done)
			k = n - done;
		for (c = 0; c < nch; c++) {
			const float *x = ch[c] + done;
			float *in = v->in[c] + v->n - v->hop + v->pos;
			for (i = 0; i < k; i++) /* a NaN or a huge sample would stay in the smoothed spectra forever */
				in[i] = x[i] == x[i] ? clampf(x[i], -16.0f, 16.0f) : 0.0f;
		}
		if (on && v->mix == 1.0f) {
			for (c = 0; c < nch; c++)
				memcpy(ch[c] + done, v->out[c] + v->pos, k * sizeof(float));
		} else
			for (i = 0; i < k; i++) {
				if (!v->warm)
					v->mix = clampf(v->mix + (on ? step : -step), 0.0f, 1.0f);
				for (c = 0; c < nch; c++) {
					float *x = &ch[c][done + i];
					*x = v->mix < 1.0f ? *x + v->mix * (v->out[c][v->pos + i] - *x) : v->out[c][v->pos + i];
				}
			}
		v->pos += k;
		done += k;
		if (!on && v->mix == 0.0f) {
			v->live = 0;
			return;
		}
		if (v->pos == v->hop) {
			frame(v);
			v->pos = 0;
			if (v->warm)
				v->warm--;
		}
	}
}
