#!/usr/bin/env bash
# Build libjs8.so (the JS8 decoder of JS8Call) and test_js8 on Linux x86_64.
# Needs g++ with C++20 (gcc 11 or newer), the boost and Eigen headers:
#   Ubuntu / Debian: apt install g++ libboost-dev libeigen3-dev
# or point to unpacked headers: BOOST_INC=/path/boost-1.86.0 EIGEN_INC=/path/eigen ./build_linux.sh
# FFT: pocketfft (fft/, header only, BSD-3) instead of FFTW, by default;
#   JS8_SYSTEM_FFTW=1 ./build_linux.sh links the system libfftw3f.a (apt install libfftw3-dev).
# Output in this folder: libjs8.so (only js8_* exported, the C++ runtime inside), test_js8.
# The log also goes into build_linux.log - send it if something fails.

cd "$(dirname "$0")" || exit 1
exec > >(tee build_linux.log) 2>&1

B=build_linux
CXX=${CXX:-g++}
CC=${CC:-gcc}
fail() { echo; echo "*** FAILED: $1"; echo "*** send build_linux.log"; exit 1; }

echo "== $(date)"
command -v $CXX >/dev/null || fail "no g++: apt install g++"
echo "== $($CXX --version | head -1)"

INC=""
if [ -n "$BOOST_INC" ]; then INC="$INC -I$BOOST_INC"; fi
if [ -n "$EIGEN_INC" ]; then INC="$INC -I$EIGEN_INC"; else INC="$INC -I/usr/include/eigen3"; fi
echo '#include <boost/multi_index_container.hpp>
#include <boost/crc.hpp>
#include <Eigen/Dense>
int main(){}' > /tmp/js8_inc_$$.cpp
$CXX -std=gnu++20 $INC -fsyntax-only /tmp/js8_inc_$$.cpp 2>/dev/null || \
    { rm -f /tmp/js8_inc_$$.cpp; fail "no boost / Eigen headers: apt install libboost-dev libeigen3-dev (or BOOST_INC= EIGEN_INC=)"; }
rm -f /tmp/js8_inc_$$.cpp

rm -rf "$B"
mkdir -p "$B"
CXXFLAGS="-std=gnu++20 -O2 -fPIC -DJS8_BUILD -DNDEBUG -I. $INC -w"

if [ "$JS8_SYSTEM_FFTW" = "1" ]; then
    echo "== FFT: the system FFTW (static)"
    FFTLIB="-Wl,-Bstatic -lfftw3f -Wl,-Bdynamic"
    FFTOBJ=""
else
    echo "== FFT: pocketfft"
    CXXFLAGS="$CXXFLAGS -Ifft"
    echo "CXX fft/fftwf_pocketfft.cpp"
    $CXX -std=gnu++17 -O2 -fPIC -Ifft -c fft/fftwf_pocketfft.cpp -o $B/fftwf_pocketfft.o || fail "fftwf_pocketfft.cpp"
    FFTLIB=""
    FFTOBJ="$B/fftwf_pocketfft.o"
fi

echo "CXX JS8core.cpp"
$CXX $CXXFLAGS -c JS8core.cpp -o $B/JS8core.o || fail "JS8core.cpp"

WRAP=""
if [ "$(uname -m)" = "x86_64" ]; then
    echo "CC  glibc_compat.c"
    $CC -O2 -fPIC -c glibc_compat.c -o $B/glibc_compat.o || fail "glibc_compat.c"
    FFTOBJ="$FFTOBJ $B/glibc_compat.o"
    WRAP="-Wl,--wrap=fmod -Wl,--wrap=fmodf -Wl,--wrap=__isoc23_strtoul -Wl,--wrap=arc4random"
fi

echo "LD  libjs8.so"
echo '{ global: js8_*; local: *; };' > $B/libjs8.map
$CXX -shared -o libjs8.so -Wl,-soname,libjs8.so -Wl,--version-script=$B/libjs8.map \
    $B/JS8core.o $FFTOBJ $FFTLIB $WRAP -Wl,--exclude-libs,ALL \
    -static-libstdc++ -static-libgcc -lm -lpthread || fail "libjs8.so"
strip --strip-unneeded libjs8.so

echo "CXX test_js8"
$CXX -std=gnu++17 -O2 -o test_js8 test/test_js8.cpp -L. -ljs8 -Wl,-rpath,'$ORIGIN' || fail "test_js8"

echo
echo "== OK: libjs8.so $(stat -c %s libjs8.so) bytes," \
     "needs glibc $(objdump -T libjs8.so | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1 | cut -d_ -f2) or newer"
echo "== test:"
./test_js8
