// The spots of the network: see SpotNet.h
#include "SpotNet.h"
#include <QTcpSocket>
#include <QTimer>
#include <QDateTime>
#include <QSettings>
#include <QDir>
#include <QUrl>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QXmlStreamReader>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QHash>
#include <QDebug>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <memory>
#include <tuple>
#ifdef Q_OS_WIN
#include <windows.h>
#include <winhttp.h>
#endif

static const int MAX_SPOTS = 1500;

SpotNet::Config::Config()
{
    for(int k = 0; k < KINDS; k++)
        color[k] = SpotNet::defaultColor(k);
}

const char *SpotNet::kindName(int kind)
{
    switch(kind)
    {
        case DX:   return "DX";
        case POTA: return "POTA";
        case SOTA: return "SOTA";
        case PSK:  return "PSK";
        default:   return "?";
    }
}

// the colours of SDROxide (SpotKind::default_color)
QColor SpotNet::defaultColor(int kind)
{
    switch(kind)
    {
        case DX:   return QColor(120, 220, 255);   // cyan
        case POTA: return QColor(120, 230, 140);   // green
        case SOTA: return QColor(255, 190, 90);    // amber
        case PSK:  return QColor(210, 150, 255);   // violet
        default:   return QColor(200, 200, 200);
    }
}

SpotNet::SpotNet(QObject *parent) : QObject(parent)
{
    reconnect = new QTimer(this);
    reconnect->setSingleShot(true);
    connect(reconnect, &QTimer::timeout, this, [this]() { if(cfg.cluster) clusterStart(); });
    loginTimer = new QTimer(this);
    loginTimer->setSingleShot(true);
    connect(loginTimer, &QTimer::timeout, this, [this]() {
        // some nodes show no login prompt: the call anyway
        if(!loggedIn && sock && sock->state() == QAbstractSocket::ConnectedState)
            sendLogin();
    });
    poll = new QTimer(this);
    poll->setInterval(1000);
    connect(poll, &QTimer::timeout, this, &SpotNet::onPoll);
    poll->start();
}

SpotNet::~SpotNet()
{
    clusterStop();
}

quint64 SpotNet::makeId(int kind, const QString &call, double hz)
{
    // FNV-1a over (kind, call, the 100 Hz bucket), as SDROxide
    quint64 h = 0xcbf29ce484222325ULL;
    auto mix = [&h](const QByteArray &b) {
        for(char c : b)
        {
            h ^= (quint8)c;
            h *= 0x100000001b3ULL;
        }
    };
    mix(QByteArray(1, (char)kind));
    mix(call.toLatin1());
    const qint64 bucket = qRound64(hz / 100.0);
    mix(QByteArray((const char *)&bucket, sizeof(bucket)));
    return h;
}

QString SpotNet::modeOf(const QString &comment)
{
    static const QStringList modes = { "FT8", "FT4", "FT2", "CW", "SSB", "USB", "LSB", "RTTY", "PSK", "PSK31",
                                       "PSK63", "JT65", "JT9", "FM", "AM", "SSTV", "OLIVIA", "MFSK", "JS8",
                                       "WSPR", "Q65", "FSK441", "MSK144", "DIGI", "DATA", "VARAC" };
    for(const QString &t : comment.split(' ', Qt::SkipEmptyParts))
    {
        QString u = t.toUpper();
        u.remove(QRegularExpression("[^A-Z0-9]"));
        if(modes.contains(u))
            return u;
    }
    return QString();
}

// ---- the settings ----------------------------------------------------------------------------------

void SpotNet::loadSettings()
{
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    st.beginGroup("Spots");
    Config c;
    c.cluster = st.value("Cluster", false).toBool();
    c.host = st.value("ClusterHost", c.host).toString();
    c.port = st.value("ClusterPort", c.port).toInt();
    c.login = st.value("ClusterLogin", "").toString();
    c.commands = st.value("ClusterCommands", QStringList()).toStringList();
    c.pota = st.value("Pota", false).toBool();
    c.sota = st.value("Sota", false).toBool();
    c.psk = st.value("Psk", false).toBool();
    c.maxAgeMin = qBound(1, st.value("MaxAgeMin", 15).toInt(), 240);
    c.show = st.value("Show", true).toBool();
    c.size = qBound(0, st.value("Size", 1).toInt(), 2);
    c.lanes = qBound(1, st.value("Lanes", 5).toInt(), 10);
    c.setMode = st.value("SetMode", true).toBool();
    for(int k = 0; k < KINDS; k++)
    {
        const QColor col(st.value(QString("Color%1").arg(kindName(k)), defaultColor(k).name()).toString());
        c.color[k] = col.isValid() ? col : defaultColor(k);
    }
    st.endGroup();
    setConfig(c);
}

