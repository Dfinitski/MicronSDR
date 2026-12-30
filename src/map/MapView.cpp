// v416 (the FTX map): AetherSDR's gui/map/MapView.cpp (GPL-3.0), trimmed -- see MapView.h.
#include "MapView.h"
#include "DarkBasemapLayer.h"
#include "MapMarkerBatchItem.h"
#include "MapMarkerItem.h"
#include "MapHoverPathSelection.h"
#include "MapPathBatchItem.h"
#include "MapTerminatorItem.h"
#include "Theme.h"
#include "Version.h"

#include <QGeoView/QGVCamera.h>
#include <QGeoView/QGVDrawItem.h>
#include <QGeoView/QGVMapQGItem.h>
#include <QGeoView/QGVLayer.h>
#include <QGeoView/QGVLayerOSM.h>
#include <QGeoView/QGVMap.h>
#include <QGeoView/QGVMapQGView.h>
#include <QGeoView/QGVProjection.h>
#include <QGeoView/QGVWidgetScale.h>

#include <QCoreApplication>
#include <QAbstractAnimation>
#include <QDateTime>
#include <QGraphicsScene>
#include <QPainter>
#include <QCursor>
#include <QDir>
#include <QEasingCurve>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QShowEvent>
#include <QStandardPaths>
#include <QToolButton>
#include <QToolTip>
#include <QVariantAnimation>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace FtxMap {

namespace {
// Initial view when no home position is known yet: whole world.
const QGV::GeoRect kWorldRect{ 70.0, -170.0, -60.0, 170.0 };
// View placed around the home position by resetToHome(): roughly
// continental scale, wide enough that typical HF reception paths fit.
constexpr double kPanFraction = 0.25;   // arrow-key pan, fraction of viewport
constexpr double kZoomStep = 2.0;       // +/- key zoom factor
constexpr qint64 kTileCacheBytes = 256LL * 1024 * 1024;
constexpr int kTransferTimeoutMs = 15000;     // a stalled tile fetch given up after 15 s
// Upper bound on how many world copies either side of the base one markers and
// paths are replicated into. The live value is m_worldCopyRange, derived from
// the viewport in requiredWorldCopyRange(); this only stops a degenerate
// aspect ratio from asking for an unbounded number of scene items.
constexpr int kMaxWorldCopyRange = 4;
} // namespace

void MapView::ensureTileNetworkManager()
{
    if (QGV::getNetworkManager() != nullptr) {
        return;
    }
    // Process-wide manager shared by every MapView. The disk cache honors
    // the HTTP cache headers OSM serves (required by the OSM tile usage
    // policy) and the User-Agent identifies the program.
    auto* nam = new QNetworkAccessManager(QCoreApplication::instance());
    nam->setTransferTimeout(kTransferTimeoutMs);
    auto* cache = new QNetworkDiskCache(nam);
    cache->setCacheDirectory(QDir::homePath() + QStringLiteral("/MicronSDR/osm-tiles"));
    cache->setMaximumCacheSize(kTileCacheBytes);
    nam->setCache(cache);
    QGV::setNetworkManager(nam);
    QGV::setTileUserAgent(
        QStringLiteral("MicronSDR/%1 (https://github.com/Dfinitski/MicronSDR)")
            .arg(QStringLiteral(MICRON_BUILD))
            .toUtf8());
}

