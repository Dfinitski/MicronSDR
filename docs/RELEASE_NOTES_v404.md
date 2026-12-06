# MicronSDR v404 - release

05.12.2026. The control program of the **Micron-TRX** transceiver and the **SDR-Micron**
receiver (N7DDC) for Windows x64. Russian version: [RELEASE_NOTES_v404_ru.md](RELEASE_NOTES_v404_ru.md).

## What the computer needs

- Windows 10 or 11, 64-bit, a graphics card with Direct3D 11 (any of the last ten years).
- **The FTDI driver (CDM)** of Micron-TRX / SDR-Micron - the one already installed for the
  radio. Do not put an `ftd2xx.dll` next to the program: it takes the one of the driver.
- **Microsoft Visual C++ 2015-2022 Redistributable (x64)** (`vc_redist.x64.exe` from
  microsoft.com) - only for the neural decoders and noise reduction (DeepCW, DeepRTTY, DFNNR).
  Most computers have it. Without it those three are greyed out, everything else works.

Nothing is installed: the program runs from its folder.

## Installing

1. Unpack the whole archive into a folder of its own, for example `C:\MicronSDR`. Keep the
   folders inside it (`platforms`, `imageformats`, `styles`, `iconengines`, `tls`,
   `Resources`) - without `platforms` the program does not start.
2. Start `MicronSDR.exe`.
3. Options -> SDR: choose the device (Micron-TRX or SDR-Micron, USB or a remote server).

## The first start: the settings

The settings of the program live in `%USERPROFILE%\MicronSDR`. When that folder has no settings
yet (a new computer), the program takes them from `Config_1.cfg` next to `MicronSDR.exe`.
The `Config_1.cfg` of this release holds the author's settings: the panorama and the waterfall
(palette, levels, speed, background), the colours, the filters and modes of the bands, the noise
reduction, the spots, the digital-mode windows.

The personal settings are left empty in it - fill in your own:
- Options -> SDR -> SoundCard Options: the microphone and the speakers / headphones.
- FT8 / JS8 windows -> settings: your callsign, locator, antenna.
- Spots: the login of the DX cluster (your callsign).
- CW messages (CWM): your macros.
- Options -> Calibration: the frequency of your radio, if it needs it.

**Fixed in this release:** before, the first start did not load `Config_1.cfg` (the program
wrote its look settings first and then thought it was not the first start), and new users got
the built-in defaults - the green waterfall. Now `Config_1.cfg` is loaded.

## If you already use MicronSDR

Your settings in `%USERPROFILE%\MicronSDR` stay. At the first start of this version the program
asks once whether to load the new `Config_1.cfg`:
- **Yes** - the author's settings replace yours (your callsign, sound devices and the other
  personal settings have to be entered again);
- **No** - your settings stay, the question does not come back.

Save your own settings first if you may want them back: Options -> Save As.

## What is in it

- The smooth waterfall of Qt 6 / Direct3D 11, the 3D panorama, the band plan, the backgrounds.
- **WB** - the wideband bandscope 0 .. 38.4 MHz from the second receiver of Micron-TRX, also in
  the remote mode; zoom and pan keep the waterfall.
- The noise reduction: NB, NB2, ANF, NR with NNR (WDSP), DFNNR (DeepFilterNet3) and NR2.
- The digital modes without external programs: FT8 / FT4 / WSPR, JS8, FreeDV (RADE V1,
  1600 / 700D / 700E; the transmit filters as in AetherSDR), the CW decoders (GGM, DFT, DeepCW),
  the RTTY decoder (DeepRTTY), CW messages.
- PureSignal, TCI, CAT, VAC, spots of DX cluster / POTA / SOTA / PSK Reporter.
- Remote work through **micron-server** (local network and micronsdr.com): the waterfall now
  runs at the steady speed of the server (the time scale no longer jumps).
- The filter moved by the mouse wheel is aligned to the tuning step without moving the
  panorama.

The full list of the changes, version by version: `QT6_PORT.txt` in the repository.

## The archive

`MicronSDR.exe`, the Qt 6 and MinGW run-time DLLs, the DSP and decoder libraries (WDSP, FFTW,
PortAudio, Opus, FreeDV / codec2, FT8 / JS8, ONNX Runtime, DeepFilterNet), the neural models,
`cty.dat`, the panorama backgrounds (`Resources`), `Config_1.cfg`, these notes, `LICENSE`,
`THIRD_PARTY.md`.

## Problems

The program writes a log: `Documents\Micronsdr_log\micron_log.txt`. Send it with a description
of the problem.

## License

GNU General Public License v3 or later (`LICENSE`). The sources:
https://github.com/Dfinitski/MicronSDR. MicronSDR is a modified version of ExpertSDR A2.1,
(C) 2012 Expert Electronics; the other authors and their licenses: `THIRD_PARTY.md`.
