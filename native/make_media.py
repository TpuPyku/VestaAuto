"""The add-on's test media (the video probe, step 1 of Android Auto): from any video, with ffmpeg,
media/test.mp4 and media/test.h264 (beside native/) - 800x480, 30 frames a second, H.264 constrained baseline (no B-frames,
as a phone's hardware encoder streams it), an IDR every 2 s, ~2 Mbit/s; the raw stream Annex B with an access unit
delimiter before each frame (gstfeed.cpp splits it by them).

    python make_media.py <video> [seconds]
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), 'media')


def args(src, seconds, dst):
    return ['ffmpeg', '-y', '-v', 'error', '-i', src, '-t', str(seconds), '-an',
            '-vf', 'scale=800:480:force_original_aspect_ratio=decrease,pad=800:480:(ow-iw)/2:(oh-ih)/2,fps=30',
            '-c:v', 'libx264', '-profile:v', 'baseline', '-level', '3.1', '-pix_fmt', 'yuv420p',
            '-b:v', '2M', '-maxrate', '2M', '-bufsize', '1M', '-g', '60', '-bf', '0',
            '-x264-params', 'aud=1:repeat-headers=1', dst]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    seconds = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    os.makedirs(OUT, exist_ok=True)
    for name in ('test.mp4', 'test.h264'):
        subprocess.run(args(sys.argv[1], seconds, os.path.join(OUT, name)), check=True)
        print(name, os.path.getsize(os.path.join(OUT, name)) // 1024, 'KB')


if __name__ == '__main__':
    main()
