// vestaauto.cpp - the VestaHome add-on "Android Auto" (the user 2026-11-13: in place of the sample add-on). Its own
// screen (plugin-api.md 5.2): the phone's screen by cable, full (aasession.h, the video through gstfeed.h's FEED_LIVE);
// without a phone - how to connect it and "Назад". MUTE twice (VestaHome) hides it: the video stops, the session stays;
// the Android Auto icon brings it back. Every 2 s while the video shows, a line in VestaLogs\VestaAuto.log.
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "vhap.h"
#include "vlogdir.h"
#include "vlogfile.h"   // VestaCore: a log per boot
#include "gstfeed.h"
#include "aasession.h"
#include "aasound.h"
#include "aasplash.h"
#include "aaqr.h"
#include "resample.h"   // the music 48 -> 44.1 kHz
#include "vnav.h"   // VestaCore: the "nav" command (the top bar's turn), as OSMapsCE's
#include "vlicense.h"
#include "vlicwhy.h"
#include "veq.h"
#include "aatcp.h"   // Android Auto over Wi-Fi, the probe
#include "aawl.h"    // wireless Android Auto: its start over Bluetooth
#include "aabt.h"
#include "vcrash.h"  // VestaCore: where a thread broke, for the log
#include "vtheme.h"  // VestaCore: where VestaHome is (its VestaHome.ini: the access point)
#include "cpcproto.h"   // the Carlinkit adapter's frames (the probe)

// VestaHome's fine equalizer (2026-11-25, VestaCore veq): its gains from "eq" (flat - the coarse one is on), the music
// filtered after the rate's change
static Eq s_eq;
#include "obj\buildymd.h"   // BUILD_YMD, the build's date (build.bat)
#define VA_VER L"1.34" L"." BUILD_YMD   // the version: here x.y, the date by the build
static const wchar_t* kVer = VA_VER;
enum { TIMER_STATS = 2, TIMER_SPLASH = 3, TIMER_FRONT = 4, TIMER_BYE = 5, kFindMs = 3000, kStatsMs = 2000,
       kByeMs = 2000 };
static const RECT kBack = { 300, 380, 500, 444 };   // "Назад" (no phone)

static void Receive(const wchar_t* cmd);
static LRESULT s_reply;   // what VestaHome gets back for its message: 2 - a key taken (Receive)
static VhapAddon s_addon = { NULL, NULL, L"id=VestaAuto\tname=Android Auto\tver=" VA_VER, Receive };   // (id = the folder)
static HWND    s_own, s_video;
static wchar_t s_line[160] = L"Подключите телефон кабелем";

// ---- the log (VestaLogs on the card, a file per boot; none when "Журналы" are off in VestaHome)

static void Log(const wchar_t* fmt, ...)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    if (GetFileAttributes(L"\\SDMMC\\VestaLogs.on") == 0xFFFFFFFF || !LogDir(dir, NULL))
        return;
    if (!VLogPath(dir, L"VestaAuto", path))   // VestaAuto_<boot>[_<date>].log: a file per boot
        return;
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

// ---- the support splash (aasplash.h): the license checked here, not taken from VestaHome (the user 2026-11-15: open
// VestaHome could be made to say "support=1"; VestaAuto is closed) - the unit's ID and VestaLicense.key (VestaCore
// vlicense: in VestaHome's folder or beside us); the speed - VestaHome's "gps" / "car" (subscribed)
static bool       s_support;
static wchar_t    s_unit[24] = L"—";
static int        s_speed = -1;      // km/h, -1 not known
static bool       s_night;           // VestaHome's night ("night" subscribed): the phone's night sensor
static char       s_btUnit[24], s_btPhone[24];   // VestaHome's "bt": the unit's address, the phone connected
static SplashKind s_splash;          // shown now (SPLASH_NONE: not)
static bool       s_splashShown;     // in this session already
static DWORD      s_splashAt;
static unsigned   s_meme;
static const RECT kSplashOk = { 310, 380, 520, 444 }, kSplashCancel = { 560, 380, 770, 444 };
static const RECT kSplashLeft = { 310, 390, 790, 440 };   // "Экран телефона через N с" (moving)

