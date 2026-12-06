// see RemoteDialog.h
#include "RemoteDialog.h"
#include <QUdpSocket>
#include <QNetworkInterface>
#include <QNetworkDatagram>
#include <QTreeWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QSettings>
#include <QCheckBox>
#include <QDir>
#include <QDateTime>
#include <QDebug>
#include <QtConcurrent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QElapsedTimer>
#include "SdrPlugin/MicronTrx/RemoteLink.h"
#include "Theme.h"

static const int DEFAULT_PORT = 50001;


static QSettings *remoteIni()
{
    static QSettings s(QDir::homePath() + "/MicronSDR/Remote.ini", QSettings::IniFormat);
    return &s;
}

RemoteDialog::RemoteDialog(QWidget *parent) : QDialog(parent)
{
    setObjectName("RemoteDialog");
    setWindowTitle(tr("Remote transceiver"));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    // v389: the theme (styles/remotedialog.qss over controls.qss of the whole program)
    setStyleSheet(Theme::styleSheet(":/styles/remotedialog.qss"));
    setFixedSize(900, 404);

    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(10, 10, 10, 10);
    v->setSpacing(6);
    status = new QLabel(tr("Looking for micron-server on this computer and in the local network..."));
    v->addWidget(status);

    list = new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setAllColumnsShowFocus(true);
    list->setAlternatingRowColors(true);
    list->setUniformRowHeights(true);
    list->setHeaderLabels({ tr("Station"), tr("Location"), tr("Transceiver"), tr("Antenna"), tr("Address"),
                            tr("State"), tr("Ping") });
    QHeaderView *h = list->header();
    h->setSectionsMovable(false);
    h->setStretchLastSection(false);
    h->setSectionResizeMode(QHeaderView::Fixed);
    h->setSectionResizeMode(1, QHeaderView::Stretch);
    const int widths[7] = { 170, 0, 105, 120, 145, 115, 55 };
    for(int i = 0; i < 7; i++)
        if(widths[i])
            list->setColumnWidth(i, widths[i]);
    v->addWidget(list, 1);

    details = new QLabel;
    details->setObjectName("rdDetails");
    details->setWordWrap(true);
    details->setFixedHeight(34);
    v->addWidget(details);

    QGridLayout *g = new QGridLayout;
    g->setHorizontalSpacing(10);
    g->addWidget(new QLabel(tr("Address")), 0, 0);
    addr = new QLineEdit(remoteIni()->value("lastAddress").toString());
    addr->setPlaceholderText(tr("192.168.1.50 or host:50001; the internet: micronsdr.com/CALLSIGN"));
    g->addWidget(addr, 0, 1);
    g->addWidget(new QLabel(tr("Password")), 1, 0);
    pass = new QLineEdit(remoteIni()->value("password").toString());
    pass->setEchoMode(QLineEdit::Password);
    pass->setPlaceholderText(tr("the listening password (receiver only) or the master password (receiver and "
                                "transmitter); empty when the server has none"));
    g->addWidget(pass, 1, 1);
    v->addLayout(g);

    QHBoxLayout *b = new QHBoxLayout;
    b->addStretch(1);
    btnStart = new QPushButton(tr("Start"));
    btnStart->setObjectName("rdStart");
    btnStart->setDefault(true);
    QPushButton *cancel = new QPushButton(tr("Cancel"));
    b->addWidget(btnStart);
    b->addSpacing(8);
    b->addWidget(cancel);
    v->addLayout(b);

    connect(list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it, QTreeWidgetItem *) { onItem(it); });
    connect(list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it, int) { onItem(it); onStart(); });
    connect(btnStart, &QPushButton::clicked, this, &RemoteDialog::onStart);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    udp = new QUdpSocket(this);
    if(!udp->bind(QHostAddress(QHostAddress::AnyIPv4), 0))
        status->setText(tr("UDP: %1 - enter the address by hand").arg(udp->errorString()));
    connect(udp, &QUdpSocket::readyRead, this, &RemoteDialog::readReplies);
    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &RemoteDialog::probe);
    timer->start(1500);
    QTimer::singleShot(0, this, &RemoteDialog::probe);
    relayWatch = new QFutureWatcher<RelayReply>(this);
    connect(relayWatch, &QFutureWatcher<RelayReply>::finished, this, [this]() { relayAnswer(relayWatch->result()); });
    // the relay whose stations are listed: the one used last, micronsdr.com by default (v404: a new
    // computer listed only the servers of the local network until micronsdr.com was entered by hand)
    relayHost = remoteIni()->value("relay", QStringLiteral("micronsdr.com")).toString();
    if(!relayHost.isEmpty())
        fetchRelay(relayHost, false);
}

