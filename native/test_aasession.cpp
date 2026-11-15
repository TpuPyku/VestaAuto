// Android Auto's session (aasession.h) on the PC against a made-up phone in the same process: its TLS a BearSSL
// server with the unit's own certificate (..\tools\hu_cert.pem / hu_key.pem, tools/get_cert.py - without them the
// test says so and passes), its part the bench's phone (2026-11-13): the services asked for, a channel opened, the
// video set up, started, a frame in two parts with a ping between them, a sensor started.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "aasession.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static void Quiet(const wchar_t*, ...) {}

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
static bool s_tlsUp, s_gone;
static int s_versionAsks, s_ackSession, s_acks, s_touches, s_touchX, s_touchY, s_pings, s_sensorEvents;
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

static void Heard(int ch, int flags, const u8* m, int len)   // a decrypted message of the unit's, answered
{
    int id = m[0] << 8 | m[1];
    const u8* body = m + 2;
    int bl = len - 2;
    if (ch == AA_CH_CONTROL && id == AA_DISCOVERY_RESPONSE) {
        s_discovered = bl > 20 && memchr(body, 'V', bl);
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
        s_gone = true;   // (the script's end: the cable out)
    } else if (ch == AA_CH_INPUT && id == AA_INPUT_EVENT) {
        s_touches++;
        int at = 0;
        PbField f;
        while (PbNext(body, bl, &at, &f))
            if (f.field == 3 && f.wire == 2) {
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
    if (!(f.flags & AA_ENCRYPTED)) {
        if (id == AA_VERSION_REQUEST) {
            s_versionAsks++;
            u8 v[6] = { 0, 1, 0, 7, (u8)(s_status >> 8), (u8)s_status };
            Plain(AA_VERSION_RESPONSE, v, 6);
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

static bool PhoneWrite(void*, const u8* buf, int len)
{
    if (s_gone)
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
    return s_gone || ++s_emptyReads > 50 ? -1 : 0;
}

static void OnVideo(void*, const u8* au, int len)
{
    s_videoAus++;
    if (len <= (int)sizeof(s_video)) {
        memcpy(s_video, au, len);
        s_videoLen = len;
    }
}

// ---- the tests

static AaSession s_s;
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
    Check(AaConnect(&s_s, "seed", 4), "connect: the version agreed, TLS done");
    Check(s_versionAsks == 1 && s_tlsUp, "connect: one version request, then auth complete");
    AaRun(&s_s);
    Check(s_discovered, "the services offered (the discovery answered)");
    Check(s_opened && s_openControl, "a channel opened: answered as a control-kind message");
    Check(s_setUp && s_focused, "video: set up, focus given");
    Check(s_videoAus == 1, "video: one access unit given out");
    int frame = s_frameLen;
    Check(s_videoLen == (int)sizeof(kSps) + frame && !memcmp(s_video, kSps, sizeof(kSps)) && s_video[sizeof(kSps) + 3] == 1,
          "video: the codec's set before the frame, its timestamp cut, the two parts joined");
    Check(s_acks == 2 && s_ackSession == 5, "video: the codec's set and the frame acknowledged with the session's number");
    Check(s_pings == 1 && s_pingBackLen == 2 && s_pingBack[1] == 0x2A, "a ping between a frame's parts answered");
    Check(s_sensorOk && s_sensorEvents == 1, "sensor: started, its event sent");
    s_gone = false;   // (the cable back for the touch)
    AaSendTouch(&s_s, 400, 240, AA_PRESS);
    Check(s_touches == 1 && s_touchX == 400 && s_touchY == 240, "a touch reaches the phone where it was");
    AaClose(&s_s);
}

static void TestRefused()
{
    Phone(0xFFFF);
    Check(Open() && !AaConnect(&s_s, "seed", 4) && !s_tlsUp, "the phone refuses the version - no TLS");
    AaClose(&s_s);
    Phone(0);
    s_gone = true;
    AaLink link = { NULL, PhoneRead, PhoneWrite };
    Check(AaOpen(&s_s, link, OnVideo, NULL, Quiet, s_cert, s_certLen, s_key, s_keyLen), "open again");
    Check(!AaConnect(&s_s, "seed", 4), "the phone gone before its answer - false");
    AaClose(&s_s);
    Check(!AaOpen(&s_s, link, OnVideo, NULL, Quiet, "junk", 4, s_key, s_keyLen), "open: no certificate - false");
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

int main()
{
    s_cert = ReadFile("..\\tools\\hu_cert.pem", &s_certLen);
    s_key = ReadFile("..\\tools\\hu_key.pem", &s_keyLen);
    if (!s_cert || !s_key) {
        printf("test_aasession: no ..\\tools\\hu_cert.pem / hu_key.pem (tools\\get_cert.py) - skipped\n");
        return 0;
    }
    TestWhole();
    TestRefused();
    TestBigFrame();
    printf("test_aasession: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
