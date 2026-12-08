# VestaAuto

Android Auto by cable on the Lada Vesta head unit (Windows CE 6), a VestaHome add-on. A wireless probe (1.17-1.19,
not finished): the phone's «Start head unit server» found over the unit's hotspot or the phone's own hotspot;
over Wi-Fi the sound keeps 0.6 s in hand (1.19: the stream stops up to 0.7 s at times).

Беспроводной Android Auto (1.20, на ГУ ещё не проверен): кнопка «Android Auto по Wi-Fi: вкл» (запоминается)
объявляет службу Android Auto в Bluetooth ГУ; телефон, сопряжённый с ГУ, сам открывает канал, узнаёт точку доступа
ГУ (VestaHome → Wi-Fi → «Точка доступа»), подключается к ней и к ГУ по TCP 5288 — без режима разработчика. Каждый
шаг — в журнале VestaAuto («AA BT: …»). Closed source; the program
itself is free. A support splash shows at each session start (a donation link, boosty.to/vesta_home) unless the
unit has a support license: `VestaLicense.key` for its ID (shown in VestaHome, "О системе"), checked by VestaAuto
itself (VestaCore `vlicense`).

Licence: see `LICENSE` (all rights reserved; the compiled program free to use and pass on).

Third-party code: BearSSL 0.6 (MIT, `third_party/bearssl-0.6`), QR Code generator by Project Nayuki (MIT,
`third_party/qrcodegen`, v1.8.0). VestaCore (`core/`, by the same author) is used here by the author's permission.

## Support the project

VestaAuto is free. If you like it:

- give the repository a ⭐ star (the **Star** button at the top of the page) — it helps others find it;
- support the development on [Boosty](https://boosty.to/vesta_home) — voluntary, everything stays free.
