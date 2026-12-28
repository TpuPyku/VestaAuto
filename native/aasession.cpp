// aasession.cpp - an Android Auto session on the head unit (aasession.h), the PC bench's (tools/aa_bench.py) in C++.
#include "aasession.h"
#include <string.h>
#include <stdlib.h>

static const int kJoinCap[AA_CHANNELS] = { AA_JOIN_SMALL, AA_JOIN_SMALL, AA_JOIN_SMALL, AA_JOIN_VIDEO,
                                           AA_JOIN_SMALL, AA_JOIN_SMALL, AA_JOIN_SMALL, AA_JOIN_SMALL,
                                           AA_JOIN_SMALL, AA_JOIN_SMALL, AA_JOIN_VIDEO,   // (what plays: its cover)
                                           AA_JOIN_SMALL };
enum { kConnectWaits = 10, kHandshakeSteps = 30 };   // reads with nothing (AOA1: - 1 s each); TLS's turns

static unsigned long Tick()   // (GetTickCount is WINAPI: not the clock's type)
{
    return GetTickCount();
}

bool AaOpen(AaSession* s, const AaLink& link, AaVideoFn video, void* videoCtx, AaLogFn log, const char* certPem,
            int certLen, const char* keyPem, int keyLen)
{
    memset(s, 0, sizeof(*s));
    s->link = link;
    s->video = video;
    s->videoCtx = videoCtx;
    s->log = log;
    s->tick = Tick;
    InitializeCriticalSection(&s->lock);
    s->lockOn = true;
    if (!AaTlsInit(&s->tls, certPem, certLen, keyPem, keyLen)) {
        AaClose(s);
        return false;
    }
    for (int i = 0; i < AA_CHANNELS; i++) {
        AaJoin& j = s->join[i];
        j.base = (u8*)malloc(AA_CONFIG_MAX + kJoinCap[i]);
        j.buf = j.base ? j.base + AA_CONFIG_MAX : NULL;
        j.cap = kJoinCap[i];
        if (!j.base) {
            AaClose(s);
            return false;
        }
    }
    return true;
}

void AaClose(AaSession* s)
{
    for (int i = 0; i < AA_CHANNELS; i++) {
        free(s->join[i].base);
        s->join[i].base = s->join[i].buf = NULL;
    }
    if (s->lockOn)
        DeleteCriticalSection(&s->lock);
    s->lockOn = s->ready = false;
}

// ---- frames in

// The next whole frame at the start of s->in (its bytes: the return); 0 - nothing within `waits` empty reads, -1 gone
static int ReadFrame(AaSession* s, AaFrame* f, int waits)
{
    for (int empty = 0;;) {
        int used = AaParse(s->in, s->inLen, f);
        if (used)
            return used;
        if (s->inLen == (int)sizeof(s->in) || s->stop)
            return -1;
        int k = s->link.read(s->link.ctx, s->in + s->inLen, (int)sizeof(s->in) - s->inLen);
        if (k < 0)
            return -1;
        if (!k && ++empty >= waits)
            return 0;
        s->inLen += k;
    }
}

static void Consume(AaSession* s, int used)
{
    memmove(s->in, s->in + used, s->inLen - used);
    s->inLen -= used;
}

// ---- messages out

static bool Write(AaSession* s, const u8* d, int n)
{
    return n > 0 && s->link.write(s->link.ctx, d, n);
}

static bool SendPlain(AaSession* s, const AaBuf& m)   // before TLS: version, handshake, auth complete
{
    int n = AaFrameWhole(s->frame, sizeof(s->frame), AA_CH_CONTROL, 0, m.p, m.n);
    return !m.bad && Write(s, s->frame, n);
}

