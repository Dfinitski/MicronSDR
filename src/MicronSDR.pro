#-------------------------------------------------
#
# Project created by QtCreator 2015-02-22T18:11:09
#
#-------------------------------------------------

QT       += core gui network
# The panorama is drawn with QRhi (Direct3D 11 on Windows, rgl.h / WfRhi.h) - no OpenGL at all.
# QRhiWidget came with Qt 6.7: older Qt (and Qt 5) can no longer build the program (v287).
!versionAtLeast(QT_VERSION, 6.7.0): error("MicronSDR needs Qt 6.7 or newer (the panorama is drawn with QRhi); this is Qt $$QT_VERSION")

QT += concurrent widgets

TARGET = MicronSDR
# Qt 6 needs C++17
CONFIG += c++17
# ggmorse (CW decoder, MIT): its headers
INCLUDEPATH += $$PWD/ggmorse/include
TEMPLATE = app

include(Cat/QextSerialPort/qextserialport.pri)
# v416: QGeoView (LGPL-3.0), the map library of the FTX map (map/, FtxMapView), compiled in
include(QGeoView/qgeoview.pri)
INCLUDEPATH += $$PWD                 # (map/: Theme.h, Version.h)

TRANSLATIONS = MicronSDR_ru.ts

SOURCES += main.cpp\
        micronsdr.cpp \
        FreqScale/Didgit.cpp \
        Timer/Timer.cpp \
        Panarama.cpp \
        PanoramOpt.cpp \
        SmeterGUI/ColorWgt.cpp \
        SmeterGUI/SMeterOptions.cpp \
        SmeterGUI/SMeterSDR.cpp \
        PanFont.cpp \
        DspUnit.cpp \
        RemoteDialog.cpp \
        SdrPlugin/MicronTrx/RemoteLink.cpp \
        SdrPlugin/MicronTrx/miniz/miniz_lib.c \
        TxChain.cpp \
        PsUnit.cpp \
        PsWindow.cpp \
        WbScope.cpp \
        Theme.cpp \
        Frameless.cpp \
        DriverSetup.cpp \
        ConfigFile.cpp \
        FtWaterfall.cpp \
        FtPanelTx.cpp \
        FtPanelUdp.cpp \
        FtUdp.cpp \
        FtTx.cpp \
        FtNet.cpp \
        SpotNet.cpp \
        FdvUnit.cpp \
        TciServer.cpp \
        FtUnit.cpp \
        FtPanel.cpp \
        PskReporter.cpp \
        FtxMapView.cpp \
        PskHeardMe.cpp \
        map/MapView.cpp \
        map/MapMarkerItem.cpp \
        map/MapMarkerBatchItem.cpp \
        map/MapPathBatchItem.cpp \
        map/MapTerminatorItem.cpp \
        Js8Panel.cpp \
        Js8PanelTx.cpp \
        CtyDat.cpp \
        CwSender.cpp \
        CwPanel.cpp \
        CwDecCore.cpp \
        DftCwDecoder.cpp \
        DeepCwDecoder.cpp \
        CwDecoder.cpp \
        CwdPanel.cpp \
        DeepRttyDecoder.cpp \
        RttyDecoder.cpp \
        RtdPanel.cpp \
        FdvPanel.cpp \
        ggmorse/src/ggmorse.cpp \
        ggmorse/src/ggm_resampler.cpp \
        js8/varicode.cpp \
        js8/decodedtext.cpp \
        js8/jsc.cpp \
        js8/jsc_list.cpp \
        js8/jsc_map.cpp \
        QRxChain.cpp \
        DfnrFilter.cpp \
        NrSettingsWindow.cpp \
        Pan3D.cpp \
        Pan3DStack.cpp \
        HeapCheck.cpp \
        FwLoader.cpp \
        ThreadFunc.cpp \
        SdrPlugin/PortAudio/pa19.cpp \
        SdrPlugin/SdrPlugin.cpp \
        SdrPlugin/MicronTrx/MicronTrx.cpp \
        SliderValueLabel.cpp \
        StatusBar.cpp \
        scale/Scale.cpp \
        scale/ScaleNum.cpp \
        S-Meter/Number2.cpp \
        S-Meter/Number.cpp \
        S-Meter/Draw.cpp \
        S-Meter/S_Meter.cpp \
        Wav/fileList.cpp \
        Wav/wavSample.cpp \
        WavReader.cpp \
        Wav/VoiceRecorderWave.cpp \
        CalibrateSC/progresscalibrate.cpp \
        Logger/VLogger.cpp \
        ringBuf.cpp \
        About.cpp \
        AudioThread.cpp \
        WdgGraph.cpp \
        WdgAddStation.cpp \
        WdgMem.cpp \
        Vac.cpp \
        Resampler.cpp \
        RingResampler/RingResampler.cpp \
        RingResampler/RingBuffer.cpp \
        Cat/CatManager.cpp \
        Options.cpp

