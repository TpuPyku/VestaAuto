// vestaauto.cpp - the VestaHome add-on "Android Auto" (the user 2026-11-13: in place of the sample add-on). Its own
// screen (plugin-api.md 5.2): the phone's screen by cable, full (aasession.h, the video through gstfeed.h's FEED_LIVE);
// without a phone - how to connect it and "Назад". MUTE twice (VestaHome) hides it: the video stops, the session stays;
// the Android Auto icon brings it back. Every 2 s while the video shows, a line in VestaLogs\VestaAuto.log.
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "vhap.h"
#include "vlogdir.h"
#include "gstfeed.h"
#include "aasession.h"
#include "aasound.h"

static const wchar_t* kVer = L"0.8";
enum { TIMER_STATS = 2, kFindMs = 3000, kStatsMs = 2000 };
static const RECT kBack = { 300, 380, 500, 444 };   // "Назад" (no phone)

static void Receive(const wchar_t* cmd);
static VhapAddon s_addon = { NULL, NULL, L"id=VestaAuto\tname=Android Auto\tver=0.8", Receive };   // (id = the folder)
static HWND    s_own, s_video;
static wchar_t s_line[160] = L"Подключите телефон кабелем — он сам перейдёт в Android Auto";

// ---- the log (VestaLogs on the card; none when "Журналы" are off in VestaHome)

static void Log(const wchar_t* fmt, ...)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    if (GetFileAttributes(L"\\SDMMC\\VestaLogs.off") != 0xFFFFFFFF || !LogDir(dir, NULL))
        return;
    _snwprintf(path, MAX_PATH, L"%sVestaAuto.log", dir);
    wchar_t s[400];
    va_list a;
    va_start(a, fmt);
    _vsnwprintf(s, 399, fmt, a);
    va_end(a);
    s[399] = 0;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char u8[1300];
    int n = _snprintf(u8, 100, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    n += WideCharToMultiByte(CP_UTF8, 0, s, -1, u8 + n, sizeof(u8) - n - 3, NULL, NULL) - 1;
    strcpy(u8 + n, "\r\n");
    HANDLE f = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    DWORD put;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, u8, (DWORD)(n + 2), &put, NULL);
    CloseHandle(f);
}

// ---- VestaHome

static void Declare()
{
    VhapSend(s_addon.vh, s_addon.self, L"screen\tid=auto\ttitle=Android Auto\ticon=androidauto\tnav=1\town=1");
    VhapSend(s_addon.vh, s_addon.self, L"window\tscreen=auto\thwnd=%08X", (unsigned)(UINT_PTR)s_own);
}

// ---- Android Auto by cable (step 3, 2026-11-15; the user: the cable gives Android Auto while this screen is open,
// else the phone's tethering): the mutex tells VestaTether.dll to switch a phone that comes into accessory mode; the
// phone is then AOA1:, and a session there (aasession.h) shows its screen here, full, and takes the touches

enum { WM_AA = WM_APP + 1, WM_AASOUND };
static HANDLE        s_cable;     // the mutex VestaAuto_AA: held while our screen is open or a session runs
static AaSession*    s_aa;        // (big: on the heap)
static bool          s_session;   // a session runs (the UI's thread's view: set by WM_AA)
static volatile bool s_aaLive;    // its video on the screen (the touches go to the phone)
static bool          s_refocus;   // shown before in this session: the phone told when it shows again
static bool          s_noCert;    // hu_cert.pem / hu_key.pem missing: told once

static void HoldCable(bool on)
{
    if (on && !s_cable)
        s_cable = CreateMutex(NULL, FALSE, L"VestaAuto_AA");
    else if (!on && s_cable && !s_session) {
        CloseHandle(s_cable);
        s_cable = NULL;
    }
}

static void ShowVideo()   // the session's video on our screen; the phone told to send (a key frame first)
{
    if (s_aaLive || !s_session)
        return;
    wchar_t why[120] = L"";
    s_aaLive = FeedStart(FEED_LIVE, s_video, L"", why, 120);
    if (!s_aaLive)
        Log(L"AA: видео не запустилось: %s", why);
    ShowWindow(s_video, SW_SHOW);
    if (s_refocus)   // (the first time the session's own set-up gives the focus)
        AaSendFocus(s_aa, true);
    s_refocus = true;
}

