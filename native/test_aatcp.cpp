// Android Auto over Wi-Fi (aatcp.h) on the PC: the phone's address found among the access point's, the video's rate,
// and the link over a real socket - a "phone" listening on this PC's loopback, the addresses before it refusing.
#include <winsock2.h>
#include <windows.h>
#include <iptypes.h>
#include <stdio.h>
#include <string.h>
#include "aatcp.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static const AaIp kOwn = 0xC0A80101, kMask = 0xFFFFFF00;   // 192.168.1.1/24

static void TestParse()
{
    AaIp ip = 7;
    Check(AaParseIp("192.168.1.150", &ip) && ip == 0xC0A80196, "an address read");
    Check(AaParseIp("  10.0.0.2\r\n", &ip) && ip == 0x0A000002, "spaces before it and the line's end after it");
    static const char* kBad[] = { "192.168.1", "192.168.1.256", "", "a.b.c.d", "1..2.3", "1.2.3.4.5", "1.2.3.1234" };
    int taken = 0;   // (three parts, a part over 255, nothing, letters, an empty part, five parts, four digits)
    for (int i = 0; i < 7; i++)
        taken += AaParseIp(kBad[i], &ip);
    Check(taken == 0 && ip == 0x0A000002, "not an address: none taken, the address before it kept");
    Check(AaParseIp("0.0.0.0", &ip) && ip == 0 && AaParseIp("255.255.255.255", &ip) && ip == 0xFFFFFFFF,
          "the edges: 0 and 255 in each part");
}

static void TestIni()
{
    char t[16];
    AaIpText(0xC0A80196, t);
    Check(!strcmp(t, "192.168.1.150"), "an address written");
    Check(AaIniIp("; the phone\r\nwifi_ip=192.168.1.120\r\nother=1\r\n", "wifi_ip") == 0xC0A80178,
          "the ini's line found among others");
    Check(AaIniIp("xwifi_ip=192.168.1.120\r\n", "wifi_ip") == 0 && AaIniIp("wifi_ip=no\r\n", "wifi_ip") == 0 &&
          AaIniIp("", "wifi_ip") == 0, "the ini: another key that ends the same, not an address, empty - none");
    Check(AaIniIp("a=1\nwifi_ip=10.1.2.3", "wifi_ip") == 0x0A010203, "the ini: the key on a later line (LF only)");
}

static void TestIniText()
{
    char v[8] = "x";
    Check(AaIniText("a=1\r\nkey=two words\r\n", "key", v, 8) && !strcmp(v, "two wor"),
          "a key's text: to the line's end, cut to its room");
    Check(AaIniText("key=\nkey=2", "key", v, 8) && !v[0], "an empty value: there, empty (the first line's)");
    strcpy(v, "old");
    Check(!AaIniText("xkey=1\nkeys=2\n", "key", v, 8) && !v[0], "other keys only: none, empty (the old text gone)");
}

static void TestIniPixelAspect()
{
    Check(AaIniPixelAspect(NULL) == AA_PIXEL_ASPECT_E4 && AaIniPixelAspect("wifi_ip=10.1.2.3\r\n") == AA_PIXEL_ASPECT_E4,
          "pixel aspect: no ini, no key - the phone told the unit's pixel (on by default)");
    Check(AaIniPixelAspect("a=1\r\npixel_aspect=0\r\n") == 0, "pixel aspect: pixel_aspect=0 - not told (off)");
    Check(AaIniPixelAspect("pixel_aspect=1\r\n") == AA_PIXEL_ASPECT_E4 && AaIniPixelAspect("pixel_aspect=\r\n") ==
          AA_PIXEL_ASPECT_E4, "pixel aspect: any other value - told");
    Check(AA_PIXEL_ASPECT_E4 == 11060, "pixel aspect: 153 mm / 800 over 83 mm / 480, x 1e4");
}