static void Declare()
{
    VhapSend(s_addon.vh, s_addon.self, L"screen\tid=auto\ttitle=Android Auto\ticon=androidauto\tnav=1\town=1");
    VhapSend(s_addon.vh, s_addon.self, L"window\tscreen=auto\thwnd=%08X", (unsigned)(UINT_PTR)s_own);
    VhapSend(s_addon.vh, s_addon.self, L"subscribe\twhat=gps,car,night,keys,bt");   // (keys: the wheel's, while our screen is in front)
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

static bool SplashStart();
static void AaHold(bool on);

// The UI thread's step now (2026-11-18: the window hung once after "экран убран" and the session never closed - the
// watchdog below logs where it stands when it stops answering).
static volatile UINT           s_uiMsg;
static const wchar_t* volatile s_uiStep = L"";
static wchar_t                 s_uiCmd[16];   // VestaHome's command being taken (the step; HU 26.11: an empty one)

// The session's video on our screen; the phone told to send (a key frame first). While the splash is up (shown
// again by VestaHome's icon: tester 2026-11-19 - the video started under the question, its key frame never came -
// a black screen) the splash stays.
static volatile bool s_cpcVideo;   // the Carlinkit adapter's video on our screen (the probe; the UI's thread writes it)

static volatile bool  s_shown;    // our screen open (Android Auto over Wi-Fi waits for it)
static volatile DWORD s_awayAt;   // it was put away, or a session over Wi-Fi lost (GetTickCount | 1; 0 never)
// VestaHome's "bt.pair on=1" (the user 2026-12-24: a phone keeps the services seen at its pairing - paired without
// Android Auto's, it never called): the service shown while a phone is being paired, its calls not answered
static volatile bool s_pairing;

static void ScreenAway()   // (a moment later the wireless start is let go: aawl.h AawlWanted)
{
    if (s_shown)
        s_awayAt = GetTickCount() | 1;
    s_shown = false;
}

static volatile bool s_wifiWant;   // the choice "По Wi-Fi" (the UI's thread writes it), else by cable
static void CableTell()   // by cable: VestaHome's driver for the phone on (it was found switched off - HU 2026-12-26)
{
    if (!s_wifiWant)
        VhapSend(s_addon.vh, s_addon.self, L"phone.usb\ton=1");
}

static void ShowVideo()
{
    if (s_cpcVideo) {   // (a phone's session first: the adapter's video gives way)
        s_cpcVideo = s_aaLive = false;
        FeedStop();
    }
    if (s_aaLive || !s_session || s_splash != SPLASH_NONE || SplashStart())
        return;
    wchar_t why[120] = L"";
    s_uiStep = L"ShowVideo: FeedStart";
    AaVideoAgain(s_aa);   // (the decoder starts anew: the codec's set before its first frame - HU 18.11, black screen)
    s_aaLive = FeedStart(FEED_LIVE, s_video, L"", why, 120);
    s_uiStep = L"ShowVideo";
    if (!s_aaLive)
        Log(L"AA: видео не запустилось: %s", why);
    ShowWindow(s_video, SW_SHOW);
    // a key frame: the focus taken and given again - "given" alone, the phone holding it still (its frames went
    // nowhere under the splash), sends none; the first time the session's own set-up gives the focus
    if (s_refocus || s_aa->frames > 0) {
        AaSendFocus(s_aa, false);
        AaSendFocus(s_aa, true);
        Log(L"AA: экран показан - телефону: ключевой кадр");
    }
    s_refocus = true;
}

static bool s_leaving;   // AA's own exit: the session ends (AaToCar .. AaScreen(false))

static void HideVideo()   // our screen away (MUTE twice, "screen.close"): the overlay goes (it stays over all
{                         // otherwise), the session stays - the phone told it may stop
    if (!s_aaLive)
        return;
    s_aaLive = s_cpcVideo = false;
    s_uiStep = L"HideVideo: FeedStop";
    FeedStop();
    s_uiStep = L"HideVideo";
    ShowWindow(s_video, SW_HIDE);
    if (s_session)
        AaSendFocus(s_aa, false);
    Log(s_leaving ? L"AA: экран убран" : L"AA: экран убран, сеанс держится (значок Android Auto вернёт)");
}

static bool s_keyFound;   // a key's file is there (the reason on the splash)

static void SupportCheck()   // at the start
{
    s_support = LicenseUnitLevel(s_unit, &s_keyFound) >= LICENSE_SUPPORTER;   // (a subscriber's key or a co-author's)
    Log(L"AA: ID ГУ %s, ключ поддержки %s", s_unit, s_support ? L"есть" : s_keyFound ? L"не подходит" : L"нет");
}

static void SplashStop()   // its timer and look gone (the screen hidden, the session over)
{
    if (s_splash == SPLASH_NONE)
        return;
    s_splash = SPLASH_NONE;
    KillTimer(s_own, TIMER_SPLASH);
    InvalidateRect(s_own, NULL, FALSE);
}

// Once a session, before its video: none with the support license; the phone's frames meanwhile go nowhere
static bool SplashStart()
{
    if (s_splashShown)
        return false;
    s_splashShown = true;
    if (!s_support)
        SupportCheck();   // (the unit's ID - the MCU's machine ID - in the MCU ring a few seconds after VestaHome's
                          // start; or the key put there meanwhile)
    s_splash = SplashFor(s_support, s_speed);
    if (s_splash == SPLASH_NONE)
        return false;
    s_splashAt = GetTickCount();
    s_meme = s_splashAt / 7;
    SetTimer(s_own, TIMER_SPLASH, 500, NULL);
    InvalidateRect(s_own, NULL, FALSE);
    Log(L"AA: заставка поддержки (%s, скорость %d)", s_splash == SPLASH_TIMED ? L"в движении, 5 с" : L"вопрос", s_speed);
    return true;
}

static void SplashEnd(bool go)   // OK / its time out: the phone's screen; Cancel: back to VestaHome (the session stays)
{
    SplashStop();
    Log(L"AA: заставка - %s", go ? L"дальше" : L"отмена");
    if (!go) {
        ShowWindow(s_own, SW_HIDE);
        VhapSend(s_addon.vh, s_addon.self, L"back");
        return;
    }
    ShowVideo();   // (its frames went nowhere meanwhile: ShowVideo asks for a key frame)
}

static void Receive(const wchar_t* cmd)
{
    wchar_t v[24];
    wcsncpy(s_uiCmd, cmd, 15);   // (to its tab: the command's name)
    s_uiCmd[15] = 0;
    wchar_t* tab = wcschr(s_uiCmd, L'\t');
    if (tab)
        *tab = 0;
    s_uiStep = s_uiCmd;
    if (!wcsncmp(cmd, L"welcome", 7)) {
        Declare();
    } else if (!wcsncmp(cmd, L"gps", 3) && s_session && VhapField(cmd, L"fix", v, 4) && v[0] == L'1') {
        wchar_t la[24], lo[24], sp[8] = L"0", co[8] = L"0";   // the car's GPS to the phone (its navigation)
        VhapField(cmd, L"speed", sp, 8);
        VhapField(cmd, L"course", co, 8);
        s_speed = _wtoi(sp);
        if (VhapField(cmd, L"lat", la, 24) && VhapField(cmd, L"lon", lo, 24))
            AaSendLocation(s_aa, wcstod(la, NULL), wcstod(lo, NULL), s_speed, _wtoi(co));
    } else if (!wcsncmp(cmd, L"bt\t", 3)) {   // (the next session offers Bluetooth with it; the phone: at once)
        wchar_t w[24];
        VhapField(cmd, L"unit", w, 24);
        WideCharToMultiByte(CP_ACP, 0, w, -1, s_btUnit, sizeof(s_btUnit), NULL, NULL);
        w[0] = 0;
        VhapField(cmd, L"phone", w, 24);
        WideCharToMultiByte(CP_ACP, 0, w, -1, s_btPhone, sizeof(s_btPhone), NULL, NULL);
        if (s_session)
            strcpy(s_aa->btPhone, s_btPhone);
    } else if (!wcsncmp(cmd, L"media.key", 9) && s_session && VhapField(cmd, L"key", v, 8)) {   // VestaHome's widget
        AaSendKey(s_aa, !wcscmp(v, L"prev") ? AA_KEY_PREV : !wcscmp(v, L"next") ? AA_KEY_NEXT : AA_KEY_PLAY_PAUSE);
    } else if (!wcsncmp(cmd, L"nav.tap", 7)) {   // the top bar's turn touched: Android Auto's screen
        VhapSend(s_addon.vh, s_addon.self, L"open\tscreen=auto");
    } else if (!wcsncmp(cmd, L"eq\t", 3)) {   // VestaHome's fine equalizer: the music's gains (vh_eq.inc)
        wchar_t w[120];
        char a[120];
        int g[EQ_BANDS];
        if (VhapField(cmd, L"g", w, 120) && WideCharToMultiByte(CP_ACP, 0, w, -1, a, 120, NULL, NULL) &&
            EqGainsParse(a, g))
            EqChange(&s_eq, g);
    } else if (!wcsncmp(cmd, L"night", 5) && VhapField(cmd, L"value", v, 4)) {
        s_night = v[0] == L'1';   // (kept for the next session: told when the phone starts the sensor)
        if (s_session)
            AaSetNight(s_aa, s_night);
    } else if ((!wcsncmp(cmd, L"gps", 3) || !wcsncmp(cmd, L"car", 3)) && VhapField(cmd, L"speed", v, 8)) {
        s_speed = _wtoi(v);
    } else if (!wcsncmp(cmd, L"aa.hold", 7) && VhapField(cmd, L"on", v, 4)) {   // OSMapsCE in our place (VestaHome asks)
        AaHold(v[0] == L'1');
    } else if (!wcsncmp(cmd, L"bt.pair", 7) && VhapField(cmd, L"on", v, 4)) {
        s_pairing = v[0] == L'1';
    } else if (!wcsncmp(cmd, L"quit", 4)) {
        DestroyWindow(s_addon.self);
    } else if (!wcsncmp(cmd, L"screen.open", 11)) {
        AaHold(false);   // (our screen asked for: Android Auto wanted again)
        HoldCable(true);
        s_shown = true;
        CableTell();
        ShowVideo();
    } else if (!wcsncmp(cmd, L"screen.close", 12)) {
        ScreenAway();
        HideVideo();
        HoldCable(false);
    } else if (!wcsncmp(cmd, L"key\t", 4)) {   // a wheel key while Android Auto is in front (the user 2026-11-17)
        int code = VhapField(cmd, L"code", v, 8) ? _wtoi(v) : -1;
        int st = VhapField(cmd, L"st", v, 8) ? _wtoi(v) : -1;
        int kind = VhapField(cmd, L"kind", v, 8) ? _wtoi(v) : -1;
        int key = AaWheelKey(code, st, kind);
        if (key && s_session) {
            Log(L"AA: кнопка руля 0x%02X -> телефону %d", code, key);
            AaSendKey(s_aa, key);
            s_reply = 2;
        }
    } else if (!wcsncmp(cmd, L"sound.lost", 10)) {   // MODE to another source: the phone pauses its music
        VhapField(cmd, L"src", v, 8);
        Log(L"AA: звук ушёл на источник MCU %s - телефону «фокус потерян»", v);
        if (s_session)
            AaSendAudioLoss(s_aa);
    }
}

static void ExeDir(wchar_t* dir)
{
    DWORD n = GetModuleFileName(NULL, dir, MAX_PATH);
    while (n && dir[n - 1] != L'\\')
        n--;
    dir[n] = 0;
}

static char* ReadPath(const wchar_t* path, int* len)   // a file under 64 KB; malloc'd (a byte more), NULL none
{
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

static char* ReadPem(const wchar_t* name, int* len)   // beside the exe; malloc'd, NULL none
{
    wchar_t path[MAX_PATH];
    ExeDir(path);
    wcscat(path, name);
    return ReadPath(path, len);
}

// ---- Android Auto over Wi-Fi (2026-12-03, aatcp.h): the choice "По кабелю" / "По Wi-Fi" on our screen (kept:
// AAWifi.on beside the exe), working only while our screen is open or the session runs (the user 2026-12-24: at each
// boot the phone connected its Bluetooth unasked; 2026-12-28: it kept calling after the exit too). One press sets all:
// VestaHome's access point and its internet ("wifi.ap all=1"), back as it was after. The
// wireless start (2026-12-08, aawl.h, below): the unit's Bluetooth offers Android Auto's service, the phone told the
// unit's access point joins it and connects. The probe: the phone on the unit's access point (VestaHome's Wi-Fi:
// "Точка доступа") with Android Auto's
// developer "Start head unit server" (TCP 5277), looked for while no phone is on the cable; its session the cable's
// own. Its video's rate logged every 10 s.
enum { WM_AAWIFI = WM_APP + 5, kWifiWaitMs = 700, kRateMs = 10000 };
static const wchar_t* kWifiFlag = L"AAWifi.on";   // beside the exe: the button on (kept across starts)
// VestaHome's "aa.hold on=1" (the user 2026-12-11: OSMapsCE and Android Auto together are slow, the memory shared -
// one of them closed when asked): no session, the phone's Wi-Fi tries left unanswered until "on=0" or our screen
static volatile bool s_held;
static volatile bool s_wifiKick;   // the button pressed: the wireless start begun anew (WlThread)
static volatile bool s_wlUp;       // Android Auto's Bluetooth service shown (WlThread)
static volatile bool s_wifiOn;     // a session runs over Wi-Fi (the session's thread writes it)
static bool WifiActive()   // the wireless start and the looks for the phone
{
    AawlState s = { s_wifiWant, s_held, s_shown, s_wifiOn, s_session && !s_wifiOn,
                    s_awayAt ? GetTickCount() - s_awayAt : ~0ul };
    return AawlWanted(s);
}
static AaRate        s_rate;       // its video (the session's thread)
static volatile int  s_fedPushed, s_fedShown;   // the decoder's numbers since the last rate's line (Stats adds them)
static const RECT    kWire = { 150, 236, 390, 300 }, kWifi = { 410, 236, 650, 300 };
static const wchar_t* kCableLine = L"Подключите телефон кабелем";
static const wchar_t* kWifiLine = L"Жду телефон. Он должен быть сопряжён с ГУ, Wi-Fi на нём включён";
static const wchar_t* kWifiUpLine = L"Включаю точку доступа…";
static const wchar_t* kWifiNoApLine = L"Точка доступа не включилась. Нажмите «По Wi-Fi» ещё раз";
static HANDLE s_wlEv;   // set when a wireless phone's connection is taken (WlGive): the probe's pause cut short

static void SoundLog();   // (the sound's numbers: after s_pcm)

static void RateLog(const AaRate& p)   // the session's thread
{
    int fps, kbps;
    AaRateNumbers(p, &fps, &kbps);
    int pushed = s_fedPushed, shown = s_fedShown;
    s_fedPushed = s_fedShown = 0;
    Log(L"AA Wi-Fi: за %lu мс кадров %d (%d.%d к/с), %d кбит/с, наибольший перерыв %lu мс; декодеру подано %d, "
        L"показано %d (потеряно %d)", p.last - p.start, p.aus, fps / 10, fps % 10, kbps, p.gapMax, pushed, shown,
        pushed - shown);
    SoundLog();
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
    AaRate p;
    if (s_wifiOn && AaRateAdd(&s_rate, GetTickCount(), len, kRateMs, &p))
        RateLog(p);
}

// ---- the sound (2026-11-15, sheet 37: the user "сделай звук"): each channel's PCM into its own waveOut; VestaHome
// told (on the UI's thread) as it starts and stops - the media: the MCU to "media", VestaHome's own players paused
// ("sound"); the speech (navigation prompts): the radio turned down while it speaks ("voice", plugin-api.md 7.2)

static PcmOut s_pcm[AA_CHANNELS];
static PcmGap s_gap;   // the music's pieces: left out by the phone, late

// The music's line beside the video's every 10 s over Wi-Fi (the tester 2026-12-10: the sound late up to 10 s at a
// track's change - is it ours: held for the lead, dropped, or the phone sent nothing)
static void SoundLog()   // the session's thread (the sound's too)
{
    PcmOut& o = s_pcm[AA_CH_MEDIA];
    if (!o.h)
        return;
    PcmStat st;
    PcmTake(&o, &st);
    PcmGap g = PcmGapTake(&s_gap);
    Log(L"AA звук: кусков %d, в очереди %d мс, пауз на запас %d (%lu мс, наибольшая %lu мс)%s, выброшено %d; "
        L"телефон пропустил %d (%d мс), наибольшее ожидание куска %lu мс",
        st.pieces, st.queuedMs, st.holds, st.heldMs, st.heldMax, o.held ? L", сейчас пауза" : L"", st.dropped,
        g.lost, g.lostMs, g.lateMax);
}
static bool   s_speech;   // a prompt's "voice on=1" sent, its "on=0" not yet

// The music at the unit's own rate (2026-11-17, the user: "через АА работает хуже чем через БТ"): the phone's 48 kHz
// turned into 44.1 kHz here (resample.cpp), as VestaHome's player plays, not by the system's crude conversion.
enum { kMediaOut = 44100, kRsFrames = 4096 };
// The sound's lead over Wi-Fi (the tester's log 2026-12-07: the stream's gaps mostly 0.1-0.5 s, up to 0.73 s; VHC27
// 2026-12-25: 0.6 s ran dry 27 times in an hour)
enum { kWifiLeadMs = 800 };
static Resampler s_rs;
static bool      s_rsReady;
static short     s_rsOut[(kRsFrames + 64) * 2];

static void MediaPlay(PcmOut& o, const u8* pcm, int len)
{
    if (!s_rsReady) {
        ResampleInit(&s_rs, 48000, kMediaOut);
        s_rsReady = true;
    }
    const short* in = (const short*)pcm;
    for (int frames = len / 4; frames > 0;) {
        int n = frames < kRsFrames ? frames : kRsFrames;
        int made = Resample(&s_rs, in, n, s_rsOut, kRsFrames + 64);
        EqRun(&s_eq, s_rsOut, made);
        if (made)
            PcmPlay(&o, (const BYTE*)s_rsOut, made * 4);
        in += n * 2;
        frames -= n;
    }
}

static void OnSound(void*, int ch, int event, const u8* pcm, int len)
{
    PcmOut& o = s_pcm[ch];
    bool media = ch == AA_CH_MEDIA;
    if (event != AA_SOUND_DATA) {
        if (media && event == AA_SOUND_START)
            s_rsReady = false, PcmGapInit(&s_gap);   // (a new stream: no tail of the last)
        if (event == AA_SOUND_STOP)
            PcmFlush(&o);   // (a tail held for the lead: played)
        PostMessage(s_addon.self, WM_AASOUND, ch, event == AA_SOUND_START);
        return;
    }
    if (!o.h && !PcmOpen(&o, media ? kMediaOut : 16000, media ? 2 : 1)) {
        Log(L"AA: звук канала %d - waveOut не открылся", ch);
        return;
    }
    if (!o.leadMs && s_wifiOn)   // (Wi-Fi's gaps: aasound.h PcmHoldBefore; the cable - played as it comes)
        PcmSetLead(&o, kWifiLeadMs);
    if (media) {
        PcmDropTorn(&o, PcmGapAdd(&s_gap, s_aa->soundTs, (int)((__int64)len * 1000000 / (48000 * 4)), GetTickCount()));
        MediaPlay(o, pcm, len);
    } else
        PcmPlay(&o, pcm, len);
}

// The microphone (2026-11-17, the user: "доделывай голосового помощника"): while the phone keeps it open (its
// assistant listens) the unit's waveIn, 16 kHz mono 16-bit (Google's guide: frames of 2048 samples, no noise
// reduction, no AGC - the system's plain input), goes to the phone. No input device: logged, the assistant stays deaf.
// 8 buffers of 128 ms: a second of room while the session's thread holds the cable.
enum { WM_AAMIC = WM_APP + 4, kMicBufs = 8, kMicBytes = 4096, kMicRecMax = 60 * 32000 };
static HWAVEIN  s_micIn;
static WAVEHDR  s_micHdr[kMicBufs];
static char     s_micMem[kMicBufs][kMicBytes];
static HANDLE   s_micEv, s_micThread;
static volatile bool s_micOn;
static UINT     s_micDev;      // the device opened (aasound.h MicDevice)
static bool     s_micHeard;    // the first frame's level logged
static int      s_micNext;     // the buffer waveIn fills first: they come back in the order they were added
static int      s_micLow, s_micHigh, s_micFrames;   // the frames' levels this time (the log at the close)
// The record of what went to the phone (2026-11-20, the user's log: the assistant listened 44 s and heard nothing):
// VestaLogs\AAmic.wav, only with "Журналы" on, the last time the microphone opened, up to a minute.
static HANDLE   s_micRec = INVALID_HANDLE_VALUE;
static DWORD    s_micRecBytes;

static void OnMic(void*, bool open)   // the session's thread
{
    PostMessage(s_addon.self, WM_AAMIC, open ? 1 : 0, 0);
}

static void MicRecOpen()
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    if (GetFileAttributes(L"\\SDMMC\\VestaLogs.on") == 0xFFFFFFFF || !LogDir(dir, NULL))
        return;
    _snwprintf(path, MAX_PATH, L"%sAAmic.wav", dir);
    s_micRec = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    BYTE w[kWavHeader];
    DWORD n;
    WavHeader(w, 16000, 1, 0);
    if (s_micRec != INVALID_HANDLE_VALUE)
        WriteFile(s_micRec, w, kWavHeader, &n, NULL);
    s_micRecBytes = 0;
}

static void MicRecClose()   // the header's sizes written
{
    if (s_micRec == INVALID_HANDLE_VALUE)
        return;
    BYTE w[kWavHeader];
    DWORD n;
    WavHeader(w, 16000, 1, s_micRecBytes);
    SetFilePointer(s_micRec, 0, NULL, FILE_BEGIN);
    WriteFile(s_micRec, w, kWavHeader, &n, NULL);
    CloseHandle(s_micRec);
    s_micRec = INVALID_HANDLE_VALUE;
    Log(L"AA: микрофон записан в AAmic.wav: %u с", (unsigned)(s_micRecBytes / 32000));
}

static void MicFrame(const BYTE* pcm, int len)   // the microphone's thread
{
    int level = PcmLevel(pcm, len);
    if (!s_micHeard) {   // (sheet 41: the phone got silence - what the input gives)
        s_micHeard = true;
        Log(L"AA: микрофон: первый кадр, уровень %d", level);
    }
    s_micLow = s_micFrames && s_micLow < level ? s_micLow : level;
    s_micHigh = s_micHigh > level ? s_micHigh : level;
    s_micFrames++;
    DWORD n;
    if (s_micRec != INVALID_HANDLE_VALUE && s_micRecBytes < kMicRecMax && WriteFile(s_micRec, pcm, len, &n, NULL))
        s_micRecBytes += n;
    if (s_session)
        AaSendMic(s_aa, (const u8*)pcm, len, (unsigned __int64)GetTickCount() * 1000);
}

static DWORD WINAPI MicThread(LPVOID)
{
    while (s_micOn) {
        WaitForSingleObject(s_micEv, 500);
        // in their order (it was 0..3 each time: two done at once could go to the phone swapped)
        while (s_micOn && (s_micHdr[s_micNext].dwFlags & WHDR_DONE)) {
            WAVEHDR& h = s_micHdr[s_micNext];
            if (h.dwBytesRecorded)
                MicFrame((const BYTE*)h.lpData, (int)h.dwBytesRecorded);
            h.dwFlags &= ~WHDR_DONE;
            h.dwBytesRecorded = 0;
            waveInAddBuffer(s_micIn, &h, sizeof(h));
            s_micNext = (s_micNext + 1) % kMicBufs;
        }
    }
    return 0;
}

static void MicStop()
{
    if (!s_micIn)
        return;
    s_micOn = false;
    if (s_micThread) {
        SetEvent(s_micEv);
        WaitForSingleObject(s_micThread, 2000);
        CloseHandle(s_micThread);
        s_micThread = NULL;
    }
    waveInReset(s_micIn);
    for (int i = 0; i < kMicBufs; i++)
        waveInUnprepareHeader(s_micIn, &s_micHdr[i], sizeof(WAVEHDR));
    waveInClose(s_micIn);
    s_micIn = NULL;
    MicRecClose();
    Log(L"AA: микрофон ГУ закрыт: кадров %d, уровень от %d до %d", s_micFrames, s_micLow, s_micHigh);
}

static void MicStart()
{
    if (s_micIn)
        return;
    UINT devs = waveInGetNumDevs();
    for (UINT d = 0; d < devs; d++) {   // which input is which (the log of 2026-11-20: 5 of them, names unknown)
        WAVEINCAPS c;
        if (waveInGetDevCaps(d, &c, sizeof(c)) == MMSYSERR_NOERROR)
            Log(L"AA: устройство записи %u: «%s», форматы 0x%X, каналов %u", d, c.szPname, c.dwFormats, c.wChannels);
    }
    WAVEFORMATEX wf;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = 16000;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 2;
    wf.nAvgBytesPerSec = 32000;
    if (!s_micEv)
        s_micEv = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_micDev = MicDevice(devs);
    MMRESULT r = devs ? waveInOpen(&s_micIn, s_micDev, &wf, (DWORD_PTR)s_micEv, 0, CALLBACK_EVENT) : MMSYSERR_NODRIVER;
    if (r != MMSYSERR_NOERROR && s_micDev != WAVE_MAPPER) {   // device 1 refused the format: the system's choice
        s_micDev = WAVE_MAPPER;
        r = waveInOpen(&s_micIn, WAVE_MAPPER, &wf, (DWORD_PTR)s_micEv, 0, CALLBACK_EVENT);
    }
    if (r != MMSYSERR_NOERROR) {
        s_micIn = NULL;
        Log(L"AA: микрофон ГУ не открылся (устройств записи %u, ошибка %u) - помощник не слышит", devs, (unsigned)r);
        return;
    }
    for (int i = 0; i < kMicBufs; i++) {
        memset(&s_micHdr[i], 0, sizeof(WAVEHDR));
        s_micHdr[i].lpData = s_micMem[i];
        s_micHdr[i].dwBufferLength = kMicBytes;
        waveInPrepareHeader(s_micIn, &s_micHdr[i], sizeof(WAVEHDR));
        waveInAddBuffer(s_micIn, &s_micHdr[i], sizeof(WAVEHDR));
    }
    s_micNext = 0;
    s_micFrames = s_micLow = s_micHigh = 0;
    MicRecOpen();
    s_micOn = true;
    s_micHeard = false;
    s_micThread = CreateThread(NULL, 0, MicThread, NULL, 0, NULL);
    waveInStart(s_micIn);
    if (s_micDev == WAVE_MAPPER)
        Log(L"AA: микрофон ГУ открыт (устройств записи %u, по выбору системы): 16 кГц моно - телефону", devs);
    else
        Log(L"AA: микрофон ГУ открыт (устройство %u из %u): 16 кГц моно - телефону", s_micDev, devs);
}

static void SoundTell(int ch, bool on)   // the UI's thread
{
    if (ch == AA_CH_MEDIA && on)
        VhapSend(s_addon.vh, s_addon.self, L"sound\ton=1");
    else if (ch == AA_CH_SPEECH && on != s_speech)
        s_speech = on, VhapSend(s_addon.vh, s_addon.self, L"voice\ton=%d", on ? 1 : 0);
    Log(L"AA: звук канала %d - %s", ch, on ? L"начался" : L"кончился");
}

static void SoundOff()   // the session over: the players closed, a prompt's radio back, the microphone off
{
    MicStop();
    VhapSend(s_addon.vh, s_addon.self, L"sound\ton=0");   // (no music of ours now: "Занято Android Auto" goes)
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

// AA's "exit" (the user 17.11: a black screen until the cable out or MUTE twice): the phone gave the screen to the
// car - VestaHome comes back, the session stays (the Android Auto icon shows it again).
static void OnNative(void*)
{
    PostMessage(s_addon.self, WM_AA, 2, 0);   // (the UI's thread)
}

static void NavOff();

// AA's own exit (the phone gives its screen to the car): the session ends (the user 2026-11-19, sheet 41: it only
// hid, the cable stayed Android Auto's and the phone's USB tethering could not start until VestaAuto was killed) -
// the phone told goodbye, the session stops on its answer or after kByeMs; the cable is freed when it ends
// (AaScreen), VestaHome's Android Auto icon starts it again.
static void AaToCar()
{
    NavOff();   // (the turn left in VestaHome's top bar)
    if (s_session) {
        s_leaving = true;
        AaSendBye(s_aa);
        SetTimer(s_addon.self, TIMER_BYE, kByeMs, NULL);
        Log(L"AA: выход из Android Auto - сеанс закрывается, кабель освободится");
    }
    if (!IsWindowVisible(s_own))
        return;
    HideVideo();
    SplashStop();
    ShowWindow(s_own, SW_HIDE);
    VhapSend(s_addon.vh, s_addon.self, L"back");
}

// Held (aa.hold): the session told goodbye as by AA's own exit, the wireless service down until let go
static void AaHold(bool on)
{
    if (on == s_held)
        return;
    s_held = on;
    Log(on ? L"AA: VestaHome закрыл Android Auto на время OSM карт - сеанс закрывается, телефон не принимаю"
           : L"AA: Android Auto снова принимает телефон");
    if (on)
        AaToCar();
    SetEvent(s_wlEv);   // (the Wi-Fi look's wait cut short)
}

// What the phone tells besides its screen (2026-11-17): its navigation's next turn to VestaHome's top bar ("nav", as
// OSMapsCE's), what plays and its calls to the log. The session's thread copies, the UI's thread acts.
enum { WM_AAINFO = WM_APP + 3 };
static void OnInfo(void*, const AaInfo& in)
{
    int art = in.blob && in.blobLen > 0 && in.blobLen <= 262144 ? in.blobLen : 0;   // (its cover with it)
    AaInfo* c = (AaInfo*)malloc(sizeof(AaInfo) + art);
    if (!c)
        return;
    *c = in;
    c->blob = art ? (const u8*)(c + 1) : NULL;
    c->blobLen = art;
    if (art)
        memcpy(c + 1, in.blob, art);
    if (!PostMessage(s_addon.self, WM_AAINFO, 0, (LPARAM)c))
        free(c);
}

static void Utf8W(const char* s, wchar_t* w, int cap)
{
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap) <= 0)
        w[0] = 0;
    w[cap - 1] = 0;
}

