/*
 * SpotNet - the spots of the network for the panorama (as SDROxide, sdroxide-net):
 *   - DX cluster: a telnet node (QTcpSocket), the callsign sent at its login prompt (or after 2 s),
 *     then the commands of the settings; the lines "DX de <spotter>: <kHz> <call> <comment> <hhmmZ>"
 *     become spots (the mode taken from the comment); the connection made again 30 s after a loss;
 *   - POTA: https://api.pota.app/spot/activator (JSON), SOTA: https://api-db2.sota.org.uk/api/spots/50/all
 *     (JSON), PSK Reporter: https://retrieve.pskreporter.info/query (XML, the band of the receiver,
 *     the last 15 min, the strongest report a station) - each polled at its interval;
 *   - a spot: its kind, frequency, callsign, spotter, mode, comment, reference (park / summit),
 *     grid, time, SNR; the same callsign on the same 100 Hz of the same kind: one spot (updated);
 *     older than the max age: out.
 * HTTPS on Windows with WinHTTP (the TLS of Windows: no OpenSSL DLLs), elsewhere QNetworkAccessManager.
 * The settings: Options -> Spots (Options.ini, group Spots).
 */
#ifndef SPOTNET_H
#define SPOTNET_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QColor>
#include <functional>

class QTcpSocket;
class QTimer;
class QNetworkAccessManager;

class SpotNet : public QObject
{
    Q_OBJECT
public:
    enum Kind { DX = 0, POTA, SOTA, PSK, KINDS };
    struct Spot
    {
        int     kind = DX;
        double  hz = 0;
        QString call, spotter, mode, comment, ref, grid;
        qint64  tMs = 0;            // when it was spotted (received), ms since the epoch
        int     snr = -999;         // PSK Reporter
        quint64 id = 0;
    };
    struct Config
    {
        bool    cluster = false;
        QString host = "dxc.ve7cc.net";
        int     port = 23;
        QString login;              // empty: my call
        QStringList commands;
        bool    pota = false, sota = false, psk = false;
        int     potaSec = 60, sotaSec = 60, pskSec = 300;
        int     maxAgeMin = 15;
        // the panorama
        bool    show = true;
        int     size = 1;           // 0 small, 1 medium, 2 large
        int     lanes = 5;
        bool    setMode = true;     // a click: the mode of the spot too
        QColor  color[KINDS];
        Config();
    };

    explicit SpotNet(QObject *parent = 0);
    ~SpotNet();

    static const char *kindName(int kind);
    static QColor defaultColor(int kind);

    void setConfig(const Config &c);
    const Config &config() const { return cfg; }
    void setMyCall(const QString &call) { myCall = call.trimmed().toUpper(); }
    void setDialHz(double hz);                  // PSK Reporter: the band of the receiver
    QVector<Spot> spots() const;                // within the max age
    QString clusterStatus() const { return clStatus; }
    QString feedStatus() const { return fdStatus; }

    void loadSettings();                        // Options.ini, group Spots
    void saveSettings() const;

    static Spot parseDxLine(const QString &line, qint64 nowMs, bool *ok);

signals:
    void spotsChanged();
    void status(QString cluster, QString feeds);

private:
    Config cfg;
    QString myCall;
    double dialHz = 0;
    QVector<Spot> list;

    // the DX cluster
    QTcpSocket *sock = nullptr;
    QTimer *reconnect = nullptr, *loginTimer = nullptr;
    QByteArray rxBuf;
    bool loggedIn = false;
    QString clStatus, fdStatus;
    void clusterStart();
    void clusterStop();
    void onClusterData();
    void sendLogin();
    static bool wantsLogin(const QString &s);

    // the HTTP feeds
    QTimer *poll = nullptr;
    qint64 nextPota = 0, nextSota = 0, nextPsk = 0;
    double pskDial = 0;
    bool busy[KINDS] = { false, false, false, false };
    QNetworkAccessManager *nam = nullptr;
    void onPoll();
    void fetch(int kind, const QString &url);
    void httpsGet(const QString &url, std::function<void(bool, QByteArray, QString)> done);
    void replaceKind(int kind, const QVector<Spot> &s);
    void merge(const Spot &s);
    void expire();
    void setStatus();
    QStringList feedErr;
    QString feedNote[KINDS];

    static QVector<Spot> parsePota(const QByteArray &body, qint64 nowMs);
    static QVector<Spot> parseSota(const QByteArray &body, qint64 nowMs);
    static QVector<Spot> parsePsk(const QByteArray &body, qint64 nowMs);
    static quint64 makeId(int kind, const QString &call, double hz);
    static QString modeOf(const QString &comment);
};

#endif // SPOTNET_H
