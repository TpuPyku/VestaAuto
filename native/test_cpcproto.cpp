// The Carlinkit adapter's frames (cpcproto.h) on the PC: the bytes tools/cpc_probe.py sent and read with the adapter
// (2026-12-14), and an untrusted adapter's broken stream.
#include <stdio.h>
#include <string.h>
#include "cpcproto.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static int Hex(const char* hex, u8* out)   // "0a 0B" -> bytes (spaces ignored): their count
{
    int n = 0;
    for (const char* p = hex; *p; p++) {
        if (*p == ' ')
            continue;
        unsigned v;
        sscanf(p, "%2x", &v);
        out[n++] = (u8)v;
        p++;
    }
    return n;
}

static bool Is(const u8* p, int n, const char* hex)
{
    u8 want[512];
    int k = Hex(hex, want);
    return k == n && !memcmp(p, want, n);
}

static void TestWrite()
{
    u8 b[600];
    Check(Is(b, CpcFrame(b, sizeof(b), CPC_HEARTBEAT, NULL, 0), "aa55aa55 00000000 aa000000 55ffffff"),
          "write: the heartbeat - a header alone");
    Check(Is(b, CpcInt(b, sizeof(b), CPC_COMMAND, 1000), "aa55aa55 04000000 08000000 f7ffffff e8030000"),
          "write: a command - its word little-endian");
    Check(CpcFrame(b, 15, CPC_HEARTBEAT, NULL, 0) == 0 && CpcInt(b, 19, CPC_COMMAND, 7) == 0, "write: no room - 0");
    Check(Is(b, CpcSendFile(b, sizeof(b), "/tmp/a", "\x05\x00\x00\x00", 4),
             "aa55aa55 13000000 99000000 66ffffff 07000000 2f746d702f6100 04000000 05000000"),
          "write: a file - its name with the 0, then its content, each after its length");
    Check(CpcSendFile(b, 30, "/tmp/a", "x", 1) == 0, "write: a file without room - 0");
}

static int InitAll(bool aa, u8 frames[][300], int* lens)
{
    int k = 0;
    while (k < 20 && (lens[k] = CpcInitFrame(k, frames[k], 300, aa, 1765700000)) > 0)
        k++;
    return k;
}

static void TestInit()
{
    static u8 f[20][300];
    int len[20];
    int n = InitAll(true, f, len);
    Check(n == 11, "init: the probe's 11 frames");
    Check(Is(f[0], len[0], "aa55aa55 1c000000 99000000 66ffffff 10000000 2f746d702f73637265656e5f64706900 04000000 a0000000"),
          "init: first the screen's dpi 160");
    Check(Is(f[1], len[1], "aa55aa55 1c000000 01000000 feffffff 20030000 e0010000 1e000000 05000000 00c00000 02000000 02000000"),
          "init: Open 800x480, 30 fps, format 5, packets up to 49152, iBox 2, mode 2");
    const char* json = (const char*)f[6] + CPC_HEADER;
    Check(f[6][8] == CPC_BOX_SETTINGS && !strncmp(json, "{\"mediaDelay\":300,\"syncTime\":1765700000,"
                                                        "\"androidAutoSizeW\":800,\"androidAutoSizeH\":480}", len[6] - CPC_HEADER),
          "init: BoxSettings - the delay, the time, Android Auto's size");
    Check(len[6] - CPC_HEADER == (int)strlen("{\"mediaDelay\":300,\"syncTime\":1765700000,\"androidAutoSizeW\":800,\"androidAutoSizeH\":480}"),
          "init: BoxSettings' length is its text's");
    Check(Is(f[7], len[7], "aa55aa55 04000000 08000000 f7ffffff e8030000") &&
          Is(f[8], len[8], "aa55aa55 04000000 08000000 f7ffffff 19000000") &&
          Is(f[9], len[9], "aa55aa55 04000000 08000000 f7ffffff 07000000"),
          "init: the commands Wi-Fi on (1000), 5 GHz (25), the adapter's microphone (7)");
    Check(f[10][8] == CPC_SEND_FILE && !memcmp(f[10] + 20, "/etc/android_work_mode", 23) && f[10][len[10] - 4] == 1,
          "init: last the work mode - 1 for Android Auto");
    Check(f[5][8] == CPC_SEND_FILE && !memcmp(f[5] + 20, "/tmp/box_name", 14) && !memcmp(f[5] + len[5] - 9, "VestaHome", 9),
          "init: the adapter's name for the phone - VestaHome");
    bool files = !memcmp(f[2] + 20, "/tmp/night_mode", 16) && !memcmp(f[3] + 20, "/tmp/hand_drive_mode", 21) &&
                 !memcmp(f[4] + 20, "/tmp/charge_mode", 17);
    Check(files && f[2][len[2] - 4] == 0 && f[3][len[3] - 4] == 0 && f[4][len[4] - 4] == 0,
          "init: night, the left-hand drive, charging - all 0");
    static u8 c[20][300];
    InitAll(false, c, len);
    Check(c[10][len[10] - 4] == 0, "init: CarPlay - the work mode 0");
    Check(CpcInitFrame(1, f[0], 20, true, 0) == 0 && CpcInitFrame(-1, f[0], 300, true, 0) == 0, "init: no room or no such frame - 0");
}

