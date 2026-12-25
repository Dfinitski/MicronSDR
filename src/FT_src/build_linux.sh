#!/usr/bin/env bash
# Build libftx.so (the FT8 / FT4 / WSPR decoders and encoders of WSJT-X) on Linux, and the test
# programs. Needs gcc, g++, gfortran (Debian / Ubuntu: apt install build-essential gfortran).
#   ./build_linux.sh                    FFT: pocketfft inside (c/fftwf_pocketfft.cpp), no FFTW needed
#   FTX_SYSTEM_FFTW=1 ./build_linux.sh  FFT: the FFTW of the system (apt install libfftw3-dev),
#                                       linked statically into libftx.so as the Windows DLL does
#   FC=/path/gfortran CC=... CXX=...    other compilers
# The runtimes of gfortran / g++ (libgfortran, libquadmath, libstdc++, libgcc) are linked into
# libftx.so: it needs only libc / libm and (1.30, the multithreaded FT8 decoder) libgomp.so.1 of the
# system (the glibc it was built with or newer; libgomp cannot go into a shared library statically). Output: libftx.so, test_ftx, wsprgen, ft8sim, ft4sim. Log: build_linux.log.

cd "$(dirname "$0")" || exit 1
exec > >(tee build_linux.log) 2>&1

B=build_linux
FC=${FC:-gfortran}
CC=${CC:-gcc}
CXX=${CXX:-g++}
FFLAGS="-O2 -fPIC -fopenmp -funroll-all-loops -fno-f2c -fno-second-underscore -fallow-argument-mismatch -Wno-conversion -Wno-c-binding-type -w"
INC="-I. -Ilib -Ilib/ft8 -Ilib/ft4 -Ilib/77bit -Ilib/ft8var -J$B/mod -I$B/mod"

fail() { echo; echo "*** FAILED: $1"; echo "*** send build_linux.log"; exit 1; }

echo "== $(date)"
echo "== $(uname -a)"
command -v $FC >/dev/null || fail "no gfortran ($FC): apt install gfortran"
echo "== $($FC --version | head -1)"
if [ -n "$FTX_SYSTEM_FFTW" ]; then
    echo "== FFT: the FFTW of the system"
    FFTINC=""
    [ -f /usr/include/fftw3.h ] || fail "no FFTW: apt install libfftw3-dev"
else
    echo "== FFT: pocketfft (c/fftwf_pocketfft.cpp)"
    FFTINC="-Ic/fftw"
fi

rm -rf "$B"
mkdir -p "$B/obj" "$B/mod" "$B/sim" "$B/fft"

