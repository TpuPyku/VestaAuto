// aawl.cpp - wireless Android Auto's start over Bluetooth (aawl.h)
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "aawl.h"
#include "aatcp.h"   // AaIniText

static int Begin(AaBuf* b, int id)   // a frame's header (its length later, End): where it starts
{
    int at = b->n;
    u8 h[4] = { 0, 0, (u8)(id >> 8), (u8)id };
    AaBytes(b, h, 4);
    return at;
}

static void End(AaBuf* b, int at)
{
    if (b->bad)
        return;
    int len = b->n - at - 4;
    b->p[at] = (u8)(len >> 8);
    b->p[at + 1] = (u8)len;
}

void AawlStartRequest(AaBuf* b, const AawlNet& net)
{
    int at = Begin(b, AAWL_START_REQUEST);
    PbString(b, 1, net.ip);
    PbUint(b, 2, (unsigned)net.port);
    End(b, at);
}

void AawlInfoResponse(AaBuf* b, const AawlNet& net)
{
    int at = Begin(b, AAWL_INFO_RESPONSE);
    PbString(b, 1, net.ssid);
    PbString(b, 2, net.key);
    PbString(b, 3, net.bssid);
    PbUint(b, 4, AAWL_WPA2_PERSONAL);
    PbUint(b, 5, AAWL_DYNAMIC);
    End(b, at);
}

bool AawlPut(AawlIn* in, const u8* p, int n)
{
    if (n > AAWL_ROOM - in->n) {
        in->n = 0;
        return false;
    }
    memcpy(in->d + in->n, p, n);
    in->n += n;
    return true;
}

bool AawlTake(AawlIn* in, int* id, u8* body, int* len)
{
    if (in->n < 4)
        return false;
    int k = in->d[0] << 8 | in->d[1];
    if (k > AAWL_ROOM - 4) {
        in->n = 0;
        return false;
    }
    if (in->n < 4 + k)
        return false;
    *id = in->d[2] << 8 | in->d[3];
    *len = k;
    memcpy(body, in->d + 4, k);
    in->n -= 4 + k;
    memmove(in->d, in->d + 4 + k, in->n);
    return true;
}

void AawlAnswer(const AawlNet& net, int id, const u8* body, int len, AaBuf* reply, AawlNote* note)
{
    note->id = id;
    note->status = -1;
    note->ip[0] = 0;
    if (id == AAWL_INFO_REQUEST) {
        AawlInfoResponse(reply, net);
    } else if (id == AAWL_PING_REQUEST) {
        int at = Begin(reply, AAWL_PING_RESPONSE);
        AaBytes(reply, body, len);
        End(reply, at);
    } else if (id == AAWL_START_RESPONSE) {
        note->status = (int)PbGet(body, len, 3, (unsigned __int64)-1);
        PbText(body, len, 1, note->ip, sizeof(note->ip));
    } else if (id == AAWL_CONNECT_STATUS) {
        note->status = (int)PbGet(body, len, 1, (unsigned __int64)-1);
    }
}

// ---- the SDP record: data elements (type << 3 | size): 0x35 a sequence (its length in a byte), 0x19 UUID16,
// 0x1C UUID128, 0x08 an unsigned byte, 0x25 a text (its length in a byte)

static const u8 kUuid[16] = { 0x4d, 0xe1, 0x7a, 0x00, 0x52, 0xcb, 0x11, 0xe6,
                              0xbd, 0xf4, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66 };
static const char kName[] = "Android Auto Wireless";

static void Attr(AawlAttr* a, unsigned short id, const u8* v, int len)
{
    a->id = id;
    a->len = (unsigned short)len;
    memcpy(a->v, v, len);
}

void AawlSdp(int channel, AawlAttr* out)
{
    u8 cls[19] = { 0x35, 17, 0x1C };
    memcpy(cls + 3, kUuid, 16);
    Attr(out, 0x0001, cls, sizeof(cls));
    u8 proto[14] = { 0x35, 12, 0x35, 3, 0x19, 0x01, 0x00, 0x35, 5, 0x19, 0x00, 0x03, 0x08, (u8)channel };
    Attr(out + 1, 0x0004, proto, sizeof(proto));
    static const u8 browse[5] = { 0x35, 3, 0x19, 0x10, 0x02 };
    Attr(out + 2, 0x0005, browse, sizeof(browse));
    u8 name[2 + sizeof(kName) - 1] = { 0x25, sizeof(kName) - 1 };
    memcpy(name + 2, kName, sizeof(kName) - 1);
    Attr(out + 3, 0x0100, name, sizeof(name));
}

bool AawlChanOver(const AawlChan& c)
{
    if (c.session)
        return false;
    return c.kick || !c.wanted || (c.ran && !c.bye && c.overMs >= (unsigned long)kAawlLostMs);
}

bool AawlApAnew(bool lost, int fails)
{
    return lost || (fails > 0 && fails % 2 == 0);
}

void AawlMacText(const u8* mac, char* out)
{
    sprintf(out, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

bool AawlApConf(const char* ini, char* ssid, char* key)
{
    if (!AaIniText(ini, "wifi.ap.ssid", ssid, 33) || !ssid[0])
        strcpy(ssid, "VestaHome");
    return AaIniText(ini, "wifi.ap.pass", key, 65) && strlen(key) >= 8;
}

bool AawlWanted(const AawlState& s)
{
    return s.on && !s.held && !s.cable && (s.shown || s.session || s.sinceMs < (unsigned long)kAawlKeepMs);
}
