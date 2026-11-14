// vestaauto.cpp - the VestaHome add-on "Android Auto" (the user 2026-11-13: in place of the sample add-on). Step 1:
// a video probe - can the unit's hardware decoder show a live H.264 stream we feed it frame by frame, and how fast,
// how late (gstfeed.h). Its own screen (plugin-api.md 5.2): the video above, the modes' buttons and the numbers below;
// every 2 s a line in VestaLogs\VestaAuto.log. Test media: \SDMemory\VestaAuto\test.mp4, test.h264 (make_media.py).
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "vhap.h"
#include "vlogdir.h"
#include "gstfeed.h"

static const wchar_t* kVer = L"0.4";
enum { TIMER_STATS = 2, kFindMs = 3000, kStatsMs = 2000, kVideoH = 400, kBarY = 400 };
enum { kButtons = 6 };
static const wchar_t* kLabels[kButtons] = { L"Файл", L"Поток", L"Вручную", L"avcC", L"Стоп", L"Назад" };

static void Receive(const wchar_t* cmd);
static VhapAddon s_addon = { NULL, NULL, L"id=VestaAuto\tname=Android Auto\tver=0.4", Receive };   // (id = the folder)
static HWND    s_own, s_video;
static wchar_t s_line[160] = L"Выберите режим: Файл — mp4 как плеер VestaHome; Поток / Вручную / avcC — кадры по одному";
static int     s_mode = -1;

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

static void Stop()   // the overlay goes with the pipeline (it stays over everything otherwise)
{
    FeedStop();
    s_mode = -1;
}

static void Receive(const wchar_t* cmd)
{
    if (!wcsncmp(cmd, L"welcome", 7))
        Declare();
    else if (!wcsncmp(cmd, L"quit", 4))
        DestroyWindow(s_addon.self);
    else if (!wcsncmp(cmd, L"screen.close", 12))
        Stop();
}

// ---- the screen

static void ButtonRect(int i, RECT* r)
{
    int w = 800 / kButtons;
    SetRect(r, i * w + 4, kBarY + 34, (i + 1) * w - 4, 476);
}

static void PaintBar(HDC dc)
{
    RECT r = { 0, kBarY, 800, 480 };
    HBRUSH bg = CreateSolidBrush(RGB(23, 25, 28)), on = CreateSolidBrush(RGB(232, 120, 40)),
           off = CreateSolidBrush(RGB(52, 56, 63));
    FillRect(dc, &r, bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(243, 241, 236));
    RECT t = { 8, kBarY + 4, 792, kBarY + 32 };
    DrawText(dc, s_line, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    for (int i = 0; i < kButtons; i++) {
        RECT b;
        ButtonRect(i, &b);
        FillRect(dc, &b, i == s_mode ? on : off);
        DrawText(dc, kLabels[i], -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    DeleteObject(bg);
    DeleteObject(on);
    DeleteObject(off);
}

static void Dir(wchar_t* dir)   // the test media: \SDMemory\VestaAuto\ (PC: beside the exe)
{
#ifdef UNDER_CE
    wcscpy(dir, L"\\SDMemory\\VestaAuto\\");
#else
    DWORD n = GetModuleFileName(NULL, dir, MAX_PATH);
    while (n && dir[n - 1] != L'\\')
        n--;
    dir[n] = 0;
#endif
}

static void Start(int mode)
{
    static const wchar_t* kNames[FEED_MODES] = { L"файл (playbin2)", L"поток (playbin2 appsrc)",
                                                 L"поток (appsrc ! omxdecoder ! ddrawsink)", L"поток avcC" };
    wchar_t dir[MAX_PATH], why[120] = L"";
    Dir(dir);
    Stop();
    Log(L"режим: %s", kNames[mode]);
    if (FeedLoad(Log, why, 120) && FeedStart((FeedMode)mode, s_video, dir, why, 120)) {
        s_mode = mode;
        _snwprintf(s_line, 160, L"%s: запущено, цифры через 2 с", kNames[mode]);
    } else {
        Log(L"не запустилось: %s", why);
        _snwprintf(s_line, 160, L"%s: %s", kNames[mode], why);
    }
}

static void Tap(int x, int y)
{
    for (int i = 0; i < kButtons; i++) {
        RECT b;
        ButtonRect(i, &b);
        POINT p = { x, y };
        if (!PtInRect(&b, p))
            continue;
        if (i < FEED_MODES)
            Start(i);
        else
            Stop();
        if (i == kButtons - 1) {
            ShowWindow(s_own, SW_HIDE);
            VhapSend(s_addon.vh, s_addon.self, L"back");
        }
        if (i == FEED_MODES)
            wcscpy(s_line, L"Остановлено");
        InvalidateRect(s_own, NULL, FALSE);
    }
}

static void Stats()
{
    FeedPoll();
    if (s_mode < 0)
        return;
    FeedStats st;
    FeedTake(&st);
    _snwprintf(s_line, 160, L"подано %d, показано %d за 2 с (%d к/с), задержка %u / макс %u мс, ЦП %d%%", st.pushed,
               st.shown, st.shown / 2, st.latAvg, st.latMax, st.cpu);
    Log(L"%s", s_line);
    RECT r = { 0, kBarY, 800, kBarY + 34 };
    InvalidateRect(s_own, &r, FALSE);
}

static LRESULT CALLBACK OwnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        PaintBar(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONUP:
        Tap((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_TIMER && wp == TIMER_STATS)
        Stats();
    if (msg == WM_DESTROY)
        Stop();   // (before the goodbye)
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
    s_video = Window(inst, DefWindowProc, L"VestaAutoVideo_Wnd", WS_CHILD | WS_VISIBLE, kVideoH, s_own);
    if (!s_addon.self || !s_own || !s_video)
        return 1;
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