static void HideVideo()   // our screen away (MUTE twice, "screen.close"): the overlay goes (it stays over all
{                         // otherwise), the session stays - the phone told it may stop
    if (!s_aaLive)
        return;
    s_aaLive = false;
    FeedStop();
    ShowWindow(s_video, SW_HIDE);
    if (s_session)
        AaSendFocus(s_aa, false);
    Log(L"AA: экран убран, сеанс держится (значок Android Auto вернёт)");
}

static void Receive(const wchar_t* cmd)
{
    if (!wcsncmp(cmd, L"welcome", 7)) {
        Declare();
    } else if (!wcsncmp(cmd, L"quit", 4)) {
        DestroyWindow(s_addon.self);
    } else if (!wcsncmp(cmd, L"screen.open", 11)) {
        HoldCable(true);
        ShowVideo();
    } else if (!wcsncmp(cmd, L"screen.close", 12)) {
        HideVideo();
        HoldCable(false);
    }
}

static void ExeDir(wchar_t* dir)
{
    DWORD n = GetModuleFileName(NULL, dir, MAX_PATH);
    while (n && dir[n - 1] != L'\\')
        n--;
    dir[n] = 0;
}

static char* ReadPem(const wchar_t* name, int* len)   // beside the exe; malloc'd, NULL none
{
    wchar_t path[MAX_PATH];
    ExeDir(path);
    wcscat(path, name);
    HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    DWORD size = GetFileSize(f, NULL), got = 0;
    char* d = size < 65536 ? (char*)malloc(size + 1) : NULL;
    if (d && !(ReadFile(f, d, size, &got, NULL) && got == size)) {
        free(d);
        d = NULL;
    }
    CloseHandle(f);
    *len = (int)got;
    return d;
}

static int AoaRead(void* h, u8* buf, int cap)   // AOA1: gives 0 after 1 s with nothing, fails when the phone is gone
{
    DWORD got = 0;
    return ReadFile((HANDLE)h, buf, (DWORD)cap, &got, NULL) ? (int)got : -1;
}

static bool AoaWrite(void* h, const u8* buf, int len)
{
    DWORD put = 0;
    return WriteFile((HANDLE)h, buf, (DWORD)len, &put, NULL) && put == (DWORD)len;
}

static void OnVideo(void*, const u8* au, int len)
{
    FeedPush(au, len);
}

// ---- the sound (2026-11-15, sheet 37: the user "сделай звук"): each channel's PCM into its own waveOut; VestaHome
// told (on the UI's thread) as it starts and stops - the media: the MCU to "media", VestaHome's own players paused
// ("sound"); the speech (navigation prompts): the radio turned down while it speaks ("voice", plugin-api.md 7.2)

static PcmOut s_pcm[AA_CHANNELS];
static bool   s_speech;   // a prompt's "voice on=1" sent, its "on=0" not yet

static void OnSound(void*, int ch, int event, const u8* pcm, int len)
{
    PcmOut& o = s_pcm[ch];
    bool media = ch == AA_CH_MEDIA;
    if (event != AA_SOUND_DATA) {
        PostMessage(s_addon.self, WM_AASOUND, ch, event == AA_SOUND_START);
        return;
    }
    if (!o.h && !PcmOpen(&o, media ? 48000 : 16000, media ? 2 : 1)) {
        Log(L"AA: звук канала %d - waveOut не открылся", ch);
        return;
    }
    PcmPlay(&o, pcm, len);
}

static void SoundTell(int ch, bool on)   // the UI's thread
{
    if (ch == AA_CH_MEDIA && on)
        VhapSend(s_addon.vh, s_addon.self, L"sound\ton=1");
    else if (ch == AA_CH_SPEECH && on != s_speech)
        s_speech = on, VhapSend(s_addon.vh, s_addon.self, L"voice\ton=%d", on ? 1 : 0);
    Log(L"AA: звук канала %d - %s", ch, on ? L"начался" : L"кончился");
}

static void SoundOff()   // the session over: the players closed, a prompt's radio back
{
    int dropped = 0;
    for (int ch = 0; ch < AA_CHANNELS; ch++) {
        dropped += s_pcm[ch].dropped;
        PcmClose(&s_pcm[ch]);
    }
    if (s_speech)
        SoundTell(AA_CH_SPEECH, false);
    if (dropped)
        Log(L"AA: звука выброшено кусков (очередь полна): %d", dropped);
}

