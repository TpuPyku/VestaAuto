// Wireless Android Auto's start over Bluetooth (aawl.h) on the PC: the frames and messages as the open dongles send
// them (WirelessAndroidAutoDongle, aa-proxy-rs: 2 bytes length, 2 bytes id, protobuf), the SDP record's bytes, the
// access point's settings out of VestaHome.ini.
#include <stdio.h>
#include <string.h>
#include "aawl.h"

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

static bool Is(const AaBuf& b, const char* hex)
{
    return !b.bad && Is(b.p, b.n, hex);
}

static AawlNet Net()
{
    AawlNet n;
    memset(&n, 0, sizeof(n));
    strcpy(n.ip, "192.168.1.1");
    n.port = AAWL_PORT;
    strcpy(n.ssid, "VestaHome");
    strcpy(n.key, "12345678");
    strcpy(n.bssid, "00:11:22:aa:bb:cc");
    return n;
}

static void TestMessages()
{
    u8 room[256];
    AaBuf b;
    AaInit(&b, room, sizeof(room));
    AawlStartRequest(&b, Net());
    Check(Is(b, "0010 0001 0a0b 3139322e3136382e312e31 10a829"), "the start: where the phone connects (ip, port 5288)");
    AaInit(&b, room, sizeof(room));
    AawlInfoResponse(&b, Net());
    Check(Is(b, "002c 0003 0a09 5665737461486f6d65 1208 3132333435363738 1a11 30303a31313a32323a61613a62623a6363 "
                "2008 2801"),
          "the network: ssid, key, bssid, WPA2 personal (8), dynamic (1)");
    AaInit(&b, room, 10);
    AawlInfoResponse(&b, Net());
    Check(b.bad, "no room: bad, nothing more written");
}

static void TestFrames()
{
    AawlIn in;
    memset(&in, 0, sizeof(in));
    u8 d[64], body[AAWL_ROOM];
    int id = 0, len = 0, n = Hex("0000 0002 0003 0008 0a01", d);   // an empty info request, then a ping in two parts
    Check(AawlPut(&in, d, 6), "the bytes kept");
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_INFO_REQUEST && len == 0, "a frame without a body");
    Check(!AawlTake(&in, &id, body, &len), "half a header: not yet");
    Check(AawlPut(&in, d + 6, n - 6), "the rest kept");
    Check(!AawlTake(&in, &id, body, &len), "the body short: not yet");
    u8 last = 0;
    AawlPut(&in, &last, 1);
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_PING_REQUEST && len == 3 && Is(body, len, "0a01 00"),
          "the body whole: the frame");
}

static void TestFramesWhole()
{
    AawlIn in;
    memset(&in, 0, sizeof(in));
    u8 d[64], body[AAWL_ROOM];
    int id = 0, len = 0, n = Hex("0003 0008 0a0105 0000 0006", d);   // two frames at once
    AawlPut(&in, d, n);
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_PING_REQUEST && Is(body, len, "0a0105"), "the first");
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_CONNECT_STATUS && len == 0, "the second right after it");
    Check(!AawlTake(&in, &id, body, &len) && in.n == 0, "then none, nothing left");
}

static void TestFramesTooBig()
{
    AawlIn in;
    memset(&in, 0, sizeof(in));
    u8 d[AAWL_ROOM + 8], body[AAWL_ROOM];
    int id = 0, len = 0;
    memset(d, 0, sizeof(d));
    d[0] = 0x04;   // a body of 0x400 bytes: never fits with its header
    Check(AawlPut(&in, d, 8) && !AawlTake(&in, &id, body, &len) && in.n == 0, "a frame over the room: all dropped");
    Check(!AawlPut(&in, d, sizeof(d)) && in.n == 0, "more than the room at once: refused, all dropped");
    Check(AawlPut(&in, d, AAWL_ROOM) && in.n == AAWL_ROOM, "the room's worth taken");
}

