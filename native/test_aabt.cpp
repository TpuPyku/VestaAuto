// The unit's RFCOMM server for wireless Android Auto (aabt.h) on the PC: the stack stood in for by a table of calls
// that note what they were asked; its events given as btapi's thread gives them (AaBtOnEvent).
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "aabt.h"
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

// ---- the stand-in stack

static char s_calls[600];            // the calls in order, by their first letters
static int  s_fail;                  // the call (its letter) that fails, 0 none
static int  s_sdpIds[8], s_sdpLens[8], s_sdpN;
static u8   s_sdpProto[16];          // the protocol list's bytes (the channel in its last)
static int  s_sent[16], s_sentN;     // SendData's lengths
static u8   s_sentBytes[512];
static int  s_sentAt, s_credited, s_acceptAnswer = 2;
static bool s_openOnAccept = true;

static int Call(char c)
{
    size_t n = strlen(s_calls);
    s_calls[n] = c;
    s_calls[n + 1] = 0;
    return s_fail == c ? 9 : 0;
}

static unsigned char s_ev[0x14];

static void Event(int code, const void* data = NULL, int len = 0)
{
    memset(s_ev, 0, sizeof(s_ev));
    s_ev[0] = (unsigned char)code;
    *(unsigned short*)(s_ev + 0x0C) = (unsigned short)len;
    *(const void**)(s_ev + 0x10) = data;
    AaBtOnEvent(s_ev);
}

static int Startup() { return Call('S'); }
static int Cleanup() { return Call('C'); }
static int RegisterUser(AaBtEventFn, int* user) { *user = 41; return Call('U'); }
static int DeregisterUser(int user) { return user == 41 ? Call('u') : 99; }
static int RegisterServer(int user, int frame, int prio, int, int* server, int* chan, int sec, int credit)
{
    if (user != 41 || frame < 23 || prio != 0 || *server != 0 || sec != 4 || credit < 1)   // (prio: the lowest)
        return 99;
    *server = 7;
    *chan = 0x5000;
    return Call('R');
}
static int DeregisterService(int user, int server) { return user == 41 && server == 7 ? Call('r') : 99; }
static int AcceptChannel(int chan)
{
    Call('A');
    if (chan == 0x5000 && s_openOnAccept)
        Event(AABT_EV_OPEN);
    return chan == 0x5000 ? s_acceptAnswer : 99;
}
static int s_sendAnswer = 2;
static int SendData(int chan, const void* p, int n, int tag)
{
    if (chan != 0x5000 || tag != 0)   // (tag: none asked back)
        return 99;
    s_sent[s_sentN++] = n;
    memcpy(s_sentBytes + s_sentAt, p, n);
    s_sentAt += n;
    return s_fail == 'D' ? 9 : s_sendAnswer;
}
static int CloseChannel(int chan) { Event(AABT_EV_CLOSED); return chan == 0x5000 ? Call('X') : 99; }
static int AdvanceCredit(int chan, int n) { s_credited += chan == 0x5000 ? n : 0; return 0; }
static int SdpCreate(int* rec) { *rec = s_fail == 'P' ? 0 : 0x77; return Call('P'); }
static int SdpAdd(int rec, unsigned long idLen, const void* v)
{
    if (rec != 0x77)
        return 99;
    s_sdpIds[s_sdpN] = (int)(idLen & 0xFFFF);
    s_sdpLens[s_sdpN] = (int)(idLen >> 16);
    if ((idLen & 0xFFFF) == 4)
        memcpy(s_sdpProto, v, idLen >> 16);
    s_sdpN++;
    return Call('a');
}
static int SdpCommit(int rec) { return rec == 0x77 ? Call('c') : 99; }
static int SdpDelete(int rec) { return Call(rec == 0x77 ? 'd' : '?'); }   // ('?': a record not ours)

static const AaBtApi kApi = { Startup, Cleanup, RegisterUser, DeregisterUser, RegisterServer, DeregisterService,
                              AcceptChannel, SendData, CloseChannel, AdvanceCredit, SdpCreate, SdpAdd, SdpCommit,
                              SdpDelete };

static char s_log[2000];

static void Log(const wchar_t* fmt, ...)
{
    wchar_t w[300];
    va_list a;
    va_start(a, fmt);
    _vsnwprintf(w, 299, fmt, a);
    va_end(a);
    w[299] = 0;
    char c[300];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, c, sizeof(c), NULL, NULL);
    strcat(s_log, c);
    strcat(s_log, "\n");
}

