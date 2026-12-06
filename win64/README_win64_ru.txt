MicronSDR - 64-битная сборка (Windows x64)
English: README_win64.txt
==========================================

Что лежит в этой папке
----------------------
libportaudio.dll      PortAudio v19.7.0 x64 (MME, DirectSound, WASAPI, WDM-KS; без ASIO).
libportaudio.dll.a    библиотека импорта для линковки (-lportaudio).
portaudio.h           заголовок PortAudio v19.7.0 (тот же, что в portaudio_win/).
pa_win_wasapi.h,
pa_win_waveformat.h   заголовки WASAPI-расширений PortAudio (на будущее: монопольный режим).
DttSP.dll             DttSP x64, собран из ..\DttSP_src (libDttSP, порт DttSP из OpenExpertSDR).
DttSP2.dll, DttSP3.dll  копии DttSP.dll: второй приёмник и передатчик (у каждой копии
                      своё состояние DSP).
libfftw3f-3.def       список функций FFTW, которые использует DttSP (для справки).

Чего здесь НЕТ - положить самому
--------------------------------
libfftw3f-3.dll  и  fftw3.h   - из архива fftw-3.3.5-dll64.zip с сайта fftw.org
                                (страница "Windows": "64-bit version").
                                Из архива нужны только эти два файла.

Как собрать
-----------
1. Qt Creator -> Projects -> добавить комплект "Desktop Qt 5.15.2 MinGW 64-bit".
   Каталог сборки взять отдельный, например C:\Users\user\Desktop\Release64,
   чтобы не смешивать с 32-битными файлами в C:\Users\user\Desktop\Release.
2. qmake сам выберет ветку 64 бит в MicronSDR.pro (QT_ARCH = x86_64) и скопирует
   все *.dll из этой папки рядом с MicronSDR.exe.
3. Всё, что нужно для запуска (эти DLL, Qt5*.dll, плагины Qt, libgcc/libstdc++/
   libwinpthread), qmake копирует рядом с MicronSDR.exe сам - windeployqt не нужен.
   Подробная инструкция: ..\BUILD_WIN64.txt

Пересобрать DttSP самому (необязательно)
----------------------------------------
..\DttSP_src\build_dttsp_win64.bat - компилятором MinGW 8.1 64-bit из Qt
(C:\Qt\Tools\mingw810_64\bin; другой путь - через переменную MINGW).
Нужны libfftw3f-3.dll и fftw3.h в этой папке. Результат кладётся сюда же.

Что НЕ нужно в 64-битной сборке (это 32-битные файлы старой папки Release)
-----------------------------------------------------------------------
portaudio_x86.dll, DttSP*.dll (2011 г., 32 бита), libfftw3f-3.dll (32 бита),
pthreadVC.dll, MSVCR90 (нужен был старой DttSP), libgcc_s_dw2-1.dll,
sCtrl.dll (программа его не использует).

FTDI (ftd2xx.dll) копировать не нужно: 64-битная программа берёт 64-битный
ftd2xx.dll из C:\Windows\System32, его ставит драйвер FTDI (CDM).

DFNNR кнопки NR (v385)
----------------------
deepfilter.dll              libDF 0.5.7 (DeepFilterNet, Hendrik Schroeter; Apache-2.0 / MIT), сборка
                            Windows x64 из AetherSDR (third_party/deepfilter). Нужен Microsoft Visual
                            C++ 2015-2022 runtime (VCRUNTIME140.dll).
DeepFilterNet3_onnx.tar.gz  модель DeepFilterNet3 (программа читает её рядом с MicronSDR.exe).
DeepFilterNet_LICENSE.txt, DeepFilterNet_LICENSE-APACHE.txt, DeepFilterNet_LICENSE-MIT.txt
                            лицензии libDF и модели, без изменений.
.pro копирует всё это к MicronSDR.exe. Без них DFNNR в меню кнопки NR недоступен (причина в логе);
NNR и NR2 это не затрагивает.
libwdsp.dll / libwdsp_avx2.dll версии v385 содержат esdrAudioSetNNRTuning и esdrAudioSetEMNRPost2
(настройки NNR и заполнение шумом NR2 в окне настроек NR).
