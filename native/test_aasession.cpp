// Android Auto's session (aasession.h) on the PC against a made-up phone in the same process: its TLS a BearSSL
// server with the unit's own certificate (..\tools\hu_cert.pem / hu_key.pem, tools/get_cert.py - without them the
// test says so and passes), its part the bench's phone (2026-11-13): the services asked for, a channel opened, the
// video set up, started, a frame in two parts with a ping between them, a sensor started.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <wchar.h>
#include <winsock2.h>   // (before windows.h: the phone behind a socket, TestWholeTcp)
#include "aasession.h"
#include "aatcp.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static wchar_t s_said[8192];   // the session's log lines, one after another
static int s_saidLen;

static void Quiet(const wchar_t* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int room = (int)(sizeof(s_said) / sizeof(s_said[0])) - s_saidLen - 2;
    int n = room > 0 ? _vsnwprintf(s_said + s_saidLen, room, fmt, a) : -1;
    va_end(a);
    if (n > 0)
        s_saidLen += n, s_said[s_saidLen++] = L'\n', s_said[s_saidLen] = 0;
}

static bool Said(const wchar_t* what)
{
    return wcsstr(s_said, what) != NULL;
}

static char* ReadFile(const char* path, int* len)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *len = (int)ftell(f);
    fseek(f, 0, SEEK_SET);
    char* d = (char*)malloc(*len);
    fread(d, 1, *len, f);
    fclose(f);
    return d;
}

// ---- the phone

static br_ssl_server_context s_sc;
static unsigned char         s_sio[BR_SSL_BUFSIZE_BIDI];
static u8  s_toUnit[400000];        // its bytes not read yet
static int s_toUnitLen, s_toUnitAt, s_emptyReads;
static int s_status;                // its version answer's status
static int s_tlsWrong;              // TLS: 1 - a message of another id instead, 2 - silence
static bool s_versionTwice;         // the version answered twice (a late answer to the try before, HU 25.11)
static int s_drivingKind = -1;      // the driving event's sensor field
static bool s_tlsUp, s_gone;
static int s_versionAsks, s_ackSession, s_acks, s_touches, s_touchX, s_touchY, s_pings, s_sensorEvents;
static int s_keyCode, s_keyDowns, s_keyUps;   // the wheel's keys the phone got
static bool s_aspectTold;   // the discovery told the phone the unit's pixel (11060: field 8 in the video config)
static bool s_discovered, s_opened, s_openControl, s_setUp, s_focused, s_sensorOk;
static u8  s_pingBack[16];
static int s_pingBackLen;
static u8  s_video[4000];
static int s_videoLen, s_videoAus;
static int s_frameLen = 3000;       // the video frame's size (bigger than the session joins: dropped, still acked)

static void Raw(int ch, int flags, const u8* payload, int len, int total)   // one frame to the unit
{
    u8* o = s_toUnit + s_toUnitLen;
    bool head8 = (flags & AA_FIRST) && !(flags & AA_LAST);
    o[0] = (u8)ch;
    o[1] = (u8)flags;
    o[2] = (u8)(len >> 8);
    o[3] = (u8)len;
    int h = 4;
    if (head8) {
        o[4] = (u8)(total >> 24);
        o[5] = (u8)(total >> 16);
        o[6] = (u8)(total >> 8);
        o[7] = (u8)total;
        h = 8;
    }
    memcpy(o + h, payload, len);
    s_toUnitLen += h + len;
}

static int ServerOut(u8* out, int cap)
{
    int n = 0;
    size_t len;
    unsigned char* rec;
    while (n < cap && (rec = br_ssl_engine_sendrec_buf(&s_sc.eng, &len)) != 0) {
        int k = (int)len < cap - n ? (int)len : cap - n;
        memcpy(out + n, rec, k);
        br_ssl_engine_sendrec_ack(&s_sc.eng, k);
        n += k;
    }
    return n;
}

static void ServerIn(const u8* rec, int len)
{
    while (len > 0) {
        size_t room;
        unsigned char* buf = br_ssl_engine_recvrec_buf(&s_sc.eng, &room);
        if (!buf)
            return;
        int k = (int)room < len ? (int)room : len;
        memcpy(buf, rec, k);
        br_ssl_engine_recvrec_ack(&s_sc.eng, k);
        rec += k;
        len -= k;
    }
}

static int Seal(const u8* plain, int len, u8* out)   // the phone's plain bytes as records
{
    int n = 0, put = 0;
    while (put < len) {
        size_t room;
        unsigned char* b = br_ssl_engine_sendapp_buf(&s_sc.eng, &room);
        if (!b)
            break;
        int k = (int)room < len - put ? (int)room : len - put;
        memcpy(b, plain + put, k);
        br_ssl_engine_sendapp_ack(&s_sc.eng, k);
        put += k;
        br_ssl_engine_flush(&s_sc.eng, 0);
        n += ServerOut(out + n, 60000 - n);
    }
    return n;
}

static void Send(int ch, int id, const u8* body, int len, int extra = 0)   // an encrypted message in one frame
{
    static u8 plain[8000], rec[60000];
    plain[0] = (u8)(id >> 8);
    plain[1] = (u8)id;
    memcpy(plain + 2, body, len);
    int n = Seal(plain, 2 + len, rec);
    Raw(ch, AA_FIRST | AA_LAST | AA_ENCRYPTED | extra, rec, n, 0);
}

static void Plain(int id, const u8* body, int len)   // a plain message on the control channel
{
    u8 m[20000];
    m[0] = (u8)(id >> 8);
    m[1] = (u8)id;
    memcpy(m + 2, body, len);
    Raw(0, AA_FIRST | AA_LAST, m, 2 + len, 0);
}

static const u8 kSps[] = { 0, 0, 0, 1, 0x67, 0x42, 0xC0, 0x1F, 0, 0, 0, 1, 0x68, 0xCE };

static void VideoFrame()   // the codec's set, then a frame with its timestamp in two frames, a ping between them
{
    Send(AA_CH_VIDEO, AA_MEDIA, kSps, sizeof(kSps));
    static u8 plain[8000], rec[60000];
    plain[0] = 0;
    plain[1] = 0;   // AA_MEDIA_TS
    memset(plain + 2, 0x11, 8);
    for (int i = 0; i < s_frameLen; i++)
        plain[10 + i] = (u8)(i == 3 ? 1 : i < 3 ? 0 : i * 5);
    int total = 10 + s_frameLen, half = total / 2;
    int n = Seal(plain, half, rec);
    Raw(AA_CH_VIDEO, AA_FIRST | AA_ENCRYPTED, rec, n, total);
    static const u8 ping[] = { 0x08, 0x2A };
    Send(AA_CH_CONTROL, AA_PING_REQUEST, ping, sizeof(ping));
    n = Seal(plain + half, total - half, rec);
    Raw(AA_CH_VIDEO, AA_LAST | AA_ENCRYPTED, rec, n, 0);
}