static void TestCandidates()
{
    AaIp arp[] = { 0xC0A80180, 0xC0A80101, 0x0A000005, 0xC0A801FF, 0xC0A80100, 0xC0A80165 };
    AaIp out[AA_WIFI_MAX];
    int n = AaWifiCandidates(0, NULL, 0, arp, 6, kOwn, kMask, 100, 199, out, AA_WIFI_MAX);
    Check(n == 100, "the ARP table's in the net, then the DHCP range, each once: 100");
    Check(out[0] == 0xC0A80180 && out[1] == 0xC0A80165, "the ARP table's first (its order)");
    Check(out[2] == 0xC0A80164 && out[3] == 0xC0A80166 && out[n - 1] == 0xC0A801C7,
          "then the range from .100 to .199 without those tried already");
    bool bad = false;
    for (int i = 0; i < n; i++)
        bad |= out[i] == kOwn || out[i] == 0xC0A80100 || out[i] == 0xC0A801FF || (out[i] & kMask) != (kOwn & kMask);
    Check(!bad, "never the unit's own, the net's own, its broadcast or another net");
}

static void TestCandidatesEdges()
{
    AaIp arp[] = { 0xC0A80101, 0xC0A80180, 0x0A000005, 0xC0A801FF, 0xC0A80100, 0xC0A80165 };
    AaIp out[AA_WIFI_MAX];
    int n;
    n = AaWifiCandidates(0x0A000009, NULL, 0, NULL, 0, kOwn, kMask, 1, 3, out, AA_WIFI_MAX);
    Check(n == 3 && out[0] == 0x0A000009 && out[1] == 0xC0A80102 && out[2] == 0xC0A80103,
          "the address by hand first (even another net); the range skips the unit's own .1");
    n = AaWifiCandidates(0xC0A80102, NULL, 0, NULL, 0, kOwn, kMask, 1, 3, out, AA_WIFI_MAX);
    Check(n == 2 && out[0] == 0xC0A80102 && out[1] == 0xC0A80103, "the address by hand not tried twice");
    Check(AaWifiCandidates(kOwn, NULL, 0, NULL, 0, kOwn, kMask, 0, 0, out, AA_WIFI_MAX) == 0,
          "by hand the unit's own: not tried; the range's .0: the net's own");
    n = AaWifiCandidates(0, NULL, 0, arp, 6, kOwn, kMask, 100, 199, out, 3);
    Check(n == 3 && out[2] == 0xC0A80164, "no more than the room");
    Check(AaWifiCandidates(0, NULL, 0, NULL, 0, kOwn, kMask, 250, 300, out, AA_WIFI_MAX) == 5,
          "the range's end past the net's: up to .254 only");
}

static void TestRateNext(AaRate& r);

static void TestGatewayFirst()   // the unit a client of the phone's hotspot (tester 2026-12-04: 10.188.242.60)
{
    AaIp gw[] = { 0x0ABCF201, kOwn, 0, 0x0A000001, 0x0ABCF201 }, arp[] = { 0x0ABCF201, 0xC0A80180 };
    AaIp out[AA_WIFI_MAX];
    int n = AaWifiCandidates(0x0A000009, gw, 5, arp, 2, kOwn, kMask, 1, 0, out, AA_WIFI_MAX);
    Check(n == 4 && out[0] == 0x0A000009 && out[1] == 0x0ABCF201 && out[2] == 0x0A000001 && out[3] == 0xC0A80180,
          "the gateway (the phone's hotspot) right after the address by hand, any net, once; not the unit's own, not 0");
    Check(AaWifiCandidates(0, gw, 4, NULL, 0, kOwn, kMask, 1, 0, out, 1) == 1 && out[0] == 0x0ABCF201,
          "the gateway first when nothing by hand; no more than the room");
}

