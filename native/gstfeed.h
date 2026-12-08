// gstfeed.h - step 1 of Android Auto on the head unit (the user 2026-11-13): can the unit's hardware decoder
// (MSVDX through the shell's GStreamer 0.10: omxdecoder -> ddrawsink) show a live H.264 stream fed by us, frame by
// frame, as the phone would send it - and how fast, how late. Three ways, each measured the same.
#ifndef GSTFEED_H
#define GSTFEED_H

#include <windows.h>

typedef unsigned char u8;

enum FeedMode {
    FEED_FILE,     // playbin2 + an mp4 file (what VestaHome's video already does): the reference
    FEED_PLAYBIN,  // playbin2 with uri appsrc:// - our access units into the shell's own chain
    FEED_MANUAL,   // appsrc ! omxdecoder ! ddrawsink, Annex B access units ("framed")
    FEED_AVC,      // the same with codec_data (avcC) and length-prefixed units
    FEED_MODES,
    FEED_LIVE = FEED_MODES   // Android Auto (2026-11-15): FEED_MANUAL's chain, the frames given by FeedPush
};

struct FeedStats {   // since the last call of FeedStats
    int   pushed, shown;    // access units given, buffers that reached the sink
    DWORD latAvg, latMax;   // ms from our push to the sink (FEED_FILE: none)
    int   cpu;              // % busy (CE: GetIdleTime), -1 unknown
    int   bus, qos;         // messages taken off the bus (FeedPoll), of them the QoS of a late / dropped frame
};

typedef void (*FeedLogFn)(const wchar_t* fmt, ...);

// The shell's GStreamer loaded (once); false: why (PC: only on the unit).
bool FeedLoad(FeedLogFn log, wchar_t* why, int cap);

// Starts a mode into wnd (the video's window) from dir (test.mp4, test.h264 there); false: why.
bool FeedStart(FeedMode mode, HWND wnd, const wchar_t* dir, wchar_t* why, int cap);
void FeedStop();
bool FeedRunning();
void FeedPoll();                 // the bus emptied: errors and warnings to the log, the end of the stream
void FeedTake(FeedStats* s);     // the numbers since the last call
void FeedPush(const u8* au, int n);   // FEED_LIVE: one access unit (Annex B), from any one thread

#endif