struct Heard_ { int ch, id, bl; u8 b[64]; };
static Heard_ s_log[64];
static int s_logN;
static bool s_answerPings = true;   // the phone answers the unit's pings (false: it hung, HU 24.11)
static int  s_unitPings;            // the unit's pings it got
static bool s_stays;                // the script's end: the phone stays connected (not the cable out)
static int s_emptyFrames;   // frames of the unit's with nothing in them (a message unanswered)
static bool s_endWhenEmpty;   // TestRest: the phone only listens; its bytes read, the session ends

static const Heard_* Got(int ch, int id, int nth = 0)
{
    for (int i = 0; i < s_logN; i++)
        if (s_log[i].ch == ch && s_log[i].id == id && nth-- == 0)
            return &s_log[i];
    return NULL;
}

static void Heard(int ch, int flags, const u8* m, int len)   // a decrypted message of the unit's, answered
{
    int id = m[0] << 8 | m[1];
    const u8* body = m + 2;
    int bl = len - 2;
    if (s_logN < 64) {
        Heard_& h = s_log[s_logN++];
        h.ch = ch;
        h.id = id;
        h.bl = bl < (int)sizeof(h.b) ? bl : (int)sizeof(h.b);
        memcpy(h.b, body, h.bl);
    }
    if (s_endWhenEmpty)
        return;
    if (ch == AA_CH_CONTROL && id == AA_DISCOVERY_RESPONSE) {
        s_discovered = bl > 20 && memchr(body, 'V', bl);
        s_aspectTold = false;
        for (int i = 0; i + 3 <= bl; i++)
            s_aspectTold |= !memcmp(body + i, "\x40\xb4\x56", 3);
        Send(AA_CH_VIDEO, AA_OPEN_REQUEST, (const u8*)"\x08\x00\x10\x03", 4, AA_CONTROL);
    } else if (ch == AA_CH_VIDEO && id == AA_OPEN_RESPONSE) {
        s_opened = true;
        s_openControl = (flags & AA_CONTROL) != 0;
        Send(AA_CH_VIDEO, AA_SETUP_REQUEST, (const u8*)"\x08\x03", 2);
    } else if (ch == AA_CH_VIDEO && id == AA_SETUP_RESPONSE) {
        s_setUp = true;
    } else if (ch == AA_CH_VIDEO && id == AA_VIDEO_FOCUS) {
        s_focused = true;
        Send(AA_CH_VIDEO, AA_START, (const u8*)"\x08\x05\x10\x00", 4);
        VideoFrame();
    } else if (ch == AA_CH_CONTROL && id == AA_PING_REQUEST) {
        s_unitPings++;
        if (s_answerPings)
            Send(AA_CH_CONTROL, AA_PING_RESPONSE, body, bl);
    } else if (ch == AA_CH_CONTROL && id == AA_PING_RESPONSE) {
        s_pings++;
        s_pingBackLen = bl;
        memcpy(s_pingBack, body, bl < 16 ? bl : 16);
    } else if (ch == AA_CH_VIDEO && id == AA_MEDIA_ACK) {
        s_acks++;
        s_ackSession = (int)PbGet(body, bl, 1, 0);
        if (s_acks == 2)   // (the codec's set and the frame: each acknowledged)
            Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x08\x0D\x10\x00", 4);
    } else if (ch == AA_CH_SENSOR && id == AA_SENSOR_START_RESPONSE) {
        s_sensorOk = PbGet(body, bl, 1, 9) == 0;
    } else if (ch == AA_CH_SENSOR && id == AA_SENSOR_EVENT) {
        s_sensorEvents++;
        int at = 0;
        PbField f;
        while (PbNext(body, bl, &at, &f))
            if (f.wire == 2)
                s_drivingKind = f.field;
        s_gone = !s_stays;   // (the script's end: the cable out - or it stays, quiet)
    } else if (ch == AA_CH_INPUT && id == AA_INPUT_EVENT) {
        s_touches++;
        int at = 0;
        PbField f;
        while (PbNext(body, bl, &at, &f))
            if (f.field == 4 && f.wire == 2) {   // a key: ButtonEvents { ButtonEvent { code, pressed } }
                int a2 = 0;
                PbField g;
                if (PbNext(f.data, f.len, &a2, &g) && g.field == 1 && g.wire == 2) {
                    s_keyCode = (int)PbGet(g.data, g.len, 1, 0);
                    PbGet(g.data, g.len, 2, 0) ? s_keyDowns++ : s_keyUps++;
                }
            } else if (f.field == 3 && f.wire == 2) {
                int a2 = 0;
                PbField g;
                if (PbNext(f.data, f.len, &a2, &g) && g.field == 1 && g.wire == 2) {
                    s_touchX = (int)PbGet(g.data, g.len, 1, 0);
                    s_touchY = (int)PbGet(g.data, g.len, 2, 0);
                }
            }
    }
}

static void Took(const u8* d, int n)   // one frame from the unit
{
    AaFrame f;
    int used = AaParse(d, n, &f);
    if (!used)
        return;
    int id = f.len >= 2 ? f.payload[0] << 8 | f.payload[1] : -1;
    if (!f.len)
        s_emptyFrames++;
    if (!(f.flags & AA_ENCRYPTED)) {
        if (id == AA_VERSION_REQUEST) {
            s_versionAsks++;
            u8 v[6] = { 0, 1, 0, 7, (u8)(s_status >> 8), (u8)s_status };
            Plain(AA_VERSION_RESPONSE, v, 6);
            if (s_versionTwice)
                Plain(AA_VERSION_RESPONSE, v, 6);
        } else if (id == AA_SSL_HANDSHAKE && s_tlsWrong) {
            if (s_tlsWrong == 1)
                Plain(AA_OPEN_REQUEST, (const u8*)"\x08\x00", 2);
        } else if (id == AA_SSL_HANDSHAKE) {
            ServerIn(f.payload + 2, f.len - 2);
            static u8 out[40000];
            int k = ServerOut(out, sizeof(out));
            if (k)
                Plain(AA_SSL_HANDSHAKE, out, k);
        } else if (id == AA_AUTH_COMPLETE) {
            s_tlsUp = true;
            Send(AA_CH_CONTROL, AA_DISCOVERY_REQUEST, (const u8*)"\x22\x02Mi", 4);
        }
        return;
    }
    ServerIn(f.payload, f.len);
    size_t len = 0;
    unsigned char* got = br_ssl_engine_recvapp_buf(&s_sc.eng, &len);
    if (!got)
        return;
    static u8 m[8000];
    memcpy(m, got, len);
    br_ssl_engine_recvapp_ack(&s_sc.eng, len);
    Heard(f.channel, f.flags, m, (int)len);
}

static bool s_refuseWrites;   // the phone's end refuses the unit's writes (the cable half out)
static int  s_writeTries;     // the unit's writes that came to the link
static int  s_goneAfter;      // > 0: the phone gone after so many empty reads (the cable pulled)

static bool PhoneWrite(void*, const u8* buf, int len)
{
    s_writeTries++;
    if (s_gone || s_refuseWrites)
        return false;
    int at = 0;
    while (at < len) {
        AaFrame f;
        int used = AaParse(buf + at, len - at, &f);
        if (!used)
            break;
        Took(buf + at, used);
        at += used;
    }
    return true;
}

