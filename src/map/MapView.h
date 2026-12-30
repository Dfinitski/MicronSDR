// v416 (the FTX map): from AetherSDR (gui/map, GPL-3.0); namespace FtxMap.
#pragma once
// v416 (the FTX map): AetherSDR's gui/map/MapView (GPL-3.0), trimmed for MicronSDR -- the flat
// OpenStreetMap map over QGeoView with its markers, the great-circle paths, the day / night line
// and the dark map. Not taken: the weather radar, the city lights, the radar sites and the
// OpenGL viewport of AetherSDR (raster only).

#include <QWidget>
#include <QTimer>
#include <QColor>
#include <QPointer>
#include <QVector>

#include <QGeoView/QGVGlobal.h>

class QGVMap;
class QGVItem;
class QGVLayer;
class QAbstractAnimation;
class QLabel;
class QToolButton;
class QVariantAnimation;

namespace FtxMap {

class DarkBasemapLayer;

class MapMarkerItem;
class MapMarkerBatchItem;
class MapPathBatchItem;
class MapTerminatorItem;

// Reusable OpenStreetMap slippy-map widget over the vendored QGeoView QGVMap:
// an OSM-policy tile layer (shared QNAM + QNetworkDiskCache honoring HTTP cache
// headers, OSM requires >= 7 days; app User-Agent), keyboard pan/zoom/Home,
// a marker API (MapView::Marker), and the mandatory "(c) OpenStreetMap
// contributors" attribution overlay.
class MapView : public QWidget {
    Q_OBJECT

public:
    struct Marker {
        double  lat{0.0};
        double  lon{0.0};
        QString label;       // short text drawn next to the dot
        QString tooltip;     // hover detail
        QColor  color{Qt::red};
        bool    isHome{false};  // drawn as a distinct station marker
        bool    isMonitor{false}; // larger active-receiver marker
        bool    pathEnabled{true};
        bool    hasPathOrigin{false};
        double  pathFromLat{0.0};
        double  pathFromLon{0.0};
        QString pathGroup;       // non-empty groups related hover paths
        bool    hoverShowsPathGroup{false};
        QString clickInfo;      // rich text shown on click (empty = none)
    };

    explicit MapView(QWidget* parent = nullptr);

    // AetherSDR build 1131 (the FTX map): a double click on a marker emits
    // markerDoubleClicked() instead of zooming.
    void setMarkerDoubleClickEnabled(bool enabled) { m_markerDoubleClick = enabled; }

    // Home position. Home key / resetToHome() recenters here. Also
    // draws/updates the home station marker when showMarker.
    void setHomePosition(double lat, double lon, const QString& label = {},
                         bool showMarker = true);
    // Latitude span used by resetToHome(); longitude uses twice this span.
    void setHomeSpanDegrees(double spanDegrees);
    bool hasHomePosition() const { return m_hasHome; }

    void setMarkers(const QVector<Marker>& markers);
    void clearMarkers();

    // Great-circle paths from home to every marker.
    void setPathsVisible(bool visible);
    bool pathsVisible() const { return m_pathsVisible; }

    void setDayNightTerminatorVisible(bool visible);
    bool dayNightTerminatorVisible() const;
    void setBasemapDarkEnabled(bool enabled);

    // Color/label legend chip, lower-left. Empty list hides it.
    void setLegend(const QVector<QPair<QString, QColor>>& entries);

    double homeLat() const { return m_homeLat; }
    double homeLon() const { return m_homeLon; }

    QGVMap* map() const { return m_map; }

signals:
    void markerClicked(const FtxMap::MapView::Marker& marker);
    // AetherSDR build 1131: a double click on a marker, while
    // setMarkerDoubleClickEnabled(true) (off: a double click always zooms).
    void markerDoubleClicked(const FtxMap::MapView::Marker& marker);

public slots:
    void resetToHome();
    void zoomIn();
    void zoomOut();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    // Watches the inner QGraphicsView viewport for mouse-move so the hover
    // card can appear instantly.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Install the process-wide tile network manager (disk cache + UA) on
    // first use. Safe to call repeatedly.
    static void ensureTileNetworkManager();

    void pan(double dxFraction, double dyFraction);
    void animateZoom(double factor);
    QToolButton* makeOverlayButton(const QString& text, const QString& tip);
    void layoutOverlayButtons();
    void rebuildPaths();
    void updateHoverPath(int markerIndex);
    void clearHoverPath();
    void clampMinZoomToViewport();
    // How many world copies either side of the base one the markers and paths
    // must be replicated into for the widest viewport this widget can reach.
    int requiredWorldCopyRange() const;
    void rebuildWorldCopies();
    void rebuildHomeMarkers();
    Marker homeMarkerData() const;
    void showHoverTooltip(const QPointF& projPos);
    // AetherSDR build 1174: a press / double click on the map, taken at the
    // viewport (mouse events stop there, so QGVMap's mapMousePress /
    // mapMouseDoubleClicked never come).
    void handleMapPress(const QPointF& projPos);
    void handleMapDoubleClick(const QPointF& projPos);
    void configureViewportInput(QWidget* viewport);

    DarkBasemapLayer* m_basemapLayer{nullptr};
    QGVMap*  m_map{nullptr};
    QGVLayer* m_markerLayer{nullptr};
    QGVLayer* m_terminatorLayer{nullptr};
    QLabel* m_attribution{nullptr};
    MapTerminatorItem* m_terminatorItem{nullptr};
    QTimer* m_terminatorTimer{nullptr};
    QVector<MapMarkerItem*> m_homeMarkers;
    int m_hoverMarkerIndex{-1};
    QLabel* m_hoverCard{nullptr};
    MapMarkerBatchItem* m_markerBatch{nullptr};
    bool m_markerDoubleClick{false};
    QVector<Marker> m_markerData;
    MapPathBatchItem* m_pathBatch{nullptr};
    MapPathBatchItem* m_hoverPathBatch{nullptr};
    int m_hoverPathMarkerIndex{-1};
    bool m_pathsVisible{true};
    QLabel* m_legend{nullptr};

    double m_homeLat{0.0};
    double m_homeLon{0.0};
    QString m_homeLabel;
    bool   m_hasHome{false};
    bool   m_homeMarkerShown{false};
    bool   m_firstShow{true};
    int    m_worldCopyRange{1};
    double m_homeSpanDeg{30.0};

    // Zoom / recenter overlay buttons (upper-right).
    QToolButton* m_zoomInBtn{nullptr};
    QToolButton* m_zoomOutBtn{nullptr};
    QToolButton* m_homeBtn{nullptr};
    QPointer<QAbstractAnimation> m_zoomAnimation;

    // Sonar pulse on the home marker: a short ring animation fired every
    // few seconds.
    QTimer* m_pulseTimer{nullptr};
    QVariantAnimation* m_pulseAnim{nullptr};
};

} // namespace FtxMap