static VNav s_nav;   // the turn told to VestaHome last
static int  s_navTurn, s_navDistM, s_navDispE3, s_navUnit;
static wchar_t s_navRoad[64];

static void NavTell()
{
    VNav n;
    memset(&n, 0, sizeof(n));
    n.on = true;
    n.turn = s_navTurn;
    AaDistText(s_navDistM, s_navDispE3, s_navUnit, n.dist, 16);
    wcsncpy(n.street, s_navRoad, 63);
    if (!memcmp(&n, &s_nav, sizeof(n)))
        return;
    s_nav = n;
    wchar_t cmd[200];
    VNavFormat(n, cmd, 200);
    VhapSend(s_addon.vh, s_addon.self, L"%s", cmd);
}

static void NavOff()
{
    if (!s_nav.on)
        return;
    memset(&s_nav, 0, sizeof(s_nav));
    VhapSend(s_addon.vh, s_addon.self, L"nav\ton=0");
}

// What plays (2026-11-17, the user: "доделывай музыку"): to VestaHome's "now playing" ("playing", plugin-api.md 7.3);
// the cover a file in \Temp (RAM, not the flash), named by its CRC - a new cover, a new name.
static wchar_t s_plTitle[96], s_plArtist[96], s_plAlbum[96], s_plApp[32], s_plArt[MAX_PATH];
static int     s_plState = 1, s_plPos, s_plLen;

