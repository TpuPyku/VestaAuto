// gstfeed.cpp - see gstfeed.h. GStreamer is loaded as VestaHome's video.cpp does it (the libraries by their full
// paths in dependency order, g_slice through malloc, gst_init, the OMX core by plugin_init_omx); then a pipeline
// per mode. The access units are pushed by a thread at 30 a second with their timestamps; a buffer probe on the
// sink's pad times each one's arrival against its push.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "gstfeed.h"
#include "h264au.h"

#ifdef UNDER_CE
#define PROC(m, n) GetProcAddress(m, L##n)
#else
#define PROC(m, n) GetProcAddress(m, n)
#endif

static const wchar_t* kGstDir = L"\\ResidentFlash\\navigation\\app\\";
static const char* kGstLibs[] = { "libglib.dll", "libgmodule.dll", "libgthread.dll", "libgobject.dll",
    "libgstreamer.dll", "libgstinterfaces.dll", "libgstbase.dll", "libgstaudio.dll", "libgstnetbuffer.dll",
    "libgstvideo.dll", "libgstpbutils.dll", "libgsttag.dll", "libgstriff.dll", "libgstrtp.dll", "libgstrtsp.dll",
    "libgstsdp.dll", "libgstvframer.dll", "libgstapp.dll" };
enum { kLibs = sizeof(kGstLibs) / sizeof(kGstLibs[0]), kGlib = 0, kGobject = 3, kGst = 4, kInterfaces = 5 };
enum { GST_STATE_NULL = 1, GST_STATE_PLAYING = 4, GST_FORMAT_TIME = 3, MSG_EOS = 1, MSG_ERROR = 2, MSG_WARNING = 4,
       MSG_QOS = 1 << 24, kMsgType = 0x18,   // (GstMessage 0.10, 32 bits: its type at 0x18 - VestaHome video.cpp)
       kFps = 30, kRing = 256, kFlagsVideo = 0x01 | 0x40 };   // playbin2: video + native video (as the shell)
// GstBuffer 0.10 on a 32-bit CPU: GstMiniObject (type, refcount, flags, reserved) 16 bytes, then data, size,
// timestamp, duration (guint64)
enum { BUF_DATA = 16, BUF_TS = 24, BUF_DUR = 32 };

struct GError_ { unsigned domain; int code; char* message; };

static struct {
    void (*init)(int*, char***);
    void (*sliceConfig)(int, int, int);
    void* (*parse)(const char*, GError_**);
    void* (*byName)(void*, const char*);
    void* (*make)(const char*, const char*);
    void (*unref)(void*);
    int (*setState)(void*, int);
    void* (*getBus)(void*);
    void* (*popFiltered)(void*, int);
    void (*msgUnref)(void*);
    void (*parseError)(void*, GError_**, char**);
    void (*setXid)(void*, unsigned long);
    void (*objectSet)(void*, const char*, ...);
    void (*objectGet)(void*, const char*, ...);
    void* (*capsFromString)(const char*);
    void (*capsSetSimple)(void*, const char*, ...);
    void (*capsUnref)(void*);
    unsigned long (*bufferType)(void);
    void* (*bufferNew)(unsigned);
    void (*emit)(void*, const char*, ...);
    void* (*staticPad)(void*, const char*);
    unsigned long (*addProbe)(void*, void*, void*);
    unsigned long (*connect)(void*, const char*, void*, void*, void*, int);
    void (*gfree)(void*);
    void (*errorFree)(GError_*);
} G;

static int       s_loaded;          // 0 not tried, 1 ready, -1 can't be
static wchar_t   s_loadWhy[120];
static FeedLogFn s_log;
static void*     s_pipe;
static void*     s_bus;
static void*     s_src;             // appsrc (ours or playbin2's), not owned
static HANDLE    s_thread;
static volatile bool s_stop;
static FeedMode  s_mode;
static int       s_liveFrame;       // FEED_LIVE: the frames pushed (their timestamps)
static u8*       s_data;            // test.h264 whole
static int       s_size;
static u8*       s_avc;             // avcC
static int       s_avcLen;

