#!/bin/bash
# MicronSDR FreeDV library for Linux: libfdv.so + libcodec2.so (the same sources and versions as
# build_win.sh, built natively with gcc). Needs: gcc, g++, cmake, git, patch
# (Debian / Ubuntu: apt install build-essential cmake git patch).
#   ./build_linux.sh [deps dir]     default: ./deps - the sources are fetched there if missing
# The opus DNN model data (opus_data-4ed9445b....tar.gz, 183 MB) is needed once: put it into the
# deps dir (or it is downloaded from media.xiph.org).
# Output here: libfdv.so, libcodec2.so.1.2 (+ the link libcodec2.so), test_fdv. libfdv.so finds
# libcodec2 next to itself (rpath $ORIGIN). Log: build_linux.log.
set -e
W=$(cd "$(dirname "$0")" && pwd); D=${1:-$W/deps}
exec > >(tee $W/build_linux.log) 2>&1
CC=${CC:-gcc}; CXX=${CXX:-g++}
echo "== $(date)"; echo "== $(uname -a)"; echo "== $($CC --version | head -1)"
OPUS_DATA=opus_data-4ed9445b96698bad25d852e912b41495ddfa30c8dbc8a55f9cde5826ed793453.tar.gz

# 0. the sources at the versions of build_win.sh
mkdir -p $D
get() {     # dir url commit
    if [ ! -d $D/$1 ]; then git clone -q $2 $D/$1; fi
    (cd $D/$1 && git checkout -q $3)
}
get codec2 https://github.com/drowe67/codec2 310777b1c6f1af0bc7c72f5b32f80f6fd9136962
get rade_c https://github.com/freedv/rade_c c8a3dc156045cae2cd251e1a4be0c304c9ddf2f9
get opus https://github.com/xiph/opus 940d4e5af64351ca8ba8390df3f555484c567fbb
if [ ! -f $D/opus/dnn/fargan_data.c ]; then
    [ -f $D/$OPUS_DATA ] || wget -O $D/$OPUS_DATA https://media.xiph.org/opus/models/$OPUS_DATA
    (cd $D/opus && tar xzf $D/$OPUS_DATA)
fi

# 1. opus (static, PIC; FARGAN / LPCNet / DRED / OSCE) with the patches of rade_c
cd $D/opus
patch -N -s dnn/nnet.h < $D/rade_c/src/opus-nnet.h.diff || true
patch -N -s dnn/nnet.c < $D/rade_c/src/opus-nnet.c.diff || true
rm -rf build_lx && mkdir -p build_lx && cd build_lx
cmake .. -DCMAKE_BUILD_TYPE=Release -DOPUS_DRED=ON -DOPUS_OSCE=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF -DOPUS_BUILD_PROGRAMS=OFF -DOPUS_BUILD_TESTING=OFF -DCMAKE_C_COMPILER=$CC >/dev/null
make -j8 opus

# 2. codec2 -> libcodec2.so (LGPL: a library of its own)
mkdir -p $D/codec2/build_lx && cd $D/codec2/build_lx
cmake .. -DCMAKE_BUILD_TYPE=Release -DUNITTEST=OFF -DCMAKE_C_COMPILER=$CC >/dev/null
make -j8 codec2

# 3. libfdv.so: rade_c (the library sources) + opus + this wrapper; only fdv_* exported
mkdir -p $W/obj_lx && cd $W
R=$D/rade_c/src; O=$D/opus; C2=$D/codec2
INC="-I$R -I$O/dnn -I$O/celt -I$O/include -I$O -I$O/silk"
CFL="-O2 -fPIC -fvisibility=hidden -w -DIS_BUILDING_RADE_API=1"
for f in rade_api rade_enc rade_dec rade_enc_data rade_dec_data rade_dsp rade_ofdm rade_bpf rade_acq rade_tx rade_rx \
         rade_enc_v2 rade_dec_v2 rade_sync rade_enc_v2_data rade_dec_v2_data rade_sync_data rade_v2_ofdm rade_tx_v2 rade_rx_v2; do
    echo "CC  rade_c/$f.c"
    $CC $CFL $INC -c $R/$f.c -o obj_lx/$f.o
done
for f in fdv_engine rade_text ldpc_encode ldpc_decode; do
    echo "CXX $f.cpp"
    $CXX $CFL -std=c++17 -DFDV_BUILDING -I$W $INC -I$C2/src -I$C2/build_lx -I$C2/build_lx/src -c $W/$f.cpp -o obj_lx/$f.o
done
$CC $CFL -I$C2/src -I$C2/build_lx -I$C2/build_lx/src -c $W/fdv_c2hook.c -o obj_lx/fdv_c2hook.o
$CC $CFL -c $W/fdv_glibc_compat.c -o obj_lx/fdv_glibc_compat.o
cp -P $C2/build_lx/src/libcodec2.so* $W/
echo "LD  libfdv.so"
echo '{ global: fdv_*; local: *; };' > obj_lx/libfdv.map
$CXX -shared -o libfdv.so -Wl,-soname,libfdv.so -Wl,--version-script=obj_lx/libfdv.map obj_lx/*.o $O/build_lx/libopus.a -L$W -lcodec2 \
    -Wl,--exclude-libs,ALL -Wl,--wrap=__isoc23_strtoul -Wl,--wrap=arc4random -Wl,-rpath,'$ORIGIN' -static-libstdc++ -static-libgcc -lm -lpthread
strip --strip-unneeded libfdv.so

# 4. the offline test (needs the sources of rade_c: FDV_offair.wav, wav/peter.wav)
$CXX -O2 -std=c++17 -I$W -o test_fdv test_fdv.cpp -L$W -lfdv -Wl,-rpath,'$ORIGIN' -lpthread
echo
echo "== OK: libfdv.so $(stat -c %s libfdv.so) bytes, libcodec2.so.1.2 $(stat -c %s libcodec2.so.1.2) bytes," \
     "needs glibc $(objdump -T libfdv.so | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1 | cut -d_ -f2) or newer"
echo "   test: ./test_fdv offair $D/rade_c ; ./test_fdv loop $D/rade_c"
