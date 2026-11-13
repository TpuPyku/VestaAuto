// The H.264 stream's access units and avcC (h264au.h) on the PC.
#include <stdio.h>
#include <string.h>
#include "h264au.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

// Two access units: AUD, SPS, PPS, IDR | AUD, slice (4- and 3-byte start codes)
static const u8 kStream[] = {
    0, 0, 0, 1, 0x09, 0xF0,                                   // AUD          0..5
    0, 0, 0, 1, 0x67, 0x42, 0xC0, 0x1E, 0xAA,                 // SPS 66/30    6..14
    0, 0, 0, 1, 0x68, 0xCE, 0x3C, 0x80,                       // PPS          15..22
    0, 0, 1, 0x65, 0x88, 0x84, 0x00,                          // IDR          23..29
    0, 0, 0, 1, 0x09, 0x30,                                   // AUD          30..35
    0, 0, 1, 0x41, 0x9A, 0x02 };                              // slice        36..41
enum { kN = sizeof(kStream) };

static void TestNal()
{
    int at = 0, len = 0;
    Check(NalNext(kStream, kN, 0, &at, &len) == NAL_AUD && at == 4 && len == 2, "nal: the first, after 4 bytes");
    Check(NalNext(kStream, kN, 6, &at, &len) == NAL_SPS && at == 10 && len == 5, "nal: SPS up to the next code");
    Check(NalNext(kStream, kN, 23, &at, &len) == NAL_IDR && at == 26 && len == 4,
          "nal: a 3-byte start code; the 4-byte one after it not counted in");
    Check(NalNext(kStream, kN, 36, &at, &len) == NAL_SLICE && at == 39 && len == 3, "nal: the last, to the end");
    Check(NalNext(kStream, kN, 40, &at, &len) == -1, "nal: none after the last");
    Check(NalNext(kStream, 3, 0, &at, &len) == -1, "nal: shorter than a start code");
    static const u8 bare[] = { 0, 0, 1 };
    Check(NalNext(bare, 3, 0, &at, &len) == -1, "nal: a start code with nothing after it");
}

static void TestAu()
{
    Check(AuEnd(kStream, kN, 0) == 30, "au: the first ends at the next delimiter's start code");
    Check(AuEnd(kStream, kN, 30) == kN, "au: the last ends at the end");
    static const u8 noAud[] = { 0, 0, 1, 0x65, 0x88, 0, 0, 1, 0x41, 0x9A };
    Check(AuEnd(noAud, sizeof(noAud), 0) == (int)sizeof(noAud), "au: no delimiters - the whole");
}

static void TestAvc()
{
    u8 c[64];
    int n = AvcConfig(kStream, kN, c, sizeof(c));
    static const u8 want[] = { 1, 0x42, 0xC0, 0x1E, 0xFF, 0xE1, 0, 5, 0x67, 0x42, 0xC0, 0x1E, 0xAA,
                               1, 0, 4, 0x68, 0xCE, 0x3C, 0x80 };
    Check(n == (int)sizeof(want) && !memcmp(c, want, sizeof(want)),
          "avcC: version, profile, compat, level, 4-byte lengths, one SPS, one PPS");
    Check(AvcConfig(kStream, kN, c, (int)sizeof(want) - 1) == 0, "avcC: no room - 0");
    Check(AvcConfig(kStream + 23, kN - 23, c, sizeof(c)) == 0, "avcC: no SPS - 0");
    Check(AvcConfig(kStream, 15, c, sizeof(c)) == 0, "avcC: no PPS - 0");
    u8 a[64];
    n = AuToAvc(kStream, 30, a, sizeof(a));
    static const u8 idr[] = { 0, 0, 0, 4, 0x65, 0x88, 0x84, 0x00 };
    Check(n == (int)sizeof(idr) && !memcmp(a, idr, sizeof(idr)), "avc: the unit's IDR length-prefixed, the rest out");
    n = AuToAvc(kStream + 30, kN - 30, a, sizeof(a));
    static const u8 sl[] = { 0, 0, 0, 3, 0x41, 0x9A, 0x02 };
    Check(n == (int)sizeof(sl) && !memcmp(a, sl, sizeof(sl)), "avc: a slice");
    Check(AuToAvc(kStream + 30, kN - 30, a, 6) == -1, "avc: no room - -1");
    Check(AuToAvc(kStream, 23, a, sizeof(a)) == 0, "avc: only AUD, SPS, PPS - 0");
}

// A made stream: NAL units of known places and lengths (start codes of 3 and 4 bytes, lone zeros and ones inside,
// lengths past 256 and 65536), read back exactly.
static unsigned s_seed = 12345;
static int Rnd(int m)
{
    s_seed = s_seed * 1103515245 + 12345;
    return (int)((s_seed >> 16) % m);
}

enum { kNals = 40 };
static u8  s_big[700000];   // (seven 70 KB units)
static int s_at[kNals], s_len[kNals], s_type[kNals];