void SpotNet::saveSettings() const
{
    QSettings st(QDir::homePath() + "/MicronSDR/Options.ini", QSettings::IniFormat);
    st.beginGroup("Spots");
    st.setValue("Cluster", cfg.cluster);
    st.setValue("ClusterHost", cfg.host);
    st.setValue("ClusterPort", cfg.port);
    st.setValue("ClusterLogin", cfg.login);
    st.setValue("ClusterCommands", cfg.commands);
    st.setValue("Pota", cfg.pota);
    st.setValue("Sota", cfg.sota);
    st.setValue("Psk", cfg.psk);
    st.setValue("MaxAgeMin", cfg.maxAgeMin);
    st.setValue("Show", cfg.show);
    st.setValue("Size", cfg.size);
    st.setValue("Lanes", cfg.lanes);
    st.setValue("SetMode", cfg.setMode);
    for(int k = 0; k < KINDS; k++)
        st.setValue(QString("Color%1").arg(kindName(k)), cfg.color[k].name());
    st.endGroup();
}

void SpotNet::setConfig(const Config &c)
{
    const bool clChanged = c.cluster != cfg.cluster || c.host != cfg.host || c.port != cfg.port ||
                           c.login != cfg.login || c.commands != cfg.commands;
    const Config old = cfg;
    cfg = c;
    if(clChanged || (cfg.cluster && !sock))
    {
        clusterStop();
        if(cfg.cluster)
            clusterStart();
        else
        {
            replaceKind(DX, QVector<Spot>());
            clStatus = "DX cluster: off";
        }
    }
    // a feed switched on: now; off: its spots out
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if(cfg.pota && !old.pota) nextPota = now;
    if(cfg.sota && !old.sota) nextSota = now;
    if(cfg.psk && !old.psk) nextPsk = now;
    if(!cfg.pota) { replaceKind(POTA, QVector<Spot>()); feedNote[POTA].clear(); }
    if(!cfg.sota) { replaceKind(SOTA, QVector<Spot>()); feedNote[SOTA].clear(); }
    if(!cfg.psk)  { replaceKind(PSK, QVector<Spot>());  feedNote[PSK].clear(); }
    setStatus();
    emit spotsChanged();
}

void SpotNet::setDialHz(double hz)
{
    dialHz = hz;
}

QVector<SpotNet::Spot> SpotNet::spots() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch(), maxAge = cfg.maxAgeMin * 60000LL;
    QVector<Spot> out;
    out.reserve(list.size());
    for(const Spot &s : list)
        if(now - s.tMs <= maxAge)
            out << s;
    return out;
}

void SpotNet::merge(const Spot &s)
{
    for(Spot &x : list)
        if(x.id == s.id)
        {
            x = s;
            return;
        }
    list << s;
}

void SpotNet::replaceKind(int kind, const QVector<Spot> &s)
{
    QVector<Spot> keep;
    for(const Spot &x : list)
        if(x.kind != kind)
            keep << x;
    list = keep;
    for(const Spot &x : s)
        merge(x);
    expire();
}

void SpotNet::expire()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch(), maxAge = cfg.maxAgeMin * 60000LL;
    QVector<Spot> keep;
    for(const Spot &x : list)
        if(now - x.tMs <= maxAge)
            keep << x;
    if(keep.size() > MAX_SPOTS)
        keep = keep.mid(keep.size() - MAX_SPOTS);
    list = keep;
}

