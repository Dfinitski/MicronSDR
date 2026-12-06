# MicronSDR

The control program of the **Micron-TRX** transceiver and the **SDR-Micron** receiver (N7DDC) for
Windows x64: the receiver and transmitter DSP, the panorama and waterfall, the wideband bandscope,
the digital modes built in, and remote work with the radio over the network or the internet
through **micron-server**.

Russian version: [README_ru.md](README_ru.md).

![MicronSDR: the panorama, the waterfall and the WB wideband bandscope, in the remote mode](docs/screenshot.png)

## Devices

The radio is connected by USB (FTDI FT232H, the FTDI driver of Windows), or reached through
micron-server (below). The device is chosen in Options -> SDR.

**Micron-TRX - the transceiver**
- The panorama is the band scope of the transceiver itself: 48 kHz .. 1.536 MHz wide, up to
  40 frames a second, with a smooth waterfall (Qt 6 / Direct3D 11), its speed and time scale, the
  3D panorama and the band plan over it.
- **WB** - the wideband bandscope 0 .. 38.4 MHz from the second receiver of the transceiver,
  zoom and pan with the waterfall kept, double click to tune.
- Two receivers (VFO A / VFO B, RX2, split, RIT / XIT), ATT / LNA with ATT Auto, BPF bypass.
- The transmitter: Drive, TUNE, TONE (two-tone test), MOX, DUP (the receiver during the
  transmission), MON, the TX spectrum on the panorama, power and SWR.
- **PureSignal** (PS) - the adaptive predistortion of the power amplifier.
- The firmware of the transceiver is updated from the program (Options -> Firmware).

**SDR-Micron - the receiver**
- The same program without the transmitter: the panorama is made from its 192 kHz IQ
  (the receiver in the middle of the screen), all receive modes, the noise reduction and the
  digital-mode decoders.

**For both**
- The receiver: AGC (off / long / slow / med / fast), filters by mode (buttons and variable),
  squelch, the RX equalizer, binaural (BIN).
- The noise reduction: NB, NB2, ANF and the NR button with three methods - **NNR** (the neural
  network of WDSP), **DFNNR** (DeepFilterNet3) and **NR2** (spectral, with the AetherSDR
  settings); the right click opens their settings window.
- The S-meter (separate window), the calibration of the frequency and the levels, the station
  memory panel, the frequency history, the recorder / player (REC / PLAY).
- Spots on the panorama: DX cluster, POTA, SOTA, PSK Reporter.
- External control: **TCI** (loggers, WSJT-X and others through TCI), **CAT** (serial port),
  **VAC** (the audio to and from other programs).
- The look: the Deep Ocean theme (colours in themes/, styles in styles/); English and Russian.

## Modulations

| | Receive | Transmit |
|---|---|---|
| AM | yes | yes |
| SAM (synchronous AM) | yes | as AM |
| LSB / USB | yes | yes |
| NFM | yes | yes |
| DIGL / DIGU (data, for digital modes) | yes | yes |
| CW (and CW reverse) | yes | yes: the keyer of the transceiver, the paddle, the CW messages (macros) |
| FreeDV (FDV) | yes | yes |

The transmitter processing (WDSP): the microphone gain, the equalizer, the compressor, the
leveler and the ALC, the AM carrier level; the transmit filter follows the mode.

## Digital modes in the program (no external software)

- **FT8 / FT4 / WSPR** (FTX button) - the decoders and encoders of WSJT-X, receive and transmit:
  the waterfall of the audio, the decoded list, the countries of the callsigns, the QSO by
  clicks, PSK Reporter / wsprnet.org reports, the log and QRZ.com.
- **JS8** (JS8 button) - the decoder of JS8Call, receive and transmit, all speeds.
- **FreeDV** (mode FDV) - RADE V1 and codec2 1600 / 700D / 700E, receive and transmit; the
  filters are the band of the sub-mode; the callsign at the end of each over (RADE) or in the
  text channel.
- **CW decoder** (CWD) - three decoders: GGM (ggmorse), DFT and **DeepCW** (a neural network);
  the speed and the tone found automatically.
