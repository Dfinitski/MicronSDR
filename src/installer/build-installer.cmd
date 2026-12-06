@echo off
rem MicronSDR -- builds the Windows installer.
rem   build-installer.cmd [DEPLOY_DIR]
rem DEPLOY_DIR: the folder the program runs from (default: the release folder
rem of the Qt Creator build). The build number is read from ..\Version.h
rem (MICRON_BUILD "v404" -> 404). The installer is put into
rem ..\release_v<build>\MicronSDR-v<build>-win64-setup.exe.
rem Needs Inno Setup 7 (or 6), https://jrsoftware.org/isinfo.php.
rem Optional: set VC_RUNTIME_DIR=<folder with vcruntime140*.dll, msvcp140*.dll>
rem first, to put the VC++ runtime next to the program.
setlocal
set "HERE=%~dp0"
set "DEPLOY=%~1"
if "%DEPLOY%"=="" set "DEPLOY=%HERE%..\build\Desktop_Qt_6_12_0_MinGW_64_bit_Release\release"
set "BUILD="
for /f "tokens=3" %%v in ('findstr /c:"#define MICRON_BUILD" "%HERE%..\Version.h"') do set "BUILD=%%~v"
set "BUILD=%BUILD:v=%"
if "%BUILD%"=="" (
  echo MICRON_BUILD not found in "%HERE%..\Version.h"
  exit /b 1
)
set "ISCC="
for %%d in ("%ProgramFiles%\Inno Setup 7" "%ProgramFiles(x86)%\Inno Setup 7" "%LOCALAPPDATA%\Programs\Inno Setup 7" "%ProgramFiles(x86)%\Inno Setup 6" "%ProgramFiles%\Inno Setup 6" "%LOCALAPPDATA%\Programs\Inno Setup 6") do (
  if not defined ISCC if exist "%%~d\ISCC.exe" set "ISCC=%%~d\ISCC.exe"
)
if not defined ISCC (
  echo Inno Setup 7 or 6 not found. Install it from https://jrsoftware.org/isinfo.php
  exit /b 1
)
if not exist "%DEPLOY%\MicronSDR.exe" (
  echo MicronSDR.exe not found in "%DEPLOY%"
  exit /b 1
)
set "OUT=%HERE%..\release_v%BUILD%"
if not exist "%OUT%" mkdir "%OUT%"
set "VCARG="
if defined VC_RUNTIME_DIR set "VCARG=/DVC_RUNTIME_DIR=%VC_RUNTIME_DIR%"
echo Build %BUILD%, files from "%DEPLOY%"
"%ISCC%" /DAPP_VERSION=%BUILD% "/DDEPLOY_DIR=%DEPLOY%" %VCARG% "/O%OUT%" "%HERE%MicronSDR.iss"
if errorlevel 1 exit /b 1
echo The installer: "%OUT%\MicronSDR-v%BUILD%-win64-setup.exe"
endlocal