static int Made()   // the stream's length; s_at/s_len/s_type: each unit
{
    static const int kTypes[] = { NAL_AUD, NAL_SPS, NAL_PPS, NAL_IDR, NAL_SEI, NAL_SLICE, NAL_SLICE, 0, NAL_AUD,
                                  NAL_SLICE };
    static const int kLens[] = { 1, 5, 300, 70000, 5, 256 };   // SPS 6, PPS 301, IDR 70001, a slice 257 bytes
    int n = 0;
    for (int k = 0; k < kNals; k++) {
        if (k > 0 && Rnd(2))   // the first: a 3-byte start code at 0
            s_big[n++] = 0;
        s_big[n++] = 0;
        s_big[n++] = 0;
        s_big[n++] = 1;
        s_type[k] = kTypes[k % 10];
        s_at[k] = n;
        s_len[k] = 1 + kLens[k % 6];
        s_big[n++] = (u8)(0x60 | s_type[k]);
        for (int i = 1; i < s_len[k]; i++) {   // no 00 00 inside (as emulation prevention leaves it), none last
            u8 prev = s_big[n - 1];
            s_big[n++] = (u8)(prev && i < s_len[k] - 1 ? Rnd(3) : 1 + Rnd(255));
        }
    }
    return n;
}

static void TestMade()
{
    int n = Made(), at, len, k = 0, ok = 1;
    for (int i = 0, t; (t = NalNext(s_big, n, i, &at, &len)) >= 0 && k < kNals; i = at + len, k++)
        ok &= t == s_type[k] && at == s_at[k] && len == s_len[k];
    Check(ok && k == kNals, "made: every unit at its place, of its length and type (3- and 4-byte codes, type 0)");
    Check(s_at[0] == 3, "made: (the first unit after a 3-byte code at 0)");
    int aus = 0;
    for (int i = 0; i < n; i = AuEnd(s_big, n, i))
        aus++;
    Check(aus == 8, "made: split at each delimiter (the first unit one, every tenth after)");
    static u8 out[200000];
    int first = AuEnd(s_big, n, 0);
    Check(first < s_at[8] && first >= s_at[8] - 4, "made: the first unit ends at the second delimiter's code");
    int got = AuToAvc(s_big, first, out, sizeof(out));
    int want = 0;
    for (int j = 3; j < 8; j++)   // IDR, SEI, two slices, a type 0; no AUD, SPS, PPS
        want += 4 + s_len[j];
    Check(got == want, "made: the first unit's NALs length-prefixed");
    Check(out[0] == (u8)(s_len[3] >> 24) && out[1] == (u8)(s_len[3] >> 16) && out[2] == (u8)(s_len[3] >> 8) &&
          out[3] == (u8)s_len[3] && out[4] == s_big[s_at[3]], "made: a length past 65536 in its 4 bytes");
    int second = 4 + s_len[3];
    Check(!memcmp(out + second + 4, s_big + s_at[4], s_len[4]) && out[second + 3] == (u8)s_len[4],
          "made: the second NAL after the first");
    Check(AuToAvc(s_big, first, out, want) == want && AuToAvc(s_big, first, out, want - 1) == -1,
          "made: room exactly enough - done; a byte less - -1");
    u8 c[400];
    int cl = AvcConfig(s_big, n, c, sizeof(c));
    Check(cl == 11 + s_len[1] + s_len[2] && c[6] == 0 && c[7] == s_len[1] && c[8 + s_len[1] + 1] == (u8)(s_len[2] >> 8) &&
          c[8 + s_len[1] + 2] == (u8)s_len[2], "made: avcC with a PPS longer than 255");
    Check(AvcConfig(s_big, n, c, cl) == cl, "made: avcC - room exactly enough");
}

static void TestEdges()
{
    static const u8 tail[] = { 0, 0, 1, 0x65, 0x88, 0, 0, 1 };   // a start code at the very end
    int at, len;
    Check(NalNext(tail, sizeof(tail), 0, &at, &len) == NAL_IDR && len == 2, "edge: a start code at the end ends it");
    static const u8 cut[] = { 0, 0, 1, 0x65 };   // the 1 past n
    Check(NalNext(cut, 2, 0, &at, &len) == -1, "edge: n before the code's 1 - none");
    static const u8 sps4[] = { 0, 0, 1, 0x67, 0x42, 0xC0, 0x1E, 0, 0, 1, 0x68, 0xCE };
    u8 c[64];
    Check(AvcConfig(sps4, sizeof(sps4), c, sizeof(c)) == 11 + 4 + 2, "edge: an SPS of 4 bytes is enough");
    static const u8 zeros[] = { 0, 0, 1, 0x65, 0x88, 0, 0, 0, 1 };   // n = 8: three zeros at the end, the 1 past n
    Check(NalNext(zeros, 8, 0, &at, &len) == NAL_IDR && len == 5, "edge: zeros at the end, no code - in the unit");
    static const u8 type0[] = { 0, 0, 1, 0x60, 0x11, 0, 0, 1, 0x67, 0x42, 0xC0, 0x1E, 0, 0, 1, 0x68, 0xCE };
    Check(AvcConfig(type0, sizeof(type0), c, sizeof(c)) == 11 + 4 + 2, "edge: SPS found after a unit of type 0");
}

int main()
{
    TestNal();
    TestAu();
    TestAvc();
    TestMade();
    TestEdges();
    printf("test_h264au: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
