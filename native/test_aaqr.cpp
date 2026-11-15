// test_aaqr.cpp - aaqr.cpp on the PC: the QR code drawn into a memory bitmap, its finder patterns where they belong.
#include "aaqr.h"
#include <stdio.h>

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static bool Dark(HDC dc, int x, int y)
{
    return GetPixel(dc, x, y) == RGB(0, 0, 0);
}

int main()
{
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = 400;
    bi.bmiHeader.biHeight = 400;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    SelectObject(dc, bmp);
    RECT all = { 0, 0, 400, 400 };
    FillRect(dc, &all, (HBRUSH)GetStockObject(GRAY_BRUSH));
    int px = 4, x = 20, y = 30;
    int n = QrDraw(dc, x, y, px, "https://boosty.to/vesta_home");
    Check(n >= 21 && n <= 41, "a short link: a small QR code (21..41 modules)");
    int q = 4 * px;   // (the quiet zone: 4 light modules round it)
    Check(!Dark(dc, x, y) && !Dark(dc, x + q - 1, y + q - 1), "the quiet zone round it: light");
    Check(Dark(dc, x + q, y + q) && Dark(dc, x + q + 6 * px, y + q + 6 * px), "the top left finder: dark corners");
    Check(!Dark(dc, x + q + px, y + q + px) && Dark(dc, x + q + 3 * px, y + q + 3 * px),
          "... a light ring inside, its dark centre");
    int r = x + q + (n - 1) * px, b = y + q + (n - 1) * px;
    Check(Dark(dc, r, y + q) && Dark(dc, x + q, b), "the top right and bottom left finders: dark corners");
    COLORREF white = RGB(255, 255, 255), gray = RGB(128, 128, 128);
    int end = x + (n + 8) * px, bottom = y + (n + 8) * px;
    Check(GetPixel(dc, x, y) == white && GetPixel(dc, end - 1, bottom - 1) == white && GetPixel(dc, r + px, y + q) == white,
          "the quiet zone: white, to its far corner");
    Check(GetPixel(dc, end, y) == gray && GetPixel(dc, x, bottom) == gray, "nothing drawn past it");
    Check(QrDraw(dc, 0, 0, px, NULL) == 0, "no text: nothing (0)");
    DeleteDC(dc);
    DeleteObject(bmp);
    printf("test_aaqr: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