win32:SOURCES += Valcoder/HID/Ea1dev.cpp \
                 Valcoder/Panel.cpp

HEADERS  += micronsdr.h \
            FreqScale/Didgit.h \
            Timer/Timer.h \
            Defines.h \
            Panarama.h \
            PanaramDefines.h \
            PanoramOpt.h \
            SmeterGUI/ColorWgt.h \
            SmeterGUI/SMeterOptions.h \
            SmeterGUI/SMeterSDR.h \
            PanFont.h \
            DspUnit.h \
            DspTypes.h \
            TxChain.h \
            PsUnit.h \
            PsWindow.h \
            WbScope.h \
            Theme.h \
            Frameless.h \
            DriverSetup.h \
            ConfigFile.h \
            FtWaterfall.h \
            FtTx.h \
            FtNet.h \
            FtUdp.h \
            SpotNet.h \
            FdvUnit.h \
            TciServer.h \
            FtUnit.h \
            FtPanel.h \
            PskReporter.h \
            FtxMapStation.h \
            FtxMapView.h \
            PskHeardMe.h \
            map/MapView.h \
            map/MapMarkerItem.h \
            map/MapMarkerBatchItem.h \
            map/MapPathBatchItem.h \
            map/MapTerminatorItem.h \
            map/MapPathGeometry.h \
            map/MapHoverPathSelection.h \
            map/SolarTerminator.h \
            map/BasemapStyle.h \
            map/DarkBasemapLayer.h \
            Js8Panel.h \
            CtyDat.h \
            CwSender.h \
            CwPanel.h \
            CwDecCore.h \
            DftCwDecoder.h \
            DeepCwDecoder.h \
            onnxruntime/ort_include.h \
            CwDecoder.h \
            CwdPanel.h \
            DeepRttyDecoder.h \
            RttyDecoder.h \
            RtdPanel.h \
            FdvPanel.h \
            js8/varicode.h \
            js8/decodedtext.h \
            js8/jsc.h \
            QRxChain.h \
            DfnrFilter.h \
            NrSettings.h \
            NrSettingsWindow.h \
            Pan3D.h \
            Pan3DStack.h \
            HeapCheck.h \
            FwLoader.h \
            ThreadFunc.h \
            SdrPlugin/PortAudio/pa19.h \
            SdrPlugin/SdrPlugin.h \
            SdrPlugin/MicronTrx/MicronTrx.h \
            SdrPlugin/MicronTrx/RemoteLink.h \
            SdrPlugin/MicronTrx/miniz/miniz.h \
            RemoteDialog.h \
            RemoteDsp.h \
            SdrPlugin/MicronTrx/IqRing.h \
            SliderValueLabel.h \
            StatusBar.h \
            scale/Scale.h \
            scale/ScaleNum.h \
            S-Meter/Number2.h \
            S-Meter/Number.h \
            S-Meter/Draw.h \
            S-Meter/S_Meter.h \
            Wav/fileList.h \
            Wav/wavSample.h \
            WavReader.h \
            Wav/VoiceRecorderWave.h \
            CalibrateSC/progresscalibrate.h \
            Logger/VLogger.h \
            ringBuf.h\
            About.h \
            AudioThread.h \
            WdgGraph.h \
            WdgAddStation.h \
            WdgMem.h \
            Resampler.h \
            Vac.h \
            RingResampler/RingResampler.h \
            RingResampler/RingBuffer.h \
            Cat/CatManager.h \
            Options.h

