// The Android Auto protocol's bytes (aaproto.h) on the PC: the same bytes as the bench's Python tests
// (tools/test/test_aap.py, test_pb.py), worked out from aasdk's .proto files and proved with a phone.
#include <stdio.h>
#include <string.h>
#include "aaproto.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static bool Is(const AaBuf& b, const char* hex)   // the buffer's bytes as hex (spaces ignored)
{
    u8 want[512];
    int n = 0;
    for (const char* p = hex; *p; p++) {
        if (*p == ' ')
            continue;
        unsigned v;
        sscanf(p, "%2x", &v);
        want[n++] = (u8)v;
        p++;
    }
    return !b.bad && b.n == n && !memcmp(b.p, want, n);
}

static bool Has(const AaBuf& b, const u8* part, int len)
{
    for (int i = 0; i + len <= b.n; i++)
        if (!memcmp(b.p + i, part, len))
            return true;
    return false;
}

static u8    s_room[1024];
static AaBuf s_b;
static AaBuf* Fresh()
{
    AaInit(&s_b, s_room, sizeof(s_room));
    return &s_b;
}

static void TestPb()
{
    PbVarint(Fresh(), 0);
    Check(Is(s_b, "00"), "varint 0");
    PbVarint(Fresh(), 127);
    Check(Is(s_b, "7f"), "varint 127");
    PbVarint(Fresh(), 128);
    Check(Is(s_b, "8001"), "varint 128");
    PbVarint(Fresh(), 800);
    Check(Is(s_b, "a006"), "varint 800");
    PbVarint(Fresh(), (unsigned __int64)(__int64)-1);
    Check(Is(s_b, "ffffffffffffffffff01"), "varint -1: ten bytes");
    PbUint(Fresh(), 1, 3);
    Check(Is(s_b, "0803"), "uint");
    PbBool(Fresh(), 6, true);
    Check(Is(s_b, "3001"), "bool");
    PbString(Fresh(), 2, "Ab");
    Check(Is(s_b, "12024162"), "string");
    int m = PbBegin(Fresh(), 4);
    PbUint(&s_b, 1, 1);
    PbEnd(&s_b, m);
    Check(Is(s_b, "22020801"), "a sub-message");
    m = PbBegin(Fresh(), 1);
    for (int i = 0; i < 100; i++)
        PbUint(&s_b, 2, 1);
    PbEnd(&s_b, m);
    Check(!s_b.bad && s_b.n == 203 && s_b.p[0] == 0x0a && s_b.p[1] == 0xc8 && s_b.p[2] == 0x01 && s_b.p[3] == 0x10,
          "a sub-message longer than 127: its length in two bytes, the body moved after it");
}

static void TestRead()
{
    static const u8 d[] = { 0x08, 0x96, 0x01, 0x12, 0x02, 'A', 'b', 0x22, 0x00 };
    PbField f;
    int at = 0;
    Check(PbNext(d, sizeof(d), &at, &f) && f.field == 1 && f.wire == 0 && f.v == 150, "read: a varint");
    Check(PbNext(d, sizeof(d), &at, &f) && f.field == 2 && f.len == 2 && !memcmp(f.data, "Ab", 2), "read: bytes");
    Check(PbNext(d, sizeof(d), &at, &f) && f.field == 4 && f.len == 0, "read: empty bytes");
    Check(!PbNext(d, sizeof(d), &at, &f), "read: the end");
    static const u8 fx[] = { 0x09, 1, 1, 1, 1, 1, 1, 1, 1, 0x15, 2, 2, 2, 2, 0x18, 0x05 };
    at = 0;
    Check(PbNext(fx, sizeof(fx), &at, &f) && f.field == 1 && f.len == 8 && PbNext(fx, sizeof(fx), &at, &f) &&
          f.field == 2 && f.len == 4 && PbNext(fx, sizeof(fx), &at, &f) && f.field == 3 && f.v == 5,
          "read: fixed64 and fixed32 stepped over");
    static const u8 cut[] = { 0x12, 0x05, 'A' };
    at = 0;
    Check(!PbNext(cut, sizeof(cut), &at, &f), "read: bytes longer than the message - broken");
    static const u8 open[] = { 0x08, 0x96 };
    at = 0;
    Check(!PbNext(open, sizeof(open), &at, &f), "read: a varint cut - broken");
    Check(PbGet(d, sizeof(d), 1, 7) == 150 && PbGet(d, sizeof(d), 9, 7) == 7, "get: a field or the default");
}

