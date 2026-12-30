// v416 (the FTX map): from AetherSDR (gui/map, GPL-3.0); namespace FtxMap.
#pragma once

#include "BasemapStyle.h"
#include <QGeoView/QGVLayerOSM.h>
#include <QGeoView/Raster/QGVImage.h>

namespace FtxMap {
// Retain the shared original so toggling never compounds the transform or
// refetches a tile. Derived images live only as long as displayed QGV tiles.
class DarkBasemapTile final : public QGVImage {
public:
    explicit DarkBasemapTile(const QImage& original) : m_original(original) {}
    void setStyle(bool enabled, const QColor& background, const QColor& detail)
    {
        loadImage(enabled ? BasemapStyle::darkImage(m_original, background, detail)
                          : m_original);
    }
private:
    QImage m_original;
};

class DarkBasemapLayer final : public QGVLayerOSM {
public:
    DarkBasemapLayer()
    {
        updatePalette();
    }
    void setDarkEnabled(bool enabled)
    {
        if (m_enabled == enabled) {
            return;
        }
        m_enabled = enabled;
        refreshTiles();
    }
protected:
    QGVImage* createTileImage(const QGV::GeoTilePos&, const QImage& image) override
    {
        auto* tile = new DarkBasemapTile(image);
        tile->setStyle(m_enabled, m_background, m_detail);
        return tile;
    }
private:
    void updatePalette()
    {
        m_background = BasemapStyle::background();   // v416: MicronSDR's theme
        m_detail = BasemapStyle::detail();
    }
    void refreshTiles()
    {
        for (int i = 0; i < countItems(); ++i) {
            if (auto* tile = dynamic_cast<DarkBasemapTile*>(getItem(i))) {
                tile->setStyle(m_enabled, m_background, m_detail);
            }
        }
    }
    bool m_enabled{false};
    QColor m_background;
    QColor m_detail;
};
} // namespace FtxMap
