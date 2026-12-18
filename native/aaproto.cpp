// aaproto.cpp - see aaproto.h.
#include <string.h>
#include "aaproto.h"
#include <stdio.h>
#include <stdio.h>

// ---- writing

void AaInit(AaBuf* b, u8* room, int cap)
{
    b->p = room;
    b->n = 0;
    b->cap = cap;
    b->bad = false;
}

void AaBytes(AaBuf* b, const void* data, int len)
{
    if (b->bad || b->n + len > b->cap) {
        b->bad = true;
        return;
    }
    memcpy(b->p + b->n, data, len);
    b->n += len;
}

static void Byte(AaBuf* b, int v)
{
    u8 c = (u8)v;
    AaBytes(b, &c, 1);
}

// ---- protobuf

void PbVarint(AaBuf* b, unsigned __int64 v)
{
    do {
        Byte(b, (int)(v & 0x7F) | (v > 0x7F ? 0x80 : 0));
        v >>= 7;
    } while (v);
}

static void Key(AaBuf* b, int field, int wire)
{
    PbVarint(b, (unsigned __int64)(field << 3 | wire));
}

void PbUint(AaBuf* b, int field, unsigned __int64 v)
{
    Key(b, field, 0);
    PbVarint(b, v);
}

void PbBool(AaBuf* b, int field, bool v)
{
    PbUint(b, field, v ? 1 : 0);
}

void PbBytes(AaBuf* b, int field, const void* data, int len)
{
    Key(b, field, 2);
    PbVarint(b, (unsigned __int64)len);
    AaBytes(b, data, len);
}

void PbString(AaBuf* b, int field, const char* s)
{
    PbBytes(b, field, s, (int)strlen(s));
}

int PbBegin(AaBuf* b, int field)
{
    Key(b, field, 2);
    return b->n;   // the body starts here; its length goes in front of it at PbEnd
}

void PbEnd(AaBuf* b, int mark)
{
    if (b->bad)
        return;
    int len = b->n - mark, k = 1;
    for (int v = len; v > 0x7F; v >>= 7)
        k++;
    if (b->n + k > b->cap) {
        b->bad = true;
        return;
    }
    memmove(b->p + mark + k, b->p + mark, len);
    b->n = mark;
    PbVarint(b, (unsigned __int64)len);
    b->n += len;
}

static bool ReadVarint(const u8* d, int n, int* at, unsigned __int64* v)
{
    *v = 0;
    for (int shift = 0; *at < n && shift < 64; shift += 7) {
        u8 c = d[(*at)++];
        *v |= (unsigned __int64)(c & 0x7F) << shift;
        if (c < 0x80)
            return true;
    }
    return false;
}

static int Fixed(int wire)   // the length of a fixed-size field, -1 an unknown wire type
{
    return wire == 1 ? 8 : wire == 5 ? 4 : -1;
}

bool PbNext(const u8* d, int n, int* at, PbField* f)
{
    unsigned __int64 key;
    if (*at >= n || !ReadVarint(d, n, at, &key))
        return false;
    f->field = (int)(key >> 3);
    f->wire = (int)(key & 7);
    f->v = 0;
    f->data = NULL;
    f->len = 0;
    if (f->wire == 0)
        return ReadVarint(d, n, at, &f->v);
    unsigned __int64 len = (unsigned __int64)Fixed(f->wire);
    if (f->wire == 2 && !ReadVarint(d, n, at, &len))
        return false;
    if ((f->wire != 2 && Fixed(f->wire) < 0) || len > (unsigned __int64)(n - *at))
        return false;
    f->data = d + *at;
    f->len = (int)len;
    *at += (int)len;
    return true;
}

unsigned __int64 PbGet(const u8* d, int n, int field, unsigned __int64 def)
{
    PbField f;
    for (int at = 0; PbNext(d, n, &at, &f);)
        if (f.field == field && f.wire == 0)
            return f.v;
    return def;
}

// ---- frames

int AaParse(const u8* d, int n, AaFrame* f)
{
    if (n < 4)
        return 0;
    int flags = d[1], len = d[2] << 8 | d[3];
    int head = (flags & AA_FIRST) && !(flags & AA_LAST) ? 8 : 4;
    if (n < head + len)
        return 0;
    f->channel = d[0];
    f->flags = flags;
    f->total = head == 8 ? (d[4] << 24 | d[5] << 16 | d[6] << 8 | d[7]) : len;
    f->payload = d + head;
    f->len = len;
    return head + len;
}

