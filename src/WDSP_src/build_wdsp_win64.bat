@echo off
rem ---------------------------------------------------------------------------------------------
rem  WDSP 2.10 (Warren Pratt, NR0V; from deskHPSDR) + esdr_glue.c for MicronSDR, 64 bit.
rem  Builds ..\win64\libwdsp.dll (any x64 processor) and ..\win64\libwdsp_avx2.dll (AVX2 + FMA,
rem  the neural NR about twice faster; the program takes it when the processor can).
rem  Needs ..\win64\libfftw3-3.dll (FFTW 3.3, double precision) and MinGW 64 of Qt.
rem  Changes against WDSP 2.10: rnnr.c / sbnr.c are stubs (no RNNoise / libspecbleach: NR3 / NR4
rem  off), nnr.c has helpers at the end (esdr_nnr_set_floor / esdr_nnr_set_run / v385:
rem  esdr_nnr_set_tuning), esdr_glue.c is new. GPL v2 or later.
rem ---------------------------------------------------------------------------------------------
setlocal
if "%MINGW%"=="" set MINGW=C:\Qt\Tools\mingw810_64\bin
set PATH=%MINGW%;%PATH%
cd /d "%~dp0"
if not exist ..\win64\libfftw3-3.dll (
  echo ..\win64\libfftw3-3.dll is missing
  exit /b 1
)
call :build gen "-O2" "-O3" libwdsp.dll || exit /b 1
call :build avx2 "-O2 -mavx2 -mfma" "-O3 -mavx2 -mfma -ffast-math" libwdsp_avx2.dll || exit /b 1
echo OK: ..\win64\libwdsp.dll, ..\win64\libwdsp_avx2.dll
exit /b 0

:build
set TAG=%~1
set BASE=%~2
set FAST=%~3
if not exist obj_%TAG% mkdir obj_%TAG%
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c RXA.c -o obj_%TAG%\RXA.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c TXA.c -o obj_%TAG%\TXA.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c amd.c -o obj_%TAG%\amd.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c ammod.c -o obj_%TAG%\ammod.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c amsq.c -o obj_%TAG%\amsq.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c analyzer.c -o obj_%TAG%\analyzer.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c anf.c -o obj_%TAG%\anf.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c anr.c -o obj_%TAG%\anr.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c apfshadow.c -o obj_%TAG%\apfshadow.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c bandpass.c -o obj_%TAG%\bandpass.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c calcc.c -o obj_%TAG%\calcc.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c calculus.c -o obj_%TAG%\calculus.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c cblock.c -o obj_%TAG%\cblock.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c cfcomp.c -o obj_%TAG%\cfcomp.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c cfir.c -o obj_%TAG%\cfir.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c channel.c -o obj_%TAG%\channel.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c cmath.c -o obj_%TAG%\cmath.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c compress.c -o obj_%TAG%\compress.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c delay.c -o obj_%TAG%\delay.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c dexp.c -o obj_%TAG%\dexp.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c div.c -o obj_%TAG%\div.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c doublepole.c -o obj_%TAG%\doublepole.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c eer.c -o obj_%TAG%\eer.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c emnr.c -o obj_%TAG%\emnr.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c emph.c -o obj_%TAG%\emph.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c eq.c -o obj_%TAG%\eq.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c extrapolate.c -o obj_%TAG%\extrapolate.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c fcurve.c -o obj_%TAG%\fcurve.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c fir.c -o obj_%TAG%\fir.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c firmin.c -o obj_%TAG%\firmin.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c fmd.c -o obj_%TAG%\fmd.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c fmmod.c -o obj_%TAG%\fmmod.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c fmsq.c -o obj_%TAG%\fmsq.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c gain.c -o obj_%TAG%\gain.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c gaussian.c -o obj_%TAG%\gaussian.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c gen.c -o obj_%TAG%\gen.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c icfir.c -o obj_%TAG%\icfir.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c iir.c -o obj_%TAG%\iir.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c impulse_cache.c -o obj_%TAG%\impulse_cache.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c iobuffs.c -o obj_%TAG%\iobuffs.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c iqc.c -o obj_%TAG%\iqc.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c lmath.c -o obj_%TAG%\lmath.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c main.c -o obj_%TAG%\main.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c matchedCW.c -o obj_%TAG%\matchedCW.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c meter.c -o obj_%TAG%\meter.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c meterlog10.c -o obj_%TAG%\meterlog10.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nbp.c -o obj_%TAG%\nbp.o || exit /b 1
gcc %FAST% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nnet.c -o obj_%TAG%\nnet.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nnio.c -o obj_%TAG%\nnio.o || exit /b 1
gcc %FAST% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nnr.c -o obj_%TAG%\nnr.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nnr_model_0.c -o obj_%TAG%\nnr_model_0.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nnr_model_1.c -o obj_%TAG%\nnr_model_1.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c rnnr.c -o obj_%TAG%\rnnr.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c sbnr.c -o obj_%TAG%\sbnr.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nob.c -o obj_%TAG%\nob.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nobII.c -o obj_%TAG%\nobII.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nurbs.c -o obj_%TAG%\nurbs.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nurbs_fit.c -o obj_%TAG%\nurbs_fit.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c nurbs_spline.c -o obj_%TAG%\nurbs_spline.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c osctrl.c -o obj_%TAG%\osctrl.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c patchpanel.c -o obj_%TAG%\patchpanel.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c phrot.c -o obj_%TAG%\phrot.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c resample.c -o obj_%TAG%\resample.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c reshb.c -o obj_%TAG%\reshb.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c rmatch.c -o obj_%TAG%\rmatch.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c sender.c -o obj_%TAG%\sender.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c shift.c -o obj_%TAG%\shift.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c siphon.c -o obj_%TAG%\siphon.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c slew.c -o obj_%TAG%\slew.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c snb.c -o obj_%TAG%\snb.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c ssql.c -o obj_%TAG%\ssql.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c syncbuffs.c -o obj_%TAG%\syncbuffs.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c utilities.c -o obj_%TAG%\utilities.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c varsamp.c -o obj_%TAG%\varsamp.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c version.c -o obj_%TAG%\version.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c wbfm.c -o obj_%TAG%\wbfm.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c wcpAGC.c -o obj_%TAG%\wcpAGC.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c wisdom.c -o obj_%TAG%\wisdom.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c zetaHat.c -o obj_%TAG%\zetaHat.o || exit /b 1
gcc %BASE% -Wno-parentheses -Wno-implicit-function-declaration -I. -Istubinc -c esdr_glue.c -o obj_%TAG%\esdr_glue.o || exit /b 1
gcc -shared -o ..\win64\%~4 obj_%TAG%\*.o ..\win64\libfftw3-3.dll -lavrt -static-libgcc -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic || exit /b 1
exit /b 0
