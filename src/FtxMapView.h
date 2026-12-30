/*
 * FtxMapView - v416: the map of the FTX mode under its waterfall in the main window (the
 * panorama hidden while FTX is on: WdgGraph::setFtxView), from AetherSDR builds 1131 and 1164
 * (gui/FtxMapView, GPL-3.0): everybody heard on the band for the last minutes (the FT8 / FT4 /
 * WSPR window) on an OpenStreetMap map (map/MapView), with the great-circle paths from my
 * locator. The colours: the kind of the station (a new country, a new call, worked, calling me
 * ...); an older station fades. A click shows what it sent, a double click calls it (as a
 * double click on its decode). "Heard me": the stations that reported my call to PSK Reporter
 * (PskHeardMe). No network but the map's tiles (OpenStreetMap, cached on disk) and that feed.
 * The settings: Options.ini, group FT (MapMinutes, MapPaths, MapCalls, MapDayNight, MapDark,
 * MapHeardMe).
 */
#ifndef FTXMAPVIEW_H
#define FTXMAPVIEW_H

#include "FtxMapStation.h"

#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QSpinBox;
class QTimer;

namespace FtxMap {

class MapView;
class PskHeardMe;

class FtxMapView : public QWidget
{
    Q_OBJECT

public:
    struct Source {
        std::function<QVector<FtxMapStation>(int)> stations;   // heard for the last N seconds
        std::function<bool(double&, double&, QString&)> home;  // my locator's place, my call
        std::function<void(const QString&)> call;              // a double click: that station called
        std::function<bool()> miles;                           // the distances in miles
        std::function<QString()> band;                         // "40m": who hears me there
        std::function<QString()> mode;                         // "FT8"
    };

    explicit FtxMapView(QWidget* parent = nullptr);
    ~FtxMapView() override;

    void setSource(const Source& source);

public slots:
    void refresh();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void saveSettings();
    void updateLegend();

    MapView* m_map = nullptr;
    QSpinBox* m_minutes = nullptr;
    QCheckBox* m_paths = nullptr;
    QCheckBox* m_labels = nullptr;
    QCheckBox* m_terminator = nullptr;
    QCheckBox* m_dark = nullptr;
    QCheckBox* m_heardMe = nullptr;
    PskHeardMe* m_heard = nullptr;
    QLabel* m_status = nullptr;
    QTimer* m_fade = nullptr;
    Source m_source;
    bool m_haveSource = false;
    bool m_homeSet = false;
    double m_homeLat = 0.0;
    double m_homeLon = 0.0;
    QString m_homeLabel;
    QHash<QString, QString> m_callByInfo;   // a marker's click text -> its call
};

}  // namespace FtxMap

#endif // FTXMAPVIEW_H
