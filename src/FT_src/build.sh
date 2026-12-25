#!/usr/bin/env bash
# Build libftx.dll (the FT8 / FT4 / WSPR decoders of WSJT-X) and the test programs.
# Run it in the "MSYS2 MINGW64" shell (not UCRT64, not MSYS): see README.txt.
# The output also goes into build.log - send it if something fails.

cd "$(dirname "$0")" || exit 1
exec > >(tee build.log) 2>&1

B=build
FC=gfortran
CC=gcc
FFLAGS="-O2 -fopenmp -funroll-all-loops -fno-f2c -fno-second-underscore -fallow-argument-mismatch -Wno-conversion -Wno-c-binding-type -w"
INC="-I. -Ilib -Ilib/ft8 -Ilib/ft4 -Ilib/77bit -Ilib/ft8var -J$B/mod -I$B/mod"

fail() { echo; echo "*** FAILED: $1"; echo "*** send build.log"; exit 1; }

echo "== $(date)"
echo "== $(uname -a)"
echo "== MSYSTEM=$MSYSTEM"
[ "$MSYSTEM" = "MINGW64" ] || echo "!! not the MINGW64 shell: start 'MSYS2 MINGW64' from the Start menu"
command -v $FC >/dev/null || fail "no gfortran: pacman -S mingw-w64-x86_64-gcc-fortran"
echo "== $($FC --version | head -1)"
[ -f /mingw64/include/fftw3.h ] || fail "no FFTW: pacman -S mingw-w64-x86_64-fftw"

# FT2 is gone (1.10: WSPR instead): its sources, records and programs removed once
for f in lib/ft2l_decode.f90 lib/ft2l lib/ft2 samples/ft2_capture.wav samples/ft2_capture2.wav ft2lsim.exe; do
    [ -e "$f" ] && { echo "== removed (FT2): $f"; rm -rf "$f"; }
done
rmdir samples 2>/dev/null

rm -rf "$B"
mkdir -p "$B/obj" "$B/mod" "$B/sim"

# the Fortran sources: the modules first, in the order of their use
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
for f in crc fftw_shim shmem_stub gran sgran wspr_api; do
    echo "CC  c/$f.c"
    $CC -O2 -c "c/$f.c" -o "$B/obj/c_$f.o" || fail "c/$f.c"
done
# WSPR: wsprd of WSJT-X as a function (wsprd_main, called by c/wspr_api.c)
for f in wsprd wsprd_utils wsprsim_utils fano jelinek nhash tab; do
    echo "CC  lib/wsprd/$f.c"
    D=""; [ $f = wsprd ] && D="-Dmain=wsprd_main"
    $CC -O2 -w $D -Ilib/wsprd -c "lib/wsprd/$f.c" -o "$B/obj/wsprd_$f.o" || fail "lib/wsprd/$f.c"
done
echo "== $n Fortran files compiled"

# the DLL: everything static inside (gfortran runtime, FFTW, 1.30: the OpenMP runtime libgomp of the
# multithreaded FT8 decoder), only the functions of libftx.def exported
echo "LD  libftx.dll"
$FC -shared -o libftx.dll $B/obj/*.o libftx.def -Wl,--out-implib,$B/libftx.dll.a \
    -fopenmp -static -lfftw3f || fail "libftx.dll"
strip libftx.dll

# the test program (uses the DLL)
echo "CC  test_ftx.exe"
# 1.30: 64 MB of stack (the decoders built with OpenMP keep their arrays on the stack; set
# OMP_STACKSIZE=16M too before "test_ftx mtd": the stack of the OpenMP threads)
$CC -O2 -o test_ftx.exe test/test_ftx.c $B/libftx.dll.a -Wl,--stack,67108864 || fail "test_ftx.exe"
echo "CC  wsprgen.exe"
$CC -O2 -w -Ilib/wsprd -o wsprgen.exe test/wsprgen.c $B/obj/wsprd_wsprsim_utils.o $B/obj/wsprd_wsprd_utils.o \
    $B/obj/wsprd_nhash.o $B/obj/wsprd_fano.o $B/obj/wsprd_tab.o -static || fail "wsprgen.exe"

# the signal generators of WSJT-X (WAV files with test messages)
echo "FC  simulators"
$FC $FFLAGS $INC -c lib/wavhdr.f90 -o $B/sim/wavhdr.o || fail "wavhdr.f90"
$FC $FFLAGS $INC -c lib/ft8/watterson.f90 -o $B/sim/watterson.o || fail "watterson.f90"
LIBOBJ=$(ls $B/obj/*.o | grep -v "ftx_api.o\|ftx_mtd.o\|wsprd_\|wspr_api")
for s in ft8/ft8sim ft4/ft4sim; do
    e=$(basename $s)
    $FC $FFLAGS $INC -c lib/$s.f90 -o $B/sim/$e.o || fail "$s.f90"
    $FC -o $e.exe $B/sim/$e.o $B/sim/wavhdr.o $B/sim/watterson.o $LIBOBJ -fopenmp -static -lfftw3f -Wl,--stack,67108864 || fail "$e.exe"
done

echo
echo "== OK: libftx.dll $(stat -c %s libftx.dll) bytes"
ls -l libftx.dll ALLCALL7.TXT test_ftx.exe wsprgen.exe ft8sim.exe ft4sim.exe