static void Send(AaSession* s, int ch, const AaBuf& m, int flags = 0)   // encrypted, one frame; nothing - nothing sent
{
    if (m.bad || !m.n || !s->lockOn)   // (closed: a late call from a window that hung - nothing, HU 18.11)
        return;
    if (s->writeFailed)   // (the phone no longer reads: a write would wait on USB - the window hung 5 s, HU 26.11)
        return;
    EnterCriticalSection(&s->lock);
    if (s->ready && AaTlsWrite(&s->tls, m.p, m.n)) {
        int r = AaTlsOut(&s->tls, s->rec, sizeof(s->rec));
        if (!Write(s, s->frame, AaFrameWhole(s->frame, sizeof(s->frame), ch, AA_ENCRYPTED | flags, s->rec, r))) {
            DWORD e = GetLastError();
            s->writeFailed = true;
            s->writeFailedAt = s->tick();
            s->log(L"AA: телефону не записалось (канал %d, ошибка %u) - дальше такие не пишу", ch, (unsigned)e);
        }
    }
    LeaveCriticalSection(&s->lock);
}

// ---- the version and TLS

static bool Version(AaSession* s)
{
    u8 room[16];
    AaBuf m;
    AaInit(&m, room, sizeof(room));
    AaVersionRequest(&m);
    AaFrame f;
    int used, major, minor, status;
    if (!SendPlain(s, m) || (used = ReadFrame(s, &f, kConnectWaits)) <= 0 || !AaVersionResponse(f.payload, f.len, &major, &minor, &status)) {
        s->log(L"AA: телефон не ответил на версию");
        s->silent = true;
        return false;
    }
    Consume(s, used);
    s->log(L"AA: телефон - протокол %d.%d, %s", major, minor, status ? L"версии не сошлись" : L"ок");
    return status == 0;
}

static bool HandshakeOut(AaSession* s)   // the TLS bytes waiting, as message 3
{
    int n = AaTlsOut(&s->tls, s->rec, sizeof(s->rec));
    if (!n)
        return true;
    static u8 room[sizeof(((AaSession*)0)->rec) + 2];
    AaBuf m;
    AaInit(&m, room, sizeof(room));
    AaMessage(&m, AA_SSL_HANDSHAKE);
    AaBytes(&m, s->rec, n);
    return SendPlain(s, m);
}

// The phone's message 3 into TLS. A version answer before it is passed over (HU 25.11: after the cable's glitch the
// first try got no answer in time, its late answer came in the next try's TLS - "TLS не сложился (0)" each time).
static bool HandshakeIn(AaSession* s)
{
    AaFrame f;
    int used = ReadFrame(s, &f, kConnectWaits);
    for (int late = 0; late < 2 && used > 0 && f.len >= 2 &&
                       (f.payload[0] << 8 | f.payload[1]) == AA_VERSION_RESPONSE; late++) {
        Consume(s, used);
        s->log(L"AA: опоздавший ответ на версию пропущен");
        used = ReadFrame(s, &f, kConnectWaits);
    }
    if (used <= 0 || f.len < 2 || (f.payload[0] << 8 | f.payload[1]) != AA_SSL_HANDSHAKE)
        return false;
    bool ok = AaTlsIn(&s->tls, f.payload + 2, f.len - 2);
    Consume(s, used);
    return ok;
}

bool AaConnect(AaSession* s, const void* seed, int seedLen)
{
    if (!Version(s))
        return false;
    AaTlsStart(&s->tls, seed, seedLen);
    for (int step = 0; step < kHandshakeSteps; step++) {
        if (!HandshakeOut(s) || AaTlsError(&s->tls))
            break;
        if (AaTlsReady(&s->tls)) {
            static const u8 ok[2] = { 0x08, 0x00 };
            u8 room[8];
            AaBuf m;
            AaInit(&m, room, sizeof(room));
            AaMessage(&m, AA_AUTH_COMPLETE);
            AaBytes(&m, ok, 2);
            s->ready = SendPlain(s, m);
            s->log(L"AA: TLS готов за %d шагов", step + 1);
            return s->ready;
        }
        if (!HandshakeIn(s))
            break;
    }
    s->log(L"AA: TLS не сложился (ошибка BearSSL %d)", AaTlsError(&s->tls));
    return false;
}

// ---- the phone's messages