MapView::MapView(QWidget* parent)
    : QWidget(parent)
{
    ensureTileNetworkManager();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_map = new QGVMap(this);
    layout->addWidget(m_map);

    auto* osmLayer = new DarkBasemapLayer();
    m_basemapLayer = osmLayer;
    // Tighter than QGVLayerTiles' defaults; the decoded-image cache in
    // QGVLayerTilesOnline makes re-entry a memcpy. Preload ring 1 (upstream 3 with no
    // zoom change) hides latency without enqueuing 7x7 blocks per drag. Fallback
    // layers 2 below / 1 above (upstream 10/10) cover a zoom transition; more only
    // costs memory, which horizontal wrap makes unbounded.
    osmLayer->setTilesMarginWithZoomChange(1);
    osmLayer->setTilesMarginNoZoomChange(1);
    osmLayer->setVisibleZoomLayersBelowCurrent(2);
    osmLayer->setVisibleZoomLayersAboveCurrent(1);
    osmLayer->setHorizontalWrapEnabled(true);
    // The base map below everything else.
    osmLayer->sendToBack();
    m_map->addItem(osmLayer);
    m_map->geoView()->setHorizontalWrapEnabled(true);
    m_map->geoView()->setVerticalBoundsEnabled(true);

    m_terminatorLayer = new QGVLayer();
    m_terminatorLayer->setName(QStringLiteral("Day/night terminator"));
    m_terminatorLayer->setZValue(-32100);
    m_map->addItem(m_terminatorLayer);
    m_terminatorItem = new MapTerminatorItem();
    m_terminatorLayer->addItem(m_terminatorItem);
    m_terminatorItem->setVisible(false);
    m_terminatorTimer = new QTimer(this);
    m_terminatorTimer->setInterval(60 * 1000);
    connect(m_terminatorTimer, &QTimer::timeout, this, [this] {
        m_terminatorItem->setDateTime(QDateTime::currentDateTimeUtc());
    });

    m_markerLayer = new QGVLayer();
    m_markerLayer->setName(QStringLiteral("Markers"));
    m_map->addItem(m_markerLayer);

    // Mandatory attribution per the OSM tile usage policy.
    m_attribution = new QLabel(
        QString(QChar(0x00A9)) + QStringLiteral(" <a href=\"https://www.openstreetmap.org/copyright\">OpenStreetMap</a> contributors"), this);
    m_attribution->setObjectName(QStringLiteral("flatMapAttribution"));
    m_attribution->setOpenExternalLinks(true);
    // (AetherSDR: its theme's colours; here the dark ones of the FTX window)
    m_attribution->setStyleSheet(QStringLiteral(
        "QLabel { background-color: rgba(28, 28, 30, 200); color: #c8d8e8;"
        " border: 1px solid rgba(255,255,255,40);"
        " border-radius: 4px; padding: 4px 6px; font-size: 10px; }"
        "QLabel a { color: #7ab8e8; }"));

    m_map->addWidget(new QGVWidgetScale());

    m_zoomInBtn = makeOverlayButton(QStringLiteral("+"), tr("Zoom in"));
    m_zoomInBtn->setObjectName(QStringLiteral("mapZoomInButton"));
    connect(m_zoomInBtn, &QToolButton::clicked, this, &MapView::zoomIn);
    m_zoomOutBtn = makeOverlayButton(QString(QChar(0x2212)), tr("Zoom out"));
    m_zoomOutBtn->setObjectName(QStringLiteral("mapZoomOutButton"));
    connect(m_zoomOutBtn, &QToolButton::clicked, this, &MapView::zoomOut);
    m_homeBtn = makeOverlayButton(QString(QChar(0x2302)), tr("Reset to my location (Home)"));
    m_homeBtn->setObjectName(QStringLiteral("mapHomeButton"));
    connect(m_homeBtn, &QToolButton::clicked, this, &MapView::resetToHome);

    // Sonar pulse on the station marker, every 3 s. The animation timer
    // only runs for the ~1 s ring sweep; idle cost is one tick per period.
    m_pulseAnim = new QVariantAnimation(this);
    m_pulseAnim->setStartValue(0.0);
    m_pulseAnim->setEndValue(1.0);
    m_pulseAnim->setDuration(1000);
    connect(m_pulseAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& v) {
                for (MapMarkerItem* marker : std::as_const(m_homeMarkers)) {
                    marker->setPulsePhase(v.toDouble());
                }
            });
    connect(m_pulseAnim, &QVariantAnimation::finished, this, [this] {
        for (MapMarkerItem* marker : std::as_const(m_homeMarkers)) {
            marker->setPulsePhase(-1.0);
        }
    });
    m_pulseTimer = new QTimer(this);
    m_pulseTimer->setInterval(3000);
    connect(m_pulseTimer, &QTimer::timeout, this, [this] {
        if (!m_homeMarkers.isEmpty() && isVisible()
            && m_pulseAnim->state() != QVariantAnimation::Running) {
            m_pulseAnim->start();
        }
    });
    m_pulseTimer->start();

    setFocusPolicy(Qt::StrongFocus);
    // Keys must reach our keyPressEvent even when the inner QGraphicsView
    // has focus - it would otherwise consume the arrows for scrolling.
    m_map->geoView()->setFocusProxy(this);

    // AetherSDR build 1174: the press and the double click are taken in
    // eventFilter() (handleMapPress / handleMapDoubleClick): the mouse events
    // stop at the viewport (configureViewportInput).

    // Instant hover tooltip. QGeoView's built-in tooltip fires on the OS
    // QEvent::ToolTip (a multi-second wake-up delay), and its mapMouseMove
    // signal doesn't fire for plain hovering (the inner QGraphicsView
    // viewport consumes move events without forwarding). So disable the
    // delayed tooltip and watch the viewport's mouse-move directly.
    m_map->setMouseAction(QGV::MouseAction::Tooltip, false);
    configureViewportInput(m_map->geoView()->viewport());

    // Persistent hover card: a frameless child label we show/hide ourselves,
    // so it stays up until the mouse leaves the marker (no QToolTip fade).
    m_hoverCard = new QLabel(this);
    m_hoverCard->setObjectName(QStringLiteral("pskHoverCard"));
    m_hoverCard->setTextFormat(Qt::RichText);
    m_hoverCard->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_hoverCard->setStyleSheet(QStringLiteral(
        "QLabel#pskHoverCard {"
        "  background-color: rgba(28, 28, 30, 235);"
        "  color: #f0f0f0;"
        "  border: 1px solid rgba(255,255,255,40);"
        "  border-radius: 5px; padding: 5px 8px; }"));
    m_hoverCard->hide();
}

