// aasound.h - Android Auto's sound out (2026-11-15, the user after sheet 37: "сделай звук"): one waveOut per sound
// channel (the CE's mixer mixes them and VestaHome's player), its PCM queued in kPcmSlots buffers as it comes. The
// session acknowledges each piece on receipt, so the phone runs ahead at times: a full queue waits up to kPcmWaitMs
// for a buffer to finish (the session's thread held - the phone slows), then the piece is dropped.
#ifndef AASOUND_H
#define AASOUND_H

#include <windows.h>
#include <mmsystem.h>

// (32 slots: a Wi-Fi lead and the burst after a gap; with 16 the lead alone filled them - each piece held the session)
enum { kPcmSlots = 32, kPcmWaitMs = 200 };

struct PcmOut {
    HWAVEOUT h;          // NULL - closed
    HANDLE   done;       // set by waveOut as a buffer finishes
    WAVEHDR  hdr[kPcmSlots];
    int      cap[kPcmSlots];
    int      next;       // the slot the next piece goes to (the oldest one out)
    int      dropped;    // pieces dropped since PcmOpen
    bool     stuck;      // a whole wait gave no buffer back: no more waits till one is (PcmPlay)
    int      bps;        // bytes a second
    int      leadMs;     // the lead (PcmSetLead), 0 none
    bool     held;       // waveOut paused till the lead is queued
    DWORD    heldAt;     // ... since then (its tick)
    int      pieces, holds;              // since the last PcmTake: pieces queued, times held
    DWORD    heldMs, heldMax;            // ... held in all, the longest
    int      droppedTaken;               // dropped at the last PcmTake
};

// The sound's numbers since the last take (the log's line every 10 s; the tester 2026-12-10: over Wi-Fi the sound late
// up to 10 s at a track's change - where it waits): counted afresh after.
struct PcmStat {
    int   pieces, holds, dropped, queuedMs;
    DWORD heldMs, heldMax;
};
void PcmTake(PcmOut* o, PcmStat* s);

// The pieces' times from the phone (VHC27 2026-12-25: is the missing sound late, or never sent): a step in them longer
// than the piece before - left out by the phone (over 5 s: the music was paused); lateMax - the longest wait between two
// pieces' coming. Pure.
struct PcmGap {
    unsigned __int64 next;      // the time the next piece should have, 0 not known
    DWORD            at;        // the last piece came (its tick)
    bool             any;
    int              lost, lostMs;
    DWORD            lateMax;
};
void   PcmGapInit(PcmGap* g);
// tsUs 0: a piece with no time. What is missing before this piece, ms (0 - nothing)
int    PcmGapAdd(PcmGap* g, unsigned __int64 tsUs, int lenUs, DWORD now);
PcmGap PcmGapTake(PcmGap* g);   // the numbers since the last take

// The lead (the tester 2026-12-08: Android Auto over Wi-Fi stuttered - the stream stops up to 0.7 s at times, a queue
// played as it comes runs dry): the sound held at the start and whenever the queue ran dry, till leadMs are queued.
// Before a piece: held (or not); after it, with queuedMs (queued pieces) waiting: still held (or not) - every slot
// queued plays short of the lead too (2026-12-10: small pieces filled them, held, no buffer ever done). Pure.
inline bool PcmHoldBefore(bool held, int queued, int leadMs)
{
    return leadMs > 0 && (held || queued == 0);
}

inline bool PcmHoldAfter(bool held, int queuedMs, int leadMs, int queued)
{
    return held && queuedMs < leadMs && queued < kPcmSlots;
}

// The held queue's pieces with a hole after them: scraps that crept through while the link was down (the user 2026-12-30:
// 29 s of music in 25 pieces a second apart, played in one go - "fast forward"). Dropped, the lead gathered anew.
enum { kPcmTornMs = 300 };
void PcmDropTorn(PcmOut* o, int missMs);

// waveOut (WAVE_MAPPER) for 16-bit PCM; false - no device (closed then).
bool PcmOpen(PcmOut* o, int rate, int channels);
// A piece queued; false - dropped (the queue full for kPcmWaitMs, no memory, or closed). A device that plays nothing
// (the desk unit 2026-12-29: its buffers never come back) is waited for once, not at every piece: the thread that waits
// reads the picture too - 5 pieces a second, 40 KB/s, the picture seconds late.
bool PcmPlay(PcmOut* o, const BYTE* pcm, int len);
int  PcmQueued(const PcmOut* o);   // pieces not played yet
int  PcmQueuedMs(const PcmOut* o);   // ... their length
void PcmSetLead(PcmOut* o, int ms);  // the lead from now on (0 - none: played as it comes)
void PcmFlush(PcmOut* o);            // the stream's end: a held tail played
// Stopped at once, all freed (a closed one - nothing).
void PcmClose(PcmOut* o);

// The microphone's waveIn device out of `devs` inputs: 1 (sheet 19, 2026-11-03: the unit's 0 is silent, 1 has sound;
// sheet 41: the mapper took 0 and the assistant heard nothing), WAVE_MAPPER when there is no second one.
UINT MicDevice(UINT devs);
// 16-bit PCM's level: the mean size of its samples (0 silence, 32767 the loudest); an odd last byte left out.
int  PcmLevel(const BYTE* pcm, int len);

// A WAV file's header for 16-bit PCM of dataBytes (the microphone's record, VestaLogs\AAmic.wav: what went to the phone).
enum { kWavHeader = 44 };
void WavHeader(BYTE* out, int rate, int channels, DWORD dataBytes);

#endif