struct Reply {   // a message of ours being written
    u8    room[1024];
    AaBuf b;
    Reply() { AaInit(&b, room, sizeof(room)); }
};

static void Control(AaSession* s, int id, const u8* body, int len)
{
    Reply r;
    if (id == AA_DISCOVERY_REQUEST) {
        AaDiscoveryResponse(&r.b, "VestaHome", s->btAddr, s->pixelAspectE4);
        s->log(L"AA: телефон спросил службы - видео 800x480, касания, датчики");
    } else if (id == AA_PING_REQUEST) {
        AaPingResponse(&r.b, body, len);
    } else if (id == AA_AUDIO_FOCUS_REQUEST) {
        AaAudioFocusResponse(&r.b, (int)PbGet(body, len, 1, 1));
    } else if (id == AA_NAV_FOCUS_REQUEST) {
        AaNavFocusResponse(&r.b);
    } else if (id == AA_VOICE_SESSION) {   // the assistant listens / is done
        AaInfo in;
        memset(&in, 0, sizeof(in));
        in.kind = AA_INFO_VOICE;
        in.a = (int)PbGet(body, len, 1, 0);
        if (s->info)
            s->info(s->infoCtx, in);
        return;
    } else if (id == AA_SHUTDOWN_REQUEST) {   // the phone's goodbye: answered, the session over
        AaShutdownResponse(&r.b);
        Send(s, AA_CH_CONTROL, r.b);
        s->byeDone = s->stop = true;
        s->log(L"AA: телефон попрощался - сеанс закончен");
        return;
    } else if (id == AA_SHUTDOWN_RESPONSE) {   // ours answered
        s->byeDone = s->stop = true;
        s->log(L"AA: телефон ответил на прощание - сеанс закончен");
        return;
    } else {
        s->log(L"AA: управление: сообщение %04X", id);
        return;
    }
    Send(s, AA_CH_CONTROL, r.b);
}

static void Ack(AaSession* s, int ch, int session)
{
    Reply r;
    AaMediaAck(&r.b, session);
    Send(s, ch, r.b);
}

// A frame out to the decoder: the codec's set, when one came since, put right before it (the room is there)
static void GiveFrame(AaSession* s, u8* au, int len)
{
    if (!s->configLen && s->configAgain && s->configKeepLen) {   // (shown anew: the kept set again)
        memcpy(s->config, s->configKeep, s->configKeepLen);
        s->configLen = s->configKeepLen;
    }
    s->configAgain = false;
    if (s->configLen) {
        au -= s->configLen;
        memcpy(au, s->config, s->configLen);
        len += s->configLen;
        s->configLen = 0;
    }
    s->frames++;
    s->video(s->videoCtx, au, len);
}

static bool Video(AaSession* s, int id, u8* body, int len)   // false: not answered
{
    Reply r;
    if (id == AA_SETUP_REQUEST) {
        AaSetupResponse(&r.b, AA_VIDEO_UNACKED);
        Send(s, AA_CH_VIDEO, r.b);
        Reply f;
        AaVideoFocus(&f.b);
        Send(s, AA_CH_VIDEO, f.b);
        s->log(L"AA: видео настроено, фокус дан");
    } else if (id == AA_START) {
        s->videoSession = (int)PbGet(body, len, 1, 0);
        s->log(L"AA: видео пошло, сеанс %d", s->videoSession);
    } else if (id == AA_MEDIA_TS && len >= 8) {
        Ack(s, AA_CH_VIDEO, s->videoSession);   // (first: a slow push into the decoder must not hold the phone back)
        GiveFrame(s, body + 8, len - 8);
    } else if (id == AA_MEDIA) {
        if (len <= AA_CONFIG_MAX) {
            memcpy(s->config, body, len);
            s->configLen = len;
            memcpy(s->configKeep, body, len);
            s->configKeepLen = len;
        }
        Ack(s, AA_CH_VIDEO, s->videoSession);
    } else if (id == AA_VIDEO_FOCUS_REQUEST) {   // its mode (field 2): 1 the phone's screen, 2 the car's (AA's "exit")
        bool native = PbGet(body, len, 2, 1) == 2;
        AaVideoFocus(&r.b, !native);
        Send(s, AA_CH_VIDEO, r.b);
        if (native) {
            s->log(L"AA: телефон отдал экран машине (выход из Android Auto)");
            if (s->native)
                s->native(s->nativeCtx);
        }
    } else {
        return false;
    }
    return true;
}

