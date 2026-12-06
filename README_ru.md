# MicronSDR

Программа управления трансивером **Micron-TRX** (N7DDC) для Windows x64: DSP
приемника и передатчика, панорама и водопад, широкополосный обзор WB
(0 .. 38,4 МГц), CW / RTTY / FT8 / FT4 / WSPR / JS8 / FreeDV, TCI, CAT,
шумодавы NNR / DFNNR / NR2 и удаленный режим через **micron-server**
(отдельный проект).

English version: [README.md](README.md).

## Происхождение и лицензия

MicronSDR — измененная версия **ExpertSDR** A2.1, (C) 2012 Expert Electronics,
Валерий Михайловский, через ее открытый порт OpenExpertSDR
(https://github.com/florintanasa/OpenExpertSDR).

MicronSDR — свободная программа под лицензией **GNU General Public License v3 или
более поздней** (GPL-3.0-or-later), см. [LICENSE](LICENSE). Уведомления об авторских
правах исходных файлов сохранены. Части других авторов и их лицензии перечислены в
[THIRD_PARTY.md](THIRD_PARTY.md); благодарности есть и в окне About.

## Что нужно

- **Qt 6.7 или новее** (разработка на Qt 6.12.0), комплект *Desktop Qt MinGW 64-bit*, с
  компонентом *Qt Shader Tools* и закрытыми заголовками QtGui (ставятся вместе с Qt) —
  Qt Maintenance Tool -> Qt 6.12.0 -> MinGW 64-bit, Qt Shader Tools.
- **Драйвер FTDI (CDM)** для Micron-TRX: программа использует 64-битный `ftd2xx.dll`,
  который драйвер ставит в `C:\Windows\System32` (в репозитории его нет).
- **Шрифт Times New Roman** (см. ниже).
- По желанию, для удаленного режима через интернет (`wss://`): **micron-server** рядом с
  этой папкой (`..\Micron-Server`), один раз собранный его `build_win.bat`; сборка берет
  оттуда библиотеку TLS (mbedTLS). Без него все остальное работает.

## Сборка

1. **Times New Roman.** Шрифт принадлежит Microsoft и не может распространяться, поэтому его
   нет в репозитории. Скопируйте его из своей Windows в проект:

       copy C:\Windows\Fonts\times.ttf images\font\Times_New_Roman.ttf

2. Откройте `MicronSDR.pro` в Qt Creator, выберите комплект *Desktop Qt 6.x MinGW 64-bit*,
   Build (Release).
3. Результат — `MicronSDR.exe` в `release\` со всем нужным рядом: DLL, модели и данные из
   `win64\` и библиотеки Qt копируются при сборке (windeployqt не нужен). Папка `Resources\`
   (фоны панорамы) тоже копируется.

Шейдеры панорамы (`shaders\*.vert`, `*.frag`) компилируются `qsb` при запуске qmake; после
изменения шейдера: Build -> Run qmake.

Подробнее: [win64/README_win64_ru.txt](win64/README_win64_ru.txt) (DLL времени выполнения и
откуда они), библиотеки, собираемые здесь из исходников: `WDSP_src\` (WDSP,
`build_wdsp_win64.bat`), `FT_src\` (FT8 / FT4 / WSPR), `JS8_src\` (JS8), `FreeDV_src\`
(FreeDV / RADE). `BUILD_WIN64_ru.txt` — старая пошаговая инструкция (написана для Qt 5.15;
часть про Qt заменяют комплект Qt 6 и шаги выше).

Изменения по версиям: [QT6_PORT_ru.txt](QT6_PORT_ru.txt) ([English](QT6_PORT.txt)).

## Настройки

Настройки хранятся в `%USERPROFILE%\MicronSDR`. Файл `Config_1.cfg` рядом с
`MicronSDR.exe` при запуске предлагается как настройки по умолчанию.