static unsigned long ArtCrc(const u8* d, int n)
{
    unsigned long c = 0xFFFFFFFFUL;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = c & 1 ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
    }
    return ~c;
}

static void ArtSave(const u8* d, int n)
{
    if (!d || n < 4) {
        if (s_plArt[0])
            DeleteFile(s_plArt);
        s_plArt[0] = 0;
        return;
    }
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"\\Temp\\VestaAuto_art_%08lX.%s", ArtCrc(d, n), d[0] == 0x89 ? L"png" : L"jpg");
    path[MAX_PATH - 1] = 0;
    if (!wcscmp(path, s_plArt))
        return;
    CreateDirectory(L"\\Temp", NULL);
    HANDLE f = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD put = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, d, n, &put, NULL) && (int)put == n;
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
    if (s_plArt[0])
        DeleteFile(s_plArt);
    wcscpy(s_plArt, ok ? path : L"");
}

static void PlayingTell()
{
    VhapSend(s_addon.vh, s_addon.self, L"playing\tstate=%s\ttitle=%s\tartist=%s\talbum=%s\tapp=%s\tpos=%d\tlen=%d\tart=%s",
             s_plState == 2 ? L"play" : s_plState == 3 ? L"pause" : L"stop", s_plTitle, s_plArtist, s_plAlbum, s_plApp,
             s_plPos, s_plLen, s_plArt);
}

static void TakeInfo(const AaInfo& in)
{
    wchar_t a[128], b[128], c[128];
    Utf8W(in.text[0], a, 128);
    Utf8W(in.text[1], b, 128);
    Utf8W(in.text[2], c, 128);
    switch (in.kind) {
    case AA_INFO_NAV_STATUS:
        Log(L"AA: навигация телефона: %s", in.a == 1 ? L"ведёт" : in.a == 3 ? L"перестраивает" : L"не ведёт");
        if (in.a != 1 && in.a != 3)
            NavOff();
        break;
    case AA_INFO_NAV_TURN:
        s_navTurn = AaTurnDegrees(in.a, in.b, in.c);
        wcsncpy(s_navRoad, a, 63);
        s_navRoad[63] = 0;
        NavTell();
        break;
    case AA_INFO_NAV_DIST:
        s_navDistM = in.a, s_navDispE3 = in.c, s_navUnit = in.d;
        NavTell();
        break;
    case AA_INFO_PLAY_STATE:
        if (in.a != s_plState || wcscmp(a, s_plApp))
            Log(L"AA: играет: %s, %s, %d с", a, in.a == 2 ? L"идёт" : in.a == 3 ? L"пауза" : L"стоп", in.b);
        s_plState = in.a;
        s_plPos = in.b;
        wcsncpy(s_plApp, a, 31);
        s_plApp[31] = 0;
        PlayingTell();
        break;
    case AA_INFO_PLAY_META:
        Log(L"AA: трек: %s - %s (%s), %d с, обложка %d Б", b, a, c, in.a, in.blobLen);
        wcsncpy(s_plTitle, a, 95);
        wcsncpy(s_plArtist, b, 95);
        wcsncpy(s_plAlbum, c, 95);
        s_plTitle[95] = s_plArtist[95] = s_plAlbum[95] = 0;
        s_plLen = in.a;
        s_plPos = 0;
        ArtSave(in.blob, in.blobLen);
        PlayingTell();
        break;
    case AA_INFO_PHONE:
        // (no number, no name: the testers send these logs - the user 25.11)
        Log(L"AA: звонки телефона: %d, первый - состояние %d", in.b, in.a);
        break;
    case AA_INFO_VOICE:
        Log(L"AA: голосовой помощник %s", in.a == 1 ? L"слушает" : L"закончил");
        break;
    }
}

// The session's thread to the UI's: SendMessage, but at most 10 s - a hung window must not keep the session from closing
// (HU 18.11: it never logged "телефон отключён", the phone stayed "connected"). SendMessageTimeout looked up at run time.
typedef LRESULT (WINAPI* SendTimeoutFn)(HWND, UINT, WPARAM, LPARAM, UINT, UINT, PDWORD_PTR);
static SendTimeoutFn SendTimeout()
{
#ifdef UNDER_CE
    static SendTimeoutFn f = (SendTimeoutFn)GetProcAddress(GetModuleHandle(L"coredll.dll"), L"SendMessageTimeout");
#else
    static SendTimeoutFn f = (SendTimeoutFn)GetProcAddress(GetModuleHandle(L"user32.dll"), "SendMessageTimeoutW");
#endif
    return f;
}

static void UiSend(UINT msg, WPARAM wp)
{
    SendTimeoutFn f = SendTimeout();
    DWORD_PTR r = 0;
    if (!f) {
        SendMessage(s_addon.self, msg, wp, 0);
        return;
    }
    if (!f(s_addon.self, msg, wp, 0, SMTO_NORMAL, 10000, &r))
        Log(L"AA: окно не ответило за 10 с (сообщение %04X, шаг «%s») - сеанс дальше без него", (unsigned)s_uiMsg,
            s_uiStep);
}

// Every 2 s: the window asked (WM_NULL, 5 s); no answer - logged once a hang, with its message and step.
static DWORD WINAPI UiWatch(LPVOID)
{
    bool told = false;
    for (;;) {
        Sleep(2000);
        SendTimeoutFn f = SendTimeout();
        DWORD_PTR r = 0;
        if (!f || !s_addon.self)
            continue;
        bool ok = f(s_addon.self, WM_NULL, 0, 0, SMTO_NORMAL, 5000, &r) != 0;
        if (!ok && !told)
            Log(L"AA: окно не отвечает 5 с: сообщение %04X, шаг «%s»", (unsigned)s_uiMsg, s_uiStep);
        if (ok && told)
            Log(L"AA: окно снова отвечает");
        told = !ok;
    }
    return 0;
}

static void WaitGone(HANDLE h)   // a session refused: the phone keeps its old one until the cable is out (bench 13.11)
{
    static u8 junk[16384];
    while (AoaRead(h, junk, sizeof(junk)) >= 0)
        ;
}

static char* IniRead()   // VestaAuto.ini beside the exe, zero-ended (to be freed); NULL - none
{
    int len = 0;
    char* d = ReadPem(L"VestaAuto.ini", &len);
    if (d)
        d[len] = 0;
    return d;
}

static int IniPixelAspect()   // the unit's pixel told to the phone: on unless VestaAuto.ini has "pixel_aspect=0"
{
    char* d = IniRead();
    int v = AaIniPixelAspect(d);
    free(d);
    if (!v)
        Log(L"AA: pixel_aspect=0 в VestaAuto.ini - форма пикселя ГУ телефону не сказана");
    return v;
}