static bool Sensor(AaSession* s, int id, const u8* body, int len)
{
    if (id != AA_SENSOR_START_REQUEST)
        return false;
    Reply r, e;
    AaSensorStartResponse(&r.b);
    Send(s, AA_CH_SENSOR, r.b);
    int kind = (int)PbGet(body, len, 1, 0);
    if (kind >= 0 && kind < 24)
        s->sensorOn[kind] = true;
    s->log(L"AA: телефон включил датчик %d", kind);   // (sheet 41: the GPS marker stood still - asked for at all?)
    if (kind == AA_SENSOR_DRIVING)
        AaDrivingStatus(&e.b);
    else if (kind == AA_SENSOR_NIGHT)
        AaNight(&e.b, s->night);
    else
        return true;   // (the location, the speed: as VestaHome gives them)
    Send(s, AA_CH_SENSOR, e.b);
    return true;
}

static void Tell(AaSession* s, int ch, int event, const u8* pcm, int len)
{
    if (s->sound)
        s->sound(s->soundCtx, ch, event, pcm, len);
}

// A sound channel: set up, its PCM to the player and acknowledged (first: a full queue of the player holds this
// thread, and the phone sent no more meanwhile - VHC27)
static bool Sound(AaSession* s, int ch, int id, const u8* body, int len)
{
    Reply r;
    if (id == AA_SETUP_REQUEST) {
        AaSetupResponse(&r.b, AA_SOUND_UNACKED);
    } else if (id == AA_START) {
        s->audioSession[ch] = (int)PbGet(body, len, 1, 0);
        Tell(s, ch, AA_SOUND_START, NULL, 0);
    } else if (id == AA_STOP) {
        Tell(s, ch, AA_SOUND_STOP, NULL, 0);
    } else if (id == AA_MEDIA || id == AA_MEDIA_TS) {
        int skip = id == AA_MEDIA_TS ? 8 : 0;
        AaMediaAck(&r.b, s->audioSession[ch]);
        Send(s, ch, r.b);
        s->soundTs = 0;
        for (int i = 0; i < skip && len >= skip; i++)
            s->soundTs = s->soundTs << 8 | body[i];
        if (len > skip)
            Tell(s, ch, AA_SOUND_DATA, body + skip, len - skip);
        return true;
    } else {
        return false;
    }
    Send(s, ch, r.b);   // (the start, the stop: nothing to send)
    return true;
}

static void Inform(AaSession* s, AaInfo& in)
{
    if (s->info)
        s->info(s->infoCtx, in);
}

// Bluetooth: the phone asks to pair - "already paired" when it is the phone the unit has (it then only opens HFP:
// its calls go the car's way), otherwise success and it pairs over Bluetooth (VestaHome asks the user)
static bool Bt(AaSession* s, int id, const u8* body, int len)
{
    if (id != AA_BT_PAIR_REQUEST) {
        s->log(L"AA: Bluetooth: сообщение %04X", id);
        return id == AA_BT_AUTH_RESULT;
    }
    char phone[24];
    PbText(body, len, 1, phone, sizeof(phone));
    bool already = s->btPhone[0] && !_stricmp(phone, s->btPhone);
    Reply r;
    AaBtPairResponse(&r.b, already);
    Send(s, AA_CH_BT, r.b);
    s->log(L"AA: Bluetooth: телефон %S просит сопряжение (способ %d) - %s", phone, (int)PbGet(body, len, 2, 0),
           already ? L"уже сопряжён с ГУ" : L"не тот, что подключён к ГУ: пусть сопрягается");
    return true;
}