win32:HEADERS += Valcoder/HID/Ea1dev.h \
                 Valcoder/Panel.h

unix {
FORMS    += micronsdr.ui \
            PanoramOpt.ui \
            SmeterGUI/SMeterOptions.ui \
            scale/Scale.ui \
            S-Meter/Number2.ui \
            S-Meter/Number.ui \
            S-Meter/S_Meter.ui \
            Wav/fileList.ui \
            Wav/wavSample.ui \
            CalibrateSC/progresscalibrate.ui \
            About.ui \
            WdgGraph.ui \
            WdgAddStation.ui \
            WdgMem.ui \
            Options.ui
}

win32 {
FORMS    += micronsdr.ui \
            PanoramOpt.ui \
            SmeterGUI/SMeterOptions.ui \
            scale/Scale.ui \
            S-Meter/Number2.ui \
            S-Meter/Number.ui \
            S-Meter/S_Meter.ui \
            Wav/fileList.ui \
            Wav/wavSample.ui \
            CalibrateSC/progresscalibrate.ui \
            About.ui \
            WdgGraph.ui \
            WdgAddStation.ui \
            WdgMem.ui \
            Options.ui \
            Valcoder/Panel.ui
}

RESOURCES += images.qrc \
             font.qrc \
    icon_app.qrc \
    theme.qrc

# The panorama on QRhi (Direct3D 11 / OpenGL): rgl (the recorder of its draws), WfRhi (the
# AetherSDR waterfall).
# Its shaders (shaders/*.vert, *.frag, Vulkan-style GLSL 440) are compiled by qsb (Qt Shader
# Tools) into shaders/*.qsb when qmake runs - after changing a shader: Build -> Run qmake.
# QRhi (rhi/qrhi.h) is installed with the private headers of QtGui (include\QtGui\6.12.0)
QT += gui-private
HEADERS += rgl.h WfRhi.h
SOURCES += rgl.cpp WfRhi.cpp
QSB = $$[QT_HOST_BINS]/qsb
win32: QSB = $${QSB}.exe
!exists($$QSB): error("qsb not found ($$QSB): Qt Maintenance Tool -> Qt 6.12.0 -> Qt Shader Tools")
# the GLSL versions in a variable: a comma written inside system(...) would split its argument
QSB_GLSL = 120,150,330
for(sh, $$list(pan_wf.frag rgl.vert rgl.frag rgl_line.vert rgl_line.frag rgl_wf.vert)) {
    SH_IN = $$shell_path($$PWD/shaders/$$sh)
    SH_OUT = $$shell_path($$PWD/shaders/$${sh}.qsb)
    QSB_CMD = $$shell_quote($$shell_path($$QSB)) --glsl $$QSB_GLSL --hlsl 50 --msl 12 -o $$shell_quote($$SH_OUT) $$shell_quote($$SH_IN)
    !system($$QSB_CMD): error("qsb failed on shaders/$$sh")
}
RESOURCES += panshaders.qrc

# the icon of the program file (Explorer, the taskbar): MicronSDR
win32:RC_ICONS = MainIcon.ico