static void Session(const AaLink& link, bool cable)   // cable: AOA1: (a refused session waited out)
{
    s_aa->byeDone = s_aa->silent = false;   // (no certificate: AaOpen, which clears them, is not called)
    int cl = 0, kl = 0;
    char* cert = ReadPem(L"hu_cert.pem", &cl);
    char* key = ReadPem(L"hu_key.pem", &kl);
    if (!cert || !key || !AaOpen(s_aa, link, OnVideo, NULL, Log, cert, cl, key, kl)) {
        if (!s_noCert)
            Log(L"AA: нет hu_cert.pem / hu_key.pem рядом с VestaAuto.exe (или они не читаются)");
        s_noCert = true;
    } else {
        s_aa->sound = OnSound;
        s_aa->native = OnNative;
        s_aa->night = s_night;
        s_aa->info = OnInfo;
        s_aa->mic = OnMic;
        strcpy(s_aa->btAddr, s_btUnit);    // (the services are offered at the session's start)
        s_aa->pixelAspectE4 = IniPixelAspect();
        strcpy(s_aa->btPhone, s_btPhone);
        if (!s_btUnit[0])
            Log(L"AA: адреса Bluetooth ГУ нет (ещё не известен или Bluetooth отдан OBD-адаптеру) - "
                L"служба Bluetooth не предложена");
        DWORD seed[4] = { GetTickCount(), (DWORD)(UINT_PTR)link.ctx, GetCurrentThreadId(), (DWORD)(UINT_PTR)&seed };
        if (AaConnect(s_aa, seed, sizeof(seed))) {
            UiSend(WM_AA, 1);   // (the UI's thread: GStreamer and the windows)
            AaRun(s_aa);
            UiSend(WM_AA, 0);
        }
        AaClose(s_aa);
    }
    free(cert);
    free(key);
    // said goodbye: the phone leaves the accessory mode itself; no answer to the version (sheet 41: the phone switched
    // the moment it came, then 2 min waiting for the cable out) - tried again in a second; refused - its old session
    // is waited out (the cable out)
    if (s_aa->silent)
        Log(L"AA: попробую снова через 1 с");
    else if (!s_aa->byeDone && cable)
        WaitGone((HANDLE)link.ctx);
}

static void WifiLine(const wchar_t* line)   // our screen's line (a literal: the UI's thread takes it later)
{
    PostMessage(s_addon.self, WM_AAWIFI, (WPARAM)line, 0);
}

// VestaHome's network for the wireless start: its access point up whatever its settings, the internet by the BT modem
// while the session runs (link=1); off - all as it was, a minute later (now: at once)
static void NetTell(bool on, bool now = false)
{
    if (on)
        VhapSend(s_addon.vh, s_addon.self, L"wifi.ap\ton=1\tall=1\tlink=%d", s_wifiOn ? 1 : 0);
    else
        VhapSend(s_addon.vh, s_addon.self, L"wifi.ap\ton=0\tnow=%d", now ? 1 : 0);
}

static void NetApAnew()   // a phone gone without a goodbye is refused by the access point: raised anew (AawlApAnew)
{
    Log(L"AA BT: прошу VestaHome поднять точку доступа заново");
    VhapSend(s_addon.vh, s_addon.self, L"wifi.ap\ton=1\tall=1\tlink=0\tanew=1");
}

static bool WlWaiting();

// AaTcpRead, but over as soon as the phone has connected anew: it left this session, whose socket would tell so only
// when the system gives it up (the user 2026-12-30: 15 s of a frozen picture, the new connection waiting)
static int WlRead(void* t, u8* buf, int cap)
{
    if (!WlWaiting())
        return AaTcpRead(t, buf, cap);
    Log(L"AA: телефон подключился заново - старый сеанс закрываю");
    return -1;
}

static void TcpSession(AaTcp* t)   // a phone found / taken over Wi-Fi: its session (the cable's own), the rate logged
{
    WifiLine(L"Подключаюсь к телефону…");
    AaLink link = { t, WlRead, AaTcpWrite };
    memset(&s_rate, 0, sizeof(s_rate));
    s_fedPushed = s_fedShown = 0;
    s_wifiOn = true;
    NetTell(true);
    Session(link, false);
    s_wifiOn = false;
    NetTell(true);
    AaTcpClose(t);
}

static AaIp IniIp()   // the phone's address by hand: VestaAuto.ini beside the exe, "wifi_ip=192.168.1.150"
{
    char* d = IniRead();
    AaIp ip = d ? AaIniIp(d, "wifi_ip") : 0;
    free(d);
    return ip;
}

static void WifiLogLooked(const AaIp* list, int known, int n, int arpN, AaIp own, DWORD ms)   // where it looked
{
    char a[16], o[16];
    wchar_t s[200] = L"";
    for (int i = 0; i < known && i < 8; i++) {   // (the address by hand and the ARP table's: IP only, no MACs)
        AaIpText(list[i], a);
        _snwprintf(s + wcslen(s), 199 - wcslen(s), L" %S", a);
    }
    AaIpText(own, o);
    Log(L"AA Wi-Fi: телефона нет на порту %d (точка ГУ %S; адресов проверено %d за %lu мс; ARP %d, "
        L"известные:%s)", AA_WIFI_PORT, o, n, ms, arpN, known ? s : L" нет");
}

// One look for the phone on the access point's net; found - its session (the cable's own), then a pause
static void WifiTry()
{
    static int s_misses;   // looks without the phone in a row (the log: the first, then every 12th - a minute)
    AaIp own, mask, arp[128], list[AA_WIFI_MAX], manual = IniIp();
    int from, to, arpN = AaArpTable(arp, 128);
    AaWifiNet(&own, &mask, &from, &to);
    arpN = arpN < 0 ? 0 : arpN;
    if (s_wlUp)      // (the phone calls over Bluetooth: the net's hundred addresses not tried every 8 s - with a phone
        to = from - 1;   // gone from the access point the unit lost 8 MB a minute to them, HU 2026-12-30)
    int known = AaWifiCandidates(manual, arp, arpN, own, mask, 1, 0, list, AA_WIFI_MAX);
    int n = AaWifiCandidates(manual, arp, arpN, own, mask, from, to, list, AA_WIFI_MAX);
    AaTcp t = { ~0u, 1000 };   // (a read's second with nothing, as AOA1:)
    DWORD t0 = GetTickCount();
    int i = AaTcpStart() ? AaTcpFind(&t, list, n, AA_WIFI_PORT, AA_TCP_BATCH, kWifiWaitMs) : -1;
    if (i < 0) {
        if (s_misses++ % 12 == 0)
            WifiLogLooked(list, known, n, arpN, own, GetTickCount() - t0);
        WaitForSingleObject(s_wlEv, 3000);
        return;
    }
    s_misses = 0;
    char a[16];
    AaIpText(list[i], a);
    Log(L"AA Wi-Fi: телефон %S:%d отозвался за %lu мс (адрес %d из %d) - сеанс", a, AA_WIFI_PORT,
        GetTickCount() - t0, i + 1, n);
    TcpSession(&t);
    Sleep(2000);   // (the phone's server a moment to listen again)
}

// ---- wireless Android Auto (2026-12-08, the user: "добавляй бт для АА"; aawl.h, aabt.h): with the button on, the
// unit's Bluetooth offers Android Auto's service; a paired phone opens RFCOMM to it and is told the unit's access point
// (VestaHome's "Точка доступа": its name and password from VestaHome.ini, its MAC, the unit's address there); it joins
// it and connects over TCP 5288 - the connection taken here, its session run by the cable's thread (one session at a
// time). NOT YET SEEN ON THE UNIT: each step logged ("AA BT: ...").
enum { kWlReadMs = 500, kWlRetryMs = 30000 };
static CRITICAL_SECTION s_wlCs;
static AaTcp            s_wlPhone = { ~0u, 1000 };   // a phone's connection taken, waiting for the cable's thread

static bool WlWaiting()
{
    return s_wlPhone.sock != ~0u;
}

static bool WlTake(AaTcp* t)   // the cable's thread: the waiting phone's connection, if there is one
{
    EnterCriticalSection(&s_wlCs);
    *t = s_wlPhone;
    s_wlPhone.sock = ~0u;
    LeaveCriticalSection(&s_wlCs);
    return t->sock != ~0u;
}

static void WlGive(unsigned int listener)   // a phone's connection taken (none waiting yet) for the cable's thread
{
    AaTcp t = { ~0u, 1000 };   // (a read's second with nothing, as AOA1:)
    if (s_held || s_wlPhone.sock != ~0u || !AaTcpAccept(listener, &t, 0))
        return;
    Log(L"AA BT: телефон подключился по TCP %d - сеанс", AAWL_PORT);
    EnterCriticalSection(&s_wlCs);
    s_wlPhone = t;
    LeaveCriticalSection(&s_wlCs);
    SetEvent(s_wlEv);
}

static void WlNet(AawlNet* net)   // what the phone is told (the password never logged)
{
    memset(net, 0, sizeof(*net));
    AaIp own, mask;
    int from, to, len = 0;
    AaWifiNet(&own, &mask, &from, &to);
    AaIpText(own, net->ip);
    net->port = AAWL_PORT;
    u8 mac[6];
    if (AaAdapterMac(own, mac))
        AawlMacText(mac, net->bssid);
    wchar_t vh[MAX_PATH], path[MAX_PATH];
    char* ini = NULL;
    if (VThemeFindVh(vh)) {
        _snwprintf(path, MAX_PATH, L"%sVestaHome.ini", vh);
        path[MAX_PATH - 1] = 0;
        ini = ReadPath(path, &len);
    }
    if (ini)
        ini[len] = 0;
    bool keyed = ini && AawlApConf(ini, net->ssid, net->key);
    free(ini);
    wchar_t bssid[40] = L"не найден: точка ГУ выключена?";
    if (net->bssid[0])
        _snwprintf(bssid, 39, L"%S", net->bssid);
    Log(L"AA BT: сообщаю телефону точку ГУ \"%S\" (BSSID %s), адрес ГУ %S:%d%s", net->ssid, bssid, net->ip,
        net->port, keyed ? L"" : L" - НЕТ ПАРОЛЯ ТОЧКИ в VestaHome.ini");
}

static void WlSend(const AaBuf& b)
{
    if (b.n && !AaBtWrite(b.p, b.n))
        Log(L"AA BT: не отправлено телефону (%d байт)", b.n);
}

static void WlNoteLog(const AawlNote& n)
{
    if (n.id == AAWL_INFO_REQUEST)
        Log(L"AA BT: телефон спросил сеть - ответил");
    else if (n.id == AAWL_START_RESPONSE)
        Log(L"AA BT: телефон: ответ на старт %d, его адрес %S", n.status, n.ip[0] ? n.ip : "-");
    else if (n.id == AAWL_CONNECT_STATUS)
        Log(L"AA BT: телефон: подключение к точке ГУ - %d (0: есть)", n.status);
    else if (n.id != AAWL_PING_REQUEST)
        Log(L"AA BT: сообщение телефона %d (не ждали)", n.id);
}

// VestaHome's access point waited for - its address on the adapter (AaAdapterMac) - before the service is shown: a
// phone calling while it was not up went away unanswered, and the stack then refused its next calls (HU 2026-12-26).
enum { kWlApWaitMs = 40000, kWlTellMs = 30000 };
static bool WlApWait()
{
    AaIp own, mask;
    int from, to;
    u8 mac[6];
    AaWifiNet(&own, &mask, &from, &to);
    DWORD t0 = GetTickCount();
    bool up;
    while (!(up = AaAdapterMac(own, mac)) && WifiActive() && GetTickCount() - t0 < kWlApWaitMs)
        Sleep(500);
    if (GetTickCount() - t0 >= 1000)
        Log(L"AA BT: точка ГУ %s за %lu мс", up ? L"поднялась" : L"не поднялась", GetTickCount() - t0);
    return up;
}