static CRITICAL_SECTION s_cs;       // the numbers below: the feeding thread, the probe (GStreamer's thread), the UI
static DWORD     s_pushTick[kRing];
static int       s_pushed, s_shown;
static int       s_busN, s_qosN;      // since FeedTake: messages off the bus, QoS ones
static DWORD     s_latSum, s_latMax;
static DWORD     s_idle0, s_tick0;

static void Log(const wchar_t* fmt, const wchar_t* a)
{
    if (s_log)
        s_log(fmt, a);
}

static void LogU8(const wchar_t* what, const char* s)
{
    wchar_t w[300];
    if (!s || !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 300))
        wcscpy(w, L"(null)");
    w[299] = 0;
    if (s_log)
        s_log(L"gst: %s: %s", what, w);
}

static void Say(wchar_t* why, int cap, const wchar_t* text)
{
    wcsncpy(why, text, cap - 1);
    why[cap - 1] = 0;
}

#define GETP(mod, field, name) \
    (*(FARPROC*)&G.field = mods[mod] ? PROC(mods[mod], name) : NULL, G.field ? true : (missing = name, false))

static bool Bind(HMODULE* mods)
{
    const char* missing = NULL;
    bool ok = GETP(kGst, init, "gst_init") & GETP(kGst, parse, "gst_parse_launch") &
              GETP(kGst, byName, "gst_bin_get_by_name") & GETP(kGst, make, "gst_element_factory_make") &
              GETP(kGst, unref, "gst_object_unref") & GETP(kGst, setState, "gst_element_set_state") &
              GETP(kGst, getBus, "gst_element_get_bus") & GETP(kGst, popFiltered, "gst_bus_pop_filtered") &
              GETP(kGst, msgUnref, "gst_mini_object_unref") & GETP(kGst, parseError, "gst_message_parse_error") &
              GETP(kGst, capsFromString, "gst_caps_from_string") & GETP(kGst, capsSetSimple, "gst_caps_set_simple") &
              GETP(kGst, capsUnref, "gst_caps_unref") & GETP(kGst, bufferType, "gst_buffer_get_type") &
              GETP(kGst, bufferNew, "gst_buffer_new_and_alloc") &
              GETP(kGst, staticPad, "gst_element_get_static_pad") &
              GETP(kGst, addProbe, "gst_pad_add_buffer_probe") &
              GETP(kInterfaces, setXid, "gst_x_overlay_set_xwindow_id") &
              GETP(kGobject, objectSet, "g_object_set") & GETP(kGobject, objectGet, "g_object_get") &
              GETP(kGobject, emit, "g_signal_emit_by_name") & GETP(kGobject, connect, "g_signal_connect_data") &
              GETP(kGlib, gfree, "g_free") & GETP(kGlib, errorFree, "g_error_free");
    if (!ok)
        _snwprintf(s_loadWhy, 120, L"GStreamer без функции %S", missing);
    *(FARPROC*)&G.sliceConfig = PROC(mods[kGlib], "g_slice_set_config");
    return ok;
}

// The OMX core refused (HU 2026-11-13: "не поднялся" - the video in software, CPU 100 %, ~25 frames a second): why -
// OMX_Init's own error code (0x80001000 no resources, 0x8000101A? the hardware busy...), the memory free then.
static void OmxWhy()
{
    MEMORYSTATUS m;
    m.dwLength = sizeof(m);
    GlobalMemoryStatus(&m);
    wchar_t path[MAX_PATH], s[160];
    _snwprintf(path, MAX_PATH, L"%somx_core.dll", kGstDir);
    HMODULE core = LoadLibrary(path);
    typedef unsigned long (*OmxInitFn)(void);
    OmxInitFn init = core ? (OmxInitFn)PROC(core, "OMX_Init") : NULL;
    unsigned long err = init ? init() : 0xFFFFFFFF;
    _snwprintf(s, 160, L"OMX_Init -> 0x%08lX (0: OK now), omx_core %s, error %u; RAM free %lu KB, process %lu KB",
               err, core ? L"loaded" : L"NOT loaded", (unsigned)GetLastError(), m.dwAvailPhys / 1024,
               m.dwAvailVirtual / 1024);
    s[159] = 0;
    Log(L"gst: %s", s);
}

