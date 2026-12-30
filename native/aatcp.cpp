// aatcp.cpp - Android Auto over Wi-Fi, the probe (aatcp.h)
#include <winsock2.h>
#include <windows.h>
#include <iptypes.h>
#include <stdio.h>
#include <string.h>
#include "aatcp.h"

// ---- addresses (pure)

static const char* Part(const char* s, AaIp* v)   // one decimal part, 0..255: past it, NULL - none
{
    int n = 0, digits = 0;
    for (; *s >= '0' && *s <= '9' && digits < 4; s++, digits++)
        n = n * 10 + (*s - '0');
    if (!digits || digits > 3 || n > 255)
        return NULL;
    *v = (AaIp)n;
    return s;
}

static const char* Parts(const char* s, AaIp* a)   // four parts joined by dots: past them, NULL - not
{
    *a = 0;
    for (int i = 0; i < 4 && s; i++) {
        AaIp v;
        if (i && *s++ != '.')
            return NULL;
        if ((s = Part(s, &v)) != NULL)
            *a = *a << 8 | v;
    }
    return s;
}

bool AaParseIp(const char* s, AaIp* ip)
{
    while (*s == ' ' || *s == '\t')
        s++;
    AaIp a;
    s = Parts(s, &a);
    if (!s || *s == '.')   // (a fifth part; a digit more - Part's 4 digits refused)
        return false;
    *ip = a;
    return true;
}

void AaIpText(AaIp ip, char* out)
{
    sprintf(out, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 8 & 255),
              (unsigned)(ip & 255));
}

bool AaIniText(const char* text, const char* key, char* out, int cap)
{
    size_t kl = strlen(key);
    out[0] = 0;
    for (const char* l = text; l; l = strchr(l, '\n'), l = l ? l + 1 : NULL)
        if (!strncmp(l, key, kl) && l[kl] == '=') {
            int n = 0;
            for (const char* v = l + kl + 1; *v && *v != '\r' && *v != '\n' && n < cap - 1; v++)
                out[n++] = *v;
            out[n] = 0;
            return true;
        }
    return false;
}

AaIp AaIniIp(const char* text, const char* key)
{
    char v[40];
    AaIp ip;
    return AaIniText(text, key, v, sizeof(v)) && AaParseIp(v, &ip) ? ip : 0;
}

int AaIniPixelAspect(const char* text)
{
    char v[8];
    return text && AaIniText(text, "pixel_aspect", v, sizeof(v)) && !strcmp(v, "0") ? 0 : AA_PIXEL_ASPECT_E4;
}

static int Add(AaIp ip, AaIp* out, int n, int cap)   // ip appended unless there already: the new count
{
    for (int i = 0; i < n; i++)
        if (out[i] == ip)
            return n;
    if (n < cap)
        out[n++] = ip;
    return n;
}

static bool Host(AaIp ip, AaIp own, AaIp mask)   // a phone's possible address in the access point's net
{
    return (ip & mask) == (own & mask) && ip != own && (ip & ~mask) != 0 && (ip & ~mask) != (~mask & 0xFFFFFFFFUL);
}

int AaWifiCandidates(AaIp manual, const AaIp* arp, int arpN, AaIp own, AaIp mask, int from, int to, AaIp* out, int cap)
{
    int n = 0;
    if (manual && manual != own)
        n = Add(manual, out, n, cap);
    for (int i = 0; i < arpN; i++)
        if (Host(arp[i], own, mask))
            n = Add(arp[i], out, n, cap);
    for (int k = from; k <= to && !((AaIp)k & mask); k++)
        if (Host((own & mask) | (AaIp)k, own, mask))
            n = Add((own & mask) | (AaIp)k, out, n, cap);
    return n;
}

// ---- the rate (pure)

bool AaRateAdd(AaRate* r, unsigned long now, int len, unsigned long period, AaRate* out)
{
    if (!r->aus && !r->start)
        r->start = r->last = now;
    unsigned long gap = now - r->last;
    if (gap > r->gapMax)
        r->gapMax = gap;
    r->last = now;
    r->aus++;
    r->bytes += (unsigned long)len;
    if (now - r->start < period)
        return false;
    *out = *r;
    memset(r, 0, sizeof(*r));
    r->start = r->last = now;
    return true;
}

void AaRateNumbers(const AaRate& p, int* fpsX10, int* kbps)
{
    unsigned long ms = p.last - p.start;
    *fpsX10 = ms ? (int)((unsigned long)p.aus * 10000 / ms) : 0;
    *kbps = ms ? (int)(p.bytes / ms * 8 + p.bytes % ms * 8 / ms) : 0;
}

