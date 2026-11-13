"""The head unit's Android Auto messages (id + protobuf body), as aasdk's .proto files lay them out. The channels:
0 control, 1 input, 2 sensors, 3 video, 4-6 media / speech / system audio, 7 microphone, 8 Bluetooth."""
import struct

import pb

CONTROL, INPUT, SENSOR, VIDEO = 0, 1, 2, 3
# control channel's ids
DISCOVERY_REQUEST, DISCOVERY_RESPONSE, OPEN_REQUEST, OPEN_RESPONSE = 0x05, 0x06, 0x07, 0x08
PING_REQUEST, PING_RESPONSE, NAV_FOCUS_REQUEST, NAV_FOCUS_RESPONSE = 0x0B, 0x0C, 0x0D, 0x0E
SHUTDOWN_REQUEST, AUDIO_FOCUS_REQUEST, AUDIO_FOCUS_RESPONSE = 0x0F, 0x12, 0x13
# the media (audio / video) channels' ids
MEDIA_TS, MEDIA, SETUP_REQUEST, START, STOP, SETUP_RESPONSE, MEDIA_ACK = 0x0000, 0x0001, 0x8000, 0x8001, 0x8002, \
    0x8003, 0x8004
VIDEO_FOCUS_REQUEST, VIDEO_FOCUS = 0x8007, 0x8008
# the sensors' ids and kinds
SENSOR_START_REQUEST, SENSOR_START_RESPONSE, SENSOR_EVENT = 0x8001, 0x8002, 0x8003
NIGHT_DATA, DRIVING_STATUS = 10, 13
# AudioFocusType -> AudioFocusState: release -> loss, transient -> transient, the rest -> gain
_FOCUS = {4: 3, 2: 2}


def _msg(mid, body):
    return struct.pack('>H', mid) + body


def video_channel(ch):
    """Video: H.264 480p (800 x 480, the unit's screen), 30 frames a second, no margins, 140 dpi."""
    cfg = pb.uint(1, 1) + pb.uint(2, 1) + pb.uint(3, 0) + pb.uint(4, 0) + pb.uint(5, 140)
    return pb.uint(1, ch) + pb.sub(3, pb.uint(1, 3) + pb.sub(4, cfg) + pb.boolean(5, True))


def _audio(rate, channels):
    return pb.uint(1, rate) + pb.uint(2, 16) + pb.uint(3, channels)


def audio_channel(ch, kind, rate, channels):
    """Sound from the phone: kind 1 speech, 2 system, 3 media; 16-bit PCM."""
    av = pb.uint(1, 1) + pb.uint(2, kind) + pb.sub(3, _audio(rate, channels)) + pb.boolean(5, True)
    return pb.uint(1, ch) + pb.sub(3, av)


def mic_channel(ch):
    """The microphone to the phone: 16 kHz mono 16-bit."""
    return pb.uint(1, ch) + pb.sub(5, pb.uint(1, 1) + pb.sub(2, _audio(16000, 1)))


def input_channel(ch, keys=(), w=800, h=480):
    body = b''.join(pb.uint(1, k) for k in keys) + pb.sub(2, pb.uint(1, w) + pb.uint(2, h))
    return pb.uint(1, ch) + pb.sub(4, body)


def sensor_channel(ch):
    body = pb.sub(1, pb.uint(1, DRIVING_STATUS)) + pb.sub(1, pb.uint(1, NIGHT_DATA))
    return pb.uint(1, ch) + pb.sub(2, body)


def discovery_response(channels, name):
    body = b''.join(pb.sub(1, c) for c in channels) + pb.string(2, name) + pb.string(3, 'Vesta') + \
        pb.string(4, '2020') + pb.string(5, '0') + pb.boolean(6, True) + pb.string(7, 'VestaHome') + \
        pb.string(8, 'VestaAuto') + pb.string(9, '1') + pb.string(10, '0.1') + pb.boolean(11, False) + \
        pb.boolean(12, False)
    return _msg(DISCOVERY_RESPONSE, body)


def channel_open_response():
    return _msg(OPEN_RESPONSE, pb.uint(1, 0))


def setup_response():
    return _msg(SETUP_RESPONSE, pb.uint(1, 2) + pb.uint(2, 1) + pb.uint(3, 0))


def video_focus():
    return _msg(VIDEO_FOCUS, pb.uint(1, 1) + pb.boolean(2, False))


def media_ack(session):
    return _msg(MEDIA_ACK, pb.uint(1, session) + pb.uint(2, 1))


def sensor_start_response():
    return _msg(SENSOR_START_RESPONSE, pb.uint(1, 0))


def driving_status():
    return _msg(SENSOR_EVENT, pb.sub(DRIVING_STATUS, pb.uint(1, 0)))


def night(on):
    return _msg(SENSOR_EVENT, pb.sub(NIGHT_DATA, pb.boolean(1, on)))


def ping_response(request_body):
    return _msg(PING_RESPONSE, request_body)   # (the same timestamp field back)


def audio_focus_response(focus_type):
    return _msg(AUDIO_FOCUS_RESPONSE, pb.uint(1, _FOCUS.get(focus_type, 1)))


def nav_focus_response():
    return _msg(NAV_FOCUS_RESPONSE, pb.uint(1, 2))


INPUT_EVENT, PRESS, RELEASE, DRAG = 0x8001, 0, 1, 2


def touch(x, y, action, us):
    """A touch on the screen (one finger) at x, y: PRESS / DRAG / RELEASE; us - its time in microseconds."""
    loc = pb.uint(1, x) + pb.uint(2, y) + pb.uint(3, 0)
    ev = pb.sub(1, loc) + pb.uint(2, 0) + pb.uint(3, action)
    return _msg(INPUT_EVENT, pb.uint(1, us) + pb.sub(3, ev))
