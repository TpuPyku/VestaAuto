// test_aasplash.cpp - aasplash.cpp: which splash, the memes.
#include "aasplash.h"
#include <stdio.h>
#include <wchar.h>

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

int main()
{
    Check(SplashFor(true, 0) == SPLASH_NONE && SplashFor(true, 90) == SPLASH_NONE, "the support license: no splash");
    Check(SplashFor(false, 90) == SPLASH_TIMED && SplashFor(false, kSplashMovingKmh + 1) == SPLASH_TIMED,
          "moving: shown while the screen loads, no button");
    Check(SplashFor(false, 0) == SPLASH_ASK && SplashFor(false, kSplashMovingKmh) == SPLASH_ASK,
          "standing (up to 5 km/h): asked, OK / Cancel");
    Check(SplashFor(false, -1) == SPLASH_ASK, "the speed not known: asked");
    int n = SplashMemeCount();
    bool all = n >= 5;
    for (int i = 0; i < n; i++)
        all = all && SplashMeme(i) && wcslen(SplashMeme(i)) > 20 && wcscmp(SplashMeme(i), SplashMeme(i + 1)) != 0;
    Check(all, "five memes and more, each its own");
    Check(SplashMeme(n) == SplashMeme(0) && SplashMeme(0xFFFFFFFFu) == SplashMeme(0xFFFFFFFFu % n),
          "any number picks one of them");
    printf("test_aasplash: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
