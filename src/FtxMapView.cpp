// v416: the FTX map, see FtxMapView.h (AetherSDR gui/FtxMapView.cpp, GPL-3.0).
#include "FtxMapView.h"

#include "map/MapView.h"
#include "PskHeardMe.h"

#include <QDir>
#include <QSettings>

#include <QCheckBox>
#include <QCursor>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace FtxMap {

namespace {

// The rows' backgrounds of the FTX window (FtPanel::onDecoded), brighter: a
// dot on the map is small.
QColor kindColor(FtxMapStation::Kind kind)
{
    switch (kind) {
    case FtxMapStation::NewCountry:     return QColor(206, 110, 226);
    case FtxMapStation::NewCountryBand: return QColor(150, 132, 244);
    case FtxMapStation::NewCall:        return QColor(74, 164, 232);
    case FtxMapStation::NewCallBand:    return QColor(64, 196, 196);
    case FtxMapStation::Worked:         return QColor(128, 128, 128);
    case FtxMapStation::ToMe:           return QColor(242, 82, 82);
    case FtxMapStation::Other:          break;
    }
    return QColor(218, 218, 218);
}

// v416: the settings of the map -- Options.ini, group FT (AetherSDR: its AppSettings)
QSettings* openSettings()
{
    auto* st = new QSettings(QDir::homePath() + QStringLiteral("/MicronSDR/Options.ini"), QSettings::IniFormat);
    st->beginGroup(QStringLiteral("FT"));
    return st;
}

bool settingOn(const QString& key, bool def)
{
    QScopedPointer<QSettings> st(openSettings());
    return st->value(key, def).toBool();
}

// A Maidenhead locator (4 or 6 characters) -> the centre of its square (AetherSDR: CtyDat)
bool gridToLatLon(const QString& gIn, double& lat, double& lon)
{
    const QString g = gIn.trimmed().toUpper();
    if (g.size() < 4)
        return false;
    const QChar a = g[0], b = g[1], c = g[2], d = g[3];
    if (a < QLatin1Char('A') || a > QLatin1Char('R') || b < QLatin1Char('A') || b > QLatin1Char('R')
        || !c.isDigit() || !d.isDigit())
        return false;
    lon = (a.unicode() - 'A') * 20.0 - 180.0 + (c.unicode() - '0') * 2.0;
    lat = (b.unicode() - 'A') * 10.0 - 90.0 + (d.unicode() - '0') * 1.0;
    if (g.size() >= 6 && g[4] >= QLatin1Char('A') && g[4] <= QLatin1Char('X')
        && g[5] >= QLatin1Char('A') && g[5] <= QLatin1Char('X')) {
        lon += (g[4].unicode() - 'A') * (2.0 / 24.0) + 1.0 / 24.0;
        lat += (g[5].unicode() - 'A') * (1.0 / 24.0) + 0.5 / 24.0;
    } else {
        lon += 1.0;
        lat += 0.5;
    }
    return true;
}

// the separator of the facts (a middle dot)
const QString kDot = QStringLiteral(" ") + QChar(0x00B7) + QStringLiteral(" ");

// AetherSDR build 1164: a receiver that heard me (PSK Reporter) -- amber, larger.
const QColor kHeardMeColor(255, 196, 40);

// The great circle from a to b: km and the bearing (degrees).
void greatCircle(double lat1, double lon1, double lat2, double lon2, double& km, double& az)
{
    const double r = 3.14159265358979323846 / 180.0;
    const double p1 = lat1 * r, p2 = lat2 * r, dl = (lon2 - lon1) * r;
    const double c = std::sin(p1) * std::sin(p2) + std::cos(p1) * std::cos(p2) * std::cos(dl);
    km = 6371.0 * std::acos(std::clamp(c, -1.0, 1.0));
    az = std::atan2(std::sin(dl) * std::cos(p2), std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl)) / r;
    if (az < 0)
        az += 360.0;
}

QString distText(double km, bool miles)
{
    if (km < 0)
        return QString();
    const long v = std::lround(miles ? km * 0.621371 : km);
    return QStringLiteral("%1 %2").arg(v).arg(miles ? QStringLiteral("mi") : QStringLiteral("km"));
}

}  // namespace