static void WaitGone(HANDLE h)   // a session refused: the phone keeps its old one until the cable is out (bench 13.11)
{
    static u8 junk[16384];
    while (AoaRead(h, junk, sizeof(junk)) >= 0)
        ;
}

static void Session(HANDLE h)
{
    int cl = 0, kl = 0;
    char* cert = ReadPem(L"hu_cert.pem", &cl);
    char* key = ReadPem(L"hu_key.pem", &kl);
    AaLink link = { h, AoaRead, AoaWrite };
    if (!cert || !key || !AaOpen(s_aa, link, OnVideo, NULL, Log, cert, cl, key, kl)) {
        if (!s_noCert)
            Log(L"AA: нет hu_cert.pem / hu_key.pem рядом с VestaAuto.exe (или они не читаются)");
        s_noCert = true;
    } else {
        s_aa->sound = OnSound;
        DWORD seed[4] = { GetTickCount(), (DWORD)(UINT_PTR)h, GetCurrentThreadId(), (DWORD)(UINT_PTR)&seed };
        if (AaConnect(s_aa, seed, sizeof(seed))) {
            SendMessage(s_addon.self, WM_AA, 1, 0);   // (the UI's thread: GStreamer and the windows)
            AaRun(s_aa);
            SendMessage(s_addon.self, WM_AA, 0, 0);
        }
        AaClose(s_aa);
    }
    free(cert);
    free(key);
    WaitGone(h);
}

static DWORD WINAPI AaThread(void*)
{
    for (;;) {
        HANDLE h = s_cable ? CreateFile(L"AOA1:", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL)
                           : INVALID_HANDLE_VALUE;
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(1000);
            continue;
        }
        Log(L"AA: телефон подключён как Android Auto (AOA1:)");
        Session(h);
        CloseHandle(h);
    }
}

// A session began (on: its video shown when our screen is) or ended - back to VestaHome if we were in front (the
// user 13.11: the cable out ends it)
static void AaScreen(bool on)
{
    if (on) {
        s_session = true;
        s_refocus = false;
        if (IsWindowVisible(s_own))
            ShowVideo();
        return;
    }
    bool front = IsWindowVisible(s_own) != FALSE;
    HideVideo();
    SoundOff();
    s_session = false;
    wcscpy(s_line, L"Телефон отключён. Подключите кабель снова — Android Auto вернётся");
    InvalidateRect(s_own, NULL, FALSE);
    if (front) {
        ShowWindow(s_own, SW_HIDE);
        VhapSend(s_addon.vh, s_addon.self, L"back");
    }
}