// A reader of a small room, fed the bytes in pieces of `step`
struct Feed {
    u8        room[200];
    CpcReader r;
    CpcMsg    m[10];
    u8        copy[10][64];
    int       got;
};

static void FeedAll(Feed* f, const u8* d, int n, int step)
{
    for (int at = 0; at < n;) {
        int room;
        u8* p = CpcSpace(&f->r, &room);
        int k = n - at < step ? n - at : step;
        k = k < room ? k : room;
        memcpy(p, d + at, k);
        CpcGot(&f->r, k);
        at += k;
        while (f->got < 10 && CpcTake(&f->r, &f->m[f->got])) {
            memcpy(f->copy[f->got], f->m[f->got].p, f->m[f->got].len < 64 ? f->m[f->got].len : 64);
            f->got++;
        }
    }
}

static CpcMsg Kept(const Feed& f, int i)   // a message taken, its payload's copy (the room moves on)
{
    CpcMsg m = { f.m[i].type, f.copy[i], f.m[i].len };
    return m;
}

static void Start(Feed* f, int cap)
{
    memset(f, 0, sizeof(*f));
    CpcReaderInit(&f->r, f->room, cap);
}

static void TestRead()
{
    u8 s[600];
    int n = CpcInt(s, sizeof(s), CPC_PLUGGED, CPC_PHONE_AA);
    n += CpcFrame(s + n, sizeof(s) - n, CPC_HEARTBEAT, NULL, 0);
    n += CpcFrame(s + n, sizeof(s) - n, CPC_VERSION, "2026.07.31", 10);
    static Feed f;
    for (int step = 1; step <= 64; step *= 4) {
        Start(&f, sizeof(f.room));
        FeedAll(&f, s, n, step);
        Check(f.got == 3, "read: three messages, whatever the pieces");
        int v = 0;
        Check(f.m[0].type == CPC_PLUGGED && CpcWord(Kept(f, 0), &v) && v == CPC_PHONE_AA, "read: Plugged - Android Auto");
        Check(f.m[1].type == CPC_HEARTBEAT && f.m[1].len == 0, "read: the heartbeat, empty");
        Check(f.m[2].type == CPC_VERSION && f.m[2].len == 10 && !memcmp(f.copy[2], "2026.07.31", 10), "read: the version's text");
        Check(f.r.resyncs == 0 && f.r.dropped == 0, "read: a good stream - nothing skipped");
    }
    int v;
    Check(!CpcWord(Kept(f, 1), &v), "read: no word in an empty payload");
}

