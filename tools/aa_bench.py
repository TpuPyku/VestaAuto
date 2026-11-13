"""The PC bench of Android Auto (step 2-3): the phone by USB switched into accessory mode (AOA), then the protocol's
first exchange - the version - on its bulk endpoints. What works here goes into the head unit's driver later.

Needs: pip install pyusb libusb-package; the phone with "USB debugging" or any USB mode; once, WinUSB on its
"Android Accessory Interface" (Zadig) - Windows has no driver for it.

    python aa_bench.py
"""
import collections
import os
import ssl
import struct
import sys
import threading
import time

import libusb_package
import usb.backend.libusb1
import usb.core
import usb.util

import aamsg
import aap
import pb

GOOGLE, ACCESSORY = 0x18D1, (0x2D00, 0x2D01)
AOA_PROTOCOL, AOA_STRING, AOA_START = 51, 52, 53
STRINGS = ('Android', 'Android Auto', 'Android Auto', '2.0.1', 'https://github.com/TpuPyku/VestaAuto', 'VestaAuto-0001')
HERE = os.path.dirname(os.path.abspath(__file__))
BACKEND = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)


def accessory():
    for pid in ACCESSORY:
        d = usb.core.find(backend=BACKEND, idVendor=GOOGLE, idProduct=pid)
        if d:
            return d
    return None


def aoa_version(d):
    try:
        r = d.ctrl_transfer(0xC0, AOA_PROTOCOL, 0, 0, 2, timeout=1000)
        return r[0] | r[1] << 8
    except (usb.core.USBError, NotImplementedError):   # (NotImplementedError: Windows' own driver holds it - MTP)
        return 0


def switch():
    """A phone that speaks AOA: the strings, then start; its accessory device when it comes back."""
    for d in usb.core.find(find_all=True, backend=BACKEND):
        if d.bDeviceClass == 9 or (d.idVendor == GOOGLE and d.idProduct in ACCESSORY):
            continue   # hubs; already an accessory
        v = aoa_version(d)
        if not v:
            continue
        print('AOA %d: %04x:%04x' % (v, d.idVendor, d.idProduct))
        for i, s in enumerate(STRINGS):
            d.ctrl_transfer(0x40, AOA_STRING, 0, i, s.encode() + b'\0', timeout=1000)
        d.ctrl_transfer(0x40, AOA_START, 0, 0, None, timeout=1000)
        for _ in range(20):
            time.sleep(0.5)
            a = accessory()
            if a:
                return a
    return None


def endpoints(d):
    intf = d.get_active_configuration()[(0, 0)]   # interface 0: the accessory (1: ADB, when on)
    ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) ==
                                     usb.util.ENDPOINT_IN)
    ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) ==
                                      usb.util.ENDPOINT_OUT)
    return intf, ep_in, ep_out


def read_frame(ep_in, buf, timeout=3000):
    while True:
        f, used = aap.parse(bytes(buf))
        if f:
            del buf[:used]
            return f
        buf += ep_in.read(16384, timeout=timeout)


def main():
    link = connect()
    if link:
        Session(*link).run()


def connect():
    """The phone found (switched to accessory mode), the version agreed, TLS done: (ep_in, ep_out, buf, tls), None -
    the phone said no."""
    d = accessory() or switch()
    if not d:
        sys.exit('no phone answering AOA. A phone seen only as "transfer files" (MTP) cannot be reached from the PC:'
                 ' turn on "USB debugging" on it (its ADB driver is WinUSB), or WinUSB on it with Zadig')
    print('accessory %04x:%04x' % (d.idVendor, d.idProduct))
    try:
        intf, ep_in, ep_out = endpoints(d)
        usb.util.claim_interface(d, intf)
    except (usb.core.USBError, NotImplementedError) as e:
        sys.exit('the accessory interface not open (%s): WinUSB on "Android Accessory Interface" with Zadig' % e)
    print('endpoints in %02x out %02x' % (ep_in.bEndpointAddress, ep_out.bEndpointAddress))
    ep_out.write(aap.version_request(), timeout=3000)
    buf = bytearray()
    f = read_frame(ep_in, buf)
    print('frame: channel %d, flags first=%s last=%s, %d bytes: %s' % (f.channel, f.first, f.last, len(f.payload),
                                                                       f.payload.hex()))
    v = aap.version_response(f.payload)
    print('phone: protocol %d.%d, status %d (0 - versions match)' % v if v else 'not a version response')
    if not v or v[2]:
        return None
    tls = handshake(ep_in, ep_out, buf)
    return (ep_in, ep_out, buf, tls) if tls else None