static void Fresh()
{
    AaBtStop();
    s_calls[0] = s_log[0] = 0;
    s_fail = s_sdpN = s_sentN = s_sentAt = s_credited = 0;
    s_acceptAnswer = s_sendAnswer = 2;
    s_openOnAccept = true;
}

// ---- the tests

static void TestServe()
{
    Fresh();
    Check(AaBtWait(10) == -1, "not serving: waiting gives -1");
    Check(AaBtServe(&kApi, Log), "served");
    Check(!strcmp(s_calls, "SURPaaaac"), "the stack, the user, the server channel, then its SDP record");
    Check(s_sdpN == AAWL_ATTRS && s_sdpIds[0] == 1 && s_sdpIds[1] == 4 && s_sdpLens[1] == 14 && s_sdpProto[13] == 7,
          "the record's attributes (aawl.h), the protocols with the channel the stack gave");
    Check(strstr(s_log, "7") != NULL, "the channel in the log");
    s_calls[0] = 0;
    Check(AaBtServe(&kApi, Log) && !strcmp(s_calls, "druCSURPaaaac"), "served again: all let go first, then anew");
    s_calls[0] = 0;
    AaBtStop();
    Check(!strcmp(s_calls, "druC"), "stopped: the record, the service, the user, the stack let go");
    s_calls[0] = 0;
    AaBtStop();
    Check(!s_calls[0], "stopped twice: nothing more");
}

static void TestServeFails()
{
    static const char kSteps[] = "SURPac";
    static const char* kLeft[] = { "", "C", "uC", "ruC", "druC", "druC" };   // what a failure at each step lets go
    for (int i = 0; i < 6; i++) {
        Fresh();
        s_fail = kSteps[i];
        char want[100];
        bool ok = !AaBtServe(&kApi, Log);
        const char* tail = strchr(s_calls, kSteps[i]) ? strchr(s_calls, kSteps[i]) + 1 : "";
        sprintf(want, "a failure at '%c': refused, %s let go", kSteps[i], kLeft[i][0] ? kLeft[i] : "nothing");
        Check(ok && !strcmp(tail, kLeft[i]) && s_log[0], want);
        s_calls[0] = 0;
        AaBtStop();
        Check(!s_calls[0], "then stopping: nothing more");
    }
    Fresh();
    s_fail = 'S';
    AaBtServe(&kApi, Log);
    Check(AaBtWait(10) == -1, "not served: waiting gives -1");
}

static void TestOpen()
{
    Fresh();
    AaBtServe(&kApi, Log);
    DWORD t0 = GetTickCount();
    Check(AaBtWait(150) == 0 && GetTickCount() - t0 >= 100, "no phone: 0 after the wait");
    u8 buf[16];
    Check(AaBtRead(buf, 16, 10) == -1 && !AaBtWrite(buf, 1), "no channel: nothing read or written");
    Event(AABT_EV_OPEN_IND);
    s_calls[0] = 0;
    Check(AaBtWait(500) == 1 && !strcmp(s_calls, "A"), "the phone asks: accepted, open");
    Check(AaBtWait(10) == 1 && !strcmp(s_calls, "A"), "asked again: still open, not accepted twice");
    Check(AaBtRead(buf, 16, 50) == 0, "open, nothing came: 0");
    Event(AABT_EV_DATA, "\x00\x00\x00\x02", 4);
    Event(AABT_EV_DATA, "ab", 2);
    Check(AaBtRead(buf, 3, 10) == 3 && !memcmp(buf, "\x00\x00\x00", 3) && s_credited == 2,
          "its bytes read as they fit; its two packets credited back");
    Check(AaBtRead(buf, 16, 10) == 3 && !memcmp(buf, "\x02" "ab", 3) && s_credited == 2, "the rest; nothing more owed");
    Event(AABT_EV_CLOSED);
    Check(AaBtRead(buf, 16, 10) == -1 && AaBtWait(10) == -1 && !AaBtWrite(buf, 1), "the phone closed: -1, no writes");
    s_calls[0] = 0;
    AaBtStop();
    Check(!strcmp(s_calls, "druC"), "stopped: no channel to close (closed already)");
}

