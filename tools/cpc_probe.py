"""cpc_probe.py - Carlinkit CPC200-CCPA / Autokit (USB 1314:1520/1521) on the PC: the init, the messages logged,
the video saved as raw H.264 (Annex B). Usage: python cpc_probe.py <seconds> [aa|carplay] [outdir]"""
import functools, json, os, struct, sys, threading, time
print = functools.partial(print, flush=True)
import usb.core, usb.util, libusb_package

MAGIC = 0x55AA55AA
NAMES = {0x01: 'Open', 0x02: 'Plugged', 0x03: 'Phase', 0x04: 'Unplugged', 0x05: 'Touch', 0x06: 'Video',
         0x07: 'Audio', 0x08: 'Command', 0x09: 'LogoType', 0x0D: 'BTAddr', 0x0E: 'BTPin', 0x0F: 'DisconnectPhone',
         0x12: 'BTDevName', 0x14: 'ManufacturerInfo', 0x15: 'CloseDongle', 0x18: 'BTPairedList', 0x19: 'BoxSettings',
         0x2A: 'MediaData', 0x99: 'SendFile', 0xAA: 'HeartBeat', 0xCC: 'SoftwareVersion'}
MAX_LEN = 4 * 1024 * 1024   # an untrusted device: a frame longer than this - the stream is broken


def frame(typ, payload=b''):
    return struct.pack('<IIII', MAGIC, len(payload), typ, typ ^ 0xFFFFFFFF) + payload


def send_file(name, content):
    n = name.encode() + b'\0'
    return frame(0x99, struct.pack('<I', len(n)) + n + struct.pack('<I', len(content)) + content)


def i32(v):
    return struct.pack('<i', v)


def init_frames(mode):
    w, h, fps = 800, 480, 30
    out = [send_file('/tmp/screen_dpi', i32(160)),
           frame(0x01, struct.pack('<7I', w, h, fps, 5, 49152, 2, 2)),
           send_file('/tmp/night_mode', i32(0)),
           send_file('/tmp/hand_drive_mode', i32(0)),
           send_file('/tmp/charge_mode', i32(0)),
           send_file('/tmp/box_name', b'VestaHome'),
           frame(0x19, json.dumps({'mediaDelay': 300, 'syncTime': int(time.time()), 'androidAutoSizeW': w,
                                   'androidAutoSizeH': h}).encode()),
           frame(0x08, i32(1000)),   # Wi-Fi on
           frame(0x08, i32(25)),     # 5 GHz (24: 2.4)
           frame(0x08, i32(7)),      # the box's microphone (1: the car's)
           send_file('/etc/android_work_mode', i32(1 if mode == 'aa' else 0))]
    return out


def sps_profile(h264):
    """profile_idc / level of the first SPS (NAL 7) in an Annex B buffer, or None"""
    i = h264.find(b'\x00\x00\x01')
    while i >= 0 and i + 6 < len(h264):
        if h264[i + 3] & 0x1F == 7:   # any nal_ref_idc: AA sends 0x67, CarPlay 0x27 (2026-12-14)
            return h264[i + 4], h264[i + 6]
        i = h264.find(b'\x00\x00\x01', i + 3)
    return None


def main():
    secs = int(sys.argv[1]) if len(sys.argv) > 1 else 60
    mode = sys.argv[2] if len(sys.argv) > 2 else 'aa'
    out = sys.argv[3] if len(sys.argv) > 3 else '.'
    be = libusb_package.get_libusb1_backend()
    dev = None
    for _ in range(90):
        dev = usb.core.find(idVendor=0x1314, idProduct=0x1521, backend=be) or \
            usb.core.find(idVendor=0x1314, idProduct=0x1520, backend=be)
        if dev:
            break
        time.sleep(1)
    if not dev:
        sys.exit('no adapter')
    print('adapter %04X:%04X' % (dev.idVendor, dev.idProduct))
    cfg = dev.get_active_configuration()
    intf = cfg[(0, 0)]
    ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress)
                                     == usb.util.ENDPOINT_IN and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
    ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress)
                                      == usb.util.ENDPOINT_OUT and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
    print('endpoints in 0x%02X out 0x%02X, max %d' % (ep_in.bEndpointAddress, ep_out.bEndpointAddress, ep_in.wMaxPacketSize))
    usb.util.claim_interface(dev, 0)
    lock = threading.Lock()

    def write(b):
        with lock:
            ep_out.write(b, timeout=1000)

    for f in init_frames(mode):
        write(f)
    stop = [False]

    def beat():
        while not stop[0]:
            try:
                write(frame(0xAA))
            except usb.core.USBError as e:
                print('heartbeat:', e)
            time.sleep(2)

    threading.Thread(target=beat, daemon=True).start()
    vid = open(os.path.join(out, 'video.h264'), 'wb')
    counts, first = {}, {}
    buf = b''
    t_end = time.time() + secs
    profile = None
    vbytes = 0
    while time.time() < t_end:
        try:
            buf += bytes(ep_in.read(65536, timeout=500))
        except usb.core.USBTimeoutError:
            continue
        except usb.core.USBError as e:
            print('%.0f usb error %s - the adapter gone (rebooting?)' % (time.time() % 1000, e))
            break
        while len(buf) >= 16:
            magic, ln, typ, chk = struct.unpack('<IIII', buf[:16])
            if magic != MAGIC or chk != typ ^ 0xFFFFFFFF or ln > MAX_LEN:
                print('broken header %08X len %d type %X - resync' % (magic, ln, typ))
                k = buf.find(struct.pack('<I', MAGIC), 1)
                buf = buf[k:] if k > 0 else b''
                continue
            if len(buf) < 16 + ln:
                break
            p, buf = buf[16:16 + ln], buf[16 + ln:]
            name = NAMES.get(typ, '0x%X' % typ)
            counts[name] = counts.get(name, 0) + 1
            if typ == 0x06 and ln > 20:
                w, h, flags, vl, _ = struct.unpack('<5I', p[:20])
                vid.write(p[20:])
                vbytes += len(p) - 20
                if profile is None:
                    profile = sps_profile(p[20:])
                    if profile:
                        print('%.1f video %dx%d SPS profile_idc %d level %d' % (time.time() % 1000, w, h, profile[0], profile[1]))
            elif typ == 0x07:
                if counts[name] <= 3 or counts[name] % 500 == 0:
                    dec, vol, at = struct.unpack('<IfI', p[:12])
                    print('audio decodeType %d audioType %d len %d' % (dec, at, ln - 12))
            elif typ != 0xAA and (counts[name] <= 5 or typ in (0x02, 0x04, 0x08)):
                txt = p[:2000] if typ == 0x19 else p[:200]
                print('%s len %d: %s' % (name, ln, txt.hex() if typ not in (0x14, 0x19, 0xCC, 0x0D, 0x12, 0x0E)
                                          else txt.decode('utf-8', 'replace')))
    stop[0] = True
    vid.close()
    print('counts:', counts, 'video bytes', vbytes, 'profile', profile)
    usb.util.release_interface(dev, 0)
    usb.util.dispose_resources(dev)


if __name__ == '__main__':
    main()
