// aasplash.h - Android Auto's support splash (2026-11-15, the user): no feature locked. Each session, before the
// phone's screen: moving - shown while the screen loads (kSplashMs), then the phone's screen by itself (safety: no
// button to press); standing (or the speed not known) - "Продолжить?" with OK and Cancel (back to VestaHome). A
// VestaHome support license (VestaCore vlicense, "welcome ... support=1") - none.
#ifndef AASPLASH_H
#define AASPLASH_H

enum SplashKind { SPLASH_NONE, SPLASH_TIMED, SPLASH_ASK };
enum { kSplashMs = 5000, kSplashMovingKmh = 5 };

// speed: km/h, -1 not known
SplashKind SplashFor(bool support, int speed);
// One of the memes about the hungry programmer, by `pick` (any number)
const wchar_t* SplashMeme(unsigned pick);
int SplashMemeCount();

#endif