static void TestBroken()
{
    u8 s[600];
    int n = Hex("01 02 03", s);   // junk before
    n += CpcInt(s + n, sizeof(s) - n, CPC_PHASE, 7);
    int bad = n;
    n += CpcInt(s + n, sizeof(s) - n, CPC_COMMAND, 12);
    s[bad + 12] ^= 1;   // its check word wrong
    n += CpcInt(s + n, sizeof(s) - n, CPC_COMMAND, 13);
    static Feed f;
    Start(&f, sizeof(f.room));
    FeedAll(&f, s, n, 7);
    int v1 = 0, v2 = 0;
    Check(f.got == 2 && CpcWord(Kept(f, 0), &v1) && v1 == 7 && CpcWord(Kept(f, 1), &v2) && v2 == 13,
          "broken: junk and a wrong check word skipped - the good messages read");
    Check(f.r.resyncs == 2, "broken: each bad place counted once");
    n = CpcFrame(s, sizeof(s), CPC_VIDEO, NULL, 0);
    s[4] = 0x01, s[5] = 0x00, s[6] = 0x40;   // 0x400001: over 4 MB
    n += CpcInt(s + n, sizeof(s) - n, CPC_PHASE, 8);
    Start(&f, sizeof(f.room));
    FeedAll(&f, s, n, 64);
    Check(f.got == 1 && f.m[0].type == CPC_PHASE && f.r.resyncs == 1, "broken: a length over 4 MB is no header");
    static u8 big[1000];
    int b = CpcFrame(big, sizeof(big), CPC_VIDEO, big + 500, 300);   // (longer than the room of 200)
    b += CpcInt(big + b, sizeof(big) - b, CPC_PHASE, 9);
    Start(&f, sizeof(f.room));
    FeedAll(&f, big, b, 50);
    Check(f.got == 1 && f.m[0].type == CPC_PHASE && f.r.dropped == 1 && f.r.resyncs == 0,
          "broken: a message longer than the room dropped whole, the next one read");
    Start(&f, 200);
    FeedAll(&f, (const u8*)"\xAA\x55\xAA", 3, 3);
    Check(f.got == 0 && f.r.n - f.r.pos == 3, "broken: a magic's beginning kept for the bytes after it");
    FeedAll(&f, s + 16, 16, 16);   // (the Phase frame)
    Check(f.got == 0 && f.r.resyncs == 1, "broken: ... and skipped when the bytes after them make no header");
    n = Hex("01", s);   // (one byte of junk: the magic right after it)
    n += CpcInt(s + n, sizeof(s) - n, CPC_PHASE, 10);
    Start(&f, 200);
    FeedAll(&f, s, n, n);
    Check(f.got == 1 && f.r.resyncs == 1, "broken: a magic right after the bad byte found");
    n = CpcFrame(s, sizeof(s), CPC_VIDEO, big, 200 - CPC_HEADER);   // (just fills the room)
    Start(&f, 200);
    FeedAll(&f, s, n, n);
    Check(f.got == 1 && f.r.dropped == 0, "broken: a message just the room's size read");
    n = CpcFrame(s, sizeof(s), CPC_VIDEO, NULL, 0);
    s[4] = 0, s[5] = 0, s[6] = 0x40;   // (4 MB exactly: a header still - dropped, too long for the room)
    Start(&f, 200);
    FeedAll(&f, s, n, n);
    Check(f.r.dropped == 1 && f.r.resyncs == 0, "broken: a length of 4 MB is still a header");
    Start(&f, 200);
    memset(s, 0x11, 100);
    FeedAll(&f, s, 100, 100);
    Check(f.r.n - f.r.pos <= 3, "broken: junk without a magic - not kept");
}

