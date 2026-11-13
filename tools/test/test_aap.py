"""The Android Auto protocol's frames (aap.py) as the head unit and the phone exchange them.

    python -m unittest discover -s tools/test
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import aap  # noqa: E402


class Frames(unittest.TestCase):
    def test_version_request(self):
        # control channel, a whole message in one frame, plain: id 1, version 1.1
        self.assertEqual(aap.version_request(), bytes.fromhex('0003000600010001 0001'.replace(' ', '')))

    def test_frame_one(self):
        self.assertEqual(aap.frame(5, b'\x00\x07ab', control=True, encrypted=True),
                         bytes([5, 0x03 | 0x04 | 0x08, 0, 4, 0, 7]) + b'ab')

    def test_parse_one(self):
        data = bytes.fromhex('000300080002000100070000') + b'rest'
        f, used = aap.parse(data)
        self.assertEqual((f.channel, f.first, f.last, f.control, f.encrypted, f.payload, used),
                         (0, True, True, False, False, bytes.fromhex('0002000100070000'), 12))

    def test_parse_first_of_many(self):   # a first frame (not last) carries the message's whole length after its own
        data = bytes([3, 0x01 | 0x08, 0, 2, 0, 0, 0x10, 0]) + b'xy'
        f, used = aap.parse(data)
        self.assertEqual((f.channel, f.first, f.last, f.encrypted, f.total, f.payload, used),
                         (3, True, False, True, 4096, b'xy', 10))

    def test_parse_short(self):
        self.assertEqual(aap.parse(b'\x00\x03\x00'), (None, 0))                 # no header yet
        self.assertEqual(aap.parse(b'\x00\x03\x00\x05abc'), (None, 0))          # not all of it yet
        self.assertEqual(aap.parse(bytes([0, 0x01, 0, 1, 0, 0])), (None, 0))   # a first frame's total not yet

    def test_version_response(self):
        self.assertEqual(aap.version_response(bytes.fromhex('0002000100070000')), (1, 7, 0))
        self.assertIsNone(aap.version_response(bytes.fromhex('00030001')))   # another message
        self.assertIsNone(aap.version_response(b'\x00\x02\x00'))             # too short


class Messages(unittest.TestCase):
    def test_handshake(self):   # TLS bytes on the control channel, plain, id 3
        self.assertEqual(aap.handshake(b'\x16\x03'), bytes.fromhex('000300040003') + b'\x16\x03')

    def test_auth_complete(self):   # id 4, protobuf {status: 0}
        self.assertEqual(aap.auth_complete(), bytes.fromhex('0003000400040800'))

    def test_message(self):
        self.assertEqual(aap.message(bytes.fromhex('0005aabb')), (5, b'\xaa\xbb'))
        self.assertEqual(aap.message(b'\x00'), (None, b''))


class Joining(unittest.TestCase):   # a message split in frames, joined again
    def test_join(self):
        j = aap.Joiner()
        first = aap.Frame(0, True, False, False, True, 5, b'abc')
        self.assertIsNone(j.add(first))
        self.assertEqual(j.add(aap.Frame(0, False, True, False, True, 0, b'de')), (first, b'abcde'))
        whole = aap.Frame(2, True, True, False, False, 2, b'xy')
        self.assertEqual(j.add(whole), (whole, b'xy'))

    def test_channels_apart(self):
        j = aap.Joiner()
        a = aap.Frame(1, True, False, False, False, 2, b'a')
        j.add(a)
        j.add(aap.Frame(2, True, False, False, False, 2, b'x'))
        self.assertEqual(j.add(aap.Frame(1, False, True, False, False, 0, b'b')), (a, b'ab'))


class Cert(unittest.TestCase):   # aasdk's C++ constant back to PEM (get_cert.py)
    def test_grab(self):
        import get_cert
        src = 'const std::string X::cKey = "-----BEGIN K-----\\n\\\nAAAA\\n\\\n-----END K-----\\n";\n'
        self.assertEqual(get_cert.grab(src, 'cKey'), '-----BEGIN K-----\nAAAA\n-----END K-----\n')


if __name__ == '__main__':
    unittest.main()