int AaFrameWhole(u8* out, int cap, int channel, int flags, const u8* payload, int len)
{
    if (cap < 4 + len || len > 0xFFFF)
        return 0;
    out[0] = (u8)channel;
    out[1] = (u8)(flags | AA_FIRST | AA_LAST);
    out[2] = (u8)(len >> 8);
    out[3] = (u8)len;
    memcpy(out + 4, payload, len);
    return 4 + len;
}

// ---- messages

void AaMessage(AaBuf* b, int id)
{
    Byte(b, id >> 8);
    Byte(b, id);
}

void AaVersionRequest(AaBuf* b)
{
    static const u8 v[4] = { 0, 1, 0, 1 };
    AaMessage(b, AA_VERSION_REQUEST);
    AaBytes(b, v, 4);
}

bool AaVersionResponse(const u8* m, int n, int* major, int* minor, int* status)
{
    if (n < 8 || (m[0] << 8 | m[1]) != AA_VERSION_RESPONSE)
        return false;
    *major = m[2] << 8 | m[3];
    *minor = m[4] << 8 | m[5];
    *status = m[6] << 8 | m[7];
    return true;
}

static void AudioConfig(AaBuf* b, int field, int rate, int channels)
{
    int c = PbBegin(b, field);
    PbUint(b, 1, rate);
    PbUint(b, 2, 16);
    PbUint(b, 3, channels);
    PbEnd(b, c);
}

static void Sound(AaBuf* b, int ch, int kind, int rate, int channels)   // kind: 1 speech, 2 system, 3 media
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, ch);
    int av = PbBegin(b, 3);
    PbUint(b, 1, 1);   // audio
    PbUint(b, 2, kind);
    AudioConfig(b, 3, rate, channels);
    PbBool(b, 5, true);
    PbEnd(b, av);
    PbEnd(b, d);
}

static void Mic(AaBuf* b)
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_MIC);
    int in = PbBegin(b, 5);
    PbUint(b, 1, 1);
    AudioConfig(b, 2, 16000, 1);
    PbEnd(b, in);
    PbEnd(b, d);
}

static void Sensors(AaBuf* b)
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_SENSOR);
    int s = PbBegin(b, 2);
    static const int kinds[4] = { AA_SENSOR_DRIVING, AA_SENSOR_NIGHT, AA_SENSOR_LOCATION, AA_SENSOR_SPEED };
    for (int i = 0; i < 4; i++) {
        int k = PbBegin(b, 1);
        PbUint(b, 1, kinds[i]);
        PbEnd(b, k);
    }
    // location_characterization: RAW_GPS_ONLY (256) - the location is the car's own GPS fix (the user 2026-11-21:
    // the phone kept to its own GPS; without it the phone may not trust ours)
    PbUint(b, 2, 256);
    PbEnd(b, s);
    PbEnd(b, d);
}

static void Video(AaBuf* b, int pixelAspectE4)   // H.264 480p (800 x 480, the unit's screen), 30 a second (2: with 1
                              // the phone sent 60, the decoder fell up to 0.6 s behind - HU 15.11-4), 140 dpi; the
                              // unit's pixel (0 - not told)
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_VIDEO);
    int av = PbBegin(b, 3);
    PbUint(b, 1, 3);   // video
    int c = PbBegin(b, 4);
    PbUint(b, 1, 1);
    PbUint(b, 2, 2);
    PbUint(b, 3, 0);
    PbUint(b, 4, 0);
    PbUint(b, 5, 140);
    if (pixelAspectE4)
        PbUint(b, 8, pixelAspectE4);
    PbEnd(b, c);
    PbBool(b, 5, true);
    PbEnd(b, av);
    PbEnd(b, d);
}

static void Touch(AaBuf* b)   // the input: the wheel's keys (play / next / previous), the touch screen 800 x 480
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_INPUT);
    int in = PbBegin(b, 4);
    PbUint(b, 1, AA_KEY_PLAY_PAUSE);
    PbUint(b, 1, AA_KEY_NEXT);
    PbUint(b, 1, AA_KEY_PREV);
    int t = PbBegin(b, 2);
    PbUint(b, 1, 800);
    PbUint(b, 2, 480);
    PbEnd(b, t);
    PbEnd(b, in);
    PbEnd(b, d);
}

static void Bluetooth(AaBuf* b, const char* addr)   // the unit's address; pairing: PIN, numeric comparison
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_BT);
    int bt = PbBegin(b, 6);
    PbString(b, 1, addr);
    int m = PbBegin(b, 2);   // (packed)
    PbVarint(b, 4);
    PbVarint(b, 2);
    PbEnd(b, m);
    PbEnd(b, bt);
    PbEnd(b, d);
}