static void TestFrames()
{
    u8 out[32];
    static const u8 pl[] = { 0x00, 0x07, 'a', 'b' };
    int n = AaFrameWhole(out, sizeof(out), 5, AA_CONTROL | AA_ENCRYPTED, pl, 4);
    static const u8 want[] = { 5, 0x0F, 0, 4, 0, 7, 'a', 'b' };
    Check(n == 8 && !memcmp(out, want, 8), "frame: whole, control, encrypted");
    Check(AaFrameWhole(out, 7, 5, 0, pl, 4) == 0, "frame: no room - 0");
    static const u8 whole[] = { 0, 3, 0, 8, 0, 2, 0, 1, 0, 7, 0, 0, 'r' };
    AaFrame f;
    Check(AaParse(whole, sizeof(whole), &f) == 12 && f.channel == 0 && f.flags == 3 && f.len == 8 && f.total == 8 &&
          f.payload == whole + 4, "parse: a whole frame");
    static const u8 first[] = { 3, 0x09, 0, 2, 0, 0, 0x10, 0, 'x', 'y' };
    Check(AaParse(first, sizeof(first), &f) == 10 && f.channel == 3 && f.total == 4096 && f.len == 2 &&
          f.payload == first + 8, "parse: a first of several carries the whole length");
    Check(!AaParse(whole, 3, &f) && !AaParse(whole, 11, &f) && !AaParse(first, 7, &f), "parse: not all there - 0");
    static const u8 last[] = { 3, 0x0A, 0, 1, 'z' };
    Check(AaParse(last, sizeof(last), &f) == 5 && f.len == 1 && f.total == 1, "parse: a last frame, short header");
}