static void TestOpenRefused()
{
    Fresh();
    AaBtServe(&kApi, Log);
    s_acceptAnswer = 9;
    s_openOnAccept = false;
    Event(AABT_EV_OPEN_IND);
    Check(AaBtWait(50) == -1 && strstr(s_log, "9") != NULL, "the stack refused the accept: -1, its status logged");
    Fresh();
    AaBtServe(&kApi, Log);
    s_openOnAccept = false;
    Event(AABT_EV_OPEN_IND);
    Check(AaBtWait(50) == 0, "accepted, not open yet: 0");
    Event(AABT_EV_OPEN);
    Check(AaBtWait(50) == 1, "then open: 1");
    s_calls[0] = 0;
    AaBtStop();
    Check(!strcmp(s_calls, "XdruC"), "stopped while open: the channel closed first");
}

static void TestWrite()
{
    Fresh();
    AaBtServe(&kApi, Log);
    Event(AABT_EV_OPEN_IND);
    AaBtWait(100);
    u8 big[300];
    for (int i = 0; i < 300; i++)
        big[i] = (u8)i;
    Check(AaBtWrite(big, 300), "written");
    Check(s_sentN == 3 && s_sent[0] == AABT_FRAME && s_sent[1] == AABT_FRAME && s_sent[2] == 300 - 2 * AABT_FRAME &&
              !memcmp(s_sentBytes, big, 300),
          "in the channel's frames, in order");
    s_fail = 'D';
    Check(!AaBtWrite(big, 10), "the stack refused: false");
    AaBtStop();
}

static void TestReadWaits()
{
    Fresh();
    AaBtServe(&kApi, Log);
    Event(AABT_EV_OPEN_IND);
    AaBtWait(100);
    u8 buf[4];
    DWORD t0 = GetTickCount();
    Check(AaBtRead(buf, 4, 120) == 0 && GetTickCount() - t0 >= 100, "nothing: 0 after the wait");
    u8 lots[3000];
    memset(lots, 1, sizeof(lots));
    Event(AABT_EV_DATA, lots, sizeof(lots));   // (more than the ring: what fits kept)
    int got = 0, k;
    u8 big[4096];
    while ((k = AaBtRead(big, sizeof(big), 10)) > 0)
        got += k;
    Check(got == AABT_RING, "more than the ring: the ring's worth kept");
    AaBtStop();
}

static void TestEdges()
{
    Fresh();
    s_fail = 'R';   // (served once before: its record's handle not kept)
    AaBtServe(&kApi, Log);
    Fresh();
    AaBtServe(&kApi, Log);
    AaBtStop();
    s_fail = 'R';
    s_calls[0] = 0;
    AaBtServe(&kApi, Log);
    Check(!strchr(s_calls, '?') && !strchr(s_calls, 'd'), "a record let go before: not deleted again");
    Fresh();
    AaBtServe(&kApi, Log);
    s_acceptAnswer = 0;
    Event(AABT_EV_OPEN_IND);
    Check(AaBtWait(100) == 1, "the accept done at once (0): open");
    u8 buf[300];
    Event(AABT_EV_DATA, "z", 1);
    Check(AaBtRead(buf, 8, 10) == 1 && buf[0] == 'z', "one byte read");
    memset(buf, 7, sizeof(buf));
    s_sendAnswer = 0;
    Check(AaBtWrite(buf, 2 * AABT_FRAME) && s_sentN == 2 && s_sent[1] == AABT_FRAME,
          "two frames exactly: two sends (done at once: 0)");
    Event(AABT_EV_DATA, "q", 1);
    Event(AABT_EV_CLOSED);
    int credited = s_credited;
    Check(AaBtRead(buf, 8, 10) == 1 && s_credited == credited, "closed: what came read, no credits to a closed channel");
    Fresh();
    AaBtServe(&kApi, Log);
    Event(AABT_EV_OPEN_IND);
    AaBtWait(100);
    DWORD t0 = GetTickCount();
    AaBtStop();
    Check(GetTickCount() - t0 < 500, "stopped while open, closed at once: not waited out");
}

static void TestLoad()
{
    AaBtApi api;
    memset(&api, 0, sizeof(api));
    Check(!AaBtLoad(&api), "the PC: no btapi.dll");
}

int main()
{
    TestServe();
    TestServeFails();
    TestOpen();
    TestOpenRefused();
    TestWrite();
    TestReadWaits();
    TestEdges();
    TestLoad();
    printf("test_aabt: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
