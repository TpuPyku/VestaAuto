// aasound.cpp - Android Auto's sound out through waveOut (aasound.h).
#include "aasound.h"
#include <string.h>
#include <stdlib.h>

bool PcmOpen(PcmOut* o, int rate, int channels)
{
    memset(o, 0, sizeof(*o));
    WAVEFORMATEX wf;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = (WORD)channels;
    wf.nSamplesPerSec = rate;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = (WORD)(channels * 2);
    wf.nAvgBytesPerSec = rate * wf.nBlockAlign;
    o->done = CreateEvent(NULL, FALSE, FALSE, NULL);
    o->bps = wf.nAvgBytesPerSec;
    if (o->done && waveOutOpen(&o->h, WAVE_MAPPER, &wf, (DWORD_PTR)o->done, 0, CALLBACK_EVENT) == MMSYSERR_NOERROR)
        return true;
    o->h = NULL;
    PcmClose(o);
    return false;
}

static bool Busy(const WAVEHDR& w)
{
    return (w.dwFlags & WHDR_PREPARED) && !(w.dwFlags & WHDR_DONE);
}

int PcmQueued(const PcmOut* o)
{
    int n = 0;
    for (int i = 0; i < kPcmSlots; i++)
        n += Busy(o->hdr[i]);
    return n;
}

int PcmQueuedMs(const PcmOut* o)
{
    DWORD bytes = 0;
    for (int i = 0; i < kPcmSlots; i++)
        bytes += Busy(o->hdr[i]) ? o->hdr[i].dwBufferLength : 0;
    return o->bps ? (int)(bytes * 1000 / o->bps) : 0;
}

void PcmSetLead(PcmOut* o, int ms)
{
    o->leadMs = ms;
}

static void Hold(PcmOut* o, bool held)   // waveOut paused or played on, as it changes
{
    if (held != o->held && o->h) {
        DWORD now = GetTickCount();
        if (held) {
            waveOutPause(o->h);
            o->heldAt = now;
            o->holds++;
        } else {
            waveOutRestart(o->h);
            DWORD d = now - o->heldAt;
            o->heldMs += d;
            if (d > o->heldMax)
                o->heldMax = d;
        }
    }
    o->held = held;
}

void PcmFlush(PcmOut* o)
{
    Hold(o, false);
}

void PcmDropTorn(PcmOut* o, int missMs)
{
    if (!o->h || !o->held || missMs < kPcmTornMs)
        return;
    o->dropped += PcmQueued(o);
    waveOutReset(o->h);   // (every buffer back, done)
    Hold(o, false);       // (the next piece holds it again: the queue is empty)
}

static bool WaitFree(PcmOut* o, WAVEHDR& w)
{
    DWORD start = GetTickCount();
    while (Busy(w)) {
        DWORD spent = GetTickCount() - start;
        if (o->stuck || spent >= kPcmWaitMs) {
            o->stuck = true;
            return false;
        }
        WaitForSingleObject(o->done, kPcmWaitMs - spent);
    }
    o->stuck = false;
    return true;
}

bool PcmPlay(PcmOut* o, const BYTE* pcm, int len)
{
    if (!o->h)
        return false;
    int i = o->next;
    WAVEHDR& w = o->hdr[i];
    if (!WaitFree(o, w)) {
        o->dropped++;
        return false;
    }
    if (w.dwFlags & WHDR_PREPARED)
        waveOutUnprepareHeader(o->h, &w, sizeof(w));
    if (len > o->cap[i]) {
        void* m = realloc(w.lpData, len);
        if (!m) {
            o->dropped++;
            return false;
        }
        w.lpData = (LPSTR)m;
        o->cap[i] = len;
    }
    Hold(o, PcmHoldBefore(o->held, PcmQueued(o), o->leadMs));
    memcpy(w.lpData, pcm, len);
    w.dwBufferLength = len;
    w.dwFlags = 0;
    waveOutPrepareHeader(o->h, &w, sizeof(w));
    waveOutWrite(o->h, &w, sizeof(w));
    o->next = (i + 1) % kPcmSlots;
    o->pieces++;
    Hold(o, PcmHoldAfter(o->held, PcmQueuedMs(o), o->leadMs, PcmQueued(o)));
    return true;
}

void PcmTake(PcmOut* o, PcmStat* s)
{
    s->pieces = o->pieces;
    s->holds = o->holds;
    s->dropped = o->dropped - o->droppedTaken;
    s->queuedMs = PcmQueuedMs(o);
    s->heldMs = o->heldMs;
    s->heldMax = o->heldMax;
    o->pieces = o->holds = 0;
    o->heldMs = o->heldMax = 0;
    o->droppedTaken = o->dropped;
}

void PcmGapInit(PcmGap* g)
{
    memset(g, 0, sizeof(*g));
}

int PcmGapAdd(PcmGap* g, unsigned __int64 tsUs, int lenUs, DWORD now)
{
    enum { kStepUs = 25000, kPauseUs = 5000000 };
    if (g->any && now - g->at > g->lateMax)
        g->lateMax = now - g->at;
    g->any = true;
    g->at = now;
    __int64 miss = tsUs && g->next ? (__int64)(tsUs - g->next) : 0;
    if (miss > kStepUs && miss < kPauseUs) {
        g->lost++;
        g->lostMs += (int)(miss / 1000);
    }
    g->next = tsUs ? tsUs + lenUs : 0;
    return miss > 0 ? (int)(miss / 1000) : 0;
}

PcmGap PcmGapTake(PcmGap* g)
{
    PcmGap was = *g;
    g->lost = g->lostMs = 0;
    g->lateMax = 0;
    return was;
}

void PcmClose(PcmOut* o)
{
    if (o->h) {
        waveOutReset(o->h);   // (every buffer back, done)
        for (int i = 0; i < kPcmSlots; i++)
            if (o->hdr[i].dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(o->h, &o->hdr[i], sizeof(o->hdr[i]));
        waveOutClose(o->h);
    }
    for (int i = 0; i < kPcmSlots; i++)
        free(o->hdr[i].lpData);
    if (o->done)
        CloseHandle(o->done);
    memset(o, 0, sizeof(*o));
}

UINT MicDevice(UINT devs)
{
    return devs > 1 ? 1 : WAVE_MAPPER;
}

int PcmLevel(const BYTE* pcm, int len)
{
    int n = len / 2;
    if (n <= 0)
        return 0;
    const short* s = (const short*)pcm;
    __int64 sum = 0;
    for (int i = 0; i < n; i++)
        sum += s[i] < 0 ? -s[i] : s[i];
    return (int)(sum / n);
}

static void Le(BYTE* p, DWORD v, int n)
{
    for (int i = 0; i < n; i++)
        p[i] = (BYTE)(v >> (8 * i));
}

void WavHeader(BYTE* out, int rate, int channels, DWORD dataBytes)
{
    memcpy(out, "RIFF", 4);
    Le(out + 4, 36 + dataBytes, 4);
    memcpy(out + 8, "WAVEfmt ", 8);
    Le(out + 16, 16, 4);
    Le(out + 20, 1, 2);   // PCM
    Le(out + 22, channels, 2);
    Le(out + 24, rate, 4);
    Le(out + 28, rate * channels * 2, 4);
    Le(out + 32, channels * 2, 2);
    Le(out + 34, 16, 2);
    memcpy(out + 36, "data", 4);
    Le(out + 40, dataBytes, 4);
}
