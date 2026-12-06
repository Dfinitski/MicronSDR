MicronSDR - файлы времени выполнения 64-битной сборки (Windows x64)
==================================================================
English: README_win64.txt
Версия файла: 05.12.2026 (MicronSDR v401).

Все, что здесь лежит, копируется рядом с MicronSDR.exe при сборке
программы (MicronSDR.pro: все *.dll, *.dat, модели и их лицензии);
windeployqt не нужен, вручную ничего копировать не надо. Как собирать:
..\BUILD_WIN64_ru.txt.


Что лежит в этой папке
----------------------
DSP
  libwdsp.dll          WDSP 2.10 (Warren Pratt, NR0V; GPL-2.0-or-later) + esdr_glue.c:
                       приемники (NB, NR / NNR / NR2, ANF, EQ, АРУ) и передатчик.
                       Собран из ..\WDSP_src (build_wdsp_win64.bat). Нужен libfftw3-3.dll.
  libwdsp_avx2.dll     то же, собранное для процессоров с AVX2 + FMA: нейросетевой шумодав
                       примерно вдвое быстрее. Программа берет его, если процессор умеет,
                       иначе libwdsp.dll.
  libfftw3-3.dll       FFTW 3.3.5 x64, двойная точность (fftw-3.3.5-dll64.zip с fftw.org;
                       GPL-2.0-or-later). Его использует WDSP.

Звук
  libportaudio.dll     PortAudio v19.7.0 x64 (MME, DirectSound, WASAPI, WDM-KS; без ASIO; MIT).
  libportaudio.dll.a   его библиотека импорта (программа компонуется с -lportaudio).
  portaudio.h,
  pa_win_wasapi.h,
  pa_win_waveformat.h  заголовки PortAudio для сборки.
  libopus.dll          Opus 1.5.2 (BSD-3-Clause): звук удаленного режима (micron-server).

Цифровые виды связи
  libftx.dll           FT8 / FT4 / WSPR - декодеры и кодеры WSJT-X (GPL-3.0), собраны из
                       ..\FT_src (MSYS2, build.sh).
  libjs8.dll           JS8 - декодер JS8Call (GPL-3.0), собран из ..\JS8_src.
  libfdv.dll,
  libcodec2.dll        FreeDV: RADE и codec2 1600 / 700D / 700E (LGPL-2.1 / BSD-2-Clause),
                       собраны из ..\FreeDV_src (build_win.sh). libfdv.dll нужен libcodec2.dll.
  cty.dat              список стран (AD1C, country-files.com): страны позывных в окне FT.

Нейросети (загружаются при работе; без них выключена только эта функция)
  onnxruntime.dll      ONNX Runtime 1.20.1 (Microsoft, MIT; onnxruntime_LICENSE.txt) для
                       декодеров DeepCW и DeepRTTY.
  model.onnx,
  model.onnx.json      DeepCW - CW-декодер панели декодера CW (e04/deepcw-engine, AGPL-3.0;
                       DeepCW_LICENSE.txt).
  deeprtty.onnx,
  deeprtty.onnx.json   DeepRTTY - RTTY-декодер, 45,45 бод / 170 Гц (AGPL-3.0;
                       DeepRTTY_LICENSE.txt).
  deepfilter.dll       libDF 0.5.7 (DeepFilterNet, Hendrik Schroeter; MIT / Apache-2.0): DFNNR
                       кнопки NR. Сборка для Windows x64 из поставки AetherSDR.
  DeepFilterNet3_onnx.tar.gz
                       модель DeepFilterNet3 для DFNNR (читается рядом с MicronSDR.exe).
  DeepFilterNet_LICENSE.txt, DeepFilterNet_LICENSE-APACHE.txt, DeepFilterNet_LICENSE-MIT.txt
                       лицензии libDF и модели, без изменений.

Больше не используются (остались от старой сборки с DttSP; оставлены, не мешают)
  libfftw3f-3.dll      FFTW 3.3.5 x64, одинарная точность - сейчас его никто не загружает.
  libfftw3f-3.def      список его функций, которые использовал DttSP.
  fftw3.h              заголовок FFTW той сборки (в WDSP_src есть свой).


Что нужно на компьютере (не в этой папке)
-----------------------------------------
- Драйвер FTDI (CDM) для Micron-TRX: программа берет 64-битный ftd2xx.dll из
  C:\Windows\System32, который ставит драйвер. Не кладите ftd2xx.dll рядом с программой.
- Microsoft Visual C++ 2015-2022 Redistributable (x64), "vc_redist.x64.exe" с
  microsoft.com: он нужен onnxruntime.dll и deepfilter.dll (VCRUNTIME140.dll, MSVCP140.dll).
  На большинстве компьютеров он уже есть. Без него DeepCW, DeepRTTY и DFNNR выключены
  (серые, причина в логе); все остальное работает.


Если файла нет
--------------
  libwdsp*.dll, libfftw3-3.dll  qmake предупреждает ("WDSP x64 not found" / "FFTW x64 not
                                found"); у программы нет DSP приемника.
  libportaudio.dll.a, portaudio.h
                                qmake останавливается: программу не собрать.
  libftx.dll / libjs8.dll / libfdv.dll
                                этот вид связи (FT8-FT4-WSPR / JS8 / FreeDV) выключен.
  onnxruntime.dll, модели       DeepCW / DeepRTTY выключены.
  deepfilter.dll или его модель DFNNR в меню кнопки NR серый; NNR и NR2 не затронуты.
  libopus.dll                   нет удаленного режима.
  cty.dat                       окно FT не показывает страны.


Пересборка (обычно не нужна)
----------------------------
  libwdsp*.dll   ..\WDSP_src\build_wdsp_win64.bat - MinGW из Qt; по умолчанию
                 C:\Qt\Tools\mingw810_64\bin, другой - через переменную MINGW (его папка
                 bin). libfftw3-3.dll должен быть здесь. Результат кладется сюда.
  libftx.dll     ..\FT_src\README_ru.txt      (MSYS2 MINGW64, build.sh)
  libjs8.dll     ..\JS8_src\README_ru.txt     (MSYS2 MINGW64, build.sh)
  libfdv.dll,
  libcodec2.dll  ..\FreeDV_src\README_ru.txt  (build_win.sh)
Затем в Qt Creator: Build -> Run qmake, Build -> Rebuild Project.
