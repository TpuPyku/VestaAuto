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
        PcmPlay(&o, s_second, 3200);   // (16 x 0.1 s)
    t = GetTickCount();
    took = PcmPlay(&o, s_second, 6400);   // (the first one done within the wait: room for a bigger one)
    Check(took && o.dropped == 0 && GetTickCount() - t < kPcmWaitMs, "a full queue: the next piece waits for the first");
    Sleep(2200);
    Check(PcmQueued(&o) == 0, "played out: nothing queued");
    Check(PcmPlay(&o, s_second, 3200) && PcmQueued(&o) == 1, "a played buffer used again");
    PcmClose(&o);
    printf("test_aasound: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