static int PhoneRead(void*, u8* buf, int cap)
{
    if (s_toUnitAt < s_toUnitLen) {
        int k = s_toUnitLen - s_toUnitAt < cap ? s_toUnitLen - s_toUnitAt : cap;
        k = k > 700 ? 700 : k;   // (the bytes in pieces, as USB transfers bring them)
        memcpy(buf, s_toUnit + s_toUnitAt, k);
        s_toUnitAt += k;
        if (s_toUnitAt == s_toUnitLen)
            s_toUnitAt = s_toUnitLen = 0;
        return k;
    }
    ++s_emptyReads;
    return s_gone || s_endWhenEmpty || s_emptyReads > 50 || (s_goneAfter && s_emptyReads > s_goneAfter) ? -1 : 0;
}

static int s_acksAtVideo;   // the acknowledgements the phone had when a frame went to the decoder
static void OnVideo(void*, const u8* au, int len)
{
    s_videoAus++;
    s_acksAtVideo = s_acks;
    if (len <= (int)sizeof(s_video)) {
        memcpy(s_video, au, len);
        s_videoLen = len;
    }
}

static AaSession s_s;
static int s_soundStarts[AA_CHANNELS], s_soundStops[AA_CHANNELS], s_soundData[AA_CHANNELS];
static u8  s_pcm[AA_CHANNELS][8];
static int s_pcmLen[AA_CHANNELS];
static int s_acksAtSound;            // the phone had a media acknowledgement when the last piece went to the player
static unsigned __int64 s_soundTs;   // ... its time (the session's soundTs)

static void OnSound(void*, int ch, int event, const u8* pcm, int len)
{
    if (event == AA_SOUND_START)
        s_soundStarts[ch]++;
    else if (event == AA_SOUND_STOP)
        s_soundStops[ch]++;
    else {
        s_soundData[ch]++;
        s_acksAtSound = Got(AA_CH_MEDIA, AA_MEDIA_ACK) != NULL;
        s_soundTs = s_s.soundTs;
        s_pcmLen[ch] = len;
        memcpy(s_pcm[ch], pcm, len < 8 ? len : 8);
    }
}

// ---- the tests

static char *s_cert, *s_key;
static int s_certLen, s_keyLen;

static void Phone(int status)
{
    s_toUnitLen = s_toUnitAt = s_emptyReads = 0;
    s_status = status;
    s_tlsUp = s_gone = s_discovered = s_opened = s_openControl = s_setUp = s_focused = s_sensorOk = false;
    s_versionAsks = s_ackSession = s_acks = s_touches = s_pings = s_sensorEvents = s_videoLen = s_videoAus = 0;
    s_touchX = s_touchY = -1;
    AaTls keys;   // (the server's chain and key: the unit's own, parsed the same way)
    static AaTls s_keys;
    AaTlsInit(&s_keys, s_cert, s_certLen, s_key, s_keyLen);
    (void)keys;
    br_ssl_server_init_full_rsa(&s_sc, &s_keys.chain, 1, &s_keys.key);
    br_ssl_engine_set_buffer(&s_sc.eng, s_sio, sizeof(s_sio), 1);
    static const char seed[] = "the phone's own randomness, for the test";
    br_ssl_engine_inject_entropy(&s_sc.eng, seed, sizeof(seed));
    br_ssl_server_reset(&s_sc);
}

static bool Open()
{
    AaLink link = { NULL, PhoneRead, PhoneWrite };
    return AaOpen(&s_s, link, OnVideo, NULL, Quiet, s_cert, s_certLen, s_key, s_keyLen);
}

static void TestWhole()
{
    Phone(0);
    Check(Open(), "open: the certificate and key taken");
    s_s.pixelAspectE4 = AA_PIXEL_ASPECT_E4;
    Check(AaConnect(&s_s, "seed", 4), "connect: the version agreed, TLS done");
    Check(s_versionAsks == 1 && s_tlsUp, "connect: one version request, then auth complete");
    AaRun(&s_s);
    Check(s_discovered, "the services offered (the discovery answered)");
    Check(s_aspectTold, "the services: the unit's pixel aspect told as the session was set");
    Check(s_opened && s_openControl, "a channel opened: answered as a control-kind message");
    Check(s_setUp && s_focused, "video: set up, focus given");
    Check(s_videoAus == 1, "video: one access unit given out");
    int frame = s_frameLen;
    Check(s_videoLen == (int)sizeof(kSps) + frame && !memcmp(s_video, kSps, sizeof(kSps)) && s_video[sizeof(kSps) + 3] == 1,
          "video: the codec's set before the frame, its timestamp cut, the two parts joined");
    Check(s_acks == 2 && s_ackSession == 5, "video: the codec's set and the frame acknowledged with the session's number");
    Check(s_acksAtVideo == 2, "video: the frame acknowledged before it goes to the decoder (HU 26.11: a slow push "
          "held the acks back - the phone fell to 3 frames a second)");
    Check(s_pings == 1 && s_pingBackLen == 2 && s_pingBack[1] == 0x2A, "a ping between a frame's parts answered");
    Check(s_sensorOk && s_sensorEvents == 1, "sensor: started, its event sent");
    Check(s_drivingKind == AA_SENSOR_DRIVING, "sensor: the driving status asked - the driving event");
    s_gone = false;   // (the cable back for the touch)
    AaSendTouch(&s_s, 400, 240, AA_PRESS);
    Check(s_touches == 1 && s_touchX == 400 && s_touchY == 240, "a touch reaches the phone where it was");
    s_keyDowns = s_keyUps = 0;
    AaSendKey(&s_s, AA_KEY_PREV);
    Check(s_keyCode == AA_KEY_PREV && s_keyDowns == 1 && s_keyUps == 1 && s_touches == 3,
          "a wheel key reaches the phone: pressed and released (two input events)");
    s_logN = 0;
    AaSendFocus(&s_s, false);
    AaSendFocus(&s_s, true);
    const Heard_* off = Got(AA_CH_VIDEO, AA_VIDEO_FOCUS), *on = Got(AA_CH_VIDEO, AA_VIDEO_FOCUS, 1);
    Check(off && on && PbGet(off->b, off->bl, 1, 0) == 2 && PbGet(on->b, on->bl, 1, 0) == 1,
          "focus: away (VestaHome in front) then back - the phone told each");
    s_logN = 0;
    AaSendAudioLoss(&s_s);
    const Heard_* lost = Got(AA_CH_CONTROL, AA_AUDIO_FOCUS_RESPONSE);
    Check(lost && PbGet(lost->b, lost->bl, 1, 0) == 3, "sound: another source (MODE) - the phone told it lost focus");
    AaClose(&s_s);
}

// ---- the same phone behind a socket (Android Auto over Wi-Fi, aatcp.h, 2026-12-03): the unit's bytes over the PC's
// loopback, the phone's thread answers them as the cable's test does - the session must not tell the two apart

static SOCKET s_relayListen;

static int Whole(const u8* d, int n)   // the bytes of the whole frames at d's start
{
    int at = 0;
    AaFrame f;
    for (int used; (used = AaParse(d + at, n - at, &f)) > 0;)
        at += used;
    return at;
}