// the stations of a relay (micronsdr.com): its /_stations.json over HTTPS, in a worker thread
void RemoteDialog::fetchRelay(const QString &relay, bool asked)
{
    if(relayWatch->isRunning())
    {
        if(asked)
            relayAsked = relay;         // the answer on its way counts as asked
        return;
    }
    relayMs = QDateTime::currentMSecsSinceEpoch();
    if(asked)
        status->setText(tr("Asking %1 for its stations...").arg(relay));
    relayWatch->setFuture(QtConcurrent::run([relay, asked]() {
        RelayReply r;
        r.host = relay;
        r.asked = asked;
        QElapsedTimer t;
        t.start();
        r.ok = RemoteLink::httpsGet(relay, "/_stations.json", &r.body, &r.err, 6000);
        r.ms = (int)t.elapsed();
        return r;
    }));
}

void RemoteDialog::relayAnswer(const RelayReply &r0)
{
    RelayReply r = r0;
    if(!relayAsked.isEmpty())
    {
        if(relayAsked == r.host)
            r.asked = true;
        else
        {
            const QString again = relayAsked;       // another address was asked: ask it now
            relayAsked.clear();
            fetchRelay(again, true);
            return;
        }
        relayAsked.clear();
    }
    QJsonDocument doc;
    if(r.ok)
        doc = QJsonDocument::fromJson(r.body);
    if(!r.ok || !doc.isObject() || !doc.object().contains("stations"))
    {
        if(r.asked)
        {
            // not a relay: the address is a server itself
            qDebug().noquote() << "Remote:" << r.host << "is not a relay (" + r.err + "): connecting";
            QString h;
            int p;
            if(parseAddress(addr->text(), &h, &p))
            {
                selHost = h;
                selPort = p;
                remoteIni()->setValue("lastAddress", addr->text().trimmed());
                remoteIni()->setValue("password", pass->text());
                accept();
            }
        }
        else
            qDebug().noquote() << "Remote: the relay" << r.host << "-" << (r.ok ? QString("a bad answer") : r.err);
        return;
    }
    if(r.host != relayHost)
    {
        relayHost = r.host;
        remoteIni()->setValue("relay", relayHost);
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QStringList seen;
    for(const QJsonValue &v : doc.object().value("stations").toArray())
    {
        const QJsonObject o = v.toObject();
        const QString call = o.value("call").toString();
        if(call.isEmpty())
            continue;
        const QString key = "relay:" + r.host + "/" + call;
        seen << key;
        Server &s = servers[key];
        s.relay = r.host;
        s.host = "wss://" + r.host + "/" + call;
        s.port = 443;
        s.addresses = QStringList{ r.host + "/" + call };
        QMap<QString, QString> kv;
        const QJsonObject info = o.value("info").toObject();
        for(auto it = info.begin(); it != info.end(); ++it)
            kv[it.key()] = it.value().toString();
        if(kv.value("callsign").isEmpty())
            kv["callsign"] = call;
        if(!kv.contains("device"))
            kv["device"] = "connected";
        s.kv = kv;
        s.pingMs = r.ms;
        s.seenMs = now;
        if(!s.item)
        {
            s.item = new QTreeWidgetItem(list);
            s.item->setData(0, Qt::UserRole, key);
        }
        updateItem(s);
        if(list->currentItem() == s.item)
            onItem(s.item);
    }
    // the stations of this relay gone offline
    for(auto it = servers.begin(); it != servers.end();)
        if(it->relay == r.host && !seen.contains(it.key()))
        {
            delete it->item;
            it = servers.erase(it);
        }
        else
            ++it;
    if(r.asked)
    {
        status->setText(seen.isEmpty() ? tr("%1: no station is online now").arg(r.host)
                                       : tr("%1: %2 station(s) online - choose one and press Start").arg(r.host).arg(seen.size()));
        addr->clear();
        addr->setFocus();
    }
}

QString RemoteDialog::password() const
{
    return pass->text();
}

bool RemoteDialog::parseAddress(const QString &text, QString *host, int *port)
{
    QString t = text.trimmed();
    QString scheme;
    for(const char *sc : { "https://", "wss://", "http://", "ws://" })
        if(t.startsWith(sc, Qt::CaseInsensitive))
        {
            scheme = QString(sc).toLower();
            t = t.mid(scheme.size());
            break;
        }
    while(t.endsWith('/'))
        t.chop(1);
    if(t.isEmpty())
        return false;
    // a station at the relay (the internet): micronsdr.com/N7DDC, https://micronsdr.com/N7DDC/ -
    // RemoteLink takes it as a URL (wss://, port 443)
    const int sl = t.indexOf('/');
    if(sl > 0 || scheme == "https://" || scheme == "wss://")
    {
        const bool tls = scheme != "http://" && scheme != "ws://";
        QString hp = sl > 0 ? t.left(sl) : t;
        const QString path = sl > 0 ? t.mid(sl) : QString();
        *port = tls ? 443 : 80;
        const int c = hp.lastIndexOf(':');
        if(c > 0)
        {
            bool ok = false;
            const int p = hp.mid(c + 1).toInt(&ok);
            if(!ok || p <= 0 || p > 65535)
                return false;
            *port = p;
            hp = hp.left(c);
        }
        *host = (tls ? "wss://" : "ws://") + hp + path;
        return true;
    }
    *port = DEFAULT_PORT;
    const int c = t.lastIndexOf(':');
    if(c > 0 && t.indexOf(':') == c)
    {
        bool ok = false;
        const int p = t.mid(c + 1).toInt(&ok);
        if(!ok || p <= 0 || p > 65535)
            return false;
        *port = p;
        t = t.left(c);
    }
    *host = t;
    return true;
}

// the request to every place a server may be: this computer, the broadcast of every network,
// the address typed (a server outside the local network answers too when the UDP gets there)
void RemoteDialog::probe()
{
    const QByteArray q = "MICRON_DISCOVER";
    QList<int> ports = { DEFAULT_PORT };
    QString h;
    int p;
    if(parseAddress(addr->text(), &h, &p) && !h.contains("://") && !ports.contains(p))
        ports << p;
    probeMs = QDateTime::currentMSecsSinceEpoch();
    for(int port : ports)
    {
        udp->writeDatagram(q, QHostAddress::LocalHost, (quint16)port);
        udp->writeDatagram(q, QHostAddress::Broadcast, (quint16)port);
        for(const QNetworkInterface &ni : QNetworkInterface::allInterfaces())
        {
            if(!(ni.flags() & QNetworkInterface::IsUp) || !(ni.flags() & QNetworkInterface::CanBroadcast))
                continue;
            for(const QNetworkAddressEntry &e : ni.addressEntries())
                if(e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.broadcast().isNull())
                    udp->writeDatagram(q, e.broadcast(), (quint16)port);
        }
    }
    if(parseAddress(addr->text(), &h, &p))
    {
        QHostAddress a;
        if(a.setAddress(h))
            udp->writeDatagram(q, a, (quint16)p);
    }
    // the relay's stations again every 15 s
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if(!relayHost.isEmpty() && now - relayMs > 15000)
        fetchRelay(relayHost, false);
    // the servers silent for 6 s: gone (the relay's: when its list leaves them out, or no list
    // for 40 s)
    for(auto it = servers.begin(); it != servers.end();)
    {
        if(now - it->seenMs > (it->relay.isEmpty() ? 6000 : 40000))
        {
            delete it->item;
            it = servers.erase(it);
        }
        else
            ++it;
    }
    if(servers.isEmpty())
        status->setText(tr("Looking for micron-server on this computer and in the local network... "
                           "(none found yet: is it running? A server elsewhere: enter its address)"));
    else
        status->setText(tr("Servers found: %1. Choose one and press Start.").arg(servers.size()));
}

void RemoteDialog::readReplies()
{
    while(udp->hasPendingDatagrams())
    {
        const QNetworkDatagram d = udp->receiveDatagram(4096);
        const QString text = QString::fromUtf8(d.data());
        if(!text.startsWith("MICRON_SERVER"))
            continue;
        QMap<QString, QString> kv;
        for(const QString &line : text.split('\n'))
        {
            const int eq = line.indexOf('=');
            if(eq > 0)
                kv[line.left(eq).trimmed().toLower()] = line.mid(eq + 1).trimmed();
        }
        QHostAddress ha = d.senderAddress();
        bool ok4 = false;
        const quint32 v4 = ha.toIPv4Address(&ok4);
        QString host = ok4 ? QHostAddress(v4).toString() : ha.toString();
        if(host == "127.0.0.1")
            host = "localhost";
        const int port = kv.value("port", QString::number(DEFAULT_PORT)).toInt();
        // one server answers from every address it has (and to every broadcast): one line, the
        // address of this computer first
        const QString key = kv.value("id").isEmpty() ? host + ":" + QString::number(port) : kv.value("id");
        Server &s = servers[key];
        if(!s.addresses.contains(host))
            s.addresses << host;
        if(s.host.isEmpty() || host == "localhost")
            s.host = host;
        s.port = port;
        s.kv = kv;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const int ping = (int)(now - probeMs);
        s.pingMs = (now - s.seenMs > 1000 || s.pingMs < 0) ? ping : qMin(s.pingMs, ping);
        s.seenMs = now;
        if(!s.item)
        {
            s.item = new QTreeWidgetItem(list);
            s.item->setData(0, Qt::UserRole, key);
            qDebug().noquote() << "Remote: found" << host + ":" + QString::number(port) << kv.value("name")
                               << kv.value("callsign");
            if(list->topLevelItemCount() == 1)
                list->setCurrentItem(s.item);
        }
        updateItem(s);
        if(list->currentItem() == s.item)
            onItem(s.item);
    }
}

void RemoteDialog::updateItem(Server &s)
{
    const QMap<QString, QString> &k = s.kv;
    QString station = k.value("name");
    if(!k.value("callsign").isEmpty())
        station = k.value("callsign") + (station.isEmpty() ? QString() : "  " + station);
    QStringList loc;
    for(const char *f : { "country", "city", "locator" })
        if(!k.value(f).isEmpty())
            loc << k.value(f);
    QString state;
    QColor stateColor = Theme::qcolor("color.remote.state.free");     // v389: the theme
    if(k.value("device") != "connected")
    {
        state = tr("transceiver OFF");
        stateColor = Theme::qcolor("color.remote.state.off");
    }
    else if(k.value("transmitting") == "yes")
    {
        state = tr("transmitting");
        stateColor = Theme::qcolor("color.remote.state.off");
    }
    else if(k.value("clients").toInt() > 0)
    {
        state = tr("in use (%1)").arg(k.value("clients"));
        stateColor = Theme::qcolor("color.remote.state.busy");
    }
    else
        state = tr("free");
    if(k.value("password") == "yes")
        state += tr(", private");
    else if(k.value("access") == "public")
        state += tr(", public");
    s.item->setText(0, station.isEmpty() ? tr("(no name: station.txt)") : station);
    if(loc.isEmpty())
    {
        s.item->setText(1, tr("not set (station.txt of the server)"));
        s.item->setForeground(1, QBrush(Theme::qcolor("color.text.disabled")));
        QFont f = s.item->font(1);
        f.setItalic(true);
        s.item->setFont(1, f);
    }
    else
    {
        s.item->setText(1, loc.join(", "));
        s.item->setForeground(1, QBrush(Theme::qcolor("color.text.primary")));
        s.item->setFont(1, s.item->font(0));
    }
    s.item->setText(2, k.value("transceiver"));
    s.item->setText(3, k.value("antenna"));
    s.item->setText(4, !s.relay.isEmpty() ? s.addresses.value(0) : s.host == "localhost" ? tr("this computer")
                       : s.host + (s.port == DEFAULT_PORT ? QString() : ":" + QString::number(s.port)));
    s.item->setToolTip(4, s.addresses.join(", ") + ", port " + QString::number(s.port));
    s.item->setText(5, state);
    s.item->setForeground(5, QBrush(stateColor));
    s.item->setText(6, s.pingMs >= 0 ? QString("%1 ms").arg(s.pingMs) : QString());
    QString tip = tr("TX: ") + (k.value("tx_password") == "yes" ? tr("the master password")
                                : k.value("access") == "public" ? tr("nobody (no master password)") : tr("free for every client"));
    s.item->setToolTip(5, tip);
}

void RemoteDialog::onItem(QTreeWidgetItem *it)
{
    if(!it)
        return;
    const QString key = it->data(0, Qt::UserRole).toString();
    if(!servers.contains(key))
        return;
    const Server &s = servers[key];
    addr->setText(!s.relay.isEmpty() ? s.addresses.value(0) : s.port == DEFAULT_PORT ? s.host : s.host + ":" + QString::number(s.port));
    QStringList d;
    if(!s.kv.value("info").isEmpty())
        d << s.kv.value("info");
    d << tr("micron-server %1").arg(s.kv.value("version"));
    if(!s.kv.value("device_info").isEmpty())
        d << s.kv.value("device_info");
    if(s.kv.value("access") == "public")
        d << tr("public: one controls, the others watch");
    else
        d << (s.kv.value("password") == "yes" ? tr("private: the password") : tr("listening: free"));
    d << (s.kv.value("tx_password") == "yes" ? tr("TX: master password")
          : s.kv.value("access") == "public" ? tr("TX: none") : tr("TX: free"));
    details->setText(d.join("   |   "));
    if(s.kv.value("password") == "yes" && pass->text().isEmpty())
        pass->setFocus();
}

void RemoteDialog::onStart()
{
    QString h;
    int p;
    if(!parseAddress(addr->text(), &h, &p))
    {
        status->setText(tr("Choose a server or enter its address (host, host:port or micronsdr.com/CALLSIGN)"));
        addr->setFocus();
        return;
    }
    // a name with no port and no path (micronsdr.com): perhaps a relay - its stations into the list
    // first (not a relay: relayAnswer connects to it as a server)
    {
        const QString t = addr->text().trimmed();
        QHostAddress ip;
        if(!h.contains("://") && !t.contains(':') && !t.contains('/') && h.contains('.') && !ip.setAddress(h) &&
           !h.endsWith(".local", Qt::CaseInsensitive) && h != "localhost")
        {
            fetchRelay(h, true);
            return;
        }
    }
    selHost = h;
    selPort = p;
    remoteIni()->setValue("lastAddress", addr->text().trimmed());
    remoteIni()->setValue("password", pass->text());
    accept();
}