void MapView::configureViewportInput(QWidget* viewport)
{
    if (viewport == nullptr) {
        return;
    }
    viewport->setMouseTracking(true);
    viewport->installEventFilter(this);
    // AetherSDR build 1054: mouse events on the map stop at the viewport (a
    // press left ignored would travel up to the window, which could take the
    // mouse and leave the view dragging the map).
    viewport->setAttribute(Qt::WA_NoMousePropagation, true);
}

void MapView::handleMapPress(const QPointF& projPos)
{
    if (m_markerBatch == nullptr) {
        return;
    }
    const int index = m_markerBatch->markerAt(projPos);
    if (index >= 0) {
        emit markerClicked(m_markerBatch->marker(index));
    }
}

void MapView::handleMapDoubleClick(const QPointF& projPos)
{
    // AetherSDR build 1131: on a marker, the FTX map calls it.
    if (m_markerDoubleClick && m_markerBatch != nullptr) {
        const int index = m_markerBatch->markerAt(projPos);
        if (index >= 0) {
            emit markerDoubleClicked(m_markerBatch->marker(index));
            return;
        }
    }
    // Double-click anywhere else: zoom in anchored on the clicked point.
    m_map->cameraTo(QGVCameraActions(m_map)
                        .moveTo(projPos)
                        .scaleBy(kZoomStep),
                    true);
}

