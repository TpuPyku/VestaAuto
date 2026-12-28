// aaproto.h - the Android Auto protocol's bytes (as tools/aap.py, pb.py, aamsg.py on the PC bench, where they were
// proved with a phone 2026-11-13): frames, the protobuf wire format, the head unit's messages. Pure: no I/O.
//
// A frame: channel, flags (FIRST 1, LAST 2, CONTROL 4 - a channel-control message, ENCRYPTED 8), the payload's length
// (2 bytes big-endian) and, in the first of a message's several frames, the message's whole length (4 bytes); then the
// payload. A message: its id (2 bytes) and a protobuf body.
#ifndef AAPROTO_H
#define AAPROTO_H

typedef unsigned char u8;

enum { AA_FIRST = 1, AA_LAST = 2, AA_CONTROL = 4, AA_ENCRYPTED = 8 };
enum { AA_CH_CONTROL = 0, AA_CH_INPUT = 1, AA_CH_SENSOR = 2, AA_CH_VIDEO = 3, AA_CH_MEDIA = 4, AA_CH_SPEECH = 5,
       AA_CH_SYSTEM = 6, AA_CH_MIC = 7,
       // (2026-11-17, "по максимуму"; aasdk / opencardev aap_protobuf): Bluetooth - the phone takes the car's HFP for
       // calls; the navigation's next turn (as enums, no pictures); what plays; the phone's calls
       AA_CH_BT = 8, AA_CH_NAV = 9, AA_CH_PLAYBACK = 10, AA_CH_PHONE = 11 };
enum {   // the control channel's message ids
    AA_VERSION_REQUEST = 0x01, AA_VERSION_RESPONSE = 0x02, AA_SSL_HANDSHAKE = 0x03, AA_AUTH_COMPLETE = 0x04,
    AA_DISCOVERY_REQUEST = 0x05, AA_DISCOVERY_RESPONSE = 0x06, AA_OPEN_REQUEST = 0x07, AA_OPEN_RESPONSE = 0x08,
    AA_PING_REQUEST = 0x0B, AA_PING_RESPONSE = 0x0C, AA_NAV_FOCUS_REQUEST = 0x0D, AA_NAV_FOCUS_RESPONSE = 0x0E,
    AA_SHUTDOWN_REQUEST = 0x0F, AA_SHUTDOWN_RESPONSE = 0x10, AA_VOICE_SESSION = 0x11, AA_AUDIO_FOCUS_REQUEST = 0x12, AA_AUDIO_FOCUS_RESPONSE = 0x13
};
enum {   // the media channels' ids (sound, video, microphone), the sensors', the input's
    AA_MEDIA_TS = 0x0000, AA_MEDIA = 0x0001, AA_SETUP_REQUEST = 0x8000, AA_START = 0x8001, AA_STOP = 0x8002,
    AA_SETUP_RESPONSE = 0x8003, AA_MEDIA_ACK = 0x8004, AA_MIC_REQUEST = 0x8005, AA_MIC_RESPONSE = 0x8006,
    AA_VIDEO_FOCUS_REQUEST = 0x8007, AA_VIDEO_FOCUS = 0x8008,
    AA_SENSOR_START_REQUEST = 0x8001, AA_SENSOR_START_RESPONSE = 0x8002, AA_SENSOR_EVENT = 0x8003,
    AA_INPUT_EVENT = 0x8001, AA_BINDING_REQUEST = 0x8002, AA_BINDING_RESPONSE = 0x8003,
    AA_BT_PAIR_REQUEST = 0x8001, AA_BT_PAIR_RESPONSE = 0x8002, AA_BT_AUTH_DATA = 0x8003, AA_BT_AUTH_RESULT = 0x8004,
    AA_NAV_STATUS = 0x8003, AA_NAV_TURN = 0x8004, AA_NAV_DISTANCE = 0x8005,
    AA_PLAYBACK_STATUS = 0x8001, AA_PLAYBACK_META = 0x8003,
    AA_PHONE_STATUS = 0x8001
};
enum { AA_SENSOR_LOCATION = 1, AA_SENSOR_SPEED = 3, AA_SENSOR_NIGHT = 10, AA_SENSOR_DRIVING = 13 };
enum { AA_PRESS = 0, AA_RELEASE = 1, AA_DRAG = 2 };

// ---- writing: a buffer of fixed room; bad once anything did not fit (then nothing more is written)
struct AaBuf {
    u8*  p;
    int  n, cap;
    bool bad;
};
void AaInit(AaBuf* b, u8* room, int cap);
void AaBytes(AaBuf* b, const void* data, int len);

// ---- protobuf
void PbVarint(AaBuf* b, unsigned __int64 v);
void PbUint(AaBuf* b, int field, unsigned __int64 v);
void PbBool(AaBuf* b, int field, bool v);
void PbBytes(AaBuf* b, int field, const void* data, int len);
void PbString(AaBuf* b, int field, const char* s);
// A sub-message: begin, write its fields, end (its length put before it).
int  PbBegin(AaBuf* b, int field);
void PbEnd(AaBuf* b, int mark);

struct PbField {   // one field read: number, wire type; v for varints, data / len for the rest
    int              field, wire;
    unsigned __int64 v;
    const u8*        data;
    int              len;
};
// The field at *at (moved past it): false at the end or on a broken message.
bool PbNext(const u8* d, int n, int* at, PbField* f);
// The varint field `field` of a message (the first), def when there is none.
unsigned __int64 PbGet(const u8* d, int n, int field, unsigned __int64 def);