def tls_client():
    """The head unit is the TLS client, with its certificate (aasdk's, signed by Google); the phone's not checked."""
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    ctx.set_ciphers('DEFAULT:@SECLEVEL=0')
    ctx.load_cert_chain(os.path.join(HERE, 'hu_cert.pem'), os.path.join(HERE, 'hu_key.pem'))
    inc, out = ssl.MemoryBIO(), ssl.MemoryBIO()
    return ctx.wrap_bio(inc, out, server_side=False), inc, out


Tls = collections.namedtuple('Tls', 'obj inc out')


def handshake(ep_in, ep_out, buf):
    """TLS through messages 3 until done, then "auth complete"; the TLS (object, its two BIOs), None - failed."""
    tls, inc, out = tls_client()
    for step in range(20):
        try:
            tls.do_handshake()
            done = True
        except ssl.SSLWantReadError:
            done = False
        data = out.read()
        if data:
            ep_out.write(aap.handshake(data), timeout=3000)
        if done:
            print('TLS: done in %d steps, %s, %s' % (step + 1, tls.version(), tls.cipher()[0]))
            ep_out.write(aap.auth_complete(), timeout=3000)
            return Tls(tls, inc, out)
        f = read_frame(ep_in, buf)
        mid, body = aap.message(f.payload)
        if mid != aap.SSL_HANDSHAKE:
            print('TLS: unexpected message %s: %s' % (mid, f.payload[:40].hex()))
            return None
        inc.write(body)
    return None


def decrypt(tls, data):
    """TLS records from the phone to their plain bytes."""
    tls.inc.write(data)
    plain = bytearray()
    while True:
        try:
            plain += tls.obj.read(65536)
        except (ssl.SSLWantReadError, ssl.SSLZeroReturnError):
            return bytes(plain)