// ---- the socket

bool AaTcpStart()
{
    static bool s_up;
    WSADATA w;
    if (!s_up)
        s_up = WSAStartup(MAKEWORD(2, 2), &w) == 0;
    return s_up;
}

int AaTcpSafe(int (*fn)(void*), void* arg)
{
    __try {
        return fn(arg);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        WSASetLastError(WSAECONNABORTED);
        return -1;
    }
}

struct IoArg {   // a socket's call: what it is given
    SOCKET             s;
    char*              buf;
    int                len;
    const sockaddr_in* to;
};
static int IoConnect(void* p) { IoArg* a = (IoArg*)p; return connect(a->s, (const sockaddr*)a->to, sizeof(*a->to)); }
static int IoRecv(void* p)    { IoArg* a = (IoArg*)p; return recv(a->s, a->buf, a->len, 0); }
static int IoSend(void* p)    { IoArg* a = (IoArg*)p; return send(a->s, a->buf, a->len, 0); }
static int IoAccept(void* p)  { IoArg* a = (IoArg*)p; return (int)accept(a->s, NULL, NULL); }

static int Ready(unsigned int sock, bool write, long ms)   // 1 ready, 0 not within ms, -1 failed
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET((SOCKET)sock, &set);
    timeval tv = { ms / 1000, ms % 1000 * 1000 };
    int r = select(0, write ? NULL : &set, write ? &set : NULL, NULL, &tv);
    return r < 0 ? -1 : r > 0;
}

static SOCKET Start(AaIp ip, int port)   // a connection begun (non-blocking); INVALID_SOCKET - failed at once
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    u_long nb = 1;
    if (s == INVALID_SOCKET || ioctlsocket(s, FIONBIO, &nb) != 0) {
        if (s != INVALID_SOCKET)
            closesocket(s);
        return INVALID_SOCKET;
    }
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(ip);
    IoArg io = { s, NULL, 0, &a };
    if (AaTcpSafe(IoConnect, &io) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static int Pending(SOCKET* s, int k, fd_set* w, fd_set* e)   // the sockets still connecting into both sets: their count
{
    FD_ZERO(w);
    FD_ZERO(e);
    int n = 0;
    for (int i = 0; i < k; i++)
        if (s[i] != INVALID_SOCKET) {
            FD_SET(s[i], w);
            FD_SET(s[i], e);
            n++;
        }
    return n;
}

static int Connected(SOCKET* s, int k, fd_set* w, fd_set* e)   // the first connected; the refused closed
{
    for (int i = 0; i < k; i++)
        if (s[i] != INVALID_SOCKET && FD_ISSET(s[i], w))
            return i;
    for (int i = 0; i < k; i++)
        if (s[i] != INVALID_SOCKET && FD_ISSET(s[i], e)) {
            closesocket(s[i]);
            s[i] = INVALID_SOCKET;
        }
    return -1;
}

static int Wait(SOCKET* s, int k, int waitMs)   // the first of s connected within waitMs, -1 none
{
    DWORD t0 = GetTickCount();
    for (;;) {
        fd_set w, e;
        long left = waitMs - (long)(GetTickCount() - t0);
        if (!Pending(s, k, &w, &e) || left <= 0)
            return -1;
        timeval tv = { left / 1000, left % 1000 * 1000 };
        if (select(0, NULL, &w, &e, &tv) <= 0)
            return -1;
        int i = Connected(s, k, &w, &e);
        if (i >= 0)
            return i;
    }
}

static int Round(const AaIp* ips, int k, int port, int waitMs, unsigned int* won)   // one batch: its index, -1 none
{
    SOCKET s[AA_TCP_BATCH];
    for (int i = 0; i < k; i++)
        s[i] = Start(ips[i], port);
    int found = Wait(s, k, waitMs);
    for (int i = 0; i < k; i++)
        if (i != found && s[i] != INVALID_SOCKET)
            closesocket(s[i]);
    if (found >= 0)
        *won = (unsigned int)s[found];
    return found;
}

static void Tune(unsigned int sock)   // a session's socket
{
    BOOL on = TRUE;   // (the touches at once, not gathered)
    setsockopt((SOCKET)sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&on, sizeof(on));
    int room = 65536;   // (the video's bursts)
    setsockopt((SOCKET)sock, SOL_SOCKET, SO_RCVBUF, (const char*)&room, sizeof(room));
}

int AaTcpFind(AaTcp* t, const AaIp* ips, int n, int port, int batch, int waitMs)
{
    t->sock = ~0u;
    batch = batch < 1 ? 1 : batch > AA_TCP_BATCH ? AA_TCP_BATCH : batch;
    for (int at = 0; at < n; at += batch) {
        int found = Round(ips + at, n - at < batch ? n - at : batch, port, waitMs, &t->sock);
        if (found >= 0) {
            Tune(t->sock);
            return at + found;
        }
    }
    return -1;
}

unsigned int AaTcpListen(int port)
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (s != INVALID_SOCKET && (bind(s, (sockaddr*)&a, sizeof(a)) != 0 || listen(s, 2) != 0)) {
        closesocket(s);
        s = INVALID_SOCKET;
    }
    return s == INVALID_SOCKET ? ~0u : (unsigned int)s;
}

