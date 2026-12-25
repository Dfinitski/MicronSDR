MicronSDR - the run-time files of the 64-bit build (Windows x64)
================================================================
Russian version: README_win64_ru.txt
Version of this file: 24.12.2026 (MicronSDR v405).

Everything here is copied next to MicronSDR.exe when the program is
built (MicronSDR.pro: all *.dll, *.dat, the models and their licenses,
the drivers folder);
no windeployqt, nothing to copy by hand. How to build:
BUILD_WIN64.txt (in the root of the
repository; next to MicronSDR.pro in a copy without the src folder).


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
  libftx.dll           FT8 / FT4 / WSPR - the decoders and encoders of WSJT-X 3.0.2 (GPL-3.0),
                       with the multithreaded FT8 decoder (MTD, 1.30 on), built from ..\FT_src
                       (MSYS2, build.sh).
  ALLCALL7.TXT         the callsign data base of the multithreaded FT8 decoder (WSJT-X, from
                       JTDX; read next to the program): calls not in it are not taken from weak
                       decodes, against false decodes.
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

The Microsoft Visual C++ runtime (for onnxruntime.dll and deepfilter.dll)
  vcruntime140.dll,
  vcruntime140_1.dll,
  msvcp140.dll,
  msvcp140_1.dll       the Visual C++ 2015-2022 runtime x64, next to the program (as AetherSDR
                       ships it), so the computer needs no VC++ Redistributable. From the
                       redist folder of Visual Studio 2022 (Build Tools are enough):
                       VC\Redist\MSVC\<version>\x64\Microsoft.VC143.CRT\ - the files
                       Microsoft allows to ship with a program.

drivers\ - the USB driver of the radio (copied to drivers\ next to the program)
  CDM*.exe             the D2XX driver setup of FTDI for Windows (ftdichip.com, Drivers ->
                       D2XX, "setup executable"), as FTDI distributes it. The program offers
                       to run it when it finds no driver at the start (DriverSetup.cpp); the
                       installer offers it when Windows has no ftd2xx.dll.

What the computer needs (not in this folder)
--------------------------------------------
- Nothing else. The FTDI driver installs the 64-bit ftd2xx.dll into C:\Windows\System32;
  the program takes it from there. Do not put an ftd2xx.dll next to the program.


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
  ALLCALL7.TXT                  the multithreaded FT8 decoder works without its check of the calls.
  vcruntime140*.dll, msvcp140*.dll
                                DeepCW, DeepRTTY and DFNNR need the VC++ Redistributable on the
                                computer (most have it); without it they are greyed out.
  drivers\CDM*.exe              a computer without the FTDI driver gets only the link to the
                                FTDI page.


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