static bool FromUnit(SOCKET c, u8* got, int* gotLen)   // the unit's bytes in, whole frames to the phone; false - closed
{
    fd_set r;
    FD_ZERO(&r);
    FD_SET(c, &r);
    timeval tv = { 0, 20000 };
    if (select(0, &r, NULL, NULL, &tv) <= 0)
        return true;
    int k = recv(c, (char*)got + *gotLen, 400000 - *gotLen, 0);
    if (k <= 0)
        return false;
    *gotLen += k;
    s_emptyReads = 0;   // (the unit spoke: the phone's patience anew - its end is 50 quiet turns, 1 s)
    int used = Whole(got, *gotLen);
    PhoneWrite(NULL, got, used);
    memmove(got, got + used, *gotLen - used);
    *gotLen -= used;
    return true;
}

static DWORD WINAPI Relay(LPVOID)
{
    SOCKET c = accept(s_relayListen, NULL, NULL);
    static u8 got[400000];
    int gotLen = 0;
    u8 out[4096];
    for (int n; FromUnit(c, got, &gotLen) && (n = PhoneRead(NULL, out, sizeof(out))) >= 0;)
        if (n > 0)
            send(c, (const char*)out, n, 0);
    closesocket(c);   // (the phone gone: its script over)
    return 0;
}

static void TestWholeTcp()
{
    Phone(0);
    s_saidLen = 0, s_said[0] = 0;
    AaTcpStart();
    s_relayListen = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(0x7F000001);
    int len = sizeof(a);
    bind(s_relayListen, (sockaddr*)&a, sizeof(a));
    listen(s_relayListen, 1);
    getsockname(s_relayListen, (sockaddr*)&a, &len);
    HANDLE relay = CreateThread(NULL, 0, Relay, NULL, 0, NULL);
    AaTcp t = { ~0u, 1000 };
    AaIp ip = 0x7F000001;
    Check(AaTcpFind(&t, &ip, 1, ntohs(a.sin_port), 1, 2000) == 0, "tcp: the phone found on its port");
    AaLink link = { &t, AaTcpRead, AaTcpWrite };
    Check(AaOpen(&s_s, link, OnVideo, NULL, Quiet, s_cert, s_certLen, s_key, s_keyLen), "tcp: open");
    Check(AaConnect(&s_s, "seed", 4) && s_versionAsks == 1, "tcp: the version agreed, TLS done");
    AaRun(&s_s);
    Check(WaitForSingleObject(relay, 10000) == WAIT_OBJECT_0, "tcp: the phone's script over");
    Check(s_discovered && s_opened && s_setUp && s_focused, "tcp: the services, a channel, the video set up, focused");
    Check(!s_aspectTold, "tcp: the pixel aspect off (0) - not told");
    Check(s_videoAus == 1 && s_videoLen == (int)sizeof(kSps) + s_frameLen && !memcmp(s_video, kSps, sizeof(kSps)),
          "tcp: the frame given out whole, its codec's set before it");
    Check(s_acks == 2 && s_pings == 1 && s_sensorOk, "tcp: the frames acknowledged, the ping answered, the sensor on");
    Check(Said(L"телефон отключён"), "tcp: the phone's socket closed - the session's end as the cable's out");
    AaClose(&s_s);
    AaTcpClose(&t);
    CloseHandle(relay);
    closesocket(s_relayListen);
}

static void TestRefused()
{
    Phone(0xFFFF);
    Check(Open() && !AaConnect(&s_s, "seed", 4) && !s_tlsUp, "the phone refuses the version - no TLS");
    Check(!s_s.silent, "refused: it answered (not silent) - its old session waited out");
    AaClose(&s_s);
    Phone(0);
    s_gone = true;
    AaLink link = { NULL, PhoneRead, PhoneWrite };
    Check(AaOpen(&s_s, link, OnVideo, NULL, Quiet, s_cert, s_certLen, s_key, s_keyLen), "open again");
    Check(!AaConnect(&s_s, "seed", 4), "the phone gone before its answer - false");
    Check(s_s.silent, "no answer to the version: silent - tried again, not waited out (sheet 41)");
    AaClose(&s_s);
    Check(!AaOpen(&s_s, link, OnVideo, NULL, Quiet, "junk", 4, s_key, s_keyLen), "open: no certificate - false");
}

// HU 25.11 (VestaLogs(6)): after the cable's glitch each new try - "no answer to the version", in a second the
// version agreed, then "TLS не сложился (0)" seven times in 10 min: the late answer to the try before came in place of
// the phone's TLS. A version answer in the TLS's way is passed over.
static void TestLateVersion()
{
    Phone(0);
    s_versionTwice = true;
    Open();
    Check(AaConnect(&s_s, "seed", 4) && s_tlsUp, "a second (late) version answer before the TLS: passed over, TLS done");
    AaClose(&s_s);
    s_versionTwice = false;
}

static void TestTlsRefused()
{
    for (int k = 1; k <= 2; k++) {
        Phone(0);
        s_tlsWrong = k;
        Open();
        Check(!AaConnect(&s_s, "seed", 4) && !s_tlsUp && !s_s.ready,
              k == 1 ? "TLS: another message instead of the handshake - false" : "TLS: the phone silent - false");
        AaClose(&s_s);
    }
    s_tlsWrong = 0;
}

static void TestConfigEdge()   // a codec's set of exactly 512 bytes is kept and put before the frame
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_logN = 0;
    static u8 set[512];
    memset(set, 0x42, sizeof(set));
    Send(AA_CH_VIDEO, AA_MEDIA, set, sizeof(set));
    static const u8 ts[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4 };
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts, sizeof(ts));
    Send(AA_CH_MEDIA, AA_MEDIA_TS, ts, sizeof(ts));
    s_endWhenEmpty = true;
    s_videoAus = 0;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    Check(s_videoAus == 1 && s_videoLen == 512 + 4 && s_video[0] == 0x42 && s_video[512] == 1,
          "video: a 512-byte set kept, before the frame");
    Check(Got(AA_CH_MEDIA, AA_MEDIA_ACK) != NULL, "sound with nowhere to go (no player): still acknowledged");
    // HU 18.11: the set went with a frame shown nowhere (the support splash), the decoder never got it - black.
    // A new show (AaVideoAgain) puts the kept set before the next frame again.
    s_videoAus = 0;
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts, sizeof(ts));
    s_endWhenEmpty = true;
    AaRun(&s_s);
    Check(s_videoAus == 1 && s_videoLen == 4, "video: the set once only - the next frame alone");
    AaVideoAgain(&s_s);
    s_videoAus = 0;
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts, sizeof(ts));
    AaRun(&s_s);
    s_endWhenEmpty = false;
    Check(s_videoAus == 1 && s_videoLen == 512 + 4 && s_video[0] == 0x42 && s_video[512] == 1,
          "video shown again: the kept set before its next frame (HU 18.11: black screen, sound on)");
    AaClose(&s_s);
}