# PortAudio on Windows: v19.7 with MME, DirectSound, WASAPI, WDM-KS
# (spatialaudio/portaudio-binaries, libportaudio32bit.dll, 260 608 bytes).
# Required in portaudio_win/ next to this .pro: portaudio_x86.dll and portaudio.h.
# The DLL must keep the name portaudio_x86.dll: it is its internal name, and the
# program looks for exactly this name. Do not confuse it with the old
# portaudio_x86.dll from 2012 (61 952 bytes, MME and ASIO only).
#
# 64-bit build (kit "Desktop Qt 6.12.0 MinGW 64-bit"): everything comes from win64/
# next to this .pro (see win64/README_win64.txt):
#   libportaudio.dll, libportaudio.dll.a, portaudio.h  - PortAudio v19.7.0 x64 (MME, DS, WASAPI, WDM-KS)
#   libwdsp.dll, libwdsp_avx2.dll                      - WDSP x64 (the receivers' NB / NR / ANF / EQ and
#                                                         the transmitter), built from WDSP_src/
#   libfftw3-3.dll                                      - FFTW 3.3.5 x64, double (fftw-3.3.5-dll64.zip from fftw.org)
#   libfdv.dll, libcodec2.dll                           - FreeDV (mode FDV): RADE (rade_c + Opus) and
#                                                         codec2 1600 / 700D / 700E, built from FreeDV_src/
#   deepfilter.dll, DeepFilterNet3_onnx.tar.gz          - DFNNR of the NR button (v385): libDF 0.5.7 and the
#                                                         DeepFilterNet3 model (Apache-2.0 / MIT), as AetherSDR
#                                                         ships them (third_party/deepfilter); loaded at run time
# All *.dll of win64/ are copied next to MicronSDR.exe at build time.
win32 {
    contains(QT_ARCH, x86_64) {
        WIN64_DIR = $$PWD/win64
        PA_DIR = $$WIN64_DIR
        !exists($$PA_DIR/libportaudio.dll.a): error("PortAudio x64 not found: $$PA_DIR/libportaudio.dll.a")
        !exists($$PA_DIR/portaudio.h): error("PortAudio header not found: $$PA_DIR/portaudio.h")
        !exists($$WIN64_DIR/libwdsp.dll): warning("WDSP x64 not found: $$WIN64_DIR/libwdsp.dll")
        !exists($$WIN64_DIR/libfftw3-3.dll): warning("FFTW x64 not found: $$WIN64_DIR/libfftw3-3.dll (fftw-3.3.5-dll64.zip)")
        message("64-bit build, PortAudio: $$PA_DIR/libportaudio.dll")
        PA_LIBS = -L"$$PA_DIR" -lportaudio
        INCLUDEPATH += $$PA_DIR
    } else {
        PA_DIR = $$PWD/portaudio_win
        !exists($$PA_DIR/portaudio_x86.dll): error("PortAudio not found: $$PA_DIR/portaudio_x86.dll")
        !exists($$PA_DIR/portaudio.h): error("PortAudio header not found: $$PA_DIR/portaudio.h")
        message("32-bit build, PortAudio: $$PA_DIR/portaudio_x86.dll")
        PA_LIBS = -L"$$PA_DIR" -lportaudio_x86
        INCLUDEPATH += $$PA_DIR
    }
}
debug {
win32:LIBS += -lhid -lwinmm -lsetupapi $$PA_LIBS -lwsock32
unix:LIBS +=  -lportaudio
}
release {
win32:LIBS += -lhid -lwinmm -lsetupapi $$PA_LIBS -lwsock32
unix:LIBS +=  -lportaudio
}
QMAKE_CXXFLAGS += -Wno-unused-function

