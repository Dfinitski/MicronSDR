libjs8.dll - декодер JS8 из JS8Call для MicronSDR (окно JS8: кнопка FT, её стрелка: JS8)
English: README.txt

Декодер - C++-декодер JS8Call 2.3+ (JS8.cpp, Allan Bazinet W6BAZ,
https://github.com/js8call/js8call, GPL v3), без частей Qt, с простым C-интерфейсом
(js8_api.h). Ему нужны C++20, boost, Eigen и FFTW, поэтому он собирается как DLL
в MSYS2, как libftx.dll (FT_src), и MicronSDR загружает её во время работы.

Файлы
  JS8core.cpp    декодер (JS8.cpp из JS8Call без классов Worker / Decoder) и C-интерфейс в конце
  js8core.hpp    JS8.hpp без Qt (массивы Костаса, события декодирования)
  commons.h      константы JS8Call (подрежимы)
  js8_api.h      интерфейс: js8_decode(), js8_encode() (для теста), js8_period_samples()
  test/test_js8.cpp   тест: кадры кодируются, модулируются, добавляется шум, декодируются
                 (все подрежимы)
  build.sh       сборка (Windows)
  build_linux.sh сборка для Linux (ниже); fft/: FFT для неё, glibc_compat.c

Сборка (тот же MSYS2, что и для FT_src)
  1. Запустить "MSYS2 MINGW64" (меню Пуск).
  2. Один раз: компилятор, FFTW, boost и Eigen (от boost и Eigen нужны только заголовки):
       pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-fftw mingw-w64-x86_64-boost mingw-w64-x86_64-eigen3
  3. Перейти в эту папку и собрать:
       cd /c/Users/user/Desktop/ExpertSDR_64/JS8_src
       ./build.sh
     Около минуты. В конце: "== OK: libjs8.dll ..." и тест: для каждого подрежима
     3 кадра декодированы при 0 и -12 дБ ("3 decodes").
  4. Скопировать libjs8.dll в win64\ (рядом с libftx.dll), пересобрать MicronSDR: она
     копируется рядом с MicronSDR.exe вместе с остальными DLL из win64\.
Если что-то не так: прислать build.log.

Можно декодировать и WAV-файл (12 кГц, 16 бит, моно, один период с его начала):
       ./test_js8.exe file.wav 0        (0 Normal, 1 Fast, 2 Turbo, 4 Slow)

Linux (x86_64) -> libjs8.so
  Нужны g++ с C++20 (gcc 11 или новее) и заголовки boost и Eigen:
    apt install g++ libboost-dev libeigen3-dev        (Ubuntu / Debian)
    ./build_linux.sh
  или с распакованными заголовками: BOOST_INC=/путь/boost-1.86.0 EIGEN_INC=/путь/eigen ./build_linux.sh
  FFTW не нужна: fft/fftwf_pocketfft.cpp реализует вызовы FFTW декодера через pocketfft
  (fft/pocketfft_hdronly.h, BSD-3). JS8_SYSTEM_FFTW=1 ./build_linux.sh - взять системную
  libfftw3f.a (apt install libfftw3-dev).
  В конце: "== OK: libjs8.so ... needs glibc X or newer" и тест (как в Windows).
  libjs8.so экспортирует только js8_*; рантайм C++ внутри; glibc_compat.c + -Wl,--wrap
  держат её на glibc 2.35 (Ubuntu 22.04, Debian 12) при сборке на более новой системе.
  Тест WAV: ./test_js8 file.wav 0 (test_js8 находит libjs8.so рядом с собой, rpath $ORIGIN).
  Результаты (2026-11-15, gcc 13, boost 1.86, Eigen 3.4.0): как у DLL для Windows - Normal и
  Slow: 3 из 3 кадров при 0, -12, -18 дБ; Fast и Turbo: 3 из 3 при 0 и -12 дБ.