FtxMapView::FtxMapView(QWidget* parent) : QWidget(parent)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 0, 6, 6);
    v->setSpacing(2);

    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(8);
    const QString text = QStringLiteral("color:#c8c8c8;");
    auto* title = new QLabel(QStringLiteral("Map"), this);
    title->setStyleSheet(QStringLiteral("color:#e0e0e0; font-weight:bold;"));
    bar->addWidget(title);
    auto* lastLbl = new QLabel(QStringLiteral("Last"), this);
    lastLbl->setStyleSheet(text);
    bar->addWidget(lastLbl);
    m_minutes = new QSpinBox(this);
    m_minutes->setRange(1, 180);
    m_minutes->setSuffix(QStringLiteral(" min"));
    {
        QScopedPointer<QSettings> st(openSettings());
        m_minutes->setValue(std::clamp(st->value(QStringLiteral("MapMinutes"), 15).toInt(), 1, 180));
    }
    m_minutes->setToolTip(QStringLiteral(
        "The stations heard on this band for these last minutes; an older one fades"));
    bar->addWidget(m_minutes);
    m_paths = new QCheckBox(QStringLiteral("Paths"), this);
    m_paths->setChecked(settingOn(QStringLiteral("MapPaths"), true));
    m_paths->setToolTip(QStringLiteral("The great-circle paths from my locator"));
    bar->addWidget(m_paths);
    m_labels = new QCheckBox(QStringLiteral("Calls"), this);
    m_labels->setChecked(settingOn(QStringLiteral("MapCalls"), true));
    m_labels->setToolTip(QStringLiteral("The callsigns next to the dots"));
    bar->addWidget(m_labels);
    m_terminator = new QCheckBox(QStringLiteral("Day/night"), this);
    m_terminator->setChecked(settingOn(QStringLiteral("MapDayNight"), false));
    m_terminator->setToolTip(QStringLiteral("The day / night line"));
    bar->addWidget(m_terminator);
    m_dark = new QCheckBox(QStringLiteral("Dark"), this);
    m_dark->setChecked(settingOn(QStringLiteral("MapDark"), true));
    m_dark->setToolTip(QStringLiteral("The map darkened"));
    bar->addWidget(m_dark);
    // AetherSDR build 1164: the stations that heard me, from PSK Reporter's
    // live feed.
    m_heardMe = new QCheckBox(QStringLiteral("Heard me"), this);
    m_heardMe->setChecked(settingOn(QStringLiteral("MapHeardMe"), true));
    m_heardMe->setToolTip(QStringLiteral(
        "The stations that heard my call on this band and mode (amber, larger): the reports\n"
        "they send to PSK Reporter, live from its feed (mqtt.pskreporter.info). They come some\n"
        "minutes after my transmission (the receivers send them in batches); only from now on,\n"
        "not the earlier ones. Needs my call (and my locator for the paths and distances)."));
    bar->addWidget(m_heardMe);
    for (QCheckBox* c : {m_paths, m_labels, m_terminator, m_dark, m_heardMe})
        c->setStyleSheet(text);
    m_status = new QLabel(this);
    m_status->setStyleSheet(text);
    bar->addWidget(m_status, 1);
    auto* homeBtn = new QPushButton(QStringLiteral("Home"), this);
    homeBtn->setFixedHeight(22);
    homeBtn->setFocusPolicy(Qt::NoFocus);
    homeBtn->setToolTip(QStringLiteral("The map back to my locator"));
    bar->addWidget(homeBtn);
    v->addLayout(bar);

    m_map = new MapView(this);
    m_map->setMinimumHeight(120);
    m_map->setHomeSpanDegrees(90.0);
    m_map->setMarkerDoubleClickEnabled(true);
    m_map->setPathsVisible(m_paths->isChecked());
    m_map->setDayNightTerminatorVisible(m_terminator->isChecked());
    m_map->setBasemapDarkEnabled(m_dark->isChecked());
    v->addWidget(m_map, 1);

    connect(homeBtn, &QPushButton::clicked, m_map, &MapView::resetToHome);
    connect(m_minutes, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        saveSettings();
        refresh();
    });
    connect(m_paths, &QCheckBox::toggled, this, [this](bool on) {
        m_map->setPathsVisible(on);
        saveSettings();
    });
    connect(m_labels, &QCheckBox::toggled, this, [this](bool) {
        saveSettings();
        refresh();
    });
    connect(m_terminator, &QCheckBox::toggled, this, [this](bool on) {
        m_map->setDayNightTerminatorVisible(on);
        saveSettings();
    });
    connect(m_dark, &QCheckBox::toggled, this, [this](bool on) {
        m_map->setBasemapDarkEnabled(on);
        saveSettings();
    });
    m_heard = new PskHeardMe(this);
    connect(m_heardMe, &QCheckBox::toggled, this, [this](bool on) {
        m_heard->setEnabled(on && isVisible());
        saveSettings();
        updateLegend();
        refresh();
    });
    connect(m_heard, &PskHeardMe::reportsChanged, this, [this] {
        if (isVisible())
            refresh();
    });
    connect(m_heard, &PskHeardMe::stateChanged, this, [this](const QString&) {
        if (isVisible())
            refresh();
    });
    connect(m_map, &MapView::markerClicked, this, [](const MapView::Marker& marker) {
        if (!marker.clickInfo.isEmpty())
            QToolTip::showText(QCursor::pos(), marker.clickInfo);
    });
    connect(m_map, &MapView::markerDoubleClicked, this, [this](const MapView::Marker& marker) {
        const QString call = m_callByInfo.value(marker.clickInfo);
        if (!call.isEmpty() && m_haveSource && m_source.call)
            m_source.call(call);
    });

    // The fading (and a station going out of the minutes) between decodes.
    m_fade = new QTimer(this);
    m_fade->setInterval(5000);
    connect(m_fade, &QTimer::timeout, this, [this] {
        if (isVisible())
            refresh();
    });
    m_fade->start();
}