bool AaTcpAccept(unsigned int listener, AaTcp* t, int waitMs)
{
    t->sock = ~0u;
    if (listener == ~0u || Ready(listener, false, waitMs) <= 0)
        return false;
    IoArg io = { (SOCKET)listener, NULL, 0, NULL };
    SOCKET s = (SOCKET)AaTcpSafe(IoAccept, &io);
    u_long nb = 1;   // (as AaTcpFind's: AaTcpRead / AaTcpWrite wait with select)
    if (s == INVALID_SOCKET || ioctlsocket(s, FIONBIO, &nb) != 0) {
        if (s != INVALID_SOCKET)
            closesocket(s);
        return false;
    }
    t->sock = (unsigned int)s;
    Tune(t->sock);
    return true;
}

int AaTcpRead(void* ctx, u8* buf, int cap)
{
    AaTcp* t = (AaTcp*)ctx;
    if (t->sock == ~0u)
        return -1;
    int r = Ready(t->sock, false, t->waitMs);
    if (r <= 0)
        return r;
    IoArg io = { (SOCKET)t->sock, (char*)buf, cap, NULL };
    int k = AaTcpSafe(IoRecv, &io);
    if (k > 0)
        return k;
    return k < 0 && WSAGetLastError() == WSAEWOULDBLOCK ? 0 : -1;
}

bool AaTcpWrite(void* ctx, const u8* buf, int len)
{
    AaTcp* t = (AaTcp*)ctx;
    DWORD t0 = GetTickCount();
    for (int at = 0; at < len && t->sock != ~0u;) {
        IoArg io = { (SOCKET)t->sock, (char*)buf + at, len - at, NULL };
        int k = AaTcpSafe(IoSend, &io);
        if (k > 0) {
            at += k;
            continue;
        }
        long left = AA_TCP_WRITE_MS - (long)(GetTickCount() - t0);
        if (WSAGetLastError() != WSAEWOULDBLOCK || left <= 0 || Ready(t->sock, true, left) <= 0)
            return false;
    }
    return t->sock != ~0u;
}

void AaTcpClose(AaTcp* t)
{
    if (t->sock != ~0u)
        closesocket((SOCKET)t->sock);
    t->sock = ~0u;
}

// ---- the unit's access point

#ifdef UNDER_CE
static const REGSAM kRead = 0;   // (CE: must be 0)
#else
static const REGSAM kRead = KEY_READ;
#endif

static AaIp RegIp(HKEY key, const wchar_t* name, AaIp dflt)   // REG_SZ / REG_MULTI_SZ (its first) "a.b.c.d"
{
    wchar_t w[40];
    DWORD size = sizeof(w) - sizeof(wchar_t);
    memset(w, 0, sizeof(w));
    char a[40];
    AaIp ip;
    if (RegQueryValueEx(key, name, NULL, NULL, (LPBYTE)w, &size) != ERROR_SUCCESS ||
        !WideCharToMultiByte(CP_ACP, 0, w, -1, a, sizeof(a), NULL, NULL) || !AaParseIp(a, &ip))
        return dflt;
    return ip;
}

static int RegInt(HKEY key, const wchar_t* name, int dflt)
{
    DWORD v = 0, size = sizeof(v);
    return RegQueryValueEx(key, name, NULL, NULL, (LPBYTE)&v, &size) == ERROR_SUCCESS ? (int)v : dflt;
}

