"""The PC bench of Android Auto (step 2-3): the phone by USB switched into accessory mode (AOA), then the protocol's
first exchange - the version - on its bulk endpoints. What works here goes into the head unit's driver later.

Needs: pip install pyusb libusb-package; the phone with "USB debugging" or any USB mode; once, WinUSB on its
"Android Accessory Interface" (Zadig) - Windows has no driver for it.

    python aa_bench.py
"""
import collections
import os
import ssl
import sys
import time

import libusb_package
import usb.backend.libusb1
import usb.core
import usb.util

import aap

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
    except usb.core.USBError:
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
    d = accessory() or switch()
    if not d:
        sys.exit('no phone answering AOA (USB cable, unlocked phone?)')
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
        return
    tls = handshake(ep_in, ep_out, buf)
    if tls:
        listen(ep_in, buf, tls)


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


def listen(ep_in, buf, tls, seconds=8):
    """The phone's messages after the handshake (decrypted), printed for a while."""
    joiner, end = aap.Joiner(), time.time() + seconds
    while time.time() < end:
        try:
            whole = joiner.add(read_frame(ep_in, buf, timeout=2000))
        except usb.core.USBTimeoutError:
            continue
        if not whole:
            continue
        first, data = whole
        if first.encrypted:
            data = decrypt(tls, data)
        mid, body = aap.message(data)
        print('phone: channel %d, %s, message %s, %d bytes: %s' % (first.channel, 'encrypted' if first.encrypted
              else 'plain', mid, len(body), body[:64].hex()))


if __name__ == '__main__':
    main()
