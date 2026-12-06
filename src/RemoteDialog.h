/*
 * RemoteDialog - the remote connection window (the orange button next to Start): looks for the
 * running micron-server instances on this computer and in the local network (UDP broadcast
 * "MICRON_DISCOVER" on port 50001, every 1.5 s), shows what each one tells about itself
 * (station.txt next to the server: the name, callsign, country, city, locator, antenna,
 * transceiver; the state of its transceiver, the clients, the password), the ping; a server
 * elsewhere (VPN) is entered by hand as host[:port], a station at the relay of the internet as
 * micronsdr.com/CALLSIGN (wss://, see RemoteLink). A relay itself (micronsdr.com) + Start: its
 * stations online come into the list (its /_stations.json, then every 15 s; the relay is kept in
 * Remote.ini, so they are there at the next opening too). Start: the chosen one.
 * The last address and password are kept in MicronSDR/Remote.ini. The password: the listening
 * one (the receiver) or the master one (the receiver and the transmitter).
 */
#ifndef REMOTEDIALOG_H
#define REMOTEDIALOG_H

#include <QDialog>
#include <QMap>
#include <QHostAddress>
#include <QFutureWatcher>

class QUdpSocket;
class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QLabel;
class QPushButton;
class QTimer;
class QCheckBox;

// the answer of a relay (its list of the stations), from a worker thread
struct RelayReply
{
    QString host;
    bool asked = false;                 // Start pressed with the relay's address
    bool ok = false;
    QByteArray body;
    QString err;
    int ms = 0;
};

class RemoteDialog : public QDialog
{
    Q_OBJECT
public:
    explicit RemoteDialog(QWidget *parent = 0);
    QString host() const { return selHost; }
    int port() const { return selPort; }
    QString password() const;

private slots:
    void probe();
    void readReplies();
    void onItem(QTreeWidgetItem *it);
    void onStart();

private:
    struct Server
    {
        QString host;                   // the address used (this computer first)
        QStringList addresses;          // every address it answered from
        int port = 50001;
        QMap<QString, QString> kv;
        qint64 seenMs = 0;
        int pingMs = -1;
        QTreeWidgetItem *item = 0;
        QString relay;                  // a station at this relay (host: its wss:// URL)
    };
    void fetchRelay(const QString &relay, bool asked);
    void relayAnswer(const RelayReply &r);
    QString relayHost;                  // the relay whose stations are listed (Remote.ini "relay")
    qint64 relayMs = 0;
    QString relayAsked;                 // Start pressed with this relay while a list was on its way
    QFutureWatcher<RelayReply> *relayWatch = 0;
    void updateItem(Server &s);
    static bool parseAddress(const QString &text, QString *host, int *port);

    QUdpSocket *udp;
    QTimer *timer;
    QTreeWidget *list;
    QLineEdit *addr, *pass;
    QLabel *status, *details;
    QPushButton *btnStart;
    QMap<QString, Server> servers;          // the server id (or "host:port" for an old server)
    qint64 probeMs = 0;
    QString selHost;
    int selPort = 50001;
};

#endif
