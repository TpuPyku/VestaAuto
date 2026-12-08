// aabt.cpp - the unit's RFCOMM server for wireless Android Auto through btapi.dll (aabt.h)
#include <windows.h>
#include <string.h>
#include "aabt.h"
#include "aawl.h"   // the SDP record's attributes

enum {
    kPrio = 0,
    kCtx = 0x4141,        // (back in the events at 8: ours only)
    kSecurity = 4,        // the stack's serial profile's security (as VestaHome btrf's client channel)
    kCredits = 7,         // the packets the phone may send before more credits come
    kStatusPending = 2,
    kCloseMs = 1000,
};

static CRITICAL_SECTION s_cs;
static HANDLE           s_ev;                     // set on each event
static const AaBtApi*   s_api;
static AaBtLogFn        s_log;
static int              s_user, s_server, s_chan, s_rec;
static bool             s_started, s_registered, s_serving, s_up;
static volatile bool    s_asked, s_accepted, s_opened, s_closed;
static u8               s_ring[AABT_RING];
static int              s_head, s_len, s_owed;    // the ring's first byte and length; the packets not credited back

static void Put(const u8* p, int n)   // (what does not fit is lost: the handshake's messages are short)
{
    for (int i = 0; i < n && s_len < AABT_RING; i++, s_len++)
        s_ring[(s_head + s_len) % AABT_RING] = p[i];
    s_owed++;
}

void AaBtOnEvent(const unsigned char* ev)
{
    EnterCriticalSection(&s_cs);
    if (ev[0] == AABT_EV_OPEN_IND)
        s_asked = true;
    else if (ev[0] == AABT_EV_OPEN)
        s_opened = true;
    else if (ev[0] == AABT_EV_CLOSED)
        s_closed = true;
    else if (ev[0] == AABT_EV_DATA)
        Put(*(const u8* const*)(ev + 0x10), *(const unsigned short*)(ev + 0x0C));
    LeaveCriticalSection(&s_cs);
    SetEvent(s_ev);
}

static void Reset()
{
    if (!s_ev) {
        InitializeCriticalSection(&s_cs);
        s_ev = CreateEvent(NULL, FALSE, FALSE, NULL);
    }
    EnterCriticalSection(&s_cs);
    s_head = s_len = s_owed = 0;
    s_asked = s_accepted = s_opened = s_closed = false;
    LeaveCriticalSection(&s_cs);
}

static void WaitClosed(int ms)
{
    for (DWORD t0 = GetTickCount(); !s_closed && GetTickCount() - t0 < (DWORD)ms;)
        WaitForSingleObject(s_ev, 100);
}

// All let go, in the reverse order (VestaHome btrf: a link left half done hung the stack)
static void Release()
{
    if (s_opened && !s_closed) {
        s_api->CloseChannel(s_chan);
        WaitClosed(kCloseMs);
    }
    if (s_rec)
        s_api->SdpDelete(s_rec);
    if (s_serving)
        s_api->DeregisterService(s_user, s_server);
    if (s_registered)
        s_api->DeregisterUser(s_user);
    if (s_started)
        s_api->Cleanup();
    s_rec = 0;
    s_started = s_registered = s_serving = s_up = false;
}

static bool Done(int r, const wchar_t* what)   // a step's status: 0 done; else logged
{
    if (r != 0)
        s_log(L"AA BT: %s - отказ стека (%d)", what, r);
    return r == 0;
}

static bool Record()   // the SDP record of the server channel
{
    AawlAttr a[AAWL_ATTRS];
    AawlSdp(s_server, a);
    if (!Done(s_api->SdpCreate(&s_rec), L"запись SDP не создана"))
        return false;
    for (int i = 0; i < AAWL_ATTRS; i++)
        if (!Done(s_api->SdpAdd(s_rec, (unsigned long)a[i].len << 16 | a[i].id, a[i].v), L"атрибут SDP не принят"))
            return false;
    return Done(s_api->SdpCommit(s_rec), L"запись SDP не принята");
}