static void Navigation(AaBuf* b)   // the next turn at most once a second, as enums (no pictures)
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, AA_CH_NAV);
    int n = PbBegin(b, 8);
    PbUint(b, 1, 1000);
    PbUint(b, 2, 2);
    PbEnd(b, n);
    PbEnd(b, d);
}

static void Plain(AaBuf* b, int ch, int field)   // a service declared by its presence alone
{
    int d = PbBegin(b, 1);
    PbUint(b, 1, ch);
    int e = PbBegin(b, field);
    PbEnd(b, e);
    PbEnd(b, d);
}

void AaDiscoveryResponse(AaBuf* b, const char* name, const char* btAddr, int pixelAspectE4)
{
    AaMessage(b, AA_DISCOVERY_RESPONSE);
    Sound(b, AA_CH_MEDIA, 3, 48000, 2);   // (without the sound channels and the microphone the phone went silent)
    Sound(b, AA_CH_SPEECH, 1, 16000, 1);
    Sound(b, AA_CH_SYSTEM, 2, 16000, 1);
    Mic(b);
    Sensors(b);
    Video(b, pixelAspectE4);
    Touch(b);
    if (btAddr && btAddr[0])
        Bluetooth(b, btAddr);
    Navigation(b);
    Plain(b, AA_CH_PLAYBACK, 9);
    Plain(b, AA_CH_PHONE, 10);
    static const char* const kText[8] = { "Vesta", "2020", "0", NULL, "VestaHome", "VestaAuto", "1", "0.1" };
    PbString(b, 2, name);
    for (int i = 0; i < 8; i++)
        if (kText[i])
            PbString(b, 3 + i, kText[i]);
        else
            PbBool(b, 6, true);   // left-hand drive
    PbBool(b, 11, false);
    PbBool(b, 12, false);
}

void AaOpenResponse(AaBuf* b)
{
    AaMessage(b, AA_OPEN_RESPONSE);
    PbUint(b, 1, 0);
}

void AaSetupResponse(AaBuf* b)
{
    AaMessage(b, AA_SETUP_RESPONSE);
    PbUint(b, 1, 2);   // OK
    PbUint(b, 2, 1);   // one frame at most not acknowledged
    PbUint(b, 3, 0);
}

void AaVideoFocus(AaBuf* b, bool projected)
{
    AaMessage(b, AA_VIDEO_FOCUS);
    PbUint(b, 1, projected ? 1 : 2);
    PbBool(b, 2, false);
}

void AaMediaAck(AaBuf* b, int session)
{
    AaMessage(b, AA_MEDIA_ACK);
    PbUint(b, 1, session);
    PbUint(b, 2, 1);
}

void AaSensorStartResponse(AaBuf* b)
{
    AaMessage(b, AA_SENSOR_START_RESPONSE);
    PbUint(b, 1, 0);
}

static void SensorEvent(AaBuf* b, int field, int v)
{
    AaMessage(b, AA_SENSOR_EVENT);
    int m = PbBegin(b, field);
    PbUint(b, 1, v);
    PbEnd(b, m);
}

void AaDrivingStatus(AaBuf* b)
{
    SensorEvent(b, AA_SENSOR_DRIVING, 0);   // unrestricted
}

void AaNight(AaBuf* b, bool on)
{
    SensorEvent(b, AA_SENSOR_NIGHT, on ? 1 : 0);
}

static void PbInt(AaBuf* b, int field, int v)   // an int32: negative as ten bytes (two's complement, 64 bits)
{
    PbUint(b, field, (unsigned __int64)(__int64)v);
}

void AaLocation(AaBuf* b, unsigned __int64 timeUs, int latE7, int lonE7, int accuracyE3, int speedE3, int bearingE6)
{
    AaMessage(b, AA_SENSOR_EVENT);
    int m = PbBegin(b, AA_SENSOR_LOCATION);
    PbUint(b, 1, timeUs);
    PbInt(b, 2, latE7);
    PbInt(b, 3, lonE7);
    PbInt(b, 4, accuracyE3);
    PbInt(b, 6, speedE3);
    PbInt(b, 7, bearingE6);
    PbEnd(b, m);
}

void AaSpeed(AaBuf* b, int speedE3)
{
    SensorEvent(b, AA_SENSOR_SPEED, speedE3);
}

void AaMicFrame(AaBuf* b, unsigned __int64 timeUs, const u8* pcm, int len)
{
    AaMessage(b, AA_MEDIA_TS);
    u8 t[8];
    for (int i = 0; i < 8; i++)
        t[i] = (u8)(timeUs >> (56 - 8 * i));
    AaBytes(b, t, 8);
    AaBytes(b, pcm, len);
}