static int s_wlFails;   // the phone's joins to the access point failed in a row

static bool WlChanOver(bool* ran, DWORD* live)   // our side to close the channel (aawl.h AawlChanOver)
{
    if (s_wifiOn || s_wlPhone.sock != ~0u) {   // (taken, not begun yet: a session too)
        *ran = true;
        s_wlFails = 0;
        *live = GetTickCount();
        return false;
    }
    AawlChan c = { s_wifiKick, WifiActive() || s_pairing, *ran, false, s_aa->byeDone, GetTickCount() - *live };
    return AawlChanOver(c);
}

static void WlChannel(unsigned int listener)   // the phone's channel open: its messages answered while it lasts
{
    static AawlIn in;   // (big: not on the stack)
    static u8     body[AAWL_ROOM];
    u8   room[512], buf[256];
    AaBuf b;
    AawlNet net;
    WlApWait();
    if (!s_wifiOn)
        WifiLine(L"Телефон найден, подключаю его к Wi-Fi…");
    WlNet(&net);
    AaInit(&b, room, sizeof(room));
    AawlStartRequest(&b, net);
    WlSend(b);
    in.n = 0;
    bool ran = false;
    DWORD live = GetTickCount();
    for (int n; (n = AaBtRead(buf, sizeof(buf), kWlReadMs)) >= 0; WlGive(listener)) {
        if (WlChanOver(&ran, &live)) {
            Log(L"AA BT: сеанса больше нет - закрываю канал, телефон позвонит снова");
            AaBtStop();
            if (AawlApAnew(ran && !s_aa->byeDone && WifiActive(), 0))
                NetApAnew();
            Sleep(2000);   // (served at once, the stack refused the next calls: WlThread)
            return;
        }
        if (!AawlPut(&in, buf, n))
            Log(L"AA BT: сообщение телефона длиннее %d байт - отброшено", AAWL_ROOM);
        int id, len;
        while (AawlTake(&in, &id, body, &len)) {
            AawlNote note;
            AaInit(&b, room, sizeof(room));
            AawlAnswer(net, id, body, len, &b, &note);
            WlNoteLog(note);
            if (note.id == AAWL_CONNECT_STATUS && note.status && !s_wifiOn) {
                WifiLine(L"Телефон не подключился к Wi-Fi, пробую ещё раз");
                if (AawlApAnew(false, ++s_wlFails))
                    NetApAnew();
            }
            WlSend(b);
        }
    }
    Log(L"AA BT: телефон закрыл канал");
}

static DWORD WINAPI WlThread(void*)
{
    static AaBtApi api;
    if (!AaBtLoad(&api)) {
        Log(L"AA BT: нет btapi.dll (или в нём нет нужных вызовов) - беспроводной запуск Android Auto не работает");
        return 0;
    }
    AaTcp l = { ~0u, 0 };
    bool up = false, asked = false;   // asked: VestaHome's network ours
    DWORD told = 0;
    for (;;) {
        bool active = WifiActive();
        if (s_wifiKick && active) {
            asked = up = false;
            AaBtStop();
        }
        s_wifiKick = false;
        if (asked && !active)
            NetTell(false, !s_wifiWant);
        if (active && (!asked || GetTickCount() - told >= kWlTellMs)) {   // (told again: VestaHome may have restarted)
            NetTell(true);
            told = GetTickCount();
        }
        if (active && !asked && !s_wifiOn) {
            WifiLine(kWifiUpLine);
            WifiLine(WlApWait() ? kWifiLine : kWifiNoApLine);
        }
        asked = active;
        if (!WifiActive() && !s_pairing) {   // (the button off, our screen not opened yet, or held: the service and the port let go)
            if (up)
                Log(L"AA BT: служба Android Auto снята");
            AaBtStop();
            AaTcpClose(&l);
            up = s_wlUp = false;
            Sleep(1000);
            continue;
        }
        if (!up) {
            if (l.sock == ~0u && AaTcpStart())
                l.sock = AaTcpListen(AAWL_PORT);
            up = l.sock != ~0u && AaBtServe(&api, Log);
            if (!up) {
                s_wlUp = false;
                Log(L"AA BT: служба не поднялась (TCP %d %s) - снова через 30 с", AAWL_PORT,
                    l.sock != ~0u ? L"слушаю" : L"не открыт");
                Sleep(kWlRetryMs);
                continue;
            }
        }
        if (!WifiActive()) {   // (shown for the pairing only)
            Sleep(1000);
            continue;
        }
        s_wlUp = true;
        int r = AaBtWait(1000);
        WlGive(l.sock);   // (the phone back over TCP without the channel: taken too)
        if (r > 0)
            WlChannel(l.sock);
        if (r < 0) {   // (refused, or gone before it opened: served at once the stack refused every next call too, after
            AaBtStop();   // a pause it took them - HU 2026-12-26)
            Sleep(2000);
        }
        if (r != 0)   // (the channel over: served anew)
            up = false;
    }
}

static void WifiFlag(bool on)   // the button's state kept beside the exe
{
    wchar_t path[MAX_PATH];
    ExeDir(path);
    wcscat(path, kWifiFlag);
    if (!on) {
        DeleteFile(path);
        return;
    }
    HANDLE f = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE)
        CloseHandle(f);
}

static bool WifiFlagged()
{
    wchar_t path[MAX_PATH];
    ExeDir(path);
    wcscat(path, kWifiFlag);
    return GetFileAttributes(path) != 0xFFFFFFFF;
}

static void CrashLine(const wchar_t* line)   // where a thread broke (vcrash.h)
{
    Log(L"%s", line);
}

static DWORD WINAPI AaThread(void*)
{
    for (;;) {
        HANDLE h = s_cable ? CreateFile(L"AOA1:", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL)
                           : INVALID_HANDLE_VALUE;
        AaTcp t;
        if (h == INVALID_HANDLE_VALUE) {   // no phone on the cable: over Wi-Fi if the button is on
            if (WlTake(&t))   // (a wireless phone, taken by WlThread)
                TcpSession(&t);
            else if (WifiActive())
                WifiTry();
            else
                Sleep(1000);
            continue;
        }
        Log(L"AA: телефон подключён как Android Auto (AOA1:)");
        AaLink link = { h, AoaRead, AoaWrite };
        Session(link, true);
        CloseHandle(h);
        if (s_aa->silent)   // (the phone given a moment before the next try)
            Sleep(1000);
    }
}

// ---- the Carlinkit adapter (CPC200-CCPA / Autokit, 2026-12-14, step 1 - a probe; the user: "главное — айфон";
// cpcproto.h): VestaTether.dll makes its vendor interface CPB1:. Here its set-up as tools/cpc_probe.py on the PC
// (Android Auto, 800x480 at 30 fps), the heartbeat every 2 s (without it the adapter restarts every ~12 s), the first
// messages of each type and the counts every 10 s logged ("CPC: ..."; names, MACs and the like never - cpcproto's
// CpcSafeText); its video on our screen while it is open and no phone's session runs (no touches, no sound yet).
enum { WM_CPC = WM_APP + 6, kCpcRoom = 512 * 1024, kCpcLogFirst = 3, kCpcStatsMs = 10000 };

struct CpcRun {
    CpcReader rd;
    int       seen[257];   // messages of each type (the last: types past 255)
    int       vbytes, pushed, profile, level;
    bool      fed;         // the decoder fed since a frame with its SPS
    DWORD     beat, stats;
};

static bool CpcSend(HANDLE h, const u8* b, int n)
{
    DWORD put = 0;
    return n > 0 && WriteFile(h, b, (DWORD)n, &put, NULL) && put == (DWORD)n;
}

static unsigned UnixNow()   // (the adapter's clock: BoxSettings' syncTime)
{
    SYSTEMTIME st;
    FILETIME ft;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, &ft);
    unsigned __int64 t = ((unsigned __int64)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000000;
    return (unsigned)(t - 11644473600ui64);
}

static bool CpcInit(HANDLE h)
{
    u8 b[300];
    int n;
    for (int i = 0; (n = CpcInitFrame(i, b, sizeof(b), true, UnixNow())) > 0; i++)
        if (!CpcSend(h, b, n))
            return false;
    return true;
}

static const wchar_t* CpcPhone(const CpcMsg& m, int v)   // Plugged's phone, for the log
{
    if (m.type != CPC_PLUGGED)
        return L"";
    return v == CPC_PHONE_CARPLAY ? L" (CarPlay)" : v == CPC_PHONE_AA ? L" (Android Auto)" : L" (?)";
}

static void CpcLogMsg(const CpcMsg& m, int seen)   // the first few of a type; the phone's coming and going always
{
    bool always = m.type == CPC_PLUGGED || m.type == CPC_UNPLUGGED || m.type == CPC_PHASE || m.type == CPC_COMMAND;
    if (seen > kCpcLogFirst && !always)
        return;
    char t[161];
    int v;
    if (m.type == CPC_VERSION || m.type == CPC_BOX_SETTINGS) {
        CpcSafeText(m.p, m.len, t, sizeof(t));
        Log(L"CPC: тип %02X, %d Б: %S", m.type, m.len, t);
    } else if (always && CpcWord(m, &v))
        Log(L"CPC: тип %02X, %d Б: %d%s", m.type, m.len, v, CpcPhone(m, v));
    else
        Log(L"CPC: тип %02X, %d Б", m.type, m.len);   // (the rest's bytes not shown: some are the phone's MAC)
}

static void CpcVideoMsg(CpcRun* r, const CpcMedia& v)   // counted; on our screen when it shows the adapter's video
{
    int prof, lev;
    bool sps = v.len > 0 && CpcSpsProfile(v.data, v.len, &prof, &lev);
    r->vbytes += v.len;
    if (sps && !r->profile) {
        r->profile = prof, r->level = lev;
        Log(L"CPC: видео %dx%d, SPS profile_idc %d (66 Baseline, 77 Main, 100 High), level %d", v.f[CPC_V_WIDTH],
            v.f[CPC_V_HEIGHT], prof, lev);
    }
    if (!s_cpcVideo) {
        r->fed = false;
        if (sps)
            PostMessage(s_addon.self, WM_CPC, 1, 0);   // (shown if our screen is open)
        return;
    }
    r->fed = r->fed || sps;   // (the decoder from a frame with its SPS)
    if (r->fed) {
        FeedPush(v.data, v.len);
        r->pushed++;
    }
}

static void CpcOn(CpcRun* r, const CpcMsg& m)
{
    int seen = ++r->seen[m.type < 256 ? m.type : 256];
    CpcMedia md;
    if (!CpcMediaOf(m, &md))
        CpcLogMsg(m, seen);
    else if (m.type == CPC_VIDEO)
        CpcVideoMsg(r, md);
    else if (seen <= kCpcLogFirst)
        Log(L"CPC: звук decodeType %d, audioType %d, %d Б", md.f[CPC_A_DECODE], md.f[CPC_A_TYPE], md.len);
}