FtxMapView::~FtxMapView() = default;

void FtxMapView::setSource(const Source& source)
{
    m_source = source;
    m_haveSource = static_cast<bool>(source.stations);
    updateLegend();
    refresh();
}

void FtxMapView::updateLegend()
{
    QVector<QPair<QString, QColor>> legend;
    legend = {{QStringLiteral("New country"), kindColor(FtxMapStation::NewCountry)},
              {QStringLiteral("New country on band"), kindColor(FtxMapStation::NewCountryBand)},
              {QStringLiteral("New call"), kindColor(FtxMapStation::NewCall)},
              {QStringLiteral("New call on band"), kindColor(FtxMapStation::NewCallBand)},
              {QStringLiteral("Worked"), kindColor(FtxMapStation::Worked)},
              {QStringLiteral("Calls me"), kindColor(FtxMapStation::ToMe)},
              {QStringLiteral("Other"), kindColor(FtxMapStation::Other)}};
    if (m_heardMe && m_heardMe->isChecked())
        legend.append({QStringLiteral("Heard me"), kHeardMeColor});
    m_map->setLegend(legend);
}

void FtxMapView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    // AetherSDR build 1164: the feed from the first show of the map on (one
    // connection for the program; it stays while the box is on).
    m_heard->setEnabled(m_heardMe->isChecked());
    refresh();
}

void FtxMapView::saveSettings()
{
    QScopedPointer<QSettings> st(openSettings());
    st->setValue(QStringLiteral("MapMinutes"), m_minutes->value());
    st->setValue(QStringLiteral("MapPaths"), m_paths->isChecked());
    st->setValue(QStringLiteral("MapCalls"), m_labels->isChecked());
    st->setValue(QStringLiteral("MapDayNight"), m_terminator->isChecked());
    st->setValue(QStringLiteral("MapDark"), m_dark->isChecked());
    st->setValue(QStringLiteral("MapHeardMe"), m_heardMe->isChecked());
}

