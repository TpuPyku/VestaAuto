"""The PC bench with a screen: Android Auto from the phone shown live in a window 800 x 480 (the head unit's), the
mouse as the finger - press, drag, release go to the phone as touches. The H.264 is decoded by ffmpeg (on PATH).

    python aa_view.py        (re-plug the phone's cable before each run: its session lives until then)
"""
import os
import queue
import subprocess
import threading
import time
import tkinter
import traceback

import aa_bench
import aamsg

W, H = 800, 480
# One decoding thread: frame threads held 10+ frames back (the window stayed black); with "-fflags nobuffer" not
# one frame came out at all. One thread: 3-4 frames behind, ~0.2 s at the phone's ~18 a second (2026-11-13).
FFMPEG = ['ffmpeg', '-v', 'error', '-threads', '1', '-probesize', '32', '-analyzeduration', '0', '-f', 'h264',
          '-i', '-', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']


LOG = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'aa_view.log')


def log(text):
    with open(LOG, 'a', encoding='utf-8') as f:
        f.write('%s %s\n' % (time.strftime('%H:%M:%S'), text))


def guarded(name, fn, *args, **kwargs):
    """A thread's work: its end (and a fall, with the traceback) in the log."""
    def run():
        try:
            fn(*args, **kwargs)
            log('%s: ended' % name)
        except Exception:
            log('%s: FELL\n%s' % (name, traceback.format_exc()))
    return threading.Thread(target=run, daemon=True)


class Pcm(object):
    """A sound channel's player: ffplay on raw 16-bit PCM; fed by its own thread from a short queue, so a slow
    player never holds the session (the video) - when full, the newest piece is dropped."""

    def __init__(self, ch, rate, channels, err):
        self.ch, self.dropped = ch, 0
        self.p = subprocess.Popen(['ffplay', '-nodisp', '-loglevel', 'error', '-probesize', '32', '-analyzeduration',
                                   '0', '-f', 's16le', '-ar', str(rate), '-ch_layout', 'stereo' if channels == 2 else
                                   'mono', '-i', '-'], stdin=subprocess.PIPE, stderr=err)
        self.q = queue.Queue(maxsize=64)
        guarded('sound %d' % ch, self.pump).start()

    def put(self, pcm):
        try:
            self.q.put_nowait(pcm)
        except queue.Full:
            self.dropped += 1

    def pump(self):
        while True:
            self.p.stdin.write(self.q.get())
            self.p.stdin.flush()

    def close(self):
        self.p.kill()


class View(object):
    def __init__(self, session_args):
        self.fferr = open(LOG + '.ffmpeg', 'wb')
        self.ff = subprocess.Popen(FFMPEG, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.fferr)
        self.sound = {4: Pcm(4, 48000, 2, self.fferr), 5: Pcm(5, 16000, 1, self.fferr),
                      6: Pcm(6, 16000, 1, self.fferr)}   # media, guidance, system (as offered)
        self.decoded_n, self.touches = 0, 0
        self.session = aa_bench.Session(*session_args, video=self.ff.stdin, audio=self.sound)
        self.root = tkinter.Tk()
        self.root.title('VestaAuto - Android Auto (bench)')
        self.canvas = tkinter.Canvas(self.root, width=W, height=H, bg='black', highlightthickness=0, cursor='hand2')
        self.canvas.pack()
        self.image = tkinter.PhotoImage(width=W, height=H)
        self.canvas.create_image(0, 0, image=self.image, anchor='nw')
        self.frame, self.shown = None, 0
        for event, action in (('<ButtonPress-1>', aamsg.PRESS), ('<B1-Motion>', aamsg.DRAG),
                              ('<ButtonRelease-1>', aamsg.RELEASE)):
            self.canvas.bind(event, lambda e, a=action: self.touch(e, a))
        self.root.protocol('WM_DELETE_WINDOW', self.close)

    def touch(self, e, action):
        x, y = min(max(e.x, 0), W - 1), min(max(e.y, 0), H - 1)
        self.session.send(aamsg.INPUT, aamsg.touch(x, y, action, int(time.time() * 1e6)))
        self.touches += 1
        if action != aamsg.DRAG:
            print('touch %s at %d, %d' % ('press' if action == aamsg.PRESS else 'release', x, y))

    def decoded(self):   # ffmpeg's frames, the latest kept
        size = W * H * 3
        while True:
            data = self.ff.stdout.read(size)
            if len(data) < size:
                log('ffmpeg: its output ended (%d bytes)' % len(data))
                return
            self.frame = data
            self.decoded_n += 1

    def stats(self):   # every 5 s: where the frames stop, if they do
        last = (-1, -1, -1)
        while True:
            time.sleep(5)
            now = (self.session.frames, self.decoded_n, self.shown)
            log('phone %d, decoded %d, shown %d, touches %d%s' % (now + (self.touches, '' if now != last else
                                                                         ' - NOTHING MOVED')))
            last = now

    def paint(self):
        if self.frame:
            frame, self.frame = self.frame, None
            self.image.configure(data=b'P6 %d %d 255\n' % (W, H) + frame, format='PPM')
            self.shown += 1
        if not self.session_thread.is_alive():   # the session over (the cable out): the window closes by itself
            log('session over (%s): closing' % self.session.gone)
            self.close()
            return
        self.root.after(15, self.paint)

    def close(self):
        log('closed: phone %d, decoded %d, shown %d; sound dropped %s' % (self.session.frames, self.decoded_n,
            self.shown, dict((c, p.dropped) for c, p in self.sound.items())))
        for p in self.sound.values():
            p.close()
        print('video: %d frames from the phone, %d shown' % (self.session.frames, self.shown))
        self.root.destroy()

    def run(self):
        log('=== aa_view started')
        self.session_thread = guarded('session', self.session.run, seconds=3600)
        self.session_thread.start()
        guarded('decoder', self.decoded).start()
        guarded('stats', self.stats).start()
        self.paint()
        self.root.mainloop()


def main():
    link = aa_bench.connect()
    if link:
        View(link).run()


if __name__ == '__main__':
    main()
