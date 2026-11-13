"""The protobuf wire format (pb.py) and the head unit's messages built with it (aamsg.py), against bytes worked out
by hand from aasdk's .proto files."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import aamsg  # noqa: E402
import pb  # noqa: E402


class Wire(unittest.TestCase):
    def test_varint(self):
        self.assertEqual(pb.varint(0), b'\x00')
        self.assertEqual(pb.varint(127), b'\x7f')
        self.assertEqual(pb.varint(128), b'\x80\x01')
        self.assertEqual(pb.varint(800), b'\xa0\x06')
        self.assertEqual(pb.varint(-1), b'\xff' * 9 + b'\x01')   # int32/int64 negatives: 10 bytes

    def test_fields(self):
        self.assertEqual(pb.uint(1, 3), b'\x08\x03')
        self.assertEqual(pb.boolean(6, True), b'\x30\x01')
        self.assertEqual(pb.string(2, 'Ab'), b'\x12\x02Ab')
        self.assertEqual(pb.sub(4, b'\x08\x01'), b'\x22\x02\x08\x01')

    def test_read(self):
        data = b'\x08\x96\x01' + b'\x12\x02Ab' + b'\x22\x00'
        self.assertEqual(list(pb.read(data)), [(1, 150), (2, b'Ab'), (4, b'')])

    def test_read_fixed(self):   # fixed64 / fixed32 skipped over as bytes
        data = b'\x09' + b'\x01' * 8 + b'\x15' + b'\x02' * 4 + b'\x18\x05'
        self.assertEqual(list(pb.read(data)), [(1, b'\x01' * 8), (2, b'\x02' * 4), (3, 5)])


class Messages(unittest.TestCase):
    def test_video_channel(self):
        # ChannelDescriptor {1: 3, 3: AVChannel {1: VIDEO 3, 4: VideoConfig {1: 480p, 2: 30 fps, 3: 0, 4: 0, 5: 140}}}
        cfg = b'\x08\x01\x10\x01\x18\x00\x20\x00\x28\x8c\x01'
        av = b'\x08\x03\x22' + bytes([len(cfg)]) + cfg + b'\x28\x01'   # available while in a call
        self.assertEqual(aamsg.video_channel(3), b'\x08\x03\x1a' + bytes([len(av)]) + av)

    def test_audio_channel(self):
        # ChannelDescriptor {1: 4, 3: AVChannel {1: AUDIO 1, 2: MEDIA 3, 3: AudioConfig {48000, 16, 2}, 5: true}}
        cfg = b'\x08\x80\xf7\x02\x10\x10\x18\x02'
        av = b'\x08\x01\x10\x03\x1a' + bytes([len(cfg)]) + cfg + b'\x28\x01'
        self.assertEqual(aamsg.audio_channel(4, 3, 48000, 2), b'\x08\x04\x1a' + bytes([len(av)]) + av)

    def test_mic_channel(self):
        # {1: 7, 5: AVInputChannel {1: AUDIO, 2: AudioConfig {16000, 16, 1}}}
        cfg = b'\x08\x80\x7d\x10\x10\x18\x01'
        body = b'\x08\x01\x12' + bytes([len(cfg)]) + cfg
        self.assertEqual(aamsg.mic_channel(7), b'\x08\x07\x2a' + bytes([len(body)]) + body)

    def test_input_channel(self):
        touch = b'\x08\xa0\x06\x10\xe0\x03'   # 800 x 480
        body = b'\x08\x54' + b'\x12' + bytes([len(touch)]) + touch   # keycode 84 (search), the touch screen
        self.assertEqual(aamsg.input_channel(1, keys=(84,)), b'\x08\x01\x22' + bytes([len(body)]) + body)

    def test_sensor_channel(self):   # driving status 13, night 10
        body = b'\x0a\x02\x08\x0d\x0a\x02\x08\x0a'
        self.assertEqual(aamsg.sensor_channel(2), b'\x08\x02\x12' + bytes([len(body)]) + body)

    def test_discovery_response(self):
        r = aamsg.discovery_response([b'X'], 'VestaHome')
        self.assertTrue(r.startswith(b'\x00\x06' + b'\x0a\x01X' + b'\x12\x09VestaHome'))
        self.assertIn(b'\x30\x01', r)   # left-hand drive

    def test_replies(self):
        self.assertEqual(aamsg.channel_open_response(), b'\x00\x08\x08\x00')
        self.assertEqual(aamsg.setup_response(), b'\x80\x03\x08\x02\x10\x01\x18\x00')   # OK, 1 unacked, config 0
        self.assertEqual(aamsg.video_focus(), b'\x80\x08\x08\x01\x10\x00')                # focused, requested
        self.assertEqual(aamsg.media_ack(7), b'\x80\x04\x08\x07\x10\x01')
        self.assertEqual(aamsg.sensor_start_response(), b'\x80\x02\x08\x00')
        self.assertEqual(aamsg.driving_status(), b'\x80\x03\x6a\x02\x08\x00')             # unrestricted
        self.assertEqual(aamsg.night(True), b'\x80\x03\x52\x02\x08\x01')
        self.assertEqual(aamsg.ping_response(b'\x08\x05'), b'\x00\x0c\x08\x05')
        self.assertEqual(aamsg.audio_focus_response(1), b'\x00\x13\x08\x01')               # gain -> gain
        self.assertEqual(aamsg.audio_focus_response(4), b'\x00\x13\x08\x03')               # release -> loss
        self.assertEqual(aamsg.audio_focus_response(2), b'\x00\x13\x08\x02')               # transient
        self.assertEqual(aamsg.nav_focus_response(), b'\x00\x0e\x08\x02')

    def test_touch(self):
        # InputEventIndication {1: time us, 3: TouchEvent {1: TouchLocation {x, y, pointer 0}, 2: 0, 3: action}}
        loc = b'\x08\xa4\x03\x10\xc8\x01\x18\x00'   # 420, 200
        ev = b'\x0a' + bytes([len(loc)]) + loc + b'\x10\x00\x18\x01'   # release
        self.assertEqual(aamsg.touch(420, 200, aamsg.RELEASE, 5),
                         b'\x80\x01\x08\x05\x1a' + bytes([len(ev)]) + ev)


if __name__ == '__main__':
    unittest.main()
