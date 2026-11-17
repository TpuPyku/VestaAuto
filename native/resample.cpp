// resample.cpp - see resample.h.
#include "resample.h"
#include <math.h>
#include <string.h>

enum { kHalf = kTaps / 2 - 1, kHistMax = kTaps + 4096 };   // taps before a place; the frames hist holds

static double Bessel0(double x)   // I0, for the Kaiser window
{
    double s = 1, t = 1;
    for (int k = 1; k < 30; k++) {
        t *= (x / (2 * k)) * (x / (2 * k));
        s += t;
    }
    return s;
}

void ResampleInit(Resampler* r, int inRate, int outRate)
{
    memset(r, 0, sizeof(*r));
    r->inRate = inRate;
    r->outRate = outRate;
    r->step = (int)(((__int64)inRate << 16) / outRate);
    r->pos = kHalf << 16;
    r->histN = kHalf;   // (silence before the first frame)
    if (inRate == outRate)
        return;
    const double pi = 3.14159265358979;
    double low = outRate < inRate ? outRate : inRate;
    double fc = 2 * (low * 0.47) / inRate;   // the cut at ~20.7 kHz for 44.1: half its rate less 6 %
    const double beta = 3.5, i0b = Bessel0(beta);
    for (int p = 0; p <= kPhases; p++) {
        double frac = (double)p / kPhases, h[kTaps], sum = 0;
        for (int k = 0; k < kTaps; k++) {
            double d = (k - kHalf) - frac;
            double x = pi * fc * d;
            double sinc = fabs(x) < 1e-9 ? 1 : sin(x) / x;
            double w = d / (kTaps / 2.0), win = fabs(w) >= 1 ? 0 : Bessel0(beta * sqrt(1 - w * w)) / i0b;
            h[k] = fc * sinc * win;
            sum += h[k];
        }
        int total = 0, big = 0;
        for (int k = 0; k < kTaps; k++) {   // each phase sums to exactly 1.0 (16384): a constant passes as it is
            r->coef[p][k] = (short)floor(h[k] / sum * 16384 + 0.5);
            total += r->coef[p][k];
            if (r->coef[p][k] > r->coef[p][big])
                big = k;
        }
        r->coef[p][big] = (short)(r->coef[p][big] + 16384 - total);
    }
}

static short Clip(int v)
{
    return (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

int Resample(Resampler* r, const short* in, int frames, short* out, int cap)
{
    if (r->inRate == r->outRate) {
        int n = frames < cap ? frames : cap;
        memcpy(out, in, n * 4);
        return n;
    }
    int made = 0;
    while (frames > 0) {
        int take = kHistMax - r->histN < frames ? kHistMax - r->histN : frames;
        memcpy(r->hist + r->histN * 2, in, take * 4);
        r->histN += take;
        in += take * 2;
        frames -= take;
        for (;;) {   // each output whose taps are all in
            int i0 = r->pos >> 16;
            if (i0 + kTaps - kHalf > r->histN)
                break;
            int ph = (int)(((r->pos & 0xFFFF) * kPhases + 0x8000) >> 16);
            const short* c = r->coef[ph];
            const short* x = r->hist + (i0 - kHalf) * 2;
            int L = 0, R = 0;
            for (int k = 0; k < kTaps; k++) {
                L += x[2 * k] * c[k];
                R += x[2 * k + 1] * c[k];
            }
            if (made < cap) {
                out[2 * made] = Clip((L + 8192) >> 14);
                out[2 * made + 1] = Clip((R + 8192) >> 14);
                made++;
            }
            r->pos += r->step;
        }
        int drop = (r->pos >> 16) - kHalf;   // the frames no output needs any more
        if (drop > 0) {
            memmove(r->hist, r->hist + drop * 2, (r->histN - drop) * 4);
            r->histN -= drop;
            r->pos -= drop << 16;
        }
    }
    return made;
}