static bool Nav(AaSession* s, int id, const u8* body, int len)
{
    AaInfo in;
    memset(&in, 0, sizeof(in));
    if (id == AA_NAV_STATUS) {
        in.kind = AA_INFO_NAV_STATUS;
        in.a = (int)PbGet(body, len, 1, 0);
    } else if (id == AA_NAV_TURN) {
        in.kind = AA_INFO_NAV_TURN;
        PbText(body, len, 1, in.text[0], sizeof(in.text[0]));
        in.b = (int)PbGet(body, len, 2, 3);
        in.a = (int)PbGet(body, len, 3, 0);
        in.c = (int)PbGet(body, len, 6, 0);
    } else if (id == AA_NAV_DISTANCE) {
        in.kind = AA_INFO_NAV_DIST;
        in.a = (int)PbGet(body, len, 1, 0);
        in.b = (int)PbGet(body, len, 2, 0);
        in.c = (int)PbGet(body, len, 3, 0);
        in.d = (int)PbGet(body, len, 4, 0);
    } else {
        s->log(L"AA: навигация: сообщение %04X, %d Б", id, len);   // (newer ones: the steps, the position)
        return true;
    }
    Inform(s, in);
    return true;
}

static bool Playback(AaSession* s, int id, const u8* body, int len)
{
    AaInfo in;
    memset(&in, 0, sizeof(in));
    if (id == AA_PLAYBACK_STATUS) {
        in.kind = AA_INFO_PLAY_STATE;
        in.a = (int)PbGet(body, len, 1, 0);
        PbText(body, len, 2, in.text[0], sizeof(in.text[0]));
        in.b = (int)PbGet(body, len, 3, 0);
    } else if (id == AA_PLAYBACK_META) {
        in.kind = AA_INFO_PLAY_META;
        for (int i = 0; i < 3; i++)
            PbText(body, len, 1 + i, in.text[i], sizeof(in.text[i]));
        in.a = (int)PbGet(body, len, 6, 0);
        int at = 0;
        PbField f;
        while (PbNext(body, len, &at, &f))
            if (f.field == 4 && f.wire == 2) {   // the cover
                in.blob = f.data;
                in.blobLen = f.len;
            }
    } else {
        return false;
    }
    Inform(s, in);
    return true;
}

static bool PhoneStatus(AaSession* s, int id, const u8* body, int len)
{
    if (id != AA_PHONE_STATUS)
        return false;
    AaInfo in;
    memset(&in, 0, sizeof(in));
    in.kind = AA_INFO_PHONE;
    int at = 0;
    PbField f;
    while (PbNext(body, len, &at, &f))
        if (f.field == 1 && f.wire == 2 && in.b++ == 0) {   // the first call
            in.a = (int)PbGet(f.data, f.len, 1, 0);
            PbText(f.data, f.len, 3, in.text[0], sizeof(in.text[0]));
            PbText(f.data, f.len, 4, in.text[1], sizeof(in.text[1]));
        }
    Inform(s, in);
    return true;
}

static bool Other(AaSession* s, int ch, int id, const u8* body, int len)   // sound, microphone, input: answered only
{
    if (ch == AA_CH_BT)
        return Bt(s, id, body, len);
    if (ch == AA_CH_NAV)
        return Nav(s, id, body, len);
    if (ch == AA_CH_PLAYBACK)
        return Playback(s, id, body, len);
    if (ch == AA_CH_PHONE)
        return PhoneStatus(s, id, body, len);
    if (ch >= AA_CH_MEDIA && ch <= AA_CH_SYSTEM)
        return Sound(s, ch, id, body, len);
    Reply r;
    if (ch == AA_CH_INPUT && id == AA_BINDING_REQUEST)
        AaBindingResponse(&r.b);
    else if (ch == AA_CH_MIC && id == AA_MIC_REQUEST) {   // (open = field 1: the assistant listens / is done)
        AaMicResponse(&r.b);
        bool open = PbGet(body, len, 1, 0) != 0;
        s->log(L"AA: микрофон %s", open ? L"открыт (помощник слушает)" : L"закрыт");
        if (s->mic)
            s->mic(s->micCtx, open);
    }
    else
        return false;
    Send(s, ch, r.b);
    return true;
}