static void CpcStats(const CpcRun& r)
{
    Log(L"CPC: всего - видео %d (%d КБ, декодеру %d), звук %d, пульс адаптера %d, сбоев потока %d, длинных отброшено %d",
        r.seen[CPC_VIDEO], r.vbytes / 1024, r.pushed, r.seen[CPC_AUDIO], r.seen[CPC_HEARTBEAT], r.rd.resyncs, r.rd.dropped);
}

// One step: the heartbeat when due, a read (CPB1: gives 0 after 1 s with nothing), the messages; false - the adapter gone
static bool CpcStep(CpcRun* r, HANDLE h)
{
    static const u8 kBeat[CPC_HEADER] = { 0xAA, 0x55, 0xAA, 0x55, 0, 0, 0, 0, 0xAA, 0, 0, 0, 0x55, 0xFF, 0xFF, 0xFF };
    if (GetTickCount() - r->beat >= CPC_HEARTBEAT_MS) {
        if (!CpcSend(h, kBeat, sizeof(kBeat)))
            return false;
        r->beat = GetTickCount();
    }
    int room;
    u8* p = CpcSpace(&r->rd, &room);
    DWORD got = 0;
    if (!ReadFile(h, p, (DWORD)room, &got, NULL))
        return false;
    CpcGot(&r->rd, (int)got);
    CpcMsg m;
    while (CpcTake(&r->rd, &m))
        CpcOn(r, m);
    if (GetTickCount() - r->stats >= kCpcStatsMs) {
        CpcStats(*r);
        r->stats = GetTickCount();
    }
    return true;
}

static void CpcSession(HANDLE h)
{
    CpcRun* r = (CpcRun*)calloc(1, sizeof(CpcRun));
    u8* room = (u8*)malloc(kCpcRoom);
    if (r && room && CpcInit(h)) {
        Log(L"CPC: настройка отправлена (Android Auto, 800x480, 30 к/с) - подключите телефон к адаптеру");
        CpcReaderInit(&r->rd, room, kCpcRoom);
        r->beat = r->stats = GetTickCount();
        while (CpcStep(r, h))
            ;
        CpcStats(*r);
    } else
        Log(L"CPC: настройка не отправлена (или нет памяти)");
    free(room);
    free(r);
}

static const wchar_t* kCpcLine = L"Подключите телефон к адаптеру Carlinkit";

static DWORD WINAPI CpcThread(void*)
{
    for (;;) {
        HANDLE h = CreateFile(L"CPB1:", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            Sleep(2000);
            continue;
        }
        Log(L"CPC: адаптер Carlinkit подключён (CPB1:)");
        PostMessage(s_addon.self, WM_CPC, 2, 0);
        CpcSession(h);
        CloseHandle(h);
        Log(L"CPC: адаптер отключён");
        PostMessage(s_addon.self, WM_CPC, 0, 0);
        Sleep(1000);
    }
}

// The UI's thread: 1 - the adapter's video (shown when our screen is open and no phone's session runs), 0 - the
// adapter gone, 2 - it came (our screen's line)
static void CpcScreen(WPARAM what)
{
    if (what == 2 || what == 0) {
        wcscpy(s_line, what ? kCpcLine : s_wifiWant ? kWifiLine : kCableLine);
        InvalidateRect(s_own, NULL, FALSE);
    }
    if (what == 0 && s_cpcVideo)
        HideVideo();
    if (what != 1 || s_aaLive || s_session || s_splash != SPLASH_NONE || !IsWindowVisible(s_own))
        return;
    wchar_t why[120] = L"";
    s_aaLive = FeedStart(FEED_LIVE, s_video, L"", why, 120);
    s_cpcVideo = s_aaLive;
    if (s_aaLive)
        ShowWindow(s_video, SW_SHOW);
    Log(s_aaLive ? L"CPC: видео адаптера на экране%s" : L"CPC: видео не запустилось: %s", why);
}

// A session began (on: its video shown when our screen is) or ended - back to VestaHome if we were in front (the
// user 13.11: the cable out ends it)
static void AaScreen(bool on)
{
    if (on) {
        s_session = true;
        s_refocus = false;
        VhapSend(s_addon.vh, s_addon.self, L"navi\ton=1");   // (OSMapsCE's starts open us meanwhile, the user 17.11)
        s_splashShown = false;
        if (IsWindowVisible(s_own))
            ShowVideo();
        return;
    }
    bool front = IsWindowVisible(s_own) != FALSE;
    KillTimer(s_addon.self, TIMER_BYE);
    bool lost = s_wifiOn && !s_leaving && !s_aa->byeDone;   // the air's fault, not an exit: looked for again
    if (lost)
        s_awayAt = GetTickCount() | 1;
    s_leaving = false;
    HideVideo();
    SplashStop();
    s_uiStep = L"AaScreen: SoundOff";
    SoundOff();
    s_uiStep = L"AaScreen: NavOff";
    NavOff();
    s_session = false;
    s_uiStep = L"AaScreen: navi off";
    VhapSend(s_addon.vh, s_addon.self, L"navi\ton=0");
    s_uiStep = L"AaScreen";
    if (!front)   // our screen not open: the cable the phone's again (its tethering), the icon takes it back
        HoldCable(false);
    wcscpy(s_line, s_wifiOn ? L"Телефон отключился, жду его снова"
                   : s_aa->hung ? L"Телефон не отвечает. Выньте кабель и вставьте снова"
                              : L"Телефон отключён. Подключите кабель снова");
    InvalidateRect(s_own, NULL, FALSE);
    if (front && !lost) {   // (lost: our screen stays, the phone's comes back by itself)
        ShowWindow(s_own, SW_HIDE);
        VhapSend(s_addon.vh, s_addon.self, L"back");
    }
}

