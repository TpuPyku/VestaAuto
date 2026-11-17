// test_resample.cpp - Android Auto's music 48 -> 44.1 kHz (resample.cpp) on the PC (test_resample.bat).
#include <windows.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "resample.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

enum { kIn = 48000, kOut = 44100, kSec = 48000 };
static short s_in[kSec * 2], s_out[kSec * 2], s_out2[kSec * 2];

static void Tone(double hz, double amp)   // one second, stereo: left the tone, right its opposite
{
    for (int i = 0; i < kSec; i++) {
        double v = amp * sin(2 * 3.14159265358979 * hz * i / kIn);
        s_in[2 * i] = (short)v;
        s_in[2 * i + 1] = (short)-v;
    }
}

static double Rms(const short* s, int frames, int ch, int skip)   // one channel, the start's settling skipped
{
    double sum = 0;
    for (int i = skip; i < frames; i++)
        sum += (double)s[2 * i + ch] * s[2 * i + ch];
    return sqrt(sum / (frames - skip));
}

static int Whole(Resampler* r, short* out)
{
    ResampleInit(r, kIn, kOut);
    return Resample(r, s_in, kSec, out, kSec);
}

int main()
{
    static Resampler r;
    for (int i = 0; i < kSec * 2; i++)
        s_in[i] = 10000;
    int n = Whole(&r, s_out);
    Check(n >= 44080 && n <= 44100, "one second in: 44100 frames out, less the last ones waiting for what follows");
    bool flat = true;
    for (int i = 100; i < n; i++)
        flat = flat && abs(s_out[2 * i] - 10000) <= 3;
    Check(flat, "a constant passes as it is");

    Tone(1000, 20000);
    n = Whole(&r, s_out);
    double a = Rms(s_out, n, 0, 100), want = 20000 / sqrt(2.0);
    Check(fabs(a - want) / want < 0.01, "1 kHz: its level kept within 1 %");
    Check(fabs(Rms(s_out, n, 1, 100) - a) < 1, "both channels alike");
    int cross = 0;
    for (int i = 101; i < n; i++)
        cross += (s_out[2 * (i - 1)] < 0) != (s_out[2 * i] < 0);
    Check(cross >= 1990 && cross <= 2000, "1 kHz stays 1 kHz (two zero crossings a period)");

    Tone(23500, 20000);   // above 44.1 kHz's half: must not come back as a false tone
    n = Whole(&r, s_out);
    Check(20 * log10(Rms(s_out, n, 0, 100) / want) < -30, "23.5 kHz: down by more than 30 dB");

    Tone(18000, 20000);   // high treble, still heard: kept
    n = Whole(&r, s_out);
    Check(fabs(20 * log10(Rms(s_out, n, 0, 100) / want)) < 1, "18 kHz: within 1 dB");

    Tone(440, 15000);
    int whole = Whole(&r, s_out2);
    ResampleInit(&r, kIn, kOut);
    int got = 0, at = 0;
    static const int pieces[5] = { 1, 7, 960, 333, 4096 };   // (the phone's pieces: any length)
    for (int k = 0; at < kSec; k++) {
        int len = pieces[k % 5] < kSec - at ? pieces[k % 5] : kSec - at;
        got += Resample(&r, s_in + 2 * at, len, s_out + 2 * got, kSec - got);
        at += len;
    }
    Check(got == whole && !memcmp(s_out, s_out2, got * 4), "fed in pieces: the very same samples");

    short tiny[4] = { 1, 2, 3, 4 }, room[2];
    ResampleInit(&r, kIn, kOut);
    int k = Resample(&r, tiny, 2, room, 1);
    Check(k <= 1, "no more out than the room");

    ResampleInit(&r, kIn, kIn);
    for (int i = 0; i < kSec * 2; i++)
        s_in[i] = (short)(i * 7);
    n = Resample(&r, s_in, 1000, s_out, kSec);
    Check(n == 1000 && !memcmp(s_in, s_out, 4000), "the same rate: copied as it is");

    printf("test_resample: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