static void Message(AaSession* s, int ch, u8* m, int len)
{
    if (len < 2)
        return;
    int id = m[0] << 8 | m[1];
    if (id == AA_OPEN_REQUEST && ch != AA_CH_CONTROL) {   // (a service's channel: a control-kind message)
        Reply r;
        AaOpenResponse(&r.b);
        Send(s, ch, r.b, AA_CONTROL);
        s->log(L"AA: канал %d открыт", ch);
    } else if (ch == AA_CH_CONTROL) {
        Control(s, id, m + 2, len - 2);
    } else if (!(ch == AA_CH_VIDEO ? Video(s, id, m + 2, len - 2) : ch == AA_CH_SENSOR ? Sensor(s, id, m + 2, len - 2)
                                                                                     : Other(s, ch, id, m + 2, len - 2))) {
        s->log(L"AA: канал %d: сообщение %04X, %d Б - без ответа", ch, id, len - 2);   // (HU 15.11-3: stood unseen)
    }
}

// A frame's plain bytes into its channel's message; the message handled at its last frame
static void Join(AaSession* s, const AaFrame& f, const u8* plain, int n)
{
    if (f.channel >= AA_CHANNELS)
        return;   // (no such service: its bytes were still decrypted - one stream of records)
    AaJoin& j = s->join[f.channel];
    if (f.flags & AA_FIRST)
        j.len = 0, j.over = false;
    if (j.len + n > j.cap)
        j.over = true;
    else
        memcpy(j.buf + j.len, plain, n), j.len += n;
    if (!(f.flags & AA_LAST))
        return;
    if (!j.over) {
        Message(s, f.channel, j.buf, j.len);
        return;
    }
    s->log(L"AA: сообщение канала %d больше %d Б - пропущено", f.channel, j.cap);
    if (f.channel == AA_CH_VIDEO)
        Ack(s, AA_CH_VIDEO, s->videoSession);   // (the phone waits for it)
}

// Each frame decrypted at once, in the order they came (one stream of records: the bench's lesson 2026-11-13)
static bool Frame(AaSession* s, const AaFrame& f)
{
    if (!(f.flags & AA_ENCRYPTED)) {
        Join(s, f, f.payload, f.len);
        return true;
    }
    EnterCriticalSection(&s->lock);
    bool ok = AaTlsIn(&s->tls, f.payload, f.len);
    int n = 0, k;
    while (ok && (k = AaTlsRead(&s->tls, s->plain + n, (int)sizeof(s->plain) - n)) > 0)
        n += k;
    LeaveCriticalSection(&s->lock);
    if (!ok) {
        s->log(L"AA: запись TLS не расшифрована (ошибка %d)", AaTlsError(&s->tls));
        return false;
    }
    Join(s, f, s->plain, n);
    return true;
}

int AaWatch(unsigned long now, unsigned long lastIn, unsigned long lastPing, bool writeFailed, unsigned long failedAt)
{
    if ((writeFailed && (long)(now - failedAt) >= AA_WRITE_GRACE_MS) || now - lastIn >= AA_QUIET_MS)
        return AA_WATCH_HUNG;
    return now - lastIn >= AA_PING_MS && now - lastPing >= AA_PING_MS ? AA_WATCH_PING : AA_WATCH_OK;
}

static bool Watch(AaSession* s, unsigned long now)   // false: the phone hung (said in the log)
{
    int w = AaWatch(now, s->lastIn, s->lastPing, s->writeFailed, s->writeFailedAt);
    if (w == AA_WATCH_PING) {
        s->lastPing = now;
        Reply r;
        AaPingRequest(&r.b, now);   // (ms: the phone only sends it back)
        Send(s, AA_CH_CONTROL, r.b);
    }
    if (w != AA_WATCH_HUNG)
        return true;
    s->hung = true;
    s->log(L"AA: телефон не отвечает (%s) - сеанс закрыт, кадров видео %d",
           s->writeFailed ? L"запись не идёт" : L"молчит 20 с", s->frames);
    return false;
}