void SpotNet::setStatus()
{
    QStringList f;
    const bool on[KINDS] = { false, cfg.pota, cfg.sota, cfg.psk };
    for(int k = POTA; k < KINDS; k++)
    {
        if(!on[k])
            continue;
        int n = 0;
        for(const Spot &s : list)
            n += (s.kind == k);
        f << QString("%1 %2%3").arg(kindName(k)).arg(n).arg(feedNote[k].isEmpty() ? QString() : " (" + feedNote[k] + ")");
    }
    fdStatus = f.isEmpty() ? QString("Feeds: off") : f.join(",  ");
    emit status(clStatus, fdStatus);
}

// ---- the DX cluster --------------------------------------------------------------------------------

void SpotNet::clusterStart()
{
    clusterStop();
    sock = new QTcpSocket(this);
    loggedIn = false;
    rxBuf.clear();
    connect(sock, &QTcpSocket::connected, this, [this]() {
        clStatus = QString("DX cluster: connected to %1:%2").arg(cfg.host).arg(cfg.port);
        if((cfg.login.trimmed().isEmpty() ? myCall : cfg.login.trimmed()).isEmpty())
            clStatus += " - no callsign to log in with (Login or my call)";
        loginTimer->start(2000);
        setStatus();
    });
    connect(sock, &QTcpSocket::readyRead, this, &SpotNet::onClusterData);
    connect(sock, &QTcpSocket::disconnected, this, [this]() {
        clStatus = "DX cluster: disconnected - again in 30 s";
        setStatus();
        if(cfg.cluster)
            reconnect->start(30000);
    });
    connect(sock, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if(!sock)
            return;
        clStatus = QString("DX cluster: %1 - again in 30 s").arg(sock->errorString());
        setStatus();
        if(cfg.cluster && sock->state() != QAbstractSocket::ConnectedState)
            reconnect->start(30000);
    });
    clStatus = QString("DX cluster: connecting to %1:%2 ...").arg(cfg.host).arg(cfg.port);
    setStatus();
    sock->connectToHost(cfg.host.trimmed(), (quint16)cfg.port);
}

void SpotNet::clusterStop()
{
    reconnect->stop();
    loginTimer->stop();
    if(sock)
    {
        sock->disconnect(this);
        if(sock->state() == QAbstractSocket::ConnectedState)
        {
            sock->write("bye\r\n");
            sock->flush();
        }
        sock->abort();
        sock->deleteLater();
        sock = nullptr;
    }
    loggedIn = false;
}

bool SpotNet::wantsLogin(const QString &s)
{
    const QString l = s.toLower();
    return l.contains("login") || l.contains("enter your call") || l.contains("please enter") ||
           l.contains("callsign") || l.trimmed().endsWith("call:");
}

void SpotNet::sendLogin()
{
    loggedIn = true;
    loginTimer->stop();
    const QString call = cfg.login.trimmed().isEmpty() ? myCall : cfg.login.trimmed();
    if(call.isEmpty() || !sock)
        return;
    sock->write((call + "\r\n").toLatin1());
    for(const QString &c : cfg.commands)
        if(!c.trimmed().isEmpty())
            sock->write((c.trimmed() + "\r\n").toLatin1());
    sock->flush();
    clStatus = QString("DX cluster: %1:%2 as %3").arg(cfg.host).arg(cfg.port).arg(call);
    setStatus();
}

void SpotNet::onClusterData()
{
    if(!sock)
        return;
    rxBuf += sock->readAll();
    bool changed = false;
    int pos;
    while((pos = rxBuf.indexOf('\n')) >= 0)
    {
        const QString line = QString::fromLatin1(rxBuf.left(pos)).trimmed();
        rxBuf.remove(0, pos + 1);
        if(!loggedIn && wantsLogin(line))
        {
            sendLogin();
            continue;
        }
        bool ok = false;
        const Spot s = parseDxLine(line, QDateTime::currentMSecsSinceEpoch(), &ok);
        if(ok)
        {
            merge(s);
            changed = true;
        }
    }
    // a prompt without its end of line ("login: ")
    if(!loggedIn && wantsLogin(QString::fromLatin1(rxBuf)))
    {
        sendLogin();
        rxBuf.clear();
    }
    if(rxBuf.size() > 65536)
        rxBuf.clear();
    if(changed)
    {
        expire();
        emit spotsChanged();
    }
}