// The car's sensors (2026-11-17, the user: "Android Auto по максимуму"): the location and the speed only after the
// phone started them; the night as VestaHome's, at the start and on each change.
static __int64 Field(const Heard_* h, int field, int sub, int dflt)   // a sensor event's field's sub-field
{
    int at = 0;
    PbField f;
    while (h && PbNext(h->b, h->bl, &at, &f))
        if (f.field == field && f.wire == 2)
            return (__int64)PbGet(f.data, f.len, sub, dflt);
    return dflt;
}

static int SaidTimes(const wchar_t* what)
{
    int n = 0;
    for (const wchar_t* p = wcsstr(s_said, what); p; p = wcsstr(p + 1, what))
        n++;
    return n;
}

static void TestSensors()
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_logN = 0;
    AaSendLocation(&s_s, 53.2001, 50.15, 36, 270);   // not started yet: nothing
    AaSetNight(&s_s, true);
    Check(Got(AA_CH_SENSOR, AA_SENSOR_EVENT) == NULL, "sensors not started: nothing sent");
    Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x08\x0A", 2);
    Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x08\x03", 2);
    s_endWhenEmpty = true;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    const Heard_* h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT);
    Check(Field(h, AA_SENSOR_NIGHT, 1, 9) == 1, "night started: VestaHome's night told (it was set before)");
    int n = 0;
    while (Got(AA_CH_SENSOR, AA_SENSOR_EVENT, n))
        n++;
    s_gone = false;          // (the made-up phone pulls its cable after each sensor event: put back,
    s_endWhenEmpty = true;   // and it only listens)
    s_saidLen = 0;
    s_said[0] = 0;
    AaSendLocation(&s_s, 53.2001, 50.15, 36, 270);
    h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT, n);
    Check(Field(h, AA_SENSOR_LOCATION, 2, 0) == 532001000 && Field(h, AA_SENSOR_LOCATION, 7, 0) == 270000000,
          "location started: the point and the course");
    __int64 us = Field(h, AA_SENSOR_LOCATION, 1, 0);   // (sheet 41: the phone's proto needs it)
    Check(us > 1700000000000000i64 && us < 4000000000000000i64, "location: its time, microseconds since 1970 (now)");
    Check(Field(h, AA_SENSOR_LOCATION, 4, 0) == 10000, "location: accuracy 10 m");
    AaSendLocation(&s_s, 53.2002, 50.15, 36, 270);   // (a second point: not logged again)
    Check(SaidTimes(L"первая точка GPS") == 1, "the first point logged, once");
    h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT, n + 1);
    Check(Field(h, AA_SENSOR_SPEED, 1, 0) == 10000, "speed started: 36 km/h = 10 m/s");
    AaSetNight(&s_s, false);
    h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT, n + 4);
    Check(h && Field(h, AA_SENSOR_NIGHT, 1, 9) == 0, "the night changed: told at once");
    s_endWhenEmpty = false;
    AaClose(&s_s);
}

// The goodbye (the user 2026-11-19: AA's own exit ends the session - the cable is free for the phone's tethering)
static void TestGoodbye()
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_logN = 0;
    AaSendBye(&s_s);
    const Heard_* h = Got(AA_CH_CONTROL, AA_SHUTDOWN_REQUEST);
    Check(h && PbGet(h->b, h->bl, 1, 0) == 1, "our goodbye: the user's choice");
    Check(!s_s.stop, "our goodbye: the session waits for the answer");
    Send(AA_CH_CONTROL, AA_SHUTDOWN_RESPONSE, (const u8*)"", 0);
    s_endWhenEmpty = true;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    Check(s_s.stop && s_s.byeDone, "the phone answered the goodbye: the session stops, said done");
    AaClose(&s_s);

    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_logN = 0;
    Send(AA_CH_CONTROL, AA_SHUTDOWN_REQUEST, (const u8*)"", 2);
    s_endWhenEmpty = true;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    Check(Got(AA_CH_CONTROL, AA_SHUTDOWN_RESPONSE) != NULL && s_s.stop && s_s.byeDone,
          "the phone's goodbye: answered, the session stops");
    AaClose(&s_s);
}

// Bluetooth, the navigation, what plays, the calls, the assistant (2026-11-17)
static AaInfo s_info[16];
static int    s_infoN;
static u8  s_art[16];
static int s_artLen = -1;
static void OnInfo(void*, const AaInfo& in)
{
    if (s_infoN < 16)
        s_info[s_infoN++] = in;
    if (in.kind == AA_INFO_PLAY_META) {   // (the cover: valid only during the call)
        s_artLen = in.blobLen;
        if (in.blob && in.blobLen <= (int)sizeof(s_art))
            memcpy(s_art, in.blob, in.blobLen);
    }
}

static const AaInfo* InfoOf(int kind)
{
    for (int i = 0; i < s_infoN; i++)
        if (s_info[i].kind == kind)
            return &s_info[i];
    return NULL;
}

static char s_micLog[16];
static void OnMic(void*, bool open)
{
    size_t n = strlen(s_micLog);
    if (n < sizeof(s_micLog) - 1)
        s_micLog[n] = open ? '1' : '0', s_micLog[n + 1] = 0;
}