// The plugin's loader opens the OMX core by its bare name (g_module_open("omx_core.dll"), libgstomxdecoder.dll
// 0x10001924): CE looks for it beside the exe and in \Windows only - not in navigation\app, where it is (the stock
// player lives there). Loaded first by its path, the bare name finds it loaded. Before gst_init (HU 2026-11-14,
// VestaAuto 0.3: OMX up after it, but 'no element "omxdecoder"' - gst_init's registry scan runs the plugin's
// plugin_init, which needs the core: it failed then and the element was never registered).
static void PreloadOmxCore()
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%somx_core.dll", kGstDir);
    if (!LoadLibrary(path) && s_log)
        s_log(L"gst: LoadLibrary %s: ошибка %u", path, (unsigned)GetLastError());
}

// The hardware decoder's element registered? If not, its plugin file loaded by hand (gst_plugin_load_file runs its
// plugin_init again, the core loaded now) - logged either way.
static void OmxElement(HMODULE gst)
{
    typedef void* (*FindFn)(const char*);
    typedef void* (*LoadFileFn)(const char*, void**);
    FindFn find = (FindFn)PROC(gst, "gst_element_factory_find");
    LoadFileFn loadFile = (LoadFileFn)PROC(gst, "gst_plugin_load_file");
    void* f = find ? find("omxdecoder") : NULL;
    bool loaded = false;
    if (!f && loadFile) {
        char file[MAX_PATH];
        WideCharToMultiByte(CP_ACP, 0, kGstDir, -1, file, MAX_PATH - 32, NULL, NULL);
        strcat(file, "libgstomxdecoder.dll");
        void* plugin = loadFile(file, NULL);
        loaded = plugin != NULL;
        if (plugin)
            G.unref(plugin);
        f = find ? find("omxdecoder") : NULL;
    }
    Log(L"gst: элемент omxdecoder %s", f ? (loaded ? L"есть (файл загружен вручную)" : L"есть")
        : !find ? L"не проверить (нет gst_element_factory_find)" : L"нет — видео программное (ЦП 100 %)");
    if (f)
        G.unref(f);
}

static void InitOmx()   // as CSRMedia: without it, no picture
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%slibgstomxdecoder.dll", kGstDir);
    HMODULE omx = LoadLibrary(path);
    typedef int (*OmxInit)(void);
    OmxInit oi = omx ? (OmxInit)PROC(omx, "plugin_init_omx") : NULL;
    int r = oi ? (oi() ? 1 : 0) : -1;
    Log(L"gst: OMX (аппаратный декодер) %s", r > 0 ? L"готов" : r == 0 ? L"не поднялся" : L"нет plugin_init_omx");
    if (r == 0)
        OmxWhy();
}

static bool LoadAll()   // the libraries, their functions, gst_init, the OMX core
{
    HMODULE mods[kLibs];
    for (int i = 0; i < kLibs; i++) {
        wchar_t path[MAX_PATH];
        _snwprintf(path, MAX_PATH, L"%s%S", kGstDir, kGstLibs[i]);
        mods[i] = LoadLibrary(path);
        if (!mods[i] && s_log)
            s_log(L"gst: LoadLibrary %s: ошибка %u", path, (unsigned)GetLastError());
    }
    if (!Bind(mods))
        return false;
    DWORD t0 = GetTickCount();
    if (G.sliceConfig)
        G.sliceConfig(1, 1, 0);   // G_SLICE_CONFIG_ALWAYS_MALLOC
    PreloadOmxCore();
    G.init(NULL, NULL);
    InitOmx();
    OmxElement(mods[kGst]);
    if (s_log)
        s_log(L"gst: готов за %u мс", (unsigned)(GetTickCount() - t0));
    return true;
}

