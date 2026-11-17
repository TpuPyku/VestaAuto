// resample.h - 16-bit stereo PCM from one rate to another (2026-11-17, the user: Android Auto's music sounded worse
// than over Bluetooth, "сжатие похоже больше"): the phone sends 48 kHz PCM, uncompressed; the unit's sound plays
// 44.1 kHz (VestaHome's player too) - the system's own conversion is crude. A windowed sinc (Kaiser), kTaps samples,
// kPhases steps between two of them, integer only (the unit has no FPU): the treble kept to ~20 kHz, what lies above
// 22 kHz cut instead of folding back as false tones. A piece at a time, any length: the same as all at once.
#ifndef RESAMPLE_H
#define RESAMPLE_H

enum { kTaps = 32, kPhases = 128 };

struct Resampler {
    int   inRate, outRate;
    int   step;                         // input frames an output frame, 16.16
    int   pos;                          // the next output's place after hist's start, 16.16
    short hist[(kTaps + 4096) * 2];     // the input not yet used up (kTaps before the place), stereo
    int   histN;                        // frames in hist
    short coef[kPhases + 1][kTaps];     // Q14
};

// Ready for in -> out (the same: copied as it is).
void ResampleInit(Resampler* r, int inRate, int outRate);
// frames of stereo in; at most cap frames out; returns the frames written. Input beyond what hist holds waits:
// feed pieces of at most 4096 frames, or call again with the rest (as the player does).
int  Resample(Resampler* r, const short* in, int frames, short* out, int cap);

#endif
