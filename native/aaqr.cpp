// aaqr.cpp - a QR code drawn with GDI (aaqr.h).
#include "aaqr.h"
#include "qrcodegen.h"

int QrDraw(HDC dc, int x, int y, int px, const char* text)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];   // (3.9 KB each: off the stack)
    if (!text || !qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                       qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return 0;
    int n = qrcodegen_getSize(qr);
    RECT all = { x, y, x + (n + 8) * px, y + (n + 8) * px };
    FillRect(dc, &all, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HBRUSH dark = (HBRUSH)GetStockObject(BLACK_BRUSH);
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++)
            if (qrcodegen_getModule(qr, c, r)) {
                RECT m = { x + (c + 4) * px, y + (r + 4) * px, x + (c + 5) * px, y + (r + 5) * px };
                FillRect(dc, &m, dark);
            }
    return n;
}
