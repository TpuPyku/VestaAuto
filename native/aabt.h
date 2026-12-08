// aabt.h - the unit's side of wireless Android Auto on Bluetooth (aawl.h): an RFCOMM server channel with an SDP record
// of Android Auto's UUID, through the unit's stack (btapi.dll, iAnywhere Blue SDK; VestaHome btrf.h is its client
// side). The calls' arguments read in Ghidra 2026-12-08 (btapi.dll -> XBT1: -> xBtProt.dll WRF_*/BtSdp*); NOT YET
// SEEN ON THE UNIT - each step logs its status. The channel's events come on btapi's thread (AaBtOnEvent); the
// phone's open is accepted on the caller's (AaBtWait), its bytes go through a ring.
#ifndef AABT_H
#define AABT_H

#include "aaproto.h"   // u8

typedef void (*AaBtEventFn)(const unsigned char* ev);
typedef void (*AaBtLogFn)(const wchar_t* fmt, ...);

// btapi.dll's calls used (the table lets the PC test stand in for the stack). Statuses: 0 done, 2 pending.
struct AaBtApi {
    int (*Startup)();                                    // BT_Startup
    int (*Cleanup)();                                    // BT_Cleanup
    int (*RegisterUser)(AaBtEventFn cb, int* user);      // BTRF_RegisterUser
    int (*DeregisterUser)(int user);
    // BTRF_RegisterServerChannelEx: user, frame size (23..2011), priority, context (back in the events at 8),
    // server channel (in: 0 - a new one; out: its number 1..30), -> the channel, security profile (4: the serial
    // port's), credits
    int (*RegisterServer)(int user, int frame, int prio, int ctx, int* server, int* chan, int sec, int credit);
    int (*DeregisterService)(int user, int server);      // BTRF_DeregisterService (the server channel's number)
    int (*AcceptChannel)(int chan);                      // BTRF_AcceptChannel (on the open's request)
    int (*SendData)(int chan, const void* p, int n, int tag);
    int (*CloseChannel)(int chan);
    int (*AdvanceCredit)(int chan, int n);
    int (*SdpCreate)(int* rec);                          // SDPCreateRecord
    // SDPAddAttribute: the attribute's id in the low 16 bits, its length in the high; the data element's bytes
    int (*SdpAdd)(int rec, unsigned long idLen, const void* value);
    int (*SdpCommit)(int rec);                           // SDPCommitRecord: the record offered
    int (*SdpDelete)(int rec);
};

// The channel's events (Blue SDK RFEVENT_*): the code in byte 0, the context at 8, for data its length (16 bits) at
// 0x0C and a pointer to it at 0x10
enum { AABT_EV_OPEN_IND = 1, AABT_EV_OPEN = 2, AABT_EV_CLOSED = 4, AABT_EV_DATA = 5 };
enum { AABT_FRAME = 127, AABT_RING = 2048 };

bool AaBtLoad(AaBtApi* api);   // btapi.dll (false: none, or a call missing)
// The server up: the stack, a user, a new server channel, its SDP record (aawl.h AawlSdp). Up already: all let go
// first. false: all let go (the log says at which step).
bool AaBtServe(const AaBtApi* api, AaBtLogFn log);
// A phone asks to open: accepted. 1 open, 0 not yet within ms, -1 not serving / closed / the accept refused (served
// anew then: AaBtServe).
int  AaBtWait(int ms);
int  AaBtRead(u8* buf, int cap, int waitMs);   // > 0 bytes, 0 none within waitMs, -1 not open / closed
bool AaBtWrite(const u8* p, int n);            // in AABT_FRAME pieces; false - not open, or the stack refused
void AaBtStop();                               // all let go (the channel closed first)
void AaBtOnEvent(const unsigned char* ev);     // the stack's callback (public for the test)

#endif