- **RTTY decoder** (RTD) - 45.45 baud / 170 Hz, the neural network **DeepRTTY**; the receiver
  filter around the signal.
- **CW messages** (CWM) - the macros sent by the keyer of the transceiver.

## Remote work through micron-server

**micron-server** is a separate program next to the radio: on a Windows or Linux computer, a
small board (Radxa) or an old Android phone with the transceiver on its USB (OTG). MicronSDR
connects to it instead of the USB, with the orange button right of Start, and works almost as
with the radio on the desk.

- **The local network**: the servers are found by themselves (their name, callsign, location,
  antenna, who is connected); a password for listening and a master password for transmitting.
- **The internet**: a station at **micronsdr.com/CALLSIGN** through the relay - no open port and
  no public address at home; the connection is encrypted (wss://). The same station also opens in
  a browser (the web client).
- **What the server does**: the receiver (demodulation, filters, AGC) runs there, the program
  gets the audio (Opus, about 20 kbit/s) and the panorama of exactly the part it shows, one point
  per pixel, 15 frames a second (about 50 - 100 kbit/s). The waterfall, the noise reduction and
  the decoders work on that in the program as on USB.
- **WB in the remote mode**: the server sweeps its second receiver over the range the window
  shows and sends only the result.
- **Transmitting**: the microphone is processed in the program (equalizer, compressor, leveler)
  and sent to the server, which modulates and limits it; CW messages are timed by the server;
  TUNE and TONE work; the server stops a transmission when the link is lost.
- **Public stations**: one operator controls, the others watch and listen (the band, the mode and
  the panorama follow the operator); a queue and a time limit per operator; the owner's master
  password takes the control at once.
- In the remote mode there is no PureSignal, no second receiver and no binaural (the server
  sends the audio, not the IQ).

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
  the clone (`Micron-Server` beside `MicronSDR`), built once with its `build_win.bat`; the build takes
  its TLS library (mbedTLS) from there. Without it everything else works.

## Building

1. **Times New Roman.** The font is Microsoft's and may not be redistributed, so it is not
   in the repository. Copy it from your Windows into the project:

       copy C:\Windows\Fonts\times.ttf src\images\font\Times_New_Roman.ttf

2. Open `src\MicronSDR.pro` in Qt Creator, choose the kit *Desktop Qt 6.x MinGW 64-bit*,
   Build (Release).
3. The result is `MicronSDR.exe` in `release\` with everything it needs next to it: the
   DLLs, models and data of `src\win64\` and the Qt libraries are copied at build time
   (no windeployqt). `src\Resources\` (the panorama backgrounds) is copied too.

The shaders of the panorama (`src\shaders\*.vert`, `*.frag`) are compiled by `qsb` when qmake
runs; after changing a shader: Build -> Run qmake.

More: [src/win64/README_win64.txt](src/win64/README_win64.txt) (the run-time DLLs and where they come
from), the libraries built from source here: `src\WDSP_src\` (WDSP, `build_wdsp_win64.bat`),
`src\FT_src\` (FT8 / FT4 / WSPR), `src\JS8_src\` (JS8), `src\FreeDV_src\` (FreeDV / RADE).
Step by step, with the common problems: [BUILD_WIN64.txt](BUILD_WIN64.txt).

The changes, version by version: [QT6_PORT.txt](QT6_PORT.txt) ([Russian](QT6_PORT_ru.txt)).

## Settings

The settings live in `%USERPROFILE%\MicronSDR`. On the first start (no settings there yet) the
program takes them from the `Config_1.cfg` next to `MicronSDR.exe` - the release has the author's
settings in it. Later a new `Config_1.cfg` put next to the program is offered once (Yes loads it,
No keeps the settings of the computer). Options -> Save As / Load save and load such files.

Releases (the ready program, no build needed): https://github.com/Dfinitski/MicronSDR/releases -
see [docs/RELEASE_NOTES_v404.md](docs/RELEASE_NOTES_v404.md) (the notes of each release: docs/RELEASE_NOTES_vNNN.md).