# the Fortran sources: the modules first, in the order of their use (as build.sh)
SRC="\
    fftw3mod.f90 \
    packjt.f90 \
    77bit/packjt77.f90 \
    crc.f90 \
    timer_module.f90 \
    ft4_decode.f90 \
    ft8/ft8_a7.f90 \
    shmem.f90 \
    ft8_decode.f90 \
    bpdecode144.f90 \
    chkcall.f90 \
    db.f90 \
    deg2grid.f90 \
    determ.f90 \
    fmtmsg.f90 \
    four2a.f90 \
    gfsk_pulse.f90 \
    ft4/ft4_baseline.f90 \
    ft4/ft4_downsample.f90 \
    ft4/gen_ft4wave.f90 \
    ft4/genft4.f90 \
    ft4/get_ft4_bitmetrics.f90 \
    ft4/getcandidates4.f90 \
    ft4/subtractft4.f90 \
    ft4/sync4d.f90 \
    ft8/baseline.f90 \
    ft8/decode174_91.f90 \
    ft8/encode174_91.f90 \
    ft8/encode174_91_nocrc.f90 \
    ft8/ft8_a8d.f90 \
    ft8/ft8_downsample.f90 \
    ft8/ft8apset.f90 \
    ft8/ft8b.f90 \
    ft8/gen_ft8wave.f90 \
    ft8/genft8.f90 \
    ft8/get_crc14.f90 \
    ft8/get_spectrum_baseline.f90 \
    ft8/osd174_91.f90 \
    ft8/subtractft8.f90 \
    ft8/sync8.f90 \
    ft8/sync8d.f90 \
    ft8/twkfreq1.f90 \
    grid2deg.f90 \
    indexx.f90 \
    nuttal_window.f90 \
    pctile.f90 \
    peakup.f90 \
    polyfit.f90 \
    shell.f90 \
    smo121.f90 \
    stdcall.f90 \
    wsprd/osdwspr.f90 \
    prog_args.f90 \
    ft8var/ft8_mod1.f90 \
    ft8var/agccft8.f90 \
    ft8var/bpdecode174_91var.f90 \
    ft8var/chkfalse8var.f90 \
    ft8var/chkflscallvar.f90 \
    ft8var/chkgridvar.f90 \
    ft8var/chklong8.f90 \
    ft8var/chkspecial8var.f90 \
    ft8var/jt65_mod9.f90 \
    ft8var/cwfilter.f90 \
    ft8var/jt65_mod2var.f90 \
    ft8var/datacor.f90 \
    ft8var/encode174_91var.f90 \
    ft8var/extract_callvar.f90 \
    ft8var/fillhashvar.f90 \
    ft8var/filtersfreevar.f90 \
    ft8var/four2avar.f90 \
    ft8var/ft4_mod1.f90 \
    ft8var/ft8_decodevar.f90 \
    ft8var/ft8_downsamplevar.f90 \
    ft8var/ft8apsetvar.f90 \
    ft8var/ft8bvar.f90 \
    ft8var/ft8mf1var.f90 \
    ft8var/ft8mfcqvar.f90 \
    ft8var/ft8sd1var.f90 \
    ft8var/ft8sdvar.f90 \
    ft8var/ft8svar.f90 \
    ft8var/gen_ft8wavevar.f90 \
    ft8var/packjt77sdvar.f90 \
    ft8var/genft8sdvar.f90 \
    ft8var/genft8var.f90 \
    ft8var/msgparservar.f90 \
    ft8var/osd174_91var.f90 \
    ft8var/partintft8.f90 \
    ft8var/searchcallsvar.f90 \
    ft8var/subtractft8var.f90 \
    ft8var/sync8dvar.f90 \
    ft8var/sync8var.f90 \
    ft8var/tone8.f90 \
    ft8var/tone8myc.f90 \
    ft8var/tonesdvar.f90 \
    ft8var/twkfreq1var.f90 \
    ft8/chkcrc14a.f90"

n=0
for f in $SRC; do
    o="$B/obj/$(echo "$f" | tr '/' '_' | sed 's/\.f90$/.o/')"
    echo "FC  lib/$f"
    $FC $FFLAGS $INC -c "lib/$f" -o "$o" || fail "lib/$f"
    n=$((n+1))
done
echo "FC  ftx_mtd.f90"
$FC $FFLAGS $INC -c ftx_mtd.f90 -o "$B/obj/ftx_mtd.o" || fail "ftx_mtd.f90"
echo "FC  ftx_api.f90"
$FC $FFLAGS $INC -c ftx_api.f90 -o "$B/obj/ftx_api.o" || fail "ftx_api.f90"
for f in crc fftw_shim shmem_stub gran sgran wspr_api glibc_compat; do
    echo "CC  c/$f.c"
    $CC -O2 -fPIC $FFTINC -c "c/$f.c" -o "$B/obj/c_$f.o" || fail "c/$f.c"
done
for f in wsprd wsprd_utils wsprsim_utils fano jelinek nhash tab; do
    echo "CC  lib/wsprd/$f.c"
    D=""; [ $f = wsprd ] && D="-Dmain=wsprd_main"
    $CC -O2 -fPIC -w $D $FFTINC -Ilib/wsprd -c "lib/wsprd/$f.c" -o "$B/obj/wsprd_$f.o" || fail "lib/wsprd/$f.c"