static void TestPayloads()
{
    u8 p[100];
    int n = Hex("20030000 e0010000 00000000 00000000 00000000 00000001 6742c01f 00000001 68", p);
    CpcMsg m = { CPC_VIDEO, p, n };
    CpcMedia v;
    int prof = 0, lev = 0;
    Check(CpcMediaOf(m, &v) && v.f[CPC_V_WIDTH] == 800 && v.f[CPC_V_HEIGHT] == 480 && v.data == p + 20 && v.len == n - 20,
          "video: the size, the H.264 after the 20 bytes");
    Check(CpcSpsProfile(v.data, v.len, &prof, &lev) && prof == 66 && lev == 31, "video: SPS - Baseline (66), level 3.1");
    Check(!CpcSpsProfile(v.data + 9, v.len - 9, &prof, &lev), "video: no SPS");
    Check(!CpcSpsProfile(v.data, 6, &prof, &lev), "video: an SPS cut before its level - none");
    u8 aud[40];
    int an = Hex("00000001 00ff 00000001 0910 00000001 06010203040506 00000001 6764001f 00000001 68", aud);
    Check(CpcSpsProfile(aud, an, &prof, &lev) && prof == 100 && lev == 31, "video: the SPS after a type 0, a delimiter, an SEI - High (100)");
    m.len = 20;
    Check(CpcMediaOf(m, &v) && v.len == 0, "video: nothing after its header - no H.264");
    m.len = 19;
    Check(!CpcMediaOf(m, &v), "video: shorter than its header - none");
    n = Hex("04000000 0000803f 01000000 0102030405", p);
    CpcMsg a = { CPC_AUDIO, p, n };
    CpcMedia s;
    Check(CpcMediaOf(a, &s) && s.f[CPC_A_DECODE] == 4 && s.f[CPC_A_TYPE] == 1 && s.len == 5 && s.data == p + 12,
          "audio: decodeType 4, audioType, the PCM after the 12 bytes");
    a.len = 11;
    Check(!CpcMediaOf(a, &s), "audio: shorter than its header - none");
    CpcMsg c = { CPC_COMMAND, p, 4 };
    Check(!CpcMediaOf(c, &s), "media: a command is neither");
}

static void TestSafeText()
{
    char t[200];
    const char* box = "{\"uuid\":\"abc\",\"MFD\":\"2026\",\"btName\":\"Ivan's iPhone\",\"boxType\":\"YA\",\"WiFiChannel\":36,"
                      "\"DevList\":[{\"id\":\"AA:BB\",\"name\":\"Pixel\"}],\"wifiPass\":\"12345678\"}";
    CpcSafeText((const u8*)box, (int)strlen(box), t, sizeof(t));
    Check(!strcmp(t, "{\"uuid\":\"*\",\"MFD\":\"2026\",\"btName\":\"*\",\"boxType\":\"YA\",\"WiFiChannel\":36,"
                     "\"DevList\":[{\"id\":\"AA:BB\",\"name\":\"*\"}],\"wifiPass\":\"*\"}"),
          "text: names, ids, passwords hidden; the rest as it is");
    CpcSafeText((const u8*)"2026.07.31 ~\x7f\x01\n", 15, t, sizeof(t));
    Check(!strcmp(t, "2026.07.31 ~..."), "text: not printable - dots (a space and ~ are)");
    CpcSafeText((const u8*)"0123456789", 10, t, 5);
    Check(!strcmp(t, "0123"), "text: cut to its room");
    CpcSafeText((const u8*)"{\"macAddr\":\"", 12, t, sizeof(t));
    Check(!strcmp(t, "{\"macAddr\":\""), "text: a value cut off - nothing of it");
    const char* esc = "{\"name\":\"a\\\"b\",\"x\":\"y\"}";
    CpcSafeText((const u8*)esc, (int)strlen(esc), t, sizeof(t));
    Check(!strcmp(t, "{\"name\":\"*\",\"x\":\"y\"}"), "text: an escaped quote inside a hidden value");
}

int main()
{
    TestWrite();
    TestInit();
    TestRead();
    TestBroken();
    TestPayloads();
    TestSafeText();
    printf("test_cpcproto: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