void AaBtPairResponse(AaBuf* b, bool alreadyPaired)
{
    AaMessage(b, AA_BT_PAIR_RESPONSE);
    PbUint(b, 1, 0);   // success
    PbBool(b, 2, alreadyPaired);
}

bool PbText(const u8* d, int n, int field, char* out, int cap)
{
    int at = 0;
    PbField f;
    out[0] = 0;
    while (PbNext(d, n, &at, &f))
        if (f.field == field && f.wire == 2) {
            int k = f.len < cap - 1 ? f.len : cap - 1;
            memcpy(out, f.data, k);
            out[k] = 0;
            return true;
        }
    return false;
}

int AaTurnDegrees(int event, int side, int angle)
{
    if (event >= 11 && event <= 13)
        return 998;
    if (event == 19)
        return 999;
    static const int kBase[15] = { 0, 0, 0, 45, 90, 135, 180, 45, 45, 30, 30, 0, 0, 0, 0 };   // by event
    int deg = angle > 0 && angle <= 180 ? angle : event >= 0 && event < 15 ? kBase[event] : 0;
    return side == 1 ? -deg : deg;
}

void AaDistText(int meters, int displayE3, int unit, wchar_t* out, int cap)
{
    int m = unit == 1 && displayE3 > 0 ? displayE3 / 1000 : (unit == 2 || unit == 3) && displayE3 > 0 ? displayE3 : meters;
    if (m < 1000)
        _snwprintf(out, cap, L"%d м", m);
    else if (m < 15000)
        _snwprintf(out, cap, L"%d,%d км", m / 1000, m / 100 % 10);
    else
        _snwprintf(out, cap, L"%d км", (m + 500) / 1000);
    out[cap - 1] = 0;
}

void AaPingResponse(AaBuf* b, const u8* request, int len)
{
    AaMessage(b, AA_PING_RESPONSE);
    AaBytes(b, request, len);   // (the same timestamp field back)
}

void AaPingRequest(AaBuf* b, unsigned __int64 timestamp)
{
    AaMessage(b, AA_PING_REQUEST);
    PbUint(b, 1, timestamp);
}

void AaAudioFocusState(AaBuf* b, int state)
{
    AaMessage(b, AA_AUDIO_FOCUS_RESPONSE);
    PbUint(b, 1, state);
}

void AaAudioFocusResponse(AaBuf* b, int focusType)   // release -> loss, transient -> transient, the rest -> gain
{
    AaAudioFocusState(b, focusType == 4 ? 3 : focusType == 2 ? 2 : 1);
}

void AaNavFocusResponse(AaBuf* b)
{
    AaMessage(b, AA_NAV_FOCUS_RESPONSE);
    PbUint(b, 1, 2);
}

void AaShutdownRequest(AaBuf* b)
{
    AaMessage(b, AA_SHUTDOWN_REQUEST);
    PbUint(b, 1, 1);
}

void AaShutdownResponse(AaBuf* b)
{
    AaMessage(b, AA_SHUTDOWN_RESPONSE);
}

void AaMicResponse(AaBuf* b)
{
    AaMessage(b, AA_MIC_RESPONSE);
    PbUint(b, 1, 0);
    PbUint(b, 2, 0);
}

void AaBindingResponse(AaBuf* b)
{
    AaMessage(b, AA_BINDING_RESPONSE);
    PbUint(b, 1, 0);
}

void AaKey(AaBuf* b, int keycode, bool pressed, unsigned __int64 us)   // InputEvent { time, ButtonEvents { ButtonEvent } }
{
    AaMessage(b, AA_INPUT_EVENT);
    PbUint(b, 1, us);
    int evs = PbBegin(b, 4);
    int ev = PbBegin(b, 1);
    PbUint(b, 1, keycode);
    PbBool(b, 2, pressed);
    PbUint(b, 3, 0);       // meta
    PbBool(b, 4, false);   // not a long press
    PbEnd(b, ev);
    PbEnd(b, evs);
}

int AaWheelKey(int code, int st, int kind)
{
    if (st != 1 || kind != 1)
        return 0;
    return code == 9 ? AA_KEY_NEXT : code == 8 ? AA_KEY_PREV : 0;
}

void AaTouch(AaBuf* b, int x, int y, int action, unsigned __int64 us)
{
    AaMessage(b, AA_INPUT_EVENT);
    PbUint(b, 1, us);
    int ev = PbBegin(b, 3);
    int loc = PbBegin(b, 1);
    PbUint(b, 1, x);
    PbUint(b, 2, y);
    PbUint(b, 3, 0);
    PbEnd(b, loc);
    PbUint(b, 2, 0);
    PbUint(b, 3, action);
    PbEnd(b, ev);
}