done
if [ -n "$FTX_SYSTEM_FFTW" ]; then
    FFTLIB="-Wl,-Bstatic -lfftw3f -Wl,-Bdynamic"
else
    echo "CXX c/fftwf_pocketfft.cpp"
    $CXX -O3 -fPIC -std=c++17 -fvisibility=hidden -c c/fftwf_pocketfft.cpp -o "$B/fft/fftwf_pocketfft.o" || fail "fftwf_pocketfft.cpp"
    FFTLIB="$B/fft/fftwf_pocketfft.o"
fi
echo "== $n Fortran files compiled"

# libquadmath (needed by libgfortran) inside too: -static-libquadmath (GCC 13 on), else the archive
if $FC -static-libquadmath -x f95 /dev/null -fsyntax-only 2>/dev/null; then
    QUADMATH="-static-libquadmath"
else
    QUADMATH="-Wl,-Bstatic -lquadmath -Wl,-Bdynamic"
fi
# x86_64: fmod of the base glibc version (c/glibc_compat.c), so that libftx.so loads on older glibc
WRAP=""; [ "$(uname -m)" = x86_64 ] && WRAP="-Wl,--wrap=fmod"
# the library: only the functions of ftx_api.h exported (libftx.map), the gfortran runtime inside
cat > $B/libftx.map <<'MAP'
{ global: ftx_version; ftx_decode; wspr_decode; ftx_encode; wspr_encode; ftx_decode_mtd; ftx_mtd_threads; ftx_set_data_dir; local: *; };
MAP
echo "LD  libftx.so"
$FC -shared -o libftx.so -Wl,-soname,libftx.so $B/obj/*.o $FFTLIB $WRAP -Wl,--version-script=$B/libftx.map \
    -static-libgfortran -static-libgcc $QUADMATH -Wl,-Bstatic -lstdc++ -Wl,-Bdynamic -lgomp -lm \
    || fail "libftx.so"
strip --strip-unneeded libftx.so

echo "CC  test_ftx"
$CC -O2 -o test_ftx test/test_ftx.c -L. -lftx -Wl,-rpath,'$ORIGIN' || fail "test_ftx"
echo "CC  wsprgen"
$CC -O2 -w -Ilib/wsprd -o wsprgen test/wsprgen.c $B/obj/wsprd_wsprsim_utils.o $B/obj/wsprd_wsprd_utils.o \
    $B/obj/wsprd_nhash.o $B/obj/wsprd_fano.o $B/obj/wsprd_tab.o -lm || fail "wsprgen"

echo "FC  simulators"
$FC $FFLAGS $INC -c lib/wavhdr.f90 -o $B/sim/wavhdr.o || fail "wavhdr.f90"
$FC $FFLAGS $INC -c lib/ft8/watterson.f90 -o $B/sim/watterson.o || fail "watterson.f90"
LIBOBJ=$(ls $B/obj/*.o | grep -v "ftx_api.o\|ftx_mtd.o\|wsprd_\|wspr_api")
for s in ft8/ft8sim ft4/ft4sim; do
    e=$(basename $s)
    $FC $FFLAGS $INC -c lib/$s.f90 -o $B/sim/$e.o || fail "$s.f90"
    $FC -fopenmp -o $e $B/sim/$e.o $B/sim/wavhdr.o $B/sim/watterson.o $LIBOBJ $FFTLIB -static-libgfortran -static-libgcc $QUADMATH -Wl,-Bstatic -lstdc++ -Wl,-Bdynamic || fail "$e"
done

echo
echo "== OK: libftx.so $(stat -c %s libftx.so) bytes, needs glibc $(objdump -T libftx.so | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1 | cut -d_ -f2) or newer"
ls -l libftx.so test_ftx wsprgen ft8sim ft4sim