static void TestRoutes()   // MIB_IPFORWARDTABLE: the count, then rows of 14 DWORDs (dest, mask, policy, next hop, ...)
{
    static DWORD t[1 + 66 * 14];
    memset(t, 0, sizeof(t));
    t[0] = 4;
    DWORD* r = t + 1;
    r[56 + 3] = htonl(0x0A000063);                                       // past the count: not read
    r[3] = htonl(0x0ABCF201);                                            // the default route: via the phone
    r[14] = htonl(0x0ABCF200), r[15] = htonl(0xFFFFFF00), r[17] = htonl(0x0ABCF23C);   // its net: not a default
    r[28 + 3] = 0;                                                       // a default without a next hop
    r[42 + 3] = htonl(0xC0A80101);                                       // another default
    AaIp out[4];
    int n = AaRoutes(t, out, 4);
    Check(n == 2 && out[0] == 0x0ABCF201 && out[1] == 0xC0A80101, "the default routes' next hops, in order");
    Check(AaRoutes(t, out, 1) == 1, "no more than the room");
    for (int i = 4; i < 66; i++)                                         // a dest with no mask, a mask with dest 0
        r[i * 14 + (i & 1)] = htonl(0x0A000000), r[i * 14 + 3] = htonl(0x0A000063);
    r[64 * 14] = r[64 * 14 + 1] = 0;                                     // a default past 64 rows: not read
    t[0] = 66;
    Check(AaRoutes(t, out, 4) == 2, "not a default: a dest or a mask; no more than 64 rows");
    t[0] = 0;
    Check(AaRoutes(t, out, 4) == 0, "an empty table: none");
    Check(AaGateways(out, 4) >= 0, "the route table read (iphlpapi at run time)");
}

static void TestRate()
{
    AaRate r, p;
    memset(&r, 0, sizeof(r));
    Check(!AaRateAdd(&r, 1000, 5000, 10000, &p), "the first unit: the period begins");
    Check(!AaRateAdd(&r, 1033, 5000, 10000, &p) && !AaRateAdd(&r, 1500, 1000, 10000, &p), "within the period: nothing");
    Check(!AaRateAdd(&r, 10999, 1000, 10000, &p), "one ms before its end: nothing yet");
    Check(AaRateAdd(&r, 11000, 2000, 10000, &p), "the period over: its numbers");
    Check(p.aus == 5 && p.bytes == 14000 && p.start == 1000 && p.last == 11000, "its units and bytes, its time");
    Check(p.gapMax == 9499, "the longest gap between two units");
    int fps, kbps;
    AaRateNumbers(p, &fps, &kbps);
    Check(fps == 5 && kbps == 11, "5 units in 10 s: 0.5 a second (x10: 5); 14000 B: 11 kbit/s");
    TestRateNext(r);
}

static void TestRateNext(AaRate& r)
{
    AaRate p;
    int fps, kbps;
    Check(!AaRateAdd(&r, 11033, 1000, 10000, &p) && r.aus == 1 && r.start == 11000 && r.gapMax == 33,
          "the next period begun at the last one's end, the unit that ended it not counted twice");
    AaRate z;
    memset(&z, 0, sizeof(z));
    AaRateNumbers(z, &fps, &kbps);
    Check(fps == 0 && kbps == 0, "no time: no numbers (no division by 0)");
}

// ---- the socket: a phone on the loopback

static SOCKET Listen(int* port)
{
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(0x7F000001);
    bind(l, (sockaddr*)&a, sizeof(a));
    listen(l, 4);
    int len = sizeof(a);
    getsockname(l, (sockaddr*)&a, &len);
    *port = ntohs(a.sin_port);
    return l;
}

static void TestBatchBounds(SOCKET l, const AaIp* ips, int port)   // a batch of 0 or over 16: 1 / 16 at once
{
    AaTcp t2 = { ~0u, 300 }, t3 = { ~0u, 300 };
    Check(AaTcpFind(&t2, ips, 4, port, 0, 2000) == 3 && AaTcpFind(&t3, ips, 4, port, 99, 2000) == 3,
          "a batch out of its bounds: the phone still found");
    AaTcpClose(&t2);
    AaTcpClose(&t3);
    closesocket(accept(l, NULL, NULL));
    closesocket(accept(l, NULL, NULL));
}

