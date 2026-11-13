// h264au.cpp - see h264au.h.
#include <string.h>
#include "h264au.h"

static int StartCode(const u8* d, int n, int i)   // a start code at i (00 00 01, 00 00 00 01): its length, 0 - none
{
    int z = 0;
    while (z < 3 && i + z < n && !d[i + z])
        z++;
    return z >= 2 && i + z < n && d[i + z] == 1 ? z + 1 : 0;
}

static int NextCode(const u8* d, int n, int from)   // the next start code at or after from, n - none
{
    for (int i = from; i + 3 <= n; i++)
        if (StartCode(d, n, i))
            return i;
    return n;
}

int NalNext(const u8* d, int n, int from, int* at, int* len)
{
    int i = NextCode(d, n, from);
    if (i >= n)
        return -1;
    int start = i + StartCode(d, n, i);
    if (start >= n)
        return -1;
    *at = start;
    *len = NextCode(d, n, start) - start;
    return d[start] & 0x1F;
}

int AuEnd(const u8* d, int n, int from)
{
    int at, len;
    for (int i = from; NalNext(d, n, i, &at, &len) >= 0; i = at + len)
        if (at - from > 4 && (d[at] & 0x1F) == NAL_AUD)
            return NextCode(d, n, at - 4) < at ? NextCode(d, n, at - 4) : at;
    return n;
}

static int Find(const u8* d, int n, int type, int* at)   // the first NAL of a type: its length, 0 - none
{
    int len;
    for (int i = 0, t; (t = NalNext(d, n, i, at, &len)) >= 0; i = *at + len)
        if (t == type)
            return len;
    return 0;
}

int AvcConfig(const u8* d, int n, u8* out, int cap)
{
    int sps, pps, sl = Find(d, n, NAL_SPS, &sps), pl = Find(d, n, NAL_PPS, &pps);
    int need = 11 + sl + pl;
    if (sl < 4 || !pl || cap < need)
        return 0;
    u8 head[8] = { 1, d[sps + 1], d[sps + 2], d[sps + 3], 0xFF, 0xE1, (u8)(sl >> 8), (u8)sl };
    memcpy(out, head, 8);
    memcpy(out + 8, d + sps, sl);
    u8* p = out + 8 + sl;
    p[0] = 1;
    p[1] = (u8)(pl >> 8);
    p[2] = (u8)pl;
    memcpy(p + 3, d + pps, pl);
    return need;
}

int AuToAvc(const u8* au, int n, u8* out, int cap)
{
    int k = 0, at, len;
    for (int i = 0, t; (t = NalNext(au, n, i, &at, &len)) >= 0; i = at + len) {
        if (t == NAL_AUD || t == NAL_SPS || t == NAL_PPS)
            continue;
        if (k + 4 + len > cap)
            return -1;
        u8 pre[4] = { (u8)(len >> 24), (u8)(len >> 16), (u8)(len >> 8), (u8)len };
        memcpy(out + k, pre, 4);
        memcpy(out + k + 4, au + at, len);
        k += 4 + len;
    }
    return k;
}
