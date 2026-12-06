MicronSDR - the 64-bit build (Windows x64)
==========================================
Russian version: README_win64_ru.txt

What is in this folder
----------------------
libportaudio.dll      PortAudio v19.7.0 x64 (MME, DirectSound, WASAPI, WDM-KS; no ASIO).
libportaudio.dll.a    the import library for linking (-lportaudio).
portaudio.h           the PortAudio v19.7.0 header (the same as in portaudio_win/).
pa_win_wasapi.h,
pa_win_waveformat.h   the headers of the WASAPI extensions of PortAudio (for later: exclusive mode).
DttSP.dll             DttSP x64, built from ..\DttSP_src (libDttSP, the DttSP port of OpenExpertSDR).
DttSP2.dll, DttSP3.dll  copies of DttSP.dll: the second receiver and the transmitter (each copy
                      has its own DSP state).
libfftw3f-3.def       the list of the FFTW functions DttSP uses (for reference).

What is NOT here - put it yourself
----------------------------------
libfftw3f-3.dll  and  fftw3.h   - from fftw-3.3.5-dll64.zip on fftw.org
                                  (the "Windows" page: "64-bit version").
                                  Only these two files of the archive are needed.

How to build
------------
1. Qt Creator -> Projects -> add the kit "Desktop Qt 5.15.2 MinGW 64-bit".
   Use a separate build folder, e.g. C:\Users\user\Desktop\Release64,
   so that it does not mix with the 32-bit files in C:\Users\user\Desktop\Release.
2. qmake chooses the 64-bit branch of MicronSDR.pro by itself (QT_ARCH = x86_64) and copies
   all *.dll of this folder next to MicronSDR.exe.
3. Everything needed to run (these DLLs, Qt5*.dll, the Qt plugins, libgcc/libstdc++/
   libwinpthread) is copied next to MicronSDR.exe by qmake itself - no windeployqt needed.
   Detailed instructions: ..\BUILD_WIN64.txt

Rebuilding DttSP yourself (optional)
------------------------------------
..\DttSP_src\build_dttsp_win64.bat - with the MinGW 8.1 64-bit compiler of Qt
(C:\Qt\Tools\mingw810_64\bin; another path through the MINGW variable).
libfftw3f-3.dll and fftw3.h must be in this folder. The result goes here too.

What is NOT needed in the 64-bit build (the 32-bit files of the old Release folder)
-------------------------------------------------------------------------------------
portaudio_x86.dll, DttSP*.dll (2011, 32 bit), libfftw3f-3.dll (32 bit),
pthreadVC.dll, MSVCR90 (needed by the old DttSP), libgcc_s_dw2-1.dll,
sCtrl.dll (not used by the program).

FTDI (ftd2xx.dll) need not be copied: the 64-bit program takes the 64-bit
ftd2xx.dll from C:\Windows\System32, installed by the FTDI driver (CDM).

DFNNR of the NR button (v385)
-----------------------------
deepfilter.dll              libDF 0.5.7 (DeepFilterNet, Hendrik Schroeter; Apache-2.0 / MIT), the
                            Windows x64 build AetherSDR ships (third_party/deepfilter). It needs the
                            Microsoft Visual C++ 2015-2022 runtime (VCRUNTIME140.dll).
DeepFilterNet3_onnx.tar.gz  the DeepFilterNet3 model (the program reads it next to MicronSDR.exe).
DeepFilterNet_LICENSE.txt, DeepFilterNet_LICENSE-APACHE.txt, DeepFilterNet_LICENSE-MIT.txt
                            the licenses of libDF and the model, unchanged.
The .pro copies all of them next to MicronSDR.exe. Without them DFNNR is greyed out in the menu of
the NR button (the log says why); NNR and NR2 are not affected.
libwdsp.dll / libwdsp_avx2.dll of v385 have esdrAudioSetNNRTuning and esdrAudioSetEMNRPost2 (the NNR
tuning and the NR2 noise fill of the NR settings window).
