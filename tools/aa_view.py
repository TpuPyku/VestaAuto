"""The PC bench with a screen: Android Auto from the phone shown live in a window 800 x 480 (the head unit's), the
mouse as the finger - press, drag, release go to the phone as touches. The H.264 is decoded by ffmpeg (on PATH).

    python aa_view.py        (re-plug the phone's cable before each run: its session lives until then)
"""
import subprocess
import threading
import time
import tkinter

import aa_bench
import aamsg

W, H = 800, 480
# One decoding thread: frame threads held 10+ frames back (the window stayed black); with "-fflags nobuffer" not
# one frame came out at all. One thread: 3-4 frames behind, ~0.2 s at the phone's ~18 a second (2026-11-13).
FFMPEG = ['ffmpeg', '-v', 'error', '-threads', '1', '-probesize', '32', '-analyzeduration', '0', '-f', 'h264',
          '-i', '-', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']


class View(object):
    def __init__(self, session_args):
        self.ff = subprocess.Popen(FFMPEG, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.session = aa_bench.Session(*session_args, video=self.ff.stdin)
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
        if action != aamsg.DRAG:
            print('touch %s at %d, %d' % ('press' if action == aamsg.PRESS else 'release', x, y))

    def decoded(self):   # ffmpeg's frames, the latest kept
        size = W * H * 3
        while True:
            data = self.ff.stdout.read(size)
            if len(data) < size:
                return
            self.frame = data

    def paint(self):
        if self.frame:
            frame, self.frame = self.frame, None
            self.image.configure(data=b'P6 %d %d 255\n' % (W, H) + frame, format='PPM')
            self.shown += 1
        self.root.after(15, self.paint)

    def close(self):
        print('video: %d frames from the phone, %d shown' % (self.session.frames, self.shown))
        self.root.destroy()

    def run(self):
        threading.Thread(target=self.session.run, kwargs={'seconds': 3600}, daemon=True).start()
        threading.Thread(target=self.decoded, daemon=True).start()
        self.paint()
        self.root.mainloop()


def main():
    link = aa_bench.connect()
    if link:
        View(link).run()


if __name__ == '__main__':
    main()