static void TestSocket()
{
    Check(AaTcpStart() && AaTcpStart(), "WS2 started (twice: once)");
    int port;
    SOCKET l = Listen(&port);
    AaTcp t = { ~0u, 300 };
    AaIp none[] = { 0x7F000002, 0x7F000003 };
    DWORD t0 = GetTickCount();
    Check(AaTcpFind(&t, none, 2, port, 16, 4000) == -1 && t.sock == ~0u, "nobody there: none, no socket");
    Check(GetTickCount() - t0 < 3900, "all refused: the round not waited out (Windows: ~2 s a refusal on loopback)");
    AaIp ips[] = { 0x7F000002, 0x7F000003, 0x7F000004, 0x7F000001 };
    Check(AaTcpFind(&t, ips, 4, port, 2, 2000) == 3 && t.sock != ~0u, "the phone found: the fourth, in the 2nd round");
    SOCKET p = accept(l, NULL, NULL);
    TestBatchBounds(l, ips, port);
    Check(p != INVALID_SOCKET, "the phone took the connection");
    u8 buf[64];
    t0 = GetTickCount();
    Check(AaTcpRead(&t, buf, sizeof(buf)) == 0 && GetTickCount() - t0 >= 250, "nothing from the phone: 0 after the wait");
    Check(AaTcpWrite(&t, (const u8*)"\x00\x03hello", 7), "written to the phone");
    char got[16] = "";
    int k = recv(p, got, sizeof(got), 0);
    Check(k == 7 && !memcmp(got + 2, "hello", 5), "the phone got it all");
    send(p, "abc", 3, 0);
    Check(AaTcpRead(&t, buf, sizeof(buf)) == 3 && !memcmp(buf, "abc", 3), "the phone's bytes read");
    closesocket(p);
    Check(AaTcpRead(&t, buf, sizeof(buf)) < 0, "the phone gone: < 0");
    AaTcpClose(&t);
    Check(t.sock == ~0u && AaTcpRead(&t, buf, sizeof(buf)) < 0 && !AaTcpWrite(&t, buf, 1),
          "closed: nothing read or written");
    closesocket(l);
}

static void TestServer()   // the unit the server: a phone connects to it (wireless Android Auto)
{
    AaTcp l = { AaTcpListen(0), 0 };
    sockaddr_in a;
    int len = sizeof(a);
    getsockname((SOCKET)l.sock, (sockaddr*)&a, &len);
    Check(l.sock != ~0u && a.sin_port != 0, "listening");
    Check(AaTcpListen(ntohs(a.sin_port)) == ~0u, "the port taken already: none");
    AaTcp t = { 7, 300 };
    DWORD t0 = GetTickCount();
    Check(!AaTcpAccept(l.sock, &t, 200) && t.sock == ~0u && GetTickCount() - t0 >= 150, "nobody came: none, waited");
    SOCKET p = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_addr.s_addr = htonl(0x7F000001);
    Check(connect(p, (sockaddr*)&a, sizeof(a)) == 0, "the phone connected");
    Check(AaTcpAccept(l.sock, &t, 2000) && t.sock != ~0u, "the phone taken");
    send(p, "xyz", 3, 0);
    u8 buf[8];
    Check(AaTcpRead(&t, buf, sizeof(buf)) == 3 && !memcmp(buf, "xyz", 3), "its bytes read");
    Check(AaTcpWrite(&t, (const u8*)"ok", 2) && recv(p, (char*)buf, sizeof(buf), 0) == 2, "written to it");
    closesocket(p);
    AaTcpClose(&t);
    AaTcpClose(&l);
    Check(!AaTcpAccept(l.sock, &t, 10), "no listener: none");
}

