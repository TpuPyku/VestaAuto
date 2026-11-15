// aaqr.h - a QR code drawn with GDI (Nayuki's qrcodegen, MIT: third_party/qrcodegen) - the support splash's link
// (2026-11-15: boosty.to/vesta_home), read by the phone's camera, no internet on the unit needed.
#ifndef AAQR_H
#define AAQR_H

#include <windows.h>

// The code of `text` at (x, y), px pixels a module, with its 4-module light quiet zone round it (the whole: (n + 8) *
// px square); the modules' count n (0: nothing drawn - no text, or too long).
int QrDraw(HDC dc, int x, int y, int px, const char* text);

#endif
