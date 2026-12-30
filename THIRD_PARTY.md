# Third-party components

MicronSDR as a whole: **GPL-3.0-or-later** ([LICENSE](LICENSE)). It contains or uses the
following parts; their own license files are kept in their folders.

| Component | Where | Authors | License |
|---|---|---|---|
| ExpertSDR A2.1 / OpenExpertSDR (the base of the program) | most of `src/` | Expert Electronics, Valery Mikhaylovsky | GPL-3.0-or-later |
| WDSP (receiver NB / NR / ANF / EQ, NNR, NR2, transmitter) | `src/WDSP_src/`, `src/win64/libwdsp*.dll` | Warren Pratt, NR0V | GPL-2.0-or-later |
| AetherSDR (WB window, NNR / DFNNR / NR2 settings, WDSP patches 34 / 35, waterfall, the FTX map: `src/map/`, `src/FtxMapView.*`, `src/PskHeardMe.*`) | ported code, marked in the file headers | AetherSDR developers | GPL-3.0 |
| QGeoView 1.1.0 with the patches of AetherSDR (the map of the FTX mode), compiled in | `src/QGeoView/` | Andrey Yaroshenko and contributors | LGPL-3.0 (`src/QGeoView/LICENSE`) |
| OpenStreetMap map tiles (downloaded by the FTX map, cached on disk) | not in the repository | OpenStreetMap contributors | ODbL (data), attribution shown on the map |
| QUISK (the receiver chain QRxChain follows it) | `src/QRxChain.*` | Jim Ahlstrom, N2ADR | GPL-2.0-or-later |
| WSJT-X 3.0.2 decoders (FT8 / FT4 / WSPR; the multithreaded FT8 decoder is in the library but not used since v410) | `src/FT_src/`, `src/win64/libftx.dll` | Joe Taylor, K1JT, and the WSJT-X team | GPL-3.0 (`src/FT_src/COPYING`) |
| JS8Call core | `src/JS8_src/`, `src/js8/`, `src/win64/libjs8.dll` | Jordan Sherer, KN4CRD, and the JS8Call developers | GPL-3.0 |
| FreeDV / codec2 / RADE | `src/FreeDV_src/`, `src/win64/libfdv.dll`, `src/win64/libcodec2.dll` | David Rowe, VK5DGR, and contributors | LGPL-2.1 (codec2), BSD-2-Clause (RADE) |
| FFTW 3.3.5 | `src/win64/libfftw3-3.dll`, `src/WDSP_src/fftw3.h` | M. Frigo, S. G. Johnson | GPL-2.0-or-later |
| PortAudio v19.7 | `src/win64/libportaudio.dll`, `src/portaudio_win/` | Ross Bencina, Phil Burk and contributors | MIT |
| Opus | `src/win64/libopus.dll` | Xiph.Org Foundation and contributors | BSD-3-Clause |
| ONNX Runtime | `src/onnxruntime/`, `src/win64/onnxruntime.dll` | Microsoft | MIT (`src/onnxruntime/LICENSE`) |
| DeepFilterNet3 / libDF (DFNNR) | `src/win64/deepfilter.dll`, `src/win64/DeepFilterNet3_onnx.tar.gz` | Hendrik Schröter | MIT or Apache-2.0 (`src/win64/DeepFilterNet_LICENSE*.txt`) |
| DeepCW model (CW decoder) | `src/win64/model.onnx*` | e04 / deepcw-engine | AGPL-3.0 (`src/win64/DeepCW_LICENSE.txt`) |
| DeepRTTY model (RTTY decoder) | `src/win64/deeprtty.onnx*` | its authors | AGPL-3.0 (`src/win64/DeepRTTY_LICENSE.txt`) |
| ggmorse (CW decoder) | `src/ggmorse/` | Georgi Gerganov | MIT (`src/ggmorse/LICENSE`) |
| miniz (permessage-deflate of the remote mode) | `src/SdrPlugin/MicronTrx/miniz/` | Rich Geldreich, RAD Game Tools, Valve | MIT (`src/SdrPlugin/MicronTrx/miniz/LICENSE`) |
| pocketfft | `src/FT_src/c/pocketfft/`, `src/JS8_src/fft/` | Max-Planck-Society, Martin Reinecke | BSD-3-Clause (`LICENSE.md`) |
| CRCpp | `src/js8/vendor/CRCpp/` | Daniel Bahr | BSD-3-Clause (header) |
| QextSerialPort (CAT) | `src/Cat/` | B. Fosdick, L. Staskawicz, D. Zhang | MIT (headers) |
| mbedTLS (remote mode over `wss://`) | linked from micron-server's build | Arm / TrustedFirmware.org | Apache-2.0 |
| cty.dat (country list) | `src/win64/cty.dat` | Jim Reisert, AD1C (country-files.com) | free to use |
| DS-Digital font (frequency digits) | `src/images/font/DS-DIGI.TTF` | Dusit Supasawat | freeware, as distributed by its author |
| Qt 6 | not in the repository | The Qt Company and contributors | LGPL-3.0 |
| Microsoft Visual C++ runtime (vcruntime140*.dll, msvcp140*.dll) | `src/win64/` | Microsoft | the Visual Studio redistributable files, shipped with the program as Microsoft allows |
| FTDI D2XX driver setup (CDM*.exe) | `src/win64/drivers/` | Future Technology Devices International | FTDI driver licence (in the setup), redistributable with FTDI-based products |

Not in the repository (see [README.md](README.md)):

- **Times New Roman** (`src/images/font/Times_New_Roman.ttf`): Microsoft's font, may not be
  redistributed; copy it from `C:\Windows\Fonts\times.ttf` before building.
- **FTDI D2XX** (`ftd2xx.dll`): proprietary, installed with the FTDI driver (its setup in
  `src/win64/drivers/`), loaded at run time.
