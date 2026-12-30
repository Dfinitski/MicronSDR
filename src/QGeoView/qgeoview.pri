# QGeoView 1.1.0 (LGPL-3.0, https://github.com/AmonRaNet/QGeoView) with the patches of AetherSDR
# (AETHERSDR-PATCHES.md): compiled into MicronSDR (v416, the FTX map), no DLL - the export
# decoration empty (QGV_LIB_DECL=).
DEFINES += "QGV_LIB_DECL="
INCLUDEPATH += $$PWD/lib/include $$PWD/lib/include/QGeoView
HEADERS += \
    $$PWD/lib/include/QGeoView/QGVCamera.h \
    $$PWD/lib/include/QGeoView/QGVDrawItem.h \
    $$PWD/lib/include/QGeoView/QGVGlobal.h \
    $$PWD/lib/include/QGeoView/QGVItem.h \
    $$PWD/lib/include/QGeoView/QGVLayer.h \
    $$PWD/lib/include/QGeoView/QGVLayerBDGEx.h \
    $$PWD/lib/include/QGeoView/QGVLayerBing.h \
    $$PWD/lib/include/QGeoView/QGVLayerGoogle.h \
    $$PWD/lib/include/QGeoView/QGVLayerOSM.h \
    $$PWD/lib/include/QGeoView/QGVLayerTiles.h \
    $$PWD/lib/include/QGeoView/QGVLayerTilesOnline.h \
    $$PWD/lib/include/QGeoView/QGVMap.h \
    $$PWD/lib/include/QGeoView/QGVMapQGItem.h \
    $$PWD/lib/include/QGeoView/QGVMapQGView.h \
    $$PWD/lib/include/QGeoView/QGVMapRubberBand.h \
    $$PWD/lib/include/QGeoView/QGVProjection.h \
    $$PWD/lib/include/QGeoView/QGVProjectionEPSG3857.h \
    $$PWD/lib/include/QGeoView/QGVUtils.h \
    $$PWD/lib/include/QGeoView/QGVWidget.h \
    $$PWD/lib/include/QGeoView/QGVWidgetCompass.h \
    $$PWD/lib/include/QGeoView/QGVWidgetScale.h \
    $$PWD/lib/include/QGeoView/QGVWidgetText.h \
    $$PWD/lib/include/QGeoView/QGVWidgetZoom.h \
    $$PWD/lib/include/QGeoView/Raster/QGVIcon.h \
    $$PWD/lib/include/QGeoView/Raster/QGVImage.h \

SOURCES += \
    $$PWD/lib/src/QGVCamera.cpp \
    $$PWD/lib/src/QGVDrawItem.cpp \
    $$PWD/lib/src/QGVGlobal.cpp \
    $$PWD/lib/src/QGVItem.cpp \
    $$PWD/lib/src/QGVLayer.cpp \
    $$PWD/lib/src/QGVLayerBDGEx.cpp \
    $$PWD/lib/src/QGVLayerBing.cpp \
    $$PWD/lib/src/QGVLayerGoogle.cpp \
    $$PWD/lib/src/QGVLayerOSM.cpp \
    $$PWD/lib/src/QGVLayerTiles.cpp \
    $$PWD/lib/src/QGVLayerTilesOnline.cpp \
    $$PWD/lib/src/QGVMap.cpp \
    $$PWD/lib/src/QGVMapQGItem.cpp \
    $$PWD/lib/src/QGVMapQGView.cpp \
    $$PWD/lib/src/QGVMapRubberBand.cpp \
    $$PWD/lib/src/QGVProjection.cpp \
    $$PWD/lib/src/QGVProjectionEPSG3857.cpp \
    $$PWD/lib/src/QGVUtils.cpp \
    $$PWD/lib/src/QGVWidget.cpp \
    $$PWD/lib/src/QGVWidgetCompass.cpp \
    $$PWD/lib/src/QGVWidgetScale.cpp \
    $$PWD/lib/src/QGVWidgetText.cpp \
    $$PWD/lib/src/QGVWidgetZoom.cpp \
    $$PWD/lib/src/Raster/QGVIcon.cpp \
    $$PWD/lib/src/Raster/QGVImage.cpp \