// ---- frames
struct AaFrame {
    int       channel, flags;
    int       total;          // the message's whole length (a first of several; else the payload's)
    const u8* payload;
    int       len;
};
// The frame at the start of d: its bytes taken, 0 while it is not all there.
int  AaParse(const u8* d, int n, AaFrame* f);
// One frame holding a whole message: its length, 0 - no room.
int  AaFrameWhole(u8* out, int cap, int channel, int flags, const u8* payload, int len);

// ---- the head unit's messages (id + body) into b
void AaVersionRequest(AaBuf* b);                       // 1.1
bool AaVersionResponse(const u8* m, int n, int* major, int* minor, int* status);
void AaMessage(AaBuf* b, int id);                      // a message's id; its body after it
// The unit's pixel: its width over its height x 1e4 (VideoConfiguration pixel_aspect_ratio_e4, aasdk / opencardev field
// 8; 10000 square). The screen 153 x 83 mm at 800 x 480: 0.19125 / 0.17292 mm = 1.106 - the phone draws its picture
// squeezed by that much sideways, the wide pixels stretch it back (else circles look wide ovals).
enum { AA_PIXEL_ASPECT_E4 = 11060 };
// btAddr: the unit's Bluetooth address "AA:BB:..." (VestaHome's "bt"); "" - no Bluetooth service offered.
// pixelAspectE4: the pixel told to the phone (AA_PIXEL_ASPECT_E4); 0 - not told (square, as before 2026-12-18).
void AaDiscoveryResponse(AaBuf* b, const char* name, const char* btAddr, int pixelAspectE4);  // the services offered (OpenAuto's set, bench 2026-11-13)
void AaOpenResponse(AaBuf* b);
// unacked: the pieces the phone may send ahead of our acknowledgements. A sound's AA_SOUND_UNACKED (VHC27 2026-12-25:
// with one a piece of 43 ms waited for each round trip over Wi-Fi - the phone left sound out); the video keeps 1.
enum { AA_SOUND_UNACKED = 8 };
// ... a frame's: one at a time the video stood for every round trip (HU 2026-12-27); 4 - at most 0.13 s ahead
enum { AA_VIDEO_UNACKED = 4 };
void AaSetupResponse(AaBuf* b, int unacked);
void AaVideoFocus(AaBuf* b, bool projected = true);   // false: the unit's own screen in front
void AaMediaAck(AaBuf* b, int session);
void AaSensorStartResponse(AaBuf* b);
void AaDrivingStatus(AaBuf* b);
void AaNight(AaBuf* b, bool on);
// The car's location (aasdk / opencardev LocationData): degrees x 1e7, accuracy m x 1e3, speed m/s x 1e3, bearing
// degrees x 1e6 (2026-11-17: VestaHome's GPS - the phone's navigation needs no phone GPS in the car).
// (timeUs: field 1, required by the phone - sheet 41, 2026-11-19: without it the marker stood still)
void AaLocation(AaBuf* b, unsigned __int64 timeUs, int latE7, int lonE7, int accuracyE3, int speedE3,
                int bearingE6);
void AaSpeed(AaBuf* b, int speedE3);   // m/s x 1e3
// The phone asks to pair: success, and whether the unit already is (then the phone only opens HFP).
void AaBtPairResponse(AaBuf* b, bool alreadyPaired);
// The microphone's sound to the phone: a media message with its time (8 bytes, microseconds), then the PCM.
void AaMicFrame(AaBuf* b, unsigned __int64 timeUs, const u8* pcm, int len);
// A field's text (a string / bytes field) into out (cut at cap - 1, zero-ended); false - none.
bool PbText(const u8* d, int n, int field, char* out, int cap);
// The navigation's turn for VestaHome's top bar (vnav): AA's event (NextTurnEvent: 3 slight, 4 turn, 5 sharp, 6 U-turn,
// 7/8 ramps, 9 fork, 10 merge, 11-13 roundabout, 14 straight, 19 destination), side (1 left, 2 right), its angle
// (0: none) -> degrees -180..180 (+ right), 998 a roundabout, 999 the finish.
int  AaTurnDegrees(int event, int side, int angle);
// The distance to it as VestaHome shows it: "350 м", "1,2 км", "15 км" - from the phone's display value (x 1e3, its
// unit: 1 m, 2/3 km) or, without one, from the metres.
void AaDistText(int meters, int displayE3, int unit, wchar_t* out, int cap);
void AaPingResponse(AaBuf* b, const u8* request, int len);
void AaPingRequest(AaBuf* b, unsigned __int64 timestamp);   // ours: the phone answers with the same timestamp
void AaAudioFocusResponse(AaBuf* b, int focusType);
// The unit's audio focus told unasked: 1 gain, 2 transient, 3 loss (another source: the phone pauses its music).
void AaAudioFocusState(AaBuf* b, int state);
void AaNavFocusResponse(AaBuf* b);
void AaShutdownRequest(AaBuf* b);    // goodbye (ByeByeRequest), reason 1 - the user's choice (AA's own exit)
void AaShutdownResponse(AaBuf* b);   // the phone's goodbye answered
void AaMicResponse(AaBuf* b);
void AaBindingResponse(AaBuf* b);
void AaTouch(AaBuf* b, int x, int y, int action, unsigned __int64 us);

// The wheel's buttons (the user 2026-11-17): Android keycodes the unit declares (discovery's input) and sends.
enum { AA_KEY_PLAY_PAUSE = 85, AA_KEY_NEXT = 87, AA_KEY_PREV = 88 };
void AaKey(AaBuf* b, int keycode, bool pressed, unsigned __int64 us);
// VestaHome's "key" (the MCU's button code, st 1 released, kind 1 short) -> the keycode for the phone; 0 - not ours.
// Short releases of up (9) / down (8) only: a hold is the MCU's, the phone buttons answer calls in VestaHome.
int AaWheelKey(int code, int st, int kind);

#endif
