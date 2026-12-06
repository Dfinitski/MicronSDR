FreeDV для MicronSDR (режим FDV): libfdv.dll (+ libcodec2.dll) в win64/, использует FdvUnit.cpp.
English: README.txt

  fdv_api.h        C API: звук 48 кГц на входе / выходе, работа в собственном потоке библиотеки
  fdv_engine.cpp   RX: звук USB -> 8 кГц -> RADE (признаки -> FARGAN 16 кГц) или codec2 (8 кГц)
                   TX: микрофон -> 16 кГц признаки LPCNet -> RADE, или 8 кГц -> codec2 -> модем
                   конец передачи RADE (EOO) с позывным (rade_text, LDPC как в FreeDV-GUI)
                   1600 / 700D / 700E: текстовый канал - передаётся позывной как в FreeDV-GUI
                   (его надёжный текст) или сообщение до 60 символов (обычный varicode);
                   принимается и то и другое (fdv_c2hook.c берёт биты канала: внутренности codec2)
  build_win.sh     как собираются DLL (llvm-mingw), с версиями исходников
  build_linux.sh   сборка для Linux (ниже)
  test_fdv.cpp     офлайн-тест (Linux): запись RADE из эфира, петля TX->RX в каждом режиме

Результаты (Linux, 2026-10-13): FDV_offair.wav из rade_c - синхронизация через 0.5 с, 91 % в
синхронизации, SNR 28 дБ, позывные VK5KVA / VK3TPM декодированы; петля RADE / 1600 / 700D / 700E:
речь декодируется, позывной N7DDC принят в каждом режиме. CPU около 5 % одного ядра (приём RADE).

1.10 (2026-10-16): fdv_set_text / fdv_read_text - петля (Linux): позывной RADE 'N7DDC/QR' принят;
1600 / 700D / 700E: сообщение из 60 символов принято целиком за 22 с (~3 символа/с).
fdv_set_text_mode: петля - режим позывного: 'N7DDC' принят в 1600 / 700D / 700E без лишних
символов; режим текста: сообщение, без позывного.

Linux (x86_64) -> libfdv.so + libcodec2.so.1.2
  build_linux.sh [папка зависимостей, по умолчанию ./deps]: скачивает те же зафиксированные
  исходники, что и build_win.sh (codec2, rade_c, opus + данные его моделей и патчи rade_c),
  собирает opus (DRED / OSCE), codec2, затем libfdv.so и test_fdv. Нужны git, cmake, make,
  gcc / g++, wget (или положить opus_data-<hash>.tar.gz в папку зависимостей; 183 МБ).
    ./build_linux.sh ~/fdv_deps
  В конце: "== OK: libfdv.so ... needs glibc X or newer".
  libfdv.so экспортирует только функции fdv_* (version script); opus, rade_c и рантайм C++
  внутри, libcodec2.so.1.2 (LGPL) отдельно и ищется рядом с libfdv.so (rpath $ORIGIN) -
  копировать libcodec2.so* вместе с ней. fdv_glibc_compat.c + --wrap держат её на glibc 2.35
  (Ubuntu 22.04, Debian 12) при сборке на более новой системе.
  Тест: ./test_fdv offair ~/fdv_deps/rade_c ; ./test_fdv loop ~/fdv_deps/rade_c
  Результаты (2026-11-15): RADE из эфира - синхронизация через 0.55 с, 91 %, SNR 28 дБ,
  VK5KVA / VK3TPM; петля RADE / 1600 / 700D / 700E - речь декодируется, позывной RADE N7DDC.

Лицензия: обёртка BSD-2; codec2 LGPL-2.1 (отдельная libcodec2), rade_c BSD-2, Opus BSD-3,
rade_text / LDPC из freedv-backend BSD-2.
