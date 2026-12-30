// aawl.h - wireless Android Auto's start over Bluetooth (2026-12-08, the user: "добавляй бт для АА"): a phone paired
// with the unit finds Android Auto's service in the unit's SDP (the 128-bit UUID 4de17a00-52cb-11e6-bdf4-0800200c9a66)
// and opens RFCOMM to it; the unit tells it where to connect (its address on its own access point, TCP 5288) and,
// asked, the access point's network; the phone joins it and connects over TCP - then the same session as by cable
// (aasession.h AaLink, the unit the TCP server). Described by the open dongles (WirelessAndroidAutoDongle, aa-proxy-rs);
// not yet seen on the unit. Pure: no I/O.
//
// A frame on RFCOMM: the body's length (2 bytes big-endian), the message's id (2 bytes big-endian), the protobuf body.
#ifndef AAWL_H
#define AAWL_H

#include "aaproto.h"   // AaBuf, the protobuf wire format

enum {   // the messages
    AAWL_START_REQUEST = 1,     // the unit's first: WifiStartRequest {1 ip_address, 2 port}
    AAWL_INFO_REQUEST = 2,      // the phone asks for the network
    AAWL_INFO_RESPONSE = 3,     // WifiInfoResponse {1 ssid, 2 key, 3 bssid, 4 security_mode, 5 access_point_type}
    AAWL_VERSION_REQUEST = 4,
    AAWL_VERSION_RESPONSE = 5,
    AAWL_CONNECT_STATUS = 6,    // the phone: WifiConnectStatus {1 status}
    AAWL_START_RESPONSE = 7,    // the phone: WifiStartResponse {1 ip_address, 2 port, 3 status}
    AAWL_PING_REQUEST = 8,
    AAWL_PING_RESPONSE = 9
};
enum { AAWL_PORT = 5288, AAWL_WPA2_PERSONAL = 8, AAWL_DYNAMIC = 1, AAWL_ROOM = 1024 };

struct AawlNet {   // what the phone is told
    char ip[16];   // the unit's address on its access point
    int  port;
    char ssid[33], key[65], bssid[18];   // the access point's (bssid: its MAC, "00:11:22:aa:bb:cc")
};
void AawlStartRequest(AaBuf* b, const AawlNet& net);
void AawlInfoResponse(AaBuf* b, const AawlNet& net);   // WPA2 personal, dynamic

// The phone's bytes gathered into frames
struct AawlIn {
    u8  d[AAWL_ROOM];
    int n;
};
bool AawlPut(AawlIn* in, const u8* p, int n);   // false: more than the room (all dropped)
// The first whole frame out: its id, its body into body (AAWL_ROOM), its length. false: none yet (a frame over the
// room: all dropped).
bool AawlTake(AawlIn* in, int* id, u8* body, int* len);

struct AawlNote {   // one message of the phone's, for the log
    int  id, status;   // status: the start response's / the connect status's, -1 none
    char ip[16];       // the start response's address ("" none)
};
// The answer to one of the phone's messages into reply (nothing when it needs none): the network for the info request,
// the ping's body back for a ping.
void AawlAnswer(const AawlNet& net, int id, const u8* body, int len, AaBuf* reply, AawlNote* note);

// The SDP record of the service on an RFCOMM channel: its attributes (id, the data element's bytes)
enum { AAWL_ATTRS = 4 };
struct AawlAttr {
    unsigned short id, len;
    u8             v[32];
};
void AawlSdp(int channel, AawlAttr* out);   // service class (the UUID), protocols, browse group, name

// The wireless start wanted (the Bluetooth service shown, VestaHome's access point asked for): the button on Wi-Fi and
// not held, no session by cable, and - our screen open, a session over Wi-Fi, or either of them less than kAawlKeepMs ago
// (sinceMs). Away for longer - all let go: the phone not called (the user 2026-12-28).
enum { kAawlKeepMs = 60000 };
struct AawlState { bool on, held, shown, session, cable; unsigned long sinceMs; };
bool AawlWanted(const AawlState& s);

// The phone's channel to be closed by us, so that it calls anew (HU 2026-12-30: a session over Wi-Fi lost, the channel
// left open - the phone took the session for a live one and never came back, the button did nothing): the button pressed,
// the wireless start no longer wanted, or the session lost (not ended by the phone's goodbye) kAawlLostMs ago.
enum { kAawlLostMs = 3000 };
struct AawlChan { bool kick, wanted, ran, session, bye; unsigned long overMs; };   // ran: a session since it opened
bool AawlChanOver(const AawlChan& c);

// The unit's access point to be raised anew: a phone that went without a goodbye stays in its list, and it is refused
// (association status 16) until then, the driver's memory running out meanwhile (HU 2026-12-30). lost - the session's
// loss just seen; fails - the phone's joins failed in a row: after every second one.
bool AawlApAnew(bool lost, int fails);

void AawlMacText(const u8* mac, char* out);   // "00:1a:2b:c4:ff:09" (out: 18 bytes)
// VestaHome.ini's access point (wifi.ap.ssid, "VestaHome" when none; wifi.ap.pass): false - no password of 8+ there
bool AawlApConf(const char* ini, char* ssid, char* key);

#endif