// "DX de W3LPL:     14025.0  K1ABC        CW 25 dB 28 WPM CQ      1230Z"
SpotNet::Spot SpotNet::parseDxLine(const QString &lineIn, qint64 nowMs, bool *ok)
{
    *ok = false;
    Spot s;
    QString line;
    for(QChar c : lineIn)
        line += (c.unicode() < 32 || c == QChar(0xFFFD)) ? QChar(' ') : c;
    line = line.trimmed();
    if(!line.startsWith("DX de ", Qt::CaseInsensitive))
        return s;
    const QString rest = line.mid(6);
    const int colon = rest.indexOf(':');
    if(colon < 0)
        return s;
    s.spotter = rest.left(colon).trimmed().toUpper();
    QStringList t = rest.mid(colon + 1).split(' ', Qt::SkipEmptyParts);
    if(t.size() < 2)
        return s;
    bool fok = false;
    const double khz = t[0].toDouble(&fok);
    if(!fok || khz < 1.0 || khz > 1500000.0)
        return s;
    s.call = t[1].toUpper();
    t = t.mid(2);
    static const QRegularExpression timeRe("^\\d{4}Z$");
    if(!t.isEmpty() && timeRe.match(t.last()).hasMatch())
        t.removeLast();
    s.comment = t.join(' ');
    s.mode = modeOf(s.comment);
    s.kind = DX;
    s.hz = khz * 1000.0;
    s.tMs = nowMs;
    s.id = makeId(DX, s.call, s.hz);
    *ok = !s.call.isEmpty();
    return s;
}

// ---- the HTTP feeds --------------------------------------------------------------------------------

#ifdef Q_OS_WIN
static bool winHttpsGet(const QString &host, const QString &path, QByteArray &ans, QString &err)
{
    bool ok = false;
    HINTERNET ses = WinHttpOpen(L"MicronSDR/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET con = ses ? WinHttpConnect(ses, (LPCWSTR)host.utf16(), INTERNET_DEFAULT_HTTPS_PORT, 0) : 0;
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", (LPCWSTR)path.utf16(), 0, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : 0;
    if(req)
    {
        WinHttpSetTimeouts(req, 15000, 15000, 20000, 60000);
        if(WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
           && WinHttpReceiveResponse(req, 0))
        {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &code, &sz, WINHTTP_NO_HEADER_INDEX);
            DWORD avail = 0;
            while(WinHttpQueryDataAvailable(req, &avail) && avail > 0)
            {
                QByteArray b((int)avail, 0);
                DWORD got = 0;
                if(!WinHttpReadData(req, b.data(), avail, &got))
                    break;
                ans += b.left((int)got);
            }
            ok = (code == 200);
            if(!ok)
                err = QString("HTTP %1").arg(code);
        }
    }
    if(!ok && err.isEmpty())
        err = QString("no connection to %1 (WinHTTP error %2)").arg(host).arg(GetLastError());
    if(req)
        WinHttpCloseHandle(req);
    if(con)
        WinHttpCloseHandle(con);
    if(ses)
        WinHttpCloseHandle(ses);
    return ok;
}
#endif

void SpotNet::httpsGet(const QString &url, std::function<void(bool, QByteArray, QString)> done)
{
#ifdef Q_OS_WIN
    const QUrl u(url);
    const QString host = u.host(), path = u.path(QUrl::FullyEncoded) + (u.hasQuery() ? "?" + u.query(QUrl::FullyEncoded) : QString());
    QFutureWatcher<void> *w = new QFutureWatcher<void>(this);
    auto res = std::make_shared<std::tuple<bool, QByteArray, QString>>();
    connect(w, &QFutureWatcher<void>::finished, this, [w, res, done]() {
        w->deleteLater();
        done(std::get<0>(*res), std::get<1>(*res), std::get<2>(*res));
    });
    w->setFuture(QtConcurrent::run([host, path, res]() {
        QByteArray a;
        QString e;
        const bool ok = winHttpsGet(host, path, a, e);
        *res = std::make_tuple(ok, a, e);
    }));
#else
    if(!nam)
        nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, "MicronSDR/1.0");
    QNetworkReply *r = nam->get(req);
    connect(r, &QNetworkReply::finished, this, [r, done]() {
        r->deleteLater();
        if(r->error() != QNetworkReply::NoError)
            done(false, QByteArray(), r->errorString());
        else
            done(true, r->readAll(), QString());
    });
