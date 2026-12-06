FT_src - libftx.dll: декодеры FT8 / FT4 / WSPR для MicronSDR (Micron-TRX)
English: README.txt
=========================================================================

Что это
  Декодеры WSJT-X (K1JT и команда WSJT-X, GPL-3) в отдельной DLL с простым C-интерфейсом
  (ftx_api.h), как libfdv.dll для FreeDV:
    lib/ft8_decode.f90, lib/ft4_decode.f90 и всё, что им нужно;
    lib/wsprd/   - WSPR: wsprd из WSJT-X (K1JT, K9AN) как функция (wsprd_main), изменения
                   помечены "Micron" (массив спектра не на стеке, утечки, выдача декодов);
    ftx_api.f90  - интерфейс DLL (ftx_decode, ftx_version);
    c/           - CRC, переходник FFTW, заглушки вместо Qt shared memory, генератор шума,
                   wspr_api.c - интерфейс WSPR (wspr_decode);
    test/        - test_ftx.c: декодирование WAV-файла; wsprgen.c: тестовый сигнал WSPR.
  Генераторы тестовых сигналов WSJT-X (ft8sim, ft4sim) собираются тоже.
  Версия 1.10: FT2 удалён (build.sh при первом запуске удаляет его старые файлы), вместо него WSPR.
  Версия 1.20: передатчик - ftx_encode (FT8 / FT4: сообщение -> тоны, genft8 / genft4 WSJT-X) и
  wspr_encode (WSPR: 162 символа); сигнал из тонов делает MicronSDR (FtTx.cpp).

Сборка (Windows, один раз)
  1. MSYS2: https://www.msys2.org -> msys2-x86_64-....exe, установить в C:\msys64.
  2. Пуск -> "MSYS2 MINGW64" (именно MINGW64).
  3. pacman -Syu        (окно может закрыться - открыть MINGW64 снова и: pacman -Su)
  4. pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-gcc-fortran mingw-w64-x86_64-fftw
  5. cd /c/Users/user/Desktop/ExpertSDR_64/FT_src
     ./build.sh
     Конец: "== OK: libftx.dll ...". Ошибка: "*** FAILED" - прислать build.log.

Проверка
  ./ft8sim.exe "CQ N7DDC CN87" 1500 0.0 0.1 1.0 1 -15  (создаёт 000000_000001.wav)
  ./test_ftx.exe ft8 000000_000001.wav
  ./ft4sim.exe "CQ N7DDC CN87" 1500 0.0 0.1 1.0 1 -12  -> ./test_ftx.exe ft4 000000_000001.wav
  ./wsprgen.exe "N7DDC CN87 37" -26 1500                (создаёт wspr_test.wav, 2 мин)
  ./test_ftx.exe wspr wspr_test.wav 14.0956 3           (частота, МГц; глубина 1..3)

Готовую libftx.dll положить в win64\ рядом с libfdv.dll.

Версия 1.21: ftx_decode с nzhsym = 0 - весь период за один вызов (FT8: декодер запускается
  на 47 и затем на 50 полусимволах, как в WSJT-X; один вызов на 50 при глубине 2..3 декодировал
  старый буфер). MicronSDR сам передаёт 47 / 50, его это не касается; libftx.dll пересобрать
  (build.sh) нужно только ради номера версии 121.

Сборка (Linux, x86_64)  -> libftx.so
  Нужны gcc, g++, gfortran (любые свежие, например Ubuntu: apt install gcc g++ gfortran).
  FFTW не нужна: c/fftwf_pocketfft.cpp реализует немногие вызовы FFTW из WSJT-X через
  pocketfft (c/pocketfft, только заголовок, BSD-3).
    cd FT_src
    ./build_linux.sh
  В конце: "== OK: libftx.so ... needs glibc X or newer". Результат в этой папке:
    libftx.so        - экспортирует только ftx_version, ftx_decode, wspr_decode, ftx_encode,
                       wspr_encode; libgfortran / libquadmath / libstdc++ / libgcc вшиты
                       статически, на целевой машине нужна только glibc
    test_ftx, ft8sim, ft4sim, wsprgen - те же тесты, что и в Windows (test_ftx находит
                       libftx.so рядом с собой, rpath $ORIGIN)
  FTX_SYSTEM_FFTW=1 ./build_linux.sh - взять системную libfftw3f.a (apt install libfftw3-dev)
  вместо pocketfft.
  glibc: c/glibc_compat.c + -Wl,--wrap=fmod держат библиотеку на glibc 2.35 (Ubuntu 22.04,
  Debian 12), даже если собирать на более новой системе. Для более старой - собирать на ней.
  Проверка: как в Windows, без ".exe" (./ft8sim ...; ./test_ftx ft8 000000_000001.wav).
  Результаты (2026-11-15, gcc 14.2): FT8 -19 дБ декодируется на любой глубине, -22 дБ на
  глубине 3 (самое долгое окно 0.93 с); FT4 -14 дБ; WSPR "N7DDC CN87 37" на -26 дБ.

Лицензия: GPL-3 (COPYING), авторы WSJT-X - AUTHORS.