static void TestMessages()
{
    AaVersionRequest(Fresh());
    Check(Is(s_b, "000100010001"), "version request 1.1");
    static const u8 resp[] = { 0, 2, 0, 1, 0, 7, 0, 0 };
    int ma = 0, mi = 0, st = 9;
    Check(AaVersionResponse(resp, 8, &ma, &mi, &st) && ma == 1 && mi == 7 && st == 0, "version response 1.7, 0");
    Check(!AaVersionResponse(resp, 7, &ma, &mi, &st) && !AaVersionResponse(resp + 2, 6, &ma, &mi, &st),
          "version response: short or another message - false");
    AaOpenResponse(Fresh());
    Check(Is(s_b, "00080800"), "channel open: OK");
    AaSetupResponse(Fresh(), 1);
    Check(Is(s_b, "8003 0802 1001 1800"), "setup: OK, 1 unacked, config 0");
    AaSetupResponse(Fresh(), AA_SOUND_UNACKED);
    Check(Is(s_b, "8003 0802 1008 1800"), "setup of a sound: 8 pieces unacked (Wi-Fi: not one a round trip)");
    AaVideoFocus(Fresh());
    Check(Is(s_b, "8008 0801 1000"), "video focus");
    AaVideoFocus(Fresh(), false);
    Check(Is(s_b, "8008 0802 1000"), "video focus given back (the unit's own screen)");
    AaMediaAck(Fresh(), 7);
    Check(Is(s_b, "8004 0807 1001"), "media ack");
    AaSensorStartResponse(Fresh());
    Check(Is(s_b, "8002 0800"), "sensor start: OK");
    AaDrivingStatus(Fresh());
    Check(Is(s_b, "8003 6a02 0800"), "driving status: unrestricted");
    AaNight(Fresh(), true);
    Check(Is(s_b, "8003 5202 0801"), "night");
    // (field 1, its time in microseconds - required by the phone's proto, sheet 41: the marker stood still without it)
    AaLocation(Fresh(), 1, 532001000, 501500000, 10000, 10000, 270000000);   // Samara, 36 km/h, west; 10 m
    Check(Is(s_b, "8003 0a1a080110e8e1d6fd0118e09091ef0120904e30904e3880bfdf8001"),
          "location: its time, degrees e7, accuracy and speed e3 (m, m/s), bearing e6");
    AaLocation(Fresh(), 1, -339000000, -584000000, 10000, 0, 0);
    Check(Is(s_b, "8003 0a1f080110c08aaddefeffffffff011880bcc3e9fdffffffff0120904e30003800"),
          "location south and west: negative as int32 (ten bytes)");
    AaLocation(Fresh(), 1700000000000000ULL, 0, 0, 0, 0, 0);
    Check(Is(s_b, "8003 0a13088080f9c0c1c4820310001800200030003800"),
          "location: a real time in microseconds (64 bits)");
    AaSpeed(Fresh(), 10000);
    Check(Is(s_b, "8003 1a0308904e"), "speed: m/s e3");
    AaBtPairResponse(Fresh(), true);
    Check(Is(s_b, "8002 0800 1001"), "Bluetooth pairing: success, already paired (the car's HFP used)");
    AaBtPairResponse(Fresh(), false);
    Check(Is(s_b, "8002 0800 1000"), "Bluetooth pairing: success, not paired yet (the phone pairs over Bluetooth)");
    // the manoeuvre as VestaHome's top bar takes it (vnav: degrees, + right; 998 roundabout, 999 finish)
    Check(AaTurnDegrees(4, 2, 0) == 90 && AaTurnDegrees(4, 1, 0) == -90, "a turn right / left: 90 / -90");
    Check(AaTurnDegrees(3, 2, 0) == 45 && AaTurnDegrees(5, 1, 0) == -135, "slight right, sharp left");
    Check(AaTurnDegrees(6, 1, 0) == -180 && AaTurnDegrees(14, 3, 0) == 0, "a U-turn, straight on");
    Check(AaTurnDegrees(11, 2, 0) == 998 && AaTurnDegrees(13, 2, 0) == 998, "roundabouts");
    Check(AaTurnDegrees(19, 3, 0) == 999, "the destination");
    Check(AaTurnDegrees(8, 2, 0) == 45 && AaTurnDegrees(9, 1, 0) == -30 && AaTurnDegrees(10, 2, 0) == 30,
          "an exit ramp right, a fork left, a merge right");
    Check(AaTurnDegrees(4, 2, 120) == 120 && AaTurnDegrees(4, 1, 120) == -120, "the phone's own angle when it gives one");
    wchar_t d[24];
    AaDistText(350, 350000, 1, d, 24);
    Check(!wcscmp(d, L"350 м"), "metres");
    AaDistText(1200, 1200, 2, d, 24);
    Check(!wcscmp(d, L"1,2 км"), "kilometres: one decimal, a comma");
    AaDistText(15300, 15300, 2, d, 24);
    Check(!wcscmp(d, L"15 км"), "15 km and more: whole");
    AaDistText(820, 0, 0, d, 24);
    Check(!wcscmp(d, L"820 м"), "no display unit: from the metres");
    AaDistText(2500, 0, 0, d, 24);
    Check(!wcscmp(d, L"2,5 км"), "no display unit, 2.5 km: from the metres");
    static const u8 ping[] = { 0x08, 0x05 };
    AaPingResponse(Fresh(), ping, 2);
    Check(Is(s_b, "000c 0805"), "ping: the timestamp back");
    AaPingRequest(Fresh(), 0x1234);
    Check(Is(s_b, "000b 08b424"), "our ping: its timestamp (the phone answers with it)");
    AaAudioFocusResponse(Fresh(), 1);
    Check(Is(s_b, "0013 0801"), "audio focus: gain -> gain");
    AaAudioFocusResponse(Fresh(), 4);
    Check(Is(s_b, "0013 0803"), "audio focus: release -> loss");
    AaAudioFocusResponse(Fresh(), 2);
    Check(Is(s_b, "0013 0802"), "audio focus: transient -> transient");
    AaAudioFocusState(Fresh(), 3);
    Check(Is(s_b, "0013 0803"), "audio focus told: loss");
    AaNavFocusResponse(Fresh());
    Check(Is(s_b, "000e 0802"), "navigation focus");
    AaShutdownRequest(Fresh());   // (the user 2026-11-19: AA's exit ends the session - the phone told goodbye)
    Check(Is(s_b, "000f 0801"), "goodbye: the user's choice");
    AaShutdownResponse(Fresh());
    Check(Is(s_b, "0010"), "the phone's goodbye answered");
    AaMicResponse(Fresh());
    Check(Is(s_b, "8006 0800 1000"), "microphone open");
    AaBindingResponse(Fresh());
    Check(Is(s_b, "8003 0800"), "key binding: OK");
    AaTouch(Fresh(), 420, 200, AA_RELEASE, 5);
    Check(Is(s_b, "8001 0805 1a0e 0a08 08a403 10c801 1800 1000 1801"), "touch: release at 420, 200");
    // the wheel's buttons (the user 2026-11-17): a key pressed / released, its Android keycode
    AaKey(Fresh(), AA_KEY_NEXT, true, 5);
    Check(Is(s_b, "8001 0805 220a 0a08 0857 1001 1800 2000"), "key: next track pressed");
    AaKey(Fresh(), AA_KEY_PREV, false, 5);
    Check(Is(s_b, "8001 0805 220a 0a08 0858 1000 1800 2000"), "key: previous track released");
    Check(AaWheelKey(9, 1, 1) == AA_KEY_NEXT && AaWheelKey(8, 1, 1) == AA_KEY_PREV, "wheel: up next, down previous");
    Check(!AaWheelKey(9, 0, 1) && !AaWheelKey(8, 0, 1), "wheel: on the release only");
    Check(!AaWheelKey(9, 1, 2) && !AaWheelKey(9, 1, 3), "wheel: short only (a hold is the MCU's)");
    Check(!AaWheelKey(0x12, 1, 1) && !AaWheelKey(0x14, 1, 1) && !AaWheelKey(7, 1, 1),
          "wheel: the phone's and the screen's buttons left to VestaHome");
}

