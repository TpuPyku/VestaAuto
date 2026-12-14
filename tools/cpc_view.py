"""cpc_view.py - the Carlinkit CPC200-CCPA / Autokit adapter (USB 1314:1520/1521) on the PC with a screen: CarPlay
or Android Auto from the phone at the adapter shown live in a window 800 x 480 (the head unit's), the mouse as the
finger, the sound to the PC's speakers. The H.264 is decoded by ffmpeg, the sound played by ffplay (both on PATH).

    python cpc_view.py [carplay|aa]      (carplay by default; WinUSB on the adapter, see cpc_probe.py)
"""
import os
import queue
import struct
import subprocess
import sys
import threading
import time
import tkinter

import usb.core
import usb.util
import libusb_package

from cpc_probe import MAGIC, MAX_LEN, NAMES, frame, init_frames, i32

W, H = 800, 480
FFMPEG = ['ffmpeg', '-v', 'error', '-threads', '1', '-probesize', '32', '-analyzeduration', '0', '-flags', 'low_delay',
          '-f', 'h264', '-i', '-', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']
# the audio's decodeType: rate, channels (node-CarPlay's table; 4 seen with AA, 2 with CarPlay 2026-12-14)
AUDIO = {1: (44100, 2), 2: (44100, 2), 3: (8000, 1), 4: (48000, 2), 5: (16000, 1), 6: (24000, 1), 7: (16000, 2)}
AUD = b'\x00\x00\x00\x01\x09\xf0'
DOWN, MOVE, UP = 14, 15, 16   # type 0x05's actions; x, y in 0..10000


class Pcm(object):
    """One format's player: ffplay on raw 16-bit PCM, fed from a short queue (full - the newest piece dropped)."""

    def __init__(self, rate, channels):
        self.p = subprocess.Popen(['ffplay', '-nodisp', '-loglevel', 'error', '-probesize', '32', '-analyzeduration',
                                   '0', '-f', 's16le', '-ar', str(rate), '-ch_layout', 'stereo' if channels == 2 else
                                   'mono', '-i', '-'], stdin=subprocess.PIPE)
        self.q = queue.Queue(maxsize=64)
        threading.Thread(target=self.pump, daemon=True).start()

    def put(self, pcm):
        try:
            self.q.put_nowait(pcm)
        except queue.Full:
            pass

    def pump(self):
        while True:
            self.p.stdin.write(self.q.get())
            self.p.stdin.flush()

    def close(self):
        self.p.kill()


class Adapter(object):
    def __init__(self, mode):
        be = libusb_package.get_libusb1_backend()
        self.dev = None
        for _ in range(30):
            self.dev = usb.core.find(idVendor=0x1314, idProduct=0x1521, backend=be) or \
                usb.core.find(idVendor=0x1314, idProduct=0x1520, backend=be)
            if self.dev:
                break
            time.sleep(1)
        if not self.dev:
            sys.exit('no adapter (1314:1520/1521)')
        intf = self.dev.get_active_configuration()[(0, 0)]

        def ep(direction):
            return usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(
                e.bEndpointAddress) == direction and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
        self.ep_in, self.ep_out = ep(usb.util.ENDPOINT_IN), ep(usb.util.ENDPOINT_OUT)
        usb.util.claim_interface(self.dev, 0)
        self.lock = threading.Lock()
        self.gone = None
        for f in init_frames(mode):
            self.write(f)

    def write(self, b):
        with self.lock:
            self.ep_out.write(b, timeout=1000)

    def beat(self):
        while not self.gone:
            try:
                self.write(frame(0xAA))
            except usb.core.USBError as e:
                print('heartbeat:', e)
            time.sleep(2)

    def messages(self):
        """(type, payload) of each message as it comes; ends when the adapter is gone."""
        buf = b''
        while True:
            try:
                buf += bytes(self.ep_in.read(65536, timeout=500))
            except usb.core.USBTimeoutError:
                continue
            except usb.core.USBError as e:
                self.gone = str(e)
                return
            while len(buf) >= 16:
                magic, ln, typ, chk = struct.unpack('<IIII', buf[:16])
                if magic != MAGIC or chk != typ ^ 0xFFFFFFFF or ln > MAX_LEN:
                    k = buf.find(struct.pack('<I', MAGIC), 1)
                    buf = buf[k:] if k > 0 else b''
                    continue
                if len(buf) < 16 + ln:
                    break
                p, buf = buf[16:16 + ln], buf[16 + ln:]
                yield typ, p


class View(object):
    def __init__(self, mode):
        self.ad = Adapter(mode)
        self.ff = subprocess.Popen(FFMPEG, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.sound = {}
        self.frame, self.frames, self.shown = None, 0, 0
        self.root = tkinter.Tk()
        self.root.title('VestaAuto - Carlinkit adapter (%s)' % ('CarPlay' if mode == 'carplay' else 'Android Auto'))
        self.canvas = tkinter.Canvas(self.root, width=W, height=H, bg='black', highlightthickness=0, cursor='hand2')
        self.canvas.pack()
        self.image = tkinter.PhotoImage(width=W, height=H)
        self.canvas.create_image(0, 0, image=self.image, anchor='nw')
        self.status = self.canvas.create_text(W // 2, H // 2, text='waiting for the phone at the adapter...',
                                              fill='#888888', font=('Segoe UI', 14))
        for event, action in (('<ButtonPress-1>', DOWN), ('<B1-Motion>', MOVE), ('<ButtonRelease-1>', UP)):
            self.canvas.bind(event, lambda e, a=action: self.touch(e, a))
        self.root.protocol('WM_DELETE_WINDOW', self.close)

    def touch(self, e, action):
        x, y = min(max(e.x, 0), W - 1), min(max(e.y, 0), H - 1)
        try:
            self.ad.write(frame(0x05, struct.pack('<4I', action, x * 10000 // W, y * 10000 // H, 0)))
        except usb.core.USBError as err:
            print('touch:', err)

    def read(self):
        for typ, p in self.ad.messages():
            if typ == 0x06 and len(p) > 20:
                # + an access unit delimiter: ffmpeg's parser ends a frame only when the next one starts, and CarPlay
                # sends a frame only on a change - without it the picture is one change late (2026-12-14)
                self.ff.stdin.write(p[20:] + AUD)
                self.ff.stdin.flush()
                self.frames += 1
            elif typ == 0x07 and len(p) > 12 + 4:
                dec = struct.unpack('<I', p[:4])[0]
                if dec in AUDIO:
                    if dec not in self.sound:
                        self.sound[dec] = Pcm(*AUDIO[dec])
                    self.sound[dec].put(p[12:])
            elif typ in (0x02, 0x04):
                kind = struct.unpack('<I', p[:4])[0] if len(p) >= 4 else 0
                print('%s %s' % (NAMES[typ], {3: 'CarPlay', 5: 'Android Auto'}.get(kind, kind) if typ == 0x02 else ''))
        print('adapter gone:', self.ad.gone)

    def decoded(self):
        size = W * H * 3
        while True:
            data = self.ff.stdout.read(size)
            if len(data) < size:
                return
            self.frame = data

    def paint(self):
        if self.frame:
            frame_, self.frame = self.frame, None
            self.image.configure(data=b'P6 %d %d 255\n' % (W, H) + frame_, format='PPM')
            if self.shown == 0:
                self.canvas.delete(self.status)
            self.shown += 1
        if self.ad.gone:
            self.close()
            return
        self.root.after(15, self.paint)

    def close(self):
        self.ad.gone = self.ad.gone or 'closed'
        for p in self.sound.values():
            p.close()
        self.ff.kill()
        print('video: %d frames from the adapter, %d shown' % (self.frames, self.shown))
        try:
            usb.util.release_interface(self.ad.dev, 0)
        except usb.core.USBError:
            pass
        self.root.destroy()

    def run(self):
        for fn in (self.ad.beat, self.read, self.decoded):
            threading.Thread(target=fn, daemon=True).start()
        self.paint()
        self.root.mainloop()


if __name__ == '__main__':
    View(sys.argv[1] if len(sys.argv) > 1 else 'carplay').run()
