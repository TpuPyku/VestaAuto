// cpcproto.h - the Carlinkit adapter's frames (CPC200-CCPA / Autokit, USB 1314:1520/1521: CarPlay and Android Auto
// for head units; as tools/cpc_probe.py on the PC 2026-12-14, where they were proved with the adapter). Pure: no I/O.
//
// A frame: 16 bytes little-endian - the magic 55AA55AA, the payload's length, the type, the type ^ FFFFFFFF; then the
// payload. The adapter is an untrusted device: a header that is not one is skipped to the next magic (resync), a
// length over CPC_MAX_LEN is no header, a message longer than the reader's room is dropped whole.
#ifndef CPCPROTO_H
#define CPCPROTO_H

typedef unsigned char u8;

enum { CPC_HEADER = 16, CPC_MAGIC = 0x55AA55AA, CPC_MAX_LEN = 4 * 1024 * 1024 };
enum {   // the types (the unknown 0x23..0x26, 0xA3 seen too; 0x24 - the phone's MAC as text)
    CPC_OPEN = 0x01, CPC_PLUGGED = 0x02, CPC_PHASE = 0x03, CPC_UNPLUGGED = 0x04, CPC_TOUCH = 0x05, CPC_VIDEO = 0x06,
    CPC_AUDIO = 0x07, CPC_COMMAND = 0x08, CPC_BT_ADDR = 0x0D, CPC_BT_PIN = 0x0E, CPC_BT_NAME = 0x12,
    CPC_BT_PAIRED = 0x18, CPC_BOX_SETTINGS = 0x19, CPC_MEDIA_DATA = 0x2A, CPC_SEND_FILE = 0x99, CPC_HEARTBEAT = 0xAA,
    CPC_VERSION = 0xCC
};
enum { CPC_PHONE_CARPLAY = 3, CPC_PHONE_AA = 5 };   // CPC_PLUGGED's first word
enum { CPC_VIDEO_HEAD = 20, CPC_AUDIO_HEAD = 12 };   // the video's / sound's own header before the H.264 / PCM
enum { CPC_HEARTBEAT_MS = 2000 };   // without it the adapter restarts every ~12 s

// ---- writing: each returns the frame's length in out, 0 - no room
int CpcFrame(u8* out, int cap, unsigned type, const void* payload, int len);
int CpcInt(u8* out, int cap, unsigned type, int v);   // a payload of one 32-bit word (a command, a file's value)
int CpcSendFile(u8* out, int cap, const char* name, const void* content, int len);   // a file into the adapter
// The set-up, frame by frame as the PC's probe: i from 0; 0 - no more (or no room). aa: Android Auto (else CarPlay);
// now - the unit's time (Unix seconds); 800x480 at 30 fps.
int CpcInitFrame(int i, u8* out, int cap, bool aa, unsigned now);

// ---- reading: the bytes from the adapter into the reader's room, the whole messages out of it
struct CpcMsg {
    unsigned  type;
    const u8* p;     // the payload (in the reader's room: until the next CpcSpace)
    int       len;
};
struct CpcReader {
    u8*      buf;
    int      cap, pos, n;   // the room; the bytes not yet taken: buf[pos..n)
    unsigned skip;          // a message too long for the room: its bytes still to drop
    int      resyncs, dropped;   // breaks of the stream (skipped to the next magic); messages too long (dropped)
    bool     lost;          // within a break
};
void CpcReaderInit(CpcReader* r, u8* buf, int cap);
u8*  CpcSpace(CpcReader* r, int* room);   // where the next bytes go (the taken ones dropped first); then CpcGot
void CpcGot(CpcReader* r, int k);
bool CpcTake(CpcReader* r, CpcMsg* m);    // the next whole message; false - more bytes needed

// ---- the payloads (false: too short)
// Video (CPC_VIDEO) and sound (CPC_AUDIO): their own header's words and the data after it - the H.264 (Annex B) / the
// PCM; false - another type, or shorter than its header
enum { CPC_V_WIDTH = 0, CPC_V_HEIGHT = 1, CPC_A_DECODE = 0, CPC_A_TYPE = 2 };   // f[]: (CPC_AUDIO's f[1] - the volume, a float)
struct CpcMedia {
    int       f[CPC_VIDEO_HEAD / 4];
    const u8* data;
    int       len;
};
bool CpcMediaOf(const CpcMsg& m, CpcMedia* md);
bool CpcWord(const CpcMsg& m, int* v);    // the payload's first 32-bit word (Plugged, Phase, Command)
// The first SPS's profile_idc and level_idc in an Annex B buffer; false - no SPS
bool CpcSpsProfile(const u8* au, int n, int* profile, int* level);
// For the log: the payload as text, printable ASCII only, cut to cap - 1; in JSON (BoxSettings) the string values of
// keys that may name a person or a device (name, mac, addr, ssid, pass, pin, uuid, serial, imei, phone) hidden ("*")
void CpcSafeText(const u8* p, int len, char* out, int cap);

#endif