void AaWifiNet(AaIp* own, AaIp* mask, int* from, int* to, void* root)
{
    HKEY top = root ? (HKEY)root : HKEY_LOCAL_MACHINE;
    *own = 0xC0A80101;   // the firmware's (Comm\WFIL\NDCUFMP1\Parms\TCPIP)
    *mask = 0xFFFFFF00;
    *from = 100;
    *to = 199;
    HKEY cs, ip;
    if (RegOpenKeyEx(top, L"Comm\\ConnectionSharing", 0, kRead, &cs) != ERROR_SUCCESS)
        return;
    *from = RegInt(cs, L"DhcpAllocationStartRange", *from);
    *to = RegInt(cs, L"DhcpAllocationEndRange", *to);
    wchar_t iface[64], path[128] = L"";
    DWORD size = sizeof(iface) - sizeof(wchar_t);
    memset(iface, 0, sizeof(iface));
    bool named = RegQueryValueEx(cs, L"PrivateInterface", NULL, NULL, (LPBYTE)iface, &size) == ERROR_SUCCESS;
    RegCloseKey(cs);
    _snwprintf(path, 127, L"Comm\\%s\\Parms\\TCPIP", iface);
    if (!named || RegOpenKeyEx(top, path, 0, kRead, &ip) != ERROR_SUCCESS)
        return;
    *own = RegIp(ip, L"IpAddress", *own);
    *mask = RegIp(ip, L"Subnetmask", *mask);
    RegCloseKey(ip);
}

struct NetRow {   // MIB_IPNETROW
    DWORD index, physLen;
    BYTE  phys[8];   // (not read: no MACs)
    DWORD addr, type;
};
static int Rows(const DWORD* table, AaIp* out, int cap)   // the table's valid addresses: their count
{
    const NetRow* row = (const NetRow*)(table + 1);
    int n = 0;
    for (DWORD i = 0; i < table[0] && i < 128 && n < cap; i++)
        if (row[i].type != 2)   // (2: invalid)
            out[n++] = ntohl(row[i].addr);
    return n;
}

typedef DWORD (WINAPI* GetTableFn)(void* table, ULONG* size, BOOL order);   // GetIpNetTable

static DWORD s_table[1 + 6 * 128];   // (its count, then up to 128 ARP rows of 6 DWORDs)

// iphlpapi's table getter name into s_table, then its rows by rows(): their count; -1: no iphlpapi / no such getter
static int Table(const char* name, int (*rows)(const DWORD*, AaIp*, int), AaIp* out, int cap)
{
    HMODULE dll = LoadLibrary(L"iphlpapi.dll");
    wchar_t w[32];
    _snwprintf(w, 31, L"%S", name);
    w[31] = 0;
#ifdef UNDER_CE
    GetTableFn get = dll ? (GetTableFn)GetProcAddress(dll, w) : NULL;
#else
    GetTableFn get = dll ? (GetTableFn)GetProcAddress(dll, name) : NULL;
#endif
    if (!get) {
        if (dll)
            FreeLibrary(dll);
        return -1;
    }
    ULONG size = sizeof(s_table);
    int n = get(s_table, &size, FALSE) == NO_ERROR ? rows(s_table, out, cap) : 0;
    FreeLibrary(dll);
    return n;
}

int AaArpTable(AaIp* out, int cap)
{
    return Table("GetIpNetTable", Rows, out, cap);
}

bool AaMacOf(const void* adapters, AaIp own, u8* mac)
{
    for (const IP_ADAPTER_INFO* a = (const IP_ADAPTER_INFO*)adapters; a; a = a->Next)
        for (const IP_ADDR_STRING* s = &a->IpAddressList; s; s = s->Next) {
            AaIp ip;
            if (a->AddressLength == 6 && AaParseIp(s->IpAddress.String, &ip) && ip == own) {
                memcpy(mac, a->Address, 6);
                return true;
            }
        }
    return false;
}

typedef DWORD (WINAPI* GetAdaptersFn)(IP_ADAPTER_INFO* list, ULONG* size);

bool AaAdapterMac(AaIp own, u8* mac)
{
    static IP_ADAPTER_INFO s_list[8];
    HMODULE dll = LoadLibrary(L"iphlpapi.dll");
#ifdef UNDER_CE
    GetAdaptersFn get = dll ? (GetAdaptersFn)GetProcAddress(dll, L"GetAdaptersInfo") : NULL;
#else
    GetAdaptersFn get = dll ? (GetAdaptersFn)GetProcAddress(dll, "GetAdaptersInfo") : NULL;
#endif
    ULONG size = sizeof(s_list);
    bool ok = get && get(s_list, &size) == NO_ERROR && AaMacOf(s_list, own, mac);
    if (dll)
        FreeLibrary(dll);
    return ok;
}