static void TestServices()
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_s.info = OnInfo;
    strcpy(s_s.btPhone, "A4:E2:87:98:D6:9F");
    s_logN = s_infoN = 0;
    Send(AA_CH_BT, AA_BT_PAIR_REQUEST, (const u8*)"\x0a\x11" "a4:e2:87:98:d6:9f" "\x10\x04", 21);
    Send(AA_CH_BT, AA_BT_PAIR_REQUEST, (const u8*)"\x0a\x11" "11:22:33:44:55:66" "\x10\x02", 21);
    Send(AA_CH_NAV, AA_NAV_STATUS, (const u8*)"\x08\x01", 2);
    Send(AA_CH_NAV, AA_NAV_TURN, (const u8*)"\x0a\x05Lenin\x10\x02\x18\x04", 11);
    Send(AA_CH_NAV, AA_NAV_DISTANCE, (const u8*)"\x08\xde\x02\x10\x1e\x18\xb0\xae\x15\x20\x01", 11);
    Send(AA_CH_PLAYBACK, AA_PLAYBACK_STATUS, (const u8*)"\x08\x02\x12\x05Music\x18\x2a", 11);
    Send(AA_CH_PLAYBACK, AA_PLAYBACK_META, (const u8*)"\x0a\x04Song\x12\x06" "Artist\x22\x04\xff\xd8\xff\xe0\x30\xb4\x01", 23);
    Send(AA_CH_PHONE, AA_PHONE_STATUS, (const u8*)"\x0a\x0b\x08\x04\x1a\x03" "123" "\x22\x02Me", 13);
    Send(AA_CH_CONTROL, AA_VOICE_SESSION, (const u8*)"\x08\x01", 2);
    s_s.mic = OnMic;
    s_micLog[0] = 0;
    Send(AA_CH_MIC, AA_MIC_REQUEST, (const u8*)"\x08\x01\x20\x04", 4);   // the assistant listens
    Send(AA_CH_MIC, AA_MIC_REQUEST, (const u8*)"\x08\x00", 2);           // and is done
    s_endWhenEmpty = true;
    AaRun(&s_s);
    Check(!strcmp(s_micLog, "10"), "microphone: opened, then closed - the add-on told each");
    Check(Got(AA_CH_MIC, AA_MIC_RESPONSE) && Got(AA_CH_MIC, AA_MIC_RESPONSE, 1), "microphone: each request answered");
    static const u8 voice[6] = { 1, 2, 3, 4, 5, 6 };
    AaSendMic(&s_s, voice, sizeof(voice), 0x0102030405060708ULL);
    const Heard_* m = Got(AA_CH_MIC, AA_MEDIA_TS);
    Check(m && m->bl == 14 && m->b[0] == 1 && m->b[7] == 8 && !memcmp(m->b + 8, voice, 6),
          "microphone: the unit's sound to the phone - its time (8 bytes) and the PCM");
    static u8 frame[4096];   // a whole frame as the guide asks: 2048 samples
    AaSendMic(&s_s, frame, sizeof(frame), 1);
    Check(Got(AA_CH_MIC, AA_MEDIA_TS, 1) != NULL, "microphone: a whole 2048-sample frame sent too");
    s_endWhenEmpty = false;
    const Heard_* h = Got(AA_CH_BT, AA_BT_PAIR_RESPONSE), *h2 = Got(AA_CH_BT, AA_BT_PAIR_RESPONSE, 1);
    Check(h && PbGet(h->b, h->bl, 1, 9) == 0 && PbGet(h->b, h->bl, 2, 9) == 1,
          "Bluetooth: the phone the unit has (any letter case) - success, already paired");
    Check(h2 && PbGet(h2->b, h2->bl, 1, 9) == 0 && PbGet(h2->b, h2->bl, 2, 9) == 0,
          "Bluetooth: another phone - success, not paired (it pairs over Bluetooth)");
    const AaInfo* in = InfoOf(AA_INFO_NAV_STATUS);
    Check(in && in->a == 1, "navigation: active");
    in = InfoOf(AA_INFO_NAV_TURN);
    Check(in && in->a == 4 && in->b == 2 && !strcmp(in->text[0], "Lenin"), "navigation: turn right onto Lenin");
    in = InfoOf(AA_INFO_NAV_DIST);
    Check(in && in->a == 350 && in->b == 30 && in->c == 350000 && in->d == 1, "navigation: 350 m, 30 s");
    in = InfoOf(AA_INFO_PLAY_STATE);
    Check(in && in->a == 2 && in->b == 42 && !strcmp(in->text[0], "Music"), "playback: playing in Music, 42 s in");
    in = InfoOf(AA_INFO_PLAY_META);
    Check(in && !strcmp(in->text[0], "Song") && !strcmp(in->text[1], "Artist") && in->a == 180,
          "playback: the song, the artist, 3 minutes");
    Check(s_artLen == 4 && s_art[0] == 0xFF && s_art[3] == 0xE0, "playback: its cover's bytes given");
    in = InfoOf(AA_INFO_PHONE);
    Check(in && in->a == 4 && in->b == 1 && !strcmp(in->text[0], "123") && !strcmp(in->text[1], "Me"),
          "phone: one call coming, its number and name");
    in = InfoOf(AA_INFO_VOICE);
    Check(in && in->a == 1, "the assistant: started");
    AaClose(&s_s);
}

static void TestBigFrame()
{
    s_frameLen = 7000;
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    AaRun(&s_s);
    Check(s_videoAus == 1 && s_acks == 2, "video: a frame of 7000 bytes given out, acknowledged");
    AaClose(&s_s);
    s_frameLen = 3000;
}

// ---- the rest of a session's messages (2026-11-15, the mutator's survivors): sound, microphone, keys, focus, night,
// broken and oversized messages, a channel out of range, a plain message after TLS, shutdown



static void Split(int ch, int id, int len)   // a message of len body bytes in two encrypted frames
{
    static u8 plain[40000], rec[60000];
    plain[0] = (u8)(id >> 8);
    plain[1] = (u8)id;
    memset(plain + 2, 0x55, len);
    int total = 2 + len, half = total / 2;
    int n = Seal(plain, half, rec);
    Raw(ch, AA_FIRST | AA_ENCRYPTED, rec, n, total);
    n = Seal(plain + half, total - half, rec);
    Raw(ch, AA_LAST | AA_ENCRYPTED, rec, n, 0);
}

static int s_native;
static void OnNative(void*)
{
    s_native++;
}

static void TestSoundAck()   // (VHC27: the player's full queue held each acknowledgement - the phone sent no more)
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_s.sound = OnSound;
    s_logN = 0;
    s_acksAtSound = 0;
    s_soundTs = 0;
    static const u8 ts[12] = { 0, 0, 0, 0, 0, 1, 0, 2, 9, 9, 9, 9 };
    Send(AA_CH_MEDIA, AA_SETUP_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_MEDIA, AA_MEDIA_TS, ts, sizeof(ts));
    s_endWhenEmpty = true;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    const Heard_* setup = Got(AA_CH_MEDIA, AA_SETUP_RESPONSE);
    Check(setup && PbGet(setup->b, setup->bl, 2, 0) == AA_SOUND_UNACKED, "sound: several pieces on their way at once");
    Check(s_acksAtSound == 1, "sound: a piece acknowledged before it goes to the player");
    Check(s_soundTs == 65538, "sound: the piece's time (big-endian, microseconds)");
    memset(s_soundData, 0, sizeof(s_soundData));
    AaClose(&s_s);
}

