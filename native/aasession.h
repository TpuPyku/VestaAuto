// aasession.h - an Android Auto session on the head unit (step 3, 2026-11-15), as the PC bench's (tools/aa_bench.py,
// proved with a phone 2026-11-13): the version, TLS (aatls), then the phone's messages answered - the services offered,
// each channel opened, the video set up and focused, its frames given out (Annex B access units) and acknowledged,
// sensors started; sound and the microphone answered, nothing played yet. The phone's bytes come and go through a link
// (on the unit: AOA1: of VestaTether.dll), so the session runs on the PC against a made-up phone too.
#ifndef AASESSION_H
#define AASESSION_H

#include <windows.h>
#include "aaproto.h"
#include "aatls.h"

struct AaLink {   // the phone's bytes
    void* ctx;
    int  (*read)(void* ctx, u8* buf, int cap);         // > 0 bytes, 0 nothing yet, < 0 the phone gone
    bool (*write)(void* ctx, const u8* buf, int len);  // false - gone
};

typedef void (*AaVideoFn)(void* ctx, const u8* au, int len);   // one access unit (the codec's set before the first)
typedef void (*AaLogFn)(const wchar_t* fmt, ...);
// A sound channel's news (AA_CH_MEDIA 48 kHz stereo, AA_CH_SPEECH / AA_CH_SYSTEM 16 kHz mono, 16-bit): its start, its
// PCM (the timestamp cut), its stop. Called on the session's thread.
enum { AA_SOUND_START, AA_SOUND_DATA, AA_SOUND_STOP };
typedef void (*AaSoundFn)(void* ctx, int ch, int event, const u8* pcm, int len);

enum { AA_JOIN_SMALL = 16384, AA_JOIN_VIDEO = 262144, AA_CHANNELS = 12, AA_CONFIG_MAX = 512 };

struct AaJoin {   // a channel's message, its frames' plain bytes put together
    u8*  base;    // the allocation: AA_CONFIG_MAX bytes of room before buf (the video's set goes there)
    u8*  buf;
    int  len, cap;
    bool over;    // more than buf holds: the message dropped (a frame still acknowledged)
};

// What the phone tells besides its screen and sound (2026-11-17): its navigation's next turn, what plays, its calls,
// the assistant. Called on the session's thread.
enum { AA_INFO_NAV_STATUS, AA_INFO_NAV_TURN, AA_INFO_NAV_DIST, AA_INFO_PLAY_STATE, AA_INFO_PLAY_META, AA_INFO_PHONE,
       AA_INFO_VOICE };
struct AaInfo {
    int  kind;
    int  a, b, c, d;   // NAV_STATUS a: 0 none, 1 active, 2 inactive, 3 rerouting; NAV_TURN a event, b side, c angle;
                       // NAV_DIST a metres, b seconds, c display x 1e3, d its unit; PLAY_STATE a 1 stopped 2 playing
                       // 3 paused, b seconds in; PLAY_META a duration s; PHONE a the first call's state (4 incoming,
                       // 1 in a call), b calls; VOICE a 1 start, 2 end
    char text[3][128]; // NAV_TURN road; PLAY_STATE the app; PLAY_META song, artist, album; PHONE number, name
    const u8* blob;    // PLAY_META the cover (JPEG / PNG bytes), valid only during the call; NULL - none
    int  blobLen;
};
typedef void (*AaInfoFn)(void* ctx, const AaInfo& info);