bool FeedLoad(FeedLogFn log, wchar_t* why, int cap)
{
    s_log = log;
    if (!s_loaded) {
        InitializeCriticalSection(&s_cs);
#ifndef UNDER_CE
        s_loaded = -1;
        wcscpy(s_loadWhy, L"только на ГУ (GStreamer штатной оболочки)");
#else
        s_loaded = LoadAll() ? 1 : -1;
#endif
    }
    if (s_loaded < 0)
        Say(why, cap, s_loadWhy);
    return s_loaded > 0;
}

// ---- the numbers

static DWORD Idle()   // (the SDK's headers don't declare it: coredll's export, as VestaCore vtask takes it)
{
#ifdef UNDER_CE
    typedef DWORD (WINAPI *IdleFn)(void);
    static IdleFn idle = (IdleFn)GetProcAddress(GetModuleHandle(L"coredll.dll"), L"GetIdleTime");
    return idle ? idle() : 0xFFFFFFFF;
#else
    return 0xFFFFFFFF;
#endif
}

void FeedTake(FeedStats* s)
{
    if (s_loaded <= 0) {
        memset(s, 0, sizeof(*s));
        s->cpu = -1;
        return;
    }
    EnterCriticalSection(&s_cs);
    s->pushed = s_pushed;
    s->shown = s_shown;
    s->latAvg = s_shown ? s_latSum / s_shown : 0;
    s->latMax = s_latMax;
    s->bus = s_busN;
    s->qos = s_qosN;
    s_pushed = s_shown = s_busN = s_qosN = 0;
    s_latSum = s_latMax = 0;
    LeaveCriticalSection(&s_cs);
    DWORD idle = Idle(), tick = GetTickCount();
    s->cpu = idle == 0xFFFFFFFF || tick == s_tick0 ? -1 : 100 - (int)((idle - s_idle0) * 100 / (tick - s_tick0));
    s_idle0 = idle;
    s_tick0 = tick;
}

static int Probe(void* pad, void* buf, void* data)   // GStreamer's thread: a buffer at the sink
{
    unsigned __int64 ts = *(unsigned __int64*)((char*)buf + BUF_TS);
    DWORD now = GetTickCount();
    EnterCriticalSection(&s_cs);
    s_shown++;
    if (s_mode != FEED_FILE && ts != (unsigned __int64)-1) {
        DWORD lat = now - s_pushTick[(int)(ts * kFps / 1000000000) % kRing];
        s_latSum += lat;
        s_latMax = lat > s_latMax ? lat : s_latMax;
    }
    LeaveCriticalSection(&s_cs);
    return 1;   // let it through
}

static void WatchSink(void* sink)
{
    void* pad = G.staticPad(sink, "sink");
    if (pad) {
        G.addProbe(pad, (void*)Probe, NULL);
        G.unref(pad);
    }
}

// ---- feeding

static bool ReadAll(const wchar_t* path)
{
    HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD size = GetFileSize(f, NULL), got = 0;
    free(s_data);
    s_data = size < 64 * 1024 * 1024 ? (u8*)malloc(size) : NULL;
    bool ok = s_data && ReadFile(f, s_data, size, &got, NULL) && got == size;
    CloseHandle(f);
    s_size = ok ? (int)size : 0;
    return ok;
}

static void Push(const u8* au, int n, int frame)
{
    static u8 tmp[512 * 1024];
    if (s_mode == FEED_AVC) {
        n = AuToAvc(au, n, tmp, sizeof(tmp));
        au = tmp;
    }
    if (n <= 0)
        return;
    void* buf = G.bufferNew((unsigned)n);
    if (!buf)
        return;
    memcpy(*(u8**)((char*)buf + BUF_DATA), au, n);
    *(unsigned __int64*)((char*)buf + BUF_TS) = (unsigned __int64)frame * 1000000000 / kFps;
    *(unsigned __int64*)((char*)buf + BUF_DUR) = 1000000000 / kFps;
    EnterCriticalSection(&s_cs);
    s_pushTick[frame % kRing] = GetTickCount();
    s_pushed++;
    LeaveCriticalSection(&s_cs);
    int ret = 0;
    G.emit(s_src, "push-buffer", buf, &ret);   // (appsrc takes its own reference)
    G.msgUnref(buf);
}

