"""The bench's session reading the phone's frames through real TLS (in memory): a message split in two frames with
another channel's frame between them (2026-11-13: decrypting after joining broke the MAC). Needs hu_cert.pem /
hu_key.pem (get_cert.py) - skipped without them."""
import io
import os
import ssl
import sys
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, HERE)
CERT, KEY = os.path.join(HERE, 'hu_cert.pem'), os.path.join(HERE, 'hu_key.pem')


@unittest.skipUnless(os.path.exists(CERT) and os.path.exists(KEY), 'no hu_cert.pem (get_cert.py)')
class Interleaved(unittest.TestCase):
    def setUp(self):
        import aa_bench
        import usb.core
        self.aa_bench, self.usb = aa_bench, usb
        server = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)   # the phone
        server.load_cert_chain(CERT, KEY)
        client, cin, cout = aa_bench.tls_client()          # the head unit
        sin, sout = ssl.MemoryBIO(), ssl.MemoryBIO()
        phone = server.wrap_bio(sin, sout, server_side=True)
        for _ in range(10):   # the handshake, by hand
            for side in (client, phone):
                try:
                    side.do_handshake()
                except ssl.SSLWantReadError:
                    pass
            sin.write(cout.read())
            cin.write(sout.read())
        self.phone, self.sout = phone, sout
        self.tls = aa_bench.Tls(client, cin, cout)

    def record(self, plain):   # the phone encrypts: one TLS record
        self.phone.write(plain)
        return self.sout.read()

    def test_split_message_with_another_between(self):
        import aap
        a1, b, a2 = self.record(b'\x00\x00' + b'v' * 100), self.record(b'\x00\x01' + b'audio'), self.record(b'w' * 50)
        wire = aap.frame(3, a1)[:4] + b''   # (frames built by hand below: first-of-many, whole, last)
        wire = bytes([3, aap.FIRST | aap.ENCRYPTED]) + len(a1).to_bytes(2, 'big') + (152).to_bytes(4, 'big') + a1
        wire += aap.frame(4, b, encrypted=True)
        wire += bytes([3, aap.LAST | aap.ENCRYPTED]) + len(a2).to_bytes(2, 'big') + a2
        usb = self.usb

        class Ep(object):   # the phone's bulk IN endpoint: the bytes once, then nothing
            def __init__(self, data):
                self.data = data

            def read(self, n, timeout=0):
                if not self.data:
                    raise usb.core.USBTimeoutError('none', 0, 0)
                d, self.data = self.data, b''
                return d

        s = self.aa_bench.Session(Ep(wire), None, bytearray(), self.tls, video=io.BytesIO())
        joiner, got = aap.Joiner(), []
        for _ in range(3):
            whole = joiner.add(s.read_plain())
            if whole:
                got.append((whole[0].channel, whole[1]))
        self.assertEqual(got, [(4, b'\x00\x01audio'), (3, b'\x00\x00' + b'v' * 100 + b'w' * 50)])


class Unplugged(unittest.TestCase):
    def test_cable_out_ends_the_session(self):   # (the user 2026-11-13: the app must end by itself, not hang)
        import time
        import aa_bench
        import usb.core

        class Gone(object):
            def read(self, n, timeout=0):
                raise usb.core.USBError('No such device (it may have been disconnected)', 19, 19)

            def write(self, data, timeout=0):
                raise usb.core.USBError('No such device', 19, 19)

        s = aa_bench.Session(Gone(), Gone(), bytearray(), None, video=io.BytesIO())
        t0 = time.time()
        s.run(seconds=30)
        self.assertLess(time.time() - t0, 2)
        self.assertIn('No such device', s.gone)
        s.send(1, b'x')   # after it: sends do nothing (no TLS touched, no error)


if __name__ == '__main__':
    unittest.main()
