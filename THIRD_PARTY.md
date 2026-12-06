# Third-party components

MicronSDR as a whole: **GPL-3.0-or-later** ([LICENSE](LICENSE)). It contains or uses the
following parts; their own license files are kept in their folders.

| Component | Where | Authors | License |
|---|---|---|---|
| ExpertSDR A2.1 / OpenExpertSDR (the base of the program) | most of the sources | Expert Electronics, Valery Mikhaylovsky | GPL-3.0-or-later |
| WDSP (receiver NB / NR / ANF / EQ, NNR, NR2, transmitter) | `WDSP_src/`, `win64/libwdsp*.dll` | Warren Pratt, NR0V | GPL-2.0-or-later |
| AetherSDR (WB window, NNR / DFNNR / NR2 settings, WDSP patches 34 / 35, waterfall) | ported code, marked in the file headers | AetherSDR developers | GPL-3.0 |
| QUISK (the receiver chain QRxChain follows it) | `QRxChain.*` | Jim Ahlstrom, N2ADR | GPL-2.0-or-later |
| WSJT-X decoders (FT8 / FT4 / WSPR) | `FT_src/`, `win64/libftx.dll` | Joe Taylor, K1JT, and the WSJT-X team | GPL-3.0 (`FT_src/COPYING`) |
| JS8Call core | `JS8_src/`, `js8/`, `win64/libjs8.dll` | Jordan Sherer, KN4CRD, and the JS8Call developers | GPL-3.0 |
| FreeDV / codec2 / RADE | `FreeDV_src/`, `win64/libfdv.dll`, `win64/libcodec2.dll` | David Rowe, VK5DGR, and contributors | LGPL-2.1 (codec2), BSD-2-Clause (RADE) |
| FFTW 3.3.5 | `win64/libfftw3-3.dll`, `WDSP_src/fftw3.h` | M. Frigo, S. G. Johnson | GPL-2.0-or-later |
| PortAudio v19.7 | `win64/libportaudio.dll`, `portaudio_win/` | Ross Bencina, Phil Burk and contributors | MIT |
| Opus | `win64/libopus.dll` | Xiph.Org Foundation and contributors | BSD-3-Clause |
| ONNX Runtime | `onnxruntime/`, `win64/onnxruntime.dll` | Microsoft | MIT (`onnxruntime/LICENSE`) |
| DeepFilterNet3 / libDF (DFNNR) | `win64/deepfilter.dll`, `win64/DeepFilterNet3_onnx.tar.gz` | Hendrik Schröter | MIT or Apache-2.0 (`win64/DeepFilterNet_LICENSE*.txt`) |
| DeepCW model (CW decoder) | `win64/model.onnx*` | e04 / deepcw-engine | AGPL-3.0 (`win64/DeepCW_LICENSE.txt`) |
| DeepRTTY model (RTTY decoder) | `win64/deeprtty.onnx*` | its authors | AGPL-3.0 (`win64/DeepRTTY_LICENSE.txt`) |
| ggmorse (CW decoder) | `ggmorse/` | Georgi Gerganov | MIT (`ggmorse/LICENSE`) |
| miniz (permessage-deflate of the remote mode) | `SdrPlugin/MicronTrx/miniz/` | Rich Geldreich, RAD Game Tools, Valve | MIT (`miniz/LICENSE`) |
| pocketfft | `FT_src/c/pocketfft/`, `JS8_src/fft/` | Max-Planck-Society, Martin Reinecke | BSD-3-Clause (`LICENSE.md`) |
| CRCpp | `js8/vendor/CRCpp/` | Daniel Bahr | BSD-3-Clause (header) |
| QextSerialPort (CAT) | `Cat/` | B. Fosdick, L. Staskawicz, D. Zhang | MIT (headers) |
| mbedTLS (remote mode over `wss://`) | linked from micron-server's build | Arm / TrustedFirmware.org | Apache-2.0 |
| cty.dat (country list) | `win64/cty.dat` | Jim Reisert, AD1C (country-files.com) | free to use |
| DS-Digital font (frequency digits) | `images/font/DS-DIGI.TTF` | Dusit Supasawat | freeware, as distributed by its author |
| Qt 6 | not in the repository | The Qt Company and contributors | LGPL-3.0 |

Not in the repository (see [README.md](README.md)):

- **Times New Roman** (`images/font/Times_New_Roman.ttf`): Microsoft's font, may not be
  redistributed; copy it from `C:\Windows\Fonts\times.ttf` before building.
- **FTDI D2XX** (`ftd2xx.dll`): proprietary, installed with the FTDI driver, loaded at run time.