void FtxMapView::refresh()
{
    if (!m_haveSource) {
        m_map->clearMarkers();
        m_status->clear();
        return;
    }
    // My place: the locator of the window (moved when it is edited).
    double hl = 0.0;
    double ho = 0.0;
    QString hlabel;
    if (m_source.home && m_source.home(hl, ho, hlabel)) {
        const bool moved = !m_homeSet || std::abs(hl - m_homeLat) > 1e-6
                           || std::abs(ho - m_homeLon) > 1e-6 || hlabel != m_homeLabel;
        if (moved) {
            const bool first = !m_homeSet;
            m_homeSet = true;
            m_homeLat = hl;
            m_homeLon = ho;
            m_homeLabel = hlabel;
            m_map->setHomePosition(hl, ho, hlabel);
            if (first)
                m_map->resetToHome();
        }
    }

    const int maxAge = m_minutes->value() * 60;
    const QVector<FtxMapStation> list = m_source.stations(maxAge);
    const bool miles = m_source.miles && m_source.miles();
    const bool labels = m_labels->isChecked();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QVector<MapView::Marker> markers;
    markers.reserve(list.size());
    m_callByInfo.clear();
    double farKm = -1.0;
    QString farCall;
    for (const FtxMapStation& s : list) {
        MapView::Marker m;
        m.lat = s.lat;
        m.lon = s.lon;
        m.label = labels ? s.call : QString();
        // Fading: full colour when just heard, a third of it at the end of
        // the minutes.
        const double age = std::clamp(static_cast<double>(s.last.secsTo(now)) / std::max(1, maxAge), 0.0, 1.0);
        QColor c = kindColor(s.kind);
        c.setAlpha(static_cast<int>(std::lround(255.0 - 170.0 * age)));
        m.color = c;
        m.pathEnabled = m_homeSet;
        QString card = QStringLiteral("<div style='white-space:nowrap;'><b>%1</b>").arg(s.call.toHtmlEscaped());
        if (!s.grid.isEmpty())
            card += QStringLiteral(" %1").arg(s.grid.toHtmlEscaped());
        if (!s.country.isEmpty())
            card += QStringLiteral("<br>%1").arg(s.country.toHtmlEscaped());
        QStringList facts;
        const QString d = distText(s.km, miles);
        if (!d.isEmpty())
            facts << d;
        if (s.az >= 0)
            facts << QStringLiteral("%1").arg(std::lround(s.az)) + QChar(0x00B0);
        facts << QStringLiteral("%1 dB").arg(s.snr);
        card += QStringLiteral("<br>") + facts.join(kDot);
        card += (QStringLiteral("<br>%1 UTC") + kDot + QStringLiteral("%2 Hz")).arg(s.last.toString(QStringLiteral("HH:mm:ss"))).arg(s.freq);
        if (!s.message.isEmpty())
            card += QStringLiteral("<br><tt>%1</tt>").arg(s.message.toHtmlEscaped());
        if (!s.exact)
            card += QStringLiteral("<br><i>no locator heard: the centre of its country</i>");
        card += QStringLiteral("<br><i>double click: call it</i></div>");
        m.tooltip = card;
        m.clickInfo = card;
        m_callByInfo.insert(card, s.call);
        markers.append(m);
        if (s.km > farKm) {
            farKm = s.km;
            farCall = s.call;
        }
    }
    // AetherSDR build 1164: the stations that heard me on this band and mode
    // (PSK Reporter), in the same minutes, amber and larger, a path from my place.
    int heardN = 0;
    double heardFarKm = -1.0;
    QString heardFarCall;
    if (m_heardMe->isChecked()) {
        m_heard->setCall(hlabel);
        const QString band = m_source.band ? m_source.band() : QString();
        const QString mode = m_source.mode ? m_source.mode() : QString();
        for (const PskHeardMe::Report& r : m_heard->reports(maxAge, band, mode)) {
            double lat = 0.0;
            double lon = 0.0;
            if (!gridToLatLon(r.rxGrid, lat, lon))
                continue;                // no locator: no place for it
            ++heardN;
            double km = -1.0;
            double az = -1.0;
            if (m_homeSet)
                greatCircle(m_homeLat, m_homeLon, lat, lon, km, az);
            if (km > heardFarKm) {
                heardFarKm = km;
                heardFarCall = r.rxCall;
            }
            MapView::Marker m;
            m.lat = lat;
            m.lon = lon;
            m.isMonitor = true;
            m.label = labels ? QStringLiteral("%1 %2").arg(r.rxCall).arg(r.snr) : QString();
            const double age = std::clamp(static_cast<double>(r.time.secsTo(now)) / std::max(1, maxAge), 0.0, 1.0);
            QColor c = kHeardMeColor;
            c.setAlpha(static_cast<int>(std::lround(255.0 - 170.0 * age)));
            m.color = c;
            m.pathEnabled = m_homeSet;
            QString card = QStringLiteral("<div style='white-space:nowrap;'><b>%1</b> %2")
                .arg(r.rxCall.toHtmlEscaped(), r.rxGrid.toHtmlEscaped());
            card += QStringLiteral("<br>heard me: %1 dB, %2, %3 MHz")
                .arg(r.snr).arg(r.mode.toHtmlEscaped()).arg(r.freqHz / 1e6, 0, 'f', 4);
            QStringList facts;
            const QString d = distText(km, miles);
            if (!d.isEmpty())
                facts << d;
            if (az >= 0)
                facts << QStringLiteral("%1").arg(std::lround(az)) + QChar(0x00B0);
            if (!facts.isEmpty())
                card += QStringLiteral("<br>") + facts.join(kDot);
            card += QStringLiteral("<br>%1 UTC (%2 min ago)").arg(r.time.toString(QStringLiteral("HH:mm")))
                .arg(std::max<qint64>(0, r.time.secsTo(now) / 60));
            card += QStringLiteral("<br><i>PSK Reporter</i></div>");
            m.tooltip = card;
            m.clickInfo = card;
            markers.append(m);
        }
    } else {
        m_heard->setEnabled(false);
    }
    m_map->setMarkers(markers);
    QString st = QStringLiteral("%1 station%2").arg(list.size()).arg(list.size() == 1 ? QString() : QStringLiteral("s"));
    if (farKm >= 0)
        st += kDot + QStringLiteral("farthest %1, %2").arg(farCall, distText(farKm, miles));
    if (m_heardMe->isChecked()) {
        const QString hs = m_heard->stateText();
        if (hs == QLatin1String("listening")) {
            st += kDot + QStringLiteral("heard by %1").arg(heardN);
            if (heardFarKm >= 0)
                st += QStringLiteral(" (farthest %1, %2)").arg(heardFarCall, distText(heardFarKm, miles));
        } else if (!hs.isEmpty()) {
            st += kDot + QStringLiteral("PSK Reporter: ") + hs;
        }
    }
    if (!m_homeSet)
        st += kDot + QStringLiteral("no locator of mine: no distances");
    m_status->setText(st);
}

}  // namespace FtxMap