static void TestLong()   // a body over 255 bytes (its length's high byte), a frame after another in one buffer
{
    static u8 room[700], ping[300], body[AAWL_ROOM];
    for (int i = 0; i < 300; i++)
        ping[i] = (u8)i;
    AaBuf b;
    AawlNote note;
    AaInit(&b, room, sizeof(room));
    AawlStartRequest(&b, Net());
    AawlAnswer(Net(), AAWL_PING_REQUEST, ping, 300, &b, &note);
    Check(b.n == 20 + 304 && room[20] == 0x01 && room[21] == 0x2C && room[23] == AAWL_PING_RESPONSE &&
              !memcmp(room + 24, ping, 300),
          "the second frame's header: its own length (300), after the first");
    AawlIn in;
    memset(&in, 0, sizeof(in));
    int id = 0, len = 0;
    AawlPut(&in, room, b.n);
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_START_REQUEST && len == 16, "taken back: the first");
    Check(AawlTake(&in, &id, body, &len) && id == AAWL_PING_RESPONSE && len == 300 && !memcmp(body, ping, 300),
          "then the long one whole");
}

static void TestRoomEdges()
{
    static u8 d[AAWL_ROOM], body[AAWL_ROOM];
    AawlIn in;
    memset(&in, 0, sizeof(in));
    memset(d, 0, sizeof(d));
    d[0] = (AAWL_ROOM - 4) >> 8;   // a body of exactly the room less its header
    d[1] = (AAWL_ROOM - 4) & 255;
    d[3] = 9;
    int id = 0, len = 0;
    Check(AawlPut(&in, d, AAWL_ROOM) && AawlTake(&in, &id, body, &len) && id == 9 && len == AAWL_ROOM - 4,
          "a frame of the whole room: taken");
    AawlPut(&in, d, 1000);
    Check(!AawlPut(&in, d, 30) && in.n == 0, "more than is left: refused, all dropped");
}

static void TestAnswers()
{
    u8 room[256];
    AaBuf b;
    AawlNote note;
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_INFO_REQUEST, NULL, 0, &b, &note);
    Check(b.n == 48 && room[3] == AAWL_INFO_RESPONSE && note.id == AAWL_INFO_REQUEST && note.status == -1,
          "the info request: the network told");
    u8 ping[3] = { 0x08, 0x96, 0x01 };
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_PING_REQUEST, ping, 3, &b, &note);
    Check(Is(b, "0003 0009 089601") && note.id == AAWL_PING_REQUEST, "a ping: its body back");
    u8 start[16];
    int k = Hex("0a0b 3139322e3136382e312e37 1801", start);   // ip 192.168.1.7, status 1
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_START_RESPONSE, start, k, &b, &note);
    Check(b.n == 0 && note.status == 1 && !strcmp(note.ip, "192.168.1.7"), "the start's response: its ip and status");
    u8 joined[2] = { 0x08, 0x00 };
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_CONNECT_STATUS, joined, 2, &b, &note);
    Check(b.n == 0 && note.id == AAWL_CONNECT_STATUS && note.status == 0 && !note.ip[0], "joined: status 0");
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_CONNECT_STATUS, NULL, 0, &b, &note);
    Check(note.status == -1, "a status without its field: none");
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), AAWL_START_RESPONSE, start, 13, &b, &note);
    Check(note.status == -1 && !strcmp(note.ip, "192.168.1.7"), "the start's response without its status: none");
    AaInit(&b, room, sizeof(room));
    AawlAnswer(Net(), 77, joined, 2, &b, &note);
    Check(b.n == 0 && note.id == 77 && note.status == -1, "an unknown one: no answer");
}

static void TestSdp()
{
    AawlAttr a[AAWL_ATTRS];
    AawlSdp(8, a);
    Check(a[0].id == 0x0001 && Is(a[0].v, a[0].len, "3511 1c 4de17a0052cb11e6bdf40800200c9a66"),
          "the service class: Android Auto's 128-bit UUID");
    Check(a[1].id == 0x0004 && Is(a[1].v, a[1].len, "350c 3503 190100 3505 190003 08 08"),
          "the protocols: L2CAP, RFCOMM on its channel");
    Check(a[2].id == 0x0005 && Is(a[2].v, a[2].len, "3503 191002"), "the public browse group");
    Check(a[3].id == 0x0100 && a[3].len == 23 && a[3].v[0] == 0x25 && a[3].v[1] == 21 &&
              !memcmp(a[3].v + 2, "Android Auto Wireless", 21),
          "its name");
    AawlSdp(30, a);
    Check(a[1].v[a[1].len - 1] == 30, "another channel");
}

static void TestMac()
{
    u8 mac[6] = { 0x00, 0x1a, 0x2B, 0xc4, 0xFF, 0x09 };
    char t[18];
    AawlMacText(mac, t);
    Check(!strcmp(t, "00:1a:2b:c4:ff:09"), "the access point's BSSID: lower-case, colons");
}

