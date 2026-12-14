// cpcproto.cpp - see cpcproto.h.
#include <stdio.h>
#include <string.h>
#include "cpcproto.h"
#include "h264au.h"

static void Put32(u8* p, unsigned v)
{
    p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24);
}

static unsigned Get32(const u8* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

struct Word {   // a 32-bit word's bytes
    u8 b[4];
};

static Word W(unsigned v)
{
    Word w;
    Put32(w.b, v);
    return w;
}

static void Head(u8* out, unsigned type, int len)
{
    Put32(out, CPC_MAGIC);
    Put32(out + 4, (unsigned)len);
    Put32(out + 8, type);
    Put32(out + 12, type ^ 0xFFFFFFFF);
}

int CpcFrame(u8* out, int cap, unsigned type, const void* payload, int len)
{
    if (cap < CPC_HEADER + len)
        return 0;
    Head(out, type, len);
    memcpy(out + CPC_HEADER, payload, len);
    return CPC_HEADER + len;
}

int CpcInt(u8* out, int cap, unsigned type, int v)
{
    return CpcFrame(out, cap, type, W((unsigned)v).b, 4);
}

int CpcSendFile(u8* out, int cap, const char* name, const void* content, int len)
{
    int nl = (int)strlen(name) + 1, total = CPC_HEADER + 4 + nl + 4 + len;
    if (cap < total)
        return 0;
    Head(out, CPC_SEND_FILE, total - CPC_HEADER);
    Put32(out + CPC_HEADER, (unsigned)nl);
    memcpy(out + CPC_HEADER + 4, name, nl);
    Put32(out + CPC_HEADER + 4 + nl, (unsigned)len);
    memcpy(out + CPC_HEADER + 8 + nl, content, len);
    return total;
}

static int Open(u8* out, int cap)   // 800x480, 30 fps, format 5, packets up to 49152, iBox 2, mode 2 (as the probe)
{
    static const unsigned kOpen[7] = { 800, 480, 30, 5, 49152, 2, 2 };
    u8 p[28];
    for (int i = 0; i < 7; i++)
        Put32(p + i * 4, kOpen[i]);
    return CpcFrame(out, cap, CPC_OPEN, p, sizeof(p));
}

static int BoxSettings(u8* out, int cap, unsigned now)
{
    char j[160];
    int n = _snprintf(j, sizeof(j), "{\"mediaDelay\":300,\"syncTime\":%u,\"androidAutoSizeW\":800,\"androidAutoSizeH\":480}", now);
    return CpcFrame(out, cap, CPC_BOX_SETTINGS, j, n);
}

enum StepKind { S_FILE, S_MODE, S_OPEN, S_NAME, S_SETTINGS, S_COMMAND };
struct Step {
    StepKind    kind;
    const char* name;   // the file's
    int         v;      // the file's value, the command
};
static const Step kInit[] = {
    { S_FILE, "/tmp/screen_dpi", 160 }, { S_OPEN, NULL, 0 }, { S_FILE, "/tmp/night_mode", 0 },
    { S_FILE, "/tmp/hand_drive_mode", 0 }, { S_FILE, "/tmp/charge_mode", 0 }, { S_NAME, "/tmp/box_name", 0 },
    { S_SETTINGS, NULL, 0 },
    { S_COMMAND, NULL, 1000 },   // Wi-Fi on
    { S_COMMAND, NULL, 25 },     // 5 GHz (24: 2.4)
    { S_COMMAND, NULL, 7 },      // the adapter's microphone (1: the car's)
    { S_MODE, "/etc/android_work_mode", 0 }   // 1 Android Auto, 0 CarPlay (kept in the adapter)
};

int CpcInitFrame(int i, u8* out, int cap, bool aa, unsigned now)
{
    if (i < 0 || i >= (int)(sizeof(kInit) / sizeof(kInit[0])))
        return 0;
    const Step& s = kInit[i];
    switch (s.kind) {
    case S_FILE:
        return CpcSendFile(out, cap, s.name, W((unsigned)s.v).b, 4);
    case S_MODE:
        return CpcSendFile(out, cap, s.name, W(aa ? 1 : 0).b, 4);
    case S_OPEN:
        return Open(out, cap);
    case S_NAME:
        return CpcSendFile(out, cap, s.name, "VestaHome", 9);
    case S_SETTINGS:
        return BoxSettings(out, cap, now);
    default:
        return CpcInt(out, cap, CPC_COMMAND, s.v);
    }
}

// ---- reading

void CpcReaderInit(CpcReader* r, u8* buf, int cap)
{
    memset(r, 0, sizeof(*r));
    r->buf = buf;
    r->cap = cap;
}

u8* CpcSpace(CpcReader* r, int* room)
{
    if (r->pos) {
        memmove(r->buf, r->buf + r->pos, r->n - r->pos);
        r->n -= r->pos;
        r->pos = 0;
    }
    *room = r->cap - r->n;
    return r->buf + r->n;
}

void CpcGot(CpcReader* r, int k)
{
    r->n += k;
}

static bool HeaderOk(const u8* p)
{
    return Get32(p) == CPC_MAGIC && Get32(p + 12) == (Get32(p + 8) ^ 0xFFFFFFFF) && Get32(p + 4) <= CPC_MAX_LEN;
}

// The bytes at pos are no header: on to the next magic, else the last 3 bytes kept (a magic's beginning); counted once
// for each break of the stream
static void Resync(CpcReader* r)
{
    r->resyncs += !r->lost;
    r->lost = true;
    int i = r->pos + 1;
    while (i + 4 <= r->n && Get32(r->buf + i) != CPC_MAGIC)
        i++;
    r->pos = i;
}

static void Drop(CpcReader* r)   // a message too long for the room: what of it is here, dropped
{
    unsigned have = (unsigned)(r->n - r->pos), d = r->skip < have ? r->skip : have;
    r->pos += (int)d;
    r->skip -= d;
}

bool CpcTake(CpcReader* r, CpcMsg* m)
{
    for (;;) {
        Drop(r);
        int have = r->n - r->pos;
        if (r->skip || have < CPC_HEADER)
            return false;
        const u8* p = r->buf + r->pos;
        if (!HeaderOk(p)) {
            Resync(r);
            continue;
        }
        r->lost = false;
        int len = (int)Get32(p + 4);
        if (CPC_HEADER + len > r->cap) {
            r->dropped++;
            r->skip = (unsigned)(CPC_HEADER + len);
            continue;
        }
        if (have < CPC_HEADER + len)
            return false;
        m->type = Get32(p + 8);
        m->p = p + CPC_HEADER;
        m->len = len;
        r->pos += CPC_HEADER + len;
        return true;
    }
}

// ---- the payloads

bool CpcMediaOf(const CpcMsg& m, CpcMedia* md)
{
    int head = m.type == CPC_VIDEO ? CPC_VIDEO_HEAD : m.type == CPC_AUDIO ? CPC_AUDIO_HEAD : m.len + 1;
    if (m.len < head)
        return false;
    for (int i = 0; i < head / 4; i++)
        md->f[i] = (int)Get32(m.p + i * 4);
    md->data = m.p + head;
    md->len = m.len - head;
    return true;
}

bool CpcWord(const CpcMsg& m, int* v)
{
    if (m.len < 4)
        return false;
    *v = (int)Get32(m.p);
    return true;
}

bool CpcSpsProfile(const u8* au, int n, int* profile, int* level)
{
    int at, len, type;
    for (int from = 0; (type = NalNext(au, n, from, &at, &len)) >= 0; from = at + len)
        if (type == NAL_SPS && len >= 4) {
            *profile = au[at + 1];
            *level = au[at + 3];
            return true;
        }
    return false;
}

// ---- the log's text

struct Text {
    char* out;
    int   o, cap;
};

static void Put(Text* t, u8 c)   // printable, else a dot; past the room - nothing
{
    if (t->o < t->cap - 1)
        t->out[t->o++] = c >= 32 && c < 127 ? (char)c : '.';
}

static bool Hides(const u8* key, int n)   // a key whose value may name a person or a device
{
    static const char* const kWords[] = { "name", "mac", "addr", "ssid", "pass", "pin", "uuid", "serial", "imei", "phone" };
    char k[32] = { 0 };   // (a longer key: its beginning)
    for (int i = 0; i < n && i < (int)sizeof(k) - 1; i++)
        k[i] = key[i] >= 'A' && key[i] <= 'Z' ? (char)(key[i] + 32) : (char)key[i];
    for (int i = 0; i < (int)(sizeof(kWords) / sizeof(kWords[0])); i++)
        if (strstr(k, kWords[i]))
            return true;
    return false;
}

static int StringEnd(const u8* p, int len, int i)   // the closing quote of the string opened at i; len - none
{
    for (int j = i + 1; j < len; j++) {
        if (p[j] == '\\')
            j++;
        else if (p[j] == '"')
            return j;
    }
    return len;
}

static bool IsKey(const u8* p, int len, int j)   // a colon after the string closed at j
{
    int k = j + 1;
    while (k < len && p[k] == ' ')
        k++;
    return k < len && p[k] == ':';
}

// The string from i to its closing quote j (len: none): as it is, or hidden - its quotes about a star
static void PutString(Text* t, const u8* p, int len, int i, int j, bool hidden)
{
    if (hidden) {
        Put(t, '"');
        if (j < len)
            Put(t, '*'), Put(t, '"');
        return;
    }
    for (int k = i; k <= j && k < len; k++)
        Put(t, p[k]);
}

void CpcSafeText(const u8* p, int len, char* out, int cap)
{
    Text t = { out, 0, cap };
    bool hide = false;   // the last key's values hidden
    for (int i = 0; i < len; i++) {
        if (p[i] != '"') {
            Put(&t, p[i]);
            continue;
        }
        int j = StringEnd(p, len, i);
        bool key = IsKey(p, len, j);
        if (key)
            hide = Hides(p + i + 1, j - i - 1);
        PutString(&t, p, len, i, j, !key && hide);
        i = j;
    }
    if (cap > 0)
        out[t.o] = 0;
}