static DWORD WINAPI FeedThread(void*)
{
    DWORD t0 = GetTickCount();
    for (int frame = 0, at = 0; !s_stop; frame++) {
        if (at >= s_size)
            at = 0;   // round and round (the timestamps go on)
        int end = AuEnd(s_data, s_size, at);
        Push(s_data + at, end - at, frame);
        at = end;
        DWORD due = t0 + (DWORD)((frame + 1) * 1000 / kFps), now = GetTickCount();
        if ((int)(due - now) > 0)
            Sleep(due - now);
    }
    return 0;
}

static const char* kCaps = "video/x-h264, width=(int)800, height=(int)480, framerate=(fraction)30/1";

static void SetUpSrc(void* src)   // appsrc: live, in time, our caps
{
    char caps[200];
    _snprintf(caps, sizeof(caps), "%s%s", kCaps, s_mode == FEED_AVC ? "" : ", framed=(boolean)true");
    caps[sizeof(caps) - 1] = 0;
    void* c = G.capsFromString(caps);
    if (c && s_mode == FEED_AVC) {
        void* cd = G.bufferNew((unsigned)s_avcLen);
        memcpy(*(u8**)((char*)cd + BUF_DATA), s_avc, s_avcLen);
        G.capsSetSimple(c, "codec_data", G.bufferType(), cd, NULL);
        G.msgUnref(cd);
    }
    G.objectSet(src, "caps", c, "is-live", 1, "format", GST_FORMAT_TIME, NULL);
    if (c)
        G.capsUnref(c);
    s_src = src;
}

static void OnSource(void* pipe, void* spec, void* data)   // playbin2 made its appsrc
{
    void* src = NULL;
    G.objectGet(pipe, "source", &src, NULL);
    if (!src)
        return;
    SetUpSrc(src);
    G.unref(src);   // (playbin2 keeps it)
    Log(L"gst: playbin2 дал appsrc%s", L"");
}

// ---- the pipelines

static bool Fail(wchar_t* why, int cap, const wchar_t* text)
{
    FeedStop();
    Say(why, cap, text);
    return false;
}

static void* Playbin(HWND wnd, const char* uri)
{
    void* pipe = G.make("playbin2", "va_pipe");
    void* sink = G.make("ddrawsink", "va_sink");
    if (!pipe || !sink)
        return NULL;
    G.setXid(sink, (unsigned long)wnd);
    G.objectSet(sink, "sync", s_mode == FEED_FILE ? 1 : 0, NULL);   // a stream: shown as it comes (low latency)
    G.objectSet(pipe, "uri", uri, "flags", kFlagsVideo, "video-sink", sink, NULL);
    WatchSink(sink);
    return pipe;
}

static void* Manual(HWND wnd)
{
    GError_* e = NULL;
    void* pipe = G.parse("appsrc name=va_src ! omxdecoder ! ddrawsink name=va_sink sync=false", &e);
    if (e) {
        LogU8(L"разбор цепочки", e->message);
        G.errorFree(e);
    }
    if (!pipe)
        return NULL;
    void* src = G.byName(pipe, "va_src");
    void* sink = G.byName(pipe, "va_sink");
    if (src) {
        SetUpSrc(src);
        G.unref(src);   // (the bin keeps it)
    }
    if (sink) {
        G.setXid(sink, (unsigned long)wnd);
        WatchSink(sink);
        G.unref(sink);
    }
    return pipe;
}

static bool Media(FeedMode mode, const wchar_t* dir, char* uri, wchar_t* why, int cap)
{
    if (mode == FEED_LIVE)
        return true;   // (the session's frames)
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%s%s", dir, mode == FEED_FILE ? L"test.mp4" : L"test.h264");
    if (mode == FEED_FILE) {
        char u8[MAX_PATH * 3];
        WideCharToMultiByte(CP_UTF8, 0, path, -1, u8, sizeof(u8), NULL, NULL);
        for (char* p = u8; *p; p++)
            *p = *p == '\\' ? '/' : *p;
        _snprintf(uri, MAX_PATH * 3, "file://%s", u8);
        return GetFileAttributes(path) != 0xFFFFFFFF || (Say(why, cap, L"нет test.mp4"), false);
    }
    if (!ReadAll(path))
        return Say(why, cap, L"нет test.h264"), false;
    static u8 avc[1024];
    s_avc = avc;
    s_avcLen = AvcConfig(s_data, s_size, avc, sizeof(avc));
    return s_avcLen > 0 || mode != FEED_AVC || (Say(why, cap, L"в test.h264 нет SPS/PPS"), false);
}