struct AaSession {
    AaLink           link;
    AaVideoFn        video;
    void*            videoCtx;
    AaLogFn          log;
    AaSoundFn        sound;       // set after AaOpen; NULL - the sound only acknowledged
    void*            soundCtx;
    void           (*native)(void* ctx);   // set after AaOpen: the phone gave the screen to the car (AA's "exit"),
    void*            nativeCtx;            // called on the session's thread; NULL - only answered
    AaTls            tls;
    CRITICAL_SECTION lock;        // the TLS and the link's writes: the session's thread and the touches
    bool             lockOn;
    bool             ready;       // TLS done: messages may be sent
    u8               in[65536 + 8];
    int              inLen;
    u8               plain[65536];
    u8               rec[24000], frame[24004];   // a message of ours: records, then its frame
    AaJoin           join[AA_CHANNELS];
    u8               config[AA_CONFIG_MAX];      // the video's SPS/PPS (a message without a timestamp), before the next frame
    int              configLen;
    u8               configKeep[AA_CONFIG_MAX];  // the last set, kept: a new show of the video needs it again
    int              configKeepLen;
    volatile bool    configAgain;                // AaVideoAgain: the kept set before the next frame
    int              videoSession, audioSession[AA_CHANNELS], frames;
    unsigned __int64 soundTs;       // the phone's time of the piece given to the sound now, microseconds; 0 none
    bool             writeFailed;   // a write to the phone failed (logged): none more
    unsigned long    writeFailedAt; // the first one's tick
    volatile bool    stop;
    volatile bool    byeDone;
    bool             silent;         // no answer to the version (switched too early?): try again, not waited out        // the goodbye done (ours answered, or the phone's): the session ended on purpose
    void           (*mic)(void* ctx, bool open);   // set after AaOpen: the phone opens / closes the microphone (the
    void*            micCtx;                       // assistant listens); on the session's thread; NULL - only answered
    AaInfoFn         info;           // set after AaOpen; NULL - only logged
    void*            infoCtx;
    char             btAddr[24];     // set after AaOpen: the unit's Bluetooth address ("" - no Bluetooth service)
    int              pixelAspectE4;  // set after AaOpen: the unit's pixel told to the phone (0 - not told)
    char             btPhone[24];    // the phone connected to the unit over Bluetooth (its pairing: "already paired")
    bool             sensorOn[24];   // the sensors the phone started (by type)
    bool             locationTold;   // the first GPS point sent (logged once)
    volatile bool    night;          // VestaHome's night (AaSetNight), told when the phone starts the sensor
    unsigned long  (*tick)(void);    // the clock, ms (AaOpen: GetTickCount; the tests their own)
    unsigned long    lastIn, lastPing;   // the watch: the phone last heard, our last ping
    bool             hung;           // the session closed by the watch: the phone stopped answering
};

// The watch on the phone (HU 24.11: it stopped reading - the touches and the sound stood, a black screen until the
// unit was restarted; the video alone tells nothing - a still screen sends none): nothing from the phone for
// AA_PING_MS - a ping (it answers even with nothing to show); nothing for AA_QUIET_MS, or writes to it failing for
// AA_WRITE_GRACE_MS - hung (HU 26.11: not at the first failed one - the cable pulled fails a write before the read
// tells the phone is gone, and that was said as "not answering").
enum { AA_PING_MS = 5000, AA_QUIET_MS = 20000, AA_WRITE_GRACE_MS = 3000 };
enum { AA_WATCH_OK, AA_WATCH_PING, AA_WATCH_HUNG };
int AaWatch(unsigned long now, unsigned long lastIn, unsigned long lastPing, bool writeFailed, unsigned long failedAt);

// Set up: the link, where the video goes, the log; the unit's certificate and key (PEM). false: not usable.
bool AaOpen(AaSession* s, const AaLink& link, AaVideoFn video, void* videoCtx, AaLogFn log, const char* certPem,
            int certLen, const char* keyPem, int keyLen);
// The version and TLS: false - the phone said no, broke off or was gone.
bool AaConnect(AaSession* s, const void* seed, int seedLen);
// The phone's messages until it is gone, hung (the watch: s->hung) or s->stop: the reason in the log.
void AaRun(AaSession* s);
// A touch on the screen (800 x 480): AA_PRESS / AA_DRAG / AA_RELEASE; from any thread.
void AaSendTouch(AaSession* s, int x, int y, int action);
void AaSendKey(AaSession* s, int keycode);   // a wheel key: pressed, then released
// The video's focus (2026-11-15, the user: back to VestaHome without the cable out): away - the phone may stop sending;
// back - it starts again with its codec's set and a key frame. From any thread.
void AaSendFocus(AaSession* s, bool on);
// Goodbye (the user 2026-11-19: AA's own exit ends the session, the cable freed): the phone told, the session stops
// on its answer (AaRun returns, byeDone). From any thread; the caller sets stop itself if no answer comes.
void AaSendBye(AaSession* s);
// The video shown anew (the decoder started again): the codec's set, kept, goes before the next frame (HU 18.11: the
// set had gone with a frame shown nowhere - a black screen, the sound on). From any thread.
void AaVideoAgain(AaSession* s);
// The sound gone to another source (MODE to the radio, VestaHome's "sound.lost"): the phone is told it lost the
// audio focus - it pauses its music; it asks for the focus again when played. From any thread.
void AaSendAudioLoss(AaSession* s);
// The car's GPS (VestaHome's "gps"): the location and the speed, each if the phone started it. From any thread.
void AaSendLocation(AaSession* s, double lat, double lon, int kmh, int course);
// VestaHome's night: kept, told at once if the phone started the night sensor. From any thread.
void AaSetNight(AaSession* s, bool on);
// The unit's microphone to the phone (the assistant): 16 kHz mono 16-bit PCM, its time in microseconds. Any thread.
void AaSendMic(AaSession* s, const u8* pcm, int len, unsigned __int64 timeUs);
void AaClose(AaSession* s);

#endif