static void TestMac()   // the access point's MAC (the phone told it as the BSSID)
{
    IP_ADAPTER_INFO ad[2];
    memset(ad, 0, sizeof(ad));
    ad[0].Next = &ad[1];
    ad[0].AddressLength = 6;
    memset(ad[0].Address, 0x11, 6);
    strcpy(ad[0].IpAddressList.IpAddress.String, "10.0.0.5");
    IP_ADDR_STRING second;
    memset(&second, 0, sizeof(second));
    strcpy(second.IpAddress.String, "192.168.1.1");
    ad[1].AddressLength = 6;
    memcpy(ad[1].Address, "\x00\x1a\x2b\x3c\x4d\x5e", 6);
    strcpy(ad[1].IpAddressList.IpAddress.String, "0.0.0.0");
    ad[1].IpAddressList.Next = &second;
    u8 mac[6] = { 0 };
    Check(AaMacOf(ad, kOwn, mac) && !memcmp(mac, "\x00\x1a\x2b\x3c\x4d\x5e", 6),
          "the adapter with the address (its second): its MAC");
    Check(!AaMacOf(ad, 0x0A000006, mac), "no adapter with it: none");
    ad[1].AddressLength = 8;
    Check(!AaMacOf(ad, kOwn, mac), "not a 6-byte MAC: none");
    Check(!AaMacOf(NULL, kOwn, mac), "no adapters: none");
    Check(!AaAdapterMac(0x7F0000FE, mac), "the PC's adapters: none with such an address");
    char host[256];
    hostent* h = gethostname(host, sizeof(host)) == 0 ? gethostbyname(host) : NULL;
    AaIp pc = h && h->h_addr_list[0] ? ntohl(*(u_long*)h->h_addr_list[0]) : 0;
    Check(pc && pc >> 24 != 127 && AaAdapterMac(pc, mac), "the PC's own address: its adapter's MAC");
}

static void TestUnitNet()   // the PC has no such registry: the firmware's own
{
    AaIp own = 0, mask = 0;
    int from = 0, to = 0;
    AaWifiNet(&own, &mask, &from, &to);
    Check(own == kOwn && mask == kMask && from == 100 && to == 199, "the access point's net: 192.168.1.1/24, .100-.199");
    AaIp arp[AA_WIFI_MAX];
    HKEY root, k;   // the unit's registry made up under the test's own key
    RegCreateKeyEx(HKEY_CURRENT_USER, L"Software\\VestaAutoTest", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &root, NULL);
    AaWifiNet(&own, &mask, &from, &to, root);
    Check(own == kOwn && from == 100, "no ConnectionSharing: the firmware's");
    RegCreateKeyEx(root, L"Comm\\ConnectionSharing", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL);
    DWORD v = 0x70;
    RegSetValueEx(k, L"DhcpAllocationStartRange", 0, REG_DWORD, (const BYTE*)&v, 4);
    RegSetValueEx(k, L"PrivateInterface", 0, REG_SZ, (const BYTE*)L"WFIL\\X1", 16);
    RegCloseKey(k);
    AaWifiNet(&own, &mask, &from, &to, root);
    Check(own == kOwn && from == 0x70 && to == 199, "its range's start read; no interface's key: the firmware's address");
    RegCreateKeyEx(root, L"Comm\\WFIL\\X1\\Parms\\TCPIP", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &k, NULL);
    RegSetValueEx(k, L"IpAddress", 0, REG_MULTI_SZ, (const BYTE*)L"10.0.0.1\0", 20);
    RegSetValueEx(k, L"Subnetmask", 0, REG_SZ, (const BYTE*)L"junk", 10);
    RegCloseKey(k);
    AaWifiNet(&own, &mask, &from, &to, root);
    Check(own == 0x0A000001 && mask == kMask, "the interface's address read (a multi-string); a bad mask: the firmware's");
    RegCloseKey(root);
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm\\WFIL\\X1\\Parms\\TCPIP");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm\\WFIL\\X1\\Parms");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm\\WFIL\\X1");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm\\WFIL");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm\\ConnectionSharing");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest\\Comm");
    RegDeleteKey(HKEY_CURRENT_USER, L"Software\\VestaAutoTest");
    Check(AaArpTable(arp, AA_WIFI_MAX) >= 0, "the ARP table read (iphlpapi at run time)");
    Check(AaArpTable(arp, 0) == 0, "no room: none");
}

int main()
{
    TestParse();
    TestIni();
    TestIniText();
    TestIniPixelAspect();
    TestCandidates();
    TestCandidatesEdges();
    TestGatewayFirst();
    TestRoutes();
    TestRate();
    TestSocket();
    TestServer();
    TestMac();
    TestUnitNet();
    printf("test_aatcp: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