static void TestPixelAspect()   // the unit's pixels are wider than tall: the phone told, its picture pre-squeezed
{
    AaDiscoveryResponse(Fresh(), "VestaHome", "", AA_PIXEL_ASPECT_E4);
    // the video config with pixel_aspect_ratio_e4 (field 8) = 11060 after the density: the lengths 3 bytes longer
    static const u8 video[] = { 0x08, 0x03, 0x1a, 0x14, 0x08, 0x03, 0x22, 0x0e, 0x08, 0x01, 0x10, 0x02, 0x18, 0x00,
                                0x20, 0x00, 0x28, 0x8c, 0x01, 0x40, 0xb4, 0x56, 0x28, 0x01 };
    Check(Has(s_b, video, sizeof(video)), "discovery: the pixel's width over its height x 1e4 = 11060 "
          "(153 x 83 mm at 800 x 480) in the video config, the rest as before");
    static const u8 touch[] = { 0x12, 0x06, 0x08, 0xa0, 0x06, 0x10, 0xe0, 0x03 };
    Check(Has(s_b, touch, sizeof(touch)), "discovery, pixel aspect: the touch screen still 800 x 480");
}

static void TestDiscovery()
{
    AaDiscoveryResponse(Fresh(), "VestaHome", "", 0);
    // (the channels' bytes as the bench's aamsg.py makes them - proved with the phone)
    static const u8 media[] = { 0x0a, 0x14, 0x08, 0x04, 0x1a, 0x10, 0x08, 0x01, 0x10, 0x03, 0x1a, 0x08,
                                0x08, 0x80, 0xf7, 0x02, 0x10, 0x10, 0x18, 0x02, 0x28, 0x01 };
    Check(s_b.n > 24 && s_b.p[0] == 0 && s_b.p[1] == 6 && !memcmp(s_b.p + 2, media, sizeof(media)),
          "discovery: id 6, the media sound first (48 kHz stereo 16-bit, in a call too)");
    static const u8 video[] = { 0x08, 0x03, 0x1a, 0x11, 0x08, 0x03, 0x22, 0x0b, 0x08, 0x01, 0x10, 0x02, 0x18, 0x00,
                                0x20, 0x00, 0x28, 0x8c, 0x01, 0x28, 0x01 };
    Check(Has(s_b, video, sizeof(video)), "discovery: video 480p 30 fps (2; 1 is 60 - HU 15.11-4: 60 a second came) 140 dpi, in a call too");
    static const u8 mic[] = { 0x08, 0x07, 0x2a, 0x0b, 0x08, 0x01, 0x12, 0x07, 0x08, 0x80, 0x7d, 0x10, 0x10, 0x18, 0x01 };
    Check(Has(s_b, mic, sizeof(mic)), "discovery: the microphone 16 kHz mono");
    static const u8 sensor[] = { 0x08, 0x02, 0x12, 0x13, 0x0a, 0x02, 0x08, 0x0d, 0x0a, 0x02, 0x08, 0x0a,
                                 0x0a, 0x02, 0x08, 0x01, 0x0a, 0x02, 0x08, 0x03, 0x10, 0x80, 0x02 };
    Check(Has(s_b, sensor, sizeof(sensor)), "discovery: sensors driving status, night, location, speed; the location "
          "raw GPS (location_characterization 256: the user 2026-11-21 - the phone kept to its own GPS)");
    static const u8 touch[] = { 0x08, 0x01, 0x22, 0x0e, 0x08, 0x55, 0x08, 0x57, 0x08, 0x58, 0x12, 0x06, 0x08, 0xa0, 0x06,
                                0x10, 0xe0, 0x03 };
    Check(Has(s_b, touch, sizeof(touch)), "discovery: the keys play / next / previous, the touch screen 800 x 480");
    static const u8 name[] = { 0x12, 0x09, 'V', 'e', 's', 't', 'a', 'H', 'o', 'm', 'e' };
    static const u8 lhd[] = { 0x30, 0x01 };
    Check(Has(s_b, name, sizeof(name)) && Has(s_b, lhd, 2), "discovery: the unit's name, left-hand drive");
    Check(Is(s_b, "00060a1408041a10080110031a080880f7021010180228010a1308051a0f080110011a0708807d1010180128010a1308061a"
                  "0f080110021a0708807d1010180128010a0f08072a0b0801120708807d101018010a17080212130a02080d0a02080a0a0208010a0208031080020a15"
                  "08031a110803220b0801100218002000288c0128010a120801220e085508570858120608a00610e003" "0a090809420508e8071002" "0a04080a4a00" "0a04080b5200" "12095665737461486f6d651a0556"
                  "657374612204323032302a013030013a095665737461486f6d65420956657374614175746f4a01315203302e3158006000"),
          "discovery: byte for byte what the bench sent (the phone answered it with its video), but 30 fps");
    AaDiscoveryResponse(Fresh(), "VestaHome", "AA:BB:CC:DD:EE:01", 0);
    static const u8 bt[] = { 0x0a, 0x1b, 0x08, 0x08, 0x32, 0x17, 0x0a, 0x11, 'A', 'A', ':', 'B', 'B', ':', 'C', 'C', ':',
                             'D', 'D', ':', 'E', 'E', ':', '0', '1', 0x12, 0x02, 0x04, 0x02 };
    Check(Has(s_b, bt, sizeof(bt)), "discovery: Bluetooth on its channel, the unit's address, PIN and numeric "
                                    "comparison (the phone takes the car's HFP for calls)");
    u8 small[20];
    AaBuf b;
    AaInit(&b, small, sizeof(small));
    AaDiscoveryResponse(&b, "VestaHome", "", 0);
    Check(b.bad && b.n <= (int)sizeof(small), "discovery: no room - bad, nothing past the room");
}