bool MapView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_map->geoView()->viewport()) {
        // AetherSDR build 1174: the press and the double click (see the constructor).
        if (event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::MouseButtonDblClick) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                const QPointF projPos = m_map->geoView()->mapToScene(me->pos());
                if (event->type() == QEvent::MouseButtonPress)
                    handleMapPress(projPos);
                else
                    handleMapDoubleClick(projPos);
            }
            return QWidget::eventFilter(watched, event);
        }
        if (event->type() == QEvent::MouseMove) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->buttons() != Qt::NoButton) {
                m_hoverMarkerIndex = -1;
                m_hoverCard->hide();
                clearHoverPath();
                return QWidget::eventFilter(watched, event);
            }
            // Viewport pixels -> scene/projection coordinates for the hit test.
            showHoverTooltip(m_map->geoView()->mapToScene(me->pos()));
        } else if (event->type() == QEvent::Leave) {
            m_hoverMarkerIndex = -1;
            m_hoverCard->hide();
            clearHoverPath();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void MapView::showHoverTooltip(const QPointF& projPos)
{
    const int hit = m_markerBatch != nullptr
        ? m_markerBatch->markerAt(projPos) : -1;
    m_hoverCard->setTextFormat(Qt::AutoText);
    if (hit < 0 || m_markerBatch->marker(hit).tooltip.isEmpty()) {
        m_hoverMarkerIndex = -1;
        m_hoverCard->hide();
        clearHoverPath();
        return;
    }
    updateHoverPath(hit);
    if (hit != m_hoverMarkerIndex) {
        m_hoverMarkerIndex = hit;
        m_hoverCard->setText(m_markerBatch->marker(hit).tooltip);
        m_hoverCard->adjustSize();
    }
    // Position near the cursor, clamped to stay fully inside the widget.
    const QPoint cursor = mapFromGlobal(QCursor::pos());
    int x = cursor.x() + 14;
    int y = cursor.y() + 14;
    x = qBound(0, x, width() - m_hoverCard->width());
    y = qBound(0, y, height() - m_hoverCard->height());
    m_hoverCard->move(x, y);
    m_hoverCard->raise();
    m_hoverCard->show();
}

void MapView::setHomePosition(double lat, double lon, const QString& label,
                              bool showMarker)
{
    const bool firstFix = !m_hasHome;
    m_homeLat = lat;
    m_homeLon = lon;
    m_homeLabel = label;
    m_hasHome = true;

    if (showMarker) {
        m_homeMarkerShown = true;
        if (m_homeMarkers.isEmpty()) {
            rebuildHomeMarkers();
        } else {
            const Marker home = homeMarkerData();
            for (MapMarkerItem* marker : std::as_const(m_homeMarkers)) {
                marker->setMarker(home);
            }
        }
    }

    rebuildPaths();

    if (firstFix && !m_firstShow) {
        resetToHome();
    }
}

void MapView::setHomeSpanDegrees(double spanDegrees)
{
    if (!std::isfinite(spanDegrees) || spanDegrees <= 0.0) {
        return;
    }
    m_homeSpanDeg = qBound(0.002, spanDegrees, 120.0);
}

void MapView::setMarkers(const QVector<Marker>& markers)
{
    clearHoverPath();
    m_hoverMarkerIndex = -1;
    m_hoverCard->hide();
    m_markerData = markers;
    if (markers.isEmpty()) {
        clearMarkers();
    } else if (m_markerBatch == nullptr) {
        m_markerBatch = new MapMarkerBatchItem(
            markers,
            BasemapStyle::themeColor("color.text.primary", QColor(0xc8, 0xd8, 0xe8)),
            BasemapStyle::themeColor("color.background.deep", QColor(0x00, 0x26, 0x2f)));
        m_markerLayer->addItem(m_markerBatch);
    } else {
        m_markerBatch->setMarkers(markers);
    }
    rebuildPaths();
}

void MapView::setPathsVisible(bool visible)
{
    if (m_pathsVisible == visible) {
        return;
    }
    m_pathsVisible = visible;
    if (visible) {
        clearHoverPath();
    }
    if (m_pathBatch != nullptr) {
        m_pathBatch->setDisplayVisible(visible);
    } else if (visible) {
        rebuildPaths();
    }
}

void MapView::updateHoverPath(int markerIndex)
{
    if (m_pathsVisible || markerIndex < 0
        || markerIndex >= m_markerData.size()) {
        clearHoverPath();
        return;
    }
    if (m_hoverPathBatch != nullptr
        && m_hoverPathMarkerIndex == markerIndex) {
        return;
    }
    clearHoverPath();
    m_hoverPathMarkerIndex = markerIndex;
    const QVector<Marker> hoverMarkers =
        MapHoverPathSelection::pathsForMarker(m_markerData, markerIndex);
    if (hoverMarkers.isEmpty()) {
        return;
    }
    m_hoverPathBatch = new MapPathBatchItem(
        hoverMarkers, m_hasHome, m_homeLat, m_homeLon);
    m_markerLayer->addItem(m_hoverPathBatch);
}

void MapView::clearHoverPath()
{
    m_hoverPathMarkerIndex = -1;
    if (m_hoverPathBatch == nullptr) {
        return;
    }
    m_markerLayer->removeItem(m_hoverPathBatch);
    delete m_hoverPathBatch;
    m_hoverPathBatch = nullptr;
}

void MapView::setDayNightTerminatorVisible(bool visible)
{
    if (m_terminatorItem == nullptr) {
        return;
    }
    m_terminatorItem->setVisible(visible);
    if (visible) {
        m_terminatorItem->setDateTime(QDateTime::currentDateTimeUtc());
        m_terminatorTimer->start();
    } else {
        m_terminatorTimer->stop();
    }
}

bool MapView::dayNightTerminatorVisible() const
{
    return m_terminatorItem != nullptr && m_terminatorItem->isVisible();
}

void MapView::setBasemapDarkEnabled(bool enabled)
{
    m_basemapLayer->setDarkEnabled(enabled);
    m_terminatorItem->setDarkBasemapEnabled(enabled);
}

void MapView::rebuildPaths()
{
    if (!m_pathsVisible) {
        if (m_pathBatch != nullptr) {
            m_markerLayer->removeItem(m_pathBatch);
            delete m_pathBatch;
            m_pathBatch = nullptr;
        }
        return;
    }
    if (m_markerData.isEmpty()) {
        if (m_pathBatch != nullptr) {
            m_markerLayer->removeItem(m_pathBatch);
            delete m_pathBatch;
            m_pathBatch = nullptr;
        }
    } else if (m_pathBatch == nullptr) {
        m_pathBatch = new MapPathBatchItem(
            m_markerData, m_hasHome, m_homeLat, m_homeLon);
        m_markerLayer->addItem(m_pathBatch);
    } else {
        m_pathBatch->setMarkers(
            m_markerData, m_hasHome, m_homeLat, m_homeLon);
    }
}

void MapView::setLegend(const QVector<QPair<QString, QColor>>& entries)
{
    if (entries.isEmpty()) {
        delete m_legend;
        m_legend = nullptr;
        return;
    }
    if (m_legend == nullptr) {
        m_legend = new QLabel(this);
        m_legend->setStyleSheet(QStringLiteral(
            "QLabel { background-color: rgba(40, 40, 40, 190);"
            " color: white; border-radius: 4px; padding: 4px 6px;"
            " font-size: 10px; }"));
        m_legend->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    QString html;
    for (const auto& e : entries) {
        if (!html.isEmpty()) {
            html += QStringLiteral("&nbsp;&nbsp;");
        }
        html += QStringLiteral("<span style=\"color:%1;\">&#9679;</span> %2")
                    .arg(e.second.name(), e.first.toHtmlEscaped());
    }
    m_legend->setText(html);
    m_legend->adjustSize();
    m_legend->show();
    layoutOverlayButtons();
}

void MapView::clearMarkers()
{
    clearHoverPath();
    m_hoverMarkerIndex = -1;
    if (m_hoverCard != nullptr) {
        m_hoverCard->hide();
    }
    if (m_markerBatch != nullptr) {
        m_markerLayer->removeItem(m_markerBatch);
        delete m_markerBatch;
        m_markerBatch = nullptr;
    }
    m_markerData.clear();
    if (m_pathBatch != nullptr) {
        m_markerLayer->removeItem(m_pathBatch);
        delete m_pathBatch;
        m_pathBatch = nullptr;
    }
}

void MapView::resetToHome()
{
    if (!m_hasHome) {
        m_map->cameraTo(QGVCameraActions(m_map).scaleTo(kWorldRect), true);
        return;
    }
    const QGVProjection* projection = m_map->getProjection();
    const QPointF center = projection->geoToProj(
        QGV::GeoPos(m_homeLat, m_homeLon));
    const QPointF top = projection->geoToProj(
        QGV::GeoPos(m_homeLat + m_homeSpanDeg / 2.0, m_homeLon));
    const QPointF bottom = projection->geoToProj(
        QGV::GeoPos(m_homeLat - m_homeSpanDeg / 2.0, m_homeLon));
    const double halfWidth = projection->boundaryProjRect().width()
        * m_homeSpanDeg / 360.0;
    const QRectF rect(QPointF(center.x() - halfWidth, top.y()),
                      QPointF(center.x() + halfWidth, bottom.y()));
    m_map->cameraTo(QGVCameraActions(m_map).scaleTo(rect), true);
}

void MapView::zoomIn()
{
    animateZoom(kZoomStep);
}

void MapView::zoomOut()
{
    animateZoom(1.0 / kZoomStep);
}

void MapView::animateZoom(double factor)
{
    if (m_zoomAnimation != nullptr) {
        m_zoomAnimation->stop();
    }
    auto* animation = new QGVCameraSimpleAnimation(
        QGVCameraActions(m_map).scaleBy(factor), m_map);
    animation->setDuration(250);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    m_zoomAnimation = animation;
    animation->start(QAbstractAnimation::DeleteWhenStopped);
}

void MapView::pan(double dxFraction, double dyFraction)
{
    const QRectF projRect = m_map->getCamera().projRect();
    const QPointF delta(projRect.width() * dxFraction,
                        projRect.height() * dyFraction);
    m_map->cameraTo(
        QGVCameraActions(m_map).moveTo(projRect.center() + delta), true);
}

void MapView::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Left:
        pan(-kPanFraction, 0.0);
        break;
    case Qt::Key_Right:
        pan(kPanFraction, 0.0);
        break;
    case Qt::Key_Up:
        pan(0.0, -kPanFraction);
        break;
    case Qt::Key_Down:
        pan(0.0, kPanFraction);
        break;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        zoomIn();
        break;
    case Qt::Key_Minus:
        zoomOut();
        break;
    case Qt::Key_Home:
        resetToHome();
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
    event->accept();
}

QToolButton* MapView::makeOverlayButton(const QString& text, const QString& tip)
{
    auto* btn = new QToolButton(this);
    btn->setText(text);
    btn->setToolTip(tip);
    btn->setFixedSize(30, 30);
    btn->setCursor(Qt::ArrowCursor);
    btn->setFocusPolicy(Qt::NoFocus);  // keep arrow/+/- keys on the map
    btn->setStyleSheet(QStringLiteral(
        "QToolButton {"
        "  background-color: rgba(40, 40, 40, 200);"
        "  color: white; border: 1px solid rgba(255,255,255,60);"
        "  border-radius: 4px; font-size: 16px; font-weight: bold; }"
        "QToolButton:hover { background-color: rgba(70, 70, 70, 220); }"
        "QToolButton:pressed { background-color: rgba(20, 20, 20, 220); }"));
    btn->raise();
    return btn;
}

void MapView::layoutOverlayButtons()
{
    constexpr int kMargin = 8;
    constexpr int kGap = 6;
    int y = kMargin;
    for (QToolButton* btn : { m_zoomInBtn, m_zoomOutBtn, m_homeBtn }) {
        if (btn == nullptr) {
            continue;
        }
        btn->move(width() - btn->width() - kMargin, y);
        btn->raise();
        y += btn->height() + kGap;
    }
    if (m_attribution != nullptr) {
        m_attribution->setWordWrap(false);
        m_attribution->setMinimumWidth(0);
        m_attribution->setMaximumWidth(std::max(1, width() - 2 * kMargin));
        m_attribution->adjustSize();
        m_attribution->setFixedWidth(m_attribution->width());
        m_attribution->setWordWrap(true);
        m_attribution->adjustSize();
        m_attribution->move(
            width() - m_attribution->width() - kMargin,
            height() - m_attribution->height() - kMargin);
        m_attribution->raise();
    }
    if (m_legend != nullptr) {
        m_legend->setWordWrap(false);
        m_legend->setMinimumWidth(0);
        m_legend->setMaximumWidth(std::max(1, width() - 2 * kMargin));
        m_legend->adjustSize();
        m_legend->setFixedWidth(m_legend->width());
        m_legend->setWordWrap(true);
        m_legend->adjustSize();
        int bottom = height() - kMargin;
        // The sidebar leaves less map width: stack the legend above the
        // attribution when the two no longer fit beside each other.
        if (m_attribution != nullptr
            && m_legend->width() + m_attribution->width() + kGap
                   > width() - 2 * kMargin) {
            bottom -= m_attribution->height() + kGap;
        }
        m_legend->move(kMargin, bottom - m_legend->height());
        m_legend->raise();
    }
}

void MapView::clampMinZoomToViewport()
{
    // The world repeats horizontally, but not vertically. Pin the minimum
    // scale so Web Mercator still covers the viewport north-to-south. (Before
    // wrap this also had to cover it east-to-west; the repeating tile layer
    // does that now, which is what lets a wide widget zoom out further.)
    auto* view = m_map->geoView();
    const QGVProjection* proj = m_map->getProjection();
    if (view == nullptr || proj == nullptr) {
        return;
    }
    const QRectF world = proj->boundaryProjRect();
    if (world.width() <= 0.0 || world.height() <= 0.0) {
        return;
    }
    // Floor: QGVLayerTiles::processCamera() derives a zoom as
    // qRound(17 + log2(scale)) and returns immediately - touching no tile at
    // all - when that lands outside the layer's [minZoomlevel, maxZoomlevel].
    // Dropping the width term above lets a short widget reach a scale below
    // QGVLayerOSM's zoom 0, where the failure mode is not coarse tiles but a
    // map that silently stops updating. 2^-17.5 is the smallest scale that
    // still rounds to zoom 0.
    const double minTileScale = std::pow(2.0, -17.5);
    const double minScale = qMax(static_cast<double>(height()) / world.height(),
                                 minTileScale);
    view->setScaleLimits(minScale, view->getMaxScale());
    if (m_map->getCamera().scale() < minScale) {
        m_map->cameraTo(QGVCameraActions(m_map).scaleTo(minScale));
    }

    const int range = requiredWorldCopyRange();
    if (range != m_worldCopyRange) {
        m_worldCopyRange = range;
        rebuildWorldCopies();
    }
}

int MapView::requiredWorldCopyRange() const
{
    auto* view = m_map != nullptr ? m_map->geoView() : nullptr;
    const QGVProjection* proj = m_map != nullptr ? m_map->getProjection()
                                                 : nullptr;
    if (view == nullptr || proj == nullptr || width() <= 0) {
        return 1;
    }
    const QRectF world = proj->boundaryProjRect();
    const double minScale = view->getMinScale();
    if (world.width() <= 0.0 || minScale <= 0.0) {
        return 1;
    }
    // The viewport is widest, measured in world copies, at the minimum scale.
    // Each item sits at its own longitude plus an integer number of worlds and
    // re-homes to the copy nearest the camera, so the copies span
    // camera +/- (range + 0.5) worlds. Covering a viewport `worlds` wide
    // therefore needs range >= (worlds - 1) / 2 - at or below one world that
    // is the single base copy, and the +/-1 default carries up to three.
    const double worlds = width() / (world.width() * minScale);
    const int range = static_cast<int>(std::ceil((worlds - 1.0) / 2.0));
    return qBound(1, range, kMaxWorldCopyRange);
}

MapView::Marker MapView::homeMarkerData() const
{
    Marker home;
    home.lat = m_homeLat;
    home.lon = m_homeLon;
    home.label = m_homeLabel;
    home.tooltip = m_homeLabel.isEmpty() ? QStringLiteral("Station location")
                                         : m_homeLabel;
    home.color = QColor(0, 122, 255);
    home.isHome = true;
    return home;
}

void MapView::rebuildHomeMarkers()
{
    for (MapMarkerItem* marker : std::as_const(m_homeMarkers)) {
        m_markerLayer->removeItem(marker);
        delete marker;
    }
    m_homeMarkers.clear();
    if (!m_homeMarkerShown || !m_hasHome) {
        return;
    }
    const Marker home = homeMarkerData();
    for (int relativeCopy = -m_worldCopyRange;
         relativeCopy <= m_worldCopyRange; ++relativeCopy) {
        auto* marker = new MapMarkerItem(home, relativeCopy);
        marker->setZValue(10);
        m_homeMarkers.append(marker);
        m_markerLayer->addItem(marker);
    }
}

void MapView::rebuildWorldCopies()
{
    rebuildHomeMarkers();
    // setMarkers() clears m_markerData on the way through, so hand it a copy.
    const QVector<Marker> markers = m_markerData;
    setMarkers(markers);
}

void MapView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    clampMinZoomToViewport();
    layoutOverlayButtons();
}

void MapView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    clampMinZoomToViewport();
    if (m_firstShow) {
        m_firstShow = false;
        resetToHome();
    }
}

} // namespace FtxMap