#endif
}

// the amateur band of a frequency (PSK Reporter: the reports of that band), else +-100 kHz
static void bandEdges(double hz, double &lo, double &hi)
{
    static const double b[][2] = { { 1.8e6, 2.0e6 }, { 3.5e6, 4.0e6 }, { 5.25e6, 5.45e6 }, { 7.0e6, 7.3e6 },
                                   { 10.1e6, 10.15e6 }, { 14.0e6, 14.35e6 }, { 18.068e6, 18.168e6 },
                                   { 21.0e6, 21.45e6 }, { 24.89e6, 24.99e6 }, { 28.0e6, 29.7e6 },
                                   { 50.0e6, 54.0e6 }, { 144.0e6, 148.0e6 } };
    for(const auto &e : b)
        if(hz >= e[0] && hz <= e[1])
        {
            lo = e[0];
            hi = e[1];
            return;
        }
    lo = qMax(0.0, hz - 100000.0);
    hi = hz + 100000.0;
}

void SpotNet::onPoll()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if(cfg.pota && now >= nextPota && !busy[POTA])
    {
        nextPota = now + qMax(30, cfg.potaSec) * 1000LL;
        fetch(POTA, "https://api.pota.app/spot/activator");
    }
    if(cfg.sota && now >= nextSota && !busy[SOTA])
    {
        nextSota = now + qMax(30, cfg.sotaSec) * 1000LL;
        fetch(SOTA, "https://api-db2.sota.org.uk/api/spots/50/all");
    }
    // PSK Reporter: not more often than every 5 min (its request), at once on another band
    double lo = 0, hi = 0, plo = 0, phi = 0;
    bandEdges(dialHz, lo, hi);
    bandEdges(pskDial, plo, phi);
    if(cfg.psk && dialHz > 0 && !busy[PSK] && (now >= nextPsk || (lo != plo && now >= nextPsk - qMax(300, cfg.pskSec) * 1000LL + 60000)))
    {
        nextPsk = now + qMax(300, cfg.pskSec) * 1000LL;
        pskDial = dialHz;
        fetch(PSK, QString("https://retrieve.pskreporter.info/query?flowStartSeconds=-900&rronly=1&frange=%1-%2&appcontact=%3")
                   .arg((qint64)lo).arg((qint64)hi).arg(QString(QUrl::toPercentEncoding(myCall.isEmpty() ? QString("MicronSDR") : myCall))));
    }
    // once a minute: the old ones out
    static qint64 lastExpire = 0;
    if(now - lastExpire > 60000)
    {
        lastExpire = now;
        const int n = list.size();
        expire();
        if(list.size() != n)
        {
            setStatus();
            emit spotsChanged();
        }
    }
}

