// aasplash.cpp - Android Auto's support splash: which one, its memes (aasplash.h).
#include "aasplash.h"
#include <stddef.h>

SplashKind SplashFor(bool support, int speed)
{
    if (support)
        return SPLASH_NONE;
    return speed > kSplashMovingKmh ? SPLASH_TIMED : SPLASH_ASK;
}

static const wchar_t* const kMemes[] = {   // (the user 2026-11-15: memes about the hungry programmer, picked at random)
    L"Программист пишет код за еду. Еда закончилась где-то на звуке Android Auto.",
    L"Кофе превращается в код. Кофе закончился — код держится на честном слове.",
    L"Этот экран написан на пустой желудок. Следующий — уже на ваш бутерброд.",
    L"Android Auto в машине работает. Холодильник разработчика — нет.",
    L"Последнюю пиццу съели на протоколе TLS. Протокол победил, пицца — нет.",
    L"Разработчик питается багами. Баги кончились — помогите на шаурму.",
};

int SplashMemeCount()
{
    return (int)(sizeof(kMemes) / sizeof(kMemes[0]));
}

const wchar_t* SplashMeme(unsigned pick)
{
    return kMemes[pick % (unsigned)SplashMemeCount()];
}