static bool Up()
{
    if (!Done(s_api->Startup(), L"стек не запущен (BT_Startup)"))
        return false;
    s_started = true;
    if (!Done(s_api->RegisterUser(AaBtOnEvent, &s_user), L"пользователь RFCOMM не принят"))
        return false;
    s_registered = true;
    s_server = 0;
    if (!Done(s_api->RegisterServer(s_user, AABT_FRAME, kPrio, kCtx, &s_server, &s_chan, kSecurity, kCredits),
              L"канал-сервер RFCOMM не принят"))
        return false;
    s_serving = true;
    return Record();
}

bool AaBtServe(const AaBtApi* api, AaBtLogFn log)
{
    if (s_api)
        Release();
    s_api = api;
    s_log = log;
    Reset();
    if (!Up()) {
        Release();
        return false;
    }
    s_up = true;
    s_log(L"AA BT: служба Android Auto в SDP, канал RFCOMM %d - жду телефон", s_server);
    return true;
}

static bool Accept()   // the phone's request to open answered (on our thread, not the stack's)
{
    s_accepted = true;
    int r = s_api->AcceptChannel(s_chan);
    s_log(L"AA BT: телефон открывает канал - принимаю (%d)", r);
    return r == 0 || r == kStatusPending;
}

int AaBtWait(int ms)
{
    DWORD t0 = GetTickCount();
    for (;;) {
        if (!s_up || s_closed)
            return -1;
        if (s_opened)
            return 1;
        if (s_asked && !s_accepted) {
            if (!Accept())
                return -1;
            continue;
        }
        DWORD el = GetTickCount() - t0;
        if ((int)el >= ms)
            return 0;
        WaitForSingleObject(s_ev, ms - el);
    }
}

// The bytes in the ring into buf; the packets credited back to the phone (an empty one too: it took a credit)
static int Take(u8* buf, int cap)
{
    EnterCriticalSection(&s_cs);
    int n = 0;
    for (; n < cap && s_len > 0; n++, s_len--, s_head = (s_head + 1) % AABT_RING)
        buf[n] = s_ring[s_head];
    int owed = s_owed;
    s_owed = 0;
    LeaveCriticalSection(&s_cs);
    if (owed > 0 && !s_closed)
        s_api->AdvanceCredit(s_chan, owed);
    return n;
}

int AaBtRead(u8* buf, int cap, int waitMs)
{
    if (!s_up || !s_opened)
        return -1;
    DWORD t0 = GetTickCount();
    for (;;) {
        int n = Take(buf, cap);
        if (n > 0)
            return n;
        if (s_closed)
            return -1;
        DWORD el = GetTickCount() - t0;
        if ((int)el >= waitMs)
            return 0;
        WaitForSingleObject(s_ev, waitMs - el);
    }
}

bool AaBtWrite(const u8* p, int n)
{
    if (!s_up || !s_opened || s_closed)
        return false;
    for (int at = 0; at < n; at += AABT_FRAME) {
        int r = s_api->SendData(s_chan, p + at, n - at < AABT_FRAME ? n - at : AABT_FRAME, 0);
        if (r != 0 && r != kStatusPending)
            return false;
    }
    return true;
}

void AaBtStop()
{
    if (!s_api)
        return;
    Release();
    s_api = NULL;
}

bool AaBtLoad(AaBtApi* api)
{
    // in the table's order (all its fields are function pointers)
    static const wchar_t* kNames[] = { L"BT_Startup", L"BT_Cleanup", L"BTRF_RegisterUser", L"BTRF_DeregisterUser",
                                       L"BTRF_RegisterServerChannelEx", L"BTRF_DeregisterService",
                                       L"BTRF_AcceptChannel", L"BTRF_SendData", L"BTRF_CloseChannel",
                                       L"BTRF_AdvanceCredit", L"SDPCreateRecord", L"SDPAddAttribute",
                                       L"SDPCommitRecord", L"SDPDeleteRecord" };
    static HMODULE m;
    if (!m)
        m = LoadLibrary(L"btapi.dll");
    if (!m)
        return false;
    FARPROC* f = (FARPROC*)api;
    for (int i = 0; i < (int)(sizeof(kNames) / sizeof(kNames[0])); i++) {
#ifdef UNDER_CE
        f[i] = GetProcAddress(m, kNames[i]);
#else
        char a[40];
        WideCharToMultiByte(CP_ACP, 0, kNames[i], -1, a, sizeof(a), NULL, NULL);
        f[i] = GetProcAddress(m, a);
#endif
        if (!f[i])
            return false;
    }
    return true;
}
