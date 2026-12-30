// test_aasound.cpp - aasound.cpp against the PC's own waveOut (silence played): the queue, the wait, the drop, close.
#include "aasound.h"
#include <stdio.h>

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static BYTE s_second[48000 * 4];   // one second of 48 kHz stereo silence

int main()
{
    PcmOut o;
    if (!waveOutGetNumDevs()) {   // (only then: a failed open with a device is a failure - the mutator's lesson)
        printf("test_aasound: no waveOut on this PC - skipped\n");
        return 0;
    }
    Check(PcmOpen(&o, 48000, 2), "open: 48 kHz stereo");
    Check(PcmQueued(&o) == 0 && o.dropped == 0, "open: nothing queued");
    DWORD t = GetTickCount();
    bool all = true;
    for (int i = 0; i < kPcmSlots; i++)
        all = PcmPlay(&o, s_second, sizeof(s_second)) && all;
    Check(all && GetTickCount() - t < 150, "the queue's room taken at once");
    Check(PcmQueued(&o) == kPcmSlots, "all of them waiting to play");
    t = GetTickCount();
    bool took = PcmPlay(&o, s_second, sizeof(s_second));
    DWORD waited = GetTickCount() - t;
    Check(!took && o.dropped == 1, "the queue full a whole wait: the piece dropped, counted");
    Check(waited >= kPcmWaitMs - 20 && waited < kPcmWaitMs + 300, "... after waiting its time, not longer");
    PcmClose(&o);
    Check(o.h == NULL && PcmQueued(&o) == 0 && !PcmPlay(&o, s_second, 4), "closed: nothing queued, nothing taken");
    PcmClose(&o);   // (twice: nothing)
    Check(!PcmOpen(&o, 48000, 0) && o.h == NULL && !PcmPlay(&o, s_second, 4), "a format waveOut refuses: false, closed");

    Check(PcmOpen(&o, 16000, 1), "open again (16 kHz mono)");
    for (int i = 0; i < kPcmSlots; i++)
        PcmPlay(&o, s_second, 3200);   // (32 x 0.1 s)
    t = GetTickCount();
    took = PcmPlay(&o, s_second, 6400);   // (the first one done within the wait: room for a bigger one)
    Check(took && o.dropped == 0 && GetTickCount() - t < kPcmWaitMs, "a full queue: the next piece waits for the first");
    Sleep(3800);
    Check(PcmQueued(&o) == 0, "played out: nothing queued");
    Check(PcmPlay(&o, s_second, 3200) && PcmQueued(&o) == 1, "a played buffer used again");
    PcmClose(&o);

    // the lead over Wi-Fi (the tester 2026-12-08: the sound stuttered; the stream's gaps up to 0.7 s): the sound held
    // till kept enough, held again when the queue ran dry
    Check(!PcmHoldBefore(false, 0, 0) && !PcmHoldBefore(true, 0, 0), "no lead (USB): never held");
    Check(PcmHoldBefore(false, 0, 600), "a lead, nothing queued (the start, a dry queue): held");
    Check(!PcmHoldBefore(false, 1, 600), "a lead, something still playing: played on");
    Check(PcmHoldBefore(true, 3, 600), "held stays held before the piece");
    Check(PcmHoldAfter(true, 599, 600, 1) && !PcmHoldAfter(true, 600, 600, 1), "held till the lead is queued");
    Check(!PcmHoldAfter(false, 0, 600, 0), "played on stays played on");
    // (the tester 2026-12-10: over Wi-Fi the sound late up to 10 s at a track's change) small pieces fill every slot
    // short of the lead: held, no buffer ever done - each piece after waited and dropped
    Check(!PcmHoldAfter(true, 100, 600, kPcmSlots), "every slot queued: played, short of the lead too");
    Check(PcmHoldAfter(true, 100, 600, kPcmSlots - 1), "a slot free: still held");

    Check(PcmOpen(&o, 16000, 1), "open with a lead (16 kHz mono)");
    PcmSetLead(&o, 300);
    PcmPlay(&o, s_second, 3200);
    PcmPlay(&o, s_second, 3200);
    Check(o.held && PcmQueuedMs(&o) == 200, "0.2 s of a 0.3 s lead: held, nothing played");
    Sleep(300);
    Check(PcmQueued(&o) == 2, "... still waiting while held");
    PcmPlay(&o, s_second, 3200);
    Check(!o.held, "0.3 s queued: played");
    Sleep(600);
    Check(PcmQueued(&o) == 0, "played out");
    PcmPlay(&o, s_second, 3200);
    Check(o.held, "the queue ran dry: held again to refill");
    PcmFlush(&o);
    Check(!o.held, "the stream's end: its tail played");
    Sleep(300);
    Check(PcmQueued(&o) == 0, "... and played out");
    PcmClose(&o);
    Check(PcmHoldBefore(false, 0, 1), "the least lead counts");
    Check(PcmQueuedMs(&o) == 0, "closed: nothing queued, 0 ms");
    Check(PcmOpen(&o, 8000, 1), "open at 8 kHz mono (16000 bytes a second)");
    Check(PcmQueuedMs(&o) == 0, "the free slots count for nothing");
    PcmSetLead(&o, 5000);
    for (int i = 0; i < 10; i++)
        PcmPlay(&o, s_second, 1600);   // (held: 10 x 0.1 s, none played)
    Check(PcmQueuedMs(&o) == 1000, "a held second: 1000 ms exactly");
    PcmClose(&o);

    Check(PcmOpen(&o, 8000, 1), "small pieces, a long lead");
    PcmSetLead(&o, 5000);
    for (int i = 0; i < kPcmSlots; i++)
        PcmPlay(&o, s_second, 160);   // (16 x 10 ms)
    Check(!o.held, "every slot queued: played short of the lead");
    Check(PcmPlay(&o, s_second, 160) && o.dropped == 0, "... so the next piece is taken, not dropped");
    PcmClose(&o);

    // the sound's numbers for the log (PcmTake: since the last take)
    Check(PcmOpen(&o, 16000, 1), "numbers: open");
    PcmSetLead(&o, 300);
    PcmPlay(&o, s_second, 3200);
    Sleep(250);
    PcmPlay(&o, s_second, 3200);
    PcmPlay(&o, s_second, 3200);
    PcmStat st;
    PcmTake(&o, &st);
    Check(st.pieces == 3 && st.holds == 1 && st.dropped == 0, "3 pieces, held once");
    Check(st.heldMs >= 200 && st.heldMs < 1000 && st.heldMax == st.heldMs, "held about 250 ms");
    PcmTake(&o, &st);
    Check(st.pieces == 0 && st.holds == 0 && st.heldMs == 0 && st.heldMax == 0, "taken: counted afresh");
    PcmClose(&o);
    Check(PcmOpen(&o, 16000, 1), "dropped: open");
    for (int i = 0; i < kPcmSlots; i++)
        PcmPlay(&o, s_second, 32000);   // (16 x 1 s: the next one waits kPcmWaitMs and is dropped)
    PcmPlay(&o, s_second, 32000);
    PcmPlay(&o, s_second, 32000);
    PcmTake(&o, &st);
    Check(st.dropped == 2 && o.dropped == 2, "2 dropped");
    PcmPlay(&o, s_second, 32000);
    PcmTake(&o, &st);
    Check(st.dropped == 1 && o.dropped == 3, "1 dropped since the take");
    PcmClose(&o);

    // a device that plays nothing (the desk unit 2026-12-29: Android Auto's picture seconds late): waited for once
    Check(PcmOpen(&o, 16000, 1), "stuck: open");
    waveOutPause(o.h);
    for (int i = 0; i < kPcmSlots; i++)
        PcmPlay(&o, s_second, 1600);   // (32 x 50 ms, none played)
    t = GetTickCount();
    for (int i = 0; i < 20; i++)
        PcmPlay(&o, s_second, 1600);
    waited = GetTickCount() - t;
    Check(o.dropped == 20 && waited >= kPcmWaitMs - 20 && waited < kPcmWaitMs + 150, "stuck: 20 pieces dropped, one wait in all");
    waveOutRestart(o.h);
    Sleep(300);
    Check(PcmPlay(&o, s_second, 1600) && o.dropped == 20, "stuck: it plays again - the next piece taken");
    for (int i = 0; i < 40 && PcmQueued(&o) < kPcmSlots; i++)
        PcmPlay(&o, s_second, 1600);
    Check(PcmPlay(&o, s_second, 1600) && o.dropped == 20, "stuck no more: a full queue waited for as before");
    PcmClose(&o);

    // over Wi-Fi: the lead and as much again of a late burst fit the slots (a piece: 2048 frames of 48 kHz)
    Check(kPcmSlots * 2048 / 48 >= 1300, "the slots hold the lead and a burst after a gap");

    // the pieces' times: what the phone left out, how late they come (VHC27)
    PcmGap g;
    PcmGapInit(&g);
    PcmGapAdd(&g, 1000000, 40000, 100);
    PcmGapAdd(&g, 1040000, 40000, 140);
    Check(g.lost == 0 && g.lateMax == 40, "piece after piece: nothing lost, 40 ms between them");
    PcmGapAdd(&g, 1080000, 40000, 900);
    Check(g.lost == 0 && g.lateMax == 760, "late by the link: not lost");
    PcmGapAdd(&g, 1720000, 40000, 910);
    Check(g.lost == 1 && g.lostMs == 600 && g.lateMax == 760, "0.6 s missing in the times: left out by the phone");
    PcmGapAdd(&g, 1780000, 40000, 950);
    Check(g.lost == 1, "a 20 ms step: the clock's roughness, not a loss");
    PcmGapAdd(&g, 9000000, 40000, 990);
    Check(g.lost == 1 && g.lostMs == 600, "seconds missing: the music was paused");
    PcmGapAdd(&g, 500, 40000, 1000);
    Check(g.lost == 1, "a time back: another stream");
    PcmGapAdd(&g, 0, 40000, 1040);
    PcmGapAdd(&g, 700500, 40000, 1080);
    Check(g.lost == 1, "a piece with no time: the next one not compared");
    PcmGap t2 = PcmGapTake(&g);
    Check(t2.lost == 1 && t2.lostMs == 600 && g.lost == 0 && g.lostMs == 0 && g.lateMax == 0, "taken: counted afresh");
    PcmGapAdd(&g, 740500 + 100000, 40000, 1120);
    Check(g.lost == 1 && g.lostMs == 100 && g.lateMax == 40, "... the last piece still known");

    Check(PcmGapAdd(&g, 2000000, 40000, 1200) > 1000 && PcmGapAdd(&g, 2040000, 40000, 1240) == 0,
          "what is missing before a piece is told");
    PcmGapAdd(&g, 0, 40000, 1280);
    Check(PcmGapAdd(&g, 9000000, 40000, 1320) == 0, "the time before not known: nothing missing");

    // the user 2026-12-30: the link down 29 s, a piece a second crept through - held, then played in one go
    Check(PcmOpen(&o, 16000, 1), "open for the torn queue");
    PcmSetLead(&o, 300);
    PcmPlay(&o, s_second, 3200);
    PcmPlay(&o, s_second, 3200);
    PcmDropTorn(&o, kPcmTornMs - 1);
    Check(o.held && PcmQueuedMs(&o) == 200 && o.dropped == 0, "a small hole: the held queue kept");
    PcmDropTorn(&o, kPcmTornMs);
    Check(PcmQueued(&o) == 0 && o.dropped == 2, "a hole after it: the held queue dropped");
    PcmPlay(&o, s_second, 3200);
    PcmPlay(&o, s_second, 3200);
    Check(o.held && PcmQueuedMs(&o) == 200, "... and gathered anew, still held");
    PcmPlay(&o, s_second, 3200);
    Check(!o.held, "the lead whole again: played");
    PcmDropTorn(&o, 5000);
    Check(PcmQueued(&o) > 0 && o.dropped == 2, "playing: nothing dropped");
    PcmClose(&o);
    PcmDropTorn(&o, 5000);
    Check(o.dropped == 0, "closed: nothing");

    // the microphone: the unit's input 1 (sheet 19: 0 silent, 1 has sound), the mapper when there is no second one
    Check(MicDevice(5) == 1 && MicDevice(2) == 1, "several inputs: device 1");
    Check(MicDevice(1) == WAVE_MAPPER && MicDevice(0) == WAVE_MAPPER, "one input or none: the mapper");
    static const short quiet[4] = { 0, 0, 0, 0 }, loud[4] = { 1000, -3000, 2000, -6000 };
    Check(PcmLevel((const BYTE*)quiet, sizeof(quiet)) == 0, "silence: level 0");
    Check(PcmLevel((const BYTE*)loud, sizeof(loud)) == 3000, "level: the mean of all the samples' sizes");
    Check(PcmLevel((const BYTE*)loud, 3) == 1000 && PcmLevel(NULL, 0) == 0, "an odd byte left out; nothing: 0");

    // the microphone's record (VestaLogs\AAmic.wav): a WAV header for 16-bit PCM
    BYTE w[kWavHeader];
    static const BYTE want[kWavHeader] = { 'R', 'I', 'F', 'F', 0x24, 0x10, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
        16, 0, 0, 0, 1, 0, 1, 0, 0x80, 0x3E, 0, 0, 0, 0x7D, 0, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0x10, 0, 0 };
    WavHeader(w, 16000, 1, 4096);
    Check(memcmp(w, want, kWavHeader) == 0, "WAV: 16 kHz mono, 4096 bytes - as a player reads it");
    WavHeader(w, 48000, 2, 0x01020304);
    Check(w[4] == 0x28 && w[5] == 0x03 && w[6] == 0x02 && w[7] == 0x01 && w[22] == 2 && w[24] == 0x80 && w[25] == 0xBB &&
          w[28] == 0x00 && w[29] == 0xEE && w[30] == 0x02 && w[32] == 4 && w[40] == 4 && w[43] == 1,
          "WAV: 48 kHz stereo, a big size - each field little-endian");
    printf("test_aasound: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
