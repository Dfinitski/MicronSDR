MicronSDR - the run-time files of the 64-bit build (Windows x64)
================================================================
Russian version: README_win64_ru.txt
Version of this file: 05.12.2026 (MicronSDR v401).

Everything here is copied next to MicronSDR.exe when the program is
built (MicronSDR.pro: all *.dll, *.dat, the models and their licenses);
no windeployqt, nothing to copy by hand. How to build:
..\BUILD_WIN64.txt.


What is in this folder
----------------------
DSP
  libwdsp.dll          WDSP 2.10 (Warren Pratt, NR0V; GPL-2.0-or-later) + esdr_glue.c: the
                       receivers (NB, NR / NNR / NR2, ANF, EQ, AGC) and the transmitter.
                       Built from ..\WDSP_src (build_wdsp_win64.bat). Needs libfftw3-3.dll.
  libwdsp_avx2.dll     the same, built for AVX2 + FMA processors: the neural NR about twice
                       faster. The program takes it when the processor can, else libwdsp.dll.
  libfftw3-3.dll       FFTW 3.3.5 x64, double precision (fftw-3.3.5-dll64.zip from fftw.org;
                       GPL-2.0-or-later). Used by WDSP.

Audio
  libportaudio.dll     PortAudio v19.7.0 x64 (MME, DirectSound, WASAPI, WDM-KS; no ASIO; MIT).
  libportaudio.dll.a   its import library (the program links with -lportaudio).
  portaudio.h,
  pa_win_wasapi.h,
  pa_win_waveformat.h  the PortAudio headers for the build.
  libopus.dll          Opus 1.5.2 (BSD-3-Clause): the audio of the remote mode (micron-server).

Digital modes
  libftx.dll           FT8 / FT4 / WSPR - the decoders and encoders of WSJT-X (GPL-3.0),
                       built from ..\FT_src (MSYS2, build.sh).
  libjs8.dll           JS8 - the decoder of JS8Call (GPL-3.0), built from ..\JS8_src.
  libfdv.dll,
  libcodec2.dll        FreeDV: RADE and codec2 1600 / 700D / 700E (LGPL-2.1 / BSD-2-Clause),
                       built from ..\FreeDV_src (build_win.sh). libfdv.dll needs libcodec2.dll.
  cty.dat              the country list (AD1C, country-files.com): the countries of the
                       callsigns in the FT window.

Neural networks (loaded at run time; without them only that function is off)
  onnxruntime.dll      ONNX Runtime 1.20.1 (Microsoft, MIT; onnxruntime_LICENSE.txt), for the
                       DeepCW and DeepRTTY decoders.
  model.onnx,
  model.onnx.json      DeepCW - the CW decoder of the CW decoder panel (e04/deepcw-engine,
                       AGPL-3.0; DeepCW_LICENSE.txt).
  deeprtty.onnx,
  deeprtty.onnx.json   DeepRTTY - the RTTY decoder, 45.45 baud / 170 Hz (AGPL-3.0;
                       DeepRTTY_LICENSE.txt).
  deepfilter.dll       libDF 0.5.7 (DeepFilterNet, Hendrik Schroeter; MIT / Apache-2.0): DFNNR of
                       the NR button. The Windows x64 build AetherSDR ships.
  DeepFilterNet3_onnx.tar.gz
                       the DeepFilterNet3 model for DFNNR (read next to MicronSDR.exe).
  DeepFilterNet_LICENSE.txt, DeepFilterNet_LICENSE-APACHE.txt, DeepFilterNet_LICENSE-MIT.txt
                       the licenses of libDF and the model, unchanged.

Not used any more (left from the old DttSP build; kept, harmless)
  libfftw3f-3.dll      FFTW 3.3.5 x64, single precision - nothing imports it now.
  libfftw3f-3.def      the list of its functions DttSP used.
  fftw3.h              the FFTW header of that build (WDSP_src has its own).


What the computer needs (not in this folder)
--------------------------------------------
- The FTDI driver (CDM) of Micron-TRX: the program takes the 64-bit ftd2xx.dll from
  C:\Windows\System32, installed by the driver. Do not put an ftd2xx.dll next to the program.
- The Microsoft Visual C++ 2015-2022 Redistributable (x64), "vc_redist.x64.exe" from
  microsoft.com: onnxruntime.dll and deepfilter.dll need it (VCRUNTIME140.dll, MSVCP140.dll).
  Most computers have it already. Without it DeepCW, DeepRTTY and DFNNR are off (greyed out,
  the log says why); everything else works.


Without a file
--------------
  libwdsp*.dll, libfftw3-3.dll  qmake warns ("WDSP x64 not found" / "FFTW x64 not found"); the
                                program has no receiver DSP.
  libportaudio.dll.a, portaudio.h
                                qmake stops: the program cannot be built.
  libftx.dll / libjs8.dll / libfdv.dll
                                that mode (FT8-FT4-WSPR / JS8 / FreeDV) is off.
  onnxruntime.dll, the models   DeepCW / DeepRTTY are off.
  deepfilter.dll or its model   DFNNR is greyed out in the menu of the NR button; NNR and NR2
                                are not affected.
  libopus.dll                   no remote mode.
  cty.dat                       the FT window shows no countries.


Rebuilding (usually not needed)
-------------------------------
  libwdsp*.dll   ..\WDSP_src\build_wdsp_win64.bat - with the MinGW of Qt; by default
                 C:\Qt\Tools\mingw810_64\bin, another one through the variable MINGW (its bin
                 folder). libfftw3-3.dll must be here. The result goes here.
  libftx.dll     ..\FT_src\README.txt      (MSYS2 MINGW64, build.sh)
  libjs8.dll     ..\JS8_src\README.txt     (MSYS2 MINGW64, build.sh)
  libfdv.dll,
  libcodec2.dll  ..\FreeDV_src\README.txt  (build_win.sh)
Then in Qt Creator: Build -> Run qmake, Build -> Rebuild Project.