static LRESULT CALLBACK VideoProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)   // the touches, while a session shows
{
    bool down = msg == WM_LBUTTONDOWN, up = msg == WM_LBUTTONUP, drag = msg == WM_MOUSEMOVE && (wp & MK_LBUTTON);
    if (s_aaLive && (down || up || drag)) {
        if (down)
            SetCapture(hwnd);
        else if (up)
            ReleaseCapture();
        AaSendTouch(s_aa, (short)LOWORD(lp), (short)HIWORD(lp), down ? AA_PRESS : up ? AA_RELEASE : AA_DRAG);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

// ---- the screen (no phone: how to connect it, "Назад")

static void PaintIdle(HDC dc)
{
    RECT r = { 0, 0, 800, 480 };
    HBRUSH bg = CreateSolidBrush(RGB(23, 25, 28)), btn = CreateSolidBrush(RGB(52, 56, 63));
    FillRect(dc, &r, bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(243, 241, 236));
    RECT t = { 40, 120, 760, 200 };
    DrawText(dc, L"Android Auto", -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT l = { 40, 200, 760, 300 };
    DrawText(dc, s_line, -1, &l, DT_CENTER | DT_WORDBREAK);
    SetTextColor(dc, RGB(163, 168, 176));
    RECT h = { 40, 300, 760, 360 };
    DrawText(dc, L"В VestaHome без отключения кабеля — MUTE дважды; обратно — значок Android Auto", -1, &h,
             DT_CENTER | DT_WORDBREAK);
    SetTextColor(dc, RGB(243, 241, 236));
    FillRect(dc, &kBack, btn);
    RECT b = kBack;
    DrawText(dc, L"Назад", -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DeleteObject(bg);
    DeleteObject(btn);
}

// A window over ours while the video shows (sheet 37, the user: VestaHome's bottom bar at times behind Android Auto's
// icons - who covers us, and when): the first visible one above in the z-order, logged as it changes
static void OverUs()
{
    static HWND s_was;
    HWND w = s_own;
    while ((w = GetWindow(w, GW_HWNDPREV)) != NULL && !IsWindowVisible(w))
        ;
    if (w == s_was)
        return;
    s_was = w;
    wchar_t cls[48] = L"-";
    if (w)
        GetClassName(w, cls, 48);
    Log(L"AA: над экраном Android Auto окно %s%s", w ? cls : L"- нет (наше сверху)",
        GetForegroundWindow() == s_own ? L"" : L"; впереди не наше");
}

static void Stats()   // the video's numbers into the log while it shows
{
    FeedPoll();
    if (!s_aaLive)
        return;
    OverUs();
    FeedStats st;
    FeedTake(&st);
    Log(L"AA: подано %d, показано %d за 2 с (%d к/с), задержка %u / макс %u мс, ЦП %d%%", st.pushed, st.shown,
        st.shown / 2, st.latAvg, st.latMax, st.cpu);
}

static LRESULT CALLBACK OwnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        PaintIdle(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_WINDOWPOSCHANGED: {   // shown by VestaHome (its icon) or hidden (MUTE twice: no "screen.close" then)
        const WINDOWPOS* w = (const WINDOWPOS*)lp;
        if (w->flags & SWP_SHOWWINDOW)
            ShowVideo();
        else if (w->flags & SWP_HIDEWINDOW)
            HideVideo();
        break;
    }
    case WM_LBUTTONUP: {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (!s_aaLive && PtInRect(&kBack, p)) {
            ShowWindow(s_own, SW_HIDE);
            VhapSend(s_addon.vh, s_addon.self, L"back");
        }
        return 0;
    }
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_TIMER && wp == TIMER_STATS)
        Stats();
    if (msg == WM_AA) {
        AaScreen(wp != 0);
        return 0;
    }
    if (msg == WM_AASOUND) {
        SoundTell((int)wp, lp != 0);
        return 0;
    }
    if (msg == WM_DESTROY)
        HideVideo();   // (before the goodbye)
    if (VhapAddonMsg(&s_addon, msg, wp, lp))
        return msg == WM_COPYDATA;
    return msg == WM_TIMER ? 0 : DefWindowProc(hwnd, msg, wp, lp);
}

static HWND Window(HINSTANCE inst, WNDPROC proc, const wchar_t* cls, DWORD style, int h, HWND parent)
{
    WNDCLASS wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);   // (the stock player's video window: black)
    wc.lpszClassName = cls;
    RegisterClass(&wc);
    return CreateWindow(cls, cls, style, 0, 0, 800, h, parent, NULL, inst, NULL);
}

#ifdef UNDER_CE
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
#else
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
#endif
{
    if (FindWindow(L"VestaAuto_Wnd", NULL))
        return 0;   // one copy
    s_addon.self = Window(inst, WndProc, L"VestaAuto_Wnd", WS_POPUP, 1, NULL);
    s_own = Window(inst, OwnProc, L"VestaAutoOwn_Wnd", WS_POPUP | WS_CLIPCHILDREN, 480, NULL);
    s_video = Window(inst, VideoProc, L"VestaAutoVideo_Wnd", WS_CHILD, 480, s_own);   // (shown with a session)
    s_aa = (AaSession*)malloc(sizeof(AaSession));
    if (!s_addon.self || !s_own || !s_video || !s_aa)
        return 1;
    CloseHandle(CreateThread(NULL, 0, AaThread, NULL, 0, NULL));
    Log(L"=== VestaAuto %s запущен", kVer);   // (GStreamer loaded at the first mode: its 0.7 s and memory)
    VhapHello(&s_addon);
    SetTimer(s_addon.self, VHAP_TIMER_FIND, kFindMs, NULL);
    SetTimer(s_addon.self, TIMER_STATS, kStatsMs, NULL);
    MSG m;
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
