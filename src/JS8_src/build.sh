#!/usr/bin/env bash
# Build libjs8.dll (the JS8 decoder of JS8Call) and its test program.
# Run it in the "MSYS2 MINGW64" shell, as build.sh of FT_src: see README.txt.
# The output also goes into build.log - send it if something fails.

cd "$(dirname "$0")" || exit 1
exec > >(tee build.log) 2>&1

B=build
CXX=g++
CXXFLAGS="-std=gnu++20 -O2 -D_USE_MATH_DEFINES -DJS8_BUILD -DNDEBUG -I. -I/mingw64/include/eigen3 -w"

fail() { echo; echo "*** FAILED: $1"; echo "*** send build.log"; exit 1; }

echo "== $(date)"
echo "== MSYSTEM=$MSYSTEM"
[ "$MSYSTEM" = "MINGW64" ] || echo "!! not the MINGW64 shell: start 'MSYS2 MINGW64' from the Start menu"
command -v $CXX >/dev/null || fail "no g++: pacman -S mingw-w64-x86_64-gcc"
echo "== $($CXX --version | head -1)"
[ -f /mingw64/include/fftw3.h ] || fail "no FFTW: pacman -S mingw-w64-x86_64-fftw"
[ -f /mingw64/include/boost/multi_index_container.hpp ] || fail "no boost: pacman -S mingw-w64-x86_64-boost"
[ -f /mingw64/include/eigen3/Eigen/Dense ] || fail "no Eigen: pacman -S mingw-w64-x86_64-eigen3"

rm -rf "$B"
mkdir -p "$B"

echo "CXX JS8core.cpp"
$CXX $CXXFLAGS -c JS8core.cpp -o $B/JS8core.o || fail "JS8core.cpp"

# the DLL: everything static inside (C++ runtime, FFTW), only js8_* exported
echo "LD  libjs8.dll"
$CXX -shared -o libjs8.dll $B/JS8core.o -Wl,--out-implib,$B/libjs8.dll.a \
    -static -lfftw3f || fail "libjs8.dll"
strip libjs8.dll

echo "CXX test_js8.exe"
$CXX -std=gnu++17 -O2 -D_USE_MATH_DEFINES -o test_js8.exe test/test_js8.cpp $B/libjs8.dll.a || fail "test_js8.exe"

echo
echo "== OK: libjs8.dll $(stat -c %s libjs8.dll) bytes"
echo "== test:"
./test_js8.exe