void SpotNet::fetch(int kind, const QString &url)
{
    busy[kind] = true;
    feedNote[kind] = "loading";
    setStatus();
    httpsGet(url, [this, kind](bool ok, QByteArray body, QString err) {
        busy[kind] = false;
        const bool on = (kind == POTA && cfg.pota) || (kind == SOTA && cfg.sota) || (kind == PSK && cfg.psk);
        if(!on)
            return;
        if(!ok)
        {
            feedNote[kind] = err;
            qWarning().noquote() << "Spots:" << kindName(kind) << err;
            setStatus();
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QVector<Spot> s = kind == POTA ? parsePota(body, now) : kind == SOTA ? parseSota(body, now) : parsePsk(body, now);
        feedNote[kind].clear();
        replaceKind(kind, s);
        setStatus();
        emit spotsChanged();
    });
}

static double jsonNum(const QJsonValue &v)
{
    if(v.isDouble())
        return v.toDouble();
    bool ok = false;
    const double d = v.toString().trimmed().toDouble(&ok);
    return ok ? d : 0.0;
}

static QString jsonStr(const QJsonObject &o, const char *k)
{
    return o.value(k).toString().trimmed();
}

QVector<SpotNet::Spot> SpotNet::parsePota(const QByteArray &body, qint64 nowMs)
{
    QVector<Spot> out;
    const QJsonArray arr = QJsonDocument::fromJson(body).array();
    for(const QJsonValue &v : arr)
    {
        const QJsonObject o = v.toObject();
        const double khz = jsonNum(o.value("frequency"));       // kHz, "14074"
        const QString call = jsonStr(o, "activator").toUpper();
        if(khz <= 0 || call.isEmpty())
            continue;
        Spot s;
        s.kind = POTA;
        s.hz = khz * 1000.0;
        s.call = call;
        s.ref = jsonStr(o, "reference");
        QString park = jsonStr(o, "name");
        if(park.isEmpty())
            park = jsonStr(o, "parkName");
        const QString loc = jsonStr(o, "locationDesc");
        s.comment = loc.isEmpty() ? park : QString("%1 (%2)").arg(park, loc);
        s.grid = jsonStr(o, "grid6").isEmpty() ? jsonStr(o, "grid4") : jsonStr(o, "grid6");
        s.spotter = jsonStr(o, "spotter").toUpper();
        s.mode = jsonStr(o, "mode").toUpper();
        s.tMs = nowMs;
        s.id = makeId(POTA, s.call, s.hz);
        out << s;
    }
    return out;
}

QVector<SpotNet::Spot> SpotNet::parseSota(const QByteArray &body, qint64 nowMs)
{
    QVector<Spot> out;
    const QJsonArray arr = QJsonDocument::fromJson(body).array();
    for(const QJsonValue &v : arr)
    {
        const QJsonObject o = v.toObject();
        const double mhz = jsonNum(o.value("frequency"));       // MHz, "14.062"
        const QString call = jsonStr(o, "activatorCallsign").toUpper();
        if(mhz <= 0 || call.isEmpty())
            continue;
        Spot s;
        s.kind = SOTA;
        s.hz = mhz * 1e6;
        s.call = call;
        s.ref = jsonStr(o, "summitCode");
        const QString det = jsonStr(o, "summitDetails");
        s.comment = det.isEmpty() ? s.ref : det;
        const QString c = jsonStr(o, "comments");
        if(!c.isEmpty())
            s.comment += " - " + c;
        s.spotter = jsonStr(o, "callsign").toUpper();
        s.mode = jsonStr(o, "mode").toUpper();
        s.tMs = nowMs;
        s.id = makeId(SOTA, s.call, s.hz);
        out << s;
    }
    return out;
}

QVector<SpotNet::Spot> SpotNet::parsePsk(const QByteArray &body, qint64 nowMs)
{
    // the strongest report of each station (call, 100 Hz)
    QVector<Spot> out;
    QHash<quint64, int> at;
    QXmlStreamReader x(body);
    while(!x.atEnd())
    {
        if(x.readNext() != QXmlStreamReader::StartElement || x.name() != QLatin1String("receptionReport"))
            continue;
        const QXmlStreamAttributes a = x.attributes();
        const double hz = a.value("frequency").toString().toDouble();
        const QString call = a.value("senderCallsign").toString().trimmed().toUpper();
        if(hz <= 0 || call.isEmpty())
            continue;
        Spot s;
        s.kind = PSK;
        s.hz = hz;
        s.call = call;
        s.grid = a.value("senderLocator").toString().trimmed().toUpper();
        s.spotter = a.value("receiverCallsign").toString().trimmed().toUpper();
        s.mode = a.value("mode").toString().trimmed().toUpper();
        bool ok = false;
        const int snr = a.value("sNR").toString().toInt(&ok);
        s.snr = ok ? snr : -999;
        const qint64 ts = a.value("flowStartSeconds").toString().toLongLong();
        s.tMs = ts > 0 ? qMin(nowMs, ts * 1000LL) : nowMs;
        s.id = makeId(PSK, s.call, s.hz);
        auto it = at.find(s.id);
        if(it == at.end())
        {
            at.insert(s.id, out.size());
            out << s;
        }
        else if(s.snr > out[it.value()].snr)
        {
            if(s.grid.isEmpty())
                s.grid = out[it.value()].grid;      // the locator of the other report
            out[it.value()] = s;
        }
        else if(s.tMs > out[it.value()].tMs)
            out[it.value()].tMs = s.tMs;
    }
    return out;
}
