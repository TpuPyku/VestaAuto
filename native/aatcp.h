// aatcp.h - Android Auto over Wi-Fi, the probe (2026-12-03, the user: "let's bring Android Auto up over Wi-Fi"): the
// unit's own access point (VestaHome's), the phone on it with Android Auto's developer "Start head unit server" (it
// listens on TCP 5277); the unit connects and runs the same session as over the cable (aasession.h AaLink). Here: the
// phone's address among the access point's (pure), the link over a socket, the video's rate for the log (pure).
#ifndef AATCP_H
#define AATCP_H

#include "aaproto.h"   // u8

typedef unsigned long AaIp;   // an IPv4 address, host order (192.168.1.1 = 0xC0A80101); 0 - none
enum { AA_WIFI_PORT = 5277, AA_TCP_BATCH = 16, AA_TCP_WRITE_MS = 3000, AA_WIFI_MAX = 300 };

// "192.168.1.1" (spaces before it and anything after it allowed) - false: not an address
bool AaParseIp(const char* s, AaIp* ip);
void AaIpText(AaIp ip, char* out);   // out: 16 bytes
// key=text in an ini's text: the value to its line's end into out (cut at cap - 1); false - no such key (out "")
bool AaIniText(const char* text, const char* key, char* out, int cap);
// key=address in an ini's text (VestaAuto.ini beside the exe: "wifi_ip=192.168.1.150", the phone's address by hand);
// 0 - none
AaIp AaIniIp(const char* text, const char* key);
// The pixel told to the phone (aaproto.h AA_PIXEL_ASPECT_E4) by VestaAuto.ini's text (NULL - no ini): "pixel_aspect=0"
// - 0, not told (a phone that draws it wrong); anything else, no key - AA_PIXEL_ASPECT_E4.
int  AaIniPixelAspect(const char* text);

// The addresses to try, in order: the one by hand (0 - none), the unit's gateways (gw: its default routes' next hops -
// the unit a client of the phone's hotspot: the phone itself; any net), the unit's ARP table's in the access point's
// net, then the net's DHCP range (from..to: its host numbers); each once, never the unit's own, the net's own or its
// broadcast. Their count (<= cap).
int AaWifiCandidates(AaIp manual, const AaIp* gw, int gwN, const AaIp* arp, int arpN, AaIp own, AaIp mask, int from,
                     int to, AaIp* out, int cap);
// The default routes' next hops of a MIB_IPFORWARDTABLE (its count, then rows of 14 DWORDs): their count (<= cap)
int AaRoutes(const DWORD* table, AaIp* out, int cap);

// The video's rate over the link: its access units and bytes, the longest gap between two (2.4 GHz judged by it)
struct AaRate {
    unsigned long start, last, gapMax, bytes;
    int           aus;
};
// One unit of len bytes at now (ms). period ms since the first: true, *out the period's numbers, r begun anew at now.
bool AaRateAdd(AaRate* r, unsigned long now, int len, unsigned long period, AaRate* out);
// A period's frames a second (x 10) and kbit/s
void AaRateNumbers(const AaRate& p, int* fpsX10, int* kbps);

// ---- the socket (WS2)

struct AaTcp {
    unsigned int sock;     // ~0u - none
    int          waitMs;   // a read's wait with nothing (1000: as AOA1: gives 0 after 1 s)
};
bool AaTcpStart();   // WSAStartup, once
// Connects to the first of ips that takes TCP on port, `batch` tried at once, each round waiting up to waitMs: its
// index (t->sock connected), -1 none
int  AaTcpFind(AaTcp* t, const AaIp* ips, int n, int port, int batch, int waitMs);
int  AaTcpRead(void* t, u8* buf, int cap);         // AaLink's: > 0 bytes, 0 nothing within waitMs, < 0 gone
bool AaTcpWrite(void* t, const u8* buf, int len);  // all of it within AA_TCP_WRITE_MS - false: gone
void AaTcpClose(AaTcp* t);
// The unit the server (wireless Android Auto, aawl.h: the phone connects to the unit): a socket listening on port on
// every address (0: any port); ~0u - none (the port taken)
unsigned int AaTcpListen(int port);
// A connection taken within waitMs: true, t->sock it (as AaTcpFind's: no delay, a big read room); false - t->sock none
bool AaTcpAccept(unsigned int listener, AaTcp* t, int waitMs);

// ---- the unit's access point (the registry: Comm\ConnectionSharing, its private interface's TCPIP; the firmware's
// 192.168.1.1/24, .100-.199 when not there) and its ARP table (iphlpapi.dll's GetIpNetTable, loaded at run time)
// root: the registry's top (NULL - HKEY_LOCAL_MACHINE; the test's own key)
void AaWifiNet(AaIp* own, AaIp* mask, int* from, int* to, void* root = 0);
int  AaArpTable(AaIp* out, int cap);   // -1: no iphlpapi / GetIpNetTable
int  AaGateways(AaIp* out, int cap);   // the unit's default routes' next hops (GetIpForwardTable); -1: none to ask
// The MAC of the unit's adapter that has the address own (the access point's: the BSSID told to the phone), through
// iphlpapi's GetAdaptersInfo (loaded at run time); false - none
bool AaAdapterMac(AaIp own, u8* mac);
bool AaMacOf(const void* adapters, AaIp own, u8* mac);   // the same in an IP_ADAPTER_INFO list (pure)

#endif