class Session(object):
    """After the handshake: the phone's messages answered as a head unit does - the services offered (video,
    touch, sensors), each channel opened, the video set up and focused; its frames to phone.h264, each acknowledged."""

    def __init__(self, ep_in, ep_out, buf, tls, video=None, audio=None):
        self.ep_in, self.ep_out, self.buf, self.tls = ep_in, ep_out, buf, tls
        self.session, self.frames, self.bytes, self.t0 = 0, 0, 0, None
        self.audio_session = {}
        self.audio = audio or {}   # channel -> a player with put(pcm) (aa_view: ffplay)
        self.video = video or open(os.path.join(HERE, 'phone.h264'), 'wb')   # (aa_view: ffmpeg's input)
        self.lock = threading.Lock()
        self.gone = None   # why the phone is gone (the cable out), None while it is there   # (the reading thread's acks, the viewer's touches)

    def send(self, ch, msg, control=False):
        if self.gone:
            return
        with self.lock:
            self.tls.obj.write(msg)
            try:
                self.ep_out.write(aap.frame(ch, self.tls.out.read(), control=control, encrypted=True), timeout=3000)
            except usb.core.USBError as e:   # (a touch or an ack after the cable went out)
                self.gone = str(e)

    def control(self, mid, body):
        if mid == aamsg.DISCOVERY_REQUEST:
            info = dict((f, v) for f, v in pb.read(body) if f in (4, 5))
            print('phone: %s / %s - offering video 800x480, touch, sensors' % (info.get(4, b'').decode(),
                                                                                 info.get(5, b'').decode()))
            chans = [aamsg.audio_channel(4, 3, 48000, 2), aamsg.audio_channel(5, 1, 16000, 1),
                     aamsg.audio_channel(6, 2, 16000, 1), aamsg.mic_channel(7), aamsg.sensor_channel(aamsg.SENSOR),
                     aamsg.video_channel(aamsg.VIDEO), aamsg.input_channel(aamsg.INPUT)]   # (OpenAuto's set)
            self.send(0, aamsg.discovery_response(chans, 'VestaHome'))
        elif mid == aamsg.PING_REQUEST:
            self.send(0, aamsg.ping_response(body))
        elif mid == aamsg.AUDIO_FOCUS_REQUEST:
            self.send(0, aamsg.audio_focus_response(dict(pb.read(body)).get(1, 1)))
        elif mid == aamsg.NAV_FOCUS_REQUEST:
            self.send(0, aamsg.nav_focus_response())
        else:
            print('phone: control message %#x %s' % (mid, body[:32].hex()))

    def video_msg(self, mid, body):
        if mid == aamsg.SETUP_REQUEST:
            self.send(aamsg.VIDEO, aamsg.setup_response())
            self.send(aamsg.VIDEO, aamsg.video_focus())
            print('video: set up, focus given')
        elif mid == aamsg.START:
            self.session = dict(pb.read(body)).get(1, 0)
            print('video: started, session %d' % self.session)
        elif mid in (aamsg.MEDIA_TS, aamsg.MEDIA):
            data = body[8:] if mid == aamsg.MEDIA_TS else body
            self.video.write(data)
            self.video.flush()   # (a pipe: at once)
            self.frames += 1
            self.bytes += len(data)
            self.t0 = self.t0 or time.time()
            self.send(aamsg.VIDEO, aamsg.media_ack(self.session))
        elif mid == aamsg.VIDEO_FOCUS_REQUEST:
            self.send(aamsg.VIDEO, aamsg.video_focus())
        else:
            print('video: message %#x %s' % (mid, body[:32].hex()))

    def audio_msg(self, ch, mid, body):   # sound: set up, its PCM to the channel's player (if any), acknowledged
        if mid == aamsg.SETUP_REQUEST:
            self.send(ch, aamsg.setup_response())
        elif mid == aamsg.START:
            self.audio_session[ch] = dict(pb.read(body)).get(1, 0)
            print('audio %d: started' % ch)
        elif mid in (aamsg.MEDIA_TS, aamsg.MEDIA):
            if ch in self.audio:
                self.audio[ch].put(body[8:] if mid == aamsg.MEDIA_TS else body)
            self.send(ch, aamsg.media_ack(self.audio_session.get(ch, 0)))

    def sensor_msg(self, mid, body):
        if mid == aamsg.SENSOR_START_REQUEST:
            kind = dict(pb.read(body)).get(1)
            self.send(aamsg.SENSOR, aamsg.sensor_start_response())
            self.send(aamsg.SENSOR, aamsg.driving_status() if kind == aamsg.DRIVING_STATUS else aamsg.night(False))
            print('sensor %s started' % kind)

    def one(self, first, data):   # data: plain already (each frame decrypted as it came - read_plain)
        mid, body = aap.message(data)
        if mid == aamsg.OPEN_REQUEST:   # (each service's channel, a control-kind message)
            self.send(first.channel, aamsg.channel_open_response(), control=True)
            print('channel %d opened' % first.channel)
        elif first.channel == 0:
            self.control(mid, body)
        elif first.channel == aamsg.VIDEO:
            self.video_msg(mid, body)
        elif first.channel == aamsg.SENSOR:
            self.sensor_msg(mid, body)
        elif first.channel == aamsg.INPUT and mid == 0x8002:   # key binding: OK
            self.send(aamsg.INPUT, struct.pack('>H', 0x8003) + pb.uint(1, 0))
        elif first.channel in (4, 5, 6):
            self.audio_msg(first.channel, mid, body)
        elif first.channel == 7 and mid == 0x8005:   # the microphone opened (or closed): OK, nothing sent yet
            self.send(7, struct.pack('>H', 0x8006) + pb.uint(1, 0) + pb.uint(2, 0))
            print('microphone: %s' % dict(pb.read(body)))
        else:
            print('channel %d: message %#x %s' % (first.channel, mid, body[:32].hex()))

    def read_plain(self):
        """The next frame, its payload decrypted at once: TLS is one stream of numbered records, so the frames go
        through it in the order they came - a message's parts joined after (2026-11-13: joined first, a big video
        frame's parts with another channel's frame between them broke the MAC). Under the lock the sends take too:
        one TLS object, the reading thread and the window's touches."""
        f = read_frame(self.ep_in, self.buf, timeout=1000)
        if f.encrypted:
            with self.lock:
                f = f._replace(payload=decrypt(self.tls, f.payload))
        return f

    def run(self, seconds=20):
        joiner, end = aap.Joiner(), time.time() + seconds
        while time.time() < end:
            try:
                whole = joiner.add(self.read_plain())
                if whole:
                    self.one(*whole)
            except usb.core.USBTimeoutError:
                continue
            except usb.core.USBError as e:   # the cable out (or the phone gone): the session ends by itself
                self.gone = str(e)
                print('phone gone: %s - the session ends' % e)
                break
            if self.gone:
                break
        self.video.close()
        took = time.time() - self.t0 if self.t0 else 0
        print('video: %d frames, %d KB in %.1f s (%.1f frames a second) -> phone.h264' % (
            self.frames, self.bytes // 1024, took, self.frames / took if took else 0))


if __name__ == '__main__':
    main()