static bool Feeding(wchar_t* why, int cap)   // the pipeline playing: its appsrc there, the feeding thread started
{
    for (int i = 0; i < 50 && !s_src; i++)
        Sleep(20);   // (playbin2 makes its appsrc as it starts)
    if (!s_src)
        return Fail(why, cap, L"нет appsrc");
    s_stop = false;
    s_thread = CreateThread(NULL, 0, FeedThread, NULL, 0, NULL);
    return true;
}

bool FeedStart(FeedMode mode, HWND wnd, const wchar_t* dir, wchar_t* why, int cap)
{
    FeedStop();
    if (!FeedLoad(s_log, why, cap))
        return false;
    s_mode = mode;
    char uri[MAX_PATH * 3] = "appsrc://";
    if (!Media(mode, dir, uri, why, cap))
        return false;
    s_liveFrame = 0;
    s_pipe = mode == FEED_MANUAL || mode == FEED_AVC || mode == FEED_LIVE ? Manual(wnd) : Playbin(wnd, uri);
    if (!s_pipe)
        return Fail(why, cap, L"цепочка GStreamer не создалась");
    if (mode == FEED_PLAYBIN)
        G.connect(s_pipe, "notify::source", (void*)OnSource, NULL, NULL, 0);
    s_bus = G.getBus(s_pipe);
    FeedStats dummy;
    FeedTake(&dummy);
    if (G.setState(s_pipe, GST_STATE_PLAYING) == 0)
        return Fail(why, cap, L"не запустилась (set_state)");
    if (mode == FEED_LIVE)
        return s_src || Fail(why, cap, L"нет appsrc");
    return mode == FEED_FILE || Feeding(why, cap);
}

void FeedPush(const u8* au, int n)
{
    if (s_src && s_mode == FEED_LIVE)
        Push(au, n, s_liveFrame++);
}

void FeedStop()
{
    s_stop = true;
    if (s_thread) {
        WaitForSingleObject(s_thread, 2000);
        CloseHandle(s_thread);
        s_thread = NULL;
    }
    if (s_pipe) {
        G.setState(s_pipe, GST_STATE_NULL);
        G.unref(s_pipe);
    }
    if (s_bus)
        G.unref(s_bus);
    s_pipe = s_bus = s_src = NULL;
}

bool FeedRunning()
{
    return s_pipe != NULL;
}

static void BusError(void* m, int type)   // an error or a warning off the bus: to the log
{
    GError_* e = NULL;
    char* dbg = NULL;
    G.parseError(m, &e, &dbg);
    LogU8(type == MSG_ERROR ? L"ОШИБКА" : L"предупреждение", e ? e->message : NULL);
    if (dbg)
        LogU8(L"  подробно", dbg);
    if (e)
        G.errorFree(e);
    G.gfree(dbg);
}

void FeedPoll()
{
    if (!s_bus)
        return;
    // every message off (VestaHome 6904298, the same fault: only these three were taken - the state changes and
    // the QoS of each late frame stayed all the session, each pop walked the growing queue under the bus's lock,
    // the decoder's threads waited to post; HU 26.11: 55 s of frames pushed, none shown)
    void* m;
    while ((m = G.popFiltered(s_bus, -1)) != NULL) {   // GST_MESSAGE_ANY
        int type = *(int*)((char*)m + kMsgType);
        s_busN++;
        if (type == MSG_QOS)
            s_qosN++;
        if (type == MSG_EOS)
            Log(L"gst: конец потока%s", L"");
        if (type == MSG_ERROR || type == MSG_WARNING)
            BusError(m, type);
        G.msgUnref(m);
    }
}