# Panorama background pictures: Resources/ next to this .pro is copied next to the
# executable at build time (the program reads <exe folder>/Resources at start-up)
CONFIG += file_copies
CONFIG(debug, debug|release): BG_OUT = $$OUT_PWD/debug/Resources
else: BG_OUT = $$OUT_PWD/release/Resources
bgpics.files = $$files($$PWD/Resources/*)
bgpics.path = $$BG_OUT
COPIES += bgpics

# 64-bit: everything the program needs at run time is copied next to MicronSDR.exe
# at build time, so windeployqt is not needed:
#   - the DLLs of win64/ (WDSP, PortAudio, FFTW)
#   - Qt6*.dll and the MinGW runtime (libgcc_s_seh-1, libstdc++-6, libwinpthread-1)
#   - Qt plugins: platforms/qwindows, imageformats (jpeg for the panorama pictures),
#     styles/qwindowsvistastyle (Qt 6: qmodernwindowsstyle), iconengines/qsvgicon,
#     Qt 6: tls/qschannelbackend (HTTPS with the TLS of Windows: QSslSocket, no OpenSSL)
# Debug builds get the debug Qt DLLs (Qt6Cored.dll, ...).
defineReplace(existingFiles) {
    found =
    for(f, 1) {
        exists($$f): found += $$f
    }
    return($$found)
}
# The secure remote connection (wss://, a station at the relay micronsdr.com): mbedTLS of
# micron-server (Apache-2.0), its static library built by Micron-Server\build_win.bat (the same
# MinGW) - no OpenSSL DLLs. micron-server next to this folder: Desktop\Micron-Server.
# v404: or next to the clone of the repository, whose sources are in its src\ (MicronSDR\src\MicronSDR.pro
# and Micron-Server beside MicronSDR): the first of the two that has the library
win32:contains(QT_ARCH, x86_64) {
    MBEDTLS_ROOT = $$clean_path($$PWD/../Micron-Server)
    !exists($$MBEDTLS_ROOT/build-win/libmbedtls.a) {
        exists($$PWD/../../Micron-Server/build-win/libmbedtls.a): MBEDTLS_ROOT = $$clean_path($$PWD/../../Micron-Server)
    }
    MBEDTLS_DIR = $$MBEDTLS_ROOT/third_party/mbedtls
    MBEDTLS_LIB = $$MBEDTLS_ROOT/build-win/libmbedtls.a
    exists($$MBEDTLS_LIB):exists($$MBEDTLS_DIR/include/mbedtls/ssl.h) {
        DEFINES += MICRON_TLS
        INCLUDEPATH += $$MBEDTLS_DIR/include
        # ws2_32: inet_pton of mbedTLS (Qt 5 brought ws2_32 in with its network library, Qt 6 does not)
        LIBS += $$MBEDTLS_LIB -lbcrypt -lws2_32
        message("wss:// with mbedTLS: $$MBEDTLS_LIB")
    } else {
        warning("mbedTLS not found ($$MBEDTLS_LIB - run Micron-Server\\build_win.bat once): no remote connection over the internet (wss://)")
    }
}

win32:contains(QT_ARCH, x86_64) {
    CONFIG(debug, debug|release) {
        DLL_OUT = $$OUT_PWD/debug
        QTD = d
    } else {
        DLL_OUT = $$OUT_PWD/release
        QTD =
    }
    QT_BIN_DIR = $$[QT_INSTALL_BINS]
    QT_PLUGIN_DIR = $$[QT_INSTALL_PLUGINS]

    win64dlls.files = $$files($$PWD/win64/*.dll)
    win64dlls.path = $$DLL_OUT

    # cty.dat (AD1C country file, FT window: countries of the callsigns)
    win64dat.files = $$files($$PWD/win64/*.dat)
    win64dat.path = $$DLL_OUT

    # DeepCW CW decoder: the model (e04/deepcw-engine, AGPL-3.0-only) and its metadata;
    # onnxruntime.dll (Microsoft, 1.20+) is one of the win64 DLLs above
    # DeepRTTY RTTY decoder (e04/deeprtty, AGPL-3.0-only): its model and metadata
    # DFNNR (v385): the DeepFilterNet3 model and the licenses of libDF (deepfilter.dll is one of the
    # win64 DLLs above)
    win64model.files = $$existingFiles($$PWD/win64/model.onnx $$PWD/win64/model.onnx.json \
        $$PWD/win64/deeprtty.onnx $$PWD/win64/deeprtty.onnx.json \
        $$PWD/win64/DeepFilterNet3_onnx.tar.gz $$PWD/win64/DeepFilterNet_LICENSE.txt \
        $$PWD/win64/DeepFilterNet_LICENSE-APACHE.txt $$PWD/win64/DeepFilterNet_LICENSE-MIT.txt)
    # v412: no ALLCALL7.TXT any more (the callsign data base of the multithreaded FT8 decoder of
    # v405, removed in v410)
    win64model.path = $$DLL_OUT

    # v404: the USB driver of the device (FTDI D2XX, its setup executable CDM*.exe and its licence),
    # win64/drivers/ -> drivers/ next to the program: the program offers it at the start when the
    # driver is missing (DriverSetup.cpp), the installer runs it (installer/MicronSDR.iss).
    # The Microsoft Visual C++ runtime (vcruntime140*.dll, msvcp140*.dll of Visual Studio's redist
    # folder, for onnxruntime.dll and deepfilter.dll) is copied with the win64 DLLs above.
    win64drivers.files = $$files($$PWD/win64/drivers/*)
    win64drivers.path = $$DLL_OUT/drivers

    QTV = Qt$${QT_MAJOR_VERSION}
    qtdlls.files = $$existingFiles( \
        $$QT_BIN_DIR/$${QTV}Core$${QTD}.dll \
        $$QT_BIN_DIR/$${QTV}Gui$${QTD}.dll \
        $$QT_BIN_DIR/$${QTV}Widgets$${QTD}.dll \
        $$QT_BIN_DIR/$${QTV}Concurrent$${QTD}.dll \
        $$QT_BIN_DIR/$${QTV}Svg$${QTD}.dll \
        $$QT_BIN_DIR/$${QTV}Network$${QTD}.dll \
        $$QT_BIN_DIR/d3dcompiler_47.dll \
        $$QT_BIN_DIR/libgcc_s_seh-1.dll \
        $$QT_BIN_DIR/libstdc++-6.dll \
        $$QT_BIN_DIR/libwinpthread-1.dll)
    qtdlls.path = $$DLL_OUT

    qtplatforms.files = $$existingFiles($$QT_PLUGIN_DIR/platforms/qwindows$${QTD}.dll)
    qtplatforms.path = $$DLL_OUT/platforms

    qtimageformats.files = $$existingFiles( \
        $$QT_PLUGIN_DIR/imageformats/qjpeg$${QTD}.dll \
        $$QT_PLUGIN_DIR/imageformats/qico$${QTD}.dll \
        $$QT_PLUGIN_DIR/imageformats/qsvg$${QTD}.dll)
    qtimageformats.path = $$DLL_OUT/imageformats

    qtstyles.files = $$existingFiles($$QT_PLUGIN_DIR/styles/qwindowsvistastyle$${QTD}.dll \
        $$QT_PLUGIN_DIR/styles/qmodernwindowsstyle$${QTD}.dll)
    qtstyles.path = $$DLL_OUT/styles

    qticonengines.files = $$existingFiles($$QT_PLUGIN_DIR/iconengines/qsvgicon$${QTD}.dll)
    qticonengines.path = $$DLL_OUT/iconengines

    qttls.files = $$existingFiles($$QT_PLUGIN_DIR/tls/qschannelbackend$${QTD}.dll \
        $$QT_PLUGIN_DIR/tls/qcertonlybackend$${QTD}.dll)
    qttls.path = $$DLL_OUT/tls

    COPIES += win64dlls win64dat win64model qtdlls qtplatforms qtimageformats qtstyles qticonengines
    !isEmpty(qttls.files): COPIES += qttls
    !isEmpty(win64drivers.files): COPIES += win64drivers
    # v412: the copies of libftx.dll for the parts of the band (libftx-part1..3) and for the WAV
    # files (libftx-file0..3) next to the program, after the link (FtUnit::loadCopies takes them
    # when they are the same library; else it makes its own in %USERPROFILE%\MicronSDR\ftx-parts)
    exists($$PWD/win64/libftx.dll) {
        for(ftxc, $$list(part1 part2 part3 file0 file1 file2 file3)) {
            QMAKE_POST_LINK += $$QMAKE_COPY_FILE $$shell_quote($$shell_path($$PWD/win64/libftx.dll)) \
                $$shell_quote($$shell_path($$DLL_OUT/libftx-$${ftxc}.dll)) $$escape_expand(\\n\\t)
        }
    }
    !exists($$PWD/win64/vcruntime140.dll): message("no VC++ runtime in win64 (vcruntime140*.dll, msvcp140*.dll): DeepCW, DeepRTTY and DFNNR need the VC++ Redistributable on the computer")
    isEmpty(win64drivers.files): message("no USB driver in win64/drivers (CDM*.exe of FTDI): the program can only point to the FTDI page")
    message("64-bit build: run-time files go to $$DLL_OUT")
}

# WinHTTP: HTTPS with the TLS of Windows (FTX window: the QRZ.com logbook), no OpenSSL DLLs
win32:LIBS += -lwinhttp

# linker map next to the exe: the crash report in the log (main.cpp) gives module + offset,
# the map turns the offsets of MicronSDR.exe into function names
win32:QMAKE_LFLAGS_RELEASE += -Wl,-Map=MicronSDR.map

# JS8 text (JS8Call: varicode, JSC): its include path (vendor/CRCpp/CRC.h)
INCLUDEPATH += $$PWD/js8