static void TestApConf()
{
    char ssid[33] = "x", key[65] = "x";
    Check(AawlApConf("a=1\r\nwifi.ap.ssid=Vesta Car\r\nwifi.ap.pass=87654321\r\nwifi.ap.auto=0\r\n", ssid, key) &&
              !strcmp(ssid, "Vesta Car") && !strcmp(key, "87654321"),
          "VestaHome.ini's access point read (a space in the name kept)");
    Check(AawlApConf("wifi.ap.pass=87654321", ssid, key) && !strcmp(ssid, "VestaHome") && !strcmp(key, "87654321"),
          "no name: VestaHome's own (\"VestaHome\"); the last line without its end");
    Check(!AawlApConf("wifi.ap.ssid=Car\nwifi.ap.pass=1234567\n", ssid, key),
          "a password under 8: none (VestaHome takes none such either)");
    Check(!AawlApConf("", ssid, key), "nothing: none");
    Check(AawlApConf("wifi.ap.ssid=\nwifi.ap.pass=87654321\n", ssid, key) && !strcmp(ssid, "VestaHome"),
          "an empty name: VestaHome's own");
    Check(AawlApConf("wifi.ap.ssid=Q\nwifi.ap.pass=87654321\n", ssid, key) && !strcmp(ssid, "Q"),
          "a name of one letter kept");
    char longer[200];
    strcpy(longer, "wifi.ap.ssid=0123456789012345678901234567890123456789\nwifi.ap.pass=");
    for (int i = 0; i < 70; i++)
        strcat(longer, "k");
    Check(AawlApConf(longer, ssid, key) && strlen(ssid) == 32 && strlen(key) == 64, "too long: cut to 32 / 64");
}

static void TestWanted()
{
    AawlState s = { true, false, true, false, false, ~0ul };
    Check(AawlWanted(s), "the screen open: wanted");
    s.shown = false;
    Check(!AawlWanted(s), "never opened, or away for long: not");
    s.sinceMs = kAawlKeepMs - 1;
    Check(AawlWanted(s), "just away: a minute yet");
    s.sinceMs = kAawlKeepMs;
    Check(!AawlWanted(s), "the minute over: not");
    s.session = true;
    Check(AawlWanted(s), "a session over Wi-Fi with the screen away: wanted");
    s.cable = true;
    Check(!AawlWanted(s), "a session by cable: not");
    s.cable = false;
    s.held = true;
    Check(!AawlWanted(s), "held (OSMapsCE): not");
    s.held = false;
    s.on = false;
    s.shown = true;
    Check(!AawlWanted(s), "the button on the cable: not");
}

static void TestApAnew()
{
    Check(AawlApAnew(true, 0) && !AawlApAnew(false, 0), "the access point anew: a session lost, not without a reason");
    Check(!AawlApAnew(false, 1) && AawlApAnew(false, 2) && !AawlApAnew(false, 3) && AawlApAnew(false, 4),
          "the access point anew: after every second failed join");
}

static void TestChanOver()
{
    AawlChan c = { false, true, false, false, false, 0 };
    Check(!AawlChanOver(c), "no session yet: the channel waits");
    c.overMs = kAawlLostMs;
    Check(!AawlChanOver(c), "no session yet, however long: waits");
    c.ran = true;
    Check(AawlChanOver(c), "the session lost: closed, the phone calls anew");
    c.overMs = kAawlLostMs - 1;
    Check(!AawlChanOver(c), "just lost: a moment for the phone over TCP");
    c.overMs = kAawlLostMs;
    c.bye = true;
    Check(!AawlChanOver(c), "the phone's own goodbye: not called back");
    c.kick = true;
    Check(AawlChanOver(c), "the button pressed: closed");
    c.session = true;
    Check(!AawlChanOver(c), "a session runs: kept, the button or not");
    c.kick = false;
    c.wanted = false;
    Check(!AawlChanOver(c), "a session runs: kept");
    c.session = false;
    Check(AawlChanOver(c), "not wanted any more: closed");
}

int main()
{
    TestChanOver();
    TestApAnew();
    TestMessages();
    TestFrames();
    TestFramesWhole();
    TestFramesTooBig();
    TestLong();
    TestRoomEdges();
    TestAnswers();
    TestSdp();
    TestMac();
    TestApConf();
    TestWanted();
    printf("test_aawl: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
