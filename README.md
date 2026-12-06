# MicronSDR

The control program of the **Micron-TRX** transceiver (N7DDC) for Windows x64:
the receiver and transmitter DSP, the panorama and waterfall, the WB wideband
bandscope (0 .. 38.4 MHz), CW / RTTY / FT8 / FT4 / WSPR / JS8 / FreeDV, TCI, CAT,
the noise reduction NNR / DFNNR / NR2, and the remote mode with
**micron-server** (a separate project).

Russian version: [README_ru.md](README_ru.md).

## Origin and license

MicronSDR is a modified version of **ExpertSDR** A2.1, (C) 2012 Expert Electronics,
Valery Mikhaylovsky, through its open port OpenExpertSDR
(https://github.com/florintanasa/OpenExpertSDR).

MicronSDR is free software under the **GNU General Public License v3 or later**
(GPL-3.0-or-later), see [LICENSE](LICENSE). The copyright notices of the original
files are kept. The parts by other authors and their licenses are listed in
[THIRD_PARTY.md](THIRD_PARTY.md); the credits are also in the About window.

## What you need

- **Qt 6.7 or newer** (developed with Qt 6.12.0), kit *Desktop Qt MinGW 64-bit*, with the
  components *Qt Shader Tools* and the private headers of QtGui (installed with Qt)
  - Qt Maintenance Tool -> Qt 6.12.0 -> MinGW 64-bit, Qt Shader Tools.
- **The FTDI driver (CDM)** of Micron-TRX: the program uses the 64-bit `ftd2xx.dll`
  that the driver installs in `C:\Windows\System32` (it is not part of this repository).
- **The font Times New Roman** (see below).
- Optional, for the remote mode over the internet (`wss://`): **micron-server** next to
  this folder (`..\Micron-Server`), built once with its `build_win.bat`; the build takes
  its TLS library (mbedTLS) from there. Without it everything else works.

## Building

1. **Times New Roman.** The font is Microsoft's and may not be redistributed, so it is not
   in the repository. Copy it from your Windows into the project:

       copy C:\Windows\Fonts\times.ttf images\font\Times_New_Roman.ttf

2. Open `MicronSDR.pro` in Qt Creator, choose the kit *Desktop Qt 6.x MinGW 64-bit*,
   Build (Release).
3. The result is `MicronSDR.exe` in `release\` with everything it needs next to it: the
   DLLs, models and data of `win64\` and the Qt libraries are copied at build time
   (no windeployqt). `Resources\` (the panorama backgrounds) is copied too.

The shaders of the panorama (`shaders\*.vert`, `*.frag`) are compiled by `qsb` when qmake
runs; after changing a shader: Build -> Run qmake.

More: [win64/README_win64.txt](win64/README_win64.txt) (the run-time DLLs and where they come
from), the libraries built from source here: `WDSP_src\` (WDSP, `build_wdsp_win64.bat`),
`FT_src\` (FT8 / FT4 / WSPR), `JS8_src\` (JS8), `FreeDV_src\` (FreeDV / RADE).
`BUILD_WIN64.txt` is the older step-by-step guide (written for Qt 5.15; the Qt 6 kit and
the steps above replace its Qt part).

The changes, version by version: [QT6_PORT.txt](QT6_PORT.txt) ([Russian](QT6_PORT_ru.txt)).

## Settings

The settings live in `%USERPROFILE%\MicronSDR`. A `Config_1.cfg` placed next to
`MicronSDR.exe` is offered at the start as the default settings.