static LRESULT CALLBACK VideoProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)   // the touches, while a session shows
{
    bool down = msg == WM_LBUTTONDOWN, up = msg == WM_LBUTTONUP, drag = msg == WM_MOUSEMOVE && (wp & MK_LBUTTON);
    if (s_aaLive && !s_cpcVideo && (down || up || drag)) {   // (the adapter's video: no touches yet)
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

static void Button(HDC dc, const RECT& r, const wchar_t* s, COLORREF bg);

static void PaintIdle(HDC dc)
{
    RECT r = { 0, 0, 800, 480 };
    HBRUSH bg = CreateSolidBrush(RGB(23, 25, 28)), btn = CreateSolidBrush(RGB(52, 56, 63));
    FillRect(dc, &r, bg);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(243, 241, 236));
    RECT t = { 40, 50, 760, 110 };
    DrawText(dc, L"Android Auto", -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT l = { 40, 130, 760, 220 };
    DrawText(dc, s_line, -1, &l, DT_CENTER | DT_WORDBREAK);
    SetTextColor(dc, RGB(163, 168, 176));
    RECT h = { 40, 316, 760, 370 };
    DrawText(dc, L"Чтобы перейти в VestaHome, нажмите MUTE дважды", -1, &h,
             DT_CENTER | DT_WORDBREAK);
    SetTextColor(dc, RGB(243, 241, 236));
    FillRect(dc, &kBack, btn);
    RECT b = kBack;
    DrawText(dc, L"Назад", -1, &b, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    Button(dc, kWire, L"По кабелю", s_wifiWant ? RGB(52, 56, 63) : RGB(200, 110, 40));   // (the chosen one lit)
    Button(dc, kWifi, L"По Wi-Fi", s_wifiWant ? RGB(200, 110, 40) : RGB(52, 56, 63));
    DeleteObject(bg);
    DeleteObject(btn);
}

// A window over ours while the video shows (sheet 37, the user: VestaHome's bottom bar at times behind Android Auto's
// icons - who covers us, and when): the first visible one above in the z-order, logged as it changes
static HWND Above()   // the first visible window over ours in the z-order, NULL - ours on top
{
    HWND w = s_own;
    while ((w = GetWindow(w, GW_HWNDPREV)) != NULL && !IsWindowVisible(w))
        ;
    return w;
}

static void OverUs()
{
    static HWND s_was;
    HWND w = Above();
    if (w == s_was)
        return;
    s_was = w;
    wchar_t cls[48] = L"-";
    if (w)
        GetClassName(w, cls, 48);
    Log(L"AA: над экраном Android Auto окно %s%s", w ? cls : L"- нет (наше сверху)",
        GetForegroundWindow() == s_own ? L"" : L"; впереди не наше");
}

static HFONT Font(int h, int weight)
{
    LOGFONT lf;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -h;
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    return CreateFontIndirect(&lf);
}

static void Text(HDC dc, const wchar_t* s, int l, int t, int r, int b, int h, int weight, COLORREF c, UINT how)
{
    HFONT f = Font(h, weight), was = (HFONT)SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT rc = { l, t, r, b };
    DrawText(dc, s, -1, &rc, how);
    SelectObject(dc, was);
    DeleteObject(f);
}

static void Button(HDC dc, const RECT& r, const wchar_t* s, COLORREF bg)
{
    HBRUSH b = CreateSolidBrush(bg);
    FillRect(dc, &r, b);
    DeleteObject(b);
    Text(dc, s, r.left, r.top, r.right, r.bottom, 24, 700, RGB(243, 241, 236), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void PaintSplash(HDC dc)   // the QR code on the left (boosty), the text on the right, OK / Cancel or the time
{
    RECT r = { 0, 0, 800, 480 };
    HBRUSH bg = CreateSolidBrush(RGB(23, 25, 28));
    FillRect(dc, &r, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    QrDraw(dc, 30, 70, 7, "https://boosty.to/vesta_home");
    Text(dc, L"Android Auto — бесплатно", 310, 50, 790, 95, 30, 700, RGB(243, 241, 236), DT_LEFT | DT_SINGLELINE);
    Text(dc, SplashMeme(s_meme), 310, 105, 780, 195, 22, 400, RGB(232, 140, 60), DT_LEFT | DT_WORDBREAK);
    Text(dc, L"Поддержать проект: boosty.to/vesta_home", 310, 205, 790, 240, 22, 400, RGB(243, 241, 236),
         DT_LEFT | DT_SINGLELINE);
    wchar_t s[240];
    _snwprintf(s, 240, L"ID этой ГУ: %s", s_unit[0] ? s_unit : L"ещё не известен");
    Text(dc, s, 310, 245, 790, 280, 22, 700, RGB(243, 241, 236), DT_LEFT | DT_SINGLELINE);
    LicenseWhy why = LicenseWhyNot(LICENSE_NONE, LICENSE_SUPPORTER, s_unit[0] != 0, s_keyFound);
    _snwprintf(s, 240, L"Ключ: %s — %s.%s", why.what, why.todo,
               s_keyFound ? L"" : L" Чтобы получить ключ, пришлите ID.");
    s[239] = 0;
    Text(dc, s, 310, 282, 780, 362, 18, 400, RGB(163, 168, 176), DT_LEFT | DT_WORDBREAK);
    if (s_splash == SPLASH_ASK) {
        Button(dc, kSplashOk, L"Продолжить", RGB(200, 110, 40));
        Button(dc, kSplashCancel, L"Отмена", RGB(52, 56, 63));
        return;
    }
    DWORD left = kSplashMs - (GetTickCount() - s_splashAt);
    _snwprintf(s, 240, L"Экран телефона через %u с", left > kSplashMs ? 0 : (left + 999) / 1000);
    Text(dc, s, kSplashLeft.left, kSplashLeft.top, kSplashLeft.right, kSplashLeft.bottom, 22, 400, RGB(163, 168, 176),
         DT_LEFT | DT_SINGLELINE);
}

static void Stats()   // the video's numbers into the log while it shows
{
    FeedPoll();
    if (!s_aaLive)
        return;
    OverUs();
    FeedStats st;
    FeedTake(&st);
    if (s_wifiOn)   // (the Wi-Fi rate's line: the decoder's share)
        s_fedPushed += st.pushed, s_fedShown += st.shown;
    Log(L"AA: подано %d, показано %d за 2 с (%d к/с), задержка %u / макс %u мс, ЦП %d%%, шина %d (QoS %d)", st.pushed,
        st.shown, st.shown / 2, st.latAvg, st.latMax, st.cpu, st.bus, st.qos);
}

static void WayPick(bool wifi)   // the buttons: by Wi-Fi - the access point, Bluetooth's service, the looks (WlThread);
{                                // by cable - all that let go at once, the phone's driver on. The chosen one again - anew.
    s_wifiWant = wifi;
    s_wifiKick = true;
    if (wifi != WifiFlagged())
        WifiFlag(wifi);
    Log(L"AA: выбрано - %s", wifi ? L"по Wi-Fi" : L"по кабелю");
    wcscpy(s_line, wifi ? kWifiUpLine : kCableLine);
    CableTell();
    InvalidateRect(s_own, NULL, FALSE);
}

static LRESULT CALLBACK OwnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;   // drawn in memory, then put on the screen at once (the user 2026-11-16: the splash
        HDC dc = BeginPaint(hwnd, &ps);   // blinked - the background and the QR code's modules were seen drawn)
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, 800, 480);
        HGDIOBJ old = bmp ? SelectObject(mem, bmp) : NULL;
        HDC to = bmp ? mem : dc;
        if (s_splash != SPLASH_NONE)
            PaintSplash(to);
        else
            PaintIdle(to);
        if (bmp) {
            BitBlt(dc, 0, 0, 800, 480, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
        }
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_WINDOWPOSCHANGED: {   // shown by VestaHome (its icon) or hidden (MUTE twice: no "screen.close" then)
        const WINDOWPOS* w = (const WINDOWPOS*)lp;
        if (w->flags & SWP_SHOWWINDOW) {
            s_shown = true;
            ShowVideo();
        } else if (w->flags & SWP_HIDEWINDOW) {
            ScreenAway();
            if (s_splash != SPLASH_NONE)   // (away during the splash: the phone's screen next time, no splash again)
                SplashStop();
            HideVideo();
        }
        break;
    }
    case WM_TIMER:
        if (wp == TIMER_SPLASH && s_splash == SPLASH_TIMED && GetTickCount() - s_splashAt >= kSplashMs)
            SplashEnd(true);
        else if (wp == TIMER_SPLASH && s_splash == SPLASH_TIMED)
            InvalidateRect(hwnd, &kSplashLeft, FALSE);   // (the seconds left; the question's look does not change)
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
        if (s_splash == SPLASH_ASK) {
            if (PtInRect(&kSplashOk, p) || PtInRect(&kSplashCancel, p))
                SplashEnd(PtInRect(&kSplashOk, p) != FALSE);
            return 0;
        }
        if (!s_aaLive && PtInRect(&kWifi, p))
            WayPick(true);
        if (!s_aaLive && PtInRect(&kWire, p))
            WayPick(false);
        if (!s_aaLive && PtInRect(&kBack, p)) {
            ShowWindow(s_own, SW_HIDE);
            VhapSend(s_addon.vh, s_addon.self, L"back");
        }
        return 0;
    }
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

// Android Auto in front keeps the front (the user 2026-11-17: OSMapsCE came up over it): every 0.5 s while its
// screen shows, a window of another program in front - ours back over it. Let through: VestaHome's own windows (a
// call, the rear camera, the volume, its return by MUTE) and the stock shell's (its camera, its system windows).
static DWORD WindowPid(HWND h)
{
    DWORD pid = 0;
    if (h)
        GetWindowThreadProcessId(h, &pid);
    return pid;
}

static void KeepFront()
{
    if ((!s_aaLive && s_splash == SPLASH_NONE) || !IsWindowVisible(s_own))
        return;   // (the splash kept in front too: tester 2026-11-19 - OSMapsCE lay over its question)
    // another program in front - or only over ours (sheet 42, 2026-11-19: OSMapsCE, started before, lay over Android
    // Auto while ours stayed the foreground one - its map showed through the video's black, until a touch)
    HWND fg = GetForegroundWindow();
    if (fg == s_own || fg == s_video || !fg)
        fg = Above();
    if (!fg || fg == s_video)
        return;
    DWORD pid = WindowPid(fg);
    if (pid == GetCurrentProcessId() || pid == WindowPid(s_addon.vh) || pid == WindowPid(FindWindow(NULL, L"RadioCommWindow")))
        return;
    static HWND s_told;
    if (fg != s_told) {
        wchar_t t[64] = L"";
        GetWindowText(fg, t, 64);
        Log(L"AA: поверх вылезло окно «%s» (процесс %08X) - Android Auto снова впереди", t, (unsigned)pid);
        s_told = fg;
    }
    SetWindowPos(s_own, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(s_own);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    s_uiMsg = msg;
    s_uiStep = L"";
    if (msg == WM_TIMER && wp == TIMER_STATS)
        Stats();
    if (msg == WM_TIMER && wp == TIMER_FRONT)
        KeepFront();
    if (msg == WM_TIMER && wp == TIMER_BYE) {   // no answer to the goodbye: the session stopped anyway
        KillTimer(hwnd, TIMER_BYE);
        if (s_session) {
            s_aa->byeDone = s_aa->stop = true;
            Log(L"AA: телефон не ответил на прощание - сеанс закрыт");
        }
    }
    if (msg == WM_AAMIC) {
        if (wp)
            MicStart();
        else
            MicStop();
        return 0;
    }
    if (msg == WM_AAINFO) {
        TakeInfo(*(AaInfo*)lp);
        free((void*)lp);
        return 0;
    }
    if (msg == WM_AA) {
        if (wp == 2)
            AaToCar();
        else
            AaScreen(wp != 0);
        return 0;
    }
    if (msg == WM_AAWIFI) {   // (a late one after the button's off: the cable's line stays)
        wcscpy(s_line, s_wifiWant ? (const wchar_t*)wp : kCableLine);
        InvalidateRect(s_own, NULL, FALSE);
        return 0;
    }
    if (msg == WM_AASOUND) {
        SoundTell((int)wp, lp != 0);
        return 0;
    }
    if (msg == WM_CPC) {
        CpcScreen(wp);
        return 0;
    }
    if (msg == WM_DESTROY)
        HideVideo();   // (before the goodbye)
    s_reply = 1;
    if (VhapAddonMsg(&s_addon, msg, wp, lp))
        return msg == WM_COPYDATA ? s_reply : 0;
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

#ifndef UNDER_CE
// PC only: "VestaAutoPC.exe splash <kind 1|2> <file.bmp>" - the support splash drawn into a picture (its look checked
// without a phone), then out
static int SplashShot(const wchar_t* cmd)
{
    wchar_t path[MAX_PATH];
    int kind = 0;
    if (swscanf(cmd, L"splash %d %259s", &kind, path) != 2)
        return -1;
    s_splash = (SplashKind)kind;
    s_splashAt = GetTickCount();
    wcscpy(s_unit, L"VH-EQFK3-005Z8");
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = 800;
    bi.bmiHeader.biHeight = 480;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    void* bits;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    SelectObject(dc, bmp);
    if (s_splash == SPLASH_NONE)   // ("splash 0": the screen without a phone)
        PaintIdle(dc);
    else
        PaintSplash(dc);
    GdiFlush();
    BITMAPFILEHEADER fh = { 0x4D42, 0, 0, 0, sizeof(fh) + sizeof(bi.bmiHeader) };
    DWORD size = 800 * 480 * 3, put;
    fh.bfSize = fh.bfOffBits + size;
    HANDLE f = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(f, &fh, sizeof(fh), &put, NULL);
    WriteFile(f, &bi.bmiHeader, sizeof(bi.bmiHeader), &put, NULL);
    WriteFile(f, bits, size, &put, NULL);
    CloseHandle(f);
    DeleteDC(dc);
    DeleteObject(bmp);
    return 0;
}
#endif

#ifdef UNDER_CE
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
#else
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmd, int)
#endif
{
#ifndef UNDER_CE
    if (!wcsncmp(cmd, L"splash", 6))
        return SplashShot(cmd);
#endif
    if (FindWindow(L"VestaAuto_Wnd", NULL))
        return 0;   // one copy
    s_addon.self = Window(inst, WndProc, L"VestaAuto_Wnd", WS_POPUP, 1, NULL);
    s_own = Window(inst, OwnProc, L"VestaAutoOwn_Wnd", WS_POPUP | WS_CLIPCHILDREN, 480, NULL);
    s_video = Window(inst, VideoProc, L"VestaAutoVideo_Wnd", WS_CHILD, 480, s_own);   // (shown with a session)
    s_aa = (AaSession*)malloc(sizeof(AaSession));
    if (!s_addon.self || !s_own || !s_video || !s_aa)
        return 1;
    InitializeCriticalSection(&s_wlCs);
    s_wlEv = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_wifiWant = WifiFlagged();
    if (s_wifiWant)
        wcscpy(s_line, kWifiLine);
    CrashInit(CrashLine);
    CloseHandle(CreateThread(NULL, 0, AaThread, NULL, 0, NULL));
    CloseHandle(CreateThread(NULL, 0, WlThread, NULL, 0, NULL));
    CloseHandle(CreateThread(NULL, 0, CpcThread, NULL, 0, NULL));   // (the Carlinkit adapter's probe: CPB1:)
    Log(L"=== VestaAuto %s запущен", kVer);
    SupportCheck();   // (GStreamer loaded at the first mode: its 0.7 s and memory)
    int flat[EQ_BANDS] = { 0 };
    EqInit(&s_eq, flat, kMediaOut, 2);   // (flat until VestaHome tells the gains)
    VhapHello(&s_addon);
    SetTimer(s_addon.self, VHAP_TIMER_FIND, kFindMs, NULL);
    SetTimer(s_addon.self, TIMER_STATS, kStatsMs, NULL);
    SetTimer(s_addon.self, TIMER_FRONT, 500, NULL);
    CloseHandle(CreateThread(NULL, 0, UiWatch, NULL, 0, NULL));
    MSG m;
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return 0;
}