void AaRun(AaSession* s)
{
    s->lastIn = s->lastPing = s->tick();
    while (!s->stop) {
        AaFrame f;
        int used = ReadFrame(s, &f, 1);   // (a second with nothing: AOA1: gives 0 - the watch looks)
        if (used < 0) {
            s->log(L"AA: телефон отключён, кадров видео %d", s->frames);
            return;
        }
        unsigned long now = s->tick();
        if (used) {
            s->lastIn = now;
            bool ok = Frame(s, f);
            Consume(s, used);
            if (!ok)
                return;
        }
        if (!Watch(s, now))
            return;
    }
    s->log(L"AA: сеанс остановлен, кадров видео %d", s->frames);
}

void AaVideoAgain(AaSession* s)
{
    s->configAgain = true;
}

void AaSendFocus(AaSession* s, bool on)
{
    Reply r;
    AaVideoFocus(&r.b, on);
    Send(s, AA_CH_VIDEO, r.b);
}

void AaSendBye(AaSession* s)
{
    Reply r;
    AaShutdownRequest(&r.b);
    Send(s, AA_CH_CONTROL, r.b);
}

void AaSendLocation(AaSession* s, double lat, double lon, int kmh, int course)
{
    int speedE3 = kmh * 10000 / 36;   // km/h -> m/s x 1e3
    if (s->sensorOn[AA_SENSOR_LOCATION]) {
        Reply r;
        SYSTEMTIME st;   // its time: microseconds since 1970 (UTC)
        FILETIME ft;
        GetSystemTime(&st);
        SystemTimeToFileTime(&st, &ft);
        unsigned __int64 t = ((unsigned __int64)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10 - 11644473600000000ui64;
        AaLocation(&r.b, t, (int)(lat * 1e7), (int)(lon * 1e7), 10000, speedE3, course * 1000000);
        if (!s->locationTold) {   // (sheet 41: whether the phone ever got one)
            s->locationTold = true;
            s->log(L"AA: первая точка GPS - телефону");
        }
        Send(s, AA_CH_SENSOR, r.b);
    }
    if (s->sensorOn[AA_SENSOR_SPEED]) {
        Reply r;
        AaSpeed(&r.b, speedE3);
        Send(s, AA_CH_SENSOR, r.b);
    }
}

void AaSendMic(AaSession* s, const u8* pcm, int len, unsigned __int64 timeUs)
{
    u8 room[4096 + 64];   // (a whole frame: 2048 samples, more than a Reply holds)
    AaBuf b;
    AaInit(&b, room, sizeof(room));
    AaMicFrame(&b, timeUs, pcm, len);
    Send(s, AA_CH_MIC, b);
}

void AaSetNight(AaSession* s, bool on)
{
    s->night = on;
    if (!s->sensorOn[AA_SENSOR_NIGHT])
        return;
    Reply r;
    AaNight(&r.b, on);
    Send(s, AA_CH_SENSOR, r.b);
    s->log(on ? L"AA: ночь - телефону" : L"AA: день - телефону");   // (sheet 41: AA fell after the theme changed?)
}

void AaSendAudioLoss(AaSession* s)
{
    Reply r;
    AaAudioFocusState(&r.b, 3);
    Send(s, AA_CH_CONTROL, r.b);
}

void AaSendKey(AaSession* s, int keycode)
{
    for (int i = 0; i < 2; i++) {
        Reply r;
        AaKey(&r.b, keycode, i == 0, (unsigned __int64)GetTickCount() * 1000);
        Send(s, AA_CH_INPUT, r.b);
    }
}

void AaSendTouch(AaSession* s, int x, int y, int action)
{
    Reply r;
    AaTouch(&r.b, x, y, action, (unsigned __int64)GetTickCount() * 1000);
    Send(s, AA_CH_INPUT, r.b);
}
