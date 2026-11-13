"""The Android Auto protocol's frames (as aasdk / OpenAuto read them): a header - the channel, the flags (bit 0 the
message's first frame, bit 1 its last, bit 2 a channel-control message, bit 3 encrypted), the payload's length (2
bytes, big-endian) and, in the first frame of a message split in several, the message's whole length (4 bytes) -
then the payload. A message: its id (2 bytes) and its body. Channel 0 is the control channel.
"""
import collections
import struct

FIRST, LAST, CONTROL, ENCRYPTED = 0x01, 0x02, 0x04, 0x08
VERSION_REQUEST, VERSION_RESPONSE, SSL_HANDSHAKE, AUTH_COMPLETE = 1, 2, 3, 4
VERSION = (1, 1)

Frame = collections.namedtuple('Frame', 'channel first last control encrypted total payload')


def frame(channel, payload, control=False, encrypted=False):
    """One frame holding a whole message."""
    flags = FIRST | LAST | (CONTROL if control else 0) | (ENCRYPTED if encrypted else 0)
    return struct.pack('>BBH', channel, flags, len(payload)) + payload


def parse(data):
    """The first frame in data and the bytes it took; (None, 0) while it is not all there."""
    if len(data) < 4:
        return None, 0
    channel, flags, size = struct.unpack('>BBH', data[:4])
    first, last = bool(flags & FIRST), bool(flags & LAST)
    head = 8 if first and not last else 4
    if len(data) < head + size:
        return None, 0
    total = struct.unpack('>I', data[4:8])[0] if head == 8 else size
    f = Frame(channel, first, last, bool(flags & CONTROL), bool(flags & ENCRYPTED), total, data[head:head + size])
    return f, head + size


def version_request():
    return frame(0, struct.pack('>HHH', VERSION_REQUEST, *VERSION))


def version_response(payload):
    """(major, minor, status) of the phone's answer; None - not that message."""
    if len(payload) < 8 or struct.unpack('>H', payload[:2])[0] != VERSION_RESPONSE:
        return None
    return struct.unpack('>HHH', payload[2:8])


def handshake(tls):
    """TLS bytes of the handshake, plain on the control channel."""
    return frame(0, struct.pack('>H', SSL_HANDSHAKE) + tls)


def auth_complete():
    """The handshake done (protobuf AuthCompleteIndication {status: 0})."""
    return frame(0, struct.pack('>H', AUTH_COMPLETE) + b'\x08\x00')


def message(data):
    """(id, body) of a message; (None, b'') when too short."""
    if len(data) < 2:
        return None, b''
    return struct.unpack('>H', data[:2])[0], data[2:]


class Joiner(object):
    """The frames of messages split in several joined again, per channel: add gives (the first frame, the whole
    payload) when a message is complete, None while it is not."""

    def __init__(self):
        self.parts = {}

    def add(self, f):
        if f.first:
            self.parts[f.channel] = (f, bytearray())
        first, data = self.parts[f.channel]
        data += f.payload
        if not f.last:
            return None
        del self.parts[f.channel]
        return first, bytes(data)