static void TestRest()
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_s.sound = OnSound;
    s_s.native = OnNative;
    s_native = 0;
    s_logN = 0;
    static const u8 ts4[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 9 };
    Send(AA_CH_MEDIA, AA_SETUP_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_MEDIA, AA_START, (const u8*)"\x10\x00\x08\x07", 4);   // (its number last: a body cut short loses it)
    Send(AA_CH_MEDIA, AA_MEDIA_TS, ts4, sizeof(ts4));
    Send(AA_CH_MEDIA, AA_MEDIA_TS, ts4, 8);   // (its timestamp alone: nothing to play)
    Send(AA_CH_MEDIA, AA_STOP, ts4, 0);
    Send(AA_CH_SPEECH, AA_MEDIA, ts4, 4);
    Send(AA_CH_SYSTEM, AA_SETUP_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_SYSTEM, AA_START, (const u8*)"\x10\x00", 2);   // (no session number in it: 0)
    Send(AA_CH_SYSTEM, AA_MEDIA, ts4, 4);
    Send(AA_CH_MIC, AA_MIC_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_INPUT, AA_BINDING_REQUEST, (const u8*)"\x0a\x01\x03", 3);
    Send(AA_CH_CONTROL, AA_AUDIO_FOCUS_REQUEST, (const u8*)"\x08\x02", 2);
    Send(AA_CH_CONTROL, AA_NAV_FOCUS_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_VIDEO, AA_VIDEO_FOCUS_REQUEST, (const u8*)"\x08\x01", 2);
    Send(AA_CH_VIDEO, AA_VIDEO_FOCUS_REQUEST, (const u8*)"\x08\x00\x10\x02\x18\x01", 6);   // "exit": the screen to the car
    Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x08\x0A\x10\x00", 4);
    Send(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, (const u8*)"\x10\x00\x08\x0D", 4);   // (driving, its kind last)
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts4, 5);          // (shorter than its timestamp)
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts4, 8);          // (its timestamp alone: an empty frame given, acknowledged)
    static u8 big[600];
    memset(big, 0x67, sizeof(big));
    Send(AA_CH_VIDEO, AA_MEDIA, big, sizeof(big));   // (a codec's set too big to keep)
    Send(AA_CH_VIDEO, AA_MEDIA_TS, ts4, sizeof(ts4));
    Split(AA_CH_SENSOR, AA_SENSOR_START_REQUEST, 17000);   // (more than a small channel joins)
    Send(9, AA_PING_REQUEST, (const u8*)"\x08\x01", 2);    // (no such channel)
    u8 one[1] = { 0x00 };
    Raw(AA_CH_CONTROL, AA_FIRST | AA_LAST, one, 1, 0);      // (no id: plain, one byte)
    Plain(AA_PING_REQUEST, (const u8*)"\x08\x05", 2);       // (plain after TLS)
    Send(AA_CH_INPUT, 0x8099, (const u8*)"\x08\x01", 2);    // (HU 15.11-3: what the phone sent unanswered - unseen)
    Send(AA_CH_MEDIA, 0x8099, (const u8*)"\x08\x01", 2);
    Send(AA_CH_SENSOR, 0x8099, (const u8*)"\x08\x01", 2);
    Send(AA_CH_VIDEO, 0x8099, (const u8*)"\x08\x01", 2);
    Send(AA_CH_CONTROL, AA_SHUTDOWN_REQUEST, (const u8*)"\x08\x00", 2);
    Send(AA_CH_CONTROL, AA_PING_REQUEST, (const u8*)"\x08\x09", 2);   // (after the shutdown: not answered)
    s_endWhenEmpty = true;
    s_saidLen = 0, s_said[0] = 0, s_emptyFrames = 0;
    AaRun(&s_s);
    s_endWhenEmpty = false;
    Check(Said(L"канал 1: сообщение 8099") && Said(L"канал 4: сообщение 8099") && Said(L"канал 2: сообщение 8099") &&
          Said(L"канал 3: сообщение 8099"), "a service's message not answered: in the log, its channel and id");
    Check(!Said(L"канал 4: сообщение 8001") && !Said(L"канал 2: сообщение 8001") && !Said(L"канал 4: сообщение 0000") &&
          !Said(L"канал 3: сообщение 8007") && !Said(L"канал 1: сообщение 8002") && !Said(L"канал 7: сообщение 8005"),
          "the answered ones: not logged");
    Check(Said(L"канал 1: сообщение 8099, 2 Б") && Said(L"канал 3: сообщение 8099, 2 Б") &&
          Said(L"канал 2: сообщение 8099, 2 Б") && Said(L"канал 4: сообщение 8099, 2 Б"), "the unanswered one: its body's bytes");
    const Heard_* ha = Got(AA_CH_SYSTEM, AA_MEDIA_ACK);
    Check(ha && PbGet(ha->b, ha->bl, 1, 99) == 0, "sound: a start without its session number - acknowledged with 0");
    Check(s_emptyFrames == 0, "a message not answered: no empty frame sent to the phone");
    Check(s_soundStarts[AA_CH_MEDIA] == 1 && s_soundStarts[AA_CH_SYSTEM] == 1 && !s_soundStarts[AA_CH_SPEECH],
          "sound: each channel's start told to the player");
    Check(s_soundData[AA_CH_MEDIA] == 1 && s_pcmLen[AA_CH_MEDIA] == 4 && !memcmp(s_pcm[AA_CH_MEDIA], "\x09\x09\x09\x09", 4),
          "sound: the media's PCM to the player, its timestamp cut");
    Check(s_soundData[AA_CH_SPEECH] == 1 && s_pcmLen[AA_CH_SPEECH] == 4 && !memcmp(s_pcm[AA_CH_SPEECH], "\x01\x02\x03\x04", 4),
          "sound: a frame without a timestamp - all of it PCM");
    Check(s_soundStops[AA_CH_MEDIA] == 1 && !Said(L"канал 4: сообщение 8002"),
          "sound: the stop (HU 15.11-4: logged unanswered) told to the player");
    const Heard_* h;
    Check(Got(AA_CH_MEDIA, AA_SETUP_RESPONSE) && Got(AA_CH_SYSTEM, AA_SETUP_RESPONSE), "sound: each channel set up");
    h = Got(AA_CH_MEDIA, AA_MEDIA_ACK);
    Check(h && PbGet(h->b, h->bl, 1, 99) == 7, "sound: its frame acknowledged with its own session");
    h = Got(AA_CH_SPEECH, AA_MEDIA_ACK);
    Check(h && PbGet(h->b, h->bl, 1, 99) == 0, "sound: a frame without a timestamp acknowledged too");
    Check(Got(AA_CH_MIC, AA_MIC_RESPONSE) != NULL, "microphone: answered");
    Check(Got(AA_CH_INPUT, AA_BINDING_RESPONSE) != NULL, "keys: the binding answered");
    h = Got(AA_CH_CONTROL, AA_AUDIO_FOCUS_RESPONSE);
    Check(h && PbGet(h->b, h->bl, 1, 99) == 2, "audio focus: a transient one given as transient");
    Check(Got(AA_CH_CONTROL, AA_NAV_FOCUS_RESPONSE) != NULL, "navigation focus: answered");
    Check(Got(AA_CH_VIDEO, AA_VIDEO_FOCUS) != NULL, "video focus asked: given");
    h = Got(AA_CH_VIDEO, AA_VIDEO_FOCUS, 1);
    Check(h && PbGet(h->b, h->bl, 1, 99) == 2 && s_native == 1,
          "AA's exit (the screen asked for the car): native given, the add-on told to go back (HU 17.11: black screen)");
    h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT);
    bool night = false;
    if (h) {
        int at = 0;
        PbField f;
        while (PbNext(h->b, h->bl, &at, &f))
            night = night || (f.field == AA_SENSOR_NIGHT && f.wire == 2 && PbGet(f.data, f.len, 1, 9) == 0);
    }
    Check(Got(AA_CH_SENSOR, AA_SENSOR_START_RESPONSE) && night, "sensor night: started, a night event (day) sent");
    h = Got(AA_CH_SENSOR, AA_SENSOR_EVENT, 1);
    bool driving = false;
    if (h) {
        int at = 0;
        PbField f;
        while (PbNext(h->b, h->bl, &at, &f))
            driving = driving || f.field == AA_SENSOR_DRIVING;
    }
    Check(driving, "sensor driving (its kind the body's last bytes): the driving event");
    Check(Got(AA_CH_SENSOR, AA_SENSOR_START_RESPONSE, 2) == NULL, "a message over a small channel's room: dropped");
    Check(s_videoAus == 2 && s_videoLen == (int)sizeof(ts4) - 8, "video: a frame shorter than its timestamp - none; "
          "a codec's set too big - not put before the next");
    Check(Got(AA_CH_VIDEO, AA_MEDIA_ACK, 2) && !Got(AA_CH_VIDEO, AA_MEDIA_ACK, 3),
          "video: the set and the frame acknowledged, the short one not");
    h = Got(AA_CH_CONTROL, AA_PING_RESPONSE);
    Check(h && h->bl == 2 && h->b[1] == 5, "a plain message after TLS still answered; a channel out of range skipped");
    Check(Got(AA_CH_CONTROL, AA_PING_RESPONSE, 1) == NULL, "shutdown: the session stops, nothing after it answered");
    s_saidLen = 0, s_said[0] = 0;
    s_refuseWrites = true;
    AaSendTouch(&s_s, 10, 10, AA_PRESS);
    bool first = Said(L"не записалось");
    AaSendTouch(&s_s, 10, 10, AA_RELEASE);
    s_refuseWrites = false;
    const wchar_t* w = wcsstr(s_said, L"не записалось");
    Check(first && w && !wcsstr(w + 1, L"не записалось"), "a write the phone refused: in the log at once, once");
    int tries = s_writeTries;
    AaSendTouch(&s_s, 10, 10, AA_PRESS);
    Check(s_writeTries == tries, "after a refused write none more to the link (HU 26.11: the window hung 5 s writing "
          "to a phone that no longer read)");
    AaClose(&s_s);
}

