// aasound.h - Android Auto's sound out (2026-11-15, the user after sheet 37: "сделай звук"): one waveOut per sound
// channel (the CE's mixer mixes them and VestaHome's player), its PCM queued in kPcmSlots buffers as it comes. The
// session acknowledges each piece on receipt, so the phone runs ahead at times: a full queue waits up to kPcmWaitMs
// for a buffer to finish (the session's thread held - the phone slows), then the piece is dropped.
#ifndef AASOUND_H
#define AASOUND_H

#include <windows.h>
#include <mmsystem.h>

enum { kPcmSlots = 16, kPcmWaitMs = 200 };

struct PcmOut {
    HWAVEOUT h;          // NULL - closed
    HANDLE   done;       // set by waveOut as a buffer finishes
    WAVEHDR  hdr[kPcmSlots];
    int      cap[kPcmSlots];
    int      next;       // the slot the next piece goes to (the oldest one out)
    int      dropped;    // pieces dropped since PcmOpen
};

// waveOut (WAVE_MAPPER) for 16-bit PCM; false - no device (closed then).
bool PcmOpen(PcmOut* o, int rate, int channels);
// A piece queued; false - dropped (the queue full for kPcmWaitMs, no memory, or closed).
bool PcmPlay(PcmOut* o, const BYTE* pcm, int len);
int  PcmQueued(const PcmOut* o);   // pieces not played yet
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