static u8 s_big[70000];

static void TestEdges()   // the rooms and lengths at their very ends
{
    AaBuf b;
    u8 two[2];
    AaInit(&b, two, 2);
    AaBytes(&b, "ab", 2);
    Check(!b.bad && b.n == 2, "buf: exactly the room - written");
    AaBytes(&b, "c", 1);
    Check(b.bad && b.n == 2, "buf: a byte more - bad, nothing written");
    int m = PbBegin(Fresh(), 1);
    static const u8 pad[125] = { 0 };
    PbBytes(&s_b, 2, pad, 125);   // 1 + 1 + 125 = 127: one length byte
    PbEnd(&s_b, m);
    Check(!s_b.bad && s_b.n == 1 + 1 + 127 && s_b.p[1] == 127 && s_b.p[2] == 0x12 && s_b.p[3] == 125,
          "sub: 127 bytes - its length in one byte");
    AaInit(&b, s_big, sizeof(s_big));
    m = PbBegin(&b, 1);
    PbBytes(&b, 2, s_big + 40000, 20000);   // 1 + 3 + 20000 = 20004: three length bytes
    PbEnd(&b, m);
    Check(!b.bad && b.n == 1 + 3 + 20004 && b.p[1] == 0xa4 && b.p[2] == 0x9c && b.p[3] == 0x01 && b.p[4] == 0x12,
          "sub: 20004 bytes - its length in three bytes");
    u8 room[6];
    AaInit(&b, room, 6);
    m = PbBegin(&b, 1);
    PbUint(&b, 1, 1);
    PbUint(&b, 2, 1);
    PbEnd(&b, m);
    Check(!b.bad && b.n == 6 && room[1] == 4, "sub: its length byte exactly fits - written");
    AaInit(&b, room, 5);
    m = PbBegin(&b, 1);
    PbUint(&b, 1, 1);
    PbUint(&b, 2, 1);
    PbEnd(&b, m);
    Check(b.bad, "sub: no room for its length byte - bad");
    PbField f;
    int at = 0;
    static const u8 v128[] = { 0x08, 0x80, 0x01 };
    Check(PbNext(v128, 3, &at, &f) && f.v == 128 && at == 3, "read: 80 01 is 128 (0x80 goes on)");
    static const u8 cutEnd[] = { 0x08, 0x96, 0x01 };   // n = 2: the 01 past the end
    at = 0;
    Check(!PbNext(cutEnd, 2, &at, &f), "read: a varint cut at n - broken, nothing read past it");
    static const u8 group[] = { 0x0b, 0x00 };
    at = 0;
    Check(!PbNext(group, 2, &at, &f), "read: wire type 3 - unknown, broken");
    static const u8 noLen[] = { 0x12 };
    at = 0;
    Check(!PbNext(noLen, 1, &at, &f), "read: bytes without their length - broken");
    static const u8 bytesV[] = { 0x08, 0x05, 0x12, 0x01, 'x' };
    at = 0;
    Check(PbNext(bytesV, 5, &at, &f) && PbNext(bytesV, 5, &at, &f) && f.v == 0 && f.len == 1,
          "read: a bytes field after a varint - its v 0");
    AaFrame fr;
    static const u8 empty[] = { 2, 3, 0, 0 };
    Check(AaParse(empty, 4, &fr) == 4 && fr.len == 0 && fr.channel == 2, "parse: a frame of its header only");
    s_big[0] = 1;
    s_big[1] = 3;
    s_big[2] = 0x01;
    s_big[3] = 0x2c;   // 300
    Check(AaParse(s_big, 304, &fr) == 304 && fr.len == 300, "parse: a length past 255");
    static const u8 total[] = { 3, 1, 0, 1, 0x01, 0x02, 0x03, 0x04, 'q' };
    Check(AaParse(total, sizeof(total), &fr) == 9 && fr.total == 0x01020304, "parse: the whole length's 4 bytes");
    static const u8 pl[] = { 'a', 'b' };
    u8 out[6];
    Check(AaFrameWhole(out, 6, 1, 0, pl, 2) == 6, "frame: exactly the room - made");
    Check(AaFrameWhole(s_big, sizeof(s_big), 1, 0, s_big + 4, 0xFFFF) == 0xFFFF + 4 && s_big[2] == 0xFF &&
          s_big[3] == 0xFF, "frame: the longest payload, 0xFFFF");
    Check(AaFrameWhole(s_big, sizeof(s_big), 1, 0, s_big + 4, 0x10000) == 0, "frame: longer than 0xFFFF - 0");
}

int main()
{
    TestEdges();
    TestPb();
    TestRead();
    TestFrames();
    TestMessages();
    TestDiscovery();
    TestPixelAspect();
    printf("test_aaproto: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