// The watch (HU 24.11: the phone stopped reading, the touches and the sound stood, a black screen until the unit
// was restarted): the rule, then a session with a made-up clock - a second each look at it
static void TestWatchRule()
{
    Check(AaWatch(1000, 1000, 1000, false, 0) == AA_WATCH_OK, "watch: the phone just heard - nothing");
    Check(AaWatch(1000 + AA_PING_MS - 1, 1000, 1000, false, 0) == AA_WATCH_OK, "watch: quiet under the ping's time - nothing");
    Check(AaWatch(1000 + AA_PING_MS, 1000, 1000, false, 0) == AA_WATCH_PING, "watch: quiet for the ping's time - a ping");
    Check(AaWatch(10000, 9000, 0, false, 0) == AA_WATCH_OK, "watch: heard a second ago, no ping for long - nothing");
    Check(AaWatch(1000 + AA_PING_MS + 1000, 1000, 1000 + AA_PING_MS, false, 0) == AA_WATCH_OK,
          "watch: pinged a second ago - waits");
    Check(AaWatch(1000 + 2 * AA_PING_MS, 1000, 1000 + AA_PING_MS, false, 0) == AA_WATCH_PING,
          "watch: still quiet a ping's time after the last - another");
    Check(AaWatch(1000 + AA_QUIET_MS - 1, 1000, 1000 + AA_QUIET_MS - 1, false, 0) == AA_WATCH_OK,
          "watch: just under the quiet's limit - not yet hung");
    Check(AaWatch(1000 + AA_QUIET_MS, 1000, 1000 + AA_QUIET_MS - 1, false, 0) == AA_WATCH_HUNG,
          "watch: nothing from the phone for the quiet's limit - hung");
    Check(AaWatch(1000, 1000, 1000, true, 1000) == AA_WATCH_OK, "watch: a write just failed - the cable may be out: "
          "the read is given its time to tell (HU 26.11: \"not answering\" when the car was switched off)");
    Check(AaWatch(1000 + AA_WRITE_GRACE_MS - 1, 1000 + AA_WRITE_GRACE_MS - 1, 1000, true, 1000) == AA_WATCH_OK,
          "watch: writes failing, just under their limit - not yet hung");
    Check(AaWatch(1000 + AA_WRITE_GRACE_MS, 1000 + AA_WRITE_GRACE_MS, 1000, true, 1000) == AA_WATCH_HUNG,
          "watch: writes failing for their limit, the phone still on USB - hung, though it is heard");
    Check(AaWatch(1000, 1000, 1000, true, 2000) == AA_WATCH_OK,
          "watch: the write failed after the look's time was taken (a later tick) - not a wrapped clock, not hung");
    Check(AaWatch(1000 + AA_WRITE_GRACE_MS, 1000, 1000, false, 1000) != AA_WATCH_HUNG,
          "watch: no write failed - its time means nothing");
    Check(AaWatch(5, 0xFFFFFFFFul - 1000, 0xFFFFFFFFul - 1000, false, 0) == AA_WATCH_OK,
          "watch: the tick count wrapped - still a second of quiet");
}

static unsigned long s_now;
static unsigned long Clock()
{
    return s_now += 1000;
}

static void Watched(bool answers, bool refuse, int goneAfter = 0)
{
    Phone(0);
    Open();
    AaConnect(&s_s, "seed", 4);
    s_s.tick = Clock;
    s_now = 0;
    s_answerPings = answers;
    s_refuseWrites = refuse;   // (the phone stopped reading: the unit's first answer fails)
    s_goneAfter = goneAfter;
    s_stays = true;
    s_unitPings = s_emptyReads = 0;   // (the made-up phone is gone after 50 empty reads: 50 s here)
    s_saidLen = 0, s_said[0] = 0;
    AaRun(&s_s);
    s_refuseWrites = s_stays = false;
    s_goneAfter = 0;
    s_answerPings = true;
}

static void TestWatch()
{
    Watched(false, false);
    Check(s_unitPings >= 3 && s_s.hung && Said(L"не отвечает") && !Said(L"телефон отключён"),
          "watch: a phone that hung - pinged, then the session closed as hung (not waited out), said so");
    Check(s_emptyReads == AA_QUIET_MS / 1000, "watch: it looks each second with nothing (AOA1: gives 0 a second)");
    unsigned long quiet = s_now;
    AaClose(&s_s);
    Watched(true, false);
    Check(s_unitPings >= 3 && !s_s.hung && Said(L"телефон отключён"),
          "watch: a quiet phone that answers the pings - not hung (the session ends only with the cable)");
    AaClose(&s_s);
    Watched(false, true);
    Check(s_s.hung && Said(L"запись не идёт") && s_now < quiet,
          "watch: the writes to the phone fail - hung at the first failed one, sooner than the quiet's limit");
    AaClose(&s_s);
    Watched(false, true, 2);
    Check(!s_s.hung && Said(L"телефон отключён") && !Said(L"не отвечает"),
          "watch: a write fails as the cable is pulled - said as gone, not as a phone that hung (HU 26.11)");
    AaClose(&s_s);
}

int main()
{
    s_cert = ReadFile("..\\tools\\hu_cert.pem", &s_certLen);
    s_key = ReadFile("..\\tools\\hu_key.pem", &s_keyLen);
    if (!s_cert || !s_key) {
        printf("test_aasession: no ..\\tools\\hu_cert.pem / hu_key.pem (tools\\get_cert.py) - skipped\n");
        return 0;
    }
    TestWhole();
    TestWholeTcp();
    TestRefused();
    TestBigFrame();
    TestSoundAck();
    TestRest();
    TestTlsRefused();
    TestLateVersion();
    TestConfigEdge();
    TestSensors();
    TestServices();
    TestGoodbye();
    TestWatchRule();
    TestWatch();
    printf("test_aasession: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
